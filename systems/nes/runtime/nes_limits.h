/* nes_limits.h - the NES hardware limits NSO's "No Hardware Limits" option lifts (sdk/nsomod.h nsomod_no_limits),
 * shared by the NES ports' cores. Off, the default, a port is the console exactly. On:
 *   - every sprite on a line is drawn, not just the first NES_SPRITES_PER_LINE in OAM order;
 *   - no lag frames: the game never waits on the console (an NMI that overran the frame, a multi-frame load);
 *   - no DMC pops: a $4011 write does not jump the DMC output level. */
#ifndef NES_LIMITS_H
#define NES_LIMITS_H

#include <stdbool.h>

#define NES_SPRITES_PER_LINE 8   /* the PPU's sprite evaluation keeps this many per line */
#define NES_OAM_SPRITES 64

static inline unsigned nes_sprites_per_line(bool no_limits)
{
    return no_limits ? NES_OAM_SPRITES : NES_SPRITES_PER_LINE;
}

#endif
