/* n64core_audio.h - NSO N64 framework (n64core): sample ring between the port and NSO.
 *
 * Header-only. The port owns one N64coreAudio and calls:
 *   n64core_audio_clear(&a)          drop buffered samples
 *   n64core_audio_push(&a, buf, n)   queue n int16 samples the audio engine produced this frame
 *   n64core_audio_pull(&a, out, max) hand samples to NSO's audio_pull
 * One slot stays empty to tell a full ring from an empty one; samples that do
 * not fit are dropped. */
#ifndef N64CORE_AUDIO_H
#define N64CORE_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#define N64CORE_AUDIO_RING_SIZE 8192u

typedef struct {
    int16_t  ring[N64CORE_AUDIO_RING_SIZE];
    unsigned w, r;
} N64coreAudio;

static inline void n64core_audio_clear(N64coreAudio *a)
{
    a->w = 0;
    a->r = 0;
}

static inline void n64core_audio_push(N64coreAudio *a, const int16_t *buf, unsigned n)
{
    unsigned space = (a->r + N64CORE_AUDIO_RING_SIZE - a->w - 1u) % N64CORE_AUDIO_RING_SIZE;
    if (n > space) {
        n = space;
    }
    for (unsigned i = 0; i < n; ++i) {
        a->ring[(a->w + i) % N64CORE_AUDIO_RING_SIZE] = buf[i];
    }
    a->w = (a->w + n) % N64CORE_AUDIO_RING_SIZE;
}

static inline size_t n64core_audio_pull(N64coreAudio *a, int16_t *out, size_t max)
{
    unsigned avail, n;
    if (!out || max == 0) {
        return 0;
    }
    avail = (a->w + N64CORE_AUDIO_RING_SIZE - a->r) % N64CORE_AUDIO_RING_SIZE;
    n = avail < max ? avail : (unsigned)max;
    for (unsigned i = 0; i < n; ++i) {
        out[i] = a->ring[(a->r + i) % N64CORE_AUDIO_RING_SIZE];
    }
    a->r = (a->r + n) % N64CORE_AUDIO_RING_SIZE;
    return n;
}

#endif /* N64CORE_AUDIO_H */
