/* gcrecomp: NSO's GameCube (PowerPC 750CXe / Gekko) static recompiler.
 * Usage: gcrecomp <input.dol> <outdir>   translate a DOL to C
 *        gcrecomp --selftest            in-memory end-to-end test
 *        gcrecomp --list <input.dol>    print sections and discovered functions */
#define _DEFAULT_SOURCE
#include "dol.h"
#include <unistd.h>
#include "gcrecomp_ctx.h"

#include <stdarg.h>
#include <stdlib.h>

/* ---------- dynamic arrays ---------- */

typedef struct {
    uint32_t *v;
    size_t n, cap;
} U32Vec;

static void vec_push(U32Vec *a, uint32_t x)
{
    if (a->n == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 64;
        a->v = realloc(a->v, a->cap * sizeof *a->v);
        if (!a->v) { fprintf(stderr, "gcrecomp: out of memory\n"); exit(1); }
    }
    a->v[a->n++] = x;
}

static int u32_cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* Sorts and removes duplicates; returns the new count. */
static size_t vec_sort_unique(U32Vec *a)
{
    if (a->n == 0) return 0;
    qsort(a->v, a->n, sizeof *a->v, u32_cmp);
    size_t w = 1;
    for (size_t i = 1; i < a->n; i++)
        if (a->v[i] != a->v[w - 1]) a->v[w++] = a->v[i];
    return a->n = w;
}

static int vec_has(const U32Vec *a, uint32_t x)
{
    size_t lo = 0, hi = a->n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (a->v[mid] < x) lo = mid + 1;
        else hi = mid;
    }
    return lo < a->n && a->v[lo] == x;
}

/* ---------- instruction decoding ---------- */

typedef struct {
    uint32_t w, op, rd, ra, rb, xo, bo, bi, spr;
    int32_t simm;   /* D-form immediate, sign-extended */
    uint32_t uimm;  /* D-form immediate, zero-extended */
    int32_t target; /* absolute branch target, -1 if none */
    int lk, aa;
} Insn;

static int32_t sext(uint32_t v, int bits)
{
    uint32_t m = 1u << (bits - 1);
    return (int32_t)((v ^ m) - m);
}

static void decode(uint32_t pc, uint32_t w, Insn *d)
{
    *d = (Insn){0};
    d->w = w;
    d->op = w >> 26;
    d->rd = (w >> 21) & 31;
    d->ra = (w >> 16) & 31;
    d->rb = (w >> 11) & 31;
    d->simm = sext(w & 0xFFFF, 16);
    d->uimm = w & 0xFFFF;
    d->lk = w & 1;
    d->aa = (w >> 1) & 1;
    d->bo = d->rd;
    d->bi = d->ra;
    d->xo = (w >> 1) & 0x3FF;
    d->spr = ((w >> 16) & 0x1F) | (((w >> 11) & 0x1F) << 5);
    d->target = -1;
    if (d->op == 18) {
        int32_t li = sext(w & 0x03FFFFFC, 26);
        d->target = d->aa ? li : (int32_t)pc + li;
    } else if (d->op == 16) {
        int32_t bd = sext(w & 0xFFFC, 16);
        d->target = d->aa ? bd : (int32_t)pc + bd;
    }
}

static int is_blr(uint32_t w) { return w == 0x4E800020u; }

/* Unconditional branch (not a call): b/ba, or bc/bclr/bcctr with BO=1x1xx. */
static int is_uncond_jump(const Insn *d)
{
    if (d->op == 18) return !d->lk;
    if (d->op == 16) return !d->lk && (d->bo & 0x14) == 0x14;
    if (d->op == 19 && (d->xo == 16 || d->xo == 528)) return !d->lk && (d->bo & 0x14) == 0x14;
    return 0;
}

/* ---------- functions ---------- */

typedef struct {
    uint32_t start, end; /* [start, end) */
    U32Vec labels;       /* local branch targets inside the function */
} Func;

typedef struct {
    const Dol *dol;
    Func *f;
    size_t n, cap;
    size_t unsupported;
} Program;

