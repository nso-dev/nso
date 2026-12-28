/* systems/snes/verify.c - Automated Mesen2-backed SNES behavior verifier for NSO.
 *
 * Verifies any compiled SNES module (lib<game>mod.so) against Mesen2 on the same
 * deterministic input script, checking rendered output, PPU/CGRAM/OAM/DMA state,
 * audio health, and runtime invariants (0 UNLIFTED / dispatch misses, 0 tier-downs).
 *
 * Usage:
 *   systems/snes/verify <game> [options]
 *   systems/snes/verify --so <module.so> --rom <rom.sfc> [options]
 *   systems/snes/verify --all [options]
 *
 * Options:
 *   --frames N        Frames to run (default: 180)
 *   --mesen PATH      Path to Mesen2 executable (auto-discovered if omitted)
 *   --input FILE      Input script (.inp, 12 chars BYSTUDLRAXlr per frame)
 *   --offset auto|N   Boot-frame alignment offset (default: auto, searches -16..+16)
 *   --max-diff PCT    Max differing pixel % per frame for PASS (default: 1.0)
 *   --tol N           Per-channel RGB tolerance 0..255 (default: 16)
 *
 * Build:
 *   clang -std=c23 -Wall -Wextra -Werror -O2 -rdynamic \
 *     -Isdk -Isystems/snes/runtime/snescore_hw -Isystems/snes/runtime/snescore_hw/snes \
 *     -o systems/snes/verify systems/snes/verify.c -ldl -lm
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <raylib.h>

#include "dma.h"
#include "nsomod.h"
#include "ppu.h"
#include "snes.h"

/* ---- Headless raylib stubs for sdk/nsomod_glue.h (frame() rgb24 is read directly) ---- */
static unsigned char g_stub_pixel[4];
Image GenImageColor(int width, int height, Color color)
{
    (void)color;
    return (Image){g_stub_pixel, width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
}
Texture2D LoadTextureFromImage(Image image)
{
    return (Texture2D){1, image.width, image.height, 1, image.format};
}
void UnloadImage(Image image) { (void)image; }
void UnloadTexture(Texture2D texture) { (void)texture; }
void UpdateTexture(Texture2D texture, const void *pixels) { (void)texture; (void)pixels; }
void SetTextureFilter(Texture2D texture, int filter) { (void)texture; (void)filter; }

/* ---- Constants & types ---- */
constexpr int FB_W = 256;
constexpr int FB_H = 224;
constexpr int FB_PIXELS = FB_W * FB_H;
constexpr int FB_RGB_BYTES = FB_PIXELS * 3;
constexpr int MAX_MESEN_W = 512;
constexpr int MAX_MESEN_H = 240;

enum : uint16_t {
    PAD_B      = 1u << 0,
    PAD_Y      = 1u << 1,
    PAD_SELECT = 1u << 2,
    PAD_START  = 1u << 3,
    PAD_UP     = 1u << 4,
    PAD_DOWN   = 1u << 5,
    PAD_LEFT   = 1u << 6,
    PAD_RIGHT  = 1u << 7,
    PAD_A      = 1u << 8,
    PAD_X      = 1u << 9,
    PAD_L      = 1u << 10,
    PAD_R      = 1u << 11,
};

typedef struct {
    uint8_t inidisp, obsel, bgmode, mosaic;
    uint8_t bgXsc[4];
    uint16_t bgTileAdr;
    uint16_t hScroll[4];
    uint16_t vScroll[4];
    uint8_t screenEnabled[2];
    uint8_t cgwsel, cgadsub, setini;
    uint16_t cgram[256];
    uint16_t oam[256];
    uint8_t highOam[32];
    uint8_t dmaActiveMask;
    uint8_t hdmaActiveMask;
    bool valid;
} PpuSnap;

typedef struct {
    uint8_t rgb[FB_RGB_BYTES];
    PpuSnap ppu;
} PortFrame;

typedef struct {
    uint8_t rgb[FB_RGB_BYTES];
    uint8_t cgram[512];
    uint8_t oam[544];
    int bgMode, forcedBlank, brightness, mainLayers, subLayers, colorMath;
    int hscroll[4], vscroll[4];
    int w, h, top;
} MesenFrame;

typedef struct {
    int diff_pixels;
    double diff_pct;
    double psnr;
    int x0, y0, x1, y1;
} FrameDiff;

typedef struct {
    uint64_t total_frames;
    int active_video_frames;
    double sum_sq;
    int16_t peak;
    uint64_t clipped;
} AudioStats;

typedef struct {
    int frames;
    int tol;
    double max_diff_pct;
    bool offset_auto;
    int fixed_offset;
    const char *mesen_path;
    const char *input_path;
} Options;

static double now_sec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void mkdir_p(const char *path)
{
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool dir_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---- Dynamic game & ROM discovery (matches systems/snes/build.c) ---- */
static const struct { const char *game; const char *folder; } ROM_ALIASES[] = {
    {"magicalquestmickey", "MagicalQuestStarringMickeyMouse"},
    {"tmntiv", "TeenageMutantNinjaTurtlesIV"},
    {"tmnttf", "TeenageMutantNinjaTurtlesTournamentFighters"},
    {"yoshisisland", "SuperMarioWorld2YoshisIsland"},
    {"yuyu", "YuYuHakushoFinal"},
};

static void normalize_str(const char *src, char *dst, size_t cap)
{
    size_t n = 0;
    for (; *src != '\0' && n + 1 < cap; src++) {
        if (isalnum((unsigned char)*src)) {
            dst[n++] = (char)tolower((unsigned char)*src);
        }
    }
    dst[n] = '\0';
}

static bool is_rom_ext(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot == nullptr) return false;
    static const char *const exts[] = {".sfc", ".smc", ".fig", ".swc"};
    for (size_t i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        if (strcasecmp(dot, exts[i]) == 0) return true;
    }
    return false;
}

static bool find_rom_in_folder(const char *roms_root, const char *folder, char *out, size_t cap)
{
    char dirpath[PATH_MAX];
    snprintf(dirpath, sizeof dirpath, "%s/%s", roms_root, folder);
    DIR *d = opendir(dirpath);
    if (d == nullptr) return false;

    char norm_folder[256];
    normalize_str(folder, norm_folder, sizeof norm_folder);
    size_t flen = strlen(norm_folder);

    char best[NAME_MAX + 1] = {};
    bool best_prefix = false;
    size_t best_len = 0;

    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.' || !is_rom_ext(ent->d_name)) continue;
        char stem[256];
        normalize_str(ent->d_name, stem, sizeof stem);
        bool prefix = strncmp(stem, norm_folder, flen) == 0;
        size_t len = strlen(stem);
        if (best[0] == '\0' || (prefix && !best_prefix) ||
            (prefix == best_prefix && (len < best_len || (len == best_len && strcmp(ent->d_name, best) < 0)))) {
            snprintf(best, sizeof best, "%s", ent->d_name);
            best_prefix = prefix;
            best_len = len;
        }
    }
    closedir(d);

    if (best[0] == '\0') return false;
    snprintf(out, cap, "%s/%s", dirpath, best);
    return true;
}

