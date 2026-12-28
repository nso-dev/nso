/* n64core_pad.h - NSO N64 framework (n64core): NsomodInput -> N64 controller.
 *
 * Include after sdk/nsomod.h. Header-only.
 *
 * n64core_pad_read(in) returns the controller state as the N64 reads it:
 *   buttons  the 16-bit OSContPad button word:
 *     0x8000 A, 0x4000 B, 0x2000 Z, 0x1000 Start,
 *     0x0800 D-Up, 0x0400 D-Down, 0x0200 D-Left, 0x0100 D-Right,
 *     0x0020 L, 0x0010 R,
 *     0x0008 C-Up, 0x0004 C-Down, 0x0002 C-Left, 0x0001 C-Right
 *   stick_x, stick_y  the analog stick, -80..80 (y up positive, as the N64 reports it)
 *   lx, ly, cx, cy    the raw axes (-1..1, y down): stick and C buttons
 *
 * NsomodInput mapping: lx/ly = analog stick, rx/ry = C buttons (an axis past
 * N64CORE_C_THRESHOLD presses that C button), z = Z trigger.
 * A NULL pad reads as no input. */
#ifndef N64CORE_PAD_H
#define N64CORE_PAD_H

#include <stdint.h>

enum {
    N64CORE_PAD_CRIGHT = 0x0001u,
    N64CORE_PAD_CLEFT  = 0x0002u,
    N64CORE_PAD_CDOWN  = 0x0004u,
    N64CORE_PAD_CUP    = 0x0008u,
    N64CORE_PAD_R      = 0x0010u,
    N64CORE_PAD_L      = 0x0020u,
    N64CORE_PAD_RIGHT  = 0x0100u,
    N64CORE_PAD_LEFT   = 0x0200u,
    N64CORE_PAD_DOWN   = 0x0400u,
    N64CORE_PAD_UP     = 0x0800u,
    N64CORE_PAD_START  = 0x1000u,
    N64CORE_PAD_Z      = 0x2000u,
    N64CORE_PAD_B      = 0x4000u,
    N64CORE_PAD_A      = 0x8000u,
};

#define N64CORE_STICK_MAX 80.0f
#define N64CORE_C_THRESHOLD 0.5f

typedef struct {
    uint16_t buttons;
    int8_t   stick_x, stick_y;
    float    lx, ly, cx, cy;
} N64corePad;

static inline float n64core_pad_clamp(float v)
{
    return v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
}

static inline N64corePad n64core_pad_read(const NsomodInput *in)
{
    N64corePad p = { 0 };
    if (!in) {
        return p;
    }
    if (in->a)     p.buttons |= N64CORE_PAD_A;
    if (in->b)     p.buttons |= N64CORE_PAD_B;
    if (in->z)     p.buttons |= N64CORE_PAD_Z;
    if (in->start) p.buttons |= N64CORE_PAD_START;
    if (in->up)    p.buttons |= N64CORE_PAD_UP;
    if (in->down)  p.buttons |= N64CORE_PAD_DOWN;
    if (in->left)  p.buttons |= N64CORE_PAD_LEFT;
    if (in->right) p.buttons |= N64CORE_PAD_RIGHT;
    if (in->l)     p.buttons |= N64CORE_PAD_L;
    if (in->r)     p.buttons |= N64CORE_PAD_R;

    p.lx = n64core_pad_clamp(in->lx);
    p.ly = n64core_pad_clamp(in->ly);
    p.cx = n64core_pad_clamp(in->rx);
    p.cy = n64core_pad_clamp(in->ry);

    if (p.cx < -N64CORE_C_THRESHOLD) p.buttons |= N64CORE_PAD_CLEFT;
    if (p.cx >  N64CORE_C_THRESHOLD) p.buttons |= N64CORE_PAD_CRIGHT;
    if (p.cy < -N64CORE_C_THRESHOLD) p.buttons |= N64CORE_PAD_CUP;
    if (p.cy >  N64CORE_C_THRESHOLD) p.buttons |= N64CORE_PAD_CDOWN;

    p.stick_x = (int8_t)(p.lx * N64CORE_STICK_MAX);
    p.stick_y = (int8_t)(-p.ly * N64CORE_STICK_MAX);   /* NsomodInput y is down; the N64 stick y is up */
    return p;
}

static inline uint16_t n64core_pad_bits(const NsomodInput *in)
{
    return n64core_pad_read(in).buttons;
}

#endif /* N64CORE_PAD_H */