static void add_func(Program *p, uint32_t start, uint32_t end)
{
    if (p->n == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 64;
        p->f = realloc(p->f, p->cap * sizeof *p->f);
        if (!p->f) { fprintf(stderr, "gcrecomp: out of memory\n"); exit(1); }
    }
    p->f[p->n++] = (Func){start, end, {0}};
}

/* Function starts: the entry point plus every bl/bla target in text sections.
 * A function runs until the first blr / unconditional jump that is followed by
 * padding, the next function start, or the end of its section. */
static Func *func_containing(Program *p, uint32_t a);
static int discover(Program *p, char *err, size_t errsz)
{
    const Dol *dol = p->dol;
    U32Vec starts = {0};
    if (!dol_is_text(dol, dol->entry)) {
        snprintf(err, errsz, "entry point 0x%08X is not in a text section", dol->entry);
        return -1;
    }
    vec_push(&starts, dol->entry);
    for (int i = 0; i < dol->section_count; i++) {
        const DolSection *s = &dol->sections[i];
        if (!s->text) continue;
        for (uint32_t a = s->addr; a - s->addr + 4 <= s->size; a += 4) {
            uint32_t w = 0;
            dol_read32(dol, a, &w);
            Insn d;
            decode(a, w, &d);
            if (d.op == 18 && d.lk && dol_is_text(dol, (uint32_t)d.target))
                vec_push(&starts, (uint32_t)d.target);
        }
    }
    vec_sort_unique(&starts);

  for (int changed = 1; changed;) {
    changed = 0;
    p->n = 0;
    for (int i = 0; i < dol->section_count; i++) {
        const DolSection *s = &dol->sections[i];
        if (!s->text) continue;
        uint32_t send = s->addr + (s->size & ~3u);
        for (size_t k = 0; k < starts.n; k++) {
            uint32_t st = starts.v[k];
            if (st < s->addr || st >= send) continue;
            uint32_t limit = send;
            if (k + 1 < starts.n && starts.v[k + 1] < limit && starts.v[k + 1] > st) limit = starts.v[k + 1];
            uint32_t a = st;
            for (; a < limit; a += 4) {
                uint32_t w = 0;
                dol_read32(dol, a, &w);
                Insn d;
                decode(a, w, &d);
                if (!is_blr(w) && !is_uncond_jump(&d)) continue;
                uint32_t next;
                /* Terminator followed by padding or a new function: end here. */
                if (a + 4 >= limit || (dol_read32(dol, a + 4, &next) == 0 && (next == 0 || vec_has(&starts, a + 4))))
                    { a += 4; break; }
            }
            if (a > limit) a = limit;
            add_func(p, st, a);
        }
    }
    /* Branch targets outside every discovered function become new functions. */
    for (size_t fi = 0; fi < p->n; fi++) {
        for (uint32_t a = p->f[fi].start; a < p->f[fi].end; a += 4) {
            uint32_t w = 0;
            dol_read32(dol, a, &w);
            Insn d;
            decode(a, w, &d);
            if (d.op != 16 && d.op != 18) continue;
            uint32_t t = (uint32_t)d.target;
            Func *owner = func_containing(p, t);
            uint32_t prev = 0;
            int after_end = owner && t > owner->start && dol_read32(dol, t - 4, &prev) == 0 && prev == 0x4E800020u;
            if (dol_is_text(dol, t) && (!owner || after_end) && !vec_has(&starts, t)) {
                vec_push(&starts, t);
                changed = 1;
            }
        }
    }
    if (changed) vec_sort_unique(&starts);
  }
    free(starts.v);
    if (p->n == 0) {
        snprintf(err, errsz, "no functions discovered");
        return -1;
    }
    return 0;
}

static Func *func_containing(Program *p, uint32_t a)
{
    for (size_t i = 0; i < p->n; i++)
        if (a >= p->f[i].start && a < p->f[i].end) return &p->f[i];
    return NULL;
}

/* ---------- C emission ---------- */

typedef struct {
    FILE *out;
    Program *p;
    Func *f;
} Emit;

static void o(Emit *e, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(e->out, fmt, ap);
    va_end(ap);
}

