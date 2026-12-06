/* sm64mod.c - libsm64mod.so: sm64ex (repos/n64/sm64ex, Super Mario 64
 * decompiled to C, not an emulator) for NSO (systems/nsomod.h). Takes the place
 * of the port's src/pc/pc_main.c and its SDL window, audio and controller
 * backends; every other source is compiled as it is (never edited).
 *
 * Two libraries (Makefile): libsm64game.so holds the game (engine, audio,
 * assets built from the user's ROM, main pool), this one the renderer
 * (gfx_pc + gfx_opengl), fs, config and this adapter. Suspend points are the
 * game library's writable segment, so renderer state never goes in a state.
 *
 *   main_func()           -> sm64_init()   (fs, config, pool, gfx, audio, thread5)
 *   produce_one_frame()   -> sm64_frame()  (one 30 Hz game frame, no pacing)
 *   SDL window / GL       -> a GLX pbuffer of our own, read back as RGB24
 *   SDL audio             -> 32 kHz from the game, resampled into a ring
 *   SDL / keyboard pads   -> osContGetReadData() from NsomodInput
 *   sys_fatal()           -> longjmp back to the API call; the module goes dead
 */
#define _GNU_SOURCE   /* dladdr, dl_iterate_phdr */
#include "../../nsomod.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <malloc.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#include <GL/gl.h>
#include <GL/glx.h>

#include "sm64.h"
#include "game/memory.h"
#include "audio/external.h"
#include "pc/gfx/gfx_pc.h"
#include "pc/gfx/gfx_opengl.h"
#include "pc/gfx/gfx_window_manager_api.h"
#include "pc/configfile.h"
#include "pc/controller/controller_api.h"
#include "pc/fs/fs.h"
#include "pc/platform.h"
#include "reloc.h"

#define FB_W 640                /* gfx_screen_config.h DESIRED_SCREEN_* */
#define FB_H 480
#define GAME_FPS 30.0
#define GAME_RATE 32000         /* create_next_audio_buffer() */
#define SAMPLES_HIGH 544        /* pc_main.c (US) */
#define SAMPLES_LOW 528
#define RING 16384              /* stereo frames, ~340 ms at 48 kHz */
#define RING_WANT 3200          /* ~2 game frames queued */

extern u64 gNsoMainPool[DEFAULT_POOL_SIZE / sizeof(u64)];
extern void gfx_run(Gfx *commands);
extern void thread5_game_loop(void *arg);
extern void game_loop_one_iteration(void);
extern void thread6_rumble_loop(void *arg);
extern void create_next_audio_buffer(s16 *samples, u32 num_samples);
extern void sound_init(void);

/* One loaded library: its whole mapping (for pointer fix-ups) and its
 * writable, non-RELRO ranges (.data/.bss: what a state holds). */
typedef struct {
    const char *name;
    uintptr_t lo, hi;
    uintptr_t rw[4][2];
    int nrw;
    uint8_t id[20];
} Lib;

static struct {
    bool live, guard, inited;
    jmp_buf jb;
    char dir[2048];
    Display *dpy;
    GLXPbuffer pb;
    GLXContext ctx;
    Display *was_dpy;
    GLXDrawable was_draw, was_read;
    GLXContext was_ctx;
    NsomodInput in;
    uint8_t px[FB_W * FB_H * 3], rgb[FB_W * FB_H * 3];
    int rate;
    double phase;
    int16_t prev[2];
    int16_t ring[2 * RING];
    size_t head, count;
} M;

/* ---- what pc_main.c defines for the rest of the port ---- */
void dispatch_audio_sptask(UNUSED struct SPTask *spTask) {}
void set_vblank_handler(UNUSED s32 index, UNUSED struct VblankHandler *handler, UNUSED OSMesgQueue *queue,
                        UNUSED OSMesg *msg) {}
void send_display_list(struct SPTask *spTask) {
    if (M.inited) gfx_run((Gfx *)spTask->task.t.data_ptr);
}
void game_deinit(void) {}
void game_exit(void) {}   /* "Exit Game": NSO's End menu leaves instead */