static bool match_rom_for_game(const char *roms_root, const char *game, char *out, size_t cap)
{
    for (size_t i = 0; i < sizeof ROM_ALIASES / sizeof ROM_ALIASES[0]; i++) {
        if (strcmp(game, ROM_ALIASES[i].game) == 0) {
            if (find_rom_in_folder(roms_root, ROM_ALIASES[i].folder, out, cap)) return true;
        }
    }

    DIR *d = opendir(roms_root);
    if (d == nullptr) return false;

    char folders[512][NAME_MAX + 1];
    size_t nfolders = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && nfolders < 512) {
        if (ent->d_name[0] == '.') continue;
        char full[PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", roms_root, ent->d_name);
        if (dir_exists(full)) {
            snprintf(folders[nfolders++], NAME_MAX + 1, "%s", ent->d_name);
        }
    }
    closedir(d);

    char ngame[256];
    normalize_str(game, ngame, sizeof ngame);
    size_t glen = strlen(ngame);

    for (int pass = 0; pass < 3; pass++) {
        int hits = 0;
        const char *hit = nullptr;
        for (size_t i = 0; i < nfolders; i++) {
            char nf[256];
            normalize_str(folders[i], nf, sizeof nf);
            bool match = false;
            if (pass == 0) match = strcmp(nf, ngame) == 0;
            else if (pass == 1) match = strncmp(nf, ngame, glen) == 0;
            else match = strstr(nf, ngame) != nullptr;
            if (match) {
                hits++;
                hit = folders[i];
            }
        }
        if (hits == 1 && hit != nullptr) {
            return find_rom_in_folder(roms_root, hit, out, cap);
        }
    }
    return false;
}

static bool find_mesen(const char *explicit_path, char *out, size_t cap)
{
    if (explicit_path != nullptr && explicit_path[0] != '\0') {
        if (file_exists(explicit_path)) {
            snprintf(out, cap, "%s", explicit_path);
            return true;
        }
        return false;
    }

    const char *env = getenv("MESEN_BIN");
    if (env != nullptr && file_exists(env)) {
        snprintf(out, cap, "%s", env);
        return true;
    }

    static const char *const candidates[] = {
        "/tmp/mesen2/Mesen",
        ".scratch/full600/mesen/Mesen",
        ".scratch/full120/mesen/Mesen",
    };
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++) {
        if (file_exists(candidates[i])) {
            snprintf(out, cap, "%s", candidates[i]);
            return true;
        }
    }

    DIR *d = opendir(".scratch");
    if (d != nullptr) {
        struct dirent *ent;
        while ((ent = readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            char probe[PATH_MAX];
            snprintf(probe, sizeof probe, ".scratch/%s/mesen/Mesen", ent->d_name);
            if (file_exists(probe)) {
                snprintf(out, cap, "%s", probe);
                closedir(d);
                return true;
            }
        }
        closedir(d);
    }
    return false;
}

/* ---- Deterministic input script ---- */
static uint16_t parse_pad_line(const char *s)
{
    static constexpr char order[13] = "BYSTUDLRAXlr";
    uint16_t bits = 0;
    for (int i = 0; i < 12 && s[i] != '\0' && s[i] != '\n' && s[i] != '|'; i++) {
        if (s[i] == order[i]) bits |= (uint16_t)(1u << i);
    }
    return bits;
}

static uint16_t *build_input_script(const char *path, int frames)
{
    uint16_t *in = calloc((size_t)frames, sizeof(uint16_t));
    if (in == nullptr) abort();

    if (path != nullptr) {
        FILE *f = fopen(path, "r");
        if (f == nullptr) {
            fprintf(stderr, "verify: cannot open input file %s: %s\n", path, strerror(errno));
            free(in);
            return nullptr;
        }
        char line[256];
        int n = 0;
        while (n < frames && fgets(line, sizeof line, f) != nullptr) {
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            in[n++] = parse_pad_line(line);
        }
        fclose(f);
        return in;
    }

    for (int f = 0; f < frames; f++) {
        uint16_t bits = 0;
        if ((f >= 60 && f < 65) || (f >= 90 && f < 95) || (f >= 120 && f < 125)) {
            bits |= PAD_START;
        }
        if (f >= 140 && f < 160) bits |= PAD_RIGHT;
        if (f >= 160 && f < 180) bits |= (PAD_RIGHT | PAD_B);
        in[f] = bits;
    }
    return in;
}

