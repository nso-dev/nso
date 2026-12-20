/* nescore_pixels.h - NSO NES framework (nescore): RGBA8888 -> RGB24 picture copy.
 *
 * The NES renderers draw RGBA8888; NsomodFrame carries RGB24 (sdk/nsomod.h).
 * Header-only. */
#ifndef GLUE_PIXELS_H
#define GLUE_PIXELS_H

#include <stdint.h>

static inline void nescore_rgba_to_rgb24(uint8_t *rgb, const uint8_t *rgba, unsigned pixels)
{
    for (unsigned i = 0; i < pixels; ++i) {
        rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
        rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
    }
}

#endif /* GLUE_PIXELS_H */