static void unsupported(Emit *e, uint32_t pc, const Insn *d, const char *why)
{
    e->p->unsupported++;
    o(e, "    gc_unimplemented(ctx, 0x%08Xu, 0x%08Xu); /* %s */\n", pc, d->w, why);
}

/* BO bits (MSB first): 0 = decrement CTR, 1 = CTR==0 test sense, 2 = ignore CR, 3 = CR sense. */
static void emit_cond_fixed(Emit *e, const Insn *d, char *cond, size_t n)
{
    uint32_t bo = d->bo;
    char ctr[64] = "", cr[64] = "";
    if (!(bo & 0x04)) o(e, "    ctx->ctr--;\n");
    if (!(bo & 0x04)) snprintf(ctr, sizeof ctr, "%s", (bo & 0x02) ? "ctx->ctr == 0" : "ctx->ctr != 0");
    if (!(bo & 0x10)) snprintf(cr, sizeof cr, "gc_cr_bit(ctx, %u) == %u", d->bi, (bo & 0x08) ? 1 : 0);
    if (*ctr && *cr) snprintf(cond, n, "(%s) && (%s)", ctr, cr);
    else if (*ctr) snprintf(cond, n, "%s", ctr);
    else if (*cr) snprintf(cond, n, "%s", cr);
    else snprintf(cond, n, "1");
}

/* Branch to target: local label -> goto, known function -> call/tail, else dispatch. */
static void emit_target(Emit *e, uint32_t pc, uint32_t target, int lk, const char *indent)
{
    if (!lk && func_containing(e->p, target) == e->f && vec_has(&e->f->labels, target)) {
        o(e, "%sgoto L_%08X;\n", indent, target);
    } else if (lk) {
        o(e, "%sctx->lr = 0x%08Xu; gc_dispatch(ctx, 0x%08Xu);\n", indent, pc + 4, target);
    } else {
        o(e, "%sgc_dispatch(ctx, 0x%08Xu); return; /* tail branch */\n", indent, target);
    }
}

static const char *spr_name(uint32_t spr)
{
    switch (spr) {
    case 1: return "xer";
    case 8: return "lr";
    case 9: return "ctr";
    default: return NULL;
    }
}

static void emit_spr(Emit *e, uint32_t pc, const Insn *d, int to_spr)
{
    const char *n = spr_name(d->spr);
    if (n) {
        if (to_spr) o(e, "    ctx->%s = ctx->gpr[%u];\n", n, d->rd);
        else o(e, "    ctx->gpr[%u] = ctx->%s;\n", d->rd, n);
    } else if (d->spr >= 912 && d->spr <= 919) {
        if (to_spr) o(e, "    ctx->gqr[%u] = ctx->gpr[%u];\n", d->spr - 912, d->rd);
        else o(e, "    ctx->gpr[%u] = ctx->gqr[%u];\n", d->rd, d->spr - 912);
    } else {
        unsupported(e, pc, d, to_spr ? "mtspr" : "mfspr");
    }
}

