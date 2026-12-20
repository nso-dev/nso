/* nescore_pad.h - NSO NES framework (nescore): NsomodInput -> NES controller byte.
 *
 * Include after sdk/nsomod.h. Header-only.
 *
 * Two bit orders exist among the NES ports:
 *   nescore_pad_bits(in)      A in bit 0 ... Right in bit 7: the order the NES
 *                          shift register leaves in RAM (Mega Man 1/3/4 lifts).
 *   nescore_pad_bits_rev(in)  Right in bit 0 ... A in bit 7: the reverse order
 *                          (Contra's CONTRA_BUTTON_*).
 * A NULL pad reads as no buttons. */
#ifndef GLUE_PAD_H
#define GLUE_PAD_H

#include <stdint.h>

static inline uint8_t nescore_pad_bits(const NsomodInput *in)
{
    uint8_t p = 0;
    if (in) {
        if (in->a)      p |= 0x01u;
        if (in->b)      p |= 0x02u;
        if (in->select) p |= 0x04u;
        if (in->start)  p |= 0x08u;
        if (in->up)     p |= 0x10u;
        if (in->down)   p |= 0x20u;
        if (in->left)   p |= 0x40u;
        if (in->right)  p |= 0x80u;
    }
    return p;
}

static inline uint8_t nescore_pad_bits_rev(const NsomodInput *in)
{
    uint8_t p = 0;
    if (in) {
        if (in->right)  p |= 0x01u;
        if (in->left)   p |= 0x02u;
        if (in->down)   p |= 0x04u;
        if (in->up)     p |= 0x08u;
        if (in->start)  p |= 0x10u;
        if (in->select) p |= 0x20u;
        if (in->b)      p |= 0x40u;
        if (in->a)      p |= 0x80u;
    }
    return p;
}

#endif /* GLUE_PAD_H */