static NsomodInput bits_to_nsomod(uint16_t b)
{
    return (NsomodInput){
        .b      = (b & PAD_B) != 0,
        .y      = (b & PAD_Y) != 0,
        .select = (b & PAD_SELECT) != 0,
        .start  = (b & PAD_START) != 0,
        .up     = (b & PAD_UP) != 0,
        .down   = (b & PAD_DOWN) != 0,
        .left   = (b & PAD_LEFT) != 0,
        .right  = (b & PAD_RIGHT) != 0,
        .a      = (b & PAD_A) != 0,
        .x      = (b & PAD_X) != 0,
        .l      = (b & PAD_L) != 0,
        .r      = (b & PAD_R) != 0,
    };
}

/* ---- Mesen2 streaming capture ---- */
static inline int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int decode_hex(const char *s, uint8_t *out, int max_bytes)
{
    int n = 0;
    while (n < max_bytes && s[0] != '\0' && s[1] != '\0') {
        int hi = hex_nibble(s[0]);
        int lo = hex_nibble(s[1]);
        if (hi < 0 || lo < 0) break;
        out[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    return n;
}

static bool run_mesen_capture(const char *mesen_bin, const char *rom_path,
                              const uint16_t *inputs, int nframes,
                              const char *workdir, MesenFrame *out_frames)
{
    char lua_path[PATH_MAX];
    snprintf(lua_path, sizeof lua_path, "%s/oracle.lua", workdir);
    FILE *lf = fopen(lua_path, "w");
    if (lf == nullptr) return false;

    fprintf(lf, "local IN = {\n");
    for (int i = 0; i < nframes; i++) {
        fprintf(lf, "  [%d] = %u,\n", i, (unsigned)inputs[i]);
    }
    fprintf(lf, "}\n");
    fprintf(lf,
        "local hex = {}\n"
        "for i = 0, 255 do hex[i] = string.format('%%02x', i) end\n"
        "local frame = 0\n"
        "local concat = table.concat\n"
        "local read = emu.read\n"
        "local memCG = emu.memType.snesCgRam\n"
        "local memOAM = emu.memType.snesSpriteRam\n"
        "emu.addEventCallback(function()\n"
        "  local b = IN[frame] or 0\n"
        "  emu.setInput({\n"
        "    b=(b&1)~=0, y=(b&2)~=0, select=(b&4)~=0, start=(b&8)~=0,\n"
        "    up=(b&16)~=0, down=(b&32)~=0, left=(b&64)~=0, right=(b&128)~=0,\n"
        "    a=(b&256)~=0, x=(b&512)~=0, l=(b&1024)~=0, r=(b&2048)~=0\n"
        "  }, 0)\n"
        "end, emu.eventType.inputPolled)\n"
        "emu.addEventCallback(function()\n"
        "  local buf = emu.getScreenBuffer()\n"
        "  local sz = emu.getScreenSize()\n"
        "  local top = sz.height >= 239 and 0 or 1\n"
        "  print(string.format('F %%d %%d %%d %%d', frame, sz.width, sz.height, top))\n"
        "  local px = {}\n"
        "  for k = 1, #buf do\n"
        "    local p = buf[k]\n"
        "    px[k] = hex[(p >> 16) & 255] .. hex[(p >> 8) & 255] .. hex[p & 255]\n"
        "  end\n"
        "  print('P ' .. concat(px))\n"
        "  local cg = {}\n"
        "  for i = 0, 511 do cg[i + 1] = hex[read(i, memCG)] end\n"
        "  print('G ' .. concat(cg))\n"
        "  local oam = {}\n"
        "  for i = 0, 543 do oam[i + 1] = hex[read(i, memOAM)] end\n"
        "  print('O ' .. concat(oam))\n"
        "  local s = emu.getState()\n"
        "  print(string.format('S %%d %%d %%d %%d %%d %%d %%d %%d %%d %%d %%d %%d %%d %%d',\n"
        "    s['ppu.bgMode'] or 0, s['ppu.forcedBlank'] and 1 or 0,\n"
        "    s['ppu.screenBrightness'] or 0, s['ppu.mainScreenLayers'] or 0,\n"
        "    s['ppu.subScreenLayers'] or 0, s['ppu.colorMathEnabled'] or 0,\n"
        "    s['ppu.layers[0].hscroll'] or 0, s['ppu.layers[0].vscroll'] or 0,\n"
        "    s['ppu.layers[1].hscroll'] or 0, s['ppu.layers[1].vscroll'] or 0,\n"
        "    s['ppu.layers[2].hscroll'] or 0, s['ppu.layers[2].vscroll'] or 0,\n"
        "    s['ppu.layers[3].hscroll'] or 0, s['ppu.layers[3].vscroll'] or 0))\n"
        "  frame = frame + 1\n"
        "  if frame >= %d then emu.stop(0) end\n"
        "end, emu.eventType.endFrame)\n",
        nframes);
    fclose(lf);

    int pipefd[2];
    if (pipe(pipefd) != 0) return false;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return false;
    }
    if (pid == 0) {
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pipefd[0]);
        close(pipefd[1]);
        execl(mesen_bin, mesen_bin, "--testrunner", rom_path, lua_path, (char *)nullptr);
        _exit(127);
    }
    close(pipefd[1]);

    FILE *fp = fdopen(pipefd[0], "r");
    if (fp == nullptr) {
        close(pipefd[0]);
        waitpid(pid, nullptr, 0);
        return false;
    }

    uint8_t *raw_rgb = malloc((size_t)MAX_MESEN_W * MAX_MESEN_H * 3);
    char *line = nullptr;
    size_t cap = 0;
    int cur = -1;
    int got = 0;

    while (getline(&line, &cap, fp) > 0) {
        if (line[0] == 'F' && line[1] == ' ') {
            int f = 0, w = 0, h = 0, top = 0;
            if (sscanf(line + 2, "%d %d %d %d", &f, &w, &h, &top) == 4 && f >= 0 && f < nframes) {
                cur = f;
                out_frames[cur].w = w;
                out_frames[cur].h = h;
                out_frames[cur].top = top;
                if (f + 1 > got) got = f + 1;
            }
        } else if (cur >= 0 && line[0] == 'P' && line[1] == ' ') {
            MesenFrame *mf = &out_frames[cur];
            int w = mf->w > MAX_MESEN_W ? MAX_MESEN_W : mf->w;
            int h = mf->h > MAX_MESEN_H ? MAX_MESEN_H : mf->h;
            decode_hex(line + 2, raw_rgb, w * h * 3);
            memset(mf->rgb, 0, FB_RGB_BYTES);
            int sx = (w >= 512) ? 2 : 1;
            int sy = (h >= 448) ? 2 : 1;
            for (int y = 0; y < FB_H; y++) {
                int my = (y + 1 - mf->top) * sy;
                if (my < 0 || my >= h) continue;
                for (int x = 0; x < FB_W; x++) {
                    int mx = x * sx;
                    if (mx >= w) continue;
                    const uint8_t *src = raw_rgb + ((size_t)my * (size_t)w + (size_t)mx) * 3;
                    uint8_t *dst = mf->rgb + ((size_t)y * FB_W + (size_t)x) * 3;
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                }
            }
        } else if (cur >= 0 && line[0] == 'G' && line[1] == ' ') {
            decode_hex(line + 2, out_frames[cur].cgram, 512);
        } else if (cur >= 0 && line[0] == 'O' && line[1] == ' ') {
            decode_hex(line + 2, out_frames[cur].oam, 544);
        } else if (cur >= 0 && line[0] == 'S' && line[1] == ' ') {
            MesenFrame *mf = &out_frames[cur];
            sscanf(line + 2, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &mf->bgMode, &mf->forcedBlank, &mf->brightness,
                   &mf->mainLayers, &mf->subLayers, &mf->colorMath,
                   &mf->hscroll[0], &mf->vscroll[0],
                   &mf->hscroll[1], &mf->vscroll[1],
                   &mf->hscroll[2], &mf->vscroll[2],
                   &mf->hscroll[3], &mf->vscroll[3]);
        }
    }

    free(line);
    free(raw_rgb);
    fclose(fp);
    int status = 0;
    waitpid(pid, &status, 0);
    unlink(lua_path);
    return got >= nframes;
}