/* ---- controller_entry_point.c: the pad is NSO's ---- */
s32 osContInit(UNUSED OSMesgQueue *mq, u8 *bits, UNUSED OSContStatus *status) { *bits = 1; return 0; }
s32 osContStartReadData(UNUSED OSMesgQueue *mq) { return 0; }
/* Rumble Pak (thread6.c, run once per frame): NSO reads the motor (nsomod.h). */
static bool motorOn;
s32 osMotorStart(UNUSED void *pfs) { motorOn = true; return 0; }
s32 osMotorStop(UNUSED void *pfs) { motorOn = false; return 0; }
__attribute__((visibility("default"))) float nsomod_rumble(void) { return M.live && motorOn ? 1.0f : 0.0f; }
u32 osMotorInit(UNUSED OSMesgQueue *mq, UNUSED void *pfs, UNUSED s32 port) { return 0; }
u32 controller_get_raw_key(void) { return VK_INVALID; }
void controller_reconfigure(void) {}
void controller_rumble_play(UNUSED float str, UNUSED float time) {}
void controller_rumble_stop(void) {}
void controller_shutdown(void) {}

static s8 axis(float v, bool neg, bool pos) {
    if (v > 0.15f || v < -0.15f) return (s8)(v * 80.0f);   /* analog past a small dead zone */
    return (s8)(pos ? 80 : neg ? -80 : 0);
}
void osContGetReadData(OSContPad *pad) {
    const NsomodInput *p = &M.in;
    pad->button = (p->a ? A_BUTTON : 0) | (p->b ? B_BUTTON : 0) | (p->z ? Z_TRIG : 0) | (p->start ? START_BUTTON : 0) |
                  (p->l ? L_TRIG : 0) | (p->r ? R_TRIG : 0) | (p->ry < -0.5f ? U_CBUTTONS : 0) |
                  (p->ry > 0.5f ? D_CBUTTONS : 0) | (p->rx < -0.5f ? L_CBUTTONS : 0) | (p->rx > 0.5f ? R_CBUTTONS : 0);
    bool analog = p->lx > 0.15f || p->lx < -0.15f || p->ly > 0.15f || p->ly < -0.15f;
    pad->stick_x = analog ? axis(p->lx, 0, 0) : axis(0, p->left, p->right);
    pad->stick_y = analog ? axis(-p->ly, 0, 0) : axis(0, p->down, p->up);   /* N64 y is up */
    pad->ext_stick_x = pad->ext_stick_y = 0;
    pad->errnum = 0;
}

/* ---- window API for gfx_pc: no window, the pbuffer is FB_W x FB_H ---- */
static void w_init(UNUSED const char *title) {}
static void w_keys(UNUSED kb_callback_t d, UNUSED kb_callback_t u, UNUSED void (*all)(void)) {}
static void w_loop(UNUSED void (*iter)(void)) {}
static void w_dims(uint32_t *w, uint32_t *h) { *w = FB_W; *h = FB_H; }
static void w_nop(void) {}
static bool w_start(void) { return true; }
static double w_time(void) { return 0.0; }
static struct GfxWindowManagerAPI wapi = { w_init, w_keys, w_loop, w_dims, w_nop, w_start, w_nop, w_nop, w_time, w_nop };

/* ---- the port's console output: dropped; fatal errors: back to NSO ---- */
int __wrap_printf(UNUSED const char *fmt, ...) { return 0; }
int __wrap_puts(UNUSED const char *s) { return 0; }
int __wrap_putchar(int c) { return c; }
int __wrap_fprintf(FILE *f, const char *fmt, ...) {
    if (f == stdout || f == stderr) return 0;
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}
__attribute__((noreturn)) void __wrap_sys_fatal(UNUSED const char *fmt, ...) {
    if (M.guard) longjmp(M.jb, 1);
    abort();
}
/* The options menu would rewrite the user's sm64config.txt (shared with
 * their stand-alone port, which may keep keys this one drops). */
void __wrap_configfile_save(UNUSED const char *name) {}

/* ---- our GL context, current only inside the module's calls ---- */
static bool gl_open(void) {
    M.dpy = XOpenDisplay(NULL);
    if (!M.dpy) return false;
    const int fa[] = { GLX_DRAWABLE_TYPE, GLX_PBUFFER_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT, GLX_RED_SIZE, 8,
                       GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_DEPTH_SIZE, 24, None };
    int n = 0;
    GLXFBConfig *fc = glXChooseFBConfig(M.dpy, DefaultScreen(M.dpy), fa, &n);
    if (!fc || n < 1) { if (fc) XFree(fc); return false; }
    const int pa[] = { GLX_PBUFFER_WIDTH, FB_W, GLX_PBUFFER_HEIGHT, FB_H, None };
    M.pb = glXCreatePbuffer(M.dpy, fc[0], pa);
    M.ctx = glXCreateNewContext(M.dpy, fc[0], GLX_RGBA_TYPE, NULL, True);
    XFree(fc);
    return M.pb && M.ctx;
}
static void gl_push(void) {
    M.was_ctx = glXGetCurrentContext();
    M.was_dpy = glXGetCurrentDisplay();
    M.was_draw = glXGetCurrentDrawable();
    M.was_read = glXGetCurrentReadDrawable();
    glXMakeContextCurrent(M.dpy, M.pb, M.pb, M.ctx);
}
static void gl_pop(void) {
    if (M.was_ctx) glXMakeContextCurrent(M.was_dpy, M.was_draw, M.was_read, M.was_ctx);
    else glXMakeContextCurrent(M.dpy, None, None, NULL);
}
static void gl_close(void) {
    if (!M.dpy) return;
    if (M.ctx) glXDestroyContext(M.dpy, M.ctx);
    if (M.pb) glXDestroyPbuffer(M.dpy, M.pb);
    XCloseDisplay(M.dpy);
}

