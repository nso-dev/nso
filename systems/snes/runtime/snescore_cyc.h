/* snescore_cyc.h - NSO SNES framework (snescore): shared NSO module adapter for
 * SNESRecomp ports.
 *
 * The port defines the cartridge-specific values below, then includes this
 * header from module/nsomod.c as its only include:
 *
 *   #define SNESCORE_CYC_GAME        "aladdin"
 *   #define SNESCORE_CYC_ASSETS      aladdin_assets
 *   #define SNESCORE_CYC_ASSETS_LEN  aladdin_assets_len
 *   #define SNESCORE_CYC_ROM_DESC    "Aladdin (USA)"
 *   #define SNESCORE_CYC_STATE_MAGIC "ALDN"
 *   #include "snescore_cyc.h"
 *
 * Everything else is the framework: cartridge load from build-time baked ROM
 * bytes, controller word conversion, frame stepping, 32 kHz -> host-rate stereo
 * audio resampling and ring buffer, rewind snapshots, raw uncompressed
 * save-state files, BGRX -> RGBA8888/RGB24 picture output, and sdk/nsomod_glue.h
 * exports. Generated game C code stays in the port. */
#ifndef SNESCORE_CYC_H
#define SNESCORE_CYC_H

#ifndef SNESCORE_CYC_GAME
#error "define SNESCORE_CYC_GAME before including snescore_cyc.h"
#endif
#ifndef SNESCORE_CYC_ASSETS
#error "define SNESCORE_CYC_ASSETS before including snescore_cyc.h"
#endif
#ifndef SNESCORE_CYC_ASSETS_LEN
#error "define SNESCORE_CYC_ASSETS_LEN before including snescore_cyc.h"
#endif
#ifndef SNESCORE_CYC_ROM_DESC
#error "define SNESCORE_CYC_ROM_DESC before including snescore_cyc.h"
#endif
#ifndef SNESCORE_CYC_STATE_MAGIC
#error "define SNESCORE_CYC_STATE_MAGIC before including snescore_cyc.h"
#endif
#ifndef SNESCORE_CYC_STATE_VERSION
#define SNESCORE_CYC_STATE_VERSION 3u
#endif

#include "nsomod.h"

#include <raylib.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "snescore_hw/snescore_rtl.h"
#include "snescore_pad.h"
#include "snescore_audio.h"
#include "snescore_pixels.h"

extern const unsigned char SNESCORE_CYC_ASSETS[];
extern const unsigned int  SNESCORE_CYC_ASSETS_LEN;

#ifndef GLUE_W
#define GLUE_W   SNESCORE_FB_W
#endif
#ifndef GLUE_H
#define GLUE_H   SNESCORE_FB_H
#endif
#define GLUE_FPS (21477272.0 / (1364.0 * 262.0))

#define SG_PIXELS (GLUE_W * GLUE_H)

/* Snapshot: 8-byte length prefix + raw machine state from snescore_hw_state_save. */
#define SG_SNAP_HEADER 8u
#ifndef GLUE_SNAP_SIZE
#define GLUE_SNAP_SIZE (768u * 1024u) /* Raw uncompressed state + active raster entries. */
#endif

static uint8_t glue_bgrx[SG_PIXELS * 4];
static uint8_t glue_rgba[SG_PIXELS * 4];
static uint8_t glue_rgb [SG_PIXELS * 3];

static SnescoreAudio g_audio;
static bool g_loaded;
static bool g_audio_on;
static int  g_rate = 48000;

/* Linear stereo resampler state: 32000 Hz DSP -> host sample rate. */
static int16_t g_resamp_prev_l;
static int16_t g_resamp_prev_r;
static double  g_resamp_phase;

