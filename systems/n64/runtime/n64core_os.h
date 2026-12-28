/* n64core_os.h - NSO N64 framework (n64core): pure-C23 libultra OS HLE
 * (pthread priority threading, blocking message queues, VI/PI/SI/AI/SP/DP,
 * EEPROM, timers, and TLB bindings for N64Recomp-lifted MIPS code).
 *
 * Include after nsomod.h, recomp.h, n64core_recomp.h, n64core_pad.h,
 * n64core_audio.h, n64core_pixels.h, and n64core_rsp_rdp.h.
 * Define N64CORE_OS_IMPLEMENTATION in exactly one translation unit to emit
 * the libultra C-ABI functions called by N64Recomp output.
 */
#ifndef N64CORE_OS_H
#define N64CORE_OS_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define N64CORE_OS_EVENT_MAX  16u
#define N64CORE_OS_EVENT_SP   4u
#define N64CORE_OS_EVENT_DP   9u
#define N64CORE_OS_EVENT_SI   10u
#define N64CORE_OS_EVENT_PI   11u
#define N64CORE_OS_EVENT_AI   12u
#define N64CORE_OS_EVENT_VI   13u

#define N64CORE_MQ_CAP        64u
#define N64CORE_MAX_QUEUES    64u
#define N64CORE_MAX_THREADS   16u
#define N64CORE_EEPROM_SIZE   512u

typedef struct N64CoreMq {
    uint32_t        vram;
    uint32_t        buf[N64CORE_MQ_CAP];
    uint32_t        cap;
    uint32_t        head;
    uint32_t        count;
} N64CoreMq;

typedef struct N64CoreThread {
    uint32_t       vram;
    int32_t        id;
    uint32_t       entry_vram;
    uint32_t       arg;
    uint32_t       sp;
    int32_t        priority;
    int            slot_idx;
    bool           used;
    bool           started;
    bool           runnable;
    bool           blocked;
    bool           joined;
    int            wait_recv_mq;
    int            wait_send_mq;
    pthread_t      pt;
    pthread_cond_t sched_cv;
    recomp_context ctx;
    uint32_t       f_odd_buf[64];
} N64CoreThread;

typedef struct N64CoreOs {
    N64CoreMachine *m;
    N64CoreRspRdp   rsp;
    pthread_mutex_t lock;
    pthread_cond_t  vi_swap_cv;
    int             active_tid;
    volatile bool   stopping;

    /* VI */
    uint32_t     vi_fb_vram;
    uint32_t     vi_next_fb_vram;
    uint32_t     vi_ev_mq;
    uint32_t     vi_ev_msg;
    unsigned     vi_width;
    unsigned     vi_height;
    unsigned     vi_bpp;
    bool         vi_black;
    uint64_t     vi_frames;
    uint64_t     vi_swaps;
    uint64_t     os_time_ticks;

    /* SP */
    uint32_t     sp_task_vram;
    bool         sp_yielded;

    /* SI / Controllers & EEPROM */
    N64corePad   pads[4];
    uint8_t      eeprom[N64CORE_EEPROM_SIZE];

    /* AI */
    N64coreAudio audio;
    uint32_t     ai_freq;

    /* Queues, Events, Threads */
    N64CoreMq     queues[N64CORE_MAX_QUEUES];
    size_t        queue_count;
    uint32_t      event_mq[N64CORE_OS_EVENT_MAX];
    uint32_t      event_msg[N64CORE_OS_EVENT_MAX];
    N64CoreThread threads[N64CORE_MAX_THREADS];
} N64CoreOs;

void n64core_os_bind(N64CoreOs *os);

static inline void n64core_os_init(N64CoreOs *os, N64CoreMachine *m, unsigned sample_rate)
{
    memset(os, 0, sizeof *os);
    os->m = m;
    n64_rsp_init(&os->rsp);
    pthread_mutex_init(&os->lock, NULL);
    pthread_cond_init(&os->vi_swap_cv, NULL);
    os->vi_width = 320u;
    os->vi_height = 240u;
    os->vi_bpp = 16u;
    os->vi_black = true;
    os->ai_freq = sample_rate ? sample_rate : 32000u;
    memset(os->eeprom, 0, sizeof os->eeprom);
    os->active_tid = -1;
}

