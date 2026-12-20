/* nescore_ctx.h - NSO NES framework (nescore): shared by the NES ports; see docs/NESCORE.md. */
/* nescore_ctx.h -- raw x86-64 contexts for NES ports with a blocking call stack.
 *
 * The lift runs a blocking C call stack, and a suspend/rewind point has to
 * keep that stack (the title/select/stage continuation) intact.  These are
 * plain register records rather than the libc jmp_buf (which glibc mangles
 * with the per-process pointer guard): they can be copied in a snapshot and
 * relocated when a snapshot is loaded, and used to switch a dedicated game
 * stack in and out of the host's thread. */
#ifndef NESCORE_CTX_H
#define NESCORE_CTX_H

#include <stdint.h>

/* rsp, rbp, rbx, r12-r15, rip -- the offsets are used by nescore_ctx.c. */
typedef struct {
    uint64_t rsp;
    uint64_t rbp;
    uint64_t rbx;
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
    uint64_t rip;
} NescoreContext;
_Static_assert(sizeof(NescoreContext) == 64u, "NescoreContext layout is part of snapshots");

int  nescore_setjmp(NescoreContext *ctx) __attribute__((returns_twice));
void nescore_longjmp(NescoreContext *ctx, int value) __attribute__((noreturn));
/* Switch from the current stack/context to `to`, which resumes with
 * `ret` in %rax.  Saves the current continuation in `from`; returns the
 * value passed to the switch that resumes this context. */
uint64_t nescore_ctx_switch(NescoreContext *from, const NescoreContext *to, uint64_t ret);

#endif /* NESCORE_CTX_H */