/* Load/store: D-form and X-form. kind: mnemonic */
static void emit_mem(Emit *e, uint32_t pc, const Insn *d)
{
    uint32_t op = d->op;
    int update = op == 33 || op == 35 || op == 37 || op == 39 || op == 41 || op == 43 || op == 45;
    int indexed = op == 31;
    char ea[64];
    if (indexed) snprintf(ea, sizeof ea, "(ctx->gpr[%u] + %s)", d->ra, d->ra ? "" : "0");
    else if (update || d->ra) snprintf(ea, sizeof ea, "(ctx->gpr[%u] + %d)", d->ra, d->simm);
    else snprintf(ea, sizeof ea, "((uint32_t)%d)", d->simm);
    if (indexed && !d->ra) snprintf(ea, sizeof ea, "ctx->gpr[%u]", d->rb);
    else if (indexed) snprintf(ea, sizeof ea, "(ctx->gpr[%u] + ctx->gpr[%u])", d->ra, d->rb);

    const char *rd = NULL, *wr = NULL;
    switch (op) {
    case 34: case 35: rd = "read8"; break;
    case 40: case 41: rd = "read16"; break;
    case 32: case 33: rd = "read32"; break;
    case 42: case 43: rd = "read16"; break;
    case 36: case 37: wr = "write32"; break;
    case 38: case 39: wr = "write8"; break;
    case 44: case 45: wr = "write16"; break;
    case 31:
        switch (d->xo) {
        case 87: rd = "read8"; break;
        case 279: rd = "read16"; break;
        case 23: rd = "read32"; break;
        case 343: rd = "read16"; break;
        case 215: wr = "write8"; break;
        case 407: wr = "write16"; break;
        case 151: wr = "write32"; break;
        default: unsupported(e, pc, d, "indexed load/store or other"); return;
        }
        break;
    default: unsupported(e, pc, d, "load/store"); return;
    }
    if (rd) {
        if (op == 42 || op == 43 || (op == 31 && d->xo == 343))
            o(e, "    ctx->gpr[%u] = (uint32_t)(int32_t)(int16_t)ctx->%s(ctx, %s);\n", d->rd, rd, ea);
        else
            o(e, "    ctx->gpr[%u] = ctx->%s(ctx, %s);\n", d->rd, rd, ea);
    } else {
        o(e, "    ctx->%s(ctx, %s, (%s)ctx->gpr[%u]);\n", wr, ea,
          wr[5] == '8' ? "uint8_t" : wr[5] == '1' ? "uint16_t" : "uint32_t", d->rd);
    }
    if (update) o(e, "    ctx->gpr[%u] = %s;\n", d->ra, ea);
}

static void emit_fp_mem(Emit *e, uint32_t pc, const Insn *d)
{
    char ea[64];
    if (d->ra) snprintf(ea, sizeof ea, "(ctx->gpr[%u] + %d)", d->ra, d->simm);
    else snprintf(ea, sizeof ea, "((uint32_t)%d)", d->simm);
    switch (d->op) {
    case 48: o(e, "    { uint32_t b = ctx->read32(ctx, %s); float f; memcpy(&f, &b, 4); ctx->fpr[%u] = f; ctx->ps1[%u] = f; }\n", ea, d->rd, d->rd); break;
    case 50: o(e, "    { uint64_t b = ctx->read64(ctx, %s); memcpy(&ctx->fpr[%u], &b, 8); }\n", ea, d->rd); break;
    case 52: o(e, "    { float f = (float)ctx->fpr[%u]; uint32_t b; memcpy(&b, &f, 4); ctx->write32(ctx, %s, b); }\n", d->rd, ea); break;
    case 54: o(e, "    { uint64_t b; memcpy(&b, &ctx->fpr[%u], 8); ctx->write64(ctx, %s, b); }\n", d->rd, ea); break;
    default: unsupported(e, pc, d, "fp load/store with update"); break;
    }
}

