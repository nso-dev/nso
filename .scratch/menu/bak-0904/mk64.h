/* Shared pieces of the standalone Mario Kart 64 raylib program (C23). */
#pragma once
#include "raylib.h"
#include "ship/resource/archive/nsozip.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *name;
    uint64_t hash;
    uint64_t swapped;
} NameHash;

typedef struct {
    NsoZip *zip;
    NameHash *names;
    int name_count;
} Archive;

/* Reads one archive entry into a malloc'd buffer (nullptr when absent). */
unsigned char *archive_read(Archive *a, const char *name, size_t *size);
/* Archive path for an OTR resource hash (nullptr when unknown). */
const char *hash_name(Archive *a, uint64_t h);

static inline uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static inline uint16_t be16(const unsigned char *p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

/* OTR texture resource (RGBA16 / RGBA32) into a raylib texture. opaque forces alpha 255 (G_RM_OPA_SURF draws). */
Texture2D otr_load_texture(Archive *a, const char *name, bool opaque);
Image otr_load_image(Archive *a, const char *name, bool opaque); /* RGBA8 image, empty when absent */
Texture2D otr_texture_from_image(Image img);                      /* bilinear, clamped */

/* Controller, N64 style (button bits as in the game). Keys and pad follow NSO's N64 defaults:
 * arrows = stick, pad D-pad = D-pad, Enter / pad Start = Start, X = A, Z = B,
 * Left Shift = Z trigger, C = L, V = R, I K J L = C buttons. */
enum : uint16_t {
    BTN_A = 0x8000, BTN_B = 0x4000, BTN_Z = 0x2000, BTN_START = 0x1000,
    BTN_DU = 0x0800, BTN_DD = 0x0400, BTN_DL = 0x0200, BTN_DR = 0x0100,
    BTN_L = 0x0020, BTN_R = 0x0010, BTN_CU = 0x0008, BTN_CD = 0x0004, BTN_CL = 0x0002, BTN_CR = 0x0001,
};
typedef struct {
    uint16_t held;
    uint16_t pressed;       /* buttonPressed: new presses since the last game frame */
    uint16_t stick_pressed; /* stickPressed: the stick newly pushed past the threshold, as D-pad bits */
} Pad;
void pad_poll(void);        /* every rendered frame */
Pad pad_take(void);         /* once per game frame: the state, presses gathered since the last call */
void pad_inject(uint16_t pressed); /* tests: a press as if made this game frame */

/* Title screen (START_MENU), menu_items.c / menus.c. One tick is one 30 Hz game frame. */
bool title_load(Archive *a);
void title_unload(void);
void title_begin(void);                   /* setup_menus + load_menu_states for START_MENU */
void title_tick(Pad pad);                 /* one game frame of logic */
void title_draw(void);                    /* everything but the screen fade */
int title_fade_alpha(Color *color);       /* screen transition box (gTransitionType[4]), 0 when none */
bool title_done(void);                    /* the Start fade finished: the game moves on to MAIN_MENU */

/* Main menu (MAIN_MENU): player count, game mode, CC / time trials, OK, option, data. */
bool menu_load(Archive *a);
void menu_unload(void);
void menu_begin(void);                    /* setup_menus + load_menu_states for MAIN_MENU, coming from the title */
void menu_tick(Pad pad);                  /* main_menu_act + the menu items, one game frame */
void menu_draw(void);
int menu_fade_alpha(Color *color);
int menu_result(void);                    /* 0 while in the menu; else where the fade out leads (MENU_TO_*) */
enum { MENU_STAY, MENU_TO_TITLE, MENU_TO_PLAYER_SELECT, MENU_TO_OPTIONS, MENU_TO_DATA };

/* Sound: the game's own audio driver (built from the user's SpaghettiKart checkout) reading sequences, banks and
 * VADPCM samples from mk64.o2r, out through a raylib AudioStream (mk64audio.c, mk64sound.c). */
bool game_audio_init(Archive *a);
void game_audio_shutdown(void);
void game_audio_update(void);                  /* call every rendered frame: keeps the stream fed */
void game_audio_tick(void);                    /* one 30 Hz game frame (the sound effect queue) */
void game_audio_reset(void);                   /* func_800CA008(0, 0): sound reset, sound player restarted */
void game_audio_dump_to(const char *path);     /* before game_audio_init: also write everything to a WAV file */
void game_audio_play_sfx(uint32_t sound_id);   /* play_sound2 */
void game_audio_play_sequence(int seq_id);     /* play_sequence */
void game_audio_fade_out_sequence(int frames); /* func_800CA330 */
void game_audio_fade_out_all(int frames);      /* func_800CA388 */