#ifdef N64CORE_OS_IMPLEMENTATION
static inline int n64core_os_cur_tid_get(void);
#else
static inline int n64core_os_cur_tid_get(void) { return -1; }
#endif

static inline void n64core_os_pick_next_locked(N64CoreOs *os)
{
    int best = -1;
    int32_t best_pri = -2147483647 - 1;
    for (int i = 0; i < (int)N64CORE_MAX_THREADS; ++i) {
        const N64CoreThread *t = &os->threads[i];
        if (t->used && t->runnable && !t->blocked && t->priority > best_pri) {
            best = i;
            best_pri = t->priority;
        }
    }
    os->active_tid = best;
    if (best >= 0) {
        pthread_cond_signal(&os->threads[best].sched_cv);
    } else {
        pthread_cond_broadcast(&os->vi_swap_cv);
    }
}

static inline void n64core_os_sched_locked(N64CoreOs *os, int self_tid)
{
    n64core_os_pick_next_locked(os);
    if (self_tid >= 0) {
        while (!os->stopping && os->active_tid != self_tid) {
            pthread_cond_wait(&os->threads[self_tid].sched_cv, &os->lock);
        }
    }
}

static inline int n64core_os_find_mq_idx(N64CoreOs *os, uint32_t mq_vram)
{
    for (size_t i = 0u; i < os->queue_count; ++i) {
        if (os->queues[i].vram == mq_vram) return (int)i;
    }
    return -1;
}

static inline N64CoreMq *n64core_os_find_mq(N64CoreOs *os, uint32_t mq_vram)
{
    int idx = n64core_os_find_mq_idx(os, mq_vram);
    return idx >= 0 ? &os->queues[idx] : NULL;
}

static inline N64CoreMq *n64core_os_create_mq(N64CoreOs *os, uint32_t mq_vram, uint32_t cap)
{
    pthread_mutex_lock(&os->lock);
    N64CoreMq *mq = n64core_os_find_mq(os, mq_vram);
    if (!mq) {
        if (os->queue_count >= N64CORE_MAX_QUEUES) {
            pthread_mutex_unlock(&os->lock);
            return NULL;
        }
        mq = &os->queues[os->queue_count++];
        memset(mq, 0, sizeof *mq);
    }
    mq->vram = mq_vram;
    mq->cap = (cap == 0u || cap > N64CORE_MQ_CAP) ? N64CORE_MQ_CAP : cap;
    mq->head = 0u;
    mq->count = 0u;
    pthread_mutex_unlock(&os->lock);
    return mq;
}

static inline bool n64core_os_send_mq(N64CoreOs *os, uint32_t mq_vram, uint32_t msg, bool block, bool jam)
{
    int self_tid = n64core_os_cur_tid_get();
    pthread_mutex_lock(&os->lock);
    int mq_idx = n64core_os_find_mq_idx(os, mq_vram);
    if (mq_idx < 0) {
        pthread_mutex_unlock(&os->lock);
        return false;
    }
    N64CoreMq *mq = &os->queues[mq_idx];
    while (mq->count >= mq->cap && !os->stopping) {
        if (!block || self_tid < 0) {
            pthread_mutex_unlock(&os->lock);
            return false;
        }
        os->threads[self_tid].wait_send_mq = mq_idx;
        os->threads[self_tid].blocked = true;
        n64core_os_sched_locked(os, self_tid);
    }
    if (os->stopping) {
        pthread_mutex_unlock(&os->lock);
        return false;
    }
    if (jam) {
        mq->head = (mq->head + mq->cap - 1u) % mq->cap;
        mq->buf[mq->head] = msg;
    } else {
        uint32_t tail = (mq->head + mq->count) % mq->cap;
        mq->buf[tail] = msg;
    }
    mq->count++;

    /* Wake highest-priority receiver waiting on this queue */
    int wake = -1;
    int32_t wake_pri = -2147483647 - 1;
    for (int i = 0; i < (int)N64CORE_MAX_THREADS; ++i) {
        N64CoreThread *t = &os->threads[i];
        if (t->used && t->runnable && t->blocked && t->wait_recv_mq == mq_idx && t->priority > wake_pri) {
            wake = i;
            wake_pri = t->priority;
        }
    }
    if (wake >= 0) {
        os->threads[wake].wait_recv_mq = -1;
        os->threads[wake].blocked = false;
        n64core_os_sched_locked(os, self_tid);
    }
    pthread_mutex_unlock(&os->lock);
    return true;
}

