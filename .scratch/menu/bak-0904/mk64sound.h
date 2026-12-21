/* NSO glue between the game's own audio driver (src/audio from the user's
 * SpaghettiKart checkout, built from source) and the raylib program. C23. */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void *ctx;
    int count;
    const char *(*name)(void *ctx, int i);
    unsigned char *(*read)(void *ctx, const char *name, size_t *size);
} SoundFiles;

enum { SOUND_RATE = 26800 };

bool sound_start(const SoundFiles *files);       /* audio_init + sound_init */
void sound_reset(void);                          /* func_800CA008(0, 0) */
void sound_request_sfx(uint32_t bits);           /* play_sound2 */
void sound_request_sequence(int player, int seq, int fade_updates);
void sound_request_fade_out(int player, int updates);
void sound_fade_banks(int frames);               /* func_800CA388 */
void sound_game_frame(void);                     /* the per game frame sound update + port flush */
int sound_render(int16_t *out, int frames);      /* one driver audio frame, stereo s16 */