static void emit_31(Emit *e, uint32_t pc, const Insn *d)
{
    uint32_t r = d->rd, a = d->ra, b = d->rb, xo = d->xo;
    int rc = d->w & 1;
    const char *g = "ctx->gpr";
    switch (xo) {
    case 266: o(e, "    %s[%u] = %s[%u] + %s[%u];\n", g, r, g, a, g, b); break;            /* add */
    case 40:  o(e, "    %s[%u] = %s[%u] - %s[%u];\n", g, r, g, b, g, a); break;            /* subf */
    case 235: o(e, "    %s[%u] = %s[%u] * %s[%u];\n", g, r, g, a, g, b); break;            /* mullw */
    case 491: o(e, "    %s[%u] = (!%s[%u] || (%s[%u] == 0x80000000u && %s[%u] == 0xFFFFFFFFu)) ? 0 : (uint32_t)((int32_t)%s[%u] / (int32_t)%s[%u]);\n", g, r, g, b, g, a, g, b, g, a, g, b); break; /* divw */
    case 459: o(e, "    %s[%u] = %s[%u] ? %s[%u] / %s[%u] : 0;\n", g, r, g, b, g, a, g, b); break; /* divwu */
    case 104: o(e, "    %s[%u] = 0u - %s[%u];\n", g, r, g, a); break;                      /* neg */
    case 28:  o(e, "    %s[%u] = %s[%u] & %s[%u];\n", g, a, g, r, g, b); break;            /* and */
    case 60:  o(e, "    %s[%u] = %s[%u] & ~%s[%u];\n", g, a, g, r, g, b); break;           /* andc */
    case 444: o(e, "    %s[%u] = %s[%u] | %s[%u];\n", g, a, g, r, g, b); break;            /* or */
    case 412: o(e, "    %s[%u] = %s[%u] | ~%s[%u];\n", g, a, g, r, g, b); break;           /* orc */
    case 316: o(e, "    %s[%u] = %s[%u] ^ %s[%u];\n", g, a, g, r, g, b); break;            /* xor */
    case 124: o(e, "    %s[%u] = ~(%s[%u] | %s[%u]);\n", g, a, g, r, g, b); break;         /* nor */
    case 476: o(e, "    %s[%u] = ~(%s[%u] & %s[%u]);\n", g, a, g, r, g, b); break;         /* nand */
    case 284: o(e, "    %s[%u] = ~(%s[%u] ^ %s[%u]);\n", g, a, g, r, g, b); break;         /* eqv */
    case 24:  o(e, "    %s[%u] = (%s[%u] & 32) ? 0 : %s[%u] << (%s[%u] & 31);\n", g, a, g, b, g, r, g, b); break; /* slw */
    case 536: o(e, "    %s[%u] = (%s[%u] & 32) ? 0 : %s[%u] >> (%s[%u] & 31);\n", g, a, g, b, g, r, g, b); break; /* srw */
    case 792: o(e, "    %s[%u] = (%s[%u] & 32) ? (uint32_t)((int32_t)%s[%u] >> 31) : (uint32_t)((int32_t)%s[%u] >> (%s[%u] & 31));\n", g, a, g, b, g, r, g, r, g, b); break; /* sraw */
    case 824: o(e, "    %s[%u] = (uint32_t)((int32_t)%s[%u] >> %u);\n", g, a, g, r, b); break; /* srawi */
    case 954: o(e, "    %s[%u] = (uint32_t)(int32_t)(int8_t)%s[%u];\n", g, a, g, r); break;  /* extsb */
    case 922: o(e, "    %s[%u] = (uint32_t)(int32_t)(int16_t)%s[%u];\n", g, a, g, r); break; /* extsh */
    case 26:  o(e, "    %s[%u] = %s[%u] ? (uint32_t)__builtin_clz(%s[%u]) : 32u;\n", g, a, g, r, g, r); break; /* cntlzw */
    case 23: case 87: case 279: case 343: case 151: case 215: case 407: emit_mem(e, pc, d); return;
    case 0:   o(e, "    gc_cmp(ctx, %u, (int32_t)%s[%u], (int32_t)%s[%u]);\n", r >> 2, g, a, g, b); return;  /* cmp */
    case 32:  o(e, "    gc_cmp(ctx, %u, (int64_t)%s[%u], (int64_t)%s[%u]);\n", r >> 2, g, a, g, b); return; /* cmpl */
    case 339: emit_spr(e, pc, d, 0); return;                                               /* mfspr */
    case 467: emit_spr(e, pc, d, 1); return;                                               /* mtspr */
    case 19:  o(e, "    %s[%u] = ctx->cr;\n", g, r); return;                               /* mfcr */
    case 144: o(e, "    { uint32_t m = 0; for (int i = 0; i < 8; i++) if ((0x%Xu >> (7 - i)) & 1) m |= 0xFu << (28 - 4 * i); ctx->cr = (ctx->cr & ~m) | (%s[%u] & m); }\n", (d->w >> 12) & 0xFF, g, r); return; /* mtcrf */
    case 83:  unsupported(e, pc, d, "mfmsr"); return;
    default: unsupported(e, pc, d, "opcode 31"); return;
    }
    if (rc) o(e, "    gc_set_cr0(ctx, %s[%u]);\n", g, xo == 28 || xo == 60 || xo == 444 || xo == 412 || xo == 316 || xo == 124 || xo == 476 || xo == 284 || xo == 24 || xo == 536 || xo == 792 || xo == 824 || xo == 954 || xo == 922 || xo == 26 ? a : r);
}