static inline bool n64core_os_recv_mq(N64CoreOs *os, uint32_t mq_vram, uint32_t *out_msg, bool block)
{
    int self_tid = n64core_os_cur_tid_get();
    pthread_mutex_lock(&os->lock);
    int mq_idx = n64core_os_find_mq_idx(os, mq_vram);
    if (mq_idx < 0) {
        pthread_mutex_unlock(&os->lock);
        return false;
    }
    N64CoreMq *mq = &os->queues[mq_idx];
    while (mq->count == 0u && !os->stopping) {
        if (!block || self_tid < 0) {
            pthread_mutex_unlock(&os->lock);
            return false;
        }
        os->threads[self_tid].wait_recv_mq = mq_idx;
        os->threads[self_tid].blocked = true;
        n64core_os_sched_locked(os, self_tid);
    }
    if (os->stopping) {
        pthread_mutex_unlock(&os->lock);
        return false;
    }
    if (out_msg) *out_msg = mq->buf[mq->head];
    mq->head = (mq->head + 1u) % mq->cap;
    mq->count--;

    /* Wake highest-priority sender waiting on this queue */
    int wake = -1;
    int32_t wake_pri = -2147483647 - 1;
    for (int i = 0; i < (int)N64CORE_MAX_THREADS; ++i) {
        N64CoreThread *t = &os->threads[i];
        if (t->used && t->runnable && t->blocked && t->wait_send_mq == mq_idx && t->priority > wake_pri) {
            wake = i;
            wake_pri = t->priority;
        }
    }
    if (wake >= 0) {
        os->threads[wake].wait_send_mq = -1;
        os->threads[wake].blocked = false;
        n64core_os_sched_locked(os, self_tid);
    }
    pthread_mutex_unlock(&os->lock);
    return true;
}

static inline void n64core_os_set_event_mq(N64CoreOs *os, uint32_t event_id,
                                           uint32_t mq_vram, uint32_t msg)
{
    pthread_mutex_lock(&os->lock);
    if (event_id < N64CORE_OS_EVENT_MAX) {
        os->event_mq[event_id] = mq_vram;
        os->event_msg[event_id] = msg;
    }
    pthread_mutex_unlock(&os->lock);
}

static inline void n64core_os_post_event(N64CoreOs *os, uint32_t event_id)
{
    uint32_t mq = 0u, msg = 0u;
    pthread_mutex_lock(&os->lock);
    if (event_id < N64CORE_OS_EVENT_MAX) {
        mq = os->event_mq[event_id];
        msg = os->event_msg[event_id];
    }
    pthread_mutex_unlock(&os->lock);
    if (mq != 0u) n64core_os_send_mq(os, mq, msg, false, false);
}

static inline void n64core_os_pi_dma(N64CoreOs *os, N64CoreMachine *m,
                                     uint32_t dram_vram, uint32_t dev_addr, uint32_t size)
{
    uint32_t rom_off = dev_addr & 0x0FFFFFFFu;
    if (m->rom && rom_off >= m->rom_base_off) {
        size_t rel = rom_off - m->rom_base_off;
        if (rel < m->rom_size) {
            size_t avail = m->rom_size - rel;
            size_t n = size < avail ? size : avail;
            n64core_rdram_write_be(m->rdram, dram_vram, m->rom + rel, n);
        }
    }
    n64core_os_post_event(os, N64CORE_OS_EVENT_PI);
}

static inline void n64core_os_vi_swap(N64CoreOs *os, uint32_t fb_vram)
{
    pthread_mutex_lock(&os->lock);
    os->vi_next_fb_vram = fb_vram;
    os->vi_fb_vram = fb_vram;
    os->vi_black = false;
    os->vi_swaps++;
    pthread_cond_broadcast(&os->vi_swap_cv);
    pthread_mutex_unlock(&os->lock);
}