static void snescore_push_resampled(const int16_t *in_stereo, int in_frames)
{
    if (!g_audio_on || in_frames <= 0) return;

    if (g_rate == SNESCORE_DSP_RATE) {
        snescore_audio_push(&g_audio, in_stereo, (unsigned)in_frames * 2u);
        g_resamp_prev_l = in_stereo[(in_frames - 1) * 2 + 0];
        g_resamp_prev_r = in_stereo[(in_frames - 1) * 2 + 1];
        return;
    }

    /* Resample 32000 Hz stereo -> g_rate stereo using linear interpolation. */
    int16_t out[4096];
    unsigned out_samples = 0;
    const double step = (double)SNESCORE_DSP_RATE / (double)g_rate;
    double pos = g_resamp_phase;

    while (pos < (double)in_frames && out_samples + 2u <= 4096u) {
        int idx = (int)pos;
        double frac = pos - (double)idx;
        int16_t l0 = (idx == 0) ? g_resamp_prev_l : in_stereo[(idx - 1) * 2 + 0];
        int16_t r0 = (idx == 0) ? g_resamp_prev_r : in_stereo[(idx - 1) * 2 + 1];
        int16_t l1 = in_stereo[idx * 2 + 0];
        int16_t r1 = in_stereo[idx * 2 + 1];
        out[out_samples++] = (int16_t)((double)l0 + ((double)l1 - (double)l0) * frac);
        out[out_samples++] = (int16_t)((double)r0 + ((double)r1 - (double)r0) * frac);
        pos += step;
    }

    g_resamp_phase = pos - (double)in_frames;
    if (g_resamp_phase < 0.0) g_resamp_phase = 0.0;
    g_resamp_prev_l = in_stereo[(in_frames - 1) * 2 + 0];
    g_resamp_prev_r = in_stereo[(in_frames - 1) * 2 + 1];

    if (out_samples > 0u) {
        snescore_audio_push(&g_audio, out, out_samples);
    }
}

static void glue_draw(void)
{
    snescore_bgrx_to_rgba_and_rgb24(glue_rgba, glue_rgb, glue_bgrx, SG_PIXELS);
}

static bool glue_init(const NsomodConfig *cfg)
{
    g_audio_on = cfg && cfg->sample_rate > 0;
    g_rate = g_audio_on ? cfg->sample_rate : 48000;
    snescore_audio_clear(&g_audio);
    g_resamp_prev_l = 0;
    g_resamp_prev_r = 0;
    g_resamp_phase = 0.0;

    if (g_loaded) {
        return true;
    }
    if (SNESCORE_CYC_ASSETS_LEN < 32768u) {
        fprintf(stderr, SNESCORE_CYC_GAME ": built without ROM assets (%s)\n", SNESCORE_CYC_ROM_DESC);
        return false;
    }
    memset(glue_bgrx, 0, sizeof(glue_bgrx));
    if (!snescore_hw_init(SNESCORE_CYC_GAME, SNESCORE_CYC_ASSETS, SNESCORE_CYC_ASSETS_LEN)) {
        fprintf(stderr, SNESCORE_CYC_GAME ": snescore_hw_init failed\n");
        return false;
    }
    g_loaded = true;
    return true;
}

static void glue_step(const NsomodInput *p1, const NsomodInput *p2)
{
    (void)p2;
    int16_t pcm32k[2048 * 2];
    int got_frames = 0;
    uint16_t p1_bits = snescore_pad_bits(p1);
    snescore_hw_frame(p1_bits, glue_bgrx, pcm32k, 2048, &got_frames);
    glue_draw();
    snescore_push_resampled(pcm32k, got_frames);
}

static size_t glue_audio(int16_t *out, size_t max_frames)
{
    if (!g_audio_on || !out || max_frames == 0) {
        return 0;
    }
    size_t got_samples = snescore_audio_pull(&g_audio, out, max_frames * 2u);
    return got_samples / 2u;
}

/* Keep the interpolation history with the machine for rewind and disk saves. */
typedef struct {
    double phase;
    int16_t left, right;
} SnescoreAudioState;

static bool glue_payload_save(void *buf, size_t cap, size_t *len)
{
    SnescoreAudioState state = { g_resamp_phase, g_resamp_prev_l, g_resamp_prev_r };
    if (cap < sizeof(state)) return false;
    memcpy(buf, &state, sizeof(state));
    if (!snescore_hw_state_save((uint8_t *)buf + sizeof(state), cap - sizeof(state), len)) return false;
    *len += sizeof(state);
    return true;
}

