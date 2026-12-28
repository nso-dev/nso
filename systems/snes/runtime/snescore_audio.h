/* snescore_audio.h - NSO SNES framework (snescore): sample ring between the port and NSO.
 *
 * Header-only. The port owns one SnescoreAudio and calls:
 *   snescore_audio_clear(&a)          drop buffered samples
 *   snescore_audio_push(&a, buf, n)   queue n int16 samples the SPC/DSP produced this frame
 *   snescore_audio_pull(&a, out, max) hand samples to NSO's audio_pull
 * One slot stays empty to tell a full ring from an empty one; samples that do
 * not fit are dropped. */
#ifndef SNESCORE_AUDIO_H
#define SNESCORE_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#define SNESCORE_AUDIO_RING_SIZE 8192u

typedef struct {
    int16_t  ring[SNESCORE_AUDIO_RING_SIZE];
    unsigned w, r;
} SnescoreAudio;

static inline void snescore_audio_clear(SnescoreAudio *a)
{
    a->w = 0;
    a->r = 0;
}

static inline void snescore_audio_push(SnescoreAudio *a, const int16_t *buf, unsigned n)
{
    unsigned space = (a->r + SNESCORE_AUDIO_RING_SIZE - a->w - 1u) % SNESCORE_AUDIO_RING_SIZE;
    if (n > space) {
        n = space;
    }
    for (unsigned i = 0; i < n; ++i) {
        a->ring[(a->w + i) % SNESCORE_AUDIO_RING_SIZE] = buf[i];
    }
    a->w = (a->w + n) % SNESCORE_AUDIO_RING_SIZE;
}

static inline size_t snescore_audio_pull(SnescoreAudio *a, int16_t *out, size_t max)
{
    unsigned avail, n;
    if (!out || max == 0) {
        return 0;
    }
    avail = (a->w + SNESCORE_AUDIO_RING_SIZE - a->r) % SNESCORE_AUDIO_RING_SIZE;
    n = avail < max ? avail : (unsigned)max;
    for (unsigned i = 0; i < n; ++i) {
        out[i] = a->ring[(a->r + i) % SNESCORE_AUDIO_RING_SIZE];
    }
    a->r = (a->r + n) % SNESCORE_AUDIO_RING_SIZE;
    return n;
}

#endif /* SNESCORE_AUDIO_H */
