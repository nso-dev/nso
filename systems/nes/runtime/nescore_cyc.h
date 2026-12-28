/* nescore_cyc.h - NSO NES framework (nescore): shared NSO module adapter for
 * NESRecomp cycle-machine ports.
 *
 * The port defines the cartridge-specific values below, then includes this
 * header from module/nsomod.c as its only include:
 *
 *   #define NESCORE_CYC_GAME        "1942"
 *   #define NESCORE_CYC_ASSETS      g1942_assets
 *   #define NESCORE_CYC_ASSETS_LEN  g1942_assets_len
 *   #define NESCORE_CYC_HEADER      { 0x4e, 0x45, 0x53, 0x1a, 0x02, 0x01, 0, 0, \
 *                                     0, 0, 0, 0, 0, 0, 0, 0 }
 *   #define NESCORE_CYC_ROM_DESC    "1942 (Japan, USA)"
 *   #define NESCORE_CYC_STATE_MAGIC "1942"
 *   #include "nescore_cyc.h"
 *
 * `NESCORE_CYC_ASSETS` is the baked PRG+CHR cartridge payload (extracted at
 * build time, without the iNES header/trainer); `NESCORE_CYC_HEADER` is the
 * minimal 16-byte iNES metadata kept as source constants so the raw ROM file
 * is never embedded. Everything else is the framework: the cycle machine's
 * cartridge load, controller bytes, frame stepping, APU ring, snapshots,
 * save-state files, RGB output, the shared sdk/nsomod_glue.h exports and the
 * standard No Hardware Limitations redraw (background plus every sprite in
 * OAM, skipped in cinema scenes). The generated game code stays in the port.
 */
#ifndef NESCORE_CYC_H
#define NESCORE_CYC_H

#ifndef NESCORE_CYC_GAME
#error "define NESCORE_CYC_GAME before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_ASSETS
#error "define NESCORE_CYC_ASSETS before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_ASSETS_LEN
#error "define NESCORE_CYC_ASSETS_LEN before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_HEADER
#error "define NESCORE_CYC_HEADER before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_ROM_DESC
#error "define NESCORE_CYC_ROM_DESC before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_STATE_MAGIC
#error "define NESCORE_CYC_STATE_MAGIC before including nescore_cyc.h"
#endif
#ifndef NESCORE_CYC_STATE_VERSION
#define NESCORE_CYC_STATE_VERSION 1u
#endif

#include "nsomod.h"

#include <raylib.h>

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nescore_cyc/runner/cyc/cyc_core.h"
#include "nescore_cyc/runner/cyc/cyc_run.h"
#include "nescore_cyc/runner/cyc/cyc_render.h"
#include "nescore_cyc/runner/cyc/cyc_state.h"
#include "nescore_cyc/runner/cyc/cyc_recomp.h"
#include "nescore_pad.h"
#include "nescore_pixels.h"
#include "nescore_snap.h"

#ifdef GLUE_PROBE
void probe_start(void);
#endif

extern const unsigned char NESCORE_CYC_ASSETS[];
extern const unsigned int  NESCORE_CYC_ASSETS_LEN;
static const uint8_t g_cyc_header[16] = NESCORE_CYC_HEADER;

#ifndef GLUE_W
#define GLUE_W   256
#endif
#ifndef GLUE_H
#define GLUE_H   240
#endif
#define GLUE_FPS ((double)600988410 / (double)10000000)   /* NTSC ~60.0988 */

#define NG_PIXELS (GLUE_W * GLUE_H)

/* Snapshot: 8-byte length header + the machine state from cyc_state_save. */
#define NG_SNAP_HEADER 8u
#ifndef GLUE_SNAP_SIZE
#define GLUE_SNAP_SIZE (524288u)
#endif

static uint8_t glue_rgba[NG_PIXELS * 4];
static uint8_t glue_rgb [NG_PIXELS * 3];

static bool g_loaded;        /* cartridge loaded and powered on */
static bool g_audio_on;
static int  g_rate = 48000;
static char g_data_path[PATH_MAX];