/* ---- Port runner ---- */
static void capture_ppu_snap(Ppu *ppu, Snes *snes, PpuSnap *snap)
{
    memset(snap, 0, sizeof *snap);
    if (ppu == nullptr) return;
    snap->valid = true;
    snap->inidisp = ppu->inidisp;
    snap->obsel = ppu->obsel;
    snap->bgmode = ppu->bgmode;
    snap->mosaic = ppu->mosaic;
    memcpy(snap->bgXsc, ppu->bgXsc, sizeof snap->bgXsc);
    snap->bgTileAdr = ppu->bgTileAdr;
    memcpy(snap->hScroll, ppu->hScroll, sizeof snap->hScroll);
    memcpy(snap->vScroll, ppu->vScroll, sizeof snap->vScroll);
    memcpy(snap->screenEnabled, ppu->screenEnabled, sizeof snap->screenEnabled);
    snap->cgwsel = ppu->cgwsel;
    snap->cgadsub = ppu->cgadsub;
    snap->setini = ppu->setini;
    memcpy(snap->cgram, ppu->cgram, sizeof snap->cgram);
    memcpy(snap->oam, ppu->oam, sizeof snap->oam);
    memcpy(snap->highOam, ppu->highOam, sizeof snap->highOam);
    if (snes != nullptr && snes->dma != nullptr) {
        for (int ch = 0; ch < 8; ch++) {
            if (snes->dma->channel[ch].dmaActive) snap->dmaActiveMask |= (uint8_t)(1u << ch);
            if (snes->dma->channel[ch].hdmaActive) snap->hdmaActiveMask |= (uint8_t)(1u << ch);
        }
    }
}

typedef struct {
    uint64_t tier_downs;
    uint64_t native_dispatches;
    uint64_t dispatch_misses;
    unsigned fallbacks;
    AudioStats audio;
    double elapsed_sec;
} PortRunStats;