static inline void n64core_os_vi_present(const N64CoreOs *os, const uint8_t *rdram,
                                         uint8_t *rgba_out, uint8_t *rgb24_out,
                                         unsigned dst_w, unsigned dst_h)
{
    unsigned pixels = dst_w * dst_h;
    uint32_t fb = os->vi_fb_vram ? os->vi_fb_vram : (os->rsp.cimg_addr ? (0x80000000u | os->rsp.cimg_addr) : 0u);
    if (os->vi_black || fb == 0u) {
        memset(rgba_out, 0, (size_t)pixels * 4u);
        for (unsigned i = 0u; i < pixels; ++i) rgba_out[i * 4u + 3u] = 255u;
        memset(rgb24_out, 0, (size_t)pixels * 3u);
        return;
    }

    if (os->vi_bpp == 32u) {
        for (unsigned i = 0u; i < pixels; ++i) {
            uint32_t px = n64core_rdram_r32(rdram, fb + i * 4u);
            rgba_out[i * 4u + 0u] = (uint8_t)((px >> 24) & 0xFFu);
            rgba_out[i * 4u + 1u] = (uint8_t)((px >> 16) & 0xFFu);
            rgba_out[i * 4u + 2u] = (uint8_t)((px >> 8)  & 0xFFu);
            rgba_out[i * 4u + 3u] = 255u;
        }
    } else {
        for (unsigned i = 0u; i < pixels; ++i) {
            uint16_t px = n64core_rdram_r16(rdram, fb + i * 2u);
            uint8_t r5 = (uint8_t)((px >> 11) & 0x1Fu);
            uint8_t g5 = (uint8_t)((px >> 6)  & 0x1Fu);
            uint8_t b5 = (uint8_t)((px >> 1)  & 0x1Fu);
            rgba_out[i * 4u + 0u] = (uint8_t)((r5 << 3) | (r5 >> 2));
            rgba_out[i * 4u + 1u] = (uint8_t)((g5 << 3) | (g5 >> 2));
            rgba_out[i * 4u + 2u] = (uint8_t)((b5 << 3) | (b5 >> 2));
            rgba_out[i * 4u + 3u] = 255u;
        }
    }
    n64core_rgba_to_rgb24(rgb24_out, rgba_out, pixels);
}

static inline void n64core_os_cont_write_rdram(const N64CoreOs *os, uint8_t *rdram,
                                               uint32_t pad_vram)
{
    for (unsigned i = 0u; i < 4u; ++i) {
        uint32_t base = pad_vram + i * 6u;
        uint16_t btns = os->pads[i].buttons;
        uint8_t raw[6] = {
            (uint8_t)(btns >> 8),
            (uint8_t)(btns & 0xFFu),
            (uint8_t)os->pads[i].stick_x,
            (uint8_t)os->pads[i].stick_y,
            0u,
            0u,
        };
        n64core_rdram_write_be(rdram, base, raw, sizeof raw);
    }
}

static inline void n64core_os_ai_set_buffer(N64CoreOs *os, const uint8_t *rdram,
                                            uint32_t buf_vram, uint32_t bytes)
{
    uint32_t frames = bytes / 4u;
    int16_t tmp[512];
    uint32_t done = 0u;
    while (done < frames) {
        uint32_t chunk = frames - done;
        if (chunk > 256u) chunk = 256u;
        for (uint32_t i = 0u; i < chunk; ++i) {
            uint32_t w = n64core_rdram_r32(rdram, buf_vram + (done + i) * 4u);
            tmp[i * 2u + 0u] = (int16_t)(w >> 16);
            tmp[i * 2u + 1u] = (int16_t)(w & 0xFFFFu);
        }
        n64core_audio_push(&os->audio, tmp, chunk * 2u);
        done += chunk;
    }
    n64core_os_post_event(os, N64CORE_OS_EVENT_AI);
}

static inline void n64core_os_tick_vi(N64CoreOs *os)
{
    uint32_t vi_mq = 0u, vi_msg = 0u;
    uint64_t prev_swaps = 0u;
    pthread_mutex_lock(&os->lock);
    os->vi_frames++;
    os->os_time_ticks += 781250ull;
    vi_mq = os->vi_ev_mq;
    vi_msg = os->vi_ev_msg;
    prev_swaps = os->vi_swaps;
    pthread_mutex_unlock(&os->lock);

    if (vi_mq != 0u) n64core_os_send_mq(os, vi_mq, vi_msg, false, false);
    n64core_os_post_event(os, N64CORE_OS_EVENT_VI);

    /* Wait up to 8ms for the game thread to finish a frame & swap buffers */
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    ts.tv_nsec += 8000000l;
    if (ts.tv_nsec >= 1000000000l) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000l; }
    pthread_mutex_lock(&os->lock);
    if (os->vi_swaps == prev_swaps && !os->stopping)
        pthread_cond_timedwait(&os->vi_swap_cv, &os->lock, &ts);
    pthread_mutex_unlock(&os->lock);
}