/* No-limits redraw buffers (ARGB8888, as the machine draws). */
static uint32_t nl_bg[NG_PIXELS], nl_spr[NG_PIXELS], nl_comp[NG_PIXELS];
static uint8_t  nl_at[NG_PIXELS], nl_bgop[NG_PIXELS];
static int      nl_slots[64], nl_nslots;
enum { NL_SCROLL_H = 480 };

/* ---- picture ---------------------------------------------------------- */

static void put_argb(const uint32_t *src)
{
    for (int i = 0; i < NG_PIXELS; ++i) {
        uint32_t p = src[i];
        glue_rgba[i * 4 + 0] = (uint8_t)(p >> 16);
        glue_rgba[i * 4 + 1] = (uint8_t)(p >> 8);
        glue_rgba[i * 4 + 2] = (uint8_t)p;
        glue_rgba[i * 4 + 3] = 0xFF;
    }
    nescore_rgba_to_rgb24(glue_rgb, glue_rgba, NG_PIXELS);
}

static bool nl_in_front(const uint8_t *a, const uint8_t *b)
{
    if (a[0] != b[0]) return a[0] > b[0];
    if (a[3] != b[3]) return a[3] < b[3];
    if (a[1] != b[1]) return a[1] < b[1];
    return a[2] < b[2];
}

/* order 1: lower on screen in front (the game's default sprite order). */
static void nl_sprite_order(int order)
{
    const uint8_t *oam = cyc_render_oam();
    nl_nslots = 0;
    for (int slot = 0; slot < 64; ++slot)
        if (oam[slot * 4] < 0xEF) nl_slots[nl_nslots++] = slot;
    if (order != 1) return;
    for (int i = 1; i < nl_nslots; ++i) {
        int v = nl_slots[i], j = i;
        while (j > 0 && nl_in_front(oam + v * 4, oam + nl_slots[j - 1] * 4)) {
            nl_slots[j] = nl_slots[j - 1];
            --j;
        }
        nl_slots[j] = v;
    }
}

static uint16_t nl_sprite_pattern(const uint8_t *o, bool tall, uint16_t table, int row)
{
    return tall ? (uint16_t)(((o[1] & 1) ? 0x1000 : 0) + (o[1] & 0xFE) * 16 + (row >= 8 ? 16 : 0))
                : (uint16_t)(table + o[1] * 16);
}

static void nl_sprite_layer(void)
{
    memset(nl_at, 0, sizeof nl_at);
    const uint8_t *oam = cyc_render_oam();
    uint32_t col[16];
    for (int i = 0; i < 16; ++i) col[i] = cyc_render_color(16 + i);
    for (int py = 0; py < GLUE_H; ++py) {
        uint8_t mask = cyc_render_line_mask(py);
        if (!(mask & 0x10)) continue;
        bool tall = cyc_render_line_sprite16(py);
        int rows = tall ? 16 : 8;
        uint16_t table = cyc_render_line_sprite_table(py);
        uint8_t *at = nl_at + py * GLUE_W;
        uint32_t *out = nl_spr + py * GLUE_W;
        for (int k = 0; k < nl_nslots; ++k) {
            const uint8_t *o = oam + nl_slots[k] * 4;
            int r = py - (o[0] + 1);
            if (r < 0 || r >= rows) continue;
            unsigned attr = o[2];
            int row = (attr & 0x80) ? rows - 1 - r : r;
            uint16_t pattern = nl_sprite_pattern(o, tall, table, row);
            uint8_t lo = cyc_render_line_sprite_chr(py, (uint16_t)(pattern + (row & 7)));
            uint8_t hi = cyc_render_line_sprite_chr(py, (uint16_t)(pattern + (row & 7) + 8));
            if (!(lo | hi)) continue;
            for (int c = 0; c < 8; ++c) {
                int px = o[3] + c;
                if (px >= GLUE_W) break;
                if (at[px] || (px < 8 && !(mask & 0x04))) continue;
                int bit = (attr & 0x40) ? c : 7 - c;
                int v = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
                if (!v) continue;
                at[px] = (attr & 0x20) ? 2 : 1;
                out[px] = col[(attr & 3) * 4 + v];
            }
        }
    }
}