static bool run_port_capture(const char *so_path, const uint16_t *inputs, int nframes,
                             const char *workdir, PortFrame *out_frames, PortRunStats *stats)
{
    memset(stats, 0, sizeof *stats);

    void *so = dlopen(so_path, RTLD_NOW | RTLD_GLOBAL);
    if (so == nullptr) {
        fprintf(stderr, "verify: dlopen(%s) failed: %s\n", so_path, dlerror());
        return false;
    }

    nsomod_get_api_fn get_api = (nsomod_get_api_fn)dlsym(so, NSOMOD_ENTRY);
    if (get_api == nullptr) {
        fprintf(stderr, "verify: %s missing %s\n", so_path, NSOMOD_ENTRY);
        dlclose(so);
        return false;
    }

    const NsomodApi *api = get_api();
    char savedir[PATH_MAX];
    snprintf(savedir, sizeof savedir, "%s/save", workdir);
    mkdir_p(savedir);

    NsomodConfig cfg = {.data_path = savedir, .sample_rate = 48000};
    if (!api->init(&cfg)) {
        fprintf(stderr, "verify: %s init() failed\n", so_path);
        dlclose(so);
        return false;
    }

    Ppu **g_ppu_ptr = (Ppu **)dlsym(RTLD_DEFAULT, "g_ppu");
    Snes **g_snes_ptr = (Snes **)dlsym(RTLD_DEFAULT, "g_snes");
    uint64_t (*fn_tier_hits)(void) = (uint64_t (*)(void))dlsym(RTLD_DEFAULT, "interp_tier_hit_count");
    void (*fn_disp_totals)(uint64_t *, uint64_t *) =
        (void (*)(uint64_t *, uint64_t *))dlsym(RTLD_DEFAULT, "cpu_dispatch_found_totals");
    unsigned (*fn_fallbacks)(void) = (unsigned (*)(void))dlsym(RTLD_DEFAULT, "snesrecomp_execution_fallback_count");

    int16_t pcm[4096 * 2];
    double t0 = now_sec();

    for (int f = 0; f < nframes; f++) {
        NsomodInput pad = bits_to_nsomod(inputs[f]);
        NsomodFrame fr = api->frame(&pad);

        memset(out_frames[f].rgb, 0, FB_RGB_BYTES);
        if (fr.rgb24 != nullptr && fr.width > 0 && fr.height > 0) {
            int cw = fr.width < FB_W ? fr.width : FB_W;
            int ch = fr.height < FB_H ? fr.height : FB_H;
            for (int y = 0; y < ch; y++) {
                memcpy(out_frames[f].rgb + (size_t)y * FB_W * 3,
                       fr.rgb24 + (size_t)y * (size_t)fr.width * 3,
                       (size_t)cw * 3);
            }
        }

        Ppu *ppu = (g_ppu_ptr != nullptr) ? *g_ppu_ptr : nullptr;
        Snes *snes = (g_snes_ptr != nullptr) ? *g_snes_ptr : nullptr;
        capture_ppu_snap(ppu, snes, &out_frames[f].ppu);

        if (api->audio_pull != nullptr) {
            size_t got = api->audio_pull(pcm, 4096);
            int ch = api->channels > 0 ? api->channels : 2;
            bool nonzero = false;
            for (size_t i = 0; i < got * (size_t)ch; i++) {
                int16_t s = pcm[i];
                int32_t a = s < 0 ? -(int32_t)s : (int32_t)s;
                if (a > 0) nonzero = true;
                if (a > stats->audio.peak) stats->audio.peak = (int16_t)(a > 32767 ? 32767 : a);
                if (a >= 32760) stats->audio.clipped++;
                stats->audio.sum_sq += (double)s * (double)s;
            }
            stats->audio.total_frames += got;
            if (nonzero) stats->audio.active_video_frames++;
        }
    }

    stats->elapsed_sec = now_sec() - t0;
    if (fn_tier_hits != nullptr) stats->tier_downs = fn_tier_hits();
    if (fn_disp_totals != nullptr) fn_disp_totals(&stats->native_dispatches, &stats->dispatch_misses);
    if (fn_fallbacks != nullptr) stats->fallbacks = fn_fallbacks();

    if (api->shutdown != nullptr) api->shutdown();
    dlclose(so);
    return true;
}

/* ---- Comparison & diagnostics ---- */
static bool frame_is_blank(const uint8_t *rgb)
{
    for (int i = 0; i < FB_RGB_BYTES; i++) {
        if (rgb[i] > 4) return false;
    }
    return true;
}

static FrameDiff diff_frames(const uint8_t *ref_rgb, const uint8_t *port_rgb, int tol)
{
    FrameDiff d = {.x0 = FB_W, .y0 = FB_H, .x1 = -1, .y1 = -1};
    double mse_sum = 0.0;

    for (int y = 0; y < FB_H; y++) {
        for (int x = 0; x < FB_W; x++) {
            size_t off = ((size_t)y * FB_W + (size_t)x) * 3;
            int dr = (int)ref_rgb[off + 0] - (int)port_rgb[off + 0];
            int dg = (int)ref_rgb[off + 1] - (int)port_rgb[off + 1];
            int db = (int)ref_rgb[off + 2] - (int)port_rgb[off + 2];
            mse_sum += (double)(dr * dr + dg * dg + db * db);
            if (abs(dr) > tol || abs(dg) > tol || abs(db) > tol) {
                d.diff_pixels++;
                if (x < d.x0) d.x0 = x;
                if (x > d.x1) d.x1 = x;
                if (y < d.y0) d.y0 = y;
                if (y > d.y1) d.y1 = y;
            }
        }
    }

    d.diff_pct = 100.0 * (double)d.diff_pixels / (double)FB_PIXELS;
    double mse = mse_sum / (double)FB_RGB_BYTES;
    d.psnr = (mse <= 1e-9) ? 99.9 : 10.0 * log10((255.0 * 255.0) / mse);
    return d;
}

