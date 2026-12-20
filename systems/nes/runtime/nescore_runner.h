/* nescore_runner.h - NSO NES framework (nescore): synchronous dedicated-stack
 * frame runner for ports whose lifted game is a blocking C call stack.
 * Header-only. Lifted from systems/nes/repos/megaman/module/nsomod.c.
 *
 * The game runs on r->stack. nescore_runner_start() switches into it and the
 * game runs until its frame hook calls nescore_runner_yield(); the host then
 * resumes it one frame at a time with nescore_runner_resume(). No worker
 * thread touches the game between host calls, so rewind/suspend snapshots
 * always see an idle, complete frame boundary.
 *
 * The port sets r->stack, r->stack_size and r->entry before starting. */
#ifndef NESCORE_RUNNER_H
#define NESCORE_RUNNER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "nescore_ctx.h"

typedef struct {
    uint8_t *stack;
    size_t stack_size;
    void (*entry)(void);          /* runs the game on the dedicated stack */
    NescoreContext host_ctx;
    NescoreContext game_ctx;
    bool running;
    bool started;
    bool yielded;
} NescoreRunner;

/* Build an initial game context that starts in r->entry on r->stack.
 * rsp is an aligned top-of-stack and rip is entry; callee-saved regs are zero. */
static inline void nescore_runner_prepare(NescoreRunner *r)
{
    uintptr_t top = (uintptr_t)(r->stack + r->stack_size);
    memset(&r->game_ctx, 0, sizeof r->game_ctx);
    top &= ~(uintptr_t)0xFu;
    /* SysV expects %rsp % 16 == 8 at function entry (after call pushed RIP).
     * We jump directly, so emulate a call return address slot. */
    top -= 8u;
    *((uint64_t *)top) = 0;
    r->game_ctx.rsp = (uint64_t)top;
    r->game_ctx.rip = (uint64_t)(uintptr_t)r->entry;
}

/* Called by the game's frame hook at a completed frame boundary: yield to the
 * host. Returns when the host resumes the game. */
static inline void nescore_runner_yield(NescoreRunner *r)
{
    r->yielded = true;
    nescore_ctx_switch(&r->game_ctx, &r->host_ctx, 1);
    r->yielded = false;
}

/* Called by the game when it must not return into game code (host stop, or
 * the game returned): switch back to the host with 'code' (!= 1), forever. */
static inline void nescore_runner_park(NescoreRunner *r, uint64_t code)
{
    for (;;) {
        nescore_ctx_switch(&r->game_ctx, &r->host_ctx, code);
    }
}

/* Start the game on a fresh stack and run it to its first yield. */
static inline bool nescore_runner_start(NescoreRunner *r)
{
    uint64_t rc;
    nescore_runner_prepare(r);
    r->running = true;
    r->started = true;
    r->yielded = false;
    rc = nescore_ctx_switch(&r->host_ctx, &r->game_ctx, 0);
    if (rc != 1 || !r->yielded || !r->running) {
        r->running = false;
        r->yielded = false;
        return false;
    }
    return true;
}

/* Resume a yielded game until its next yield. */
static inline bool nescore_runner_resume(NescoreRunner *r)
{
    uint64_t rc;
    if (!r->running || !r->yielded) return false;
    rc = nescore_ctx_switch(&r->host_ctx, &r->game_ctx, 1);
    if (rc != 1 || !r->yielded) {
        /* Game exited/faulted unexpectedly. */
        r->running = false;
        r->yielded = false;
        return false;
    }
    return true;
}

/* Resume a yielded game once so its frame hook sees the port's stop request
 * and parks; then forget the runner state. The port clears its own stop flag
 * and saved jump targets afterwards. */
static inline void nescore_runner_stop(NescoreRunner *r)
{
    if (r->running && r->yielded) {
        (void)nescore_ctx_switch(&r->host_ctx, &r->game_ctx, 1);
    }
    r->running = false;
    r->started = false;
    r->yielded = false;
}

#endif /* NESCORE_RUNNER_H */