static bool nl_compose(int order)
{
    if (!cyc_render_background(nl_bg)) return false;
    memcpy(nl_bgop, cyc_frame_bg_opaque(), sizeof nl_bgop);
    nl_sprite_order(order);
    nl_sprite_layer();
    for (int i = 0; i < NG_PIXELS; ++i)
        nl_comp[i] = (nl_at[i] == 1 || (nl_at[i] == 2 && !nl_bgop[i])) ? nl_spr[i] : nl_bg[i];
    return true;
}

static void glue_draw(void)
{
    const uint32_t *native = cyc_frame_argb();
    const uint32_t *shown = native;
    if (g_loaded && nl_compose(1)) shown = nl_comp;   /* no hardware limits: always on */
    put_argb(shown);
}

const uint8_t *glue_display_rgb(void)
{
    /* The currently displayed frame (the no-hardware-limits redraw). */
    return glue_rgb;
}

/* ---- machine ------------------------------------------------------------ */

static bool machine_power_on(void)
{
    cyc_bind_native(&(CycNativeCart){
        .program_name        = cyc_native_program_name,
        .cart_hash           = cyc_native_cart_hash,
        .has                 = cyc_native_has,
#if NCYC_NATIVE_PRG_GUARDS
        .prg_guard_available = cyc_native_prg_guard_available,
#else
        .prg_guard_available = NULL,
#endif
        .prg_code_byte       = cyc_native_prg_code_byte,
        .run                 = cyc_native_run,
        .ram_views           = cyc_native_ram_views,
        .ram_view_count      = cyc_native_ram_view_count,
        .hook_sites          = cyc_native_hook_sites,
        .hook_site_count     = cyc_native_hook_site_count,
        .display_rgb         = glue_display_rgb,
    });
    if (!cyc_load_ines_payload(g_cyc_header, NESCORE_CYC_ASSETS, NESCORE_CYC_ASSETS_LEN)) {
        fprintf(stderr, "%s: embedded cartridge assets are not %s\n", NESCORE_CYC_GAME, NESCORE_CYC_ROM_DESC);
        return false;
    }
    cyc_set_region(cyc_cart_region());
    cyc_power_on(0);
    cyc_run_power_on();
    g_loaded = true;
    if (!g_audio_on) g_audio_on = cyc_audio_enable(g_rate);
    cyc_render_capture_background(true);
    /* Run to the first completed frame, as the other NES ports start. */
    cyc_run_frame();
    cyc_render_frame_done();
    glue_draw();
    return true;
}

/* ---- snapshots ---------------------------------------------------------- */

static bool snap_pack(uint8_t *buf)
{
    uint8_t *state = NULL;
    size_t len = 0;
    char err[128];
    bool ok;
    memset(buf, 0, GLUE_SNAP_SIZE);
    if (!g_loaded) return false;
    if (!cyc_state_save(&state, &len, err, sizeof err)) return false;
    ok = len + NG_SNAP_HEADER <= GLUE_SNAP_SIZE;
    if (ok) {
        nescore_write_u32le(buf, (uint32_t)len);
        memcpy(buf + NG_SNAP_HEADER, state, len);
    }
    free(state);
    return ok;
}

static bool snap_unpack(const uint8_t *buf)
{
    char err[128];
    uint32_t len = nescore_read_u32le(buf);
    if (!g_loaded || len == 0 || len > GLUE_SNAP_SIZE - NG_SNAP_HEADER) return false;
    if (!cyc_state_load(buf + NG_SNAP_HEADER, len, err, sizeof err)) return false;
    glue_draw();
    return true;
}

static bool state_target(const char *path, char *target, size_t size)
{
    return path && g_data_path[0] && nescore_state_path_allowed(path, g_data_path, target, size);
}

/* ---- hooks the shared glue calls --------------------------------------- */

