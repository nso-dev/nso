/* padmap.h - controller configuration, NES first (Settings > Controller).
 *
 * One mapping for every NES game NSO starts: Up, Down, Left, Right, Select,
 * Start, B, A, each with a keyboard key and a gamepad button. config/nso.cfg:
 *   nes.map.<button>.key = SDL key name ("Z", "Left Shift", "Return"), or "none"
 *   nes.map.<button>.pad = SDL controller button ("a", "dpup", "lefttrigger+"), or "none"
 *   nes.map.<button>.js  = the raw Linux joystick control ("b3", "a2+", "a2-"), or "none"
 *   nes.map.joydev       = Mednafen's id of the pad the raw controls were read from
 * <button> is up|down|left|right|select|start|b|a. Without any nes.map.* key the
 * mapping is the default (arrows, Z = B, X = A, Enter = Start, Right Shift = Select,
 * the pad as NSO reads it) and nothing is handed to the games.
 *
 * key and pad are raylib values (embedded games and the on-screen controller read
 * them through raylib). The same controls are written for the games NSO does not
 * run itself: Mednafen takes keys by SDL scancode and a pad by the raw js index
 * (+ the device id), the NESRecomp ports take SDL names in their config.ini.
 *
 * SNES is the same with twelve buttons (snes.map.<button>.*): up|down|left|right|select|
 * start|y|b|x|a|l|r. One PadSys descriptor per system carries its names and defaults; the
 * helpers take it, and PadMap_Nes* are the NES shorthands. Besides Mednafen (snes.input.*)
 * the SNES map reaches the zelda3 / sm ports (zelda3.ini, sm.ini: Controls lists under
 * [KeyMap] and [GamepadMap]) and the snesrecomp ports (keybinds.ini [player1], keyboard only).
 * N64 (n64.map.<button>.*): up|down|left|right (D-pad), stickup|stickdown|stickleft|stickright,
 * start|a|b|z|l|r, cup|cdown|cleft|cright. It reaches the games NSO runs itself (embed.h) and the
 * It reaches the games NSO runs itself (embed.h); no N64 port reads it (their SDL controller
 * setups are their own).
 * GameCube (gamecube.map.<button>.*): up|down|left|right (D-pad), stickup|stickdown|stickleft|stickright,
 * start|a|b|x|y|z|l|r, lanalog|ranalog (the analog L / R triggers), cup|cdown|cleft|cright (C-stick).
 * The Settings menu stores the map the same way; it is not handed to an emulator yet.
 * Mega Drive (md.map.<button>.*): the six-button pad, up|down|left|right|a|b|c|x|y|z|start|mode. Mednafen takes it
 * as md.input.port<N> gamepad6 and md.input.port<N>.gamepad6.<button> (PadSys.padType).
 * Pure helpers (no window): unit-tested in padmap_test.c. */
#ifndef NSO_PADMAP_H
#define NSO_PADMAP_H

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "raylib.h"
#include "jspad.h"
#include "lang.h"

enum { NES_BTN_UP, NES_BTN_DOWN, NES_BTN_LEFT, NES_BTN_RIGHT, NES_BTN_SELECT, NES_BTN_START,
       NES_BTN_B, NES_BTN_A, NES_BTN_COUNT };
enum { SNES_BTN_UP, SNES_BTN_DOWN, SNES_BTN_LEFT, SNES_BTN_RIGHT, SNES_BTN_SELECT, SNES_BTN_START,
       SNES_BTN_Y, SNES_BTN_B, SNES_BTN_X, SNES_BTN_A, SNES_BTN_L, SNES_BTN_R,
       SNES_BTN_ZL, SNES_BTN_ZR, SNES_BTN_COUNT };   /* ZL / ZR: the Switch Online pad's, no SNES game reads them */
/* N64: the D-pad, the analog stick as four directions (digital; the real stick stays analog
 * in the games), Start, A, B, Z, L, R and the four C buttons. */
enum { N64_BTN_UP, N64_BTN_DOWN, N64_BTN_LEFT, N64_BTN_RIGHT,
       N64_BTN_SUP, N64_BTN_SDOWN, N64_BTN_SLEFT, N64_BTN_SRIGHT,
       N64_BTN_START, N64_BTN_A, N64_BTN_B, N64_BTN_Z, N64_BTN_L, N64_BTN_R,
       N64_BTN_CUP, N64_BTN_CDOWN, N64_BTN_CLEFT, N64_BTN_CRIGHT, N64_BTN_COUNT };
/* GameCube: D-pad, main stick, Start, A, B, X, Y, Z, L / R digital, L / R analog, C-stick. */
enum { GC_BTN_UP, GC_BTN_DOWN, GC_BTN_LEFT, GC_BTN_RIGHT,
       GC_BTN_SUP, GC_BTN_SDOWN, GC_BTN_SLEFT, GC_BTN_SRIGHT,
       GC_BTN_START, GC_BTN_A, GC_BTN_B, GC_BTN_X, GC_BTN_Y, GC_BTN_Z,
       GC_BTN_L, GC_BTN_R, GC_BTN_LA, GC_BTN_RA,
       GC_BTN_CUP, GC_BTN_CDOWN, GC_BTN_CLEFT, GC_BTN_CRIGHT, GC_BTN_COUNT };
/* Mega Drive, six-button pad: D-pad, A B C, X Y Z, Start, Mode. */
enum { MD_BTN_UP, MD_BTN_DOWN, MD_BTN_LEFT, MD_BTN_RIGHT, MD_BTN_A, MD_BTN_B, MD_BTN_C,
       MD_BTN_X, MD_BTN_Y, MD_BTN_Z, MD_BTN_START, MD_BTN_MODE, MD_BTN_COUNT };
#define PAD_MAX_BTN 22
enum { PAD_JS_NONE = 0, PAD_JS_BUTTON = 1, PAD_JS_AXIS_NEG = 2, PAD_JS_AXIS_POS = 3 };

typedef struct {
    int key;       /* raylib KEY_*, 0 = none */
    int pad;       /* raylib GAMEPAD_BUTTON_*, -1 = none */
    int jsKind;    /* PAD_JS_* */
    int jsIdx;
} PadBind;

typedef struct {
    PadBind b[PAD_MAX_BTN];
    char joyId[40];      /* 32 hex digits, "" = unknown */
    bool custom;         /* some <id>.map.* key is in the config: hand the mapping to the games */
    bool turbo[2];       /* NES: A / B fire rapidly (<prefix>.turbo_a / turbo_b; Mednafen rapid_a / rapid_b) */
} PadSysMap;
typedef PadSysMap NesPadMap;

/* One controller system: config prefix and Mednafen module (id), its buttons (config names, in
 * the order they are asked for; the first gameCount are the console's own, the games and ports
 * get only those), the defaults, which of them are A and B (the holds) and ZR (-1 if none), and the
 * Mednafen pad type that has these buttons (NULL = "gamepad", the module's default type). */
typedef struct {
    const char *id;
    int count, gameCount;
    const char *const *names;
    const PadBind *def;
    int btnA, btnB, btnZR;
    const char *padType;
} PadSys;