static void sm64_shutdown(void);

static bool sm64_init(const NsomodConfig *cfg) {
    if (M.live || !cfg || !cfg->data_path) return false;
    memset(&M, 0, sizeof M);
    snprintf(M.dir, sizeof M.dir, "%s", cfg->data_path);
    M.rate = cfg->sample_rate > 0 ? cfg->sample_rate : 0;
    if (!gl_open()) { gl_close(); memset(&M, 0, sizeof M); return false; }
    gl_push();
    M.guard = true;
    if (setjmp(M.jb)) { gl_pop(); M.guard = false; M.live = true; sm64_shutdown(); return false; }

    /* main_func(): the user's data dir (EEPROM save, sm64config.txt) is the write path. */
    fs_init(sys_ropaths, FS_BASEDIR, M.dir);
    configfile_load(configfile_name());
    main_pool_init(gNsoMainPool, gNsoMainPool + sizeof gNsoMainPool / sizeof gNsoMainPool[0]);
    gEffectsMemoryPool = mem_pool_init(0x4000, MEMORY_POOL_LEFT);
    gfx_init(&wapi, &gfx_opengl_api, "");
    audio_init();
    sound_init();
    thread5_game_loop(NULL);
    M.inited = true;

    M.guard = false;
    gl_pop();
    M.live = true;
    return true;
}

/* 32 kHz stereo -> M.rate, linear, into the ring (full: drop the oldest). */
static void push_audio(const s16 *in, u32 n) {
    const double step = (double)GAME_RATE / M.rate;
    for (u32 i = 0; i < n; i++) {
        for (; M.phase < 1.0; M.phase += step) {
            size_t at = (M.head + M.count) % RING;
            if (M.count == RING) M.head = (M.head + 1) % RING;
            else M.count++;
            for (int c = 0; c < 2; c++)
                M.ring[2 * at + c] = (int16_t)(M.prev[c] + (in[2 * i + c] - M.prev[c]) * M.phase);
        }
        M.phase -= 1.0;
        M.prev[0] = in[2 * i];
        M.prev[1] = in[2 * i + 1];
    }
}

static NsomodFrame sm64_frame(const NsomodInput *p1) {
    NsomodFrame f = { M.rgb, FB_W, FB_H, 0, 0 };
    if (!M.live) return f;
    M.in = p1 ? *p1 : (NsomodInput){ 0 };
    gl_push();
    M.guard = true;
    if (setjmp(M.jb)) { gl_pop(); M.guard = false; M.live = false; return f; }

    /* produce_one_frame() */
    gfx_start_frame();
    const f32 master = (f32)configMasterVolume / 127.0f;
    set_sequence_player_volume(SEQ_PLAYER_LEVEL, (f32)configMusicVolume / 127.0f * master);
    set_sequence_player_volume(SEQ_PLAYER_SFX, (f32)configSfxVolume / 127.0f * master);
    set_sequence_player_volume(SEQ_PLAYER_ENV, (f32)configEnvVolume / 127.0f * master);
    game_loop_one_iteration();
    thread6_rumble_loop(NULL);
    u32 n = M.count < RING_WANT ? SAMPLES_HIGH : SAMPLES_LOW;
    s16 buf[SAMPLES_HIGH * 2 * 2];
    for (int i = 0; i < 2; i++) create_next_audio_buffer(buf + i * (n * 2), n);
    if (M.rate) push_audio(buf, 2 * n);
    gfx_end_frame();

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, FB_W, FB_H, GL_RGB, GL_UNSIGNED_BYTE, M.px);
    M.guard = false;
    gl_pop();
    for (int y = 0; y < FB_H; y++)   /* GL rows go bottom-up */
        memcpy(M.rgb + y * FB_W * 3, M.px + (FB_H - 1 - y) * FB_W * 3, FB_W * 3);
    return f;
}