static bool glue_init(const NsomodConfig *cfg)
{
    const char *dp = (cfg && cfg->data_path) ? cfg->data_path : "";
    if (strlen(dp) >= sizeof g_data_path) {
        fprintf(stderr, "%s: data_path too long\n", NESCORE_CYC_GAME);
        return false;
    }
    strcpy(g_data_path, dp);
    if (cfg && cfg->sample_rate > 0) g_rate = cfg->sample_rate;

    /* Keep existing live state for keep_loaded re-entry. */
    if (g_loaded) return true;
#ifdef GLUE_PROBE
    probe_start();
#endif
    /* Mesen2 powers CPU RAM with zeros by default; the F0/0F AccuracyCoin
     * pattern is not defined by the hardware and games that read uninitialized
     * RAM (Road Fighter included) diverge from the oracle without it. Its PPU
     * power-on state and frame boundary (scanline 240, before VBlank) are
     * matched for the same reason. */
    cyc_ram_init = CYC_RAM_ZEROS;
    cyc_ppu_power_on = CYC_PPU_POWER_ON_MESEN;
    /* Mesen's frame record covers PPU writes through the end of scanline 240
     * (its frame boundary sits at scanline 240 cycle 0 / end of scanline 240,
     * so boot writes at the tail of scanline 240 land in the same frame as
     * Mesen's). End the port's frame there as well. */
    hw_observe_line = 240;
    cyc_run_frame_end_at_observe = true;
    return machine_power_on();
}

static void glue_step(const NsomodInput *p1, const NsomodInput *p2)
{
    if (!g_loaded) return;
    cyc_set_controller(0, nescore_pad_bits(p1));
    cyc_set_controller(1, nescore_pad_bits(p2));
    cyc_run_frame();
    cyc_render_frame_done();
    glue_draw();
}

static size_t glue_audio(int16_t *out, size_t max)
{
    /* Read only what NSO asked for from the APU's output buffer
     * (audio.ring, 32768 samples ≈ 0.68 s at 48 kHz). audio.ring accumulates
     * across frames: cyc_run_frame() generates one frame's worth of audio per
     * call, and glue_audio() is called at audio rate between frames. Reading
     * only the requested amount keeps audio.ring from draining between video
     * frames, which previously caused silence gaps and cracking. */
    int16_t tmp[2048];
    size_t want = max / 2;              /* mono samples = stereo frames */
    if (want > sizeof tmp / sizeof tmp[0]) want = sizeof tmp / sizeof tmp[0];
    size_t n = cyc_audio_read(tmp, want);
    size_t frames = n;
    for (size_t i = 0; i < frames; i++) {
        out[2 * i] = tmp[i];
        out[2 * i + 1] = tmp[i];
    }
    return 2 * frames;
}

static bool glue_save(const char *path)
{
    char target[PATH_MAX];
    uint8_t *payload;
    bool ok;
    if (!state_target(path, target, sizeof target)) return false;
    payload = (uint8_t *)malloc(GLUE_SNAP_SIZE);
    if (!payload) return false;
    ok = snap_pack(payload) &&
         nescore_state_write(target, NESCORE_CYC_STATE_MAGIC, NESCORE_CYC_STATE_VERSION, payload, GLUE_SNAP_SIZE);
    free(payload);
    return ok;
}

static bool glue_load(const char *path)
{
    char target[PATH_MAX];
    uint8_t *payload;
    bool ok;
    if (!state_target(path, target, sizeof target)) return false;
    payload = (uint8_t *)malloc(GLUE_SNAP_SIZE);
    if (!payload) return false;
    ok = nescore_state_read(target, NESCORE_CYC_STATE_MAGIC, NESCORE_CYC_STATE_VERSION, payload, GLUE_SNAP_SIZE) &&
         snap_unpack(payload);
    free(payload);
    return ok;
}

static void glue_shutdown(void)
{
    g_loaded = false;
    g_data_path[0] = '\0';
}

static bool glue_snap_save(void *buf)
{
    return buf && snap_pack((uint8_t *)buf);
}

static bool glue_snap_load(const void *buf)
{
    return buf && snap_unpack((const uint8_t *)buf);
}

#include "nsomod_glue.h"

#endif /* NESCORE_CYC_H */