static const char *const PADMAP_NES_NAMES[NES_BTN_COUNT] = { "up", "down", "left", "right", "select", "start", "b", "a" };
static const char *const PADMAP_SNES_NAMES[SNES_BTN_COUNT] = { "up", "down", "left", "right", "select", "start", "y", "b", "x", "a", "l", "r", "zl", "zr" };
static const char *const PADMAP_N64_NAMES[N64_BTN_COUNT] = { "up", "down", "left", "right", "stickup", "stickdown", "stickleft", "stickright",
                                                             "start", "a", "b", "z", "l", "r", "cup", "cdown", "cleft", "cright" };
static const char *const PADMAP_GC_NAMES[GC_BTN_COUNT] = { "up", "down", "left", "right", "stickup", "stickdown", "stickleft", "stickright",
                                                            "start", "a", "b", "x", "y", "z", "l", "r", "lanalog", "ranalog",
                                                            "cup", "cdown", "cleft", "cright" };
static const char *const PADMAP_MD_NAMES[MD_BTN_COUNT] = { "up", "down", "left", "right", "a", "b", "c", "x", "y", "z", "start", "mode" };

/* Keys that can be bound: raylib key, SDL scancode (= USB HID usage, what Mednafen
 * stores), SDL name (what the NESRecomp ports store). Escape, Backspace (rewind),
 * End and the function keys are NSO's or the emulator's own. */
typedef struct { int key; int scan; const char *name; } PadKeyInfo;
static const PadKeyInfo PADMAP_KEYS[] = {
    { KEY_A, 4, "A" }, { KEY_B, 5, "B" }, { KEY_C, 6, "C" }, { KEY_D, 7, "D" }, { KEY_E, 8, "E" },
    { KEY_F, 9, "F" }, { KEY_G, 10, "G" }, { KEY_H, 11, "H" }, { KEY_I, 12, "I" }, { KEY_J, 13, "J" },
    { KEY_K, 14, "K" }, { KEY_L, 15, "L" }, { KEY_M, 16, "M" }, { KEY_N, 17, "N" }, { KEY_O, 18, "O" },
    { KEY_P, 19, "P" }, { KEY_Q, 20, "Q" }, { KEY_R, 21, "R" }, { KEY_S, 22, "S" }, { KEY_T, 23, "T" },
    { KEY_U, 24, "U" }, { KEY_V, 25, "V" }, { KEY_W, 26, "W" }, { KEY_X, 27, "X" }, { KEY_Y, 28, "Y" },
    { KEY_Z, 29, "Z" },
    { KEY_ONE, 30, "1" }, { KEY_TWO, 31, "2" }, { KEY_THREE, 32, "3" }, { KEY_FOUR, 33, "4" },
    { KEY_FIVE, 34, "5" }, { KEY_SIX, 35, "6" }, { KEY_SEVEN, 36, "7" }, { KEY_EIGHT, 37, "8" },
    { KEY_NINE, 38, "9" }, { KEY_ZERO, 39, "0" },
    { KEY_ENTER, 40, "Return" }, { KEY_TAB, 43, "Tab" }, { KEY_SPACE, 44, "Space" },
    { KEY_MINUS, 45, "-" }, { KEY_EQUAL, 46, "=" }, { KEY_LEFT_BRACKET, 47, "[" },
    { KEY_RIGHT_BRACKET, 48, "]" }, { KEY_BACKSLASH, 49, "\\" }, { KEY_SEMICOLON, 51, ";" },
    { KEY_APOSTROPHE, 52, "'" }, { KEY_GRAVE, 53, "`" }, { KEY_COMMA, 54, "," },
    { KEY_PERIOD, 55, "." }, { KEY_SLASH, 56, "/" },
    { KEY_INSERT, 73, "Insert" }, { KEY_HOME, 74, "Home" }, { KEY_PAGE_UP, 75, "PageUp" },
    { KEY_DELETE, 76, "Delete" }, { KEY_PAGE_DOWN, 78, "PageDown" },
    { KEY_RIGHT, 79, "Right" }, { KEY_LEFT, 80, "Left" }, { KEY_DOWN, 81, "Down" }, { KEY_UP, 82, "Up" },
    { KEY_KP_DIVIDE, 84, "Keypad /" }, { KEY_KP_MULTIPLY, 85, "Keypad *" },
    { KEY_KP_SUBTRACT, 86, "Keypad -" }, { KEY_KP_ADD, 87, "Keypad +" }, { KEY_KP_ENTER, 88, "Keypad Enter" },
    { KEY_KP_1, 89, "Keypad 1" }, { KEY_KP_2, 90, "Keypad 2" }, { KEY_KP_3, 91, "Keypad 3" },
    { KEY_KP_4, 92, "Keypad 4" }, { KEY_KP_5, 93, "Keypad 5" }, { KEY_KP_6, 94, "Keypad 6" },
    { KEY_KP_7, 95, "Keypad 7" }, { KEY_KP_8, 96, "Keypad 8" }, { KEY_KP_9, 97, "Keypad 9" },
    { KEY_KP_0, 98, "Keypad 0" }, { KEY_KP_DECIMAL, 99, "Keypad ." },
    { KEY_LEFT_CONTROL, 224, "Left Ctrl" }, { KEY_LEFT_SHIFT, 225, "Left Shift" },
    { KEY_LEFT_ALT, 226, "Left Alt" }, { KEY_RIGHT_CONTROL, 228, "Right Ctrl" },
    { KEY_RIGHT_SHIFT, 229, "Right Shift" }, { KEY_RIGHT_ALT, 230, "Right Alt" },
};
#define PADMAP_KEY_COUNT ((int)(sizeof(PADMAP_KEYS) / sizeof(PADMAP_KEYS[0])))

static inline const PadKeyInfo *PadMap_KeyInfo(int key)
{
    for (int i = 0; i < PADMAP_KEY_COUNT; i++) if (PADMAP_KEYS[i].key == key) return &PADMAP_KEYS[i];
    return NULL;
}

static inline bool PadMap_KeyBindable(int key) { return PadMap_KeyInfo(key) != NULL; }

static inline int PadMap_KeyByName(const char *name)
{
    for (int i = 0; name && i < PADMAP_KEY_COUNT; i++) {
        const char *a = PADMAP_KEYS[i].name, *b = name;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
        if (!*a && !*b) return PADMAP_KEYS[i].key;
    }
    return 0;
}