static void emit_19(Emit *e, uint32_t pc, const Insn *d)
{
    char cond[160];
    if (d->xo == 16 || d->xo == 528) {
        emit_cond_fixed(e, d, cond, sizeof cond);
        const char *reg = d->xo == 16 ? "lr" : "ctr";
        if (d->xo == 16 && is_blr(d->w)) { o(e, "    return;\n"); return; }
        if (d->lk) {
            o(e, "    if (%s) { uint32_t t = ctx->%s; ctx->lr = 0x%08Xu; gc_dispatch(ctx, t); }\n", cond, reg, pc + 4);
        } else {
            o(e, "    if (%s) { gc_dispatch(ctx, ctx->%s); return; }\n", cond, reg);
        }
        return;
    }
    unsupported(e, pc, d, "opcode 19");
}

static void emit_insn(Emit *e, uint32_t pc, uint32_t w)
{
    Insn d;
    decode(pc, w, &d);
    const char *g = "ctx->gpr";
    uint32_t r = d.rd, a = d.ra, b = d.rb;
    int rc = w & 1;
    char cond[160];
    o(e, "    /* %08X: %08X */\n", pc, w);
    switch (d.op) {
    case 14: /* addi (li when rA=0) */
        if (a) o(e, "    %s[%u] = %s[%u] + %d;\n", g, r, g, a, d.simm);
        else o(e, "    %s[%u] = (uint32_t)%d;\n", g, r, d.simm);
        return;
    case 15: /* addis (lis when rA=0) */
        if (a) o(e, "    %s[%u] = %s[%u] + 0x%08Xu;\n", g, r, g, a, d.uimm << 16);
        else o(e, "    %s[%u] = 0x%08Xu;\n", g, r, d.uimm << 16);
        return;
    case 12: case 13: /* addic, addic. */
        o(e, "    { uint64_t s = (uint64_t)%s[%u] + (uint32_t)%d; %s[%u] = (uint32_t)s; ctx->xer = (ctx->xer & ~0x20000000u) | (s >> 32 ? 0x20000000u : 0); }\n", g, a, d.simm, g, r);
        if (d.op == 13) o(e, "    gc_set_cr0(ctx, %s[%u]);\n", g, r);
        return;
    case 8: /* subfic */
        o(e, "    { uint32_t v = (uint32_t)%d; ctx->xer = (ctx->xer & ~0x20000000u) | (v >= %s[%u] ? 0x20000000u : 0); %s[%u] = v - %s[%u]; }\n", d.simm, g, a, g, r, g, a);
        return;
    case 7: o(e, "    %s[%u] = (uint32_t)((int32_t)%s[%u] * %d);\n", g, r, g, a, d.simm); return; /* mulli */
    case 24: o(e, "    %s[%u] = %s[%u] | 0x%Xu;\n", g, a, g, r, d.uimm); return;           /* ori */
    case 25: o(e, "    %s[%u] = %s[%u] | 0x%08Xu;\n", g, a, g, r, d.uimm << 16); return;   /* oris */
    case 26: o(e, "    %s[%u] = %s[%u] ^ 0x%Xu;\n", g, a, g, r, d.uimm); return;           /* xori */
    case 27: o(e, "    %s[%u] = %s[%u] ^ 0x%08Xu;\n", g, a, g, r, d.uimm << 16); return;   /* xoris */
    case 28: o(e, "    %s[%u] = %s[%u] & 0x%Xu; gc_set_cr0(ctx, %s[%u]);\n", g, a, g, r, d.uimm, g, a); return; /* andi. */
    case 29: o(e, "    %s[%u] = %s[%u] & 0x%08Xu; gc_set_cr0(ctx, %s[%u]);\n", g, a, g, r, d.uimm << 16, g, a); return; /* andis. */
    case 20: /* rlwimi */
        o(e, "    { uint32_t m = gc_mask32(%u, %u); %s[%u] = (gc_rotl32(%s[%u], %u) & m) | (%s[%u] & ~m); }\n", (w >> 6) & 31, (w >> 1) & 31, g, a, g, r, b, g, a);
        if (rc) o(e, "    gc_set_cr0(ctx, %s[%u]);\n", g, a);
        return;
    case 21: /* rlwinm */
        o(e, "    %s[%u] = gc_rotl32(%s[%u], %u) & gc_mask32(%u, %u);\n", g, a, g, r, b, (w >> 6) & 31, (w >> 1) & 31);
        if (rc) o(e, "    gc_set_cr0(ctx, %s[%u]);\n", g, a);
        return;
    case 23: /* rlwnm */
        o(e, "    %s[%u] = gc_rotl32(%s[%u], %s[%u]) & gc_mask32(%u, %u);\n", g, a, g, r, g, b, (w >> 6) & 31, (w >> 1) & 31);
        if (rc) o(e, "    gc_set_cr0(ctx, %s[%u]);\n", g, a);
        return;
    case 11: o(e, "    gc_cmp(ctx, %u, (int32_t)%s[%u], %d);\n", r >> 2, g, a, d.simm); return;            /* cmpi */
    case 10: o(e, "    gc_cmp(ctx, %u, (int64_t)%s[%u], (int64_t)0x%Xu);\n", r >> 2, g, a, d.uimm); return; /* cmpli */
    case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39:
    case 40: case 41: case 42: case 43: case 44: case 45:
        emit_mem(e, pc, &d); return;
    case 48: case 49: case 50: case 51: case 52: case 53: case 54: case 55:
        emit_fp_mem(e, pc, &d); return;
    case 18: /* b, bl */
        emit_target(e, pc, (uint32_t)d.target, d.lk, "    ");
        return;
    case 16: /* bc */
        emit_cond_fixed(e, &d, cond, sizeof cond);
        o(e, "    if (%s) {\n", cond);
        emit_target(e, pc, (uint32_t)d.target, d.lk, "        ");
        o(e, "    }\n");
        return;
    case 19: emit_19(e, pc, &d); return;
    case 31: emit_31(e, pc, &d); break;
    case 4:  unsupported(e, pc, &d, "paired-single (opcode 4) skeleton"); return;
    case 56: case 57: case 60: case 61: unsupported(e, pc, &d, "psq_l/psq_st skeleton"); return;
    case 59: case 63: unsupported(e, pc, &d, "floating-point skeleton"); return;
    case 17: unsupported(e, pc, &d, "sc"); return;
    default: unsupported(e, pc, &d, "unknown opcode"); return;
    }
}

