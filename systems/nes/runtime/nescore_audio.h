/* nescore_audio.h - NSO NES framework (nescore): per-frame APU rendering into a ring.
 *
 * Include after nescore_apu.h. Header-only. The port owns one NescoreAudio (the ring,
 * its read/write indices and the cycle carry) and calls:
 *   nescore_audio_clear(&a)                     drop buffered samples
 *   nescore_audio_drain(&apu, addrs, vals, n)   feed the frame's APU register writes
 *   nescore_audio_frame(&a, &apu)               render one NTSC frame (29780 or 29781
 *                                            CPU cycles, alternating, so the APU
 *                                            frame sequencer stays in step)
 *   nescore_audio_pull(&a, out, max)            hand samples to NSO's audio_pull
 * One slot stays empty to tell a full ring from an empty one; samples that do
 * not fit are dropped. The carry is kept by the port across snapshots if it
 * wants determinism (Mega Man 1 stores it). */
#ifndef NESCORE_AUDIO_H
#define NESCORE_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NESCORE_AUDIO_CYCLES_BASE 29780u
#define NESCORE_AUDIO_RING_SIZE   4096u

typedef struct {
    int16_t  ring[NESCORE_AUDIO_RING_SIZE];
    unsigned w, r;
    bool     carry;
} NescoreAudio;

static inline void nescore_audio_clear(NescoreAudio *a)
{
    a->w = 0;
    a->r = 0;
}

static inline void nescore_audio_drain(MM2Apu *apu, const uint16_t *addrs, const uint8_t *vals, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        mm2_apu_write(apu, addrs[i], vals[i]);
    }
}

static inline void nescore_audio_push(NescoreAudio *a, const int16_t *buf, unsigned n)
{
    unsigned space = (a->r + NESCORE_AUDIO_RING_SIZE - a->w - 1u) % NESCORE_AUDIO_RING_SIZE;
    if (n > space) {
        n = space;
    }
    for (unsigned i = 0; i < n; ++i) {
        a->ring[(a->w + i) % NESCORE_AUDIO_RING_SIZE] = buf[i];
    }
    a->w = (a->w + n) % NESCORE_AUDIO_RING_SIZE;
}

static inline void nescore_audio_frame(NescoreAudio *a, MM2Apu *apu)
{
    int16_t buf[NESCORE_AUDIO_RING_SIZE / 2u];
    unsigned cycles = NESCORE_AUDIO_CYCLES_BASE + (a->carry ? 1u : 0u);
    unsigned got;
    a->carry = !a->carry;
    got = (unsigned)mm2_apu_render(apu, buf, sizeof buf / sizeof buf[0], cycles);
    nescore_audio_push(a, buf, got);
}

static inline size_t nescore_audio_pull(NescoreAudio *a, int16_t *out, size_t max)
{
    unsigned avail, n;
    if (!out || max == 0) {
        return 0;
    }
    avail = (a->w + NESCORE_AUDIO_RING_SIZE - a->r) % NESCORE_AUDIO_RING_SIZE;
    n = avail < max ? avail : (unsigned)max;
    for (unsigned i = 0; i < n; ++i) {
        out[i] = a->ring[(a->r + i) % NESCORE_AUDIO_RING_SIZE];
    }
    a->r = (a->r + n) % NESCORE_AUDIO_RING_SIZE;
    return n;
}

#endif /* NESCORE_AUDIO_H */