static size_t sm64_audio_pull(int16_t *out, size_t max) {
    size_t n = 0;
    for (; n < max && M.count; n++, M.count--, M.head = (M.head + 1) % RING) {
        out[2 * n] = M.ring[2 * M.head];
        out[2 * n + 1] = M.ring[2 * M.head + 1];
    }
    return n;
}

/* ---- suspend points: the game library's .data/.bss, gzip'd ----
 * The libraries load at another address every run, so a state also records
 * where both were; on load, every 4-aligned word that pointed into either
 * mapping is moved by the same distance. */
static int lib_cb(struct dl_phdr_info *info, UNUSED size_t sz, void *data) {
    Lib *L = data;
    if (!info->dlpi_name || strcmp(info->dlpi_name, L->name) != 0) return 0;
    uintptr_t relro_lo = 0, relro_hi = 0;
    L->lo = UINTPTR_MAX;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        uintptr_t a = info->dlpi_addr + ph->p_vaddr;
        if (ph->p_type == PT_GNU_RELRO) { relro_lo = a; relro_hi = a + ph->p_memsz; }
        if (ph->p_type == PT_LOAD) {
            if (a < L->lo) L->lo = a;
            if (a + ph->p_memsz > L->hi) L->hi = a + ph->p_memsz;
        }
        if (ph->p_type == PT_NOTE) {   /* NT_GNU_BUILD_ID: a state fits one build */
            const uint8_t *p = (const uint8_t *)a, *end = p + ph->p_memsz;
            while (p + sizeof(ElfW(Nhdr)) <= end) {
                const ElfW(Nhdr) *nh = (const ElfW(Nhdr) *)p;
                const uint8_t *desc = p + sizeof *nh + ((nh->n_namesz + 3) & ~3u);
                if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && !memcmp(p + sizeof *nh, "GNU", 4))
                    memcpy(L->id, desc, nh->n_descsz < 20 ? nh->n_descsz : 20);
                p = desc + ((nh->n_descsz + 3) & ~3u);
            }
        }
    }
    for (int i = 0; i < info->dlpi_phnum && L->nrw < 4; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W)) continue;
        uintptr_t a = info->dlpi_addr + ph->p_vaddr, b = a + ph->p_memsz;
        if (relro_hi > a && relro_hi <= b && relro_lo <= a) a = relro_hi;   /* RELRO opens the segment */
        if (a < b) { L->rw[L->nrw][0] = a; L->rw[L->nrw][1] = b - a; L->nrw++; }
    }
    return 1;
}
static bool lib_find(Lib *L, const void *sym) {
    Dl_info di;
    memset(L, 0, sizeof *L);
    if (!dladdr(sym, &di) || !di.dli_fname) return false;
    L->name = di.dli_fname;
    return dl_iterate_phdr(lib_cb, L) && L->nrw > 0;
}

typedef struct {
    char magic[8];
    uint8_t id[20], mod_id[20];   /* both builds: the game points into this library too */
    uint32_t nrw;
    uint64_t game_lo, game_size, mod_lo, mod_size;
    uint64_t rw[4][2];   /* offset from game_lo, size */
} StateHead;
static const char MAGIC[8] = "NSOSM64";

static bool state_head(StateHead *h, Lib *g, Lib *m) {
    if (!lib_find(g, gNsoMainPool) || !lib_find(m, (const void *)sm64_frame)) return false;
    memset(h, 0, sizeof *h);
    memcpy(h->magic, MAGIC, 8);
    memcpy(h->id, g->id, 20);
    memcpy(h->mod_id, m->id, 20);
    h->nrw = (uint32_t)g->nrw;
    h->game_lo = g->lo; h->game_size = g->hi - g->lo;
    h->mod_lo = m->lo; h->mod_size = m->hi - m->lo;
    for (int i = 0; i < g->nrw; i++) { h->rw[i][0] = g->rw[i][0] - g->lo; h->rw[i][1] = g->rw[i][1]; }
    return true;
}

/* ---- rewind history (nsomod_snapshot: NSO's rewind screen, src/rewind.h local mode) ----
 * The same game library .data / .bss as a suspend point, but ~24 MB: what NSO keeps per frame is a
 * 16-byte ticket and the states stay here. `shadow` is a copy of the state at the newest ticket; each
 * ticket after the oldest keeps the bytes it changed, as they were before (64-byte pieces), so going
 * back puts those bytes back one ticket at a time. The pages the game wrote since the last ticket come
 * from the kernel's soft-dirty bits (/proc/self/pagemap, reset through /proc/self/clear_refs); where
 * those cannot be read, every page is compared. Within one run the libraries do not move, so nothing
 * is relocated. */
