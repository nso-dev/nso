/*
 * nsomod_probe for the cycle ports.
 *
 * The harness needs a flat CPU RAM, the 64-colour palette the frame's rgb24
 * uses, and (optionally) the APU write log/channels. The cycle machine exposes
 * the RAM and palette directly; the APU register log is not exposed by the
 * shared adapter, so the probe reports the memory/palette and leaves the APU
 * channels empty. That is enough for the harness to open the module and compare
 * picture/RAM/audio; APU write/channel parity is not claimed for cycle ports.
 */
#include "cyc_core.h"
#include "cyc_trace.h"
#include "hw_internal.h"
#include "nsomod.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "cyc_recomp.h"

#define PROBE_WRITE_MAX 4096
#define PROBE_READ_MAX 4096

static NsomodApuWrite probe_writes[PROBE_WRITE_MAX];
static NsomodApuWrite probe_reads[PROBE_READ_MAX];
static uint32_t probe_palette[64];
static size_t probe_write_count;
static size_t probe_read_count;
static bool probe_dbg;
static unsigned long probe_hook_n;

static void probe_trace_hook(const CycTraceCycle *c)
{
    if (!probe_dbg) probe_dbg = getenv("RF_PROBE_DEBUG") != NULL;
    if (probe_dbg && probe_hook_n < 60)
        fprintf(stderr, "HOOK %u %04X %02X %c\n", c->index, c->addr, c->value, c->kind);
    probe_hook_n++;
    if (c->addr == 0x4016 || c->addr == 0x4017) {
        if (c->kind == 'R' && probe_read_count < PROBE_READ_MAX)
            probe_reads[probe_read_count++] = (NsomodApuWrite){ NSOMOD_CYCLE_UNKNOWN, c->addr, c->value };
        return;
    }
    if (c->kind != 'W') return;
    if (!((c->addr >= 0x2000 && c->addr <= 0x2007) || (c->addr >= 0x4000 && c->addr <= 0x4017))) return;
    if (probe_write_count < PROBE_WRITE_MAX)
        probe_writes[probe_write_count++] = (NsomodApuWrite){ NSOMOD_CYCLE_UNKNOWN, c->addr, c->value };
}

void probe_start(void)
{
    probe_dbg = getenv("RF_PROBE_DEBUG") != NULL;
    cyc_trace_enabled = true;
    cyc_trace_cycle_hook = probe_trace_hook;
    probe_write_count = 0;
    probe_read_count = 0;
}

__attribute__((visibility("default")))
bool glue_probe(NsomodProbe *out)
{
    if (!out)
        return false;

    out->ram = cyc_cpu_ram();
    out->ram_size = 0x800;
    for (int i = 0; i < 64; ++i) probe_palette[i] = hw_palette_argb[i] & 0x00FFFFFFu;
    out->palette = probe_palette;
    out->argb = cyc_frame_argb();
    {
        size_t clen = 0;
        out->ppu_palette = cyc_ppu_palette();
        out->ppu_palette_len = 32;
        out->ciram = cyc_ppu_ciram(&clen);
        out->ciram_len = clen;
        out->oam = cyc_ppu_oam();
            out->oam_len = 256;
            out->rgb = g_cyc_native.display_rgb ? g_cyc_native.display_rgb() : NULL;
            out->rgb_len = 256 * 240 * 3;
    }
    out->writes = probe_writes;
    out->write_count = probe_write_count;
    out->reads = probe_reads;
    out->read_count = probe_read_count;
    if (probe_dbg) fprintf(stderr, "PROBE count=%zu reads=%zu hook=%lu\n", probe_write_count, probe_read_count, probe_hook_n);
    probe_write_count = 0;
    probe_read_count = 0;
    out->has_channels = false;
    {
        size_t alen = 0;
        out->apu_regs = cyc_apu_regs(&alen);
        out->apu_regs_len = alen > 24 ? 24 : alen;
    }
    return true;
}