static inline void n64core_os_shutdown(N64CoreOs *os)
{
    pthread_mutex_lock(&os->lock);
    os->stopping = true;
    pthread_cond_broadcast(&os->vi_swap_cv);
    for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
        if (os->threads[i].used) pthread_cond_broadcast(&os->threads[i].sched_cv);
    }
    pthread_mutex_unlock(&os->lock);

    for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
        if (os->threads[i].started && !os->threads[i].joined) {
            pthread_join(os->threads[i].pt, NULL);
            os->threads[i].joined = true;
        }
    }
}

#ifdef N64CORE_OS_IMPLEMENTATION

static N64CoreOs *n64core_active_os = NULL;
static _Thread_local int n64core_cur_tid = -1;

static inline int n64core_os_cur_tid_get(void) { return n64core_cur_tid; }

void n64core_os_bind(N64CoreOs *os)
{
    n64core_active_os = os;
}

static void *n64core_thread_trampoline(void *arg)
{
    N64CoreThread *t = (N64CoreThread *)arg;
    N64CoreOs *os = n64core_active_os;
    if (!os || !os->m) return NULL;
    n64core_cur_tid = t->slot_idx;

    pthread_mutex_lock(&os->lock);
    while (!os->stopping && os->active_tid != t->slot_idx) {
        pthread_cond_wait(&t->sched_cv, &os->lock);
    }
    bool go = !os->stopping;
    pthread_mutex_unlock(&os->lock);

    if (go) {
        recomp_func_t *fn = get_function((int32_t)t->entry_vram);
        if (fn) fn(os->m->rdram, &t->ctx);
    }

    pthread_mutex_lock(&os->lock);
    t->runnable = false;
    t->blocked = true;
    n64core_os_pick_next_locked(os);
    pthread_mutex_unlock(&os->lock);
    n64core_cur_tid = -1;
    return NULL;
}

/* ---- Core OS / Init / Memory / Cache / Interrupts / TLB ---- */
void osInitialize_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void __osInitialize_common_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osGetMemSize_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = N64CORE_RDRAM_SIZE; }
void __osDisableInt_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 1u; }
void __osRestoreInt_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osSetIntMask_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0x3FFF01u; }
void osInvalDCache_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osInvalICache_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osWritebackDCache_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osWritebackDCacheAll_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void __osSetFpcCsr_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

void osVirtualToPhysical_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    uint32_t v = (uint32_t)ctx->r4;
    ctx->r2 = (gpr)n64core_vram_to_phys_tlb(os ? os->m : NULL, v);
}

void osMapTLB_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    if (!os || !os->m) return;
    int32_t idx = (int32_t)ctx->r4;
    uint32_t pm = (uint32_t)ctx->r5;
    uint32_t va = (uint32_t)ctx->r6;
    uint32_t p0 = (uint32_t)ctx->r7;
    uint32_t p1 = n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x10u);
    n64core_tlb_map(os->m, idx, pm, va, p0, p1);
}

void osUnmapTLBAll_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram; (void)ctx;
    if (n64core_active_os && n64core_active_os->m)
        n64core_tlb_unmap_all(n64core_active_os->m);
}

/* ---- Timers & Count ---- */
void osGetCount_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    ctx->r2 = os ? (gpr)(uint32_t)(os->os_time_ticks++) : 0u;
}

void osSetCount_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }

void osGetTime_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    uint64_t t = os ? (os->os_time_ticks += 1000ull) : 0ull;
    ctx->r2 = (gpr)(int32_t)(uint32_t)(t >> 32);
    ctx->r3 = (gpr)(int32_t)(uint32_t)(t & 0xFFFFFFFFu);
}

void osSetTime_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osSetTimer_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }
void osStopTimer_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