#define RW_PAGE 4096u
#define RW_PIECE 64u
#define RW_KEEP 640              /* tickets kept: more than NSO's 600 frames */
#define RW_BUDGET (192u << 20)   /* bytes of history kept at most (the oldest go first) */

typedef struct { uint64_t run, seq; } RwTicket;   /* run 0 = no state */
typedef struct { uintptr_t a, b; size_t off; } RwPage;   /* a page's part of the state and where it sits in shadow */

static struct {
    bool on;
    uintptr_t lo[4], hi[4];
    size_t base[4];
    int n;
    size_t total, npages;
    RwPage *page;
    uint8_t *shadow, *dirty, *tmp;
    uint64_t *pme;
    size_t tmpCap, used;
    uint64_t run, top;
    int nrec;
    uint8_t *rec[RW_KEEP];   /* by seq % RW_KEEP: runs of { uint32 off, uint32 len, len old bytes } */
    size_t recLen[RW_KEEP];
} RW;
static uint64_t rwRuns;

static void rw_stop(void) {
    for (int i = 0; i < RW_KEEP; i++) free(RW.rec[i]);
    free(RW.page);
    free(RW.shadow);
    free(RW.dirty);
    free(RW.tmp);
    free(RW.pme);
    bool had = RW.on;
    memset(&RW, 0, sizeof RW);
    if (had) malloc_trim(0);   /* the history's pages back to the system */
}

