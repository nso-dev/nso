/* n64core_port.h - NSO N64 framework (n64core): shared nsomod_glue.h driver
 * for statically recompiled N64 game modules.
 */
#ifndef N64CORE_PORT_H
#define N64CORE_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <recomp.h>
#include "n64core_pad.h"
#include "n64core_audio.h"
#include "n64core_pixels.h"

#define N64CORE_RECOMP_IMPLEMENTATION
#include "n64core_recomp.h"
#include "n64core_rsp_rdp.h"
#define N64CORE_OS_IMPLEMENTATION
#include "n64core_os.h"

#define GLUE_W 320
#define GLUE_H 240
#define GLUE_FPS 60.0
#define GLUE_SNAP_SIZE (N64CORE_RDRAM_SIZE + N64CORE_EEPROM_SIZE)

extern const unsigned char g_n64_assets[];
extern const unsigned int  g_n64_assets_len;

extern const N64CoreFuncEntry n64core_gen_funcs[];
extern const size_t           n64core_gen_func_count;
extern const N64CoreSegDesc   n64core_gen_segs[];
extern const size_t           n64core_gen_seg_count;
extern void                   recomp_entrypoint(uint8_t *rdram, recomp_context *ctx);

static uint8_t        glue_rgba[GLUE_W * GLUE_H * 4];
static uint8_t        glue_rgb[GLUE_W * GLUE_H * 3];
static N64CoreMachine g_n64_m;
static N64CoreOs      g_n64_os;
static bool           g_n64_ready = false;

static void glue_draw(void)
{
    if (!g_n64_ready) return;
    n64core_os_vi_present(&g_n64_os, g_n64_m.rdram, glue_rgba, glue_rgb, GLUE_W, GLUE_H);
}

static void glue_shutdown(void)
{
    if (!g_n64_ready) return;
    n64core_os_shutdown(&g_n64_os);
    n64core_os_bind(NULL);
    n64core_recomp_bind(NULL);
    g_n64_ready = false;
}

static bool glue_init(const NsomodConfig *cfg)
{
    if (g_n64_ready) glue_shutdown();
    unsigned rate = (cfg && cfg->sample_rate > 0) ? (unsigned)cfg->sample_rate : 32000u;
    uint32_t entry_vram = (n64core_gen_seg_count > 0u) ? n64core_gen_segs[0].vram : 0x80246000u;

    n64core_machine_init_baked(&g_n64_m, g_n64_assets, g_n64_assets_len,
                               0x1000u, entry_vram,
                               n64core_gen_funcs, n64core_gen_func_count);
    for (size_t i = 0u; i < n64core_gen_seg_count; ++i)
        g_n64_m.sec_addrs[i] = (int32_t)n64core_gen_segs[i].vram;

    n64core_recomp_bind(&g_n64_m);
    n64core_os_init(&g_n64_os, &g_n64_m, rate);
    n64core_os_bind(&g_n64_os);

    recomp_entrypoint(g_n64_m.rdram, &g_n64_m.ctx);
    g_n64_ready = true;
    n64core_os_tick_vi(&g_n64_os);
    glue_draw();
    return true;
}

static void glue_step(const NsomodInput *p1, const NsomodInput *p2)
{
    if (!g_n64_ready) return;
    if (p1) g_n64_os.pads[0] = n64core_pad_read(p1);
    if (p2) g_n64_os.pads[1] = n64core_pad_read(p2);
    n64core_os_tick_vi(&g_n64_os);
    glue_draw();
}

static size_t glue_audio(int16_t *out, size_t max)
{
    if (!g_n64_ready || !out || !max) return 0u;
    return n64core_audio_pull(&g_n64_os.audio, out, max);
}

static bool glue_save(const char *path)
{
    if (!g_n64_ready || !path) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(g_n64_os.eeprom, 1u, N64CORE_EEPROM_SIZE, f) == N64CORE_EEPROM_SIZE;
    return fclose(f) == 0 && ok;
}

static bool glue_load(const char *path)
{
    if (!g_n64_ready || !path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(g_n64_os.eeprom, 1u, N64CORE_EEPROM_SIZE, f) == N64CORE_EEPROM_SIZE;
    fclose(f);
    return ok;
}

static bool glue_snap_save(void *buf)
{
    if (!g_n64_ready || !buf) return false;
    uint8_t *dst = (uint8_t *)buf;
    memcpy(dst, g_n64_m.rdram, N64CORE_RDRAM_SIZE);
    memcpy(dst + N64CORE_RDRAM_SIZE, g_n64_os.eeprom, N64CORE_EEPROM_SIZE);
    return true;
}

static bool glue_snap_load(const void *buf)
{
    if (!g_n64_ready || !buf) return false;
    const uint8_t *src = (const uint8_t *)buf;
    memcpy(g_n64_m.rdram, src, N64CORE_RDRAM_SIZE);
    memcpy(g_n64_os.eeprom, src + N64CORE_RDRAM_SIZE, N64CORE_EEPROM_SIZE);
    glue_draw();
    return true;
}

#endif /* N64CORE_PORT_H */
