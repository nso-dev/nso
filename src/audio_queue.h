/* Host audio queue: the audio thread consumes exact sample counts, so raylib
 * never pads a partial buffer with silence. */
#ifndef NSO_AUDIO_QUEUE_H
#define NSO_AUDIO_QUEUE_H
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "../sdk/nsomod.h"

enum { AQ_CAPACITY = 32768, AQ_PREBUFFER = 4800, AQ_FADE = 128 };

typedef struct {
    pthread_mutex_t lock;
    int channels;
    size_t read, count;
    bool playing;
    int fadeIn, fadeOut;
    int16_t last[2];
    int16_t data[AQ_CAPACITY * 2];
} AudioQueue;

#define AUDIO_QUEUE_INIT { .lock = PTHREAD_MUTEX_INITIALIZER, .channels = 2 }

static void AudioQueue_Reset(AudioQueue *q, int channels)
{
    pthread_mutex_lock(&q->lock);
    q->read = q->count = 0;
    q->playing = false;
    q->fadeIn = q->fadeOut = 0;
    q->last[0] = q->last[1] = 0;
    q->channels = channels == 1 ? 1 : 2;
    pthread_mutex_unlock(&q->lock);
}

static size_t AudioQueue_Count(AudioQueue *q)
{
    pthread_mutex_lock(&q->lock);
    size_t n = q->count;
    pthread_mutex_unlock(&q->lock);
    return n;
}

static void AudioQueue_Write(AudioQueue *q, const int16_t *src, size_t n)
{
    pthread_mutex_lock(&q->lock);
    int ch = q->channels;
    for (size_t i = 0; i < n; i++) {
        if (q->count == AQ_CAPACITY) {
            q->read = (q->read + 1) % AQ_CAPACITY;
            q->count--;
        }
        size_t w = (q->read + q->count) % AQ_CAPACITY;
        for (int c = 0; c < ch; c++) q->data[w * 2 + c] = src[i * ch + c];
        q->count++;
    }
    pthread_mutex_unlock(&q->lock);
}

static void AudioQueue_Read(AudioQueue *q, void *buffer, unsigned int frames)
{
    int16_t *out = buffer;
    pthread_mutex_lock(&q->lock);
    int ch = q->channels;
    if (!q->playing && q->count >= AQ_PREBUFFER) {
        q->playing = true;
        q->fadeIn = AQ_FADE;
    }
    size_t n = 0;
    if (q->playing) {
        n = q->count < frames ? q->count : frames;
        for (size_t i = 0; i < n; i++) {
            for (int c = 0; c < ch; c++) {
                int v = q->data[q->read * 2 + c];
                if (q->fadeIn > 0) v = v * (AQ_FADE - q->fadeIn) / AQ_FADE;
                out[i * ch + c] = (int16_t)v;
                q->last[c] = (int16_t)v;
            }
            if (q->fadeIn > 0) q->fadeIn--;
            q->read = (q->read + 1) % AQ_CAPACITY;
            q->count--;
        }
        if (n < frames) {
            q->playing = false;
            q->fadeOut = AQ_FADE;
        }
    }
    for (size_t i = n; i < frames; i++) {
        if (q->fadeOut > 0) q->fadeOut--;
        for (int c = 0; c < ch; c++)
            out[i * ch + c] = (int16_t)(q->last[c] * q->fadeOut / AQ_FADE);
    }
    pthread_mutex_unlock(&q->lock);
}

/* Existing NES modules return individual samples rather than stereo frames.
 * Read their shared core directly; this works with old and rebuilt modules. */
typedef struct {
    NsomodApi api;
    size_t (*read)(int16_t *, size_t);
} AudioAdapter;

static size_t AudioAdapter_Read(AudioAdapter *a, int16_t *out, size_t max)
{
    size_t total = 0;
    while (total < max) {
        int16_t mono[512];
        size_t want = max - total;
        if (want > 512) want = 512;
        size_t n = a->read(mono, want);
        for (size_t i = 0; i < n; i++) out[2 * (total + i)] = out[2 * (total + i) + 1] = mono[i];
        total += n;
        if (n < want) break;
    }
    return total;
}

static const NsomodApi *AudioAdapter_Bind(AudioAdapter *a, void *dl, const NsomodApi *api,
                                          size_t (*pull)(int16_t *, size_t))
{
    a->read = NULL;
    if (!api || !dl || api->version < NSOMOD_API_VERSION_MIN || api->version > NSOMOD_API_VERSION || api->channels != 2)
        return api;
    size_t (*read)(int16_t *, size_t) = (size_t (*)(int16_t *, size_t))dlsym(dl, "cyc_audio_read");
    if (!read) return api;
    a->read = read;
    a->api = *api;
    a->api.audio_pull = pull;
    return &a->api;
}
#endif