static bool glue_payload_load(const void *buf, size_t len)
{
    SnescoreAudioState state;
    if (len < sizeof(state)) return false;
    memcpy(&state, buf, sizeof(state));
    if (!(state.phase >= 0.0 && state.phase < 2.0)) return false;
    if (!snescore_hw_state_load((const uint8_t *)buf + sizeof(state), len - sizeof(state))) return false;
    snescore_audio_clear(&g_audio);
    g_resamp_phase = state.phase;
    g_resamp_prev_l = state.left;
    g_resamp_prev_r = state.right;
    return true;
}

/* 768 KiB: raw uncompressed SNES state + active raster journal entries (~350-450 KiB). */
/* ---- Rewind snapshots ------------------------------------------------- */
static bool glue_snap_save(void *buf)
{
    if (!g_loaded || !buf) return false;
    uint8_t *dst = (uint8_t *)buf;
    size_t payload_len = 0;
    if (!glue_payload_save(dst + SG_SNAP_HEADER, GLUE_SNAP_SIZE - SG_SNAP_HEADER, &payload_len)) {
        return false;
    }
    uint64_t len64 = (uint64_t)payload_len;
    memcpy(dst, &len64, SG_SNAP_HEADER);
    return true;
}

static bool glue_snap_load(const void *buf)
{
    if (!g_loaded || !buf) return false;
    const uint8_t *src = (const uint8_t *)buf;
    uint64_t len64 = 0;
    memcpy(&len64, src, SG_SNAP_HEADER);
    if (len64 == 0u || len64 > (uint64_t)(GLUE_SNAP_SIZE - SG_SNAP_HEADER)) {
        return false;
    }
    return glue_payload_load(src + SG_SNAP_HEADER, (size_t)len64);
}

/* ---- Raw uncompressed save-state files -------------------------------- */
typedef struct {
    char     magic[4];
    uint32_t version;
} SnescoreStateHeader;

static bool glue_save(const char *path)
{
    if (!g_loaded || !path || !path[0]) return false;
    uint8_t *buf = (uint8_t *)malloc(GLUE_SNAP_SIZE);
    if (!buf) return false;
    size_t payload_len = 0;
    bool ok = glue_payload_save(buf, GLUE_SNAP_SIZE, &payload_len);
    if (ok) {
        FILE *f = fopen(path, "wb");
        if (!f) {
            ok = false;
        } else {
            SnescoreStateHeader hdr;
            memcpy(hdr.magic, SNESCORE_CYC_STATE_MAGIC, 4);
            hdr.version = SNESCORE_CYC_STATE_VERSION;
            ok = fwrite(&hdr, sizeof(hdr), 1, f) == 1 &&
                 fwrite(buf, 1, payload_len, f) == payload_len;
            if (fclose(f) != 0) ok = false;
        }
    }
    free(buf);
    return ok;
}

static bool glue_load(const char *path)
{
    if (!g_loaded || !path || !path[0]) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    SnescoreStateHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        memcmp(hdr.magic, SNESCORE_CYC_STATE_MAGIC, 4) != 0 ||
        hdr.version != SNESCORE_CYC_STATE_VERSION) {
        fclose(f);
        return false;
    }
    uint8_t *buf = (uint8_t *)malloc(GLUE_SNAP_SIZE);
    if (!buf) {
        fclose(f);
        return false;
    }
    size_t got = fread(buf, 1, GLUE_SNAP_SIZE, f);
    int extra = fgetc(f);
    fclose(f);
    bool ok = (got > 0u && extra == EOF) && glue_payload_load(buf, got);
    free(buf);
    return ok;
}

static void glue_shutdown(void)
{
    if (g_loaded) {
        snescore_hw_shutdown();
        g_loaded = false;
    }
    snescore_audio_clear(&g_audio);
}

#include "nsomod_glue.h"

#endif /* SNESCORE_CYC_H */
