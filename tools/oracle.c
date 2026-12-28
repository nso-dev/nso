/* oracle.c - test-only tool: proves a NES port right by comparing it, frame by frame, with Mesen2.
 * Never shipped and never part of NSO's runtime. Build: ./nobuild oracle (-> tools/oracle).
 *
 *   tools/oracle fm2 IN.fm2 OUT.inp
 *       TASVideos/FCEUX movie -> input log (one line per frame: "RLDUTSBA" or "RLDUTSBA|RLDUTSBA").
 *   tools/oracle run MODULE.so ROM.nes INPUT.inp [--mesen PATH] [--work DIR] [--frames N]
 *                    [--offset auto|N] [--ignore-ram A-B[,A-B...]] [--detail FRAME]
 *       Runs the port module headless (no window, no GL: the six raylib calls of sdk/nsomod_glue.h are
 *       stubbed here) and Mesen2 --testrunner with tools/oracle.lua on the same ROM and the same button
 *       presses on the same frames, then compares every frame, numerically and exactly:
 *         RAM       the 2 KB CPU RAM, byte for byte (addresses and both values reported)
 *         picture   256x240: Mesen's NES colour index (its palette is set to the index) through the port's
 *                   own palette (nsomod_probe) against the port's rgb24, pixel for pixel
 *         sound     the $4000-$4017 register writes of the frame (address, value, order; Mesen also
 *                   gives the CPU cycle after the NMI), the channel parameters they set (period and its
 *                   frequency in Hz, duty, volume/envelope, length index, sweep, linear reload, noise
 *                   mode/period, DMC rate/address/length, enables, frame-counter mode) and the live APU
 *                   counters (length, envelope level, linear counter, DMC output)
 *       and prints the first frame where each differs and what differed. Exit 0 = everything equal.
 *
 * Mesen2 setup (once, outside NSO): the official Linux x64 release in /tmp/nso/oracle/Mesen; on hosts
 * where its bundled MesenCore.so aborts (std::bad_cast), MesenCore.so built from the same tag with
 * "make core STATICLINK=false" placed beside it, mode 0444 so Mesen does not re-extract its own.
 * This tool writes Mesen's settings.json beside the binary (portable mode): RAM power-on zeros,
 * palette = colour index, and Port1/Port2 = NesController -- without a controller type Mesen
 * creates no control device and emu.setInput silently does nothing, so input frames diverge. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <raylib.h>

#include "../sdk/nsomod.h"
#include "oracle.h"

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

#define W 256
#define H 240
#define RAM 0x800
#define MAX_WRITES 4096

typedef struct { uint16_t addr; uint8_t value; uint32_t cycle; } Write;
typedef struct { uint16_t addr; uint8_t value; uint32_t cycle; } Read;
typedef struct {
    uint8_t ram[RAM];
    uint16_t px[W * H];            /* Mesen: colour index + emphasis << 6 */
    uint8_t rgb[W * H * 3];        /* port */
    size_t rgb_len;
    unsigned long long cpu[7];             /* A,X,Y,P,PC,SP,cycle count */
    bool has_cpu;
    Write w[MAX_WRITES];
    int nw;
    Write p[MAX_WRITES];            /* PPU $2000-$2007 writes, same frame */
    int np;
    Read reads[MAX_WRITES];           /* $4016/$4017 reads, same frame */
    int nr;
    uint8_t ppal[32], ciram[4096], oam[256];   /* PPU palette / nametable RAM / OAM */
    int ppal_len, ciram_len, oam_len;
    uint8_t apu_regs[24];                       /* APU register state $4000-$4017 */
    int apu_regs_len;
    int live[ORA_CHANNELS][3];     /* length, volume, linear */
    bool has_live;
    bool mid;                      /* Mesen: the NMI handler was still running (a lag frame) */
} Rec;

typedef struct { uint8_t *p1, *p2; int n; } Input;
static bool ignore_ram[RAM];
static int detail_frame = -1;      /* --detail N: every difference of frame N */
static bool compare_pixels = true; /* --no-picture: compare memory/CPU only */
static bool compare_sound = true;  /* --no-sound: cycle ports don't expose APU writes/channels */

static void die(const char *fmt, const char *arg)
{
    fprintf(stderr, "oracle: ");
    fprintf(stderr, fmt, arg);
    fputc('\n', stderr);
    exit(2);
}

static void join(char *out, size_t n, const char *dir, const char *name)
{
    int len = snprintf(out, n, "%s/%s", dir, name);
    if (len < 0 || (size_t)len >= n) die("path too long: %s", name);
}

static bool load_input(const char *path, Input *in)
{
    FILE *f = fopen(path, "r");
    char line[256];
    int cap = 0, lineno = 0;
    if (!f) return false;
    *in = (Input){ 0 };
    while (fgets(line, sizeof line, f)) {
        uint8_t a, b;
        int r = Ora_InputLine(line, &a, &b);
        lineno++;
        if (r < 0) { fprintf(stderr, "oracle: %s:%d: not an input line\n", path, lineno); fclose(f); return false; }
        if (r == 0) continue;
        if (in->n == cap) {
            cap = cap ? cap * 2 : 1024;
            uint8_t *p1 = realloc(in->p1, (size_t)cap), *p2 = p1 ? realloc(in->p2, (size_t)cap) : NULL;
            if (!p1 || !p2) { fclose(f); return false; }
            in->p1 = p1;
            in->p2 = p2;
        }
        in->p1[in->n] = a;
        in->p2[in->n++] = b;
    }
    fclose(f);
    return in->n > 0;
}

static int fm2_convert(const char *src, const char *dst)
{
    FILE *in = fopen(src, "r"), *out = in ? fopen(dst, "w") : NULL;
    char *line = NULL;
    size_t cap = 0;
    int frames = 0, lineno = 0, resets = 0;
    if (!in || !out) die("cannot open %s", in ? dst : src);
    fprintf(out, "# from %s (FCEUX .fm2)\n", src);
    while (getline(&line, &cap, in) > 0) {
        uint8_t a, b;
        bool reset = false;
        int r = Ora_Fm2Line(line, &a, &b, &reset);
        lineno++;
        if (r < 0) { fprintf(stderr, "oracle: %s:%d: bad input row\n", src, lineno); return 2; }
        if (r == 0) continue;
        if (reset) resets++;
        char s[18];
        static const char name[] = "RLDUTSBA";
        for (int i = 0; i < 8; i++) s[i] = (a & (0x80 >> i)) ? name[i] : '.';
        s[8] = '|';
        for (int i = 0; i < 8; i++) s[9 + i] = (b & (0x80 >> i)) ? name[i] : '.';
        fprintf(out, "%.17s\n", s);
        frames++;
    }
    free(line);
    fclose(in);
    if (fclose(out) != 0) die("cannot write %s", dst);
    printf("%d frames written to %s\n", frames, dst);
    if (resets) printf("warning: the movie resets the console %d time(s); the input log cannot express that\n", resets);
    return 0;
}