/* ---- Threading ---- */
void osCreateThread_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    if (!os) return;
    uint32_t t_vram = (uint32_t)ctx->r4;
    int32_t id = (int32_t)ctx->r5;
    uint32_t entry = (uint32_t)ctx->r6;
    uint32_t arg = (uint32_t)ctx->r7;
    uint32_t sp = n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x10u);
    int32_t pri = (int32_t)n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x14u);

    pthread_mutex_lock(&os->lock);
    N64CoreThread *slot = NULL;
    for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
        if (os->threads[i].used && os->threads[i].vram == t_vram) { slot = &os->threads[i]; break; }
    }
    if (!slot) {
        for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
            if (!os->threads[i].used) { slot = &os->threads[i]; break; }
        }
    }
    if (slot) {
        int sidx = (int)(slot - os->threads);
        memset(slot, 0, sizeof *slot);
        slot->used = true;
        slot->slot_idx = sidx;
        slot->wait_recv_mq = -1;
        slot->wait_send_mq = -1;
        pthread_cond_init(&slot->sched_cv, NULL);
        slot->vram = t_vram;
        slot->id = id;
        slot->entry_vram = entry;
        slot->arg = arg;
        slot->sp = sp;
        slot->priority = pri;
        slot->ctx.f_odd = slot->f_odd_buf;
        slot->ctx.status_reg = 0x34000000u;
        slot->ctx.mips3_float_mode = 1u;
        slot->ctx.r4 = (gpr)(int32_t)arg;
        slot->ctx.r29 = (gpr)(int32_t)sp;
    }
    pthread_mutex_unlock(&os->lock);
}

void osStartThread_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    if (!os) return;
    uint32_t t_vram = (uint32_t)ctx->r4;
    pthread_mutex_lock(&os->lock);
    for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
        N64CoreThread *t = &os->threads[i];
        if (t->used && t->vram == t_vram && !t->started) {
            t->started = true;
            t->runnable = true;
            t->blocked = false;
            pthread_create(&t->pt, NULL, n64core_thread_trampoline, t);
            n64core_os_sched_locked(os, n64core_cur_tid);
            break;
        }
    }
    pthread_mutex_unlock(&os->lock);
}

void osSetThreadPri_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    if (!os) return;
    uint32_t t_vram = (uint32_t)ctx->r4;
    int32_t pri = (int32_t)ctx->r5;
    pthread_mutex_lock(&os->lock);
    for (unsigned i = 0u; i < N64CORE_MAX_THREADS; ++i) {
        if (os->threads[i].used && os->threads[i].vram == t_vram) {
            os->threads[i].priority = pri;
            break;
        }
    }
    pthread_mutex_unlock(&os->lock);
}

void osGetThreadPri_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 10u; }
void osGetThreadId_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 1u; }
void osStopThread_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osDestroyThread_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }

/* ---- Message Queues & Events ---- */
void osCreateMesgQueue_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (!n64core_active_os) return;
    n64core_os_create_mq(n64core_active_os, (uint32_t)ctx->r4, (uint32_t)ctx->r6);
}

void osSendMesg_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (!n64core_active_os) { ctx->r2 = (gpr)(int32_t)-1; return; }
    bool ok = n64core_os_send_mq(n64core_active_os, (uint32_t)ctx->r4, (uint32_t)ctx->r5,
                                 ctx->r6 != 0u, false);
    ctx->r2 = ok ? 0u : (gpr)(int32_t)-1;
}

void osJamMesg_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (!n64core_active_os) { ctx->r2 = (gpr)(int32_t)-1; return; }
    bool ok = n64core_os_send_mq(n64core_active_os, (uint32_t)ctx->r4, (uint32_t)ctx->r5,
                                 ctx->r6 != 0u, true);
    ctx->r2 = ok ? 0u : (gpr)(int32_t)-1;
}

void osRecvMesg_recomp(uint8_t *rdram, recomp_context *ctx)
{
    if (!n64core_active_os) { ctx->r2 = (gpr)(int32_t)-1; return; }
    uint32_t msg = 0u;
    bool ok = n64core_os_recv_mq(n64core_active_os, (uint32_t)ctx->r4, &msg, ctx->r6 != 0u);
    if (!ok && n64core_active_os->stopping) pthread_exit(NULL);
    if (ok && (uint32_t)ctx->r5 != 0u)
        n64core_rdram_w32(rdram, (uint32_t)ctx->r5, msg);
    ctx->r2 = ok ? 0u : (gpr)(int32_t)-1;
}