static int find_best_offset(const MesenFrame *m, const PortFrame *p, int nframes, int tol)
{
    int best_off = 0;
    double best_score = 1e9;

    for (int off = -16; off <= 16; off++) {
        double sum = 0.0;
        int cnt = 0;
        for (int f = 0; f < nframes && cnt < 30; f++) {
            int mf = f + off;
            if (mf < 0 || mf >= nframes) continue;
            if (frame_is_blank(m[mf].rgb) && frame_is_blank(p[f].rgb)) continue;
            FrameDiff d = diff_frames(m[mf].rgb, p[f].rgb, tol);
            sum += d.diff_pct;
            cnt++;
        }
        double score = (cnt > 0) ? (sum / (double)cnt) : 100.0;
        if (score < best_score - 1e-6 || (fabs(score - best_score) < 1e-6 && abs(off) < abs(best_off))) {
            best_score = score;
            best_off = off;
        }
    }
    return best_off;
}

static void print_divergence_diagnostics(int port_f, int mesen_f, const FrameDiff *d,
                                         const MesenFrame *m, const PortFrame *p)
{
    printf("  First divergent frame: port=%d (mesen=%d)\n", port_f, mesen_f);
    printf("    Pixels differing: %d / %d (%.2f%%), PSNR=%.2f dB, bbox=(%d,%d)-(%d,%d)\n",
           d->diff_pixels, FB_PIXELS, d->diff_pct, d->psnr, d->x0, d->y0, d->x1, d->y1);

    if (!p->ppu.valid) {
        printf("    PPU state: unavailable (g_ppu symbol not resolved)\n");
        return;
    }

    const PpuSnap *ps = &p->ppu;
    printf("    PPU (port vs mesen): mode=%u/%d blank=%u/%d bright=%u/%d TM=%02X/%02X TS=%02X/%02X math=%02X/%02X OBSEL=%02X SETINI=%02X\n",
           (unsigned)(ps->bgmode & 7u), m->bgMode,
           (unsigned)((ps->inidisp >> 7) & 1u), m->forcedBlank,
           (unsigned)(ps->inidisp & 0x0Fu), m->brightness,
           ps->screenEnabled[0], m->mainLayers,
           ps->screenEnabled[1], m->subLayers,
           ps->cgadsub & 0x3Fu, m->colorMath,
           ps->obsel, ps->setini);

    printf("    BG scroll (port vs mesen): ");
    for (int bg = 0; bg < 4; bg++) {
        uint16_t map_adr = (uint16_t)((ps->bgXsc[bg] & 0xFCu) << 8);
        uint16_t tile_adr = (uint16_t)(((ps->bgTileAdr >> (bg * 4)) & 0xFu) << 12);
        printf("BG%d[map=$%04X tile=$%04X (%u,%u)/(%d,%d)]%s",
               bg + 1, map_adr, tile_adr,
               ps->hScroll[bg] & 0x3FFu, ps->vScroll[bg] & 0x3FFu,
               m->hscroll[bg] & 0x3FF, m->vscroll[bg] & 0x3FF,
               bg == 3 ? "\n" : " ");
    }

    int cg_diffs = 0;
    printf("    CGRAM diffs: ");
    for (int i = 0; i < 256; i++) {
        uint16_t mc = (uint16_t)((m->cgram[i * 2] | (m->cgram[i * 2 + 1] << 8)) & 0x7FFFu);
        uint16_t pc = ps->cgram[i] & 0x7FFFu;
        if (mc != pc) {
            if (cg_diffs < 4) printf("[%d: port=%04X mesen=%04X] ", i, pc, mc);
            cg_diffs++;
        }
    }
    printf("(%d/256 colors differ)\n", cg_diffs);

    int oam_diffs = 0;
    printf("    OAM diffs: ");
    for (int s = 0; s < 128; s++) {
        uint8_t px = (uint8_t)(ps->oam[s * 2] & 0xFFu);
        uint8_t py = (uint8_t)(ps->oam[s * 2] >> 8);
        uint8_t pt = (uint8_t)(ps->oam[s * 2 + 1] & 0xFFu);
        uint8_t pa = (uint8_t)(ps->oam[s * 2 + 1] >> 8);
        uint8_t ph = (uint8_t)((ps->highOam[s >> 2] >> ((s & 3) * 2)) & 3u);

        uint8_t mx = m->oam[s * 4 + 0];
        uint8_t my = m->oam[s * 4 + 1];
        uint8_t mt = m->oam[s * 4 + 2];
        uint8_t ma = m->oam[s * 4 + 3];
        uint8_t mh = (uint8_t)((m->oam[512 + (s >> 2)] >> ((s & 3) * 2)) & 3u);

        if (px != mx || py != my || pt != mt || pa != ma || ph != mh) {
            if (oam_diffs < 4) {
                printf("[spr%d: port=(%u,%u,t=%02X,a=%02X,h=%u) mesen=(%u,%u,t=%02X,a=%02X,h=%u)] ",
                       s, px, py, pt, pa, ph, mx, my, mt, ma, mh);
            }
            oam_diffs++;
        }
    }
    printf("(%d/128 sprites differ)\n", oam_diffs);
    printf("    DMA/HDMA active masks (port): DMA=0x%02X HDMA=0x%02X\n",
           ps->dmaActiveMask, ps->hdmaActiveMask);
}