/* Gamepad buttons (raylib's standard layout): SDL name, and the Nintendo label NSO shows. */
typedef struct { int btn; const char *sdl; const char *label; } PadBtnInfo;
static const PadBtnInfo PADMAP_PADS[] = {
    { GAMEPAD_BUTTON_LEFT_FACE_UP, "dpup", "D-Pad Up" }, { GAMEPAD_BUTTON_LEFT_FACE_DOWN, "dpdown", "D-Pad Down" },
    { GAMEPAD_BUTTON_LEFT_FACE_LEFT, "dpleft", "D-Pad Left" }, { GAMEPAD_BUTTON_LEFT_FACE_RIGHT, "dpright", "D-Pad Right" },
    { GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, "b", "A" }, { GAMEPAD_BUTTON_RIGHT_FACE_DOWN, "a", "B" },
    { GAMEPAD_BUTTON_RIGHT_FACE_UP, "y", "X" }, { GAMEPAD_BUTTON_RIGHT_FACE_LEFT, "x", "Y" },
    { GAMEPAD_BUTTON_LEFT_TRIGGER_1, "leftshoulder", "L" }, { GAMEPAD_BUTTON_RIGHT_TRIGGER_1, "rightshoulder", "R" },
    { GAMEPAD_BUTTON_LEFT_TRIGGER_2, "lefttrigger+", "ZL" }, { GAMEPAD_BUTTON_RIGHT_TRIGGER_2, "righttrigger+", "ZR" },
    { GAMEPAD_BUTTON_MIDDLE_LEFT, "back", "-" }, { GAMEPAD_BUTTON_MIDDLE_RIGHT, "start", "+" },
    { GAMEPAD_BUTTON_LEFT_THUMB, "leftstick", "L Stick" }, { GAMEPAD_BUTTON_RIGHT_THUMB, "rightstick", "R Stick" },
};
#define PADMAP_PAD_COUNT ((int)(sizeof(PADMAP_PADS) / sizeof(PADMAP_PADS[0])))

static inline const PadBtnInfo *PadMap_PadInfo(int btn)
{
    for (int i = 0; i < PADMAP_PAD_COUNT; i++) if (PADMAP_PADS[i].btn == btn) return &PADMAP_PADS[i];
    return NULL;
}

/* The Guide button opens NSO's menu, so it cannot be a game button. */
static inline bool PadMap_PadBindable(int btn) { return PadMap_PadInfo(btn) != NULL; }

static inline int PadMap_PadByName(const char *name)
{
    for (int i = 0; name && i < PADMAP_PAD_COUNT; i++)
        if (strcmp(PADMAP_PADS[i].sdl, name) == 0) return PADMAP_PADS[i].btn;
    return -1;
}

static const PadBind PADMAP_NES_DEF[NES_BTN_COUNT] = {
    { KEY_UP, GAMEPAD_BUTTON_LEFT_FACE_UP, 0, 0 }, { KEY_DOWN, GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 0 },
    { KEY_LEFT, GAMEPAD_BUTTON_LEFT_FACE_LEFT, 0, 0 }, { KEY_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 0, 0 },
    { KEY_RIGHT_SHIFT, GAMEPAD_BUTTON_MIDDLE_LEFT, 0, 0 }, { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, 0, 0 },
    { KEY_Z, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, 0, 0 }, { KEY_X, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, 0, 0 },
};
/* The keys of the smw port's defaults (embed.h): X = A, Z = B, S = X, A = Y, C = L, V = R. */
static const PadBind PADMAP_SNES_DEF[SNES_BTN_COUNT] = {
    { KEY_UP, GAMEPAD_BUTTON_LEFT_FACE_UP, 0, 0 }, { KEY_DOWN, GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 0 },
    { KEY_LEFT, GAMEPAD_BUTTON_LEFT_FACE_LEFT, 0, 0 }, { KEY_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 0, 0 },
    { KEY_RIGHT_SHIFT, GAMEPAD_BUTTON_MIDDLE_LEFT, 0, 0 }, { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, 0, 0 },
    { KEY_A, GAMEPAD_BUTTON_RIGHT_FACE_LEFT, 0, 0 }, { KEY_Z, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, 0, 0 },
    { KEY_S, GAMEPAD_BUTTON_RIGHT_FACE_UP, 0, 0 }, { KEY_X, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, 0, 0 },
    { KEY_C, GAMEPAD_BUTTON_LEFT_TRIGGER_1, 0, 0 }, { KEY_V, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, 0, 0 },
    { 0, GAMEPAD_BUTTON_LEFT_TRIGGER_2, 0, 0 }, { 0, GAMEPAD_BUTTON_RIGHT_TRIGGER_2, 0, 0 },
};
/* N64 defaults = what the embedded games read without a map (embed.h): the arrows are the stick,
 * the pad's D-pad the D-pad, I / K / J / L the C buttons (the analog sticks and the C buttons of a
 * Switch-mode N64 pad are read on top of these, they are no bindings). */
static const PadBind PADMAP_N64_DEF[N64_BTN_COUNT] = {
    { 0, GAMEPAD_BUTTON_LEFT_FACE_UP, 0, 0 }, { 0, GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 0 },
    { 0, GAMEPAD_BUTTON_LEFT_FACE_LEFT, 0, 0 }, { 0, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 0, 0 },
    { KEY_UP, -1, 0, 0 }, { KEY_DOWN, -1, 0, 0 }, { KEY_LEFT, -1, 0, 0 }, { KEY_RIGHT, -1, 0, 0 },
    { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, 0, 0 },
    { KEY_X, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, 0, 0 }, { KEY_Z, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, 0, 0 },
    { KEY_LEFT_SHIFT, GAMEPAD_BUTTON_LEFT_TRIGGER_2, 0, 0 },
    { KEY_C, GAMEPAD_BUTTON_LEFT_TRIGGER_1, 0, 0 }, { KEY_V, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, 0, 0 },
    { KEY_I, -1, 0, 0 }, { KEY_K, -1, 0, 0 }, { KEY_J, -1, 0, 0 }, { KEY_L, -1, 0, 0 },
};
static const PadSys PADSYS_NES = { "nes", NES_BTN_COUNT, NES_BTN_COUNT, PADMAP_NES_NAMES, PADMAP_NES_DEF, NES_BTN_A, NES_BTN_B, -1, NULL };
static const PadSys PADSYS_SNES = { "snes", SNES_BTN_COUNT, SNES_BTN_R + 1, PADMAP_SNES_NAMES, PADMAP_SNES_DEF, SNES_BTN_A, SNES_BTN_B, SNES_BTN_ZR, NULL };

static const PadSys PADSYS_N64 = { "n64", N64_BTN_COUNT, N64_BTN_COUNT, PADMAP_N64_NAMES, PADMAP_N64_DEF, N64_BTN_A, N64_BTN_B, -1, NULL };

static const PadBind PADMAP_GC_DEF[GC_BTN_COUNT] = {
    { 0, GAMEPAD_BUTTON_LEFT_FACE_UP, 0, 0 }, { 0, GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 0 },
    { 0, GAMEPAD_BUTTON_LEFT_FACE_LEFT, 0, 0 }, { 0, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 0, 0 },
    { KEY_UP, -1, 0, 0 }, { KEY_DOWN, -1, 0, 0 }, { KEY_LEFT, -1, 0, 0 }, { KEY_RIGHT, -1, 0, 0 },
    { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, 0, 0 },
    { KEY_X, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, 0, 0 }, { KEY_Z, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, 0, 0 },
    { KEY_S, GAMEPAD_BUTTON_RIGHT_FACE_UP, 0, 0 }, { KEY_A, GAMEPAD_BUTTON_RIGHT_FACE_LEFT, 0, 0 },
    { KEY_Q, -1, 0, 0 },
    { KEY_C, GAMEPAD_BUTTON_LEFT_TRIGGER_1, 0, 0 }, { KEY_V, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, 0, 0 },
    { 0, GAMEPAD_BUTTON_LEFT_TRIGGER_2, 0, 0 }, { 0, GAMEPAD_BUTTON_RIGHT_TRIGGER_2, 0, 0 },
    { KEY_I, -1, 0, 0 }, { KEY_K, -1, 0, 0 }, { KEY_J, -1, 0, 0 }, { KEY_L, -1, 0, 0 },
};
static const PadSys PADSYS_GC = { "gamecube", GC_BTN_COUNT, GC_BTN_COUNT, PADMAP_GC_NAMES, PADMAP_GC_DEF, GC_BTN_A, GC_BTN_B, -1, NULL };

