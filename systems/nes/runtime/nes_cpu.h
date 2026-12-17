/* nes_cpu.h - the 6502 instructions of the shared NES runtime, cycle by cycle (see nes.h). Each helper performs
 * the bus cycles an addressing mode or an instruction makes after its opcode and operand bytes were fetched, in
 * the 2A03's order, including the dummy reads and writes. Translated game code (tools/nesrecomp) and the
 * reference interpreter (nes_interp.h) are both made of these helpers, so they time every access alike. */
#ifndef NES_CPU_H
#define NES_CPU_H

#include "nes.h"

#define NES_A (n->s.cpu.a)
#define NES_X (n->s.cpu.x)
#define NES_Y (n->s.cpu.y)
#define NES_P (n->s.cpu.p)
#define NES_SP (n->s.cpu.sp)

static inline void nes_nz(Nes *n, uint8_t v)
{
    NES_P = (uint8_t)((NES_P & ~(NES_Z | NES_N)) | (v ? 0 : NES_Z) | (v & NES_N));
}

static inline bool nes_cross(uint16_t a, uint16_t b) { return (a & 0xFF00) != (b & 0xFF00); }

/* ---- addressing modes: the cycles after the operand bytes; return the effective address ---- */
static inline uint16_t nes_zpx(Nes *n, uint8_t zp)
{
    nes_read(n, zp);
    return (uint8_t)(zp + NES_X);
}

static inline uint16_t nes_zpy(Nes *n, uint8_t zp)
{
    nes_read(n, zp);
    return (uint8_t)(zp + NES_Y);
}

static inline uint16_t nes_idx(Nes *n, uint16_t base, uint8_t i, bool always)
{
    uint16_t addr = (uint16_t)(base + i);
    bool cross = nes_cross(base, addr);
    if (cross || always) nes_read(n, (uint16_t)(addr - (cross ? 0x100 : 0)));
    return addr;
}

static inline uint16_t nes_absx_r(Nes *n, uint16_t base) { return nes_idx(n, base, NES_X, false); }
static inline uint16_t nes_absx_w(Nes *n, uint16_t base) { return nes_idx(n, base, NES_X, true); }
static inline uint16_t nes_absy_r(Nes *n, uint16_t base) { return nes_idx(n, base, NES_Y, false); }
static inline uint16_t nes_absy_w(Nes *n, uint16_t base) { return nes_idx(n, base, NES_Y, true); }

static inline uint16_t nes_zp_word(Nes *n, uint8_t zp)
{
    uint8_t lo = nes_read(n, zp);
    return (uint16_t)(lo | (nes_read(n, (uint8_t)(zp + 1)) << 8));
}

static inline uint16_t nes_indx(Nes *n, uint8_t zp)
{
    nes_read(n, zp);
    return nes_zp_word(n, (uint8_t)(zp + NES_X));
}

static inline uint16_t nes_indy_r(Nes *n, uint8_t zp) { return nes_idx(n, nes_zp_word(n, zp), NES_Y, false); }
static inline uint16_t nes_indy_w(Nes *n, uint8_t zp) { return nes_idx(n, nes_zp_word(n, zp), NES_Y, true); }

static inline uint16_t nes_ind(Nes *n, uint16_t addr)   /* JMP ($xxxx), with the page wrap */
{
    uint8_t lo = nes_read(n, addr);
    return (uint16_t)(lo | (nes_read(n, (uint16_t)((addr & 0xFF00) | ((addr + 1) & 0xFF))) << 8));
}

/* ---- operations on a value ---- */
static inline void nes_lda(Nes *n, uint8_t v) { NES_A = v; nes_nz(n, v); }
static inline void nes_ldx(Nes *n, uint8_t v) { NES_X = v; nes_nz(n, v); }
static inline void nes_ldy(Nes *n, uint8_t v) { NES_Y = v; nes_nz(n, v); }
static inline void nes_and(Nes *n, uint8_t v) { nes_lda(n, NES_A & v); }
static inline void nes_ora(Nes *n, uint8_t v) { nes_lda(n, NES_A | v); }
static inline void nes_eor(Nes *n, uint8_t v) { nes_lda(n, NES_A ^ v); }

static inline void nes_adc(Nes *n, uint8_t v)
{
    uint16_t r = (uint16_t)(NES_A + v + (NES_P & NES_C));
    uint8_t p = NES_P & (uint8_t)~(NES_C | NES_V);
    if (~(NES_A ^ v) & (NES_A ^ r) & 0x80) p |= NES_V;
    if (r > 0xFF) p |= NES_C;
    NES_P = p;
    nes_lda(n, (uint8_t)r);
}

static inline void nes_sbc(Nes *n, uint8_t v) { nes_adc(n, (uint8_t)(v ^ 0xFF)); }

static inline void nes_cmp(Nes *n, uint8_t reg, uint8_t v)
{
    uint8_t p = NES_P & (uint8_t)~(NES_C | NES_Z | NES_N);
    if (reg >= v) p |= NES_C;
    if (reg == v) p |= NES_Z;
    p |= (uint8_t)(reg - v) & NES_N;
    NES_P = p;
}

static inline void nes_bit(Nes *n, uint8_t v)
{
    NES_P = (uint8_t)((NES_P & ~(NES_Z | NES_V | NES_N)) | ((NES_A & v) ? 0 : NES_Z) | (v & (NES_V | NES_N)));
}

