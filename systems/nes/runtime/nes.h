/* nes.h - the shared NES runtime: a cycle-exact console (2A03 CPU bus, 2C02 PPU, APU, pads, OAM/DMC DMA,
 * UxROM) for NSO's NES ports. A port runs the game's 6502 code instruction by instruction (translated at build
 * time by tools/nesrecomp, or by the reference interpreter in nes_interp.h) on top of the bus cycles below, so
 * every read, write, DMA stall, NMI and sound register write lands on the same CPU cycle as on the console.
 *
 * Timing model: NTSC master clock, 12 per CPU cycle and 4 per PPU dot (PPU one master clock behind), a read
 * cycle is split 5/7 around its bus access and a write cycle 7/5, the PPU and the APU are stepped inside each
 * half; NMI/IRQ are sampled at the end of each cycle and taken after the instruction (the documented 6502
 * behaviour, the same model as Mesen2, the reference emulator tools/oracle compares against).
 *
 * Everything that defines the console lives in NesState (pointer-free: the rewind snapshot and suspend payload);
 * the ROM bytes, the picture and the audio queue live in Nes beside it. */
#ifndef NES_RUNTIME_H
#define NES_RUNTIME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NES_W 256
#define NES_H 240
#define NES_RAM 0x800
#define NES_CPU_HZ 1789772.7272727

enum { NES_C = 0x01, NES_Z = 0x02, NES_I = 0x04, NES_D = 0x08, NES_B = 0x10, NES_U = 0x20, NES_V = 0x40, NES_N = 0x80 };
enum { NES_IRQ_FRAME = 0x01, NES_IRQ_DMC = 0x02 };

typedef struct NesSprite {
    uint8_t lo, hi, x, pal;
    bool behind, hflip;
} NesSprite;

typedef struct NesPpu {
    uint64_t master;              /* master clock of the next dot */
    int32_t scanline;             /* -1 = pre-render line */
    int32_t cycle;                /* dot 0-340 */
    uint32_t frame_count;
    bool nmi_on_vbl, vram_inc32, tall_sprites;
    uint16_t spr_table, bg_table;
    bool show_bg, show_spr, bg_left, spr_left, grayscale;
    uint8_t emphasis;
    bool vbl, spr0_hit, overflow, prevent_vbl;
    bool need_update, rendering, prev_rendering, need_vram_inc;
    uint8_t ignore_read, vram_delay;
    uint16_t vram_pending;
    uint16_t v, t, bus;
    uint8_t x;
    bool w;
    uint8_t open_bus;
    uint32_t open_bus_stamp[8];
    uint8_t read_buffer, oam_addr;
    uint16_t tile_addr;
    uint8_t tile_lo, tile_hi, tile_pal, cur_pal, prev_pal;
    uint16_t shift_lo, shift_hi;
    uint16_t min_bg, min_spr, min_spr_std;
    uint8_t oam[256], oam2[32];
    NesSprite spr[64];
    uint32_t spr_count, spr_index;
    bool has_sprite[257];
    uint8_t oam_buf, oam2_addr, eval_h, eval_l, overflow_bug;
    bool in_range, spr0_added, spr0_visible, copy_done;
    uint8_t first_spr_addr, last_spr_addr;
    uint8_t palette[32];
    uint8_t ciram[0x800];
    uint8_t chr[0x2000];
} NesPpu;

typedef struct NesLength {
    bool enabled, halt, new_halt;
    uint8_t counter, reload, previous;
} NesLength;

typedef struct NesEnvelope {
    NesLength len;
    bool constant, start;
    uint8_t volume, counter;
    int8_t divider;
} NesEnvelope;

typedef struct NesTimer {          /* the APU's lazily run dividers: run(target) catches up to a cycle */
    uint32_t previous;
    uint16_t timer, period;
} NesTimer;

typedef struct NesApu {
    uint32_t cycle, previous;     /* cycles since the last audio block, and how far the channels have run */
    bool need_run;
    int32_t fc_previous;
    uint32_t fc_step, fc_mode;
    bool fc_inhibit, fc_irq;
    uint8_t fc_block;
    int16_t fc_new;
    int8_t fc_delay;
    uint64_t fc_irq_clear;
    struct {
        NesEnvelope env;
        NesTimer timer;
        uint8_t duty, duty_pos;
        uint16_t period;          /* the real 11-bit period; the timer counts period * 2 + 1 */
        bool sweep_on, sweep_neg, sweep_reload;
        uint8_t sweep_period, sweep_div, sweep_shift;
        uint32_t sweep_target;
        uint8_t out;
    } sq[2];
    struct {
        NesLength len;
        NesTimer timer;
        uint8_t linear, linear_reload, pos, out;
        bool control, reload_flag;
    } tri;
    struct {
        NesEnvelope env;
        NesTimer timer;
        uint16_t shift;
        bool mode;
        uint8_t out;
    } noise;
    struct {
        NesTimer timer;
        uint16_t sample_addr, sample_len, addr, remaining;
        uint8_t buffer, shift, bits, level, out;
        bool empty, silence, irq_on, loop, need_run;
        uint8_t start_delay, stop_delay;
    } dmc;
} NesApu;