/* Mega Drive: A B C on the pad's lower face buttons (Y, B, A), X Y Z on L, X, R; the keys are the usual emulator rows
 * (A S D / Q W E). */
static const PadBind PADMAP_MD_DEF[MD_BTN_COUNT] = {
    { KEY_UP, GAMEPAD_BUTTON_LEFT_FACE_UP, 0, 0 }, { KEY_DOWN, GAMEPAD_BUTTON_LEFT_FACE_DOWN, 0, 0 },
    { KEY_LEFT, GAMEPAD_BUTTON_LEFT_FACE_LEFT, 0, 0 }, { KEY_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_RIGHT, 0, 0 },
    { KEY_A, GAMEPAD_BUTTON_RIGHT_FACE_LEFT, 0, 0 }, { KEY_S, GAMEPAD_BUTTON_RIGHT_FACE_DOWN, 0, 0 },
    { KEY_D, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, 0, 0 },
    { KEY_Q, GAMEPAD_BUTTON_LEFT_TRIGGER_1, 0, 0 }, { KEY_W, GAMEPAD_BUTTON_RIGHT_FACE_UP, 0, 0 },
    { KEY_E, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, 0, 0 },
    { KEY_ENTER, GAMEPAD_BUTTON_MIDDLE_RIGHT, 0, 0 }, { KEY_RIGHT_SHIFT, GAMEPAD_BUTTON_MIDDLE_LEFT, 0, 0 },
};
static const PadSys PADSYS_MD = { "md", MD_BTN_COUNT, MD_BTN_COUNT, PADMAP_MD_NAMES, PADMAP_MD_DEF, MD_BTN_C, MD_BTN_B, -1, "gamepad6" };   /* the holds: C and B sit on the pad's A and B */

/* NSO's own menus ask a system's map for the same actions as the games: the
 * directions and A / B, plus the button that opens Details (X, or C-up on the
 * N64 pad), the one that opens the sort panel (Y, or C-down) and the one that
 * opens the sidebar (C-left). -1: this system has no such button. */
enum { PAD_MENU_UP, PAD_MENU_DOWN, PAD_MENU_LEFT, PAD_MENU_RIGHT,
       PAD_MENU_CONFIRM, PAD_MENU_BACK, PAD_MENU_START,
       PAD_MENU_DETAILS, PAD_MENU_SORT, PAD_MENU_SIDEBAR, PAD_MENU_COUNT };

static inline int PadMap_NameIndex(const PadSys *sys, const char *name)
{
    for (int i = 0; sys && name && i < sys->count; i++) if (strcmp(sys->names[i], name) == 0) return i;
    return -1;
}

static inline int PadMap_MenuIndex(const PadSys *sys, int action)
{
    int i;
    if (!sys) return -1;
    switch (action) {
        case PAD_MENU_UP: return PadMap_NameIndex(sys, "up");
        case PAD_MENU_DOWN: return PadMap_NameIndex(sys, "down");
        case PAD_MENU_LEFT: return PadMap_NameIndex(sys, "left");
        case PAD_MENU_RIGHT: return PadMap_NameIndex(sys, "right");
        case PAD_MENU_CONFIRM: return sys->btnA;
        case PAD_MENU_BACK: return sys->btnB;
        case PAD_MENU_START: return PadMap_NameIndex(sys, "start");
        case PAD_MENU_DETAILS:
            i = PadMap_NameIndex(sys, "x");
            return i >= 0 ? i : PadMap_NameIndex(sys, "cup");
        case PAD_MENU_SORT:
            i = PadMap_NameIndex(sys, "y");
            return i >= 0 ? i : PadMap_NameIndex(sys, "cdown");
        case PAD_MENU_SIDEBAR: return PadMap_NameIndex(sys, "cleft");
        default: return -1;
    }
}

/* The raylib pad the menus read (ctl_ui.h sets it with nso.h's nsoNavPad). */
[[maybe_unused]] static int padMapNavPad;

/* A bound control as menus read it: the raylib gamepad button or the raw js
 * control, held now. Edges are tracked by the caller so they do not repeat. */
static inline bool PadMap_BindDown(const PadBind *b)
{
    if (!b) return false;
    if (b->pad >= 0 && IsGamepadAvailable(padMapNavPad) && IsGamepadButtonDown(padMapNavPad, b->pad)) return true;
    return b->jsKind != PAD_JS_NONE && JsPad_Down(b->jsKind, b->jsIdx);
}

static inline void PadMap_Defaults(const PadSys *sys, PadSysMap *m)
{
    memset(m, 0, sizeof(*m));
    memcpy(m->b, sys->def, sizeof(PadBind) * (size_t)sys->count);
}

static inline void PadMap_NesDefaults(NesPadMap *m) { PadMap_Defaults(&PADSYS_NES, m); }

/* "b3" / "a2+" / "a2-" / "none". */
static inline void PadMap_JsText(const PadBind *b, char *out, size_t n)
{
    if (b->jsKind == PAD_JS_BUTTON) snprintf(out, n, "b%d", b->jsIdx);
    else if (b->jsKind == PAD_JS_AXIS_NEG || b->jsKind == PAD_JS_AXIS_POS)
        snprintf(out, n, "a%d%c", b->jsIdx, b->jsKind == PAD_JS_AXIS_POS ? '+' : '-');
    else snprintf(out, n, "none");
}

static inline bool PadMap_JsParse(const char *s, int *kind, int *idx)
{
    char *end;
    long v;
    *kind = PAD_JS_NONE;
    *idx = 0;
    if (!s || !strcmp(s, "none") || !*s) return true;
    if (s[0] != 'b' && s[0] != 'a') return false;
    v = strtol(s + 1, &end, 10);
    if (end == s + 1 || v < 0 || v > 255) return false;
    if (s[0] == 'b') { if (*end) return false; *kind = PAD_JS_BUTTON; }
    else {
        if ((*end != '+' && *end != '-') || end[1]) return false;
        *kind = *end == '+' ? PAD_JS_AXIS_POS : PAD_JS_AXIS_NEG;
    }
    *idx = (int)v;
    return true;
}

/* "Do Not Set Button" (Suspend Menu > Controller): no key, no pad button, no raw control. Saved as "none" on all
 * three keys, so a game's unbound button stays unbound (it does not fall back to the system's map). */