static inline uint8_t nes_asl_v(Nes *n, uint8_t v)
{
    NES_P = (uint8_t)((NES_P & ~NES_C) | (v >> 7));
    v = (uint8_t)(v << 1);
    nes_nz(n, v);
    return v;
}

static inline uint8_t nes_lsr_v(Nes *n, uint8_t v)
{
    NES_P = (uint8_t)((NES_P & ~NES_C) | (v & 1));
    v >>= 1;
    nes_nz(n, v);
    return v;
}

static inline uint8_t nes_rol_v(Nes *n, uint8_t v)
{
    uint8_t c = NES_P & NES_C;
    NES_P = (uint8_t)((NES_P & ~NES_C) | (v >> 7));
    v = (uint8_t)((v << 1) | c);
    nes_nz(n, v);
    return v;
}

static inline uint8_t nes_ror_v(Nes *n, uint8_t v)
{
    uint8_t c = NES_P & NES_C;
    NES_P = (uint8_t)((NES_P & ~NES_C) | (v & 1));
    v = (uint8_t)((v >> 1) | (c << 7));
    nes_nz(n, v);
    return v;
}

static inline uint8_t nes_inc_v(Nes *n, uint8_t v) { v++; nes_nz(n, v); return v; }
static inline uint8_t nes_dec_v(Nes *n, uint8_t v) { v--; nes_nz(n, v); return v; }

/* read-modify-write: read, write the old value back, write the new one */
#define NES_RMW(n, addr, fn) do { uint16_t a_ = (addr); uint8_t v_ = nes_read(n, a_); nes_write(n, a_, v_); \
                                  nes_write(n, a_, fn(n, v_)); } while (0)

/* ---- control flow and the stack; pc = the address after the instruction's bytes ---- */
static inline void nes_implied(Nes *n, uint16_t pc) { nes_read(n, pc); }   /* the dummy read of the next byte */

static inline void nes_push(Nes *n, uint8_t v) { nes_write(n, (uint16_t)(0x100 | NES_SP--), v); }
static inline uint8_t nes_pop(Nes *n) { return nes_read(n, (uint16_t)(0x100 | ++NES_SP)); }

/* a conditional branch at pc (the next instruction): returns where execution goes */
static inline uint16_t nes_branch(Nes *n, bool taken, uint16_t pc, int8_t offset)
{
    if (!taken) return pc;
    if (n->s.cpu.run_irq && !n->s.cpu.prev_run_irq) n->s.cpu.run_irq = false;
    nes_read(n, pc);
    uint16_t to = (uint16_t)(pc + offset);
    if (nes_cross(pc, to)) nes_read(n, pc);
    return to;
}

/* JSR at op: opcode and low byte fetched by the caller; then the dummy read, the pushes and the high byte */
static inline void nes_jsr(Nes *n, uint16_t op)
{
    uint16_t ret = (uint16_t)(op + 2);
    nes_read(n, ret);
    nes_push(n, (uint8_t)(ret >> 8));
    nes_push(n, (uint8_t)ret);
    nes_fetch(n, ret, nes_prg(n, ret));
}

static inline uint16_t nes_rts(Nes *n, uint16_t pc)
{
    nes_implied(n, pc);
    nes_read(n, pc);
    uint8_t lo = nes_pop(n);
    uint16_t addr = (uint16_t)(lo | (nes_pop(n) << 8));
    nes_read(n, addr);
    return (uint16_t)(addr + 1);
}

static inline uint16_t nes_rti(Nes *n, uint16_t pc)
{
    nes_implied(n, pc);
    nes_read(n, pc);
    NES_P = nes_pop(n) & 0xCF;
    uint8_t lo = nes_pop(n);
    return (uint16_t)(lo | (nes_pop(n) << 8));
}

static inline void nes_pha(Nes *n, uint16_t pc) { nes_implied(n, pc); nes_push(n, NES_A); }
static inline void nes_php(Nes *n, uint16_t pc) { nes_implied(n, pc); nes_push(n, NES_P | NES_B | NES_U); }

static inline void nes_pla(Nes *n, uint16_t pc)
{
    nes_implied(n, pc);
    nes_read(n, pc);
    nes_lda(n, nes_pop(n));
}

static inline void nes_plp(Nes *n, uint16_t pc)
{
    nes_implied(n, pc);
    nes_read(n, pc);
    NES_P = nes_pop(n) & 0xCF;
}

static inline uint16_t nes_brk(Nes *n, uint16_t op)
{
    NesCpu *c = &n->s.cpu;
    nes_implied(n, (uint16_t)(op + 1));
    uint16_t ret = (uint16_t)(op + 2);
    nes_push(n, (uint8_t)(ret >> 8));
    nes_push(n, (uint8_t)ret);
    uint16_t vector = 0xFFFE;
    if (c->need_nmi) {
        c->need_nmi = false;
        vector = 0xFFFA;
    }
    nes_push(n, NES_P | NES_B | NES_U);
    NES_P |= NES_I;
    uint8_t lo = nes_read(n, vector);
    uint16_t to = (uint16_t)(lo | (nes_read(n, (uint16_t)(vector + 1)) << 8));
    c->prev_need_nmi = false;
    return to;
}

#endif