static void collect_labels(Program *p, Func *f)
{
    for (uint32_t a = f->start; a < f->end; a += 4) {
        uint32_t w = 0;
        dol_read32(p->dol, a, &w);
        Insn d;
        decode(a, w, &d);
        if ((d.op == 16 || (d.op == 18 && !d.lk)) && (uint32_t)d.target >= f->start && (uint32_t)d.target < f->end)
            vec_push(&f->labels, (uint32_t)d.target);
    }
    vec_sort_unique(&f->labels);
}

static void emit_func(Emit *e, Func *f)
{
    e->f = f;
    collect_labels(e->p, f);
    o(e, "void gc_%08X(GcCtx *ctx)\n{\n", f->start);
    for (uint32_t a = f->start; a < f->end; a += 4) {
        uint32_t w = 0;
        dol_read32(e->p->dol, a, &w);
        if (vec_has(&f->labels, a)) o(e, "L_%08X:;\n", a);
        emit_insn(e, a, w);
    }
    o(e, "}\n\n");
}

/* ---------- driver ---------- */

static int write_outputs(Program *p, const char *dir, char *err, size_t errsz)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/gc_funcs.c", dir);
    FILE *fp = fopen(path, "w");
    if (!fp) { snprintf(err, errsz, "cannot write %.200s", path); return -1; }
    fprintf(fp, "/* Generated by tools/gcrecomp. Do not edit. */\n#include \"gcrecomp_ctx.h\"\n#include <string.h>\n\n");
    Emit e = {fp, p, NULL};
    for (size_t i = 0; i < p->n; i++) {
        fprintf(fp, "void gc_%08X(GcCtx *ctx);\n", p->f[i].start);
    }
    fprintf(fp, "\n");
    for (size_t i = 0; i < p->n; i++) emit_func(&e, &p->f[i]);
    fclose(fp);

    snprintf(path, sizeof path, "%s/gc_dispatch.c", dir);
    fp = fopen(path, "w");
    if (!fp) { snprintf(err, errsz, "cannot write %.200s", path); return -1; }
    fprintf(fp, "/* Generated by tools/gcrecomp. Do not edit. */\n#include \"gcrecomp_ctx.h\"\n\n");
    for (size_t i = 0; i < p->n; i++) fprintf(fp, "void gc_%08X(GcCtx *ctx);\n", p->f[i].start);
    fprintf(fp, "\nconst GcFuncEntry gc_functions[] = {\n");
    for (size_t i = 0; i < p->n; i++) fprintf(fp, "    {0x%08Xu, gc_%08X},\n", p->f[i].start, p->f[i].start);
    fprintf(fp, "};\nconst uint32_t gc_function_count = %zu;\nconst uint32_t gc_entry_point = 0x%08Xu;\n", p->n, p->dol->entry);
    fclose(fp);
    return 0;
}