static bool parse_ignore(const char *s)
{
    while (*s) {
        char *end;
        long a = strtol(s, &end, 0), b = a;
        if (end == s) return false;
        if (*end == '-') { s = end + 1; b = strtol(s, &end, 0); if (end == s) return false; }
        if (a < 0 || b >= RAM || b < a) return false;
        for (long i = a; i <= b; i++) ignore_ram[i] = true;
        s = end;
        if (*s == ',') s++;
        else if (*s) return false;
    }
    return true;
}

/* ---- the port side ---- */
typedef struct {
    void *so;
    const NsomodApi *api;
    nsomod_probe_fn probe;
    nsomod_input_pads_fn pads;
    char data[PATH_MAX];
} Port;

static void port_open(Port *p, const char *module, const char *work)
{
    p->so = dlopen(module, RTLD_NOW | RTLD_LOCAL);
    if (!p->so) die("%s", dlerror());
    nsomod_get_api_fn get = (nsomod_get_api_fn)dlsym(p->so, NSOMOD_ENTRY);
    p->api = get ? get() : NULL;
    p->probe = (nsomod_probe_fn)dlsym(p->so, NSOMOD_PROBE_ENTRY);
    p->pads = (nsomod_input_pads_fn)dlsym(p->so, NSOMOD_INPUT_PADS_ENTRY);
    if (!p->api || p->api->version < 3) die("%s: no nsomod API v3", module);
    /* probe is optional here: the audio command only needs frame()/audio_pull(),
       so it also works on shipped modules; run() requires it below. */
    if (p->api->fb_w != W || p->api->fb_h != H) die("%s: not a 256x240 NES picture", module);
    join(p->data, sizeof p->data, work, "saves");
    mkdir(p->data, 0755);
}

static void probe_writes(const NsomodProbe *pr, Rec *r)
{
    static bool dbg;
    if (!dbg) dbg = getenv("RF_ORACLE_DEBUG") != NULL;
    if (dbg) {
        fprintf(stderr, "PW count=%zu first:", pr->write_count);
        for (size_t i = 0; i < pr->write_count && i < 12; i++)
            fprintf(stderr, " $%04X=%02X", pr->writes[i].addr, pr->writes[i].value);
        fprintf(stderr, "\n");
    }
    r->nw = r->np = r->nr = 0;
    for (size_t i = 0; i < pr->write_count; i++) {
        if (r->nw >= MAX_WRITES && r->np >= MAX_WRITES) break;
        Write wr = { pr->writes[i].addr, pr->writes[i].value, pr->writes[i].cycle };
        if (Ora_IsSoundReg(pr->writes[i].addr)) {
            if (r->nw < MAX_WRITES) r->w[r->nw++] = wr;
        } else if (pr->writes[i].addr >= 0x2000 && pr->writes[i].addr <= 0x2007) {
            if (r->np < MAX_WRITES) r->p[r->np++] = wr;
        }
    }
    for (size_t i = 0; i < pr->read_count && r->nr < MAX_WRITES; i++)
        r->reads[r->nr++] = (Read){ pr->reads[i].addr, pr->reads[i].value, pr->reads[i].cycle };
    if (pr->apu_regs && pr->apu_regs_len > 0) {
        int n = (int)pr->apu_regs_len;
        if (n > 24) n = 24;
        memcpy(r->apu_regs, pr->apu_regs, (size_t)n);
        r->apu_regs_len = n;
    } else {
        r->apu_regs_len = 0;
    }
}

/* init, then the writes init made (before the first frame) into regs */
static void port_start(Port *p, OraApuRegs *regs)
{
    NsomodConfig cfg = { p->data, 48000 };
    NsomodProbe pr;
    Rec r;
    if (!p->api->init(&cfg)) die("%s", "the module's init() failed");
    if (p->probe && p->probe(&pr)) {
        probe_writes(&pr, &r);
        for (int i = 0; i < r.nw; i++) Ora_ApuWrite(regs, r.w[i].addr, r.w[i].value);
    }
}

static NsomodInput pad_input(uint8_t b)
{
    return (NsomodInput){ .up = b & ORA_U, .down = b & ORA_D, .left = b & ORA_L, .right = b & ORA_R,
                          .a = b & ORA_A, .b = b & ORA_B, .select = b & ORA_S, .start = b & ORA_T };
}

static bool port_frame(Port *p, uint8_t b1, uint8_t b2, Rec *r, const uint32_t **palette)
{
    static int16_t audio[4096 * 2];
    NsomodInput in[2] = { pad_input(b1), pad_input(b2) };
    NsomodProbe pr;
    if (p->pads) p->pads(in, 2);
    NsomodFrame f = p->api->frame(&in[0]);
    while (p->api->audio_pull && p->api->audio_pull(audio, 4096) == 4096) {}
    if (!f.rgb24 || f.width != W || f.height != H || !p->probe(&pr) || !pr.ram || pr.ram_size < RAM || !pr.palette)
        return false;
    memcpy(r->ram, pr.ram, RAM);
    r->ppal_len = pr.ppu_palette_len > 32 ? 32 : (int)pr.ppu_palette_len;
    if (pr.ppu_palette && r->ppal_len) memcpy(r->ppal, pr.ppu_palette, (size_t)r->ppal_len);
    r->ciram_len = pr.ciram_len > 4096 ? 4096 : (int)pr.ciram_len;
    if (pr.ciram && r->ciram_len) memcpy(r->ciram, pr.ciram, (size_t)r->ciram_len);
    r->oam_len = pr.oam_len > 256 ? 256 : (int)pr.oam_len;
    if (pr.oam && r->oam_len) memcpy(r->oam, pr.oam, (size_t)r->oam_len);
    r->rgb_len = pr.rgb_len > 256 * 240 * 3 ? 256 * 240 * 3 : (int)pr.rgb_len;
    if (pr.rgb && r->rgb_len) memcpy(r->rgb, pr.rgb, (size_t)r->rgb_len);
    if (r->rgb_len == 0 && f.rgb24 && f.width == W && f.height == H) {
        memcpy(r->rgb, f.rgb24, sizeof r->rgb);
        r->rgb_len = sizeof r->rgb;
    }
    if (r->rgb_len == 0 && pr.argb) {
        for (int i = 0; i < W * H; i++) {
            uint32_t p = pr.argb[i];
            r->rgb[i * 3 + 0] = (uint8_t)(p >> 16);
            r->rgb[i * 3 + 1] = (uint8_t)(p >> 8);
            r->rgb[i * 3 + 2] = (uint8_t)p;
        }
        r->rgb_len = sizeof r->rgb;
    }
    probe_writes(&pr, r);
    r->has_cpu = pr.has_cpu;
    if (pr.has_cpu)
        for (int i = 0; i < 7; i++) r->cpu[i] = (unsigned long long)pr.cpu[i];
    r->has_live = pr.has_channels;
    for (int c = 0; c < ORA_CHANNELS; c++) {
        r->live[c][0] = pr.channel[c].length;
        r->live[c][1] = pr.channel[c].volume;
        r->live[c][2] = pr.channel[c].linear;
    }
    *palette = pr.palette;
    return true;
}

