/* Runtime context for C code emitted by tools/gcrecomp.
 * Guest registers follow the PowerPC / Gekko (750CXe) model: paired singles
 * live in fpr[] (ps0) and ps1[]. Memory is big-endian and reached through the
 * read/write callbacks so the GameCube runtime owns the address map. */
#ifndef GCRECOMP_CTX_H
#define GCRECOMP_CTX_H

#include <stdint.h>

typedef struct GcCtx GcCtx;
struct GcCtx {
    uint32_t gpr[32];
    double fpr[32];     /* FPR / paired-single ps0 */
    double ps1[32];     /* paired-single ps1 */
    uint32_t cr;        /* 8 fields x 4 bits (LT GT EQ SO), CR0 in the top nibble */
    uint32_t lr;
    uint32_t ctr;
    uint32_t xer;       /* SO 0x80000000, OV 0x40000000, CA 0x20000000, byte count in bits 0-6 */
    uint32_t fpscr;
    uint32_t gqr[8];
    uint32_t pc;

    void *mem;
    uint8_t (*read8)(GcCtx *ctx, uint32_t addr);
    uint16_t (*read16)(GcCtx *ctx, uint32_t addr);
    uint32_t (*read32)(GcCtx *ctx, uint32_t addr);
    uint64_t (*read64)(GcCtx *ctx, uint32_t addr);
    void (*write8)(GcCtx *ctx, uint32_t addr, uint8_t v);
    void (*write16)(GcCtx *ctx, uint32_t addr, uint16_t v);
    void (*write32)(GcCtx *ctx, uint32_t addr, uint32_t v);
    void (*write64)(GcCtx *ctx, uint32_t addr, uint64_t v);

    /* Called for instructions or targets the recompiler could not translate. */
    void (*unimplemented)(GcCtx *ctx, uint32_t pc, uint32_t insn);
};

typedef void (*GcFunc)(GcCtx *ctx);

typedef struct {
    uint32_t addr;
    GcFunc fn;
} GcFuncEntry;

/* Defined in the generated gc_dispatch.c, sorted by address. */
extern const GcFuncEntry gc_functions[];
extern const uint32_t gc_function_count;
extern const uint32_t gc_entry_point;

static inline GcFunc gc_lookup(uint32_t addr)
{
    uint32_t lo = 0, hi = gc_function_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (gc_functions[mid].addr < addr) lo = mid + 1;
        else hi = mid;
    }
    if (lo < gc_function_count && gc_functions[lo].addr == addr) return gc_functions[lo].fn;
    return 0;
}

static inline void gc_dispatch(GcCtx *ctx, uint32_t addr)
{
    GcFunc fn = gc_lookup(addr);
    if (fn) fn(ctx);
    else if (ctx->unimplemented) ctx->unimplemented(ctx, addr, 0);
}

static inline void gc_unimplemented(GcCtx *ctx, uint32_t pc, uint32_t insn)
{
    if (ctx->unimplemented) ctx->unimplemented(ctx, pc, insn);
}

/* CR helpers: field f, bit 0=LT 1=GT 2=EQ 3=SO. */
static inline uint32_t gc_cr_bit(const GcCtx *ctx, uint32_t bit)
{
    return (ctx->cr >> (31 - bit)) & 1;
}

static inline void gc_cmp(GcCtx *ctx, uint32_t field, int64_t a, int64_t b)
{
    uint32_t v = a < b ? 8 : a > b ? 4 : 2;
    v |= (ctx->xer >> 31) & 1;
    uint32_t shift = 28 - 4 * field;
    ctx->cr = (ctx->cr & ~(0xFu << shift)) | (v << shift);
}

static inline void gc_set_cr0(GcCtx *ctx, uint32_t result)
{
    gc_cmp(ctx, 0, (int32_t)result, 0);
}

/* Rotate-left and mask helpers used by rlwinm/rlwimi/rlwnm. */
static inline uint32_t gc_rotl32(uint32_t v, uint32_t n)
{
    n &= 31;
    return n ? (v << n) | (v >> (32 - n)) : v;
}

static inline uint32_t gc_mask32(uint32_t mb, uint32_t me)
{
    uint32_t m = 0;
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t bit = i; /* 0 = MSB */
        int in = mb <= me ? (bit >= mb && bit <= me) : (bit >= mb || bit <= me);
        if (in) m |= 0x80000000u >> bit;
    }
    return m;
}

#endif