void osSetEventMesg_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (!n64core_active_os) return;
    n64core_os_set_event_mq(n64core_active_os, (uint32_t)ctx->r4, (uint32_t)ctx->r5, (uint32_t)ctx->r6);
}

/* ---- VI ---- */
void osCreateViManager_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osViSetMode_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osViSetSpecialFeatures_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osViSetXScale_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osViSetYScale_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }

void osViSetEvent_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    N64CoreOs *os = n64core_active_os;
    if (!os) return;
    pthread_mutex_lock(&os->lock);
    os->vi_ev_mq = (uint32_t)ctx->r4;
    os->vi_ev_msg = (uint32_t)ctx->r5;
    pthread_mutex_unlock(&os->lock);
}

void osViSwapBuffer_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (n64core_active_os) n64core_os_vi_swap(n64core_active_os, (uint32_t)ctx->r4);
}

void osViBlack_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (n64core_active_os) n64core_active_os->vi_black = (ctx->r4 != 0u);
}

void osViGetCurrentFramebuffer_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    ctx->r2 = n64core_active_os ? (gpr)(int32_t)n64core_active_os->vi_fb_vram : 0u;
}

void osViGetNextFramebuffer_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    ctx->r2 = n64core_active_os ? (gpr)(int32_t)n64core_active_os->vi_next_fb_vram : 0u;
}

/* ---- PI ---- */
void osCreatePiManager_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void osCartRomInit_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0x80000380u; }
void osPiGetStatus_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }
void osPiReadIo_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

void osPiStartDma_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    if (!os || !os->m) { ctx->r2 = 0u; return; }
    uint32_t mb = (uint32_t)ctx->r4;
    uint32_t dev_addr = (uint32_t)ctx->r7;
    uint32_t dram_addr = n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x10u);
    uint32_t size = n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x14u);
    uint32_t mq = n64core_rdram_r32(rdram, (uint32_t)ctx->r29 + 0x18u);
    n64core_os_pi_dma(os, os->m, dram_addr, dev_addr, size);
    if (mq != 0u) n64core_os_send_mq(os, mq, mb, false, false);
    ctx->r2 = 0u;
}

void osEPiStartDma_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    if (!os || !os->m) { ctx->r2 = 0u; return; }
    uint32_t mb = (uint32_t)ctx->r5;
    uint32_t mq = n64core_rdram_r32(rdram, mb + 0x04u);
    uint32_t dram = n64core_rdram_r32(rdram, mb + 0x0Cu);
    uint32_t dev = n64core_rdram_r32(rdram, mb + 0x10u);
    uint32_t size = n64core_rdram_r32(rdram, mb + 0x14u);
    n64core_os_pi_dma(os, os->m, dram, dev, size);
    if (mq != 0u) n64core_os_send_mq(os, mq, mb, false, false);
    ctx->r2 = 0u;
}

/* ---- SP / DP ---- */
void osSpTaskLoad_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (n64core_active_os) n64core_active_os->sp_task_vram = (uint32_t)ctx->r4;
}

void osSpTaskStartGo_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    if (!os) return;
    uint32_t task = (uint32_t)ctx->r4 ? (uint32_t)ctx->r4 : os->sp_task_vram;
    uint32_t type = n64core_rdram_r32(rdram, task + 0x00u);
    os->sp_yielded = false;
    n64_rsp_run_task(&os->rsp, rdram, task);
    n64core_os_post_event(os, N64CORE_OS_EVENT_SP);
    if (type == 1u) n64core_os_post_event(os, N64CORE_OS_EVENT_DP);
}

void osSpTaskYield_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram; (void)ctx;
    /* Synchronous RSP execution already completed the task; never post duplicate SP event */
}

void osSpTaskYielded_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    ctx->r2 = (n64core_active_os && n64core_active_os->sp_yielded) ? 1u : 0u;
}

void __osSpSetStatus_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; (void)ctx; }
void __osSpSetPc_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }
void osDpSetNextBuffer_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