static inline void PadMap_Unbind(PadBind *b) { *b = (PadBind){ 0, -1, PAD_JS_NONE, 0 }; }
static inline bool PadMap_Unbound(const PadBind *b) { return !b->key && b->pad < 0 && b->jsKind == PAD_JS_NONE; }

/* Per-game action legends of the Suspend Menu's controller screen, keyed by system id and game slug
 * (gamelaunch.h GameSlug); NULL: the plain button name. */
typedef struct { const char *sys, *slug; const char *act[NES_BTN_COUNT]; } PadLegend;
static const PadLegend PADMAP_LEGENDS[] = {
    { "nes", "super-mario-bros", { "Climb", "Crouch / Enter Pipe", "Move Left", "Move Right",
                                   "Select Mode", "Pause", "Run / Fireball", "Jump" } },
};

static inline const char *PadMap_Legend(const char *sys, const char *slug, int btn)
{
    if (!sys || !slug || btn < 0 || btn >= NES_BTN_COUNT) return NULL;
    for (size_t i = 0; i < sizeof(PADMAP_LEGENDS) / sizeof(PADMAP_LEGENDS[0]); i++)
        if (!strcmp(PADMAP_LEGENDS[i].sys, sys) && !strcmp(PADMAP_LEGENDS[i].slug, slug)) return PADMAP_LEGENDS[i].act[btn];
    return NULL;
}

/* NES turbo (a game's A / B fire rapidly): the slot of button i (0 = A, 1 = B), -1 for any other button. */
static inline int PadMap_TurboSlot(const PadSys *sys, int i)
{
    return sys == &PADSYS_NES && i == NES_BTN_A ? 0 : sys == &PADSYS_NES && i == NES_BTN_B ? 1 : -1;
}

/* A turbo button on frame `frame` of the game: held, it is pressed for PADMAP_TURBO_FRAMES frames, released for as many. */
#define PADMAP_TURBO_FRAMES 3
static inline bool PadMap_TurboPress(bool held, bool turbo, unsigned frame)
{
    return held && (!turbo || (frame / PADMAP_TURBO_FRAMES) % 2 == 0);
}

static inline void PadMap_TurboKey(const char *id, int slot, char *key, size_t n)
{
    snprintf(key, n, "%s.turbo_%c", id, slot ? 'b' : 'a');
}

/* Config text -> mapping; a missing or unreadable key keeps its default. prefix: the keys' prefix
 * (NULL = sys->id, the system's map; "nes.game.<slug>" = one game's own map). */
static inline void PadMap_LoadAs(const PadSys *sys, const char *prefix, PadSysMap *m, const char *text)
{
    char key[256], v[64];
    const char *id = prefix ? prefix : sys->id;
    PadMap_Defaults(sys, m);
    for (int i = 0; text && i < sys->count; i++) {
        PadBind *b = &m->b[i];
        snprintf(key, sizeof(key), "%s.map.%s.key", id, sys->names[i]);
        if (Cfg_Get(text, key, v, sizeof(v))) {
            int k = PadMap_KeyByName(v);
            m->custom = true;
            if (!v[0] || !strcmp(v, "none")) b->key = 0;
            else if (k) b->key = k;
        }
        snprintf(key, sizeof(key), "%s.map.%s.pad", id, sys->names[i]);
        if (Cfg_Get(text, key, v, sizeof(v))) {
            int p = PadMap_PadByName(v);
            m->custom = true;
            if (!v[0] || !strcmp(v, "none")) b->pad = -1;
            else if (p >= 0) b->pad = p;
        }
        snprintf(key, sizeof(key), "%s.map.%s.js", id, sys->names[i]);
        if (Cfg_Get(text, key, v, sizeof(v))) {
            int kind, idx;
            m->custom = true;
            if (PadMap_JsParse(v, &kind, &idx)) { b->jsKind = kind; b->jsIdx = idx; }
        }
    }
    snprintf(key, sizeof(key), "%s.map.joydev", id);
    if (text && Cfg_Get(text, key, v, sizeof(v)) && strlen(v) == 32) memcpy(m->joyId, v, 33);
    for (int s = 0; prefix && text && s < 2; s++) {
        PadMap_TurboKey(id, s, key, sizeof(key));
        m->turbo[s] = Cfg_Get(text, key, v, sizeof(v)) && !strcmp(v, "1");
    }
}

static inline void PadMap_Load(const PadSys *sys, PadSysMap *m, const char *text) { PadMap_LoadAs(sys, NULL, m, text); }

/* A game's map: its own override (prefix keys) when it has one, else the system's map (global). */
static inline bool PadMap_LoadGame(const PadSys *sys, const char *prefix, const PadSysMap *global, PadSysMap *m, const char *text)
{
    PadMap_LoadAs(sys, prefix, m, text);
    bool own = m->custom, turbo[2] = { m->turbo[0], m->turbo[1] };
    if (!own) {
        *m = *global;
        memcpy(m->turbo, turbo, sizeof(turbo));
    }
    if (turbo[0] || turbo[1]) m->custom = true;   /* Mednafen gets the map: its rapid_a / rapid_b words come with it */
    return own;
}

static inline void PadMap_NesLoad(NesPadMap *m, const char *text) { PadMap_Load(&PADSYS_NES, m, text); }

/* A game's turbo flags: "1" when on, the key removed when off (the map keys are left alone). */
static inline bool PadMap_SaveTurbo(const PadSys *sys, const char *prefix, const PadSysMap *m, const char *cfgPath)
{
    char key[256];
    char *text = Cfg_ReadAll(cfgPath);
    bool ok = text != NULL;
    for (int s = 0; ok && s < 2; s++) {
        PadMap_TurboKey(prefix ? prefix : sys->id, s, key, sizeof(key));
        ok = Cfg_SetKey(&text, key, m->turbo[s] ? "1" : NULL);
    }
    ok = ok && Cfg_WriteAll(cfgPath, text);
    free(text);
    return ok;
}

static inline bool PadMap_SaveAs(const PadSys *sys, const char *prefix, const PadSysMap *m, const char *cfgPath)
{
    char key[256], v[64];
    const char *id = prefix ? prefix : sys->id;
    bool ok = true;
    for (int i = 0; i < sys->count; i++) {
        const PadBind *b = &m->b[i];
        const PadKeyInfo *ki = PadMap_KeyInfo(b->key);
        const PadBtnInfo *pi = PadMap_PadInfo(b->pad);
        snprintf(key, sizeof(key), "%s.map.%s.key", id, sys->names[i]);
        ok &= Cfg_SaveKey(cfgPath, key, ki ? ki->name : "none");
        snprintf(key, sizeof(key), "%s.map.%s.pad", id, sys->names[i]);
        ok &= Cfg_SaveKey(cfgPath, key, pi ? pi->sdl : "none");
        snprintf(key, sizeof(key), "%s.map.%s.js", id, sys->names[i]);
        PadMap_JsText(b, v, sizeof(v));
        ok &= Cfg_SaveKey(cfgPath, key, v);
    }
    snprintf(key, sizeof(key), "%s.map.joydev", id);
    ok &= Cfg_SaveKey(cfgPath, key, m->joyId);
    return ok;
}