static int verify_one(const char *label, const char *so_path, const char *rom_path, const Options *opt)
{
    char mesen_bin[PATH_MAX];
    if (!find_mesen(opt->mesen_path, mesen_bin, sizeof mesen_bin)) {
        fprintf(stderr, "verify: Mesen2 binary not found (pass --mesen PATH or set MESEN_BIN)\n");
        return 2;
    }

    uint16_t *inputs = build_input_script(opt->input_path, opt->frames);
    if (inputs == nullptr) return 2;

    char workdir[PATH_MAX];
    snprintf(workdir, sizeof workdir, "/tmp/grokbot/snes_verify_%d", (int)getpid());
    mkdir_p(workdir);

    MesenFrame *mframes = calloc((size_t)opt->frames, sizeof(MesenFrame));
    PortFrame *pframes = calloc((size_t)opt->frames, sizeof(PortFrame));
    if (mframes == nullptr || pframes == nullptr) abort();

    double tm0 = now_sec();
    bool mok = run_mesen_capture(mesen_bin, rom_path, inputs, opt->frames, workdir, mframes);
    double mesen_sec = now_sec() - tm0;
    if (!mok) {
        fprintf(stderr, "verify: Mesen2 capture failed for %s (%s)\n", label, rom_path);
        free(mframes);
        free(pframes);
        free(inputs);
        return 2;
    }

    PortRunStats pstats;
    bool pok = run_port_capture(so_path, inputs, opt->frames, workdir, pframes, &pstats);
    if (!pok) {
        free(mframes);
        free(pframes);
        free(inputs);
        return 2;
    }

    int offset = opt->offset_auto ? find_best_offset(mframes, pframes, opt->frames, opt->tol) : opt->fixed_offset;

    int compared = 0, ref_nonblank = 0, port_nonblank = 0, divergent_frames = 0;
    int first_div_port = -1, first_div_mesen = -1;
    FrameDiff first_div = {};
    double sum_diff_pct = 0.0, max_diff_pct = 0.0, min_psnr = 99.9;

    for (int f = 0; f < opt->frames; f++) {
        int mf = f + offset;
        if (mf < 0 || mf >= opt->frames) continue;
        compared++;
        if (!frame_is_blank(mframes[mf].rgb)) ref_nonblank++;
        if (!frame_is_blank(pframes[f].rgb)) port_nonblank++;

        FrameDiff d = diff_frames(mframes[mf].rgb, pframes[f].rgb, opt->tol);
        sum_diff_pct += d.diff_pct;
        if (d.diff_pct > max_diff_pct) max_diff_pct = d.diff_pct;
        if (d.psnr < min_psnr) min_psnr = d.psnr;
        if (d.diff_pct > opt->max_diff_pct) {
            divergent_frames++;
            if (first_div_port < 0) {
                first_div_port = f;
                first_div_mesen = mf;
                first_div = d;
            }
        }
    }

    double avg_diff_pct = compared > 0 ? sum_diff_pct / (double)compared : 100.0;
    double rms = pstats.audio.total_frames > 0
                     ? sqrt(pstats.audio.sum_sq / (double)(pstats.audio.total_frames * 2))
                     : 0.0;
    bool black_screen = (ref_nonblank > 0 && port_nonblank == 0);
    bool silent_audio = (ref_nonblank > 0 && pstats.audio.active_video_frames == 0);
    bool bad_visual = (divergent_frames > 0);
    bool bad_runtime = (pstats.tier_downs > 0 || pstats.dispatch_misses > 0);
    bool passed = !black_screen && !bad_visual && !silent_audio && !bad_runtime;

    printf("=== %s ===\n", label);
    printf("  Module:  %s\n", so_path);
    printf("  ROM:     %s\n", rom_path);
    printf("  Timing:  mesen=%.2fs, port=%.2fs (%d frames, offset=%+d)\n",
           mesen_sec, pstats.elapsed_sec, opt->frames, offset);
    printf("  Video:   nonblank=%d/%d (ref=%d/%d), avg_diff=%.2f%%, max_diff=%.2f%%, min_PSNR=%.2f dB, divergent=%d/%d\n",
           port_nonblank, compared, ref_nonblank, compared, avg_diff_pct, max_diff_pct, min_psnr,
           divergent_frames, compared);
    if (first_div_port >= 0) {
        print_divergence_diagnostics(first_div_port, first_div_mesen, &first_div,
                                     &mframes[first_div_mesen], &pframes[first_div_port]);
    }
    printf("  Audio:   frames=%llu, active=%d/%d, RMS=%.1f, peak=%d, clipped=%llu (%s)\n",
           (unsigned long long)pstats.audio.total_frames,
           pstats.audio.active_video_frames, opt->frames,
           rms, (int)pstats.audio.peak, (unsigned long long)pstats.audio.clipped,
           silent_audio ? "SILENT" : (pstats.audio.clipped > 100 ? "CLIPPING" : "OK"));
    printf("  Runtime: native_dispatches=%llu, dispatch_misses=%llu, tier_downs=%llu, fallbacks=%u\n",
           (unsigned long long)pstats.native_dispatches,
           (unsigned long long)pstats.dispatch_misses,
           (unsigned long long)pstats.tier_downs, pstats.fallbacks);

    printf("  Result:  %s", passed ? "PASS" : "FAIL");
    if (!passed) {
        printf(" [");
        bool first = true;
        if (black_screen) { printf("%sBLACK_SCREEN", first ? "" : ", "); first = false; }
        if (bad_visual)   { printf("%sVISUAL_DIVERGENCE", first ? "" : ", "); first = false; }
        if (silent_audio) { printf("%sSILENT_AUDIO", first ? "" : ", "); first = false; }
        if (pstats.dispatch_misses > 0) { printf("%sUNLIFTED_TARGETS", first ? "" : ", "); first = false; }
        if (pstats.tier_downs > 0) { printf("%sTIER_DOWNS", first ? "" : ", "); }
        printf("]");
    }
    printf("\n");

    free(mframes);
    free(pframes);
    free(inputs);

    char cmd[PATH_MAX + 32];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", workdir);
    (void)system(cmd);

    return passed ? 0 : 1;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int verify_all(const char *self_exe, int argc, char **argv)
{
    DIR *d = opendir("systems/snes/games");
    if (d == nullptr) {
        fprintf(stderr, "verify: cannot open systems/snes/games\n");
        return 2;
    }

    char *games[512];
    size_t ngames = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && ngames < 512) {
        if (ent->d_name[0] == '.') continue;
        char so[PATH_MAX];
        snprintf(so, sizeof so, "systems/snes/games/%s/lib%smod.so", ent->d_name, ent->d_name);
        if (file_exists(so)) {
            games[ngames++] = strdup(ent->d_name);
        }
    }
    closedir(d);
    qsort(games, ngames, sizeof games[0], cmp_str);

    size_t nroms = 0;
    DIR *rd = opendir("systems/snes/roms");
    if (rd != nullptr) {
        while ((ent = readdir(rd)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            char p[PATH_MAX];
            snprintf(p, sizeof p, "systems/snes/roms/%s", ent->d_name);
            if (dir_exists(p)) nroms++;
        }
        closedir(rd);
    }

    printf("SNES verify --all: discovered %zu compiled modules in systems/snes/games/ (%zu ROM folders in systems/snes/roms/)\n",
           ngames, nroms);

    size_t passed = 0, failed = 0;
    for (size_t i = 0; i < ngames; i++) {
        pid_t pid = fork();
        if (pid == 0) {
            char *child_argv[64];
            int c = 0;
            child_argv[c++] = (char *)self_exe;
            child_argv[c++] = games[i];
            for (int a = 1; a < argc && c < 62; a++) {
                if (strcmp(argv[a], "--all") == 0) continue;
                child_argv[c++] = argv[a];
            }
            child_argv[c] = nullptr;
            execv(self_exe, child_argv);
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 0) passed++;
        else failed++;
        free(games[i]);
    }

    printf("\nSummary: %zu/%zu passed, %zu failed (%zu unbuilt ROM folders)\n",
           passed, ngames, failed, nroms > ngames ? nroms - ngames : 0);
    return failed == 0 ? 0 : 1;
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "Usage:\n"
            "  %s <game> [options]\n"
            "  %s --so <module.so> --rom <rom.sfc> [options]\n"
            "  %s --all [options]\n"
            "Options:\n"
            "  --frames N        Frames to run (default: 180)\n"
            "  --mesen PATH      Mesen2 executable (auto-discovered if omitted)\n"
            "  --input FILE      Input script (.inp)\n"
            "  --offset auto|N   Frame alignment offset (default: auto)\n"
            "  --max-diff PCT    Max differing pixel %% for PASS (default: 1.0)\n"
            "  --tol N           Per-channel RGB tolerance (default: 16)\n",
            prog, prog, prog);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }

    Options opt = {
        .frames = 180,
        .tol = 16,
        .max_diff_pct = 1.0,
        .offset_auto = true,
        .fixed_offset = 0,
        .mesen_path = nullptr,
        .input_path = nullptr,
    };

    bool run_all = false;
    const char *game = nullptr;
    const char *so_path = nullptr;
    const char *rom_path = nullptr;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--all") == 0) {
            run_all = true;
        } else if (strcmp(argv[i], "--so") == 0 && i + 1 < argc) {
            so_path = argv[++i];
        } else if (strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_path = argv[++i];
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            opt.frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--mesen") == 0 && i + 1 < argc) {
            opt.mesen_path = argv[++i];
        } else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            opt.input_path = argv[++i];
        } else if (strcmp(argv[i], "--offset") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "auto") == 0) {
                opt.offset_auto = true;
            } else {
                opt.offset_auto = false;
                opt.fixed_offset = atoi(v);
            }
        } else if (strcmp(argv[i], "--max-diff") == 0 && i + 1 < argc) {
            opt.max_diff_pct = atof(argv[++i]);
        } else if (strcmp(argv[i], "--tol") == 0 && i + 1 < argc) {
            opt.tol = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (argv[i][0] != '-' && game == nullptr) {
            game = argv[i];
        } else {
            fprintf(stderr, "verify: unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    if (opt.frames <= 0) {
        fprintf(stderr, "verify: --frames must be positive\n");
        return 2;
    }

    if (run_all) {
        return verify_all(argv[0], argc, argv);
    }

    char resolved_so[PATH_MAX];
    char resolved_rom[PATH_MAX];

    if (so_path != nullptr && rom_path != nullptr) {
        return verify_one(game != nullptr ? game : so_path, so_path, rom_path, &opt);
    }

    if (game == nullptr) {
        usage(argv[0]);
        return 2;
    }

    snprintf(resolved_so, sizeof resolved_so, "systems/snes/games/%s/lib%smod.so", game, game);
    if (!file_exists(resolved_so)) {
        fprintf(stderr, "verify: compiled module not found: %s\n", resolved_so);
        return 2;
    }
    if (!match_rom_for_game("systems/snes/roms", game, resolved_rom, sizeof resolved_rom)) {
        fprintf(stderr, "verify: could not match ROM in systems/snes/roms/ for game '%s'\n", game);
        return 2;
    }

    return verify_one(game, resolved_so, resolved_rom, &opt);
}