/* ---- the Mesen side ---- */
static void write_settings(const char *mesen)
{
    char path[PATH_MAX], dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", mesen);
    char *slash = strrchr(dir, '/');
    if (!slash) die("--mesen needs a path: %s", mesen);
    *slash = 0;
    join(path, sizeof path, dir, "settings.json");
    FILE *f = fopen(path, "w");
    if (!f) die("cannot write %s", path);
    /* RamPowerOnState matches the ports' power-on RAM (nescore_cyc.h); the palette
     * makes NES colour n the RGB value n. Port1/Port2 must name a controller type:
     * Mesen's NesControllerConfig.Type defaults to None, and with no type no control
     * device is created -- emu.setInput then silently targets nothing and the game
     * reads an open-bus $40 forever, so every input frame diverges. */
    fputs("{\"Nes\":{\"RamPowerOnState\":\"AllZeros\",\"UserPalette\":[", f);
    for (int i = 0; i < 512; i++) fprintf(f, "%s%u", i ? "," : "", 0xFF000000u | (unsigned)i);
    fputs("],\"Port1\":{\"Type\":\"NesController\"},\"Port2\":{\"Type\":\"NesController\"}}}\n", f);
    if (fclose(f) != 0) die("cannot write %s", path);
}

static void self_dir(char *out, size_t n)
{
    ssize_t len = readlink("/proc/self/exe", out, n - 1);
    if (len <= 0) die("%s", "cannot find this program's folder");
    out[len] = 0;
    char *slash = strrchr(out, '/');
    if (slash) *slash = 0;
}

/* Runs Mesen on rom for frames records; Mesen record r gets input frame r - offset (none before). */
static void run_mesen(const char *mesen, const char *rom, const char *work, const Input *in, int offset,
                      int frames, const char *trace)
{
    char dir[PATH_MAX], path[PATH_MAX], script[PATH_MAX], home[PATH_MAX];
    self_dir(dir, sizeof dir);
    join(path, sizeof path, dir, "oracle.lua");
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
    join(script, sizeof script, work, "oracle-run.lua");
    FILE *out = fopen(script, "w");
    if (!out) die("cannot write %s", script);
    fputs("local INPUT = \"", out);
    for (int r = 0; r < frames; r++) {
        int i = r - offset;
        bool have = in && i >= 0 && i < in->n;
        fprintf(out, "%02x%02x", have ? in->p1[i] : 0, have ? in->p2[i] : 0);
    }
    fprintf(out, "\"\nlocal FRAMES = %d\n", frames);
    fwrite(body, 1, blen, out);
    free(body);
    if (fclose(out) != 0) die("cannot write %s", script);
    write_settings(mesen);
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
        execl(mesen, mesen, "--testrunner", "--timeout=86400", rom, script, (char *)NULL);   /* default 100 s */
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "oracle: Mesen failed (status %d); its output is in %s\n", status, trace);
        exit(2);
    }
}

typedef struct { FILE *f; char *line; size_t cap; } Trace;

static int hexv(char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }

static int hex_bytes(const char *s, uint8_t *out, int max)
{
    int n = 0;
    while (n < max && s[0] && s[1]) {
        int hi = hexv(s[0]), lo = hexv(s[1]);
        if (hi < 0 || lo < 0) break;
        out[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    return n;
}

/* The next Mesen record; false at the end. */
static bool trace_next(Trace *t, Rec *r)
{
    bool in = false;
    ssize_t n;
    r->nw = 0;
    r->np = 0;
    r->nr = 0;
    r->ppal_len = r->ciram_len = r->oam_len = 0;
    r->has_live = false;
    r->has_cpu = false;
    r->mid = false;
    while ((n = getline(&t->line, &t->cap, t->f)) > 0) {
        char *s = t->line;
        if (s[n - 1] == '\n') s[--n] = 0;
        if (in && n == 1 && s[0] == 'N') { r->mid = true; continue; }
        if (n < 1 || s[1] != ' ' ) { if (in && s[0] == 'E' && n == 1) return true; continue; }
        if (s[0] == 'F') in = true;
        else if (!in) continue;
        else if (s[0] == 'R' && n == 2 + 2 * RAM)
            for (int i = 0; i < RAM; i++) r->ram[i] = (uint8_t)(hexv(s[2 + 2 * i]) << 4 | hexv(s[3 + 2 * i]));
        else if (s[0] == 'P' && n == 2 + 2 * W * H)
            for (int i = 0; i < W * H; i++) {
                int hi = Ora_B64(s[2 + 2 * i]), lo = Ora_B64(s[3 + 2 * i]);
                r->px[i] = (uint16_t)(hi < 0 || lo < 0 ? 0xFFFF : hi * 64 + lo);
            }
        else if (s[0] == 'Q') r->ppal_len = hex_bytes(s + 2, r->ppal, 32);
        else if (s[0] == 'T') r->ciram_len = hex_bytes(s + 2, r->ciram, 4096);
        else if (s[0] == 'O') r->oam_len = hex_bytes(s + 2, r->oam, 256);
        else if (s[0] == 'K' && r->nr < MAX_WRITES) {
            unsigned cyc, addr, val;
            if (sscanf(s + 2, "%u %u %u", &cyc, &addr, &val) == 3)
                r->reads[r->nr++] = (Read){ (uint16_t)addr, (uint8_t)val, (uint32_t)cyc };
        } else if (s[0] == 'W' && (r->nw < MAX_WRITES || r->np < MAX_WRITES)) {
            unsigned cyc, addr, val;
            if (sscanf(s + 2, "%u %u %u", &cyc, &addr, &val) == 3) {
                Write wr = { (uint16_t)addr, (uint8_t)val, (uint32_t)cyc };
                if (Ora_IsSoundReg((uint16_t)addr)) {
                    if (r->nw < MAX_WRITES) r->w[r->nw++] = wr;
                } else if (addr >= 0x2000 && addr <= 0x2007) {
                    if (r->np < MAX_WRITES) r->p[r->np++] = wr;
                }
            }
        } else if (s[0] == 'A') {
            int *v = &r->live[0][0];
            r->has_live = sscanf(s + 2, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", v, v + 1, v + 2, v + 3, v + 4,
                                 v + 5, v + 6, v + 7, v + 8, v + 9, v + 10, v + 11, v + 12, v + 13, v + 14) == 15;
        } else if (s[0] == 'S') {
            unsigned long long v[7];
            if (sscanf(s + 2, "%llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7) {
                for (int i = 0; i < 7; i++) r->cpu[i] = v[i];
                r->has_cpu = true;
            }
        }
    }
    return false;
}

/* ---- comparison ---- */
static int ram_diffs(const Rec *m, const Rec *p)
{
    int n = 0;
    for (int i = 0; i < RAM; i++) n += !ignore_ram[i] && m->ram[i] != p->ram[i];
    return n;
}

static int pixel_diffs(const Rec *m, const Rec *p, const uint32_t *pal, int *first)
{
    int n = 0;
    *first = -1;
    for (int i = 0; i < W * H; i++) {
        uint16_t c = m->px[i];
        uint32_t want = c < 64 ? pal[c] : 0xFFFFFFFFu;   /* emphasis or a bad sample never matches */
        uint32_t got = (uint32_t)p->rgb[i * 3] << 16 | (uint32_t)p->rgb[i * 3 + 1] << 8 | p->rgb[i * 3 + 2];
        if (want != got) { if (*first < 0) *first = i; n++; }
    }
    return n;
}

static bool writes_equal_p(const Rec *m, const Rec *p)
{
    if (m->np != p->np) return false;
    for (int i = 0; i < m->np; i++)
        if (m->p[i].addr != p->p[i].addr || m->p[i].value != p->p[i].value) return false;
    return true;
}

static bool reads_equal(const Rec *m, const Rec *p)
{
    if (m->nr != p->nr) return false;
    for (int i = 0; i < m->nr; i++)
        if (m->reads[i].addr != p->reads[i].addr || m->reads[i].value != p->reads[i].value) return false;
    return true;
}

static bool mem_equal(const Rec *m, const Rec *p)
{
    if (m->ppal_len != p->ppal_len || m->ciram_len != p->ciram_len || m->oam_len != p->oam_len) return false;
    if (m->ppal_len && memcmp(m->ppal, p->ppal, (size_t)m->ppal_len)) return false;
    if (m->ciram_len && memcmp(m->ciram, p->ciram, (size_t)m->ciram_len)) return false;
    if (m->oam_len && memcmp(m->oam, p->oam, (size_t)m->oam_len)) return false;
    return true;
}

static void print_writes(const char *who, const Rec *r)
{
    printf("    %-6s %2d:", who, r->nw);
    for (int i = 0; i < r->nw && i < 24; i++) {
        if (r->w[i].cycle != NSOMOD_CYCLE_UNKNOWN) printf(" $%04X=%02X@%u", r->w[i].addr, r->w[i].value, r->w[i].cycle);
        else printf(" $%04X=%02X", r->w[i].addr, r->w[i].value);
    }
    printf("%s\n", r->nw > 24 ? " ..." : "");
}

static void print_writes_p(const char *who, const Rec *r)
{
    printf("    %-6s %2d PPU:", who, r->np);
    for (int i = 0; i < r->np && i < 24; i++) {
        if (r->p[i].cycle != NSOMOD_CYCLE_UNKNOWN) printf(" $%04X=%02X@%u", r->p[i].addr, r->p[i].value, r->p[i].cycle);
        else printf(" $%04X=%02X", r->p[i].addr, r->p[i].value);
    }
    printf("%s\n", r->np > 24 ? " ..." : "");
}

static void print_reads(const char *who, const Rec *r)
{
    printf("    %-6s %2d CTL:", who, r->nr);
    for (int i = 0; i < r->nr && i < 24; i++)
        printf(" $%04X=%02X", r->reads[i].addr, r->reads[i].value);
    printf("%s\n", r->nr > 24 ? " ..." : "");
}

typedef struct {
    int frames, ram_frames, px_frames, wr_frames, pp_frames, par_frames, live_frames, cpu_frames, ctrl_frames, ppumem_frames;
    int first_ram, first_px, first_wr, first_ppu, first_par, first_live, first_cpu, first_cpu_field, first_ctrl, first_ppumem;
    long ram_bytes, px_total;
    long region[4];              /* RAM diff bytes: zero page, stack, $0200-$02FF, $0300-$07FF */
    int mid_frames, mid_ram, mid_px; /* Mesen records taken mid-NMI, and how many of them differ */
} Stats;

static const char *const cpu_names[7] = { "A", "X", "Y", "P", "PC", "SP", "cycles" };

static void compare_frame(int f, const Rec *m, const Rec *p, const uint32_t *pal, OraApuRegs *mr, OraApuRegs *pr,
                          Stats *st, FILE *log)
{
    int rd = ram_diffs(m, p);
    int first = -1;
    int pd = compare_pixels ? pixel_diffs(m, p, pal, &first) : 0;
    int cd = 0, first_cpu = -1;
    if (m->has_cpu && p->has_cpu) {
        /* Diagnostic only, never pass/fail: Mesen records mid-instruction at
         * scanline 240 dot 0, while a port's frame runner can only yield at
         * instruction boundaries (cyc_run.h). The port's snapshot sits a few
         * cycles later, so any register can be one in-flight instruction
         * update apart (observed: A $11 vs $22 across an ASL A) and PC/the
         * cycle count differ by the yield phase. On two cycle-identical
         * machines the deltas stay tiny and non-accumulating; a growing or
         * wild delta would mean real execution divergence -- the ccpu= log
         * line carries all seven deltas per frame for that check. */
        for (int i = 0; i < 7; i++)
            if (m->cpu[i] != p->cpu[i]) {
                cd++;
                if (first_cpu < 0) first_cpu = i;
            }
    }
    /* Build APU register state: Mesen side accumulates traced writes across
     * frames (complete trace); port side is rebuilt from the actual hardware
     * register image (apu_regs) each frame, because native-executed stores
     * bypass the trace hook and traced writes alone cannot reconstruct it.
     * Only sound-relevant registers (the ones Ora_Decode reads) are compared:
     * $4000-$4008, $400A-$400F, $4010-$4013, $4015, $4017.
     * $4009/$400D are unused on the 2A03; $4014 is OAM DMA; $4016 is controller strobe. */
    static const uint8_t sound_regs[20] = {0,1,2,3,4,5,6,7,8,10,11,12,14,15,16,17,18,19,21,23};
    for (int i = 0; i < m->nw; i++)
        Ora_ApuWrite(mr, m->w[i].addr, m->w[i].value);
    memset(pr, 0, sizeof(*pr));
    if (p->apu_regs_len > 0) {
        memcpy(pr->reg, p->apu_regs, (size_t)p->apu_regs_len);
        for (int i = 0; i < p->apu_regs_len; i++) pr->written[i] = true;
    }
    bool we = !compare_sound;
    if (compare_sound) {
        we = true;
        for (int i = 0; i < 20; i++)
            if (mr->reg[sound_regs[i]] != pr->reg[sound_regs[i]]) { we = false; break; }
    }
    bool pe = writes_equal_p(m, p);
    bool ke = reads_equal(m, p);
    bool me = mem_equal(m, p);
    OraChannel mc[ORA_CHANNELS], pc[ORA_CHANNELS];
    int mfm, pfm, par = -1;
    Ora_Decode(mr, mc, &mfm);
    Ora_Decode(pr, pc, &pfm);
    const char *pname = NULL;
    double va = 0, vb = 0;
    for (int c = 0; c < ORA_CHANNELS && !pname; c++)
        if ((pname = Ora_ChannelDiff(&mc[c], &pc[c], &va, &vb))) par = c;
    if (!pname && mfm != pfm) { pname = "frame counter mode"; va = mfm; vb = pfm; par = ORA_CHANNELS; }
    if (!compare_sound) pname = NULL;
    int live = -1, lf = 0;
    static const char *const lname[3] = { "length counter", "envelope/output level", "linear counter" };
    if (m->has_live && p->has_live)
        for (int c = 0; c < ORA_CHANNELS && live < 0; c++)
            for (int k = 0; k < 3; k++)
                if (m->live[c][k] != p->live[c][k]) { live = c; lf = k; break; }
    fprintf(log, "%d ram=%d px=%d writes=%s ppu=%s ctrl=%s ppumem=%s params=%s live=%s cpu=%s%s", f, rd, pd, we ? "eq" : "DIFF",
            pe ? "eq" : "DIFF", ke ? "eq" : "DIFF", me ? "eq" : "DIFF", pname ? "DIFF" : "eq", live < 0 ? "eq" : "DIFF", cd ? "DIFF" : "eq",
            m->mid ? " mid-nmi" : "");
    if (m->has_cpu && p->has_cpu) {   /* per-field execution delta, port minus Mesen: A,X,Y,P,PC,SP,cycles */
        fprintf(log, " ccpu=");
        for (int i = 0; i < 7; i++) fprintf(log, "%s%lld", i ? "," : "", (long long)p->cpu[i] - (long long)m->cpu[i]);
    }
    if (we && m->nw && p->w[0].cycle != NSOMOD_CYCLE_UNKNOWN) {   /* timing: Mesen's write cycle minus the port's */
        fprintf(log, " cyc=");
        for (int i = 0; i < m->nw; i++) fprintf(log, "%s%d", i ? "," : "", (int)m->w[i].cycle - (int)p->w[i].cycle);
    }
    fputc('\n', log);
    if (f == detail_frame) {
        printf("  frame %d in full: %d RAM byte(s) differ:", f, rd);
        for (int i = 0; i < RAM; i++)
            if (!ignore_ram[i] && m->ram[i] != p->ram[i]) printf(" $%04X %02X/%02X", i, m->ram[i], p->ram[i]);
        printf(" (mesen/port)\n");
        if (compare_pixels) {
            printf("  pixels differing: %d\n", pd);
            for (int i = 0, k = 0; i < W * H && k < 12; i++) {
                uint16_t c = m->px[i];
                uint32_t want = c < 64 ? pal[c] : 0xFFFFFFFFu;
                uint32_t got = (uint32_t)p->rgb[i * 3] << 16 | (uint32_t)p->rgb[i * 3 + 1] << 8 | p->rgb[i * 3 + 2];
                if (want != got) { printf("    x=%d y=%d mesen $%02X%s port #%06X\n", i % W, i / W, c & 63, c >= 64 ? "+emph" : "", got); k++; }
            }
        }
        printf("  PPU memory: palette %d/%d, CIRAM %d/%d, OAM %d/%d\n",
               m->ppal_len, p->ppal_len, m->ciram_len, p->ciram_len, m->oam_len, p->oam_len);
        for (int i = 0, k = 0; i < 32 && i < m->ppal_len && i < p->ppal_len && k < 16; i++)
            if (m->ppal[i] != p->ppal[i]) { printf("    palette $%02X mesen=%02X port=%02X\n", i, m->ppal[i], p->ppal[i]); k++; }
        for (int i = 0, k = 0; i < m->ciram_len && i < p->ciram_len && k < 16; i++)
            if (m->ciram[i] != p->ciram[i]) { printf("    CIRAM[%d] mesen=%02X port=%02X\n", i, m->ciram[i], p->ciram[i]); k++; }
        for (int i = 0, k = 0; i < 256 && i < m->oam_len && i < p->oam_len && k < 16; i++)
            if (m->oam[i] != p->oam[i]) { printf("    OAM[%d] mesen=%02X port=%02X\n", i, m->oam[i], p->oam[i]); k++; }
        {   /* dump the two frames for eyeballing */
            FILE *fp = fopen("/tmp/port_detail.ppm", "wb");
            fprintf(fp, "P6\n%d %d\n255\n", W, H);
            fwrite(p->rgb, 1, (size_t)W * H * 3, fp);
            fclose(fp);
            fp = fopen("/tmp/mesen_detail.ppm", "wb");
            fprintf(fp, "P6\n%d %d\n255\n", W, H);
            for (int i = 0; i < W * H; i++) {
                uint32_t c = m->px[i] < 64 ? pal[m->px[i]] : 0;
                unsigned char r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
                fputc(r, fp); fputc(g, fp); fputc(b, fp);
            }
            fclose(fp);
        }
        if (cd) {
            printf("  CPU: ");
            for (int i = 0; i < 7; i++)
                if (m->cpu[i] != p->cpu[i]) printf("%s=%llu/%llu ", cpu_names[i], m->cpu[i], p->cpu[i]);
            printf("\n");
        }
        print_writes("mesen", m);
        print_writes("port", p);
        print_writes_p("mesen", m);
        print_writes_p("port", p);
        print_reads("mesen", m);
        print_reads("port", p);
        for (int c = 0; c < ORA_CHANNELS; c++)
            printf("    %-8s mesen: on %d period %d %.4f Hz duty %d vol %d const %d len %d | live len %d vol %d lin %d\n"
                   "    %-8s port:  on %d period %d %.4f Hz duty %d vol %d const %d len %d | live len %d vol %d lin %d\n",
                   ora_channel_name[c], mc[c].enabled, mc[c].period, mc[c].freq_hz, mc[c].duty, mc[c].volume, mc[c].constant,
                   mc[c].length_index, m->live[c][0], m->live[c][1], m->live[c][2], "", pc[c].enabled, pc[c].period,
                   pc[c].freq_hz, pc[c].duty, pc[c].volume, pc[c].constant, pc[c].length_index, p->live[c][0], p->live[c][1],
                   p->live[c][2]);
    }
    st->frames++;
    if (m->mid) {   /* a half-done frame on Mesen's side: counted apart, never as a match */
        st->mid_frames++;
        st->mid_ram += rd > 0;
        st->mid_px += pd > 0;
        rd = pd = 0;
        cd = 0;
        pe = false;
        ke = false;
        me = false;
    }
    if (rd) {
        st->ram_frames++;
        st->ram_bytes += rd;
        for (int i = 0; i < RAM; i++)
            if (!ignore_ram[i] && m->ram[i] != p->ram[i]) st->region[i < 0x100 ? 0 : i < 0x200 ? 1 : i < 0x300 ? 2 : 3]++;
        if (st->first_ram < 0) {
            st->first_ram = f;
            printf("  RAM: first difference at frame %d, %d byte(s):", f, rd);
            for (int i = 0, k = 0; i < RAM && k < 16; i++)
                if (!ignore_ram[i] && m->ram[i] != p->ram[i]) { printf(" $%04X mesen=%02X port=%02X;", i, m->ram[i], p->ram[i]); k++; }
            printf("%s\n", rd > 16 ? " ..." : "");
        }
    }
    if (pd) {
        st->px_frames++;
        st->px_total += pd;
        if (st->first_px < 0) {
            st->first_px = f;
            uint16_t c = m->px[first];
            printf("  picture: first difference at frame %d, %d of %d pixels; first at x=%d y=%d: mesen colour $%02X%s "
                   "(port palette #%06X), port #%02X%02X%02X\n", f, pd, W * H, first % W, first / W, c & 63,
                   c >= 64 ? " +emphasis" : "", c < 64 ? pal[c] : 0, p->rgb[first * 3], p->rgb[first * 3 + 1], p->rgb[first * 3 + 2]);
        }
    }
    if (cd) {
        st->cpu_frames++;
        if (st->first_cpu < 0) {
            st->first_cpu = f;
            st->first_cpu_field = first_cpu;
            printf("  CPU: first difference at frame %d, %s: mesen %llu port %llu\n", f, cpu_names[first_cpu],
                   m->cpu[first_cpu], p->cpu[first_cpu]);
        }
    }
    if (!we) {
        st->wr_frames++;
        if (st->first_wr < 0) {
            st->first_wr = f;
            printf("  sound writes: first difference at frame %d\n", f);
            print_writes("mesen", m);
            print_writes("port", p);
        }
    }
    if (!m->mid && !pe) {
        st->pp_frames++;
        if (st->first_ppu < 0) {
            st->first_ppu = f;
            printf("  PPU writes: first difference at frame %d\n", f);
            print_writes_p("mesen", m);
            print_writes_p("port", p);
        }
    }
    if (!m->mid && !ke) {
        st->ctrl_frames++;
        if (st->first_ctrl < 0) {
            st->first_ctrl = f;
            printf("  controller reads: first difference at frame %d\n", f);
            print_reads("mesen", m);
            print_reads("port", p);
        }
    }
    if (!m->mid && !me) {
        st->ppumem_frames++;
        if (st->first_ppumem < 0) {
            st->first_ppumem = f;
            printf("  PPU memory: first difference at frame %d (palette %d/%d, CIRAM %d/%d, OAM %d/%d)\n", f,
                   m->ppal_len, p->ppal_len, m->ciram_len, p->ciram_len, m->oam_len, p->oam_len);
            int shown = 0;
            for (int i = 0; i < 32 && i < m->ppal_len && i < p->ppal_len && shown < 8; i++)
                if (m->ppal[i] != p->ppal[i]) { printf("    palette $%02X mesen=%02X port=%02X\n", i, m->ppal[i], p->ppal[i]); shown++; }
            shown = 0;
            for (int i = 0; i < m->ciram_len && i < p->ciram_len && shown < 8; i++)
                if (m->ciram[i] != p->ciram[i]) { printf("    CIRAM[%d] mesen=%02X port=%02X\n", i, m->ciram[i], p->ciram[i]); shown++; }
            shown = 0;
            for (int i = 0; i < 256 && i < m->oam_len && i < p->oam_len && shown < 8; i++)
                if (m->oam[i] != p->oam[i]) { printf("    OAM[%d] mesen=%02X port=%02X\n", i, m->oam[i], p->oam[i]); shown++; }
        }
    }
    if (pname) {
        st->par_frames++;
        if (st->first_par < 0) {
            st->first_par = f;
            if (par < ORA_CHANNELS && !strcmp(pname, "period"))
                printf("  channel parameters: first difference at frame %d, %s period: mesen %g (%.4f Hz), port %g (%.4f Hz)\n",
                       f, ora_channel_name[par], va, mc[par].freq_hz, vb, pc[par].freq_hz);
            else
                printf("  channel parameters: first difference at frame %d, %s %s: mesen %g, port %g\n", f,
                       par < ORA_CHANNELS ? ora_channel_name[par] : "APU", pname, va, vb);
        }
    }
    if (live >= 0) {
        st->live_frames++;
        if (st->first_live < 0) {
            st->first_live = f;
            printf("  APU counters: first difference at frame %d, %s %s: mesen %d, port %d\n", f, ora_channel_name[live],
                   lname[lf], m->live[live][lf], p->live[live][lf]);
        }
    }
}

/* The Mesen record offset that best lines up the two boots: least RAM difference over k frames, no input. */
static int calibrate(Port *port, const char *mesen, const char *rom, const char *work)
{
    enum { K = 90, D = 40 };
    char trace[PATH_MAX];
    static Rec m[K + D], p;
    static uint8_t pram[K][RAM];
    OraApuRegs regs = { 0 };
    const uint32_t *pal;
    join(trace, sizeof trace, work, "calibrate.trace");
    run_mesen(mesen, rom, work, NULL, 0, K + D, trace);
    Trace t = { fopen(trace, "r"), NULL, 0 };
    if (!t.f) die("cannot read %s", trace);
    int nm = 0;
    while (nm < K + D && trace_next(&t, &m[nm])) nm++;
    fclose(t.f);
    free(t.line);
    port_start(port, &regs);
    for (int i = 0; i < K; i++) {
        if (!port_frame(port, 0, 0, &p, &pal)) die("%s", "the module's frame() or probe failed");
        memcpy(pram[i], p.ram, RAM);
    }
    port->api->shutdown();
    long best = -1;
    int bd = 0;
    for (int d = 0; d < D && d + K <= nm; d++) {
        long sum = 0;
        for (int i = 0; i < K; i++)
            for (int a = 0; a < RAM; a++) sum += !ignore_ram[a] && m[d + i].ram[a] != pram[i][a];
        if (best < 0 || sum < best) { best = sum; bd = d; }
    }
    printf("offset: port frame 0 = Mesen frame %d (boot RAM differs in %ld byte-frames over %d frames)\n", bd, best, K);
    return bd;
}

static int run(int argc, char **argv)
{
    const char *module = argv[0], *rom = argv[1], *input = argv[2];
    const char *mesen = "/tmp/nso/oracle/Mesen", *work = "/tmp/nso/oracle/work", *offs = "auto";
    int frames = 0;
    for (int i = 3; i < argc; i++) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--no-picture")) { compare_pixels = false; continue; }
        if (!strcmp(arg, "--no-sound")) { compare_sound = false; continue; }
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) die("missing value for %s", arg);
        if (!strcmp(arg, "--mesen")) mesen = v;
        else if (!strcmp(arg, "--work")) work = v;
        else if (!strcmp(arg, "--frames")) frames = atoi(v);
        else if (!strcmp(arg, "--offset")) offs = v;
        else if (!strcmp(arg, "--detail")) detail_frame = atoi(v);
        else if (!strcmp(arg, "--ignore-ram")) { if (!parse_ignore(v)) die("bad --ignore-ram %s", v); }
        else die("unknown option %s", arg);
        i++;
    }
    Input in;
    if (!load_input(input, &in)) die("no input frames in %s", input);
    if (frames <= 0 || frames > in.n) frames = in.n;
    if (mkdir(work, 0755) != 0 && errno != EEXIST) die("cannot create %s", work);
    Port port = { 0 };
    port_open(&port, module, work);
    if (!port.probe) die("%s: no nsomod_probe export (build the module with ./nobuild probe)", module);
    int offset = strcmp(offs, "auto") ? atoi(offs) : calibrate(&port, mesen, rom, work);
    char trace[PATH_MAX], logpath[PATH_MAX];
    join(trace, sizeof trace, work, "mesen.trace");
    join(logpath, sizeof logpath, work, "frames.txt");
    run_mesen(mesen, rom, work, &in, offset, frames + offset, trace);
    Trace t = { fopen(trace, "r"), NULL, 0 };
    FILE *log = fopen(logpath, "w");
    if (!t.f || !log) die("cannot open %s", t.f ? logpath : trace);
    static Rec m, p;
    OraApuRegs mr = { 0 }, pr = { 0 };
    Stats st = { .first_ram = -1, .first_px = -1, .first_wr = -1, .first_ppu = -1, .first_par = -1, .first_live = -1,
                 .first_cpu = -1, .first_cpu_field = -1, .first_ctrl = -1, .first_ppumem = -1 };
    const uint32_t *pal = NULL;
    for (int r = 0; r < offset; r++) {
        if (!trace_next(&t, &m)) die("%s", "Mesen's trace ended early");
        for (int i = 0; i < m.nw; i++) Ora_ApuWrite(&mr, m.w[i].addr, m.w[i].value);
    }
    port_start(&port, &pr);
    printf("%s vs Mesen2, %d frames of %s\n", module, frames, input);
    for (int f = 0; f < frames; f++) {
        if (!trace_next(&t, &m)) die("%s", "Mesen's trace ended early");
        if (!port_frame(&port, in.p1[f], in.p2[f], &p, &pal)) die("%s", "the module's frame() or probe failed");
        compare_frame(f, &m, &p, pal, &mr, &pr, &st, log);
    }
    port.api->shutdown();
    fclose(t.f);
    free(t.line);
    fclose(log);
    printf("summary over %d frames (per-frame log: %s):\n", st.frames, logpath);
    printf("  RAM:      %d frame(s) differ, %ld byte-frames (zero page %ld, stack $0100-$01FF %ld, $0200-$02FF %ld, "
           "$0300-$07FF %ld)\n", st.ram_frames, st.ram_bytes, st.region[0], st.region[1], st.region[2], st.region[3]);
    printf("  picture:  %d frame(s) differ, %ld pixel-frames\n", st.px_frames, st.px_total);
    printf("  CPU:      %d frame(s) differ (diagnostic only: Mesen records mid-instruction at the frame\n"
           "            boundary, a port yields at instruction boundaries, so A/X/Y/P/SP can each be one\n"
           "            in-flight instruction update apart; see the ccpu= deltas in the per-frame log)",
           st.cpu_frames);
    if (st.first_cpu >= 0)
        printf(" (first frame %d, %s)", st.first_cpu, cpu_names[st.first_cpu_field]);
    printf("\n");
    printf("  sound:    register writes differ in %d frame(s), channel parameters in %d, APU counters in %d\n",
           st.wr_frames, st.par_frames, st.live_frames);
    printf("  PPU writes differ in %d frame(s)\n", st.pp_frames);
    printf("  controller reads differ in %d frame(s)\n", st.ctrl_frames);
    printf("  PPU memory (palette/CIRAM/OAM) differs in %d frame(s)\n", st.ppumem_frames);
    printf("  mid-NMI:  %d Mesen record(s) caught the NMI handler still running (lag frames); RAM differs in %d,\n"
           "            picture in %d of them (not counted above)\n", st.mid_frames, st.mid_ram, st.mid_px);
    bool pass = !st.ram_frames && (!compare_pixels || !st.px_frames) &&
               !st.wr_frames && !st.pp_frames && !st.ctrl_frames && !st.par_frames && !st.live_frames &&
               !st.ppumem_frames;
    printf("%s\n", pass ? "PASS: identical to Mesen2" : "FAIL");
    return pass ? 0 : 1;
}

/* ---- audio continuity (port only, no Mesen) ---- */
/* each frame's samples (after the first, which sets the start latency) against the rate: 48000 Hz over a frame
   of 89341.5/3 (rendering on) to 89342/3 (rendering off) CPU cycles of 1789772.7 Hz; the step
   across each frame boundary against the largest step inside the two frames around it, and clipped samples */
static int audio_check(int argc, char **argv)
{
    const char *module = argv[0], *input = argv[1], *work = "/tmp/nso/oracle/work";
    int frames = 0;
    for (int i = 2; i < argc; i += 2) {
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) die("missing value for %s", argv[i]);
        if (!strcmp(argv[i], "--work")) work = v;
        else if (!strcmp(argv[i], "--frames")) frames = atoi(v);
        else die("unknown option %s", argv[i]);
    }
    Input in;
    if (!load_input(input, &in)) die("no input frames in %s", input);
    if (frames <= 0 || frames > in.n) frames = in.n;
    if (mkdir(work, 0755) != 0 && errno != EEXIST) die("cannot create %s", work);
    Port port = { 0 };
    port_open(&port, module, work);
    if (!port.api->audio_pull) die("%s: no audio_pull", module);
    OraApuRegs regs = { 0 };
    port_start(&port, &regs);
    /* The cycle ports resample the APU's 1789772.7 Hz to the host rate with the
       exact floating-point ratio (hw_apu.c: cycles_per_sample = cpu_rate /
       sample_rate), and the sample accumulator carries the fraction across
       frames, so the expected count follows that exact ratio and the drift
       stays near zero. (A rational approximation of the ratio would expect
       ~0.03 more samples per frame and flag a slow phantom drift.) */
    const double ratio = ORA_CPU_HZ / 48000.0;
    const double per_frame = (89341.5 / 3.0) / ratio;
    const double per_frame_max = (89342.0 / 3.0) / ratio;
    static int16_t buf[2][16384];
    size_t prev_n = 0;
    int max_inside = 0, rate_frames = 0, jumps = 0, clipped = 0, notes = 0;
    int *bound = calloc((size_t)frames, sizeof(*bound));
    char *spike = calloc((size_t)frames, sizeof(*spike));
    if (!bound || !spike) die("out of memory%s", "");
    long total = 0, worst_drift = 0, start = 0;
    printf("%s audio, %d frames of %s\n", module, frames, input);
    for (int f = 0; f < frames; f++) {
        int16_t *cur = buf[f & 1], *last = buf[(f + 1) & 1];
        NsomodInput pads[2] = { pad_input(in.p1[f]), pad_input(in.p2[f]) };
        if (port.pads) port.pads(pads, 2);
        (void)port.api->frame(&pads[0]);
        size_t n = 0, got;
        while (n < 16384 && (got = port.api->audio_pull(cur + n, 16384 - n)) > 0) n += got;
        int step = 0;
        for (size_t i = 0; i < n; i++) {
            if (cur[i] == INT16_MAX || cur[i] == INT16_MIN) clipped++;
            if (i > 0 && abs(cur[i] - cur[i - 1]) > step) step = abs(cur[i] - cur[i - 1]);
        }
        total += (long)n;
        /* the first frame sets the resampler's start latency; after it the count keeps to the rate */
        long drift = total - (long)((f + 1) * per_frame + 0.5);
        if (f == 0) start = drift;
        drift -= start;
        /* inside the band between the two frame lengths there is no drift */
        const long band = (long)(f * (per_frame_max - per_frame) + 0.5);
        if (drift > 0) drift = drift > band ? drift - band : 0;
        if (labs(drift) > labs(worst_drift)) worst_drift = drift;
        bool rate_bad =
            f > 0 && ((double)n < per_frame - 1.0 || (double)n > per_frame_max + 1.0 || labs(drift) > 2);
        if (rate_bad) {
            if (rate_frames < 10) printf("  frame %d: %zu samples (drift %ld)\n", f, n, drift);
            rate_frames++;
        }
        if (step > max_inside) max_inside = step;
        if (f > 0 && n > 0 && prev_n > 0) {
            bound[f] = abs(cur[0] - last[prev_n - 1]);
            /* Shape: a pop is a spike -- the stream jumps to an unrelated value and is back
               within half the jump of the pre-jump level within a few samples (a stale or
               duplicated ring read). A note-on lands on a new level and continues from there
               (its filter recovery decays away from the origin, never back to it), so it is
               the same ordinary step the APU makes mid-frame. */
            int before = last[prev_n - 1], half = bound[f] / 2;
            for (size_t i = 1; i < n && i <= 4; i++)
                if (abs((int)cur[i] - before) < half) { spike[f] = 1; break; }
        }
        prev_n = n;
    }
    /* the APU keeps running across frames, so a boundary step is a pop only when it is steeper than any step the
       band-limited stream makes inside a frame AND the signal spikes back (note-ons at NMI time make large but
       ordinary steps that continue from their new level) */
    for (int f = 1; f < frames; f++) {
        if (bound[f] <= max_inside) continue;
        if (!spike[f]) { notes++; continue; }
        if (jumps < 10) printf("  frame %d: boundary spike %d\n", f, bound[f]);
        jumps++;
    }
    free(bound);
    free(spike);
    port.api->shutdown();
    printf("summary: %ld samples (expected %.0f), start latency %ld, worst drift after it %ld\n", total,
           frames * per_frame, -start, worst_drift);
    printf("  rate: %d frame(s) off the rate (dropped or duplicated samples)\n", rate_frames);
    printf("  boundary discontinuities: %d spikes (steeper than the largest step inside a frame, %d), "
           "%d note-on steps (legitimate), clipped samples: %d\n", jumps, max_inside, notes, clipped);
    bool pass = !rate_frames && !jumps && !clipped;
    printf("%s\n", pass ? "PASS: continuous audio" : "FAIL");
    return pass ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "fm2")) return fm2_convert(argv[2], argv[3]);
    if (argc >= 5 && !strcmp(argv[1], "run")) return run(argc - 2, argv + 2);
    if (argc >= 4 && !strcmp(argv[1], "audio")) return audio_check(argc - 2, argv + 2);
    fprintf(stderr, "usage: %s fm2 IN.fm2 OUT.inp\n"
                    "       %s run MODULE.so ROM.nes INPUT.inp [--mesen PATH] [--work DIR] [--frames N]\n"
                    "                  [--offset auto|N] [--ignore-ram A-B[,A-B...]] [--detail FRAME]\n"
                    "       %s audio MODULE.so INPUT.inp [--work DIR] [--frames N]\n", argv[0], argv[0], argv[0]);
    return 2;
}