static inline bool PadMap_Save(const PadSys *sys, const PadSysMap *m, const char *cfgPath) { return PadMap_SaveAs(sys, NULL, m, cfgPath); }

static inline bool PadMap_NesSave(const NesPadMap *m, const char *cfgPath) { return PadMap_Save(&PADSYS_NES, m, cfgPath); }

/* Back to the default: every <prefix>.map.* and turbo key leaves the config (the whole file: no size limit). */
static inline bool PadMap_ClearAs(const PadSys *sys, const char *prefix, const char *cfgPath)
{
    char key[256];
    const char *id = prefix ? prefix : sys->id;
    char *text = Cfg_ReadAll(cfgPath);
    bool ok = text != NULL;
    if (ok && !text[0]) { free(text); return true; }   /* missing or empty: nothing to clear */
    for (int i = 0; ok && i < sys->count * 3 + 3; i++) {
        if (i >= sys->count * 3 + 1) PadMap_TurboKey(id, i - sys->count * 3 - 1, key, sizeof(key));
        else if (i == sys->count * 3) snprintf(key, sizeof(key), "%s.map.joydev", id);
        else snprintf(key, sizeof(key), "%s.map.%s.%s", id, sys->names[i / 3], i % 3 == 0 ? "key" : i % 3 == 1 ? "pad" : "js");
        ok = Cfg_SetKey(&text, key, NULL);
    }
    ok = ok && Cfg_WriteAll(cfgPath, text);
    free(text);
    return ok;
}

static inline bool PadMap_Clear(const PadSys *sys, const char *cfgPath) { return PadMap_ClearAs(sys, NULL, cfgPath); }

static inline bool PadMap_NesClear(const char *cfgPath) { return PadMap_Clear(&PADSYS_NES, cfgPath); }

/* ---- The live pad at launch ----
 * Mednafen's joystick id is bus, vendor, product, version, axes, buttons (4 hex digits each).
 * A saved nes.map.joydev / snes.map.joydev is the pad the map was recorded on; at launch the
 * map is bound to the player's pad when it is the same model (bus, version and Mednafen's
 * duplicate number may differ), so the raw indexes mean the same controls. */

/* Point m at liveId if it is the same model (vendor, product, axes, buttons). */
static inline bool PadMap_BindLive(PadSysMap *m, const char *liveId)
{
    if (!m || !liveId || strlen(liveId) != 32 || strlen(m->joyId) != 32) return false;
    for (int f = 1; f <= 5; f++) if (f != 3 && JsPad_IdField(m->joyId, f) != JsPad_IdField(liveId, f)) return false;
    snprintf(m->joyId, sizeof(m->joyId), "%s", liveId);
    return true;
}

/* ---- one mapping for every system ---- */

/* The SDL slot Map Controller (ctrl.h) teaches for an N64 C button; "" for any other button. */
static inline const char *PadMap_CButtonSdl(const char *name)
{
    if (!name) return "";
    if (!strcmp(name, "cup")) return "y";
    if (!strcmp(name, "cdown")) return "x";
    if (!strcmp(name, "cleft")) return "leftstick";
    if (!strcmp(name, "cright")) return "rightstick";
    return "";
}

/* The raw js control of an SDL slot ("b", "dpup", "leftshoulder"): false when the pad has none.
 * onlyTaught: the slot has no default position (the C buttons), only what was taught counts. */
typedef bool (*PadMapRawFn)(void *ctx, const char *sdl, bool onlyTaught, int *kind, int *idx);

/* A system's buttons from one pad's mapping: every button bound to a pad button of the standard layout
 * (named by PADMAP_PADS) takes that slot's js control, so the games read what Map Controller taught (or
 * the pad's own defaults) whatever system runs. Keys are kept as they are. The C buttons follow their
 * taught slots only. A button with no pad button where the system has one (Do Not Set) stays unbound. */
static inline void PadMap_DeriveJs(const PadSys *sys, PadSysMap *m, PadMapRawFn fn, void *ctx)
{
    for (int i = 0; sys && m && fn && i < sys->count; i++) {
        const PadBind *def = &sys->def[i];
        char sdl[24] = "";
        bool only = false;
        int kind, idx;
        if (m->b[i].pad >= 0) {
            const PadBtnInfo *info = PadMap_PadInfo(m->b[i].pad);
            if (info) snprintf(sdl, sizeof(sdl), "%s", info->sdl);
            size_t l = strlen(sdl);
            if (l && sdl[l - 1] == '+') sdl[l - 1] = '\0';
        } else if (def->pad < 0) {
            snprintf(sdl, sizeof(sdl), "%s", PadMap_CButtonSdl(sys->names[i]));
            only = true;
        }
        if (!sdl[0] || !fn(ctx, sdl, only, &kind, &idx)) continue;
        m->b[i].jsKind = kind;
        m->b[i].jsIdx = idx;
    }
}

/* ---- Mednafen ---- */

/* The value of one nes.input.port1.gamepad.<button> setting:
 * "keyboard 0x0 <scancode> || joystick 0x<id> button_<n>" (abs_<n>+ / abs_<n>- for
 * an axis or hat); "" when nothing is bound. */
static inline void PadMap_MednafenValue(const PadBind *b, const char *joyId, char *out, size_t n)
{
    const PadKeyInfo *ki = PadMap_KeyInfo(b->key);
    size_t used = 0;
    out[0] = '\0';
    if (ki) used = (size_t)snprintf(out, n, "keyboard 0x0 %d", ki->scan);
    if (b->jsKind != PAD_JS_NONE && joyId && strlen(joyId) == 32 && used < n) {
        char ctl[24];
        if (b->jsKind == PAD_JS_BUTTON) snprintf(ctl, sizeof(ctl), "button_%d", b->jsIdx);
        else snprintf(ctl, sizeof(ctl), "abs_%d%c", b->jsIdx, b->jsKind == PAD_JS_AXIS_POS ? '+' : '-');
        snprintf(out + used, n - used, "%sjoystick 0x%s %s", used ? " || " : "", joyId, ctl);
    }
}

/* The two words that put the system's pad type on a Mednafen port ("-md.input.port1", "gamepad6") into buf;
 * 0 when the system uses the default type or buf is too small. */
static inline int PadMap_MednafenTypeWords(const PadSys *sys, int port, char *buf, size_t cap, char **words, int max)
{
    size_t a, b;
    if (!sys->padType || max < 2 || port < 1) return 0;
    a = (size_t)snprintf(buf, cap, "-%s.input.port%d", sys->id, port) + 1;
    b = strlen(sys->padType) + 1;
    if (a + b > cap) return 0;
    memcpy(buf + a, sys->padType, b);
    words[0] = buf;
    words[1] = buf + a;
    return 2;
}

/* One "-option value" pair at buf + *used: its two words into words[*n], then *used / *n advance. */
static inline bool PadMap_AddWords(const char *opt, const char *val, char *buf, size_t cap, size_t *used, char **words, int *n)
{
    size_t lo = strlen(opt) + 1, lv = strlen(val) + 1;
    if (*used + lo + lv > cap) return false;
    words[(*n)++] = memcpy(buf + *used, opt, lo);
    *used += lo;
    words[(*n)++] = memcpy(buf + *used, val, lv);
    *used += lv;
    return true;
}

