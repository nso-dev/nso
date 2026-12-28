/* snescore_rtl.h - NSO SNES framework (snescore): clean C interface to the
 * vendored LakeSnes + AOT/LLE execution core (systems/snes/runtime/snescore_hw). */
#ifndef SNESCORE_RTL_H
#define SNESCORE_RTL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    SNESCORE_FB_W = 256,
    SNESCORE_FB_H = 224,
    SNESCORE_DSP_RATE = 32000,
};

bool snescore_hw_init(const char *game_name, const uint8_t *rom, size_t rom_len);
void snescore_hw_reset(void);
void snescore_hw_shutdown(void);

void snescore_hw_frame(uint16_t p1_bits,
                       uint8_t *bgrx_out,
                       int16_t *pcm32k_out,
                       int max_audio_frames,
                       int *out_audio_frames);

bool snescore_hw_state_save(void *buf, size_t cap, size_t *out_len);
bool snescore_hw_state_load(const void *buf, size_t len);

#endif /* SNESCORE_RTL_H */
