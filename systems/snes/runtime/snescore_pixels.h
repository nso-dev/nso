/* snescore_pixels.h - NSO SNES framework (snescore): pixel format conversion.
 *
 * SNES renderers that draw RGBA8888 or BGRX8888 feed NsomodFrame (RGB24) and
 * NSO's raylib texture (RGBA8888). Header-only. */
#ifndef SNESCORE_PIXELS_H
#define SNESCORE_PIXELS_H

#include <stdint.h>

static inline void snescore_rgba_to_rgb24(uint8_t *rgb, const uint8_t *rgba, unsigned pixels)
{
    for (unsigned i = 0; i < pixels; ++i) {
        rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
        rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
    }
}

static inline void snescore_bgrx_to_rgba_and_rgb24(uint8_t *rgba, uint8_t *rgb,
                                                   const uint8_t *bgrx, unsigned pixels)
{
    for (unsigned i = 0; i < pixels; ++i) {
        uint8_t b = bgrx[i * 4u + 0u];
        uint8_t g = bgrx[i * 4u + 1u];
        uint8_t r = bgrx[i * 4u + 2u];
        rgba[i * 4u + 0u] = r;
        rgba[i * 4u + 1u] = g;
        rgba[i * 4u + 2u] = b;
        rgba[i * 4u + 3u] = 255u;
        rgb[i * 3u + 0u]  = r;
        rgb[i * 3u + 1u]  = g;
        rgb[i * 3u + 2u]  = b;
    }
}

#endif /* SNESCORE_PIXELS_H */