/* Command-line words for the custom mapping of one Mednafen port (1..) (16 words for the NES, then 4 more:
 * option, value, ...; a non-default pad type adds its own two first) into buf; 0 when the mapping is the
 * default or buf is too small. The NES's A and B come as a / rapid_a and b / rapid_b: Mednafen keeps what a
 * launch sets, so the turbo one gets the binding and the other "" (a turbo button must not also fire plain,
 * and a rapid_* of the last game must not stay). */
static inline int PadMap_MednafenWordsPort(const PadSys *sys, const PadSysMap *m, int port, char *buf, size_t cap, char **words, int max)
{
    size_t used = 0;
    int n = PadMap_MednafenTypeWords(sys, port, buf, cap, words, max);
    int total = sys->gameCount + (sys == &PADSYS_NES ? 2 : 0);
    if (!m->custom || max < (total + (sys->padType != NULL)) * 2 || port < 1 || (sys->padType && !n)) return 0;
    if (n) used = (size_t)(words[1] - buf) + strlen(words[1]) + 1;
    for (int j = 0; j < total; j++) {
        bool rapid = j >= sys->gameCount;
        int i = rapid ? (j == sys->gameCount ? NES_BTN_A : NES_BTN_B) : j, slot = PadMap_TurboSlot(sys, i);
        char opt[64], val[160];
        snprintf(opt, sizeof(opt), "-%s.input.port%d.%s.%s%s", sys->id, port, sys->padType ? sys->padType : "gamepad",
                 rapid ? "rapid_" : "", sys->names[i]);
        PadMap_MednafenValue(&m->b[i], m->joyId, val, sizeof(val));
        if (slot >= 0 && m->turbo[slot] != rapid) val[0] = '\0';
        if (!PadMap_AddWords(opt, val, buf, cap, &used, words, &n)) return 0;
    }
    return n;
}

/* The live hand-over of a running Mednafen game's map (gamelaunch.h LivePad_Write; the patched Mednafen reads
 * $NSO_PADMAP_LIVE): the launch's words as "setting value" lines (the option without its '-'; an empty value
 * unbinds). Its length, -1 when out does not fit. */
static inline int PadMap_LiveText(char *const *words, int n, char *out, size_t cap)
{
    size_t used = 0;
    if (!cap) return -1;
    out[0] = '\0';
    for (int i = 0; i + 1 < n; i += 2) {
        int w = snprintf(out + used, cap - used, "%s %s\n", words[i] + (words[i][0] == '-'), words[i + 1]);
        if (w < 0 || (size_t)w >= cap - used) return -1;
        used += (size_t)w;
    }
    return (int)used;
}

static inline int PadMap_MednafenWordsSys(const PadSys *sys, const PadSysMap *m, char *buf, size_t cap, char **words, int max)
{
    return PadMap_MednafenWordsPort(sys, m, 1, buf, cap, words, max);
}

/* The NES with no map to hand over (the default one): the default map's words, so a game before it with turbo
 * (rapid_* set, a plain a / b emptied) leaves nothing in Mednafen's config, which keeps what a launch sets. */
static inline int PadMap_MednafenDefaultWords(char *buf, size_t cap, char **words, int max)
{
    PadSysMap m;
    PadMap_Defaults(&PADSYS_NES, &m);
    m.custom = true;
    return PadMap_MednafenWordsSys(&PADSYS_NES, &m, buf, cap, words, max);
}

static inline int PadMap_MednafenWords(const NesPadMap *m, char *buf, size_t cap, char **words, int max)
{
    return PadMap_MednafenWordsSys(&PADSYS_NES, m, buf, cap, words, max);
}

/* ---- NESRecomp ports: config.ini [Keyboard.Player1] / [Gamepad.Player1] ---- */

static inline bool PadMap_IniIsSection(const char *line, size_t len, const char *name)
{
    size_t nl = strlen(name);
    if (len < nl + 2 || line[0] != '[') return false;
    for (size_t i = 0; i < nl; i++) if (tolower((unsigned char)line[1 + i]) != tolower((unsigned char)name[i])) return false;
    return line[1 + nl] == ']';
}

static inline bool PadMap_IniAdd(char *out, size_t n, size_t *used, const char *fmt, const char *a, const char *b)
{
    int w = snprintf(out + *used, n - *used, fmt, a, b);
    if (w < 0 || (size_t)w >= n - *used) return false;
    *used += (size_t)w;
    return true;
}

static inline const char *PadMap_IniValue(const PadSysMap *m, int sec, int btn, char *tmp, size_t n)
{
    if (sec == 0) {
        const PadKeyInfo *ki = PadMap_KeyInfo(m->b[btn].key);
        snprintf(tmp, n, "%s", ki ? ki->name : "none");
    } else {
        const PadBtnInfo *pi = PadMap_PadInfo(m->b[btn].pad);
        snprintf(tmp, n, "%s", pi ? pi->sdl : "none");
    }
    return tmp;
}

/* config.ini text with player 1's eight keyboard and gamepad bindings set from m; every
 * other line stays. A missing section or key is added. false if out is too small. */
static inline bool PadMap_IniMergeSys(const PadSys *sys, const char *const *SEC, int nsec, const char *in, const PadSysMap *m, char *out, size_t n)
{
    bool done[2][PAD_MAX_BTN] = { { false } }, seen[2] = { false, false };
    size_t used = 0;
    int sec = -1;
    const char *p = in ? in : "";
    char tmp[64];
    if (!n) return false;
    out[0] = '\0';
#define PADMAP_FLUSH(s) do { if ((s) >= 0) for (int i_ = 0; i_ < sys->gameCount; i_++) if (!done[s][i_]) { \
        done[s][i_] = true; \
        if (!PadMap_IniAdd(out, n, &used, "%s = %s\n", sys->names[i_], PadMap_IniValue(m, s, i_, tmp, sizeof(tmp)))) return false; } } while (0)
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        size_t tl = len;
        while (tl && (p[tl - 1] == '\r' || p[tl - 1] == ' ' || p[tl - 1] == '\t')) tl--;
        if (tl && p[0] == '[') {
            int ns = -1;
            PADMAP_FLUSH(sec);
            for (int s = 0; s < nsec; s++) if (PadMap_IniIsSection(p, tl, SEC[s])) { ns = s; seen[s] = true; }
            sec = ns;
        } else if (sec >= 0) {
            const char *eq = memchr(p, '=', len);
            if (eq) {
                const char *ks = p, *ke = eq;
                int hit = -1;
                while (ks < ke && (*ks == ' ' || *ks == '\t')) ks++;
                while (ke > ks && (ke[-1] == ' ' || ke[-1] == '\t')) ke--;
                for (int i = 0; i < sys->gameCount; i++) {
                    const char *nm = sys->names[i], *kc = ks;
                    while (*nm && kc < ke && tolower((unsigned char)*nm) == tolower((unsigned char)*kc)) { nm++; kc++; }
                    if (!*nm && kc == ke) hit = i;
                }
                if (hit >= 0) {
                    if (!done[sec][hit]) {
                        done[sec][hit] = true;
                        if (!PadMap_IniAdd(out, n, &used, "%s = %s\n", sys->names[hit], PadMap_IniValue(m, sec, hit, tmp, sizeof(tmp)))) return false;
                    }
                    p = nl ? nl + 1 : p + len;
                    continue;
                }
            }
        }
        {
            int w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
            if (w < 0 || (size_t)w >= n - used) return false;
            used += (size_t)w;
        }
        p = nl ? nl + 1 : p + len;
    }
    PADMAP_FLUSH(sec);
    for (int s = 0; s < nsec; s++) {
        if (seen[s]) continue;
        if (!PadMap_IniAdd(out, n, &used, "[%s]\n%s", SEC[s], "")) return false;
        PADMAP_FLUSH(s);
    }
