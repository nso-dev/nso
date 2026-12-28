/* snescore_pad.h - NSO SNES framework (snescore): NsomodInput -> SNES controller word.
 *
 * Include after sdk/nsomod.h. Header-only.
 *
 * snescore_pad_bits(in) returns the 16-bit auto-read joypad word as the SNES
 * stores it in $4218/$4219 (low byte $4218, high byte $4219):
 *   bit 15 B, 14 Y, 13 Select, 12 Start, 11 Up, 10 Down, 9 Left, 8 Right,
 *   bit  7 A,  6 X,  5 L,       4 R;  bits 3-0 are the controller signature (0).
 * A NULL pad reads as no buttons. */
#ifndef SNESCORE_PAD_H
#define SNESCORE_PAD_H

#include <stdint.h>

enum {
    SNESCORE_PAD_R      = 0x0010u,
    SNESCORE_PAD_L      = 0x0020u,
    SNESCORE_PAD_X      = 0x0040u,
    SNESCORE_PAD_A      = 0x0080u,
    SNESCORE_PAD_RIGHT  = 0x0100u,
    SNESCORE_PAD_LEFT   = 0x0200u,
    SNESCORE_PAD_DOWN   = 0x0400u,
    SNESCORE_PAD_UP     = 0x0800u,
    SNESCORE_PAD_START  = 0x1000u,
    SNESCORE_PAD_SELECT = 0x2000u,
    SNESCORE_PAD_Y      = 0x4000u,
    SNESCORE_PAD_B      = 0x8000u,
};

static inline uint16_t snescore_pad_bits(const NsomodInput *in)
{
    uint16_t p = 0;
    if (in) {
        if (in->b)      p |= SNESCORE_PAD_B;
        if (in->y)      p |= SNESCORE_PAD_Y;
        if (in->select) p |= SNESCORE_PAD_SELECT;
        if (in->start)  p |= SNESCORE_PAD_START;
        if (in->up)     p |= SNESCORE_PAD_UP;
        if (in->down)   p |= SNESCORE_PAD_DOWN;
        if (in->left)   p |= SNESCORE_PAD_LEFT;
        if (in->right)  p |= SNESCORE_PAD_RIGHT;
        if (in->a)      p |= SNESCORE_PAD_A;
        if (in->x)      p |= SNESCORE_PAD_X;
        if (in->l)      p |= SNESCORE_PAD_L;
        if (in->r)      p |= SNESCORE_PAD_R;
    }
    return p;
}

#endif /* SNESCORE_PAD_H */
