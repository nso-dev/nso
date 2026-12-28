/* snes_oracle.c - test-only tool: compares a SNES port, frame by frame, with Mesen2, the way
 * tools/oracle.c does for NES. Never shipped and never part of NSO's runtime.
 *
 *   tools/snes_oracle run MODULE.so ROM.sfc [INPUT.inp] [--mesen PATH] [--work DIR] [--frames N]
 *                         [--offset auto|N] [--dump] [--dump-all]
 *       INPUT.inp: one line per frame, 12 pad characters "BYSTUDLRAXlr" (S = Select, T = Start,
 *       l/r = L/R), '.' or ' ' = released, optionally "|..." for player 2 (ignored: the SNES ports
 *       read pad 1). '#' starts a comment. Without INPUT.inp every frame is idle.
 *       Runs the port module headless (the six raylib calls of sdk/nsomod_glue.h are stubbed here)
 *       and Mesen2 --testrunner with tools/snes_oracle.lua on the same ROM and button presses, then
 *       compares every frame:
 *         WRAM      the 128 KB $7E0000-$7FFFFF (the module's own g_ram, found in its symbol table)
 *         picture   the port's 256x224 rgb24 against Mesen's picture on the same SNES scanlines
 *                   (exact pixels, differing share, PSNR)
 *         sound     the CPU -> SPC writes to APU ports $2140-$2143 (port, value, order) and the
 *                   128 S-DSP registers; plus the port's own audio output (samples per frame, RMS,
 *                   peak, frames where sound starts)
 *         CPU       the 65816 registers A, X, Y, P, PC (with bank), D, DBR
 *       and measures the port's own time per frame() (average, p95, max, slowest frames).
 *       --dump writes PPM pictures (Mesen | port | diff) of the worst frames to WORK/dump.
 *       Exit 0 = WRAM, picture, sound and CPU all equal on every frame.
 *
 * Build: cc -std=c23 -Wall -Wextra -Werror -O2 -rdynamic -o tools/snes_oracle tools/snes_oracle.c -ldl -lm
 * Mesen2: /tmp/mesen2/Mesen by default (--mesen PATH). The tool copies it with its MesenCore.so into
 * WORK/mesen and runs that copy, so Mesen's own files beside the binary are never touched. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <raylib.h>

#include "../sdk/nsomod.h"
#include "cpu_trace.h"

/* ---- the raylib calls a module makes through sdk/nsomod_glue.h: no GL here, frame() rgb24 is used ---- */
static unsigned char stub_pixel[4];
Image GenImageColor(int width, int height, Color color)
{
    (void)color;
    return (Image){ stub_pixel, width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
}
Texture2D LoadTextureFromImage(Image image)
{
    return (Texture2D){ 1, image.width, image.height, 1, image.format };
}
void UnloadImage(Image image) { (void)image; }
void UnloadTexture(Texture2D texture) { (void)texture; }
void UpdateTexture(Texture2D texture, const void *pixels) { (void)texture; (void)pixels; }
void SetTextureFilter(Texture2D texture, int filter) { (void)texture; (void)filter; }

enum { W = 256, H = 224, WRAM = 0x20000, MAXH = 240, MAXW = 512, MAX_PW = 4096 };
enum { PB = 1, PY = 2, PS = 4, PT = 8, PU = 16, PD = 32, PL = 64, PR = 128, PA = 256, PX = 512, P_L = 1024, P_R = 2048 };

static int dump_vram;

typedef struct { uint8_t port, value; int frame; } PortWrite;

typedef struct {
    uint8_t ram[WRAM];
    uint8_t rgb[MAXW * MAXH * 3];
    int w, h, top;                 /* Mesen picture size and the SNES scanline of its first row */
    uint8_t dsp[128];
    uint8_t palette[512];          /* CGram, 256 x 15-bit little-endian */
    uint8_t oam[288];              /* OAM 256 + high OAM 32 */
    uint8_t vram[0x8000];
    bool has_vram;
    uint8_t pregs[64];             /* PPU $2100-$213F */
    unsigned cpu[9];               /* A X Y P PC K D DBR cycles */
} MRec;

typedef struct {
    uint8_t ram[WRAM];
    uint8_t rgb[W * H * 3];
    uint8_t dsp[128];
    uint8_t palette[512];
    uint8_t oam[288];
    uint8_t vram[0x8000];
    bool has_vram;
    uint8_t pregs[64];
    unsigned cpu[8];               /* A X Y P PC K D DBR */
    unsigned long long cycles;     /* g_cpu.cycles, the port's CPU bus-cycle counter */
    bool has_cpu, has_dsp;
    int w, h;
    double ms;                     /* time in frame() */
    size_t samples;                /* stereo sample frames pulled after it */
    double sumsq;
    int peak;
    int16_t *pcm;                  /* kept only for the audio comparison across the run */
} PRec;

static void die(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "snes_oracle: ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}

static void join(char *out, size_t n, const char *dir, const char *name)
{
    int len = snprintf(out, n, "%s/%s", dir, name);
    if (len < 0 || (size_t)len >= n) die("path too long: %s", name);
}

static void mkdirs(const char *path)
{
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(tmp, 0755);
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) die("cannot create %s", path);
}

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

/* ---- input ---- */
typedef struct { uint16_t *p; int n; } Input;

static int pad_chars(const char *s, size_t n)
{
    static const uint16_t bit[12] = { PB, PY, PS, PT, PU, PD, PL, PR, PA, PX, P_L, P_R };
    int v = 0;
    if (n != 12) return -1;
    for (int i = 0; i < 12; i++)
        if (s[i] != '.' && s[i] != ' ') v |= bit[i];
    return v;
}

static bool load_input(const char *path, Input *in, int frames)
{
    *in = (Input){ 0 };
    if (!path) {
        in->n = frames;
        in->p = calloc((size_t)frames, sizeof *in->p);
        return in->p != NULL;
    }
    FILE *f = fopen(path, "r");
    char line[256];
    int cap = 0, lineno = 0;
    if (!f) return false;
    while (fgets(line, sizeof line, f)) {
        size_t n = strcspn(line, "\r\n");
        lineno++;
        if (n == 0 || line[0] == '#') continue;
        const char *bar = memchr(line, '|', n);
        int a = pad_chars(line, bar ? (size_t)(bar - line) : n);
        if (a < 0) { fprintf(stderr, "snes_oracle: %s:%d: not a 12-character \"BYSTUDLRAXlr\" input line\n", path, lineno); fclose(f); return false; }
        if (in->n == cap) {
            cap = cap ? cap * 2 : 1024;
            uint16_t *p = realloc(in->p, (size_t)cap * sizeof *p);
            if (!p) { fclose(f); return false; }
            in->p = p;
        }
        in->p[in->n++] = (uint16_t)a;
    }
    fclose(f);
    return in->n > 0;
}

/* ---- the port side ---- */
typedef struct {
    void *so;
    const char *module;
    const NsomodApi *api;
    nsomod_input_pads_fn pads;
    const uint8_t *ram;            /* g_ram, or NULL */
    const uint8_t *cpu;            /* g_cpu (CpuState), or NULL */
    void *const *snes;             /* g_snes (Snes *), or NULL */
    const void *const *ppu;        /* g_ppu (Ppu *), or NULL */
    const CpuTraceEvent *trace_ring; /* g_cpu_trace_ring (CPU/WRAM/PC ring), or NULL */
    const uint8_t *trace_ring_sym; /* &g_cpu_trace_ring, read after init */
    uint64_t *trace_idx;       /* &g_cpu_trace_idx, or NULL */
    uint64_t *trace_cap;       /* &g_cpu_trace_capacity, or NULL */
    uint64_t trace_idx_seen;
    FILE *trace_file;
    char data[PATH_MAX];
} Port;

static char trace_path[PATH_MAX];

/* Address of a local symbol in the loaded module (g_ram is not exported). */
static const uint8_t *local_symbol(void *so, const char *module, const char *name)
{
    struct link_map *lm = NULL;
    if (dlinfo(so, RTLD_DI_LINKMAP, &lm) != 0 || !lm) return NULL;
    FILE *f = fopen(module, "rb");
    Elf64_Ehdr eh;
    const uint8_t *found = NULL;
    if (!f) return NULL;
    if (fread(&eh, sizeof eh, 1, f) == 1 && !memcmp(eh.e_ident, ELFMAG, SELFMAG) && eh.e_ident[EI_CLASS] == ELFCLASS64) {
        Elf64_Shdr *sh = calloc(eh.e_shnum, sizeof *sh);
        if (sh && fseek(f, (long)eh.e_shoff, SEEK_SET) == 0 && fread(sh, sizeof *sh, eh.e_shnum, f) == eh.e_shnum) {
            for (int i = 0; i < eh.e_shnum && !found; i++) {
                if (sh[i].sh_type != SHT_SYMTAB || sh[i].sh_link >= eh.e_shnum) continue;
                Elf64_Shdr *st = &sh[sh[i].sh_link];
                char *str = malloc(st->sh_size);
                Elf64_Sym *sym = malloc(sh[i].sh_size);
                if (str && sym && fseek(f, (long)st->sh_offset, SEEK_SET) == 0 && fread(str, 1, st->sh_size, f) == st->sh_size &&
                    fseek(f, (long)sh[i].sh_offset, SEEK_SET) == 0 && fread(sym, 1, sh[i].sh_size, f) == sh[i].sh_size) {
                    for (size_t k = 0; k < sh[i].sh_size / sizeof *sym; k++)
                        if (sym[k].st_name < st->sh_size && !strcmp(str + sym[k].st_name, name)) {
                            found = (const uint8_t *)(uintptr_t)(lm->l_addr + sym[k].st_value);
                            break;
                        }
                }
                free(str);
                free(sym);
            }
        }
        free(sh);
    }
    fclose(f);
    return found;
}

static void port_open(Port *p, const char *module, const char *work)
{
    p->so = dlopen(module, RTLD_NOW | RTLD_LOCAL);
    if (!p->so) die("%s", dlerror());
    p->module = module;
    nsomod_get_api_fn get = (nsomod_get_api_fn)dlsym(p->so, NSOMOD_ENTRY);
    p->api = get ? get() : NULL;
    p->pads = (nsomod_input_pads_fn)dlsym(p->so, NSOMOD_INPUT_PADS_ENTRY);
    if (!p->api || p->api->version < 3) die("%s: no nsomod API v3", module);
    if (p->api->fb_w != W || (p->api->fb_h != H && p->api->fb_h != 239)) die("%s: not a 256x224 SNES picture", module);
    p->ram = local_symbol(p->so, module, "g_ram");
    p->cpu = local_symbol(p->so, module, "g_cpu");
    p->snes = (void *const *)local_symbol(p->so, module, "g_snes");
    {
        const uint8_t *tr = local_symbol(p->so, module, "g_cpu_trace_ring");
        const uint8_t *ti = local_symbol(p->so, module, "g_cpu_trace_idx");
        const uint8_t *tc = local_symbol(p->so, module, "g_cpu_trace_capacity");
        p->trace_ring_sym = tr;
        p->trace_ring = NULL;
        p->trace_idx = ti ? (uint64_t *)ti : NULL;
        p->trace_cap = tc ? (uint64_t *)tc : NULL;
        p->trace_idx_seen = 0;
        fprintf(stderr, "trace syms: ring_sym=%p idx=%p cap=%p file=%p\n", (void *)tr, (void *)ti, (void *)tc, (void *)p->trace_file);
        if (trace_path[0]) {
            p->trace_file = fopen(trace_path, "w");
            if (!p->trace_file) die("cannot write %s", trace_path);
        }
    }
    join(p->data, sizeof p->data, work, "saves");
    mkdir(p->data, 0755);
}

static void port_start(Port *p)
{
    /* Keep the CPU trace ring bounded; the oracle dumps [seen, idx) per frame. */
    setenv("SNESRECOMP_CPU_TRACE_RING_ENTRIES", "1048576", 1);
    NsomodConfig cfg = { p->data, 48000 };
    if (!p->api->init(&cfg)) die("%s", "the module's init() failed");
    /* The ring is allocated by the module's init; read the pointer after it. */
    p->trace_ring = p->trace_ring_sym ? *(const CpuTraceEvent *const *)p->trace_ring_sym : NULL;
    fprintf(stderr, "trace after init: ring=%p idx=%llu cap=%llu\n", (void *)p->trace_ring,
            p->trace_idx ? (unsigned long long)*p->trace_idx : 0,
            p->trace_cap ? (unsigned long long)*p->trace_cap : 0);
}

/* Append the CPU trace ring entries produced by the frame just run (PC,
 * registers, block/interp events, WRAM writes). The ring is circular; the
 * index is monotonic, so dump [seen, idx) with the wrap handled. */
static void dump_port_trace(Port *p)
{
    if (!p->trace_file || !p->trace_ring || !p->trace_idx || !p->trace_cap) return;
    uint64_t cap = *p->trace_cap, idx = *p->trace_idx, old = p->trace_idx_seen;
    if (!cap || idx == old) return;
    uint64_t mask = cap - 1;
    if (idx - old > cap) {
        fprintf(stderr, "snes_oracle: CPU trace ring wrapped more than once (%llu -> %llu, cap %llu)\n",
                (unsigned long long)old, (unsigned long long)idx, (unsigned long long)cap);
        p->trace_idx_seen = idx;
        return;
    }
    if (idx < old) {
        for (uint64_t i = old; i < cap; i++) {
            const CpuTraceEvent *e = &p->trace_ring[i & mask];
            fprintf(p->trace_file, "%d %08x %u A=%04x X=%04x Y=%04x S=%04x D=%04x DB=%02x PB=%02x P=%02x M=%d XF=%d e0=%02x e1=%04x bank=%02x width=%u addr=%04x old=%04x new=%04x\n",
                    e->frame, e->pc24, e->event_type, e->A, e->X, e->Y, e->S, e->D,
                    e->DB, e->PB, e->P, e->M, e->XF, e->extra0, e->extra1,
                    e->bank, e->width, e->addr16, e->old_value, e->new_value);
        }
        for (uint64_t i = 0; i < idx; i++) {
            const CpuTraceEvent *e = &p->trace_ring[i & mask];
            fprintf(p->trace_file, "%d %08x %u A=%04x X=%04x Y=%04x S=%04x D=%04x DB=%02x PB=%02x P=%02x M=%d XF=%d e0=%02x e1=%04x bank=%02x width=%u addr=%04x old=%04x new=%04x\n",
                    e->frame, e->pc24, e->event_type, e->A, e->X, e->Y, e->S, e->D,
                    e->DB, e->PB, e->P, e->M, e->XF, e->extra0, e->extra1,
                    e->bank, e->width, e->addr16, e->old_value, e->new_value);
        }
    } else {
        for (uint64_t i = old; i < idx; i++) {
            const CpuTraceEvent *e = &p->trace_ring[i & mask];
            fprintf(p->trace_file, "%d %08x %u A=%04x X=%04x Y=%04x S=%04x D=%04x DB=%02x PB=%02x P=%02x M=%d XF=%d e0=%02x e1=%04x bank=%02x width=%u addr=%04x old=%04x new=%04x\n",
                    e->frame, e->pc24, e->event_type, e->A, e->X, e->Y, e->S, e->D,
                    e->DB, e->PB, e->P, e->M, e->XF, e->extra0, e->extra1,
                    e->bank, e->width, e->addr16, e->old_value, e->new_value);
        }
    }
    p->trace_idx_seen = idx;
}

static bool port_frame(Port *p, uint16_t bits, PRec *r, bool keep_pcm)
{
    static int16_t audio[8192 * 2];
    NsomodInput in[2] = { {
        .b = bits & PB, .y = bits & PY, .select = bits & PS, .start = bits & PT,
        .up = bits & PU, .down = bits & PD, .left = bits & PL, .right = bits & PR,
        .a = bits & PA, .x = bits & PX, .l = bits & P_L, .r = bits & P_R } };
    if (p->pads) p->pads(in, 2);
    double t0 = now_ms();
    NsomodFrame f = p->api->frame(&in[0]);
    r->ms = now_ms() - t0;
    if (!f.rgb24 || f.width != W || f.height < 1 || f.height > H) return false;
    r->w = f.width;
    r->h = f.height;
    memset(r->rgb, 0, sizeof r->rgb);
    memcpy(r->rgb, f.rgb24, (size_t)f.width * (size_t)f.height * 3);
    if (p->ram) memcpy(r->ram, p->ram, WRAM);
    r->has_cpu = p->cpu != NULL;
    r->cycles = p->cpu ? *(const unsigned long long *)(p->cpu + 32) : 0;
    if (p->cpu) {
        const uint8_t *c = p->cpu;   /* CpuState: A,X,Y at 0,2,4; D 8; DB 10; PB 11; P 13 */
        r->cpu[0] = (unsigned)(c[0] | c[1] << 8);
        r->cpu[1] = (unsigned)(c[2] | c[3] << 8);
        r->cpu[2] = (unsigned)(c[4] | c[5] << 8);
        r->cpu[3] = c[13];
        r->cpu[4] = 0;               /* PC: not kept between recompiled blocks */
        r->cpu[5] = c[11];
        r->cpu[6] = (unsigned)(c[8] | c[9] << 8);
        r->cpu[7] = c[10];
    }
    /* Snes.apu at 8, Apu.dsp at 8, Dsp.ram (the 128 DSP registers) at 816 */
    p->ppu = (const void *const *)local_symbol(p->so, p->module, "g_ppu");
    const uint8_t *snes = p->snes ? *(const uint8_t *const *)p->snes : NULL;
    const uint8_t *apu = snes ? *(const uint8_t *const *)(snes + 8) : NULL;
    const uint8_t *dsp = apu ? *(const uint8_t *const *)(apu + 8) : NULL;
    r->has_dsp = dsp != NULL;
    if (dsp) memcpy(r->dsp, dsp + 816, 128);
    /* Ppu.cgram starts at the snapshot offset 0x25810 in the Ppu struct
     * (cgram[0x100] @0x25810, oam[0x100] @0x25a10, highOam[0x20] @0x25c10,
     * vram[0x8000] @0x25c30). The old 0x10420 predates the struct growing and
     * pointed into host render state, so the palette compare was meaningless.
     * Verified against the running module: vram@0x25c30 matches Mesen byte-exact. */
    const uint8_t *ppu = p->ppu ? *(const uint8_t *const *)p->ppu : NULL;
    if (ppu) {
        memcpy(r->palette, ppu + 0x25810, 512);
        memcpy(r->oam, ppu + 0x25a10, 288);
        memcpy(r->pregs, ppu, 64);
        if (dump_vram) {
            memcpy(r->vram, ppu + 0x25c30, 0x8000);
            r->has_vram = true;
        }
    }
    r->samples = 0;
    r->sumsq = 0;
    r->peak = 0;
    size_t n;
    while (p->api->audio_pull && (n = p->api->audio_pull(audio, 8192)) > 0) {
        for (size_t i = 0; i < n * 2; i++) {
            int v = audio[i];
            r->sumsq += (double)v * v;
            if (abs(v) > r->peak) r->peak = abs(v);
        }
        if (keep_pcm) {
            r->pcm = realloc(r->pcm, (r->samples + n) * 2 * sizeof *r->pcm);
            if (r->pcm) memcpy(r->pcm + r->samples * 2, audio, n * 2 * sizeof *audio);
        }
        r->samples += n;
        if (n < 8192) break;
    }
    dump_port_trace(p);
    return true;
}

/* ---- the Mesen side ---- */

static void self_dir(char *out, size_t n)
{
    ssize_t len = readlink("/proc/self/exe", out, n - 1);
    if (len <= 0) die("%s", "cannot find this program's folder");
    out[len] = 0;
    char *slash = strrchr(out, '/');
    if (slash) *slash = 0;
}

/* Private copy of Mesen in work/mesen, so its settings.json stays out of the install folder. */
/* Copy the whole Mesen application folder: the Linux apphost is not self-contained and
 * needs Mesen.dll, its runtimeconfig/deps and the managed assemblies beside the executable. */
static void copy_tree(const char *src, const char *dst)
{
    pid_t pid = fork();
    if (pid == 0) {
        execlp("cp", "cp", "-a", src, dst, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        die("cannot copy %s to %s", src, dst);
}

static void mesen_copy(const char *mesen, const char *work, char *exe, size_t n)
{
    char dir[PATH_MAX], dst[PATH_MAX], from[PATH_MAX];
    snprintf(from, sizeof from, "%s", mesen);
    char *slash = strrchr(from, '/');
    if (!slash) die("--mesen needs a path: %s", mesen);
    *slash = 0;
    join(dir, sizeof dir, work, "mesen");
    copy_tree(from, dir);
    join(exe, n, dir, "Mesen");
    /* portable mode reads settings.json beside the binary: WRAM powers on as zeros, like the ports */
    join(dst, sizeof dst, dir, "settings.json");
    FILE *st = fopen(dst, "w");
    if (!st) die("cannot write %s", dst);
    fputs("{\"Snes\":{\"RamPowerOnState\":\"AllZeros\"}}\n", st);
    if (fclose(st) != 0) die("cannot write %s", dst);
}

/* Runs Mesen on rom for frames records; Mesen record r gets input frame r - offset (none before). */
static void run_mesen(const char *mesen, const char *rom, const char *work, const Input *in, int offset,
                      int frames, const char *trace)
{
    char dir[PATH_MAX], path[PATH_MAX], script[PATH_MAX], home[PATH_MAX], exe[PATH_MAX], abs_rom[PATH_MAX];
    if (!realpath(rom, abs_rom)) die("cannot open %s", rom);
    mesen_copy(mesen, work, exe, sizeof exe);
    self_dir(dir, sizeof dir);
    join(path, sizeof path, dir, "snes_oracle.lua");
    char *body = NULL;
    size_t blen = 0;
    FILE *src = fopen(path, "r");
    if (!src) die("cannot read %s", path);
    FILE *mem = open_memstream(&body, &blen);
    char buf[4096];
    size_t k;
    while ((k = fread(buf, 1, sizeof buf, src)) > 0) fwrite(buf, 1, k, mem);
    fclose(src);
    fclose(mem);
    join(script, sizeof script, work, "snes_oracle-run.lua");
    FILE *out = fopen(script, "w");
    if (!out) die("cannot write %s", script);
    fputs("local INPUT = \"", out);
    for (int r = 0; r < frames; r++) {
        int i = r - offset;
        fprintf(out, "%03x", in && i >= 0 && i < in->n ? in->p[i] : 0);
    }
    fprintf(out, "\"\nlocal FRAMES = %d\nDUMP_VRAM = %s\n", frames, dump_vram ? "true" : "false");
    fwrite(body, 1, blen, out);
    free(body);
    if (fclose(out) != 0) die("cannot write %s", script);
    join(home, sizeof home, work, "home");
    mkdir(home, 0755);
    pid_t pid = fork();
    if (pid < 0) die("%s", strerror(errno));
    if (pid == 0) {
        int fd = open(trace, O_WRONLY | O_CREAT | O_TRUNC, 0644), nul = open("/dev/null", O_WRONLY);
        if (fd < 0 || nul < 0) _exit(127);
        dup2(fd, 1);
        dup2(nul, 2);
        setenv("HOME", home, 1);
        unsetenv("DISPLAY");      /* --testrunner is headless; never reach a real display */
        unsetenv("WAYLAND_DISPLAY");
        execl(exe, exe, "--testrunner", "--timeout=86400", abs_rom, script, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "snes_oracle: Mesen failed (status %d); its output is in %s\n", status, trace);
        exit(2);
    }
}

typedef struct { FILE *f; char *line; size_t cap; } Trace;

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f') return (c | 0x20) - 'a' + 10;
    return -1;
}

static int hex_bytes(const char *s, size_t n, uint8_t *out, int max)
{
    int k = 0;
    for (size_t i = 0; i + 1 < n && k < max; i += 2) {
        int hi = hexv(s[i]), lo = hexv(s[i + 1]);
        if (hi < 0 || lo < 0) break;
        out[k++] = (uint8_t)(hi << 4 | lo);
    }
    return k;
}

static PortWrite *pw;
static int npw;

/* The next Mesen record; false at the end. APU port writes are collected in pw. */
static bool trace_next(Trace *t, MRec *r)
{
    bool in = false;
    ssize_t n;
    while ((n = getline(&t->line, &t->cap, t->f)) > 0) {
        char *s = t->line;
        if (s[n - 1] == '\n') s[--n] = 0;
        if (s[0] == 'W' && s[1] == ' ') {
            int fr, port, val;
            if (sscanf(s + 2, "%d %d %d", &fr, &port, &val) == 3) {
                static int cap;
                if (npw == cap) {
                    cap = cap ? cap * 2 : 1024;
                    pw = realloc(pw, (size_t)cap * sizeof *pw);
                    if (!pw) die("%s", "out of memory");
                }
                pw[npw++] = (PortWrite){ (uint8_t)port, (uint8_t)val, fr };
            }
        } else if (s[0] == 'F' && s[1] == ' ') {
            int rec;
            in = sscanf(s + 2, "%d %d %d %d", &rec, &r->w, &r->h, &r->top) == 4 && r->w > 0 && r->h > 0 &&
                 r->w <= MAXW && r->h <= MAXH;
        } else if (!in) continue;
        else if (s[0] == 'E' && n == 1) return true;
        else if (s[0] == 'R' && n == 2 + 2 * WRAM) hex_bytes(s + 2, (size_t)n - 2, r->ram, WRAM);
        else if (s[0] == 'P' && n == 2 + 6 * r->w * r->h) hex_bytes(s + 2, (size_t)n - 2, r->rgb, r->w * r->h * 3);
        else if (s[0] == 'D' && n == 2 + 256) hex_bytes(s + 2, (size_t)n - 2, r->dsp, 128);
        else if (s[0] == 'G' && n == 2 + 1024) hex_bytes(s + 2, (size_t)n - 2, r->palette, 512);
        else if (s[0] == 'O' && n == 2 + 2 * 288) hex_bytes(s + 2, (size_t)n - 2, r->oam, 288);
        else if (s[0] == 'U' && n == 2 + 128) hex_bytes(s + 2, (size_t)n - 2, r->pregs, 64);
        else if (s[0] == 'V' && n == 2 + 2 * 0x8000) {
            hex_bytes(s + 2, (size_t)n - 2, r->vram, 0x8000);
            r->has_vram = true;
        }
        else if (s[0] == 'C')
            sscanf(s + 2, "%u %u %u %u %u %u %u %u %u", &r->cpu[0], &r->cpu[1], &r->cpu[2], &r->cpu[3], &r->cpu[4],
                   &r->cpu[5], &r->cpu[6], &r->cpu[7], &r->cpu[8]);
    }
    return false;
}

static MRec *load_trace(const char *path, int max, int *count)
{
    Trace t = { fopen(path, "r"), NULL, 0 };
    if (!t.f) die("cannot read %s", path);
    MRec *m = calloc((size_t)max, sizeof *m);
    if (!m) die("%s", "out of memory");
    int n = 0;
    while (n < max && trace_next(&t, &m[n])) n++;
    fclose(t.f);
    free(t.line);
    *count = n;
    return m;
}

/* ---- comparison ---- */
static int ram_diffs(const uint8_t *a, const uint8_t *b)
{
    int n = 0;
    for (int i = 0; i < WRAM; i++) n += a[i] != b[i];
    return n;
}

/* Mesen pixel for port pixel (x, y): the port's row y is SNES scanline y + 1; hi-res Mesen
 * pictures (512 wide) are sampled at even columns. */
static const uint8_t *mesen_pixel(const MRec *m, int x, int y)
{
    int row = m->h >= 239 ? y + 7 : y;   /* Mesen 239-line buffer: row 0 is the (blank) line above SNES line 1 */
    if (row < 0) row = 0;
    if (row >= m->h) row = m->h - 1;
    int col = m->w >= 2 * W ? x * 2 : x;
    return &m->rgb[(row * m->w + col) * 3];
}

typedef struct { int diff; double psnr; int fx, fy; } PixDiff;

static PixDiff pixel_diffs(const MRec *m, const PRec *p)
{
    PixDiff d = { 0, 99.0, -1, -1 };
    double se = 0;
    for (int y = 0; y < p->h; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *a = mesen_pixel(m, x, y), *b = &p->rgb[(y * W + x) * 3];
            if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) {
                if (!d.diff) { d.fx = x; d.fy = y; }
                d.diff++;
            }
            for (int c = 0; c < 3; c++) se += ((double)a[c] - b[c]) * ((double)a[c] - b[c]);
        }
    if (se > 0) d.psnr = 10.0 * log10(255.0 * 255.0 * W * p->h * 3 / se);
    return d;
}

static bool picture_blank(const uint8_t *rgb, int n)
{
    for (int i = 1; i < n; i++)
        if (rgb[i * 3] != rgb[0] || rgb[i * 3 + 1] != rgb[1] || rgb[i * 3 + 2] != rgb[2]) return false;
    return true;
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void write_ppm(const char *path, const MRec *m, const PRec *p)
{
    FILE *f = fopen(path, "wb");
    if (!f) die("cannot write %s", path);
    fprintf(f, "P6\n%d %d\n255\n", W * 3 + 2, p->h);
    for (int y = 0; y < p->h; y++) {
        for (int part = 0; part < 3; part++) {
            if (part) fputs("\xff\xff\xff", f);
            for (int x = 0; x < W; x++) {
                const uint8_t *a = mesen_pixel(m, x, y), *b = &p->rgb[(y * W + x) * 3];
                bool same = a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
                if (part == 0) fwrite(a, 1, 3, f);
                else if (part == 1) fwrite(b, 1, 3, f);
                else if (same) fputc(0, f), fputc(0, f), fputc(0, f);
                else fputc(255, f), fputc(0, f), fputc(0, f);
            }
        }
    }
    fclose(f);
}

/* ---- calibration: port frame 0 = Mesen record d, the d whose WRAM matches best ---- */
static int calibrate(Port *port, const char *mesen, const char *rom, const char *work)
{
    enum { K = 60, D = 30 };
    char trace[PATH_MAX];
    static PRec p;
    static uint8_t pram[K][WRAM];
    join(trace, sizeof trace, work, "calibrate.trace");
    npw = 0;
    run_mesen(mesen, rom, work, NULL, 0, K + D, trace);
    int nm;
    MRec *m = load_trace(trace, K + D, &nm);
    port_start(port);
    for (int i = 0; i < K; i++) {
        if (!port_frame(port, 0, &p, false)) die("%s", "the module's frame() failed");
        memcpy(pram[i], p.ram, WRAM);
    }
    port->api->shutdown();
    long best = -1;
    int bd = 0;
    for (int d = 0; d < D && d + K <= nm; d++) {
        long sum = 0;
        for (int i = 0; i < K; i++) sum += ram_diffs(m[d + i].ram, pram[i]);
        if (best < 0 || sum < best) { best = sum; bd = d; }
    }
    printf("offset: port frame 0 = Mesen frame %d (WRAM differs in %ld byte-frames over %d frames)\n", bd, best, K);
    free(m);
    return bd;
}

static const char *const cpu_names[8] = { "A", "X", "Y", "P", "PC", "K", "D", "DBR" };

typedef struct {
    int f, v;
    double d;
} Rank;

static int cmp_rank_desc(const void *a, const void *b)
{
    const Rank *x = a, *y = b;
    return (y->d > x->d) - (y->d < x->d);
}

static void print_worst(const char *what, Rank *r, int n, int k, const char *unit)
{
    qsort(r, (size_t)n, sizeof *r, cmp_rank_desc);
    printf("  worst %s:", what);
    int shown = 0;
    for (int i = 0; i < n && shown < k; i++) {
        if (r[i].d <= 0) break;
        printf("  frame %d (%.4g%s)", r[i].f, r[i].d, unit);
        shown++;
    }
    printf("%s\n", shown ? "" : " none");
}

static int run(int argc, char **argv)
{
    const char *module = argv[0], *rom = argv[1];
    const char *input = argc > 2 && argv[2][0] != '-' ? argv[2] : NULL;
    const char *mesen = "/tmp/mesen2/Mesen", *work = "/tmp/grokbot/snes_oracle/work", *offs = "auto";
    int frames = 200, dump = 0, wram_map = 0, cpu_map = 0, pmap = 0, oam_map = 0, vram_map = 0, ppu_map = 0;
    for (int i = input ? 3 : 2; i < argc; i++) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--dump")) { dump = 1; continue; }
        if (!strcmp(arg, "--wram-map")) { wram_map = 1; continue; }
        if (!strcmp(arg, "--cpu-map")) { cpu_map = 1; continue; }
        if (!strcmp(arg, "--palette-map")) { pmap = 1; continue; }
        if (!strcmp(arg, "--oam-map")) { oam_map = 1; continue; }
        if (!strcmp(arg, "--vram-map")) { vram_map = 1; dump_vram = 1; continue; }
        if (!strcmp(arg, "--vram")) { dump_vram = 1; continue; }
        if (!strcmp(arg, "--ppu-map")) { ppu_map = 1; continue; }
        if (!strcmp(arg, "--dump-all")) { dump = 2; continue; }
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) die("missing value for %s", arg);
        if (!strcmp(arg, "--mesen")) mesen = v;
        else if (!strcmp(arg, "--work")) work = v;
        else if (!strcmp(arg, "--trace-out")) snprintf(trace_path, sizeof trace_path, "%s", v);
        else if (!strcmp(arg, "--frames")) frames = atoi(v);
        else if (!strcmp(arg, "--offset")) offs = v;
        else die("unknown option %s", arg);
        i++;
    }
    if (frames <= 0) die("%s", "--frames must be positive");
    Input in;
    if (!load_input(input, &in, frames)) die("no input frames in %s", input ? input : "memory");
    if (input && frames > in.n) frames = in.n;
    mkdirs(work);
    Port port = { 0 };
    port_open(&port, module, work);
    if (!port.ram) die("%s: no g_ram symbol (not a snescore port, or stripped)", module);
    int offset = strcmp(offs, "auto") ? atoi(offs) : calibrate(&port, mesen, rom, work);
    if (offset < 0) offset = 0;

    char trace[PATH_MAX], logpath[PATH_MAX], dumpdir[PATH_MAX];
    join(trace, sizeof trace, work, "mesen.trace");
    join(logpath, sizeof logpath, work, "frames.csv");
    npw = 0;
    double tm0 = now_ms();
    run_mesen(mesen, rom, work, &in, offset, frames + offset, trace);
    double mesen_ms = now_ms() - tm0;
    int nm;
    MRec *m = load_trace(trace, frames + offset, &nm);
    if (nm < frames + offset) die("%s", "Mesen's trace ended early");
    FILE *log = fopen(logpath, "w");
    if (!log) die("cannot write %s", logpath);
    FILE *pmapf = NULL;
    if (pmap) {
        char ppath[PATH_MAX];
        join(ppath, sizeof ppath, work, "palette_map.txt");
        pmapf = fopen(ppath, "w");
        if (!pmapf) die("cannot write %s", ppath);
    }
    FILE *cmap = NULL;
    if (cpu_map) {
        char cpath[PATH_MAX];
        join(cpath, sizeof cpath, work, "cpu_map.txt");
        cmap = fopen(cpath, "w");
        if (!cmap) die("cannot write %s", cpath);
    }
    FILE *wmap = NULL;
    if (wram_map) {
        char wpath[PATH_MAX];
        join(wpath, sizeof wpath, work, "wram_map.txt");
        wmap = fopen(wpath, "w");
        if (!wmap) die("cannot write %s", wpath);
    }
    FILE *omap = NULL;
    if (oam_map) {
        char opath[PATH_MAX];
        join(opath, sizeof opath, work, "oam_map.txt");
        omap = fopen(opath, "w");
        if (!omap) die("cannot write %s", opath);
    }
    FILE *vmap = NULL;
    if (vram_map) {
        char vpath[PATH_MAX];
        join(vpath, sizeof vpath, work, "vram_map.txt");
        vmap = fopen(vpath, "w");
        if (!vmap) die("cannot write %s", vpath);
    }
    FILE *ppmap = NULL;
    if (ppu_map) {
        char ppath[PATH_MAX];
        join(ppath, sizeof ppath, work, "ppu_map.txt");
        ppmap = fopen(ppath, "w");
        if (!ppmap) die("cannot write %s", ppath);
    }
    fprintf(log, "frame,input,wram_diff_bytes,wram_first,pixels_diff,pixels_pct,psnr_db,dsp_diff_regs,cpu_diff,"
                 "port_ms,audio_samples,audio_rms,audio_peak,mesen_apu_writes,cpu_cycles,cycles_diff,palette_diff_bytes,"
                 "oam_diff_bytes,vram_diff_bytes,ppu_reg_diff_bytes\n");

    PRec *p = calloc((size_t)frames, sizeof *p);
    Rank *rk_px = calloc((size_t)frames, sizeof *rk_px), *rk_ram = calloc((size_t)frames, sizeof *rk_ram);
    Rank *rk_ms = calloc((size_t)frames, sizeof *rk_ms), *rk_dsp = calloc((size_t)frames, sizeof *rk_dsp);
    double *ms = calloc((size_t)frames, sizeof *ms);
    if (!p || !rk_px || !rk_ram || !rk_ms || !rk_dsp || !ms) die("%s", "out of memory");
    port_start(&port);
    printf("%s vs Mesen2, %d frames of %s\n", module, frames, input ? input : "idle input");

    int ram_frames = 0, px_frames = 0, dsp_frames = 0, cpu_frames = 0, pal_frames = 0;
    int oam_frames = 0, vram_frames = 0, ppu_frames = 0, blank_port = 0, blank_mesen = 0;
    int first_pal = -1, first_oam = -1, first_vram = -1, first_ppu = -1;
    long ram_total = 0, px_total = 0;
    int first_ram = -1, first_px = -1, first_dsp = -1, first_cpu = -1, first_cpu_field = -1;
    double psnr_sum = 0, psnr_min = 99;
    int psnr_min_f = -1;
    long samples_total = 0;
    double sumsq_total = 0;
    int peak_all = 0, first_sound_port = -1, first_sound_mesen = -1, silent_port_frames = 0;
    int mesen_kon_frames = 0;
    static const char names[] = "BYSTUDLRAXlr";
    join(dumpdir, sizeof dumpdir, work, "dump");
    if (dump) mkdirs(dumpdir);

    for (int f = 0; f < frames; f++) {
        PRec *r = &p[f];
        if (!port_frame(&port, in.p[f], r, false)) die("%s", "the module's frame() failed");
        const MRec *mr = &m[f + offset];
        int rd = ram_diffs(mr->ram, r->ram), rfirst = -1;
        for (int i = 0; rd && i < WRAM; i++)
            if (mr->ram[i] != r->ram[i]) { rfirst = i; break; }
        PixDiff pd = pixel_diffs(mr, r);
        int dd = 0;
        if (r->has_dsp)
            for (int i = 0; i < 128; i++) dd += mr->dsp[i] != r->dsp[i];
        int pdg = 0;
        for (int i = 0; i < 512; i++) pdg += mr->palette[i] != r->palette[i];
        int od = 0;
        for (int i = 0; i < 288; i++) od += mr->oam[i] != r->oam[i];
        int vd = 0;
        if (r->has_vram && mr->has_vram)
            for (int i = 0; i < 0x8000; i++) vd += mr->vram[i] != r->vram[i];
        int prd = 0;
        for (int i = 0; i < 64; i++) prd += mr->pregs[i] != r->pregs[i];
        int cd = 0, cfirst = -1;
        unsigned long long cycles_diff = r->has_cpu ? (unsigned long long)(mr->cpu[8] - (long long)r->cycles) : 0;
        if (r->has_cpu)
            for (int i = 0; i < 8; i++) {
                if (i == 4) continue;   /* PC */
                unsigned mv = mr->cpu[i], pv = r->cpu[i];
                /* P: bit4=M (A width), bit3=X (X/Y width). Compare only the
                 * architectural width; the other byte is not state. */
                if (i == 0) {
                    if (mr->cpu[3] & 0x04) { mv &= 0xFF; pv &= 0xFF; }
                } else if (i == 1 || i == 2) {
                    if (mr->cpu[3] & 0x08) { mv &= 0xFF; pv &= 0xFF; }
                }
                if (mv != pv) {
                    cd++; if (cfirst < 0) cfirst = i;
                    if (cmap) fprintf(cmap, "%d %s %04x %04x\n", f, cpu_names[i], pv, mv);
                }
            }
        if (rd) {
            ram_frames++; if (first_ram < 0) first_ram = f;
            if (wmap) for (int i = 0; i < WRAM; i++)
                if (mr->ram[i] != r->ram[i]) fprintf(wmap, "%d %05x %02x %02x\n", f, i, r->ram[i], mr->ram[i]);
        }
        ram_total += rd;
        if (pd.diff) { px_frames++; if (first_px < 0) first_px = f; }
        px_total += pd.diff;
        if (dd) { dsp_frames++; if (first_dsp < 0) first_dsp = f; }
        if (pdg) {
            pal_frames++; if (first_pal < 0) first_pal = f;
            if (pmapf) for (int i = 0; i < 256; i++) {
                unsigned pv = (unsigned)r->palette[2*i] | ((unsigned)r->palette[2*i+1] << 8);
                unsigned mv = (unsigned)mr->palette[2*i] | ((unsigned)mr->palette[2*i+1] << 8);
                if (pv != mv) fprintf(pmapf, "%d %03x %04x %04x\n", f, i, pv, mv);
            }
        }
        if (od) {
            oam_frames++; if (first_oam < 0) first_oam = f;
            if (omap) for (int i = 0; i < 288; i++)
                if (mr->oam[i] != r->oam[i]) fprintf(omap, "%d %03x %02x %02x\n", f, i, r->oam[i], mr->oam[i]);
        }
        if (vd) {
            vram_frames++; if (first_vram < 0) first_vram = f;
            if (vmap) for (int i = 0; i < 0x8000; i++)
                if (mr->vram[i] != r->vram[i]) fprintf(vmap, "%d %05x %02x %02x\n", f, i, r->vram[i], mr->vram[i]);
        }
        if (prd) {
            ppu_frames++; if (first_ppu < 0) first_ppu = f;
            if (ppmap) for (int i = 0; i < 64; i++)
                if (mr->pregs[i] != r->pregs[i]) fprintf(ppmap, "%d %02x %02x %02x\n", f, i, r->pregs[i], mr->pregs[i]);
        }
        if (cd) {
            cpu_frames++;
            if (first_cpu < 0) { first_cpu = f; first_cpu_field = cfirst; }
        }
        bool pb = picture_blank(r->rgb, r->w * r->h), mb = true;
        for (int y = 0; y < r->h && mb; y++)
            for (int x = 0; x < W && mb; x++) {
                const uint8_t *a = mesen_pixel(mr, x, y), *b = mesen_pixel(mr, 0, 0);
                mb = a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
            }
        blank_port += pb;
        blank_mesen += mb;
        psnr_sum += pd.psnr;
        if (pd.psnr < psnr_min) { psnr_min = pd.psnr; psnr_min_f = f; }
        double rms = r->samples ? sqrt(r->sumsq / (double)(r->samples * 2)) : 0;
        samples_total += (long)r->samples;
        sumsq_total += r->sumsq;
        if (r->peak > peak_all) peak_all = r->peak;
        if (r->peak > 0) { if (first_sound_port < 0) first_sound_port = f; } else silent_port_frames++;
        /* Mesen: a voice keyed on (KON $4C) or any voice not ended means the DSP is producing sound */
        bool msound = mr->dsp[0x4c] != 0 || (mr->dsp[0x7c] & ~mr->dsp[0x5c]) != 0;
        if (msound) { mesen_kon_frames++; if (first_sound_mesen < 0) first_sound_mesen = f; }
        int mw = 0;
        for (int i = 0; i < npw; i++) mw += pw[i].frame == f + offset;
        char inp[13];
        for (int i = 0; i < 12; i++) inp[i] = in.p[f] & (1 << i) ? names[i] : '.';
        inp[12] = 0;
        fprintf(log, "%d,%s,%d,%d,%d,%.2f,%.2f,%d,%d,%.3f,%zu,%.1f,%d,%d,%llu,%lld,%d,%d,%d,%d\n", f, inp, rd, rfirst, pd.diff,
                100.0 * pd.diff / (double)(W * r->h), pd.psnr, dd, cd, r->ms, r->samples, rms, r->peak, mw,
                r->cycles, (long long)cycles_diff, pdg, od, vd, prd);
        rk_px[f] = (Rank){ f, pd.diff, pd.diff };
        rk_ram[f] = (Rank){ f, rd, rd };
        rk_dsp[f] = (Rank){ f, dd, dd };
        rk_ms[f] = (Rank){ f, 0, r->ms };
        ms[f] = r->ms;
        if (dump == 2 || (dump == 1 && pd.diff)) {
            char path[PATH_MAX], name[64];
            snprintf(name, sizeof name, "frame%05d.ppm", f);
            join(path, sizeof path, dumpdir, name);
            if (dump == 2) write_ppm(path, mr, r);
        }
    }
    port.api->shutdown();
    fclose(log);
    if (wmap) fclose(wmap);
    if (cmap) fclose(cmap);
    if (pmapf) fclose(pmapf);

    /* timing */
    double sum = 0;
    for (int f = 0; f < frames; f++) sum += ms[f];
    qsort(ms, (size_t)frames, sizeof *ms, cmp_double);
    double budget = 1000.0 / port.api->fps;
    int over = 0;
    for (int f = 0; f < frames; f++) over += ms[f] > budget;
    int p95 = (int)ceil(0.95 * frames) - 1;
    if (p95 < 0) p95 = 0;

    printf("summary over %d frames (per-frame log: %s):\n", frames, logpath);
    printf("  WRAM:     %d frame(s) differ, %ld byte-frames", ram_frames, ram_total);
    if (first_ram >= 0) printf(", first frame %d", first_ram);
    printf("\n");
    printf("  picture:  %d of %d frame(s) differ (%d match), %ld pixel-frames; PSNR avg %.2f dB, min %.2f dB (frame %d)\n",
           px_frames, frames, frames - px_frames, px_total, psnr_sum / frames, psnr_min, psnr_min_f);
    printf("            blank frames: port %d, Mesen %d\n", blank_port, blank_mesen);
    printf("  CPU:      %d frame(s) differ (A X Y P K D DBR)", cpu_frames);
    if (first_cpu >= 0) printf(", first frame %d (%s)", first_cpu, cpu_names[first_cpu_field]);
    printf("%s\n", port.cpu ? "" : " [module has no g_cpu: not compared]");
    printf("  palette:  %d frame(s) differ, first frame %d\n", pal_frames, first_pal);
    printf("  OAM:      %d frame(s) differ, first frame %d\n", oam_frames, first_oam);
    printf("  VRAM:     %d frame(s) differ, first frame %d\n", vram_frames, first_vram);
    printf("  PPU regs: %d frame(s) differ, first frame %d\n", ppu_frames, first_ppu);
    printf("  sound:    S-DSP registers differ in %d frame(s)", dsp_frames);
    if (first_dsp >= 0) printf(", first frame %d", first_dsp);
    printf("%s\n", p[0].has_dsp ? "" : " [module DSP not found: not compared]");
    printf("            port audio: %ld sample frames (%.1f per frame, %.0f Hz), RMS %.1f, peak %d, silent frames %d, "
           "first sound frame %d\n", samples_total, (double)samples_total / frames,
           (double)samples_total / frames * port.api->fps, samples_total ? sqrt(sumsq_total / (double)samples_total / 2) : 0,
           peak_all, silent_port_frames, first_sound_port);
    printf("            Mesen: sound active (KON or voices not ended) in %d frame(s), first frame %d; %d CPU->APU port writes\n",
           mesen_kon_frames, first_sound_mesen, npw);
    printf("  timing:   port frame() avg %.3f ms, median %.3f, p95 %.3f, max %.3f ms; frame budget %.3f ms (%.2f fps); "
           "%d frame(s) over budget; %.1f%% of real time\n", sum / frames, ms[frames / 2], ms[p95], ms[frames - 1],
           budget, port.api->fps, over, 100.0 * (sum / frames) / budget);
    printf("            Mesen run incl. trace: %.0f ms\n", mesen_ms);
    print_worst("picture frames", rk_px, frames, 5, " px");
    print_worst("WRAM frames", rk_ram, frames, 5, " bytes");
    print_worst("S-DSP frames", rk_dsp, frames, 5, " regs");
    print_worst("slowest frames", rk_ms, frames, 5, " ms");

    if (dump == 1) {
        qsort(rk_px, (size_t)frames, sizeof *rk_px, cmp_rank_desc);
        for (int i = 0; i < frames && i < 5 && rk_px[i].d > 0; i++) {
            char path[PATH_MAX], name[64];
            snprintf(name, sizeof name, "worst%d_frame%05d.ppm", i + 1, rk_px[i].f);
            join(path, sizeof path, dumpdir, name);
            write_ppm(path, &m[rk_px[i].f + offset], &p[rk_px[i].f]);
        }
        if (frames > 0) {
            char path[PATH_MAX];
            join(path, sizeof path, dumpdir, "last_frame.ppm");
            write_ppm(path, &m[frames - 1 + offset], &p[frames - 1]);
        }
        printf("  dumps:    %s (Mesen | port | diff)\n", dumpdir);
    } else if (dump == 2) printf("  dumps:    %s (Mesen | port | diff)\n", dumpdir);

    bool pass = !ram_frames && !px_frames && !cpu_frames && !dsp_frames && !pal_frames &&
               !oam_frames && !vram_frames && !ppu_frames;
    printf("%s\n", pass ? "PASS: identical to Mesen2" : "FAIL: differs from Mesen2");
    return pass ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "run")) return run(argc - 2, argv + 2);
    fprintf(stderr, "usage: %s run MODULE.so ROM.sfc [INPUT.inp] [--mesen PATH] [--work DIR] [--frames N]\n"
                    "                  [--offset auto|N] [--dump] [--dump-all]\n", argv[0]);
    return 2;
}