#undef PADMAP_FLUSH
    return true;
}

static inline bool PadMap_IniMerge(const char *in, const NesPadMap *m, char *out, size_t n)
{
    static const char *const SEC[2] = { "Keyboard.Player1", "Gamepad.Player1" };
    return PadMap_IniMergeSys(&PADSYS_NES, SEC, 2, in, m, out, n);
}

/* ---- snesrecomp ports: keybinds.ini [player1] (SDL key names, no pad) ---- */

static inline bool PadMap_SnesKeybinds(const char *in, const PadSysMap *m, char *out, size_t n)
{
    static const char *const SEC[1] = { "player1" };
    return PadMap_IniMergeSys(&PADSYS_SNES, SEC, 1, in, m, out, n);
}

/* ---- zelda3 / sm: zelda3.ini, sm.ini ---- */

/* The port's name for a standard pad button (its GamepadMap list), "" for none. */
static inline const char *PadMap_ZeldaPadName(int pad)
{
    static const struct { const char *sdl, *z; } T[] = {
        { "dpup", "DpadUp" }, { "dpdown", "DpadDown" }, { "dpleft", "DpadLeft" }, { "dpright", "DpadRight" },
        { "a", "A" }, { "b", "B" }, { "x", "X" }, { "y", "Y" }, { "leftshoulder", "Lb" }, { "rightshoulder", "Rb" },
        { "lefttrigger+", "L2" }, { "righttrigger+", "R2" }, { "back", "Back" }, { "start", "Start" },
        { "leftstick", "L3" }, { "rightstick", "R3" },
    };
    const PadBtnInfo *pi = PadMap_PadInfo(pad);
    for (size_t i = 0; pi && i < sizeof(T) / sizeof(T[0]); i++) if (!strcmp(T[i].sdl, pi->sdl)) return T[i].z;
    return "";
}

static inline bool PadMap_HasWord(const char *p, const char *word)
{
    while (*word) { if (tolower((unsigned char)*p) != tolower((unsigned char)*word)) return false; p++; word++; }
    return true;
}

/* The line "Controls = Up, Down, Left, Right, Select, Start, A, B, X, Y, L, R" of one list
 * (keys when pad is false); a letter is written lower case as the port's own defaults are. */
static inline void PadMap_ZeldaList(const PadSysMap *m, bool pad, char *out, size_t n)
{
    static const int order[12] = { SNES_BTN_UP, SNES_BTN_DOWN, SNES_BTN_LEFT, SNES_BTN_RIGHT, SNES_BTN_SELECT,
                                   SNES_BTN_START, SNES_BTN_A, SNES_BTN_B, SNES_BTN_X, SNES_BTN_Y, SNES_BTN_L, SNES_BTN_R };
    size_t used = 0;
    out[0] = '\0';
    for (int i = 0; i < 12; i++) {
        const PadBind *b = &m->b[order[i]];
        char name[40] = "";
        int w;
        if (pad) snprintf(name, sizeof(name), "%s", PadMap_ZeldaPadName(b->pad));
        else {
            const PadKeyInfo *ki = PadMap_KeyInfo(b->key);
            if (ki) snprintf(name, sizeof(name), "%s", ki->name);
            if (name[0] >= 'A' && name[0] <= 'Z' && !name[1]) name[0] = (char)(name[0] - 'A' + 'a');
        }
        w = snprintf(out + used, used < n ? n - used : 0, "%s%s", i ? ", " : "", name);
        if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; return; }
        used += (size_t)w;
    }
}

/* zelda3.ini / sm.ini text with its [KeyMap] and [GamepadMap] "Controls =" lines set from m
 * (the commented examples stay); a missing line or section is added. false if out is too small. */
static inline bool PadMap_ZeldaMerge(const char *in, const PadSysMap *m, char *out, size_t n)
{
    static const char *const SEC[2] = { "KeyMap", "GamepadMap" };
    bool done[2] = { false, false }, seen[2] = { false, false };
    char list[2][256];
    size_t used = 0;
    int sec = -1;
    const char *p = in ? in : "";
    if (!n) return false;
    out[0] = '\0';
    PadMap_ZeldaList(m, false, list[0], sizeof(list[0]));
    PadMap_ZeldaList(m, true, list[1], sizeof(list[1]));
#define ZFLUSH(s) do { if ((s) >= 0 && !done[s]) { int w_ = snprintf(out + used, n - used, "Controls = %s\n", list[s]); \
        if (w_ < 0 || (size_t)w_ >= n - used) { return false; } \
        used += (size_t)w_; done[s] = true; } } while (0)
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        size_t tl = len;
        bool replaced = false;
        while (tl && (p[tl - 1] == '\r' || p[tl - 1] == ' ' || p[tl - 1] == '\t')) tl--;
        if (tl && p[0] == '[') {
            int ns = -1;
            ZFLUSH(sec);
            for (int s = 0; s < 2; s++) if (PadMap_IniIsSection(p, tl, SEC[s])) { ns = s; seen[s] = true; }
            sec = ns;
        } else if (sec >= 0 && !done[sec] && tl >= 8 && PadMap_HasWord(p, "Controls")) {
            const char *q = p + 8;
            while (q < p + len && (*q == ' ' || *q == '\t')) q++;
            if (q < p + len && *q == '=') {
                int w = snprintf(out + used, n - used, "Controls = %s\n", list[sec]);
                if (w < 0 || (size_t)w >= n - used) return false;
                used += (size_t)w;
                done[sec] = true;
                replaced = true;
            }
        }
        if (!replaced) {
            int w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
            if (w < 0 || (size_t)w >= n - used) return false;
            used += (size_t)w;
        }
        p = nl ? nl + 1 : p + len;
    }
    ZFLUSH(sec);
    for (int s = 0; s < 2; s++) {
        int w;
        if (seen[s]) continue;
        w = snprintf(out + used, n - used, "[%s]\nControls = %s\n", SEC[s], list[s]);
        if (w < 0 || (size_t)w >= n - used) return false;
        used += (size_t)w;
    }
#undef ZFLUSH
    return true;
}

#endif /* NSO_PADMAP_H */
