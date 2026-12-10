/* n64pad.h - controller rumble, and an N64 pad's right stick from its C buttons.
 *  - Rumble: raylib's desktop (GLFW) SetGamepadVibration is a no-op, so an
 *    embedded game's Rumble Pak (nsomod.h nsomod_rumble) is played here as an
 *    evdev FF_RUMBLE effect: player 1's pad first (N64Pad_PreferJs), else the
 *    first pad that has one. Each N64Pad_Rumble call keeps it on for N64PAD_HOLD_MS,
 *    so it stops by itself when frames stop (pause menu, quit). External ports
 *    rumble through their own SDL; with the toggle off they get nso-norumble.so (norumble.c).
 *  - C buttons: a pad the player typed N64 and taught C buttons (Controllers > Button
 *    Mapping, ctrl.h) has them on the gamepad's y / x / stick clicks; N64Pad_RightAxes
 *    rebuilds the right stick NSO and the games read from them.
 * No device is known by id or name. The device part is src/n64pad.c. */
#ifndef NSO_N64PAD_H
#define NSO_N64PAD_H

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N64PAD_HOLD_MS 150

/* Bit `bit` of a sysfs capabilities file ("hex words, most significant first"). */
static inline bool N64Pad_CapBit(const char *text, int bit)
{
    unsigned long long w[16];
    int n = 0;
    const char *p = text;
    while (n < 16) {
        char *end;
        while (*p == ' ') p++;
        if (!*p || *p == '\n') break;
        w[n] = strtoull(p, &end, 16);
        if (end == p) break;
        p = end;
        n++;
    }
    int word = bit / 64;
    return word < n && ((w[n - 1 - word] >> (bit % 64)) & 1ULL);
}

/* src/n64pad.c (Linux; elsewhere no-ops). */
/* Once a second while /dev/input changes: the rumble devices. */
void N64Pad_Poll(void);
/* Rumble on this js device's pad first (player 1's; -1: the first with FF_RUMBLE). */
void N64Pad_PreferJs(int js);
/* The N64 Rumble setting (on by default). */
void N64Pad_SetEnabled(bool on);
/* level 0..1: the motor this frame (0 stops it), held N64PAD_HOLD_MS. */
void N64Pad_Rumble(float level);
/* Players 1-4 (embed ABI 3, nsomod_rumble_pad): player 0 is N64Pad_Rumble's pad, players
 * 1-3 the other rumble pads in evdev order. */
#define N64PAD_MAX_RUMBLE 4
void N64Pad_RumblePad(int player, float level);

/* n64pad.c includes <linux/input.h>, whose KEY_* macros clash with raylib's. */
#ifndef N64PAD_NO_RAYLIB
#include "raylib.h"
/* Whether raylib pad p's C buttons make its right stick (set by main.c from ctl_ui.h). */
[[maybe_unused]] static bool (*N64Pad_CButtonsHook)(int pad);

/* Right stick, -1..1, y down; on an N64 pad with taught C buttons, from them. */
static inline void N64Pad_RightAxes(int pad, float *rx, float *ry)
{
    *rx = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_X);
    *ry = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_RIGHT_Y);
    if (!IsGamepadAvailable(pad) || !N64Pad_CButtonsHook || !N64Pad_CButtonsHook(pad)) return;
    *rx = (float)(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_THUMB) - IsGamepadButtonDown(pad, GAMEPAD_BUTTON_LEFT_THUMB));
    *ry = (float)(IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT) - IsGamepadButtonDown(pad, GAMEPAD_BUTTON_RIGHT_FACE_UP));
}
#endif

#endif /* NSO_N64PAD_H */