static int load_file(const char *path, uint8_t **data, size_t *size)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n < 0) { fclose(fp); return -1; }
    *data = malloc((size_t)n ? (size_t)n : 1);
    *size = fread(*data, 1, (size_t)n, fp);
    fclose(fp);
    return *size == (size_t)n ? 0 : -1;
}

static int translate(const uint8_t *data, size_t size, const char *outdir, int list, Program *p, char *err, size_t errsz)
{
    Dol *dol = calloc(1, sizeof *dol);
    if (!dol || dol_parse(data, size, dol, err, errsz) != 0) { free(dol); return -1; }
    p->dol = dol;
    if (discover(p, err, errsz) != 0) return -1;
    if (list) {
        printf("entry 0x%08X  bss 0x%08X+0x%X\n", dol->entry, dol->bss_addr, dol->bss_size);
        for (int i = 0; i < dol->section_count; i++) {
            DolSection *s = &dol->sections[i];
            printf("%s%d file 0x%06X addr 0x%08X size 0x%X\n", s->text ? "text" : "data", i, s->offset, s->addr, s->size);
        }
        for (size_t i = 0; i < p->n; i++) printf("func 0x%08X..0x%08X (%u insns)\n", p->f[i].start, p->f[i].end, (p->f[i].end - p->f[i].start) / 4);
        return 0;
    }
    return write_outputs(p, outdir, err, errsz);
}

static void program_free(Program *p)
{
    for (size_t i = 0; i < p->n; i++) free(p->f[i].labels.v);
    free(p->f);
    free((void *)p->dol);
}

#include "selftest.h"

int main(int argc, char **argv)
{
    char err[256] = "";
    Program p = {0};
    int rc;
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) return selftest();
    if (argc == 3 && strcmp(argv[1], "--list") == 0) {
        uint8_t *data; size_t size;
        if (load_file(argv[2], &data, &size) != 0) { fprintf(stderr, "gcrecomp: cannot read %s\n", argv[2]); return 1; }
        rc = translate(data, size, NULL, 1, &p, err, sizeof err);
        if (rc == 0) printf("%zu functions\n", p.n);
    } else if (argc == 3) {
        uint8_t *data; size_t size;
        if (load_file(argv[1], &data, &size) != 0) { fprintf(stderr, "gcrecomp: cannot read %s\n", argv[1]); return 1; }
        rc = translate(data, size, argv[2], 0, &p, err, sizeof err);
        if (rc == 0) printf("gcrecomp: %zu functions, %zu unsupported instructions -> %s/gc_funcs.c, %s/gc_dispatch.c\n", p.n, p.unsupported, argv[2], argv[2]);
    } else {
        fprintf(stderr, "usage: gcrecomp <input.dol> <outdir>\n       gcrecomp --list <input.dol>\n       gcrecomp --selftest\n");
        return 2;
    }
    if (rc != 0) fprintf(stderr, "gcrecomp: %s\n", err);
    program_free(&p);
    return rc != 0;
}