static void rw_clear_dirty(void) {
    int fd = open("/proc/self/clear_refs", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    if (write(fd, "4", 1) != 1) {}
    close(fd);
}

/* RW.dirty[i]: page i may differ from shadow (all of them without soft-dirty bits). */
static void rw_find_dirty(void) {
    int fd = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    size_t i = 0;
    for (int r = 0; r < RW.n; r++) {
        uintptr_t p0 = RW.lo[r] / RW_PAGE, p1 = (RW.hi[r] + RW_PAGE - 1) / RW_PAGE;
        size_t n = p1 - p0;
        bool ok = fd >= 0 && pread(fd, RW.pme, n * 8, (off_t)(p0 * 8)) == (ssize_t)(n * 8);
        for (size_t k = 0; k < n; k++, i++) RW.dirty[i] = !ok || (RW.pme[k] >> 55 & 1);
    }
    if (fd >= 0) close(fd);
}

static bool rw_start(void) {
    Lib g;
    rw_stop();
    if (!lib_find(&g, gNsoMainPool)) return false;
    size_t most = 0;
    for (int r = 0; r < g.nrw; r++) {
        RW.lo[r] = g.rw[r][0];
        RW.hi[r] = g.rw[r][0] + g.rw[r][1];
        RW.base[r] = RW.total;
        RW.total += g.rw[r][1];
        size_t n = (RW.hi[r] + RW_PAGE - 1) / RW_PAGE - RW.lo[r] / RW_PAGE;
        RW.npages += n;
        if (n > most) most = n;
    }
    RW.n = g.nrw;
    RW.page = malloc(RW.npages * sizeof *RW.page);
    RW.dirty = malloc(RW.npages);
    RW.pme = malloc(most * 8);
    RW.shadow = malloc(RW.total);
    if (!RW.page || !RW.dirty || !RW.pme || !RW.shadow) { rw_stop(); return false; }
    size_t i = 0;
    for (int r = 0; r < RW.n; r++)
        for (uintptr_t p = RW.lo[r] / RW_PAGE * RW_PAGE; p < RW.hi[r]; p += RW_PAGE, i++) {
            RwPage *pg = &RW.page[i];
            pg->a = p < RW.lo[r] ? RW.lo[r] : p;
            pg->b = p + RW_PAGE > RW.hi[r] ? RW.hi[r] : p + RW_PAGE;
            pg->off = RW.base[r] + (pg->a - RW.lo[r]);
        }
    for (int r = 0; r < RW.n; r++) memcpy(RW.shadow + RW.base[r], (const void *)RW.lo[r], RW.hi[r] - RW.lo[r]);
    rw_clear_dirty();
    RW.run = ++rwRuns;
    RW.top = 1;
    RW.on = true;
    return true;
}

static bool rw_append(const void *p, size_t n) {
    if (RW.used + n > RW.tmpCap) {
        size_t cap = RW.tmpCap ? RW.tmpCap : 1u << 20;
        while (cap < RW.used + n) cap *= 2;
        uint8_t *t = realloc(RW.tmp, cap);
        if (!t) return false;
        RW.tmp = t;
        RW.tmpCap = cap;
    }
    memcpy(RW.tmp + RW.used, p, n);
    RW.used += n;
    return true;
}

static void rw_drop_oldest(void) {
    int at = (int)((RW.top - (uint64_t)RW.nrec + 1) % RW_KEEP);
    free(RW.rec[at]);
    RW.rec[at] = NULL;
    RW.recLen[at] = 0;
    RW.nrec--;
}

/* The state now becomes ticket top + 1: what changed since top, its older bytes kept. */
static bool rw_next(void) {
    rw_find_dirty();
    RW.used = 0;
    size_t runAt = 0, runEnd = 0;   /* the open run: its header in tmp, its end in shadow */
    bool open_ = false, ok = true;
    for (size_t i = 0; ok && i < RW.npages; i++) {
        if (!RW.dirty[i]) continue;
        const RwPage *pg = &RW.page[i];
        uint8_t *mem = (uint8_t *)pg->a, *sh = RW.shadow + pg->off;
        size_t len = pg->b - pg->a;
        if (!memcmp(mem, sh, len)) continue;
        for (size_t c = 0; ok && c < len; c += RW_PIECE) {
            size_t n = len - c < RW_PIECE ? len - c : RW_PIECE;
            if (!memcmp(mem + c, sh + c, n)) continue;
            if (!open_ || runEnd != pg->off + c) {
                uint32_t hd[2] = { (uint32_t)(pg->off + c), 0 };
                runAt = RW.used;
                ok = rw_append(hd, sizeof hd);
                open_ = true;
            }
            ok = ok && rw_append(sh + c, n);
            if (!ok) break;
            uint32_t l;
            memcpy(&l, RW.tmp + runAt + 4, 4);
            l += (uint32_t)n;
            memcpy(RW.tmp + runAt + 4, &l, 4);
            runEnd = pg->off + c + n;
            memcpy(sh + c, mem + c, n);
        }
    }
    rw_clear_dirty();
    uint8_t *rec = ok ? malloc(RW.used ? RW.used : 1) : NULL;
    if (!rec) { rw_stop(); return false; }   /* shadow is half updated: start over */
    memcpy(rec, RW.tmp, RW.used);
    if (RW.nrec == RW_KEEP - 1) rw_drop_oldest();
    size_t kept = RW.used;
    for (int k = 0; k < RW_KEEP; k++) kept += RW.recLen[k];
    while (RW.nrec > 0 && kept > RW_BUDGET) {
        kept -= RW.recLen[(RW.top - (uint64_t)RW.nrec + 1) % RW_KEEP];
        rw_drop_oldest();
    }
    RW.top++;
    int at = (int)(RW.top % RW_KEEP);
    free(RW.rec[at]);
    RW.rec[at] = rec;
    RW.recLen[at] = RW.used;
    RW.nrec++;
    if (RW.tmpCap > (8u << 20)) { free(RW.tmp); RW.tmp = NULL; RW.tmpCap = 0; }   /* a one-off big frame */
    return true;
}

/* shadow bytes [off, off + len) into the game's memory */
static void rw_put(size_t off, size_t len) {
    for (int r = 0; r < RW.n && len; r++) {
        size_t rl = RW.hi[r] - RW.lo[r];
        if (off < RW.base[r] || off >= RW.base[r] + rl) continue;
        size_t n = RW.base[r] + rl - off < len ? RW.base[r] + rl - off : len;
        memcpy((void *)(RW.lo[r] + (off - RW.base[r])), RW.shadow + off, n);
        off += n;
        len -= n;
    }
}

static bool sm64_snap_save(void *buf) {
    RwTicket t = { 0, 0 };
    bool ok = M.live && (RW.on ? rw_next() : rw_start());
    if (ok) t = (RwTicket){ RW.run, RW.top };
    memcpy(buf, &t, sizeof t);
    return ok;
}

static bool sm64_snap_load(const void *buf) {
    RwTicket t;
    memcpy(&t, buf, sizeof t);
    if (!M.live || !RW.on || t.run != RW.run || t.seq > RW.top || t.seq < RW.top - (uint64_t)RW.nrec) return false;
    rw_find_dirty();   /* back to shadow (the newest ticket) where the game wrote since */
    for (size_t i = 0; i < RW.npages; i++)
        if (RW.dirty[i]) memcpy((void *)RW.page[i].a, RW.shadow + RW.page[i].off, RW.page[i].b - RW.page[i].a);
    for (; RW.top > t.seq; RW.top--, RW.nrec--) {   /* then one ticket back at a time */
        int at = (int)(RW.top % RW_KEEP);
        const uint8_t *p = RW.rec[at], *end = p + RW.recLen[at];
        while (p + 8 <= end) {
            uint32_t off, len;
            memcpy(&off, p, 4);
            memcpy(&len, p + 4, 4);
            memcpy(RW.shadow + off, p + 8, len);
            rw_put(off, len);
            p += 8 + len;
        }
        free(RW.rec[at]);
        RW.rec[at] = NULL;
        RW.recLen[at] = 0;
    }
    rw_clear_dirty();
    M.count = M.head = 0;   /* the newer position's sound */
    return true;
}

static const NsomodSnapshot SNAP = { sizeof(RwTicket), sm64_snap_save, sm64_snap_load };
__attribute__((visibility("default"))) const NsomodSnapshot *nsomod_snapshot(void) { return &SNAP; }

static bool sm64_state_save(const char *path) {
    StateHead h;
    Lib g, m;
    if (!M.live || !path || !state_head(&h, &g, &m)) return false;
    gzFile z = gzopen(path, "wb1");
    if (!z) return false;
    bool ok = gzwrite(z, &h, sizeof h) == (int)sizeof h;
    for (int i = 0; ok && i < g.nrw; i++)
        ok = gzwrite(z, (const void *)g.rw[i][0], (unsigned)g.rw[i][1]) == (int)g.rw[i][1];
    return gzclose(z) == Z_OK && ok;
}

static bool sm64_state_load(const char *path) {
    StateHead now, h;
    Lib g, m;
    if (!M.live || !path || access(path, R_OK) != 0 || !state_head(&now, &g, &m)) return false;
    gzFile z = gzopen(path, "rb");
    if (!z) return false;
    bool ok = gzread(z, &h, sizeof h) == (int)sizeof h && !memcmp(h.magic, MAGIC, 8) && !memcmp(h.id, now.id, 20) &&
              !memcmp(h.mod_id, now.mod_id, 20) &&
              h.nrw == now.nrw && h.game_size == now.game_size && h.mod_size == now.mod_size &&
              !memcmp(h.rw, now.rw, sizeof h.rw);
    size_t total = 0;
    for (int i = 0; ok && i < g.nrw; i++) total += g.rw[i][1];
    uint8_t *buf = ok ? malloc(total) : NULL;
    size_t at = 0;
    for (int i = 0; buf && i < g.nrw && ok; i++) {   /* all read before any byte of the game changes */
        ok = gzread(z, buf + at, (unsigned)g.rw[i][1]) == (int)g.rw[i][1];
        at += g.rw[i][1];
    }
    gzclose(z);
    if (!buf || !ok) { free(buf); return false; }
    at = 0;
    const uint64_t lo[2] = { h.game_lo, h.mod_lo }, size[2] = { h.game_size, h.mod_size };
    const uint64_t d[2] = { now.game_lo - h.game_lo, now.mod_lo - h.mod_lo };
    for (int i = 0; i < g.nrw; i++) {
        memcpy((void *)g.rw[i][0], buf + at, g.rw[i][1]);
        at += g.rw[i][1];
        Sm64_Relocate((uint8_t *)g.rw[i][0], g.rw[i][1], lo, size, d);
    }
    free(buf);
    M.count = M.head = 0;   /* the old position's sound */
    rw_stop();              /* the history led elsewhere: the next ticket starts over */
    return true;
}

static void sm64_shutdown(void) {
    if (M.ctx && M.inited) {
        gl_push();
        gfx_shutdown();
        gl_pop();
    }
    gl_close();
    rw_stop();
    memset(&M, 0, sizeof M);
}

static const NsomodApi API = {
    NSOMOD_API_VERSION, FB_W, FB_H, GAME_FPS, 2,
    sm64_init, sm64_frame, sm64_audio_pull, sm64_state_save, sm64_state_load, sm64_shutdown, false,
};

/* Present so NSO scales this port to the window (native 4:3 fills the height).
 * The pbuffer stays the port's declared native size. */
__attribute__((visibility("default"))) void nsomod_host_size(int w, int h)
{
    (void)w;
    (void)h;
}

const NsomodApi *nsomod_get_api(void) { return &API; }

/* ---- port settings (src/portset.h "sm64ex"): sm64ex's own config variables by name ----
 * The page writes them here and saves sm64config.txt in the save folder (the real configfile_save:
 * only the options menu's save is wrapped away). Volumes apply at the next frame (sm64_frame). */
typedef struct { const char *name; void *var; bool flag; unsigned lo, hi; const char *key; } Sm64Opt;
static const Sm64Opt sm64_opts[] = {
    { "configFiltering", &configFiltering, false, 0, 2, "texture_filtering" },
    { "configSkipIntro", &configSkipIntro, true, 0, 1, "skip_intro" },
    { "configMasterVolume", &configMasterVolume, false, 0, MAX_VOLUME, "master_volume" },
    { "configMusicVolume", &configMusicVolume, false, 0, MAX_VOLUME, "music_volume" },
    { "configSfxVolume", &configSfxVolume, false, 0, MAX_VOLUME, "sfx_volume" },
    { "configEnvVolume", &configEnvVolume, false, 0, MAX_VOLUME, "env_volume" },
};
static const Sm64Opt *sm64_opt(const char *name) {
    for (size_t i = 0; name && i < sizeof sm64_opts / sizeof sm64_opts[0]; i++)
        if (strcmp(sm64_opts[i].name, name) == 0) return &sm64_opts[i];
    return NULL;
}
static int sm64_cv_get_int(const char *name, int def) {
    const Sm64Opt *o = sm64_opt(name);
    if (!o) return def;
    return o->flag ? (int)*(bool *)o->var : (int)*(unsigned int *)o->var;
}
static void sm64_cv_set_int(const char *name, int val) {
    const Sm64Opt *o = sm64_opt(name);
    if (!o) return;
    unsigned v = val < (int)o->lo ? o->lo : (unsigned)val > o->hi ? o->hi : (unsigned)val;
    if (o->flag) *(bool *)o->var = v != 0;
    else *(unsigned int *)o->var = v;
}
static float sm64_cv_get_float(const char *name, float def) { return sm64_opt(name) ? (float)sm64_cv_get_int(name, 0) : def; }
static void sm64_cv_set_float(const char *name, float val) { sm64_cv_set_int(name, (int)(val + 0.5f)); }
/* Rewrites only these keys' lines in sm64config.txt and keeps every other line as it is (the file
 * may be shared with a stand-alone sm64ex built with other options, e.g. the camera ones). */
static void sm64_cv_save(void) {
    const char *path = fs_get_write_path(configfile_name());
    enum { NOPT = sizeof sm64_opts / sizeof sm64_opts[0] };
    char *old = NULL;
    size_t len = 0;
    FILE *f = fopen(path, "rb");
    if (f) {
        if (fseek(f, 0, SEEK_END) == 0) {
            long n = ftell(f);
            if (n > 0 && (old = malloc((size_t)n + 1))) {
                rewind(f);
                len = fread(old, 1, (size_t)n, f);
                old[len] = 0;
            }
        }
        fclose(f);
    }
    if (!(f = fopen(path, "wb"))) { free(old); return; }
    bool done[NOPT] = { false };
    for (char *line = old; line && *line;) {
        char *nl = strchr(line, '\n');
        size_t n = nl ? (size_t)(nl - line) : strlen(line);
        size_t i = 0;
        for (; i < NOPT; i++) {
            size_t kl = strlen(sm64_opts[i].key);
            if (n > kl && strncmp(line, sm64_opts[i].key, kl) == 0 && (line[kl] == ' ' || line[kl] == '\t')) break;
        }
        if (i < NOPT && !done[i]) {
            done[i] = true;
            const Sm64Opt *o = &sm64_opts[i];
            if (o->flag) fprintf(f, "%s %s\n", o->key, *(bool *)o->var ? "true" : "false");
            else fprintf(f, "%s %u\n", o->key, *(unsigned int *)o->var);
        } else if (i == NOPT) {
            fwrite(line, 1, n, f);
            fputc('\n', f);
        }
        line = nl ? nl + 1 : line + n;
    }
    for (size_t i = 0; i < NOPT; i++) {
        if (done[i]) continue;
        const Sm64Opt *o = &sm64_opts[i];
        if (o->flag) fprintf(f, "%s %s\n", o->key, *(bool *)o->var ? "true" : "false");
        else fprintf(f, "%s %u\n", o->key, *(unsigned int *)o->var);
    }
    fclose(f);
    free(old);
}
static const NsomodCvar CVAR = {
    NSOMOD_CVAR_VERSION, sm64_cv_get_int, sm64_cv_set_int, sm64_cv_get_float, sm64_cv_set_float, sm64_cv_save, NULL,
};
__attribute__((visibility("default"))) const NsomodCvar *nsomod_cvar(void) { return &CVAR; }