typedef struct NesCpu {
    uint16_t pc;
    uint8_t a, x, y, sp, p;
    uint64_t cycles;              /* CPU cycles since power on (first cycle = 0) */
    uint64_t master;
    bool nmi_line, prev_nmi_line, need_nmi, prev_need_nmi, run_irq, prev_run_irq;
    uint8_t irq;                  /* NES_IRQ_* sources */
    bool need_halt, need_dummy, dmc_dma, abort_dmc, oam_dma;
    uint8_t oam_page;
} NesCpu;

typedef struct NesState {
    NesCpu cpu;
    NesPpu ppu;
    NesApu apu;
    uint8_t ram[NES_RAM];
    uint8_t open_bus;
    uint8_t prg_bank;             /* UxROM: the 16 KB bank at $8000 */
    bool vertical_mirroring;
    uint8_t pad[2], pad_shift[2]; /* live buttons ("RLDUTSBA" bits) and the shift registers */
    bool strobe;
    uint8_t pad_write_pending, pad_write_value;
    uint8_t pending_pad[2];       /* the pads frame() was given, latched at the input scanline */
    bool frame_done;              /* the PPU passed the end-of-frame point (scanline 240) */
    bool bank_switched;           /* a $8000-$FFFF write: code in $8000-$BFFF may have changed */
} NesState;

typedef struct NesWrite {
    uint32_t cycle;               /* CPU cycles after the frame's NMI */
    uint16_t addr;
    uint8_t value;
} NesWrite;

#define NES_AUDIO_BLOCK 10000     /* APU cycles per audio block */
#define NES_MAX_WRITES 512

typedef struct Nes {
    NesState s;
    const uint8_t *prg;           /* PRG as the module has it (16 KB banks); never the ROM file */
    uint32_t prg_banks;
    uint8_t fb[NES_W * NES_H];    /* NES colours being drawn */
    uint8_t picture[NES_W * NES_H];   /* the finished frame, taken at scanline 240 */
    uint8_t ram_end[NES_RAM];     /* CPU RAM at that moment */
    uint64_t nmi_cycle;           /* cycle of the last NMI, for write timestamps */
    NesWrite writes[NES_MAX_WRITES], frame_writes[NES_MAX_WRITES];
    size_t write_count, frame_write_count;
    int32_t channel_end[5][3];    /* live APU counters at the frame end: length, volume, linear */
    /* audio: each channel's output changes in the current block, then mixed and resampled */
    int16_t mix[NES_AUDIO_BLOCK + 1];
    uint8_t ch_out[5];
    uint32_t ch_stamp;
    int16_t audio[8192];
    size_t audio_len;
    double audio_phase, audio_step, audio_acc;
    uint32_t audio_n;
    int32_t hp_prev_in, hp_prev_out;
    bool fault;                   /* translated code reached a PC it has no translation for */
} Nes;

/* Power on: prg holds prg_banks 16 KB banks, the last one fixed at $C000. Runs the CPU's reset cycles. */
void nes_power(Nes *n, const uint8_t *prg, uint32_t prg_banks, bool vertical_mirroring, uint32_t sample_rate);
/* After a snapshot load: re-attach the outside parts (prg) without touching the state. */
void nes_attach(Nes *n, const uint8_t *prg, uint32_t prg_banks, uint32_t sample_rate);

/* The bus cycles the CPU code is made of. */
uint8_t nes_read(Nes *n, uint16_t addr);               /* a read cycle: DMA first, then the access */
void nes_write(Nes *n, uint16_t addr, uint8_t value);  /* a write cycle */
void nes_fetch(Nes *n, uint16_t addr, uint8_t value);  /* a read cycle of a known code byte (translated code) */
void nes_interrupt(Nes *n);                            /* the NMI/IRQ sequence (7 cycles) */

static inline bool nes_irq_pending(const Nes *n)
{
    return n->s.cpu.prev_run_irq || n->s.cpu.prev_need_nmi;
}

/* Stop the translated code at the next instruction boundary: an interrupt, the frame end or a bank switch. */
static inline bool nes_must_exit(const Nes *n)
{
    return n->s.cpu.prev_run_irq || n->s.cpu.prev_need_nmi || n->s.frame_done || n->s.bank_switched;
}

/* PRG byte at a CPU address (no cycle), as the mapper maps it now. */
static inline uint8_t nes_prg(const Nes *n, uint16_t addr)
{
    uint32_t bank = addr >= 0xC000 ? n->prg_banks - 1u : n->s.prg_bank % n->prg_banks;
    return n->prg[bank * 0x4000u + (addr & 0x3FFFu)];
}

/* Pads for the next frame ("RLDUTSBA" bits), latched at the input scanline like the console's polling. */
static inline void nes_set_pads(Nes *n, uint8_t p1, uint8_t p2)
{
    n->s.pending_pad[0] = p1;
    n->s.pending_pad[1] = p2;
}

/* Audio produced so far (mono s16 at the sample rate nes_power was given); returns the count copied. */
size_t nes_audio_take(Nes *n, int16_t *out, size_t max);

/* Fill rgb24 / rgba from the finished picture with a 64-colour 0xRRGGBB palette. */
void nes_picture_rgb(const Nes *n, const uint32_t pal[64], uint8_t *rgb24, uint8_t *rgba);

#endif