/* ---- SI / Controllers & EEPROM ---- */
void osContInit_recomp(uint8_t *rdram, recomp_context *ctx)
{
    uint32_t bitpat_vram = (uint32_t)ctx->r5;
    uint32_t status_vram = (uint32_t)ctx->r6;
    if (bitpat_vram) n64core_rdram_w8(rdram, bitpat_vram, 0x01u); /* controller 1 plugged in */
    if (status_vram) {
        n64core_rdram_w16(rdram, status_vram + 0u, 0x0500u); /* CONT_TYPE_NORMAL */
        n64core_rdram_w8(rdram, status_vram + 2u, 0x00u);
        n64core_rdram_w8(rdram, status_vram + 3u, 0x00u);
    }
    ctx->r2 = 0u;
}

void osContStartReadData_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    if (n64core_active_os && (uint32_t)ctx->r4 != 0u)
        n64core_os_send_mq(n64core_active_os, (uint32_t)ctx->r4, 0u, false, false);
    ctx->r2 = 0u;
}

void osContGetReadData_recomp(uint8_t *rdram, recomp_context *ctx)
{
    if (n64core_active_os && (uint32_t)ctx->r4 != 0u)
        n64core_os_cont_write_rdram(n64core_active_os, rdram, (uint32_t)ctx->r4);
}

void osContStartQuery_recomp(uint8_t *rdram, recomp_context *ctx) { osContStartReadData_recomp(rdram, ctx); }
void osContGetQuery_recomp(uint8_t *rdram, recomp_context *ctx)
{
    uint32_t st = (uint32_t)ctx->r4;
    if (st) {
        n64core_rdram_w16(rdram, st + 0u, 0x0500u);
        n64core_rdram_w8(rdram, st + 2u, 0x00u);
        n64core_rdram_w8(rdram, st + 3u, 0x00u);
    }
}
void osContSetCh_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

void osEepromProbe_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 1u; /* EEPROM_TYPE_4K */ }

void osEepromLongRead_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    uint32_t addr = ((uint32_t)ctx->r5 & 0xFFu) * 8u;
    uint32_t dst = (uint32_t)ctx->r6;
    uint32_t len = (uint32_t)ctx->r7;
    if (os && addr < N64CORE_EEPROM_SIZE) {
        if (addr + len > N64CORE_EEPROM_SIZE) len = N64CORE_EEPROM_SIZE - addr;
        n64core_rdram_write_be(rdram, dst, os->eeprom + addr, len);
    }
    ctx->r2 = 0u;
}

void osEepromLongWrite_recomp(uint8_t *rdram, recomp_context *ctx)
{
    N64CoreOs *os = n64core_active_os;
    uint32_t addr = ((uint32_t)ctx->r5 & 0xFFu) * 8u;
    uint32_t src = (uint32_t)ctx->r6;
    uint32_t len = (uint32_t)ctx->r7;
    if (os && addr < N64CORE_EEPROM_SIZE) {
        if (addr + len > N64CORE_EEPROM_SIZE) len = N64CORE_EEPROM_SIZE - addr;
        n64core_rdram_read_be(rdram, src, os->eeprom + addr, len);
    }
    ctx->r2 = 0u;
}

void osEepromRead_recomp(uint8_t *rdram, recomp_context *ctx) { ctx->r7 = 8u; osEepromLongRead_recomp(rdram, ctx); }
void osEepromWrite_recomp(uint8_t *rdram, recomp_context *ctx) { ctx->r7 = 8u; osEepromLongWrite_recomp(rdram, ctx); }

/* ---- AI ---- */
void osAiSetFrequency_recomp(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    uint32_t f = (uint32_t)ctx->r4;
    if (n64core_active_os) n64core_active_os->ai_freq = f;
    ctx->r2 = f;
}

void osAiGetLength_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }
void osAiGetStatus_recomp(uint8_t *rdram, recomp_context *ctx) { (void)rdram; ctx->r2 = 0u; }

void osAiSetNextBuffer_recomp(uint8_t *rdram, recomp_context *ctx)
{
    if (n64core_active_os)
        n64core_os_ai_set_buffer(n64core_active_os, rdram, (uint32_t)ctx->r4, (uint32_t)ctx->r5);
    ctx->r2 = 0u;
}

#endif /* N64CORE_OS_IMPLEMENTATION */
#endif /* N64CORE_OS_H */

