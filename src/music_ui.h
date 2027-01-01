/* music_ui.h - live native game music player with 32-band FFT visualizer (raylib only).
 * Plays each installed game's own music live by loading its native recompiled .so module
 * headless (dlopen + nsomod_get_api), booting its sound driver, injecting the track trigger
 * into RAM (NES: cyc_cpu_ram) or SPC700 ports (SNES: apu_writePortNow), and streaming
 * audio_pull() to a raylib AudioStream. Organized by System -> Game -> Track.
 * Also supports optional audio files in music/ when present.
 * Part of main.c's single translation unit. */
#ifndef NSO_MUSIC_UI_H
#define NSO_MUSIC_UI_H

#include <dlfcn.h>
#include "audio_queue.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MUSIC_MAX_FILES 256
#define MUSIC_MAX_GAMES 128
#define MUSIC_MAX_TRACKS 32
#define MUSIC_FFT 1024
#define MUSIC_BANDS 32
#define MUSIC_SAMPLE_RATE 48000
#define MUSIC_STREAM_CHUNK 1024

typedef enum {
    MUS_TRIG_NES_RAM = 0,
    MUS_TRIG_SNES_SPC,
    MUS_TRIG_SNES_RAM,
    MUS_TRIG_NES_CALL
} MusicTrigKind;

/* Register layout used by the NES runtime's native routine calls. */
typedef struct { uint8_t a, x, y, s, p; uint16_t pc; } MusicNesRegs;

typedef struct {
    const char *name;
    uint32_t addr;
    uint8_t val;
} MusicTrackDef;

typedef struct {
    const char *sysId;       /* "nes" or "snes" */
    const char *sysName;     /* "NES" or "SNES" */
    const char *dir;         /* e.g. "systems/nes/games/smb" */
    const char *binary;      /* e.g. "libsmbrmod.so" */
    const char *title;
    MusicTrigKind kind;
    int bootFrames;
    bool pressStart;
    const MusicTrackDef *tracks;
    int trackCount;
} MusicGameDef;

/* Verified live native music tracks (no SFX, no silent/empty IDs). */
static const MusicTrackDef musTracksSmb[] = {
    { "Overworld",    0x00FB, 0x01 },
    { "Underwater",   0x00FB, 0x02 },
    { "Underground",  0x00FB, 0x04 },
    { "Castle",       0x00FB, 0x08 },
    { "Cloud / Bonus",0x00FB, 0x10 },
    { "Pipe / Intro", 0x00FB, 0x20 },
    { "Starman",      0x00FB, 0x40 },
};

static const MusicTrackDef musTracksExcitebike[] = {
    { "Track 1", 0x00FB, 0x01 }, { "Track 2", 0x00FB, 0x02 },
    { "Track 3", 0x00FB, 0x04 }, { "Track 4", 0x00FB, 0x08 },
    { "Track 5", 0x00FB, 0x10 }, { "Track 6", 0x00FB, 0x20 },
    { "Track 7", 0x00FB, 0x40 }, { "Track 8", 0x00FB, 0x80 },
};

static const MusicTrackDef musTracksDuckhunt[] = {
    { "Track 1", 0x00F1, 0x01 }, { "Track 2", 0x00F1, 0x02 },
    { "Track 3", 0x00F1, 0x04 }, { "Track 4", 0x00F1, 0x08 },
    { "Track 5", 0x00F1, 0x10 },
};

static const MusicTrackDef musTracksTopGun[] = {
    { "Track 1", 0x0141, 0x01 }, { "Track 2", 0x0141, 0x02 },
    { "Track 3", 0x0141, 0x03 }, { "Track 4", 0x0141, 0x04 },
    { "Track 5", 0x0141, 0x05 }, { "Track 6", 0x0141, 0x06 },
    { "Track 7", 0x0141, 0x07 }, { "Track 8", 0x0141, 0x08 },
};

static const MusicTrackDef musTracksNinjaGaiden2[] = {
    { "Track 1", 0x0700, 0x04 }, { "Track 2", 0x0700, 0x05 },
    { "Track 3", 0x0700, 0x06 }, { "Track 4", 0x0700, 0x07 },
    { "Track 5", 0x0700, 0x08 }, { "Track 6", 0x0700, 0x09 },
    { "Track 7", 0x0700, 0x0A }, { "Track 8", 0x0700, 0x0B },
    { "Track 9", 0x0700, 0x0C },
};

static const MusicTrackDef musTracksNinjaGaiden3[] = {
    { "Track 1",  0x0700, 0x01 }, { "Track 2",  0x0700, 0x02 },
    { "Track 3",  0x0700, 0x04 }, { "Track 4",  0x0700, 0x05 },
    { "Track 5",  0x0700, 0x06 }, { "Track 6",  0x0700, 0x08 },
    { "Track 7",  0x0700, 0x09 }, { "Track 8",  0x0700, 0x0A },
    { "Track 9",  0x0700, 0x0B }, { "Track 10", 0x0700, 0x0E },
    { "Track 11", 0x0700, 0x10 },
};

static const MusicTrackDef musTracksDrMario[] = {
    { "Track 1", 0x06F5, 0x01 }, { "Track 2", 0x06F5, 0x02 },
    { "Track 3", 0x06F5, 0x03 }, { "Track 4", 0x06F5, 0x04 },
};

static const MusicTrackDef musTracksTigerHeli[] = {
    { "Track 1", 0x076A, 0x04 }, { "Track 2", 0x076A, 0x06 },
    { "Track 3", 0x076A, 0x07 }, { "Track 4", 0x076A, 0x08 },
};

/* Verified SNES native SPC700 music tracks */
static const MusicTrackDef musTracksSnesFinalFight[] = {
    { "Track 1",  0, 0x01 }, { "Track 2",  0, 0x02 }, { "Track 3",  0, 0x03 },
    { "Track 4",  0, 0x04 }, { "Track 5",  0, 0x05 }, { "Track 6",  0, 0x06 },
    { "Track 7",  0, 0x07 }, { "Track 8",  0, 0x08 }, { "Track 9",  0, 0x09 },
    { "Track 10", 0, 0x0B }, { "Track 11", 0, 0x0C }, { "Track 12", 0, 0x0D },
    { "Track 13", 0, 0x0E }, { "Track 14", 0, 0x0F }, { "Track 15", 0, 0x10 },
    { "Track 16", 0, 0x11 }, { "Track 17", 0, 0x12 }, { "Track 18", 0, 0x13 },
};

static const MusicTrackDef musTracksSnesSgg[] = {
    { "Track 1",  0, 0x01 }, { "Track 2",  0, 0x02 }, { "Track 3",  0, 0x03 },
    { "Track 4",  0, 0x04 }, { "Track 5",  0, 0x05 }, { "Track 6",  0, 0x06 },
    { "Track 7",  0, 0x07 }, { "Track 8",  0, 0x08 }, { "Track 9",  0, 0x09 },
    { "Track 10", 0, 0x0A }, { "Track 11", 0, 0x0B }, { "Track 12", 0, 0x0C },
    { "Track 13", 0, 0x0D }, { "Track 14", 0, 0x0E }, { "Track 15", 0, 0x10 },
    { "Track 16", 0, 0x11 }, { "Track 17", 0, 0x12 }, { "Track 18", 0, 0x13 },
    { "Track 19", 0, 0x14 }, { "Track 20", 0, 0x15 }, { "Track 21", 0, 0x16 },
};

static const MusicTrackDef musTracksSnesAxelay[] = {
    { "Track 1", 0, 0x04 }, { "Track 2", 0, 0x11 }, { "Track 3", 0, 0x15 },
};

static const MusicTrackDef musTracksSnesSf2[] = {
    { "Track 1", 0, 0x0C }, { "Track 2", 0, 0x10 }, { "Track 3", 0, 0x14 },
};

static const MusicTrackDef musTracksSnesContra3[] = {
    { "Track 1", 0, 0x18 },
};

/* added nes/smb2 */
static const MusicTrackDef musTracks_nes_smb2[] = {
    { "Overworld", 0x0600, 0x01 },
    { "Character Select", 0x0600, 0x02 },
    { "Inside", 0x0600, 0x04 },
    { "Boss", 0x0600, 0x08 },
    { "Invincibility", 0x0600, 0x10 },
    { "Subspace", 0x0600, 0x20 },
    { "Wart", 0x0600, 0x40 },
    { "Title Screen", 0x0600, 0x80 },
    { "Warp Fanfare", 0x0603, 0x01 },
    { "Boss Clear", 0x0603, 0x02 },
    { "Celebration", 0x0603, 0x04 },
    { "Death", 0x0603, 0x08 },
    { "Game Over", 0x0603, 0x10 },
    { "Bonus Fanfare", 0x0603, 0x20 },
};
/* end nes/smb2 */

/* added nes/smb3 */
static const MusicTrackDef musTracks_nes_smb3[] = {
    { "World 1 Map", 0x04F5, 0x01 },
    { "World 2 Map", 0x04F5, 0x02 },
    { "World 3 Map", 0x04F5, 0x03 },
    { "World 4 Map", 0x04F5, 0x04 },
    { "World 5 Map", 0x04F5, 0x05 },
    { "World 6 Map", 0x04F5, 0x06 },
    { "World 7 Map", 0x04F5, 0x07 },
    { "World 8 Map", 0x04F5, 0x08 },
    { "Sky / Warp Zone", 0x04F5, 0x09 },
    { "Invincibility", 0x04F5, 0x0A },
    { "Warp Whistle", 0x04F5, 0x0B },
    { "Music Box", 0x04F5, 0x0C },
    { "King's Room", 0x04F5, 0x0D },
    { "Bonus Game", 0x04F5, 0x0E },
    { "Ending", 0x04F5, 0x0F },
    { "Overworld 1", 0x04F5, 0x10 },
    { "Underground", 0x04F5, 0x20 },
    { "Underwater", 0x04F5, 0x30 },
    { "Fortress", 0x04F5, 0x40 },
    { "Boss", 0x04F5, 0x50 },
    { "Airship", 0x04F5, 0x60 },
    { "Hammer Bros. Battle", 0x04F5, 0x70 },
    { "Toad House", 0x04F5, 0x80 },
    { "Overworld 2", 0x04F5, 0x90 },
    { "Bowser", 0x04F5, 0xB0 },
    { "World 8 Letter", 0x04F5, 0xC0 },
};
/* end nes/smb3 */

/* added nes/chipndale */
static const MusicTrackDef musTracks_nes_chipndale[] = {
    { "Track 1", 0xF379, 0x07 },
    { "Track 2", 0xF379, 0x0B },
};
/* end nes/chipndale */

/* added nes/ducktales2 */
static const MusicTrackDef musTracks_nes_ducktales2[] = {
    { "Title Theme", 0xD3CF, 0x01 },
    { "World Map / Stage Select", 0xD3CF, 0x02 },
    { "Niagara Falls", 0xD3CF, 0x03 },
    { "Bermuda Triangle", 0xD3CF, 0x04 },
    { "Mu (Lost Continent)", 0xD3CF, 0x05 },
    { "Egypt", 0xD3CF, 0x06 },
    { "Scotland", 0xD3CF, 0x07 },
    { "Boss Battle", 0xD3CF, 0x08 },
    { "Stage Clear", 0xD3CF, 0x09 },
    { "Final Boss: D-1000", 0xD3CF, 0x0A },
    { "Escape from Ship", 0xD3CF, 0x0B },
    { "Shop / Bonus", 0xD3CF, 0x0C },
    { "Secret Map / Cutscene", 0xD3CF, 0x0D },
    { "Invincibility", 0xD3CF, 0x0E },
    { "Ending", 0xD3CF, 0x0F },
    { "Staff Roll / Credits", 0xD3CF, 0x11 },
    { "Game Over", 0xD3CF, 0x12 },
    { "Player Miss", 0xD3CF, 0x13 },
    { "Treasure Found", 0xD3CF, 0x14 },
};
/* end nes/ducktales2 */

/* added nes/ducktales */
static const MusicTrackDef musTracks_nes_ducktales[] = {
    { "Track 1", 0xF754, 0x00 },
    { "Track 2", 0xF754, 0x01 },
    { "Track 3", 0xF754, 0x03 },
    { "Track 4", 0xF754, 0x05 },
    { "Track 5", 0xF754, 0x06 },
    { "Track 6", 0xF754, 0x07 },
    { "Track 7", 0xF754, 0x08 },
};
/* end nes/ducktales */

/* added nes/megaman3 */
static const MusicTrackDef musTracks_nes_megaman3[] = {
    { "Track 1", 0xF89A, 0x01 },
    { "Track 2", 0xF89A, 0x02 },
    { "Track 3", 0xF89A, 0x04 },
    { "Track 4", 0xF89A, 0x05 },
    { "Track 5", 0xF89A, 0x06 },
    { "Track 6", 0xF89A, 0x07 },
    { "Track 7", 0xF89A, 0x09 },
    { "Track 8", 0xF89A, 0x0A },
    { "Track 9", 0xF89A, 0x0B },
    { "Track 10", 0xF89A, 0x0C },
    { "Track 11", 0xF89A, 0x0D },
    { "Track 12", 0xF89A, 0x0F },
    { "Track 13", 0xF89A, 0x10 },
};
/* end nes/megaman3 */

/* added nes/megaman4 */
static const MusicTrackDef musTracks_nes_megaman4[] = {
    { "Bright Man", 0xF6BE, 0x00 },
    { "Toad Man", 0xF6BE, 0x01 },
    { "Ring Man", 0xF6BE, 0x02 },
    { "Drill Man", 0xF6BE, 0x03 },
    { "Pharaoh Man", 0xF6BE, 0x04 },
    { "Dive Man", 0xF6BE, 0x05 },
    { "Skull Man", 0xF6BE, 0x06 },
    { "Dust Man", 0xF6BE, 0x07 },
    { "Dr. Cossack Stage 1 & 2", 0xF6BE, 0x08 },
    { "Dr. Wily Stage 1 & 2", 0xF6BE, 0x09 },
    { "Intro Story", 0xF6BE, 0x0A },
    { "Ending (Train)", 0xF6BE, 0x0B },
    { "Stage Clear", 0xF6BE, 0x0C },
    { "Password", 0xF6BE, 0x0D },
    { "Game Over", 0xF6BE, 0x0E },
    { "Boss Intro", 0xF6BE, 0x0F },
    { "Stage Select", 0xF6BE, 0x10 },
    { "Boss Battle", 0xF6BE, 0x11 },
    { "Title", 0xF6BE, 0x12 },
    { "Ending Credits", 0xF6BE, 0x13 },
    { "Get a Weapon", 0xF6BE, 0x14 },
    { "Dr. Cossack Stage 3 & 4", 0xF6BE, 0x15 },
    { "Dr. Wily Stage 3 & 4", 0xF6BE, 0x16 },
    { "Special Item Get", 0xF6BE, 0x3A },
    { "Dr. Wily Fortress Intro", 0xF6BE, 0x3B },
    { "Dr. Cossack Fortress Intro", 0xF6BE, 0x3C },
    { "Intro Story (Train)", 0xF6BE, 0x43 },
    { "Final Boss (Dr. Wily)", 0xF6BE, 0x45 },
    { "Dr. Wily Defeated", 0xF6BE, 0x46 },
};
/* end nes/megaman4 */

/* added nes/megaman5 */
static const MusicTrackDef musTracks_nes_megaman5[] = {
    { "Track 1", 0xEC5D, 0x01 },
    { "Track 2", 0xEC5D, 0x02 },
    { "Track 3", 0xEC5D, 0x03 },
    { "Track 4", 0xEC5D, 0x04 },
    { "Track 5", 0xEC5D, 0x05 },
    { "Track 6", 0xEC5D, 0x06 },
    { "Track 7", 0xEC5D, 0x07 },
    { "Track 8", 0xEC5D, 0x08 },
    { "Track 9", 0xEC5D, 0x09 },
    { "Track 10", 0xEC5D, 0x0A },
    { "Track 11", 0xEC5D, 0x0B },
    { "Track 12", 0xEC5D, 0x0C },
};
/* end nes/megaman5 */

/* added nes/megaman6 */
static const MusicTrackDef musTracks_nes_megaman6[] = {
    { "Track 1", 0xC8B2, 0x01 },
    { "Track 2", 0xC8B2, 0x02 },
    { "Track 3", 0xC8B2, 0x03 },
    { "Track 4", 0xC8B2, 0x04 },
    { "Track 5", 0xC8B2, 0x05 },
    { "Track 6", 0xC8B2, 0x06 },
    { "Track 7", 0xC8B2, 0x07 },
    { "Track 8", 0xC8B2, 0x08 },
    { "Track 9", 0xC8B2, 0x09 },
    { "Track 10", 0xC8B2, 0x0A },
    { "Track 11", 0xC8B2, 0x0B },
    { "Track 12", 0xC8B2, 0x0C },
    { "Track 13", 0xC8B2, 0x0D },
    { "Track 14", 0xC8B2, 0x0E },
    { "Track 15", 0xC8B2, 0x0F },
    { "Track 16", 0xC8B2, 0x10 },
    { "Track 17", 0xC8B2, 0x11 },
};
/* end nes/megaman6 */

/* added nes/megaman */
static const MusicTrackDef musTracks_nes_megaman[] = {
    { "Track 1", 0xC477, 0x00 },
    { "Track 2", 0xC477, 0x01 },
    { "Track 3", 0xC477, 0x02 },
    { "Track 4", 0xC477, 0x03 },
    { "Track 5", 0xC477, 0x08 },
    { "Track 6", 0xC477, 0x0A },
    { "Track 7", 0xC477, 0x0E },
};
/* end nes/megaman */

/* added nes/megaman2 */
static const MusicTrackDef musTracks_nes_megaman2[] = {
    { "Track 1", 0xC051, 0x01 },
    { "Track 2", 0xC051, 0x02 },
    { "Track 3", 0xC051, 0x03 },
    { "Track 4", 0xC051, 0x04 },
    { "Track 5", 0xC051, 0x07 },
    { "Track 6", 0xC051, 0x08 },
    { "Track 7", 0xC051, 0x09 },
    { "Track 8", 0xC051, 0x0B },
    { "Track 9", 0xC051, 0x0C },
    { "Track 10", 0xC051, 0x0D },
    { "Track 11", 0xC051, 0x0F },
    { "Track 12", 0xC051, 0x10 },
    { "Track 13", 0xC051, 0x12 },
    { "Track 14", 0xC051, 0x14 },
    { "Track 15", 0xC051, 0x15 },
    { "Track 16", 0xC051, 0x17 },
};
/* end nes/megaman2 */

/* added nes/ghosts_n_goblins */
static const MusicTrackDef musTracks_nes_ghosts_n_goblins[] = {
    { "Stage 1 & 2: Graveyard", 0xED51, 0x01 },
    { "Stage 3 & 4: Cavern", 0xED51, 0x02 },
    { "Stage 5 & 6: Demon Castle", 0xED51, 0x03 },
    { "Stage 7: Astaroth's Lair", 0xED51, 0x04 },
    { "1st Loop Illusion", 0xED51, 0x05 },
    { "Title / Intro", 0xED51, 0x06 },
    { "Stage Start Map", 0xED51, 0x07 },
    { "Stage Clear", 0xED51, 0x08 },
    { "Ending / Congraturation", 0xED51, 0x09 },
    { "Player Miss", 0xED51, 0x0A },
    { "Boss Battle", 0xED51, 0x0B },
    { "Game Over", 0xED51, 0x0C },
    { "Hurry Up / Warning", 0xED51, 0x0D },
};
/* end nes/ghosts_n_goblins */

/* added nes/gunsmoke */
static const MusicTrackDef musTracks_nes_gunsmoke[] = {
    { "Title Theme", 0xC36A, 0x00 },
    { "Stage Clear", 0xC36A, 0x01 },
    { "Game Over", 0xC36A, 0x02 },
    { "Player Miss", 0xC36A, 0x03 },
    { "Stage 1: Hicksville", 0xC36A, 0x04 },
    { "Stage 2: Boulders", 0xC36A, 0x05 },
    { "Stage 3: Comanche Village", 0xC36A, 0x06 },
    { "Stage 4: Death Mountain", 0xC36A, 0x07 },
    { "Stage 5: Cheyenne River", 0xC36A, 0x08 },
    { "Stage 6: Fort Wingate", 0xC36A, 0x09 },
    { "Boss Battle 1", 0xC36A, 0x0A },
    { "Boss Battle 2", 0xC36A, 0x0B },
    { "Boss Battle 3", 0xC36A, 0x0C },
    { "Boss Battle 4", 0xC36A, 0x0D },
    { "Boss Battle 5", 0xC36A, 0x0E },
    { "Final Boss: Wingate", 0xC36A, 0x0F },
    { "Ending", 0xC36A, 0x11 },
    { "Name Entry / Credits", 0xC36A, 0x12 },
};
/* end nes/gunsmoke */

/* added nes/zelda */
static const MusicTrackDef musTracks_nes_zelda[] = {
    { "Overworld", 0x0600, 0x01 },
    { "Boss Defeated", 0x0600, 0x02 },
    { "Triforce", 0x0600, 0x04 },
    { "Quest Complete", 0x0600, 0x06 },
    { "Pick Up Item", 0x0600, 0x08 },
    { "Credits", 0x0600, 0x10 },
    { "Final Dungeon", 0x0600, 0x20 },
    { "Dungeon", 0x0600, 0x40 },
    { "Title", 0x0600, 0x80 },
};
/* end nes/zelda */

/* added nes/doubledragon */
static const MusicTrackDef musTracks_nes_doubledragon[] = {
    { "Track 1", 0xFBE1, 0x20 },
    { "Track 2", 0xFBE1, 0x23 },
    { "Track 3", 0xFBE1, 0x24 },
    { "Track 4", 0xFBE1, 0x26 },
    { "Track 5", 0xFBE1, 0x27 },
    { "Track 6", 0xFBE1, 0x29 },
    { "Track 7", 0xFBE1, 0x2A },
    { "Track 8", 0xFBE1, 0x2B },
};
/* end nes/doubledragon */

/* added nes/doubledragon2 */
static const MusicTrackDef musTracks_nes_doubledragon2[] = {
    { "Menu", 0xFC20, 0x01 },
    { "Mission 2", 0xFC20, 0x02 },
    { "Mission 1", 0xFC20, 0x03 },
    { "Mission 5", 0xFC20, 0x04 },
    { "Mission 7", 0xFC20, 0x06 },
    { "Mission 6", 0xFC20, 0x07 },
    { "Boss Normal", 0xFC20, 0x08 },
    { "Boss Tractor", 0xFC20, 0x09 },
    { "Mission Complete", 0xFC20, 0x0A },
    { "Mission 9", 0xFC20, 0x0C },
    { "Mission Info", 0xFC20, 0x0E },
    { "Mission 3", 0xFC20, 0x0F },
    { "Mission 4", 0xFC20, 0x10 },
    { "Boss Final", 0xFC20, 0x11 },
    { "Game Over", 0xFC20, 0x12 },
};
/* end nes/doubledragon2 */

/* added nes/doubledragon3 */
static const MusicTrackDef musTracks_nes_doubledragon3[] = {
    { "Title Theme", 0xFC3F, 0x01 },
    { "Mission 1: USA Street", 0xFC3F, 0x02 },
    { "Mission 1 Boss", 0xFC3F, 0x03 },
    { "Cutscene 1", 0xFC3F, 0x04 },
    { "Mission 2 Boss: Chin", 0xFC3F, 0x05 },
    { "Mission 3: Japan", 0xFC3F, 0x06 },
    { "Mission 2: China", 0xFC3F, 0x07 },
    { "Cutscene 2", 0xFC3F, 0x08 },
    { "Mission 4: Italy", 0xFC3F, 0x09 },
    { "Boss Battle", 0xFC3F, 0x0A },
    { "Mission 5: Egypt Pyramid", 0xFC3F, 0x0B },
    { "Mission 5: Egypt", 0xFC3F, 0x0C },
    { "Mission 5: Egypt Crypt", 0xFC3F, 0x0D },
    { "Final Boss Approach", 0xFC3F, 0x0E },
    { "Cutscene 3", 0xFC3F, 0x0F },
    { "Final Boss: Cleopatra", 0xFC3F, 0x10 },
    { "Mission 1: USA Dojo", 0xFC3F, 0x11 },
    { "Stage Clear", 0xFC3F, 0x12 },
    { "Ending / Staff Roll", 0xFC3F, 0x13 },
    { "Game Over", 0xFC3F, 0x14 },
    { "Continue", 0xFC3F, 0x15 },
};
/* end nes/doubledragon3 */

/* added nes/superc */
static const MusicTrackDef musTracks_nes_superc[] = {
    { "Track 1", 0xFDDE, 0x28 },
    { "Track 2", 0xFDDE, 0x2F },
};
/* end nes/superc */

/* added nes/metroid */
static const MusicTrackDef musTracks_nes_metroid[] = {
    { "Intro", 0x0684, 0x10 },
    { "Power Up", 0x0684, 0x40 },
};
/* end nes/metroid */

/* added nes/alpha */
static const MusicTrackDef musTracks_nes_alpha[] = {
    { "Track 1", 0xB9B0, 0x01 },
    { "Track 2", 0xB9B0, 0x02 },
    { "Track 3", 0xB9B0, 0x03 },
    { "Track 4", 0xB9B0, 0x05 },
    { "Track 5", 0xB9B0, 0x06 },
    { "Track 6", 0xB9B0, 0x07 },
};
/* end nes/alpha */

/* added nes/abadox */
static const MusicTrackDef musTracks_nes_abadox[] = {
    { "Track 1", 0x0772, 0x05 },
    { "Track 2", 0x0772, 0x08 },
    { "Track 3", 0x0772, 0x0D },
    { "Track 4", 0x0772, 0x0F },
    { "Track 5", 0x0772, 0x11 },
    { "Track 6", 0x0772, 0x12 },
    { "Track 7", 0x0772, 0x13 },
    { "Track 8", 0x0772, 0x17 },
    { "Track 9", 0x0772, 0x18 },
    { "Track 10", 0x0772, 0x19 },
    { "Track 11", 0x0772, 0x1A },
    { "Track 12", 0x0772, 0x1C },
    { "Track 13", 0x0772, 0x1E },
    { "Track 14", 0x0772, 0x1F },
    { "Track 15", 0x0772, 0x23 },
    { "Track 16", 0x0772, 0x27 },
    { "Track 17", 0x0772, 0x2B },
    { "Track 18", 0x0772, 0x2F },
    { "Track 19", 0x0772, 0x33 },
    { "Track 20", 0x0772, 0x37 },
};
/* end nes/abadox */

/* added nes/castlevania */
static const MusicTrackDef musTracks_nes_castlevania[] = {
    { "Track 1", 0xC187, 0x27 },
    { "Track 2", 0xC187, 0x48 },
};
/* end nes/castlevania */

/* added nes/castlevania2 */
static const MusicTrackDef musTracks_nes_castlevania2[] = {
    { "Track 1", 0xC118, 0x21 },
    { "Track 2", 0xC118, 0x2B },
    { "Track 3", 0xC118, 0x34 },
    { "Track 4", 0xC118, 0x55 },
};
/* end nes/castlevania2 */

/* added nes/contra */
static const MusicTrackDef musTracks_nes_contra[] = {
    { "Track 1", 0xC16B, 0x26 },
};
/* end nes/contra */

/* added nes/gimmick */
static const MusicTrackDef musTracks_nes_gimmick[] = {
    { "Track 1", 0xF2A3, 0x0D },
    { "Track 2", 0xF2A3, 0x0F },
    { "Track 3", 0xF2A3, 0x10 },
    { "Track 4", 0xF2A3, 0x12 },
    { "Track 5", 0xF2A3, 0x14 },
    { "Track 6", 0xF2A3, 0x15 },
    { "Track 7", 0xF2A3, 0x17 },
    { "Track 8", 0xF2A3, 0x19 },
    { "Track 9", 0xF2A3, 0x1C },
    { "Track 10", 0xF2A3, 0x1E },
    { "Track 11", 0xF2A3, 0x1F },
    { "Track 12", 0xF2A3, 0x2A },
    { "Track 13", 0xF2A3, 0x2C },
    { "Track 14", 0xF2A3, 0x2F },
    { "Track 15", 0xF2A3, 0x3D },
    { "Track 16", 0xF2A3, 0x45 },
    { "Track 17", 0xF2A3, 0x68 },
};
/* end nes/gimmick */

/* added nes/gradius */
static const MusicTrackDef musTracks_nes_gradius[] = {
    { "Track 1", 0xEC1E, 0xAF },
    { "Track 2", 0xEC1E, 0xF7 },
};
/* end nes/gradius */

/* added nes/ninjagaiden */
static const MusicTrackDef musTracks_nes_ninjagaiden[] = {
    { "Track 1", 0x0600, 0x1C },
    { "Track 2", 0x0600, 0x23 },
};
/* end nes/ninjagaiden */

/* added nes/tetris */
static const MusicTrackDef musTracks_nes_tetris[] = {
    { "Track 1", 0xCFB1, 0x0A },
};
/* end nes/tetris */

/* added nes/tmnt2 */
static const MusicTrackDef musTracks_nes_tmnt2[] = {
    { "Track 1", 0xDB52, 0x60 },
    { "Track 2", 0xDB52, 0x68 },
    { "Track 3", 0xDB52, 0x6A },
    { "Track 4", 0xDB52, 0x70 },
    { "Track 5", 0xDB52, 0x76 },
};
/* end nes/tmnt2 */

/* added snes/pilotwings */
static const MusicTrackDef musTracks_snes_pilotwings[] = {
    { "Track 1", 0x0000, 0x01 },
    { "Track 2", 0x0000, 0x02 },
    { "Track 3", 0x0000, 0x03 },
    { "Track 4", 0x0000, 0x04 },
    { "Track 5", 0x0000, 0x05 },
    { "Track 6", 0x0000, 0x06 },
    { "Track 7", 0x0000, 0x07 },
    { "Track 8", 0x0000, 0x08 },
    { "Track 9", 0x0000, 0x09 },
    { "Track 10", 0x0000, 0x0A },
    { "Track 11", 0x0000, 0x0B },
    { "Track 12", 0x0000, 0x0D },
    { "Track 13", 0x0000, 0x0E },
    { "Track 14", 0x0000, 0x0F },
    { "Track 15", 0x0000, 0x10 },
    { "Track 16", 0x0000, 0x12 },
    { "Track 17", 0x0000, 0x13 },
    { "Track 18", 0x0000, 0x14 },
    { "Track 19", 0x0000, 0x15 },
    { "Track 20", 0x0000, 0x17 },
    { "Track 21", 0x0000, 0x20 },
};
/* end snes/pilotwings */

/* added snes/starfox */
static const MusicTrackDef musTracks_snes_starfox[] = {
    { "Track 1", 0x0000, 0x01 },
    { "Track 2", 0x0000, 0x02 },
    { "Track 3", 0x0000, 0x07 },
    { "Track 4", 0x0000, 0x0B },
    { "Track 5", 0x0000, 0x0D },
    { "Track 6", 0x0000, 0x0F },
    { "Track 7", 0x0000, 0x11 },
    { "Track 8", 0x0000, 0x13 },
    { "Track 9", 0x0000, 0x14 },
};
/* end snes/starfox */

/* added snes/starfox2 */
static const MusicTrackDef musTracks_snes_starfox2[] = {
    { "Track 1", 0x0000, 0x02 },
    { "Track 2", 0x0000, 0x03 },
    { "Track 3", 0x0000, 0x04 },
    { "Track 4", 0x0000, 0x05 },
    { "Track 5", 0x0000, 0x06 },
    { "Track 6", 0x0000, 0x07 },
    { "Track 7", 0x0000, 0x0B },
    { "Track 8", 0x0000, 0x0C },
    { "Track 9", 0x0000, 0x0D },
    { "Track 10", 0x0000, 0x10 },
};
/* end snes/starfox2 */

/* added snes/gegegenokitarou */
static const MusicTrackDef musTracks_snes_gegegenokitarou[] = {
    { "Track 1", 0x0000, 0x02 },
};
/* end snes/gegegenokitarou */

/* added snes/rocknrollracing */
static const MusicTrackDef musTracks_snes_rocknrollracing[] = {
    { "Track 1", 0x0000, 0x01 },
};
/* end snes/rocknrollracing */

/* added snes/yuyu */
static const MusicTrackDef musTracks_snes_yuyu[] = {
    { "Track 1", 0x0001, 0x15 },
    { "Track 2", 0x0001, 0x16 },
    { "Track 3", 0x0001, 0x17 },
};
/* end snes/yuyu */

/* added nes/btdd */
static const MusicTrackDef musTracks_nes_btdd[] = {
    { "Stage 2: Blag Alley", 0x8378, 0x01 },
    { "Stage 1: Tail of the Rat Ship", 0x8378, 0x04 },
    { "Stage 4: Armageddon II", 0x8378, 0x06 },
    { "Title Theme", 0x8378, 0x07 },
    { "Character Select", 0x8378, 0x0A },
    { "Character Select (Fast)", 0x8378, 0x0B },
    { "Stage 3: Ropes 'n' Roper", 0x8378, 0x0C },
    { "Title Theme (Alt)", 0x8378, 0x0D },
    { "Cutscene / Intro", 0x8378, 0x0E },
    { "Stage Clear Fanfare", 0x8378, 0x0F },
    { "Stage 5: Missile Mayhem", 0x8378, 0x10 },
    { "Level Start Jingle", 0x8378, 0x11 },
    { "Boss Battle", 0x8378, 0x12 },
    { "Stage 7: Shadow Boss", 0x8378, 0x13 },
    { "Game Over", 0x8378, 0x14 },
    { "Stage 6: Dark Queen's Ship", 0x8378, 0x15 },
    { "Ending / Victory", 0x8378, 0x16 },
    { "Stage 3 Boss", 0x8378, 0x17 },
};
/* end nes/btdd */

/* added nes/dkclassics */
static const MusicTrackDef musTracks_nes_dkclassics[] = {
    { "Track 1", 0x0002, 0x01 },
};
/* end nes/dkclassics */

/* added nes/magiccarpet */
static const MusicTrackDef musTracks_nes_magiccarpet[] = {
    { "Track 1", 0x0200, 0x01 },
};
/* end nes/magiccarpet */

/* added nes/pacman */
static const MusicTrackDef musTracks_nes_pacman[] = {
    { "Opening Jingle",          0x0600, 0x01 },
    { "Opening Jingle (Bass)",   0x0601, 0x01 },
    { "Extra Life Fanfare",      0x0602, 0x01 },
    { "Pac-Man Death",           0x0603, 0x01 },
    { "Coffee Break",            0x060D, 0x01 },
};
/* end nes/pacman */

/* added nes/1942 */
static const MusicTrackDef musTracks_nes_1942[] = {
    { "Main Theme (Ch 1)", 0xA06B, 0x00 },
    { "Main Theme (Ch 2)", 0xA06B, 0x01 },
    { "Main Theme (Ch 3)", 0xA06B, 0x02 },
    { "Stage Clear",       0xA06B, 0x04 },
    { "Boss / Victory",    0xA06B, 0x0B },
    { "Game Start",        0xA06B, 0x0E },
};
/* end nes/1942 */

/* added nes/galaga */
static const MusicTrackDef musTracks_nes_galaga[] = {
    { "Title / Theme",      0x0580, 0x01 },
    { "Game Start",         0x0581, 0x01 },
    { "Challenging Stage",  0x0583, 0x01 },
    { "High Score",         0x0587, 0x01 },
    { "Perfect Bonus",      0x058A, 0x01 },
    { "Stage Clear",        0x058D, 0x01 },
    { "Ship Rescued",       0x0593, 0x01 },
    { "Captured Fighter",   0x0596, 0x01 },
};
/* end nes/galaga */

/* added nes/mspacman */
static const MusicTrackDef musTracks_nes_mspacman[] = {
    { "Opening Theme",      0x0503, 0x01 },
    { "Act 1: They Meet",   0x0503, 0x02 },
    { "Act 2: The Chase",   0x0503, 0x03 },
    { "Act 3: Junior",      0x0503, 0x04 },
    { "Extra Life",         0x0503, 0x05 },
    { "Ms. Pac-Man Death",  0x0503, 0x06 },
};
/* end nes/mspacman */

/* added nes/kage */
static const MusicTrackDef musTracks_nes_kage[] = {
    { "Forest / Main Theme", 0xCA77, 0x01 },
    { "Moat / Stage 2",      0xCA77, 0x03 },
    { "Castle / Stage 4",    0xCA77, 0x04 },
    { "Boss Theme",          0xCA77, 0x05 },
    { "Princess Rescued",    0xCA77, 0x08 },
    { "Game Over",           0xCA77, 0x1A },
};
/* end nes/kage */

/* added nes/roadfighter */
static const MusicTrackDef musTracks_nes_roadfighter[] = {
    { "Course Start",        0xC862, 0x01 },
    { "Course BGM",          0xC862, 0x03 },
    { "Goal Fanfare",        0xC862, 0x08 },
    { "Low Fuel Warning",    0xC862, 0x0A },
    { "Game Over",           0xC862, 0x20 },
};
/* end nes/roadfighter */

#define MUS_ARR(a) (a), (int)(sizeof(a) / sizeof((a)[0]))

/* added nes/top_gun */
static const MusicTrackDef musTracks_nes_top_gun[] = {
    { "Track 1", 0xEC04, 0x01 },
    { "Track 2", 0xEC04, 0x04 },
    { "Track 3", 0xEC04, 0x0A },
    { "Track 4", 0xEC04, 0x0B },
    { "Track 5", 0xEC04, 0x47 },
};
/* end nes/top_gun */

/* added nes/darkwing */
static const MusicTrackDef musTracks_nes_darkwing[] = {
    { "Title Theme",         0xF850, 0x01 },
    { "Stage Select",        0xF850, 0x02 },
    { "Bridge",              0xF850, 0x03 },
    { "City",                0xF850, 0x04 },
    { "Sewers",              0xF850, 0x05 },
    { "Tower",               0xF850, 0x06 },
    { "Forest",              0xF850, 0x07 },
    { "Warehouse",           0xF850, 0x08 },
    { "Floating Fortress",   0xF850, 0x09 },
    { "Boss Battle",         0xF850, 0x0A },
    { "Stage Clear",         0xF850, 0x0B },
    { "Bonus Stage",         0xF850, 0x0C },
    { "Cutscene",            0xF850, 0x0E },
    { "Ending",              0xF850, 0x0F },
};
/* end nes/darkwing */

static const MusicGameDef musicCatalog[] = {
    /* NES */
    { "nes", "NES", "systems/nes/games/dr_mario",     "libdr_mariomod.so",     "Dr. Mario",           MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksDrMario) },
    { "nes", "NES", "systems/nes/games/duckhunt",     "libduckhuntmod.so",     "Duck Hunt",           MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksDuckhunt) },
    { "nes", "NES", "systems/nes/games/excitebike",   "libexcitebikemod.so",   "Excitebike",          MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksExcitebike) },
    { "nes", "NES", "systems/nes/games/ninjagaiden2", "libninjagaiden2mod.so", "Ninja Gaiden 2",      MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksNinjaGaiden2) },
    { "nes", "NES", "systems/nes/games/ninjagaiden3", "libninjagaiden3mod.so", "Ninja Gaiden 3",      MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksNinjaGaiden3) },
    { "nes", "NES", "systems/nes/games/smb",          "libsmbrmod.so",         "Super Mario Bros",    MUS_TRIG_NES_RAM, 120, true,  MUS_ARR(musTracksSmb) },
    { "nes", "NES", "systems/nes/games/smb2", "libsmb2mod.so", "Super Mario Bros. 2", MUS_TRIG_NES_RAM, 120, false, MUS_ARR(musTracks_nes_smb2) },
    { "nes", "NES", "systems/nes/games/zelda", "libzeldamod.so", "The Legend of Zelda", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_zelda) },
    { "nes", "NES", "systems/nes/games/tigerheli",    "libtigerhelimod.so",    "Tiger-Heli",          MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksTigerHeli) },
    { "nes", "NES", "systems/nes/games/top_gun",      "libtop_gunmod.so",      "Top Gun",             MUS_TRIG_NES_RAM, 90,  false, MUS_ARR(musTracksTopGun) },
    { "nes", "NES", "systems/nes/games/smb3", "libsmb3mod.so", "Super Mario Bros. 3", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_smb3) },
    { "nes", "NES", "systems/nes/games/chipndale", "libchipndalemod.so", "Chip 'n Dale: Rescue Rangers", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_chipndale) },
    { "nes", "NES", "systems/nes/games/ducktales2", "libducktales2mod.so", "Duck Tales 2", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_ducktales2) },
    { "nes", "NES", "systems/nes/games/ducktales", "libducktalesmod.so", "Duck Tales", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_ducktales) },
    { "nes", "NES", "systems/nes/games/megaman3", "libmegaman3mod.so", "Mega Man 3", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman3) },
    { "nes", "NES", "systems/nes/games/megaman4", "libmegaman4mod.so", "Mega Man 4", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman4) },
    { "nes", "NES", "systems/nes/games/megaman5", "libmegaman5mod.so", "Mega Man 5", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman5) },
    { "nes", "NES", "systems/nes/games/megaman6", "libmegaman6mod.so", "Mega Man 6", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman6) },
    { "nes", "NES", "systems/nes/games/megaman", "libmegamanmod.so", "Mega Man", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman) },
    { "nes", "NES", "systems/nes/games/megaman2", "libmegaman2mod.so", "Mega Man 2", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_megaman2) },
    { "nes", "NES", "systems/nes/games/ghosts_n_goblins", "libghosts_n_goblinsmod.so", "Ghosts'n Goblins", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_ghosts_n_goblins) },
    { "nes", "NES", "systems/nes/games/gunsmoke", "libgunsmokemod.so", "Gun Smoke", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_gunsmoke) },
    { "nes", "NES", "systems/nes/games/doubledragon", "libdoubledragonmod.so", "Double Dragon", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_doubledragon) },
    { "nes", "NES", "systems/nes/games/doubledragon2", "libdoubledragon2mod.so", "Double Dragon II: The Revenge", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_doubledragon2) },
    { "nes", "NES", "systems/nes/games/doubledragon3", "libdoubledragon3mod.so", "Double Dragon III: The Sacred Stones", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_doubledragon3) },
    { "nes", "NES", "systems/nes/games/superc", "libsupercmod.so", "Super C", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_superc) },
    { "nes", "NES", "systems/nes/games/metroid", "libmetroidmod.so", "Metroid", MUS_TRIG_NES_RAM, 60, false, MUS_ARR(musTracks_nes_metroid) },
    { "nes", "NES", "systems/nes/games/alpha", "libalphamod.so", "Alpha Mission", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_alpha) },
    { "nes", "NES", "systems/nes/games/abadox", "libabadoxmod.so", "Abadox", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_abadox) },
    { "nes", "NES", "systems/nes/games/castlevania", "libcastlevaniamod.so", "Castlevania", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_castlevania) },
    { "nes", "NES", "systems/nes/games/castlevania2", "libcastlevania2mod.so", "Castlevania 2 - Simon's Quest", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_castlevania2) },
    { "nes", "NES", "systems/nes/games/contra", "libcontramod.so", "Contra", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_contra) },
    { "nes", "NES", "systems/nes/games/gimmick", "libgimmickmod.so", "Mr. Gimmick", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_gimmick) },
    { "nes", "NES", "systems/nes/games/gradius", "libgradiusmod.so", "Gradius", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_gradius) },
    { "nes", "NES", "systems/nes/games/ninjagaiden", "libninjagaidenmod.so", "Ninja Gaiden", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_ninjagaiden) },
    { "nes", "NES", "systems/nes/games/tetris", "libtetrismod.so", "Tetris", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_tetris) },
    { "nes", "NES", "systems/nes/games/tmnt2", "libtmnt2mod.so", "Teenage Mutant Ninja Turtles 2", MUS_TRIG_NES_CALL, 60, false, MUS_ARR(musTracks_nes_tmnt2) },
    { "nes", "NES", "systems/nes/games/btdd", "libbtddmod.so", "Battletoads Double Dragon", MUS_TRIG_NES_CALL, 90, false, MUS_ARR(musTracks_nes_btdd) },
    { "nes", "NES", "systems/nes/games/dkclassics", "libdkclassicsmod.so", "Donkey Kong Classics", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_dkclassics) },
    { "nes", "NES", "systems/nes/games/magiccarpet", "libmagiccarpetmod.so", "Magic Carpet", MUS_TRIG_NES_RAM, 90, false, MUS_ARR(musTracks_nes_magiccarpet) },
    { "nes", "NES", "systems/nes/games/pacman", "libpacmanmod.so", "Pac-Man", MUS_TRIG_NES_RAM, 120, true, MUS_ARR(musTracks_nes_pacman) },
    { "nes", "NES", "systems/nes/games/1942", "lib1942mod.so", "1942", MUS_TRIG_NES_CALL, 120, true, MUS_ARR(musTracks_nes_1942) },
    { "nes", "NES", "systems/nes/games/galaga", "libgalagamod.so", "Galaga", MUS_TRIG_NES_RAM, 120, true, MUS_ARR(musTracks_nes_galaga) },
    { "nes", "NES", "systems/nes/games/mspacman", "libmspacmanmod.so", "Ms. Pac-Man", MUS_TRIG_NES_RAM, 120, true, MUS_ARR(musTracks_nes_mspacman) },
    { "nes", "NES", "systems/nes/games/kage", "libkagemod.so", "The Legend of Kage", MUS_TRIG_NES_CALL, 120, true, MUS_ARR(musTracks_nes_kage) },
    { "nes", "NES", "systems/nes/games/roadfighter", "libroadfightermod.so", "Road Fighter", MUS_TRIG_NES_CALL, 120, true, MUS_ARR(musTracks_nes_roadfighter) },
    { "nes", "NES", "systems/nes/games/top_gun", "libtop_gunmod.so", "Top Gun", MUS_TRIG_NES_CALL, 120, true, MUS_ARR(musTracks_nes_top_gun) },
    { "nes", "NES", "systems/nes/games/darkwing", "libdarkwingmod.so", "Darkwing Duck", MUS_TRIG_NES_CALL, 120, true, MUS_ARR(musTracks_nes_darkwing) },
    /* SNES */
    { "snes", "SNES", "systems/snes/games/axelay",            "libaxelaymod.so",            "Axelay",                MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracksSnesAxelay) },
    { "snes", "SNES", "systems/snes/games/contraiii",         "libcontraiiimod.so",         "Contra III",            MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracksSnesContra3) },
    { "snes", "SNES", "systems/snes/games/finalfight",        "libfinalfightmod.so",        "Final Fight",           MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracksSnesFinalFight) },
    { "snes", "SNES", "systems/snes/games/streetfighterii",   "libstreetfighteriimod.so",   "Street Fighter II",     MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracksSnesSf2) },
    { "snes", "SNES", "systems/snes/games/superghoulsnghosts","libsuperghoulsnghostsmod.so","Super Ghouls'n Ghosts", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracksSnesSgg) },
    { "snes", "SNES", "systems/snes/games/pilotwings", "libpilotwingsmod.so", "Pilotwings", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracks_snes_pilotwings) },
    { "snes", "SNES", "systems/snes/games/starfox", "libstarfoxmod.so", "Star Fox", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracks_snes_starfox) },
    { "snes", "SNES", "systems/snes/games/starfox2", "libstarfox2mod.so", "Star Fox 2", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracks_snes_starfox2) },
    { "snes", "SNES", "systems/snes/games/gegegenokitarou", "libgegegenokitaroumod.so", "Gegege no Kitarou: Fukkatsu! Tenma Daiou", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracks_snes_gegegenokitarou) },
    { "snes", "SNES", "systems/snes/games/rocknrollracing", "librocknrollracingmod.so", "Rock n' Roll Racing", MUS_TRIG_SNES_SPC, 180, false, MUS_ARR(musTracks_snes_rocknrollracing) },
    { "snes", "SNES", "systems/snes/games/yuyu", "libyuyumod.so", "Yu Yu Hakusho Final", MUS_TRIG_SNES_SPC, 240, false, MUS_ARR(musTracks_snes_yuyu) },
};

static const int musicCatalogCount = (int)(sizeof(musicCatalog) / sizeof(musicCatalog[0]));

enum { MUS_COL_SYS = 0, MUS_COL_GAME = 1, MUS_COL_TRACK = 2, MUS_COL_PLAYER = 3 };

typedef struct {
    const char *id;
    const char *name;
    int games[MUSIC_MAX_GAMES]; /* indices into musicCatalog; unused for "files" */
    int gameCount;
    bool isFolder;
} MusicSysGroup;

static struct {
    bool open;
    int col;               /* MUS_COL_SYS / MUS_COL_GAME / MUS_COL_TRACK */
    MusicSysGroup sys[8];
    int sysCount;
    int selSys, selGame, selTrack;
    int topGame, topTrack;

    /* Optional music/ folder files */
    char filePath[MUSIC_MAX_FILES][1024];
    char fileName[MUSIC_MAX_FILES][256];
    int fileCount;

    /* Active playback state */
    bool playing;
    bool paused;
    bool playingFile;
    int playSys, playGame, playTrack; /* indices into sys[] / game / track (or file index) */
    char nowTitle[256];
    char nowSub[256];

    /* File music stream */
    Music fileMusic;
    bool fileAttached;

    /* Live native game module playback */
    int loadedCatIdx;                 /* index into musicCatalog, -1 none */
    void *so;
    const NsomodApi *api;
    const NsomodSnapshot *snap;
    void *bootSnap;
    const uint8_t *(*nesRamFn)(void);
    bool (*nesBegin)(void);
    void (*nesEnd)(void);
    bool (*nesCall)(uint16_t, MusicNesRegs *);
    void (*nesGetRegs)(MusicNesRegs *);
    uint8_t *snesRam;
    void **snesPtr;
    void (*snesApuWrite)(void *, uint8_t, uint8_t);
    AudioStream stream;
    bool streamReady;
    int channels;
} musicUi = { .playSys = -1, .playGame = -1, .playTrack = -1, .loadedCatIdx = -1 };

static AudioQueue musicAudio = AUDIO_QUEUE_INIT;
static AudioAdapter musicAudioAdapter;
static void Music_AudioCallback(void *buffer, unsigned int frames) { AudioQueue_Read(&musicAudio, buffer, frames); }
static size_t Music_AudioPull(int16_t *out, size_t max) { return AudioAdapter_Read(&musicAudioAdapter, out, max); }

/* Ring buffer for the 32-band FFT visualizer. */
static float musicRing[MUSIC_FFT];
static atomic_uint musicRingPos;
static float musicBand[MUSIC_BANDS];

static void Music_PushRingFloat(const float *s, unsigned int frames)
{
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (unsigned i = 0; i < frames; i++) {
        musicRing[p % MUSIC_FFT] = 0.5f * (s[i * 2] + s[i * 2 + 1]);
        p++;
    }
    atomic_store_explicit(&musicRingPos, p, memory_order_relaxed);
}

static void Music_PushRingI16(const int16_t *s, size_t frames, int ch)
{
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (size_t i = 0; i < frames; i++) {
        float v = (ch >= 2)
            ? (0.5f * ((float)s[i * (size_t)ch] + (float)s[i * (size_t)ch + 1]) / 32768.0f)
            : ((float)s[i] / 32768.0f);
        musicRing[p % MUSIC_FFT] = v;
        p++;
    }
    atomic_store_explicit(&musicRingPos, p, memory_order_relaxed);
}

static void Music_Processor(void *buffer, unsigned int frames)
{
    Music_PushRingFloat((const float *)buffer, frames);
}

static bool Music_IsAudio(const char *path)
{
    const char *e = GetFileExtension(path);
    static const char *const ext[] = { ".ogg", ".mp3", ".wav", ".flac", ".qoa", ".xm", ".mod" };
    if (!e) return false;
    for (size_t i = 0; i < sizeof ext / sizeof ext[0]; i++)
        if (TextIsEqual(TextToLower(e), ext[i])) return true;
    return false;
}

static void Music_UnloadModule(void)
{
    if (musicUi.streamReady) {
        StopAudioStream(musicUi.stream);
        UnloadAudioStream(musicUi.stream);
        musicUi.stream = (AudioStream){ 0 };
        musicUi.streamReady = false;
    }
    if (musicUi.bootSnap) { free(musicUi.bootSnap); musicUi.bootSnap = NULL; }
    if (musicUi.api && musicUi.api->shutdown) musicUi.api->shutdown();
    if (musicUi.so) dlclose(musicUi.so);
    musicUi.so = NULL;
    musicUi.api = NULL;
    musicUi.snap = NULL;
    musicUi.nesRamFn = NULL;
    musicUi.snesRam = NULL;
    musicUi.snesPtr = NULL;
    musicUi.snesApuWrite = NULL;
    musicUi.loadedCatIdx = -1;
    musicUi.channels = 0;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
}

static void Music_StopFile(void)
{
    if (!musicUi.playingFile) return;
    if (musicUi.fileAttached) DetachAudioStreamProcessor(musicUi.fileMusic.stream, Music_Processor);
    StopMusicStream(musicUi.fileMusic);
    UnloadMusicStream(musicUi.fileMusic);
    musicUi.fileMusic = (Music){ 0 };
    musicUi.fileAttached = false;
    musicUi.playingFile = false;
}

static bool musicDark, musicShuffle, musicInternal;
static int musicRepeat;                 /* 0 off, 1 all tracks of the game, 2 current track */
static uint64_t musicFrames, musicSilent;
static bool musicHeard, musicVisited[MUSIC_MAX_FILES];
static int musicHistory[MUSIC_MAX_FILES], musicHistN, musicHistPos;
static int musicControl = 2;
static int musicFocus;                  /* 0 main content, 1 theme toggle, 2 mini player */
static struct { Texture2D tex; int cat; } musicCovers[2] = { { .cat = -1 }, { .cat = -1 } };

enum { MA_BACK, MA_THEME, MA_SYS, MA_GAME, MA_TRACK, MA_PLAYER, MA_CONTROL, MA_PROGRESS };
static struct { Rectangle r; int action, value; } musicHits[64];
static int musicHitN;

static void Music_TrackStarted(void)
{
    musicFrames = musicSilent = 0;
    musicHeard = false;
    if (!musicInternal) {
        memset(musicVisited, 0, sizeof musicVisited);
        musicHistory[0] = musicUi.playTrack;
        musicHistN = 1;
        musicHistPos = 0;
    }
    if (musicUi.playTrack >= 0 && musicUi.playTrack < MUSIC_MAX_FILES) musicVisited[musicUi.playTrack] = true;
}



#include <signal.h>
#include <setjmp.h>

/* Rendered live-track PCM. One track in memory, freed on change. */
#define MUSIC_PCM_MAX ((size_t)(360 * MUSIC_SAMPLE_RATE))
#define MUSIC_CAP_SEC 180
#define MUSIC_FADE_SEC 8
#define MUSIC_STATE_BYTES 0x800
#define MUSIC_STATE_MAX 4096
#define MUSIC_SILENCE_END_SEC 20

static int16_t *musicPcm;
static size_t musicPcmLen, musicPcmCap, musicPcmPos, musicPcmWritten;
static bool musicRenderDone, musicRenderActive, musicCapped;
static size_t musicLoopStart, musicLoopLen;
static bool musicLooped;
static int musicSilentFrames;
static bool musicHeardAudio;
static size_t musicSilenceStart;

static uint8_t *musicStateHist;
static size_t *musicStatePcm;
static int musicStateN;
static int musicStateStride;
static int musicStateTick;
static uint16_t musicStateChg[MUSIC_STATE_BYTES];
static uint8_t musicStatePrev[MUSIC_STATE_BYTES];
static bool musicStateHavePrev;
static bool musicModuleDead;
static sigjmp_buf musicAbortJmp;
static volatile sig_atomic_t musicAbortArmed;
static struct sigaction musicPrevAbrt;
static bool musicAbrtHooked;

static void Music_OnAbort(int sig)
{
    if (musicAbortArmed) siglongjmp(musicAbortJmp, 1);
    if (musicPrevAbrt.sa_handler != SIG_DFL && musicPrevAbrt.sa_handler != SIG_IGN && musicPrevAbrt.sa_handler)
        musicPrevAbrt.sa_handler(sig);
    else {
        signal(SIGABRT, SIG_DFL);
        raise(SIGABRT);
    }
}

static void Music_HookAbort(void)
{
    if (musicAbrtHooked) return;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = Music_OnAbort;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGABRT, &sa, &musicPrevAbrt);
    musicAbrtHooked = true;
}

static void Music_StateFree(void)
{
    free(musicStateHist);
    free(musicStatePcm);
    musicStateHist = NULL;
    musicStatePcm = NULL;
    musicStateN = 0;
    musicStateTick = 0;
    musicStateHavePrev = false;
    memset(musicStateChg, 0, sizeof musicStateChg);
}

static void Music_PcmFree(void)
{
    free(musicPcm);
    musicPcm = NULL;
    musicPcmLen = musicPcmCap = musicPcmPos = musicPcmWritten = 0;
    musicRenderDone = musicRenderActive = musicCapped = musicLooped = false;
    musicLoopStart = musicLoopLen = 0;
    musicSilentFrames = 0;
    musicHeardAudio = false;
    musicSilenceStart = 0;
    musicModuleDead = false;
    Music_StateFree();
}

static bool Music_PcmReserve(size_t need)
{
    if (need <= musicPcmCap) return true;
    size_t cap = musicPcmCap ? musicPcmCap : (size_t)MUSIC_SAMPLE_RATE * 4;
    while (cap < need) cap *= 2;
    if (cap > MUSIC_PCM_MAX) cap = MUSIC_PCM_MAX;
    if (need > cap) return false;
    int16_t *p = realloc(musicPcm, cap * 2 * sizeof(int16_t));
    if (!p) return false;
    musicPcm = p;
    musicPcmCap = cap;
    return true;
}

static void Music_FadeOut(void)
{
    size_t fade = (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
    if (fade > musicPcmLen) fade = musicPcmLen;
    size_t from = musicPcmLen - fade;
    for (size_t i = 0; i < fade; i++) {
        float g = 1.0f - (float)i / (float)fade;
        musicPcm[(from + i) * 2] = (int16_t)(musicPcm[(from + i) * 2] * g);
        musicPcm[(from + i) * 2 + 1] = (int16_t)(musicPcm[(from + i) * 2 + 1] * g);
    }
}

static void Music_FinishRender(void)
{
    musicRenderDone = true;
    musicRenderActive = false;
    Music_StateFree();
}

static const uint8_t *Music_DriverState(bool *snes)
{
    *snes = false;
    if (musicUi.snesPtr && *musicUi.snesPtr) {
        void *apu = ((void **)(*musicUi.snesPtr))[1];
        if (!apu) return NULL;
        *snes = true;
        return (const uint8_t *)apu + 2 * sizeof(void *);
    }
    if (musicUi.nesRamFn) return musicUi.nesRamFn();
    return NULL;
}

static int musicUsedIdx[MUSIC_STATE_BYTES];
static int musicUsedN;

static void Music_BuildUsed(void)
{
    int samples = musicStateN > 1 ? musicStateN - 1 : 1;
    musicUsedN = 0;
    for (int i = 0; i < MUSIC_STATE_BYTES; i++) {
        if (!musicStateChg[i]) continue;
        if (musicStateChg[i] > samples / 8) continue;
        musicUsedIdx[musicUsedN++] = i;
    }
}

static int Music_StateMismatch(int a, int b)
{
    const uint8_t *x = musicStateHist + (size_t)a * MUSIC_STATE_BYTES;
    const uint8_t *y = musicStateHist + (size_t)b * MUSIC_STATE_BYTES;
    int mis = 0;
    for (int k = 0; k < musicUsedN; k++) {
        int i = musicUsedIdx[k];
        if (x[i] != y[i] && ++mis > 3) return mis;
    }
    return mis;
}

static void Music_DetectLoop(void)
{
    if (musicLooped || musicStateN < 8) return;
    if ((musicStateN % 8) != 0) return;
    int rate = 60 / musicStateStride;
    int confirm = 14 * rate;
    int minPeriod = 2 * rate;
    if (musicStateN < confirm + minPeriod) return;
    Music_BuildUsed();
    int b = musicStateN - confirm;
    for (int a = 0; a + minPeriod <= b; a++) {
        if (Music_StateMismatch(a, b) > 3) continue;
        bool ok = true;
        for (int k = 2; k < confirm; k += 2) {
            if (Music_StateMismatch(a + k, b + k) > 3) { ok = false; break; }
        }
        if (!ok) continue;
        musicLooped = true;
        musicLoopStart = musicStatePcm[a];
        size_t loopEnd = musicStatePcm[b];
        musicLoopLen = loopEnd > musicLoopStart ? loopEnd - musicLoopStart : 0;
        if (musicLoopLen < (size_t)MUSIC_SAMPLE_RATE * 2) {
            musicLooped = false;
            musicLoopLen = 0;
            continue;
        }
        return;
    }
}

static void Music_BuildLoopedTrack(void)
{
    size_t fade = (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
    size_t need = musicLoopStart + musicLoopLen * 2 + fade;
    if (need > MUSIC_PCM_MAX) need = MUSIC_PCM_MAX;
    if (musicLoopLen == 0 || musicLoopStart + musicLoopLen > musicPcmLen) {
        Music_FinishRender();
        return;
    }
    if (!Music_PcmReserve(need)) {
        Music_FinishRender();
        return;
    }
    size_t srcBase = musicLoopStart;
    for (size_t i = musicPcmLen; i < need; i++) {
        size_t src = srcBase + (i - musicLoopStart) % musicLoopLen;
        if (src >= musicPcmLen) src = musicLoopStart + (src - musicLoopStart) % musicLoopLen;
        musicPcm[i * 2] = musicPcm[src * 2];
        musicPcm[i * 2 + 1] = musicPcm[src * 2 + 1];
    }
    if (need > musicPcmLen) musicPcmLen = need;
    else musicPcmLen = need;
    Music_FadeOut();
    Music_FinishRender();
}

static void Music_EndSilence(void)
{
    size_t end = musicSilenceStart;
    if (end < (size_t)MUSIC_SAMPLE_RATE / 4) end = musicPcmLen;
    if (end > musicPcmLen) end = musicPcmLen;
    musicPcmLen = end;
    Music_FinishRender();
}

static void Music_NoteState(void)
{
    bool snes = false;
    const uint8_t *st = Music_DriverState(&snes);
    if (!st) return;
    musicStateStride = snes ? 6 : 3;
    musicStateTick++;
    if ((musicStateTick % musicStateStride) != 0) return;
    if (!musicStateHist) {
        musicStateHist = malloc((size_t)MUSIC_STATE_MAX * MUSIC_STATE_BYTES);
        musicStatePcm = malloc((size_t)MUSIC_STATE_MAX * sizeof(size_t));
        if (!musicStateHist || !musicStatePcm) { Music_StateFree(); return; }
    }
    if (musicStateN >= MUSIC_STATE_MAX) return;
    uint8_t *dst = musicStateHist + (size_t)musicStateN * MUSIC_STATE_BYTES;
    memcpy(dst, st, MUSIC_STATE_BYTES);
    if (musicStateHavePrev) {
        for (int i = 0; i < MUSIC_STATE_BYTES; i++)
            if (dst[i] != musicStatePrev[i] && musicStateChg[i] < 65535) musicStateChg[i]++;
    }
    memcpy(musicStatePrev, dst, MUSIC_STATE_BYTES);
    musicStateHavePrev = true;
    musicStatePcm[musicStateN] = musicPcmLen;
    musicStateN++;
    Music_DetectLoop();
    if (musicLooped) Music_BuildLoopedTrack();
}

static void Music_AppendFrames(const int16_t *src, size_t frames, int ch)
{
    if (!frames || musicRenderDone) return;
    if (!Music_PcmReserve(musicPcmLen + frames)) { Music_FinishRender(); return; }
    for (size_t i = 0; i < frames; i++) {
        int16_t l = src[i * (size_t)(ch >= 2 ? 2 : 1)];
        int16_t r = ch >= 2 ? src[i * 2 + 1] : l;
        musicPcm[musicPcmLen * 2] = l;
        musicPcm[musicPcmLen * 2 + 1] = r;
        musicPcmLen++;
    }

    int peak = 0;
    for (size_t i = 0; i < frames * (size_t)(ch >= 2 ? 2 : 1); i++) {
        int v = src[i]; if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    if (peak > 40) {
        musicHeardAudio = true;
        musicSilentFrames = 0;
    } else if (musicHeardAudio) {
        if (musicSilentFrames == 0) musicSilenceStart = musicPcmLen - frames;
        musicSilentFrames += (int)frames;
    }

    if (musicHeardAudio && musicSilentFrames >= (int)(MUSIC_SILENCE_END_SEC * MUSIC_SAMPLE_RATE) && !musicLooped) {
        Music_EndSilence();
        return;
    }

    size_t cap = (size_t)MUSIC_CAP_SEC * MUSIC_SAMPLE_RATE;
    if (musicPcmLen >= cap + (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE) {
        musicPcmLen = cap + (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE;
        Music_FadeOut();
        musicCapped = true;
        Music_FinishRender();
    }
}

static void Music_RenderChunk(void)
{
    if (!musicRenderActive || musicRenderDone || !musicUi.api || musicModuleDead) return;
    Music_HookAbort();
    double t0 = GetTime();
    NsomodInput blank = { 0 };
    int16_t buf[MUSIC_STREAM_CHUNK * 2];
    int ch = musicUi.channels == 1 ? 1 : 2;
    if (sigsetjmp(musicAbortJmp, 1) != 0) {
        musicAbortArmed = 0;
        musicModuleDead = true;
        if (musicHeardAudio && musicSilentFrames > 0) Music_EndSilence();
        else {
            if (musicPcmLen > (size_t)MUSIC_FADE_SEC * MUSIC_SAMPLE_RATE) Music_FadeOut();
            Music_FinishRender();
        }
    } else {
        musicAbortArmed = 1;
        while (!musicRenderDone && GetTime() - t0 < 0.010) {
            musicUi.api->frame(&blank);
            for (;;) {
                size_t got = musicUi.api->audio_pull(buf, MUSIC_STREAM_CHUNK);
                if (!got) break;
                Music_AppendFrames(buf, got, ch);
                if (musicRenderDone) break;
            }
            if (!musicRenderDone) Music_NoteState();
        }
        musicAbortArmed = 0;
    }
}

static double Music_LiveElapsed(void)
{
    size_t queued = AudioQueue_Count(&musicAudio);
    size_t played = musicPcmWritten > queued ? musicPcmWritten - queued : 0;
    if (played > musicPcmLen) played = musicPcmLen;
    return (double)played / MUSIC_SAMPLE_RATE;
}

static void Music_SeekFrames(size_t frame)
{
    if (musicUi.playingFile) return;
    if (frame > musicPcmLen) frame = musicPcmLen;
    if (musicRenderDone && frame >= musicPcmLen && musicPcmLen > 0) frame = musicPcmLen - 1;
    musicPcmPos = frame;
    musicPcmWritten = frame;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
    if (musicUi.streamReady) {
        if (musicUi.paused) PauseAudioStream(musicUi.stream);
        else ResumeAudioStream(musicUi.stream);
    }
}

static void Music_SeekSeconds(double sec)
{
    if (musicUi.playingFile) {
        double len = GetMusicTimeLength(musicUi.fileMusic);
        if (sec < 0) sec = 0;
        if (len > 0 && sec > len - 0.05) sec = len - 0.05;
        SeekMusicStream(musicUi.fileMusic, (float)sec);
        return;
    }
    if (sec < 0) sec = 0;
    size_t frame = (size_t)(sec * MUSIC_SAMPLE_RATE);
    if (!musicRenderDone && frame > musicPcmLen) frame = musicPcmLen;
    Music_SeekFrames(frame);
}

static void Music_FeedPcm(void)
{
    if (!musicPcm || !musicUi.streamReady) return;
    int16_t buf[MUSIC_STREAM_CHUNK * 2];
    while (AudioQueue_Count(&musicAudio) < AQ_PREBUFFER) {
        if (musicPcmPos >= musicPcmLen) break;
        size_t n = musicPcmLen - musicPcmPos;
        if (n > MUSIC_STREAM_CHUNK) n = MUSIC_STREAM_CHUNK;
        memcpy(buf, musicPcm + musicPcmPos * 2, n * 2 * sizeof(int16_t));
        Music_PushRingI16(buf, n, 2);
        AudioQueue_Write(&musicAudio, buf, n);
        musicPcmPos += n;
        musicPcmWritten += n;
    }
}

static void Music_BeginRender(void)
{
    Music_PcmFree();
    musicRenderActive = true;
    musicPcmPos = 0;
    musicPcmWritten = 0;
    AudioQueue_Reset(&musicAudio, musicUi.channels);
}

static void Music_Stop(void)
{
    Music_StopFile();
    Music_UnloadModule();
    Music_PcmFree();
    musicUi.playing = false;
    musicUi.paused = false;
    musicUi.playSys = -1;
    musicUi.playGame = -1;
    musicUi.playTrack = -1;
    musicUi.nowTitle[0] = '\0';
    musicUi.nowSub[0] = '\0';
}

static void Music_BootModuleFrames(const NsomodApi *api, int bootFrames, bool pressStart)
{
    int16_t drain[4096];
    NsomodInput blank = { 0 };
    for (int f = 0; f < bootFrames; f++) {
        NsomodInput in = blank;
        if (pressStart && f >= 60 && f < 66) in.start = true;
        api->frame(&in);
        while (api->audio_pull(drain, 1024) > 0) {}
    }
}

static bool Music_LoadCatalogModule(int catIdx)
{
    if (catIdx < 0 || catIdx >= musicCatalogCount) return false;
    if (musicUi.loadedCatIdx == catIdx && musicUi.so && musicUi.api) return true;

    Music_UnloadModule();
    const MusicGameDef *gd = &musicCatalog[catIdx];
    char soPath[2304];
    snprintf(soPath, sizeof soPath, "%s/%s/%s", GetBaseDirectory(), gd->dir, gd->binary);
    if (!FileExists(soPath)) return false;

    void *dl = dlopen(soPath, RTLD_NOW | RTLD_LOCAL);
    if (!dl) { TraceLog(LOG_WARNING, "NSO music: dlopen %s: %s", soPath, dlerror()); return false; }
    nsomod_get_api_fn getApi = (nsomod_get_api_fn)dlsym(dl, NSOMOD_ENTRY);
    if (!getApi) { dlclose(dl); return false; }
    const NsomodApi *api = AudioAdapter_Bind(&musicAudioAdapter, dl, getApi(), Music_AudioPull);
    if (!api || !api->init || !api->frame || !api->audio_pull) { dlclose(dl); return false; }

    char saveDir[2304];
    snprintf(saveDir, sizeof saveDir, "%s/%s/saves", GetBaseDirectory(), gd->dir);
    NsomodConfig cfg = { .data_path = saveDir, .sample_rate = MUSIC_SAMPLE_RATE };
    if (!api->init(&cfg)) { dlclose(dl); return false; }

    nsomod_snapshot_fn getSnap = (nsomod_snapshot_fn)dlsym(dl, NSOMOD_SNAPSHOT_ENTRY);
    const NsomodSnapshot *snap = getSnap ? getSnap() : NULL;

    Music_BootModuleFrames(api, gd->bootFrames, gd->pressStart);

    void *bootSnap = NULL;
    if (snap && snap->size > 0 && snap->size <= (4u << 20) && snap->save && snap->load) {
        bootSnap = malloc(snap->size);
        if (bootSnap && !snap->save(bootSnap)) { free(bootSnap); bootSnap = NULL; }
    }

    int ch = api->channels > 0 ? api->channels : 2;
    AudioStream st = LoadAudioStream(MUSIC_SAMPLE_RATE, 16, (unsigned int)ch);
    if (!IsAudioStreamValid(st)) {
        free(bootSnap);
        if (api->shutdown) api->shutdown();
        dlclose(dl);
        return false;
    }

    musicUi.so = dl;
    musicUi.api = api;
    musicUi.snap = snap;
    musicUi.bootSnap = bootSnap;
    if (gd->kind == MUS_TRIG_NES_CALL) {
        musicUi.nesBegin = (bool (*)(void))dlsym(dl, "cyc_mod_isolate_begin");
        musicUi.nesEnd = (void (*)(void))dlsym(dl, "cyc_mod_isolate_end");
        musicUi.nesCall = (bool (*)(uint16_t, MusicNesRegs *))dlsym(dl, "cyc_mod_call");
        musicUi.nesGetRegs = (void (*)(MusicNesRegs *))dlsym(dl, "cyc_mod_regs");
    }
    musicUi.nesRamFn = (gd->kind == MUS_TRIG_NES_RAM || gd->kind == MUS_TRIG_NES_CALL)
        ? (const uint8_t *(*)(void))dlsym(dl, "cyc_cpu_ram") : NULL;
    musicUi.snesRam = (gd->kind == MUS_TRIG_SNES_RAM)
        ? (uint8_t *)dlsym(dl, "g_ram") : NULL;
    musicUi.snesPtr = (gd->kind == MUS_TRIG_SNES_SPC)
        ? (void **)dlsym(dl, "g_snes") : NULL;
    musicUi.snesApuWrite = (gd->kind == MUS_TRIG_SNES_SPC)
        ? (void (*)(void *, uint8_t, uint8_t))dlsym(dl, "apu_writePortNow") : NULL;
    musicUi.stream = st;
    musicUi.streamReady = true;
    musicUi.channels = ch;
    musicUi.loadedCatIdx = catIdx;
    AudioQueue_Reset(&musicAudio, ch);
    SetAudioStreamCallback(st, Music_AudioCallback);
    PlayAudioStream(musicUi.stream);
    return true;
}

static void Music_PlayGameTrack(int sysIdx, int gameIdx, int trackIdx)
{
    if (!IsAudioDeviceReady()) return;
    if (sysIdx < 0 || sysIdx >= musicUi.sysCount) return;
    const MusicSysGroup *sg = &musicUi.sys[sysIdx];
    if (sg->isFolder) {
        if (trackIdx < 0 || trackIdx >= musicUi.fileCount) return;
        Music_Stop();
        musicUi.fileMusic = LoadMusicStream(musicUi.filePath[trackIdx]);
        if (!IsMusicValid(musicUi.fileMusic)) {
            Notify_Show("Cannot play this file", (Texture2D){ 0 }, false);
            return;
        }
        musicUi.fileMusic.looping = false;
        AttachAudioStreamProcessor(musicUi.fileMusic.stream, Music_Processor);
        musicUi.fileAttached = true;
        PlayMusicStream(musicUi.fileMusic);
        musicUi.playing = true;
        musicUi.paused = false;
        musicUi.playingFile = true;
        musicUi.playSys = sysIdx;
        musicUi.playGame = 0;
        musicUi.playTrack = trackIdx;
        snprintf(musicUi.nowTitle, sizeof musicUi.nowTitle, "%s", musicUi.fileName[trackIdx]);
        snprintf(musicUi.nowSub, sizeof musicUi.nowSub, "Music Folder");
        Music_TrackStarted();
        return;
    }

    if (gameIdx < 0 || gameIdx >= sg->gameCount) return;
    int catIdx = sg->games[gameIdx];
    const MusicGameDef *gd = &musicCatalog[catIdx];
    if (trackIdx < 0 || trackIdx >= gd->trackCount) return;

    Music_StopFile();
    bool sameGame = (musicUi.loadedCatIdx == catIdx && musicUi.so && musicUi.api);
    if (!sameGame) {
        if (!Music_LoadCatalogModule(catIdx)) {
            Notify_Show("Cannot load game sound module", (Texture2D){ 0 }, false);
            return;
        }
    } else if (musicUi.bootSnap && musicUi.snap) {
        musicUi.snap->load(musicUi.bootSnap);
    } else {
        /* Fallback when module has no snapshot: clean re-init + boot */
        char saveDir[2304];
        snprintf(saveDir, sizeof saveDir, "%s/%s/saves", GetBaseDirectory(), gd->dir);
        NsomodConfig cfg = { .data_path = saveDir, .sample_rate = MUSIC_SAMPLE_RATE };
        if (musicUi.api->shutdown) musicUi.api->shutdown();
        if (!musicUi.api->init(&cfg)) { Music_Stop(); return; }
        Music_BootModuleFrames(musicUi.api, gd->bootFrames, gd->pressStart);
    }

    /* Inject the track trigger into the game's live native sound driver */
    const MusicTrackDef *td = &gd->tracks[trackIdx];
    if (gd->kind == MUS_TRIG_NES_RAM && musicUi.nesRamFn) {
        uint8_t *ram = (uint8_t *)musicUi.nesRamFn();
        if (ram && td->addr < 0x800u) ram[td->addr] = td->val;
    } else if (gd->kind == MUS_TRIG_NES_CALL) {
        /* Run the game's sound routine without interrupting its main loop, then
           keep the resulting RAM changes. High bits of addr select A, X or Y. */
        bool ok = false;
        uint8_t *ram = musicUi.nesRamFn ? (uint8_t *)musicUi.nesRamFn() : NULL;
        if (ram && musicUi.nesBegin && musicUi.nesEnd && musicUi.nesCall && musicUi.nesGetRegs && musicUi.nesBegin()) {
            uint8_t before[0x800], after[0x800];
            MusicNesRegs regs = { 0 };
            musicUi.nesGetRegs(&regs);
            unsigned arg = td->addr >> 16;
            if (arg == 1) regs.x = td->val;
            else if (arg == 2) regs.y = td->val;
            else regs.a = td->val;
            memcpy(before, ram, sizeof before);
            ok = musicUi.nesCall((uint16_t)td->addr, &regs);
            memcpy(after, ram, sizeof after);
            musicUi.nesEnd();
            if (ok)
                for (unsigned i = 0; i < sizeof before; i++)
                    if (before[i] != after[i]) ram[i] = after[i];
        }
        if (!ok) {
            Music_Stop();
            Notify_Show("Cannot start game music", (Texture2D){ 0 }, false);
            return;
        }
    } else if (gd->kind == MUS_TRIG_SNES_RAM && musicUi.snesRam) {
        if (td->addr < 0x20000u) musicUi.snesRam[td->addr] = td->val;
    } else if (gd->kind == MUS_TRIG_SNES_SPC && musicUi.snesPtr && *musicUi.snesPtr && musicUi.snesApuWrite) {
        void *apu = ((void **)(*musicUi.snesPtr))[1];
        if (apu) musicUi.snesApuWrite(apu, (uint8_t)(td->addr & 3u), td->val);
    }

    /* Drain stale audio and resume stream */
    int16_t drain[4096];
    while (musicUi.api->audio_pull(drain, 1024) > 0) {}
    AudioQueue_Reset(&musicAudio, musicUi.channels);
    if (musicUi.streamReady) ResumeAudioStream(musicUi.stream);
    Music_BeginRender();

    musicUi.playing = true;
    musicUi.paused = false;
    musicUi.playingFile = false;
    musicUi.playSys = sysIdx;
    musicUi.playGame = gameIdx;
    musicUi.playTrack = trackIdx;
    snprintf(musicUi.nowTitle, sizeof musicUi.nowTitle, "%s - %s", gd->title, td->name);
    snprintf(musicUi.nowSub, sizeof musicUi.nowSub, "%s  (live native audio)", gd->sysName);
    Music_TrackStarted();
}

static void Music_Scan(void)
{
    musicUi.sysCount = 0;
    musicUi.fileCount = 0;

    /* Group installed games by system */
    for (int i = 0; i < musicCatalogCount; i++) {
        const MusicGameDef *gd = &musicCatalog[i];
        char soPath[2304];
        snprintf(soPath, sizeof soPath, "%s/%s/%s", GetBaseDirectory(), gd->dir, gd->binary);
        if (!FileExists(soPath)) continue;
        int si = -1;
        for (int s = 0; s < musicUi.sysCount; s++)
            if (!musicUi.sys[s].isFolder && strcmp(musicUi.sys[s].id, gd->sysId) == 0) { si = s; break; }
        if (si < 0 && musicUi.sysCount < 7) {
            si = musicUi.sysCount++;
            musicUi.sys[si] = (MusicSysGroup){ .id = gd->sysId, .name = gd->sysName, .gameCount = 0, .isFolder = false };
        }
        if (si >= 0 && musicUi.sys[si].gameCount < MUSIC_MAX_GAMES)
            musicUi.sys[si].games[musicUi.sys[si].gameCount++] = i;
    }

    /* Optional music/ folder support if files exist */
    char dir[2112];
    snprintf(dir, sizeof dir, "%s/music", GetBaseDirectory());
    if (DirectoryExists(dir)) {
        FilePathList list = LoadDirectoryFiles(dir);
        for (unsigned i = 0; i < list.count && musicUi.fileCount < MUSIC_MAX_FILES; i++) {
            if (DirectoryExists(list.paths[i]) || !Music_IsAudio(list.paths[i])) continue;
            snprintf(musicUi.filePath[musicUi.fileCount], sizeof musicUi.filePath[0], "%s", list.paths[i]);
            snprintf(musicUi.fileName[musicUi.fileCount], sizeof musicUi.fileName[0], "%s", GetFileNameWithoutExt(list.paths[i]));
            musicUi.fileCount++;
        }
        UnloadDirectoryFiles(list);
        for (int i = 1; i < musicUi.fileCount; i++)
            for (int j = i; j > 0 && strcmp(musicUi.fileName[j - 1], musicUi.fileName[j]) > 0; j--) {
                char t[1024];
                snprintf(t, sizeof t, "%s", musicUi.fileName[j]);
                snprintf(musicUi.fileName[j], sizeof musicUi.fileName[0], "%s", musicUi.fileName[j - 1]);
                snprintf(musicUi.fileName[j - 1], sizeof musicUi.fileName[0], "%s", t);
                snprintf(t, sizeof t, "%s", musicUi.filePath[j]);
                snprintf(musicUi.filePath[j], sizeof musicUi.filePath[0], "%s", musicUi.filePath[j - 1]);
                snprintf(musicUi.filePath[j - 1], sizeof musicUi.filePath[0], "%s", t);
            }
        if (musicUi.fileCount > 0 && musicUi.sysCount < 8) {
            int si = musicUi.sysCount++;
            musicUi.sys[si] = (MusicSysGroup){ .id = "files", .name = "Music Folder", .gameCount = 1, .isFolder = true };
        }
    }

    if (musicUi.selSys >= musicUi.sysCount) musicUi.selSys = 0;
    musicUi.selGame = 0;
    musicUi.selTrack = 0;
    musicUi.topGame = 0;
    musicUi.topTrack = 0;
    musicUi.col = MUS_COL_SYS;
}

static int Music_CurrentTrackCount(void)
{
    if (musicUi.selSys < 0 || musicUi.selSys >= musicUi.sysCount) return 0;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (sg->isFolder) return musicUi.fileCount;
    if (musicUi.selGame < 0 || musicUi.selGame >= sg->gameCount) return 0;
    return musicCatalog[sg->games[musicUi.selGame]].trackCount;
}

static void Music_UnloadCovers(void)
{
    for (int i = 0; i < 2; i++) {
        if (musicCovers[i].tex.id) UnloadTexture(musicCovers[i].tex);
        musicCovers[i].tex = (Texture2D){ 0 };
        musicCovers[i].cat = -1;
    }
}

static void Music_Open(void)
{
    Music_Scan();
    Music_UnloadCovers();
    char path[2200], value[16] = "";
    Lang_ConfigPath(path, sizeof path);
    char *text = Cfg_ReadAll(path);
    if (text) Cfg_Get(text, "music_theme", value, sizeof value);
    free(text);
    musicDark = strcmp(value, "black") == 0;
    musicFocus = 0;
    musicControl = 2;
    musicHitN = 0;
    musicUi.open = true;
}

static void Music_Close(void)
{
    Music_Stop();
    Music_UnloadCovers();
    musicHitN = 0;
    musicUi.open = false;
}

static void Music_ToggleTheme(void)
{
    char path[2200];
    Lang_ConfigPath(path, sizeof path);
    if (!Cfg_SaveKey(path, "music_theme", musicDark ? "white" : "black")) {
        Notify_Show("Cannot save music theme", (Texture2D){ 0 }, false);
        return;
    }
    musicDark = !musicDark;
    Sfx_Play(SFX_CLICK);
}

static void Music_TogglePause(void)
{
    if (!musicUi.playing) return;
    musicUi.paused = !musicUi.paused;
    if (musicUi.playingFile) {
        if (musicUi.paused) PauseMusicStream(musicUi.fileMusic);
        else ResumeMusicStream(musicUi.fileMusic);
    } else if (musicUi.streamReady) {
        if (musicUi.paused) PauseAudioStream(musicUi.stream);
        else ResumeAudioStream(musicUi.stream);
    }
}

static int Music_PlayCount(void)
{
    if (!musicUi.playing || musicUi.playSys < 0 || musicUi.playSys >= musicUi.sysCount) return 0;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.playSys];
    if (sg->isFolder) return musicUi.fileCount;
    if (musicUi.playGame < 0 || musicUi.playGame >= sg->gameCount) return 0;
    return musicCatalog[sg->games[musicUi.playGame]].trackCount;
}

static void Music_ResetShuffle(void)
{
    memset(musicVisited, 0, sizeof musicVisited);
    if (musicUi.playing && musicUi.playTrack >= 0 && musicUi.playTrack < MUSIC_MAX_FILES) {
        musicVisited[musicUi.playTrack] = true;
        musicHistory[0] = musicUi.playTrack;
        musicHistN = 1;
        musicHistPos = 0;
    } else musicHistN = musicHistPos = 0;
}

static void Music_BrowsePlaying(void)
{
    if (!musicUi.playing) return;
    if (musicUi.selSys != musicUi.playSys || musicUi.selGame != musicUi.playGame) {
        musicUi.topGame = 0;
        musicUi.topTrack = 0;
    }
    musicUi.selSys = musicUi.playSys;
    musicUi.selGame = musicUi.playGame;
    musicUi.selTrack = musicUi.playTrack;
}

/* dir: -1 previous, +1 next. Automatic changes happen when a track ends. */
static void Music_ChangeTrack(int dir, bool automatic)
{
    int n = Music_PlayCount();
    if (n <= 0) return;
    int cur = musicUi.playTrack, next = -1, hist = -1;
    bool newCycle = false;
    bool again = automatic && musicRepeat == 2;
    if (again) next = cur;
    else if (musicShuffle) {
        if (dir < 0 && musicHistPos > 0) hist = musicHistPos - 1;
        else if (dir > 0 && !automatic && musicHistPos + 1 < musicHistN) hist = musicHistPos + 1;
        if (hist >= 0) next = musicHistory[hist];
        else if (dir > 0 || musicRepeat == 1) {
            int candidates[MUSIC_MAX_FILES], c = 0;
            if (dir > 0)
                for (int i = 0; i < n && i < MUSIC_MAX_FILES; i++)
                    if (!musicVisited[i] && i != cur) candidates[c++] = i;
            if (!c && (!automatic || musicRepeat == 1)) {
                newCycle = true;
                for (int i = 0; i < n && i < MUSIC_MAX_FILES; i++)
                    if (i != cur || n == 1) candidates[c++] = i;
            }
            if (c) next = candidates[GetRandomValue(0, c - 1)];
        }
    } else {
        next = cur + dir;
        if (next < 0 || next >= n) next = musicRepeat == 1 ? (next + n) % n : -1;
    }

    if (next < 0) {
        if (automatic) {
            Music_BrowsePlaying();
            if (musicUi.col == MUS_COL_PLAYER) musicUi.col = MUS_COL_TRACK;
            Music_Stop();
            musicFocus = 0;
            musicHitN = 0;
        }
        return;
    }

    bool sameBrowse = musicUi.col == MUS_COL_PLAYER ||
        (musicUi.selSys == musicUi.playSys && musicUi.selGame == musicUi.playGame);
    if (newCycle) memset(musicVisited, 0, sizeof musicVisited);
    musicInternal = true;
    Music_PlayGameTrack(musicUi.playSys, musicUi.playGame, next);
    musicInternal = false;
    if (!musicUi.playing) {
        if (musicUi.col == MUS_COL_PLAYER) musicUi.col = MUS_COL_TRACK;
        musicHitN = 0;
        return;
    }
    if (musicShuffle && !again) {
        if (hist >= 0) musicHistPos = hist;
        else {
            musicHistN = musicHistPos + 1;
            if (musicHistN >= MUSIC_MAX_FILES) {
                memmove(musicHistory, musicHistory + 1, (MUSIC_MAX_FILES - 1) * sizeof musicHistory[0]);
                musicHistN = MUSIC_MAX_FILES - 1;
            }
            musicHistory[musicHistN++] = next;
            musicHistPos = musicHistN - 1;
        }
    }
    if (sameBrowse) musicUi.selTrack = next;
    if (!automatic) Sfx_Play(SFX_NAVIGATE);
}

static void Music_Activate(int control)
{
    switch (control) {
    case 0: musicShuffle = !musicShuffle; Music_ResetShuffle(); break;
    case 1: Music_ChangeTrack(-1, false); return;
    case 2: Music_TogglePause(); break;
    case 3: Music_ChangeTrack(1, false); return;
    case 4: musicRepeat = (musicRepeat + 1) % 3; break;
    default: return;
    }
    Sfx_Play(SFX_CLICK);
}

static void Music_ShowPlayer(void)
{
    if (!musicUi.playing) return;
    Music_BrowsePlaying();
    musicUi.col = MUS_COL_PLAYER;
    musicFocus = 0;
    musicControl = 2;
    musicHitN = 0;
}

static void Music_SelectTrack(int track)
{
    bool same = musicUi.playing && musicUi.playSys == musicUi.selSys &&
                musicUi.playGame == musicUi.selGame && musicUi.playTrack == track;
    if (!same) Music_PlayGameTrack(musicUi.selSys, musicUi.selGame, track);
    if (musicUi.playing && musicUi.playSys == musicUi.selSys &&
        musicUi.playGame == musicUi.selGame && musicUi.playTrack == track) Music_ShowPlayer();
    Sfx_Play(SFX_CLICK);
}

static void Music_SelectSystem(int i)
{
    if (i != musicUi.selSys) {
        musicUi.selSys = i;
        musicUi.selGame = musicUi.selTrack = 0;
        musicUi.topGame = musicUi.topTrack = 0;
    }
}

static void Music_Forward(void)
{
    if (musicUi.sysCount == 0) return;
    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (musicUi.col == MUS_COL_SYS)
        musicUi.col = sg->isFolder ? MUS_COL_TRACK : MUS_COL_GAME;
    else if (musicUi.col == MUS_COL_GAME && Music_CurrentTrackCount() > 0)
        musicUi.col = MUS_COL_TRACK;
    else if (musicUi.col == MUS_COL_TRACK && musicUi.playing)
        Music_ShowPlayer();
    else return;
    musicFocus = 0;
    musicHitN = 0;
    Sfx_Play(SFX_CLICK);
}

static void Music_Back(void)
{
    musicHitN = 0;
    Sfx_Play(SFX_SIDE_BACK);
    if (musicFocus) { musicFocus = 0; return; }
    if (musicUi.sysCount == 0 || musicUi.col == MUS_COL_SYS) { Music_Close(); return; }
    if (musicUi.col == MUS_COL_PLAYER) {
        Music_BrowsePlaying();
        musicUi.col = MUS_COL_TRACK;
        return;
    }
    if (musicUi.col == MUS_COL_TRACK && !musicUi.sys[musicUi.selSys].isFolder)
        musicUi.col = MUS_COL_GAME;
    else musicUi.col = MUS_COL_SYS;
}

static void Music_Click(void)
{
    Vector2 m = GetMousePosition();
    for (int i = 0; i < musicHitN; i++) {
        if (!CheckCollisionPointRec(m, musicHits[i].r)) continue;
        int action = musicHits[i].action, v = musicHits[i].value;
        Rectangle r = musicHits[i].r;
        musicFocus = 0;
        switch (action) {
        case MA_BACK: Music_Back(); break;
        case MA_THEME: Music_ToggleTheme(); break;
        case MA_SYS:
            Music_SelectSystem(v);
            musicUi.col = MUS_COL_SYS;
            Music_Forward();
            break;
        case MA_GAME:
            if (musicUi.selGame != v) { musicUi.selTrack = 0; musicUi.topTrack = 0; }
            musicUi.selGame = v;
            musicUi.col = MUS_COL_GAME;
            Music_Forward();
            break;
        case MA_TRACK:
            musicUi.selTrack = v;
            Music_SelectTrack(v);
            break;
        case MA_PLAYER: Music_ShowPlayer(); Sfx_Play(SFX_CLICK); break;
        case MA_CONTROL: musicControl = v; Music_Activate(v); break;
        case MA_PROGRESS: {
            float frac = Clamp((m.x - r.x) / r.width, 0.0f, 0.999f);
            if (musicUi.playingFile)
                SeekMusicStream(musicUi.fileMusic, frac * GetMusicTimeLength(musicUi.fileMusic));
            else if (musicPcmLen)
                Music_SeekFrames((size_t)(frac * (float)musicPcmLen));
            musicFocus = 3;
            break;
        }
        }
        return;
    }
}

static void Music_Input(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    bool prevTr = IsKeyPressed(KEY_PAGE_UP) || IsKeyPressed(KEY_COMMA)
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_TRIGGER_1));
    bool nextTr = IsKeyPressed(KEY_PAGE_DOWN) || IsKeyPressed(KEY_PERIOD)
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1));
    if (prevTr) { Music_ChangeTrack(-1, false); return; }
    if (nextTr) { Music_ChangeTrack(1, false); return; }
    if (IsKeyPressed(KEY_T)) { Music_ToggleTheme(); return; }
    if (IsKeyPressed(KEY_SPACE) && musicUi.playing) { Music_Activate(2); return; }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { Music_Click(); return; }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        Vector2 m = GetMousePosition();
        for (int i = 0; i < musicHitN; i++) {
            if (musicHits[i].action != MA_PROGRESS) continue;
            Rectangle r = musicHits[i].r;
            if (m.x < r.x - 8 || m.x > r.x + r.width + 8) continue;
            float frac = Clamp((m.x - r.x) / r.width, 0.0f, 0.999f);
            if (musicUi.playingFile)
                SeekMusicStream(musicUi.fileMusic, frac * GetMusicTimeLength(musicUi.fileMusic));
            else if (musicPcmLen)
                Music_SeekFrames((size_t)(frac * (float)musicPcmLen));
            break;
        }
    }

    ok = ok || IsKeyPressed(KEY_ENTER);
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    if (back) { Music_Back(); return; }

    if (musicFocus == 1) {
        if (ok) Music_ToggleTheme();
        else if (down) { musicFocus = (musicUi.col == MUS_COL_PLAYER && musicUi.playing) ? 3 : 0; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicFocus == 3) {
        double now = musicUi.playingFile ? GetMusicTimePlayed(musicUi.fileMusic) : Music_LiveElapsed();
        if (left) Music_SeekSeconds(now - 5.0);
        else if (right) Music_SeekSeconds(now + 5.0);
        else if (down) { musicFocus = 0; Sfx_Play(SFX_NAVIGATE); }
        else if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicFocus == 2) {
        if (ok && musicUi.playing) { Music_ShowPlayer(); Sfx_Play(SFX_CLICK); }
        else if (up || !musicUi.playing) { musicFocus = 0; Sfx_Play(SFX_NAVIGATE); }
        return;
    }

    if (musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        if (left && musicControl > 0) { musicControl--; Sfx_Play(SFX_NAVIGATE); }
        if (right && musicControl < 4) { musicControl++; Sfx_Play(SFX_NAVIGATE); }
        if (up) { musicFocus = 3; Sfx_Play(SFX_NAVIGATE); }
        else if (ok) Music_Activate(musicControl);
        return;
    }
    if (musicUi.sysCount == 0) {
        if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        return;
    }

    const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
    if (musicUi.col != MUS_COL_SYS) {
        if (left) {
            musicUi.col = musicUi.col == MUS_COL_TRACK && !sg->isFolder ? MUS_COL_GAME : MUS_COL_SYS;
            musicHitN = 0;
            Sfx_Play(SFX_NAVIGATE);
            return;
        }
        if (right) { Music_Forward(); return; }
    }
    if (ok) {
        if (musicUi.col == MUS_COL_TRACK) {
            if (Music_CurrentTrackCount() > 0) Music_SelectTrack(musicUi.selTrack);
        } else Music_Forward();
        return;
    }

    int move = down ? 1 : up ? -1 : 0;
    if (musicUi.col == MUS_COL_SYS && (left || right)) move = right ? 1 : -1;
    float wheel = GetMouseWheelMove();
    if (!move && wheel != 0.0f) move = wheel < 0.0f ? 1 : -1;
    if (!move) return;

    int *sel = musicUi.col == MUS_COL_SYS ? &musicUi.selSys :
               musicUi.col == MUS_COL_GAME ? &musicUi.selGame : &musicUi.selTrack;
    int n = musicUi.col == MUS_COL_SYS ? musicUi.sysCount :
            musicUi.col == MUS_COL_GAME ? sg->gameCount : Music_CurrentTrackCount();
    int next = *sel + move;
    if (next < 0 || next >= n) {
        if (wheel != 0.0f) return;
        if (up) { musicFocus = 1; Sfx_Play(SFX_NAVIGATE); }
        else if (down && musicUi.playing) { musicFocus = 2; Sfx_Play(SFX_NAVIGATE); }
        return;
    }
    if (musicUi.col == MUS_COL_SYS) Music_SelectSystem(next);
    else {
        *sel = next;
        if (musicUi.col == MUS_COL_GAME) { musicUi.selTrack = 0; musicUi.topTrack = 0; }
    }
    Sfx_Play(SFX_NAVIGATE);
}

/* Once a frame: step live game module and feed its AudioStream (or update file Music stream). */
static void Music_Update(void)
{
    if (!musicUi.playing) return;
    if (musicUi.playingFile) {
        UpdateMusicStream(musicUi.fileMusic);
        if (!musicUi.paused && GetMusicTimePlayed(musicUi.fileMusic) >= GetMusicTimeLength(musicUi.fileMusic) - 0.05f)
            Music_ChangeTrack(1, true);
        return;
    }

    if (!musicUi.streamReady) return;
    Music_RenderChunk();
    if (musicUi.paused) return;
    Music_FeedPcm();
    if (musicRenderDone && musicPcmLen > 0) {
        size_t queued = AudioQueue_Count(&musicAudio);
        size_t played = musicPcmWritten > queued ? musicPcmWritten - queued : 0;
        if (played + (size_t)(0.05 * MUSIC_SAMPLE_RATE) >= musicPcmLen && musicPcmPos >= musicPcmLen) {
            if (musicRepeat == 2) Music_SeekFrames(0);
            else Music_ChangeTrack(1, true);
        }
    }
}

static void Music_Spectrum(void)
{
    static float re[MUSIC_FFT], im[MUSIC_FFT];
    unsigned p = atomic_load_explicit(&musicRingPos, memory_order_relaxed);
    for (int i = 0; i < MUSIC_FFT; i++) {
        float w = 0.5f - 0.5f * cosf(2.0f * PI * (float)i / (float)(MUSIC_FFT - 1));
        re[i] = musicRing[(p + (unsigned)i) % MUSIC_FFT] * w;
        im[i] = 0.0f;
    }
    for (int i = 1, j = 0; i < MUSIC_FFT; i++) {
        int bit = MUSIC_FFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= MUSIC_FFT; len <<= 1) {
        float ang = -2.0f * PI / (float)len;
        for (int i = 0; i < MUSIC_FFT; i += len)
            for (int k = 0; k < len / 2; k++) {
                float c = cosf(ang * (float)k), s = sinf(ang * (float)k);
                float xr = re[i + k + len / 2] * c - im[i + k + len / 2] * s;
                float xi = re[i + k + len / 2] * s + im[i + k + len / 2] * c;
                re[i + k + len / 2] = re[i + k] - xr;
                im[i + k + len / 2] = im[i + k] - xi;
                re[i + k] += xr;
                im[i + k] += xi;
            }
    }
    for (int b = 0; b < MUSIC_BANDS; b++) {
        int lo = (int)powf((float)(MUSIC_FFT / 2), (float)b / MUSIC_BANDS);
        int hi = (int)powf((float)(MUSIC_FFT / 2), (float)(b + 1) / MUSIC_BANDS);
        if (hi <= lo) hi = lo + 1;
        float sum = 0.0f, peak = 0.0f;
        for (int k = lo; k < hi && k < MUSIC_FFT / 2; k++) {
            float m = sqrtf(re[k] * re[k] + im[k] * im[k]);
            sum += m;
            peak = fmaxf(peak, m);
        }
        float amp = fmaxf(sum / (float)(hi - lo), peak * 0.65f);
        float v = (musicUi.playing && !musicUi.paused) ? sqrtf(Clamp(amp / 12.0f, 0.0f, 1.0f)) : 0.0f;
        v = Clamp(v, 0.0f, 1.0f);
        musicBand[b] = v > musicBand[b] ? v : musicBand[b] * 0.85f;
    }
}

static Color Music_Gray(int v)
{
    unsigned char c = (unsigned char)(musicDark ? 255 - v : v);
    return (Color){ c, c, c, 255 };
}

static void Music_Hit(Rectangle r, int action, int value)
{
    if (musicHitN < (int)(sizeof musicHits / sizeof musicHits[0])) {
        musicHits[musicHitN].r = r;
        musicHits[musicHitN].action = action;
        musicHits[musicHitN].value = value;
        musicHitN++;
    }
}

/* align: 0 left, 1 center, 2 right. y is the vertical center. */
static void Music_Text(Font f, const char *s, float x, float y, float size, float maxW, int align, Color c)
{
    float w = MeasureTextEx(f, s, size, 0.0f).x;
    if (maxW > 0.0f && w > maxW) {
        size *= maxW / w;
        w = maxW;
    }
    if (align == 1) x -= w * 0.5f;
    else if (align == 2) x -= w;
    DrawTextEx(f, s, (Vector2){ x, y - size * 0.5f }, size, 0.0f, c);
}

static void Music_Line(Vector2 a, Vector2 b, float thick, Color c)
{
    DrawLineEx(a, b, thick, c);
    DrawCircleV(a, thick * 0.5f, c);
    DrawCircleV(b, thick * 0.5f, c);
}

static void Music_Triangle(Vector2 a, Vector2 b, Vector2 c, Color color)
{
    float cross = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (cross > 0.0f) { Vector2 t = b; b = c; c = t; }
    DrawTriangle(a, b, c, color);
}

static const MusicGameDef *Music_GameAt(int sys, int game)
{
    if (sys < 0 || sys >= musicUi.sysCount) return nullptr;
    const MusicSysGroup *sg = &musicUi.sys[sys];
    if (sg->isFolder || game < 0 || game >= sg->gameCount) return nullptr;
    return &musicCatalog[sg->games[game]];
}

static Texture2D Music_Cover(int slot, const MusicGameDef *gd)
{
    int cat = gd ? (int)(gd - musicCatalog) : -1;
    if (musicCovers[slot].cat != cat) {
        if (musicCovers[slot].tex.id) UnloadTexture(musicCovers[slot].tex);
        musicCovers[slot].tex = (Texture2D){ 0 };
        musicCovers[slot].cat = cat;
        if (gd) {
            const char *rel = nullptr;
            for (int s = 0; s < systemCount && !rel; s++) {
                if (!systems[s].platform || !systems[s].platform->id ||
                    strcmp(systems[s].platform->id, gd->sysId) != 0) continue;
                for (int i = 0; i < *systems[s].gameCount; i++) {
                    const GameEntry *g = &systems[s].games[i];
                    if (g->dir && strcmp(g->dir, gd->dir) == 0 && g->boxartPath && g->boxartPath[0]) {
                        rel = g->boxartPath;
                        break;
                    }
                }
            }
            char path[2304];
            if (rel) snprintf(path, sizeof path, "%s/%s", GetBaseDirectory(), rel);
            else snprintf(path, sizeof path, "%s/%s/%s.png", GetBaseDirectory(), gd->dir, GetFileName(gd->dir));
            Image img = LoadBoxartImage(path);
            if (img.data) {
                musicCovers[slot].tex = LoadTextureFromImage(img);
                UnloadImage(img);
                if (musicCovers[slot].tex.id) SetTextureFilter(musicCovers[slot].tex, TEXTURE_FILTER_BILINEAR);
            }
        }
    }
    return musicCovers[slot].tex;
}

static Rectangle Music_DrawCover(int slot, const MusicGameDef *gd, Rectangle box, int align)
{
    Texture2D t = Music_Cover(slot, gd);
    if (!t.id || t.width <= 0 || t.height <= 0) return (Rectangle){ box.x, box.y, 0, 0 };
    float scale = fminf(box.width / (float)t.width, box.height / (float)t.height);
    float w = (float)t.width * scale, h = (float)t.height * scale;
    Rectangle dst = { box.x + (box.width - w) * (float)align * 0.5f, box.y + (box.height - h) * 0.5f, w, h };
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height }, dst, (Vector2){ 0 }, 0.0f, WHITE);
    return dst;
}

static void Music_Icon(int control, Vector2 p, float k)
{
    Color fg = Music_Gray(0), bg = Music_Gray(255);
    float t = fmaxf(2.0f, k * 0.20f);
#define MP(a, b) ((Vector2){ p.x + (a) * k, p.y + (b) * k })
    if (control == 1 || control == 3) {
        float d = control == 1 ? -1.0f : 1.0f;
        Music_Triangle(MP(-1.35f * d, -0.85f), MP(-1.35f * d, 0.85f), MP(0.0f, 0.0f), fg);
        Music_Triangle(MP(0.0f, -0.85f), MP(0.0f, 0.85f), MP(1.35f * d, 0.0f), fg);
    } else if (control == 2) {
        DrawCircleV(p, k * 3.25f, fg);
        if (musicUi.paused || !musicUi.playing) {
            Music_Triangle(MP(-0.65f, -1.15f), MP(-0.65f, 1.15f), MP(1.25f, 0.0f), bg);
        } else {
            DrawRectangleRec((Rectangle){ p.x - k * 0.85f, p.y - k, k * 0.55f, k * 2.0f }, bg);
            DrawRectangleRec((Rectangle){ p.x + k * 0.30f, p.y - k, k * 0.55f, k * 2.0f }, bg);
        }
    } else if (control == 0) {
        Color c = musicShuffle ? fg : Music_Gray(155);
        Music_Line(MP(-1.35f, -0.65f), MP(-0.65f, -0.65f), t, c);
        Music_Line(MP(-0.65f, -0.65f), MP(0.45f, 0.65f), t, c);
        Music_Line(MP(0.45f, 0.65f), MP(1.0f, 0.65f), t, c);
        Music_Line(MP(-1.35f, 0.65f), MP(-0.65f, 0.65f), t, c);
        Music_Line(MP(-0.65f, 0.65f), MP(0.45f, -0.65f), t, c);
        Music_Line(MP(0.45f, -0.65f), MP(1.0f, -0.65f), t, c);
        Music_Triangle(MP(0.85f, -1.10f), MP(0.85f, -0.20f), MP(1.50f, -0.65f), c);
        Music_Triangle(MP(0.85f, 0.20f), MP(0.85f, 1.10f), MP(1.50f, 0.65f), c);
        if (musicShuffle) DrawCircleV(MP(0, 1.65f), fmaxf(2.0f, k * 0.14f), fg);
    } else if (control == 4) {
        Color c = musicRepeat ? fg : Music_Gray(155);
        Music_Line(MP(-1.15f, -0.10f), MP(-1.15f, -0.65f), t, c);
        Music_Line(MP(-1.15f, -0.65f), MP(0.85f, -0.65f), t, c);
        Music_Triangle(MP(0.70f, -1.10f), MP(0.70f, -0.20f), MP(1.35f, -0.65f), c);
        Music_Line(MP(1.15f, 0.10f), MP(1.15f, 0.65f), t, c);
        Music_Line(MP(1.15f, 0.65f), MP(-0.85f, 0.65f), t, c);
        Music_Triangle(MP(-0.70f, 0.20f), MP(-0.70f, 1.10f), MP(-1.35f, 0.65f), c);
        if (musicRepeat) DrawCircleV(MP(0, 1.65f), fmaxf(2.0f, k * 0.14f), fg);
    }
#undef MP
}

static const char *Music_Time(double seconds)
{
    int s = seconds > 0 ? (int)seconds : 0;
    return TextFormat("%d:%02d", s / 60, s % 60);
}

static void Music_DrawPlayer(Font f, float x, float w, float sh)
{
    Color fg = Music_Gray(0), bg = Music_Gray(255), mid = Music_Gray(95);
    const MusicGameDef *gd = Music_GameAt(musicUi.playSys, musicUi.playGame);
    const char *song = gd ? gd->tracks[musicUi.playTrack].name : musicUi.nowTitle;
    const char *game = gd ? gd->title : "Music Folder";
    const char *sub = gd ? TextFormat("%s  /  %s", gd->title, gd->sysName) : game;

    Texture2D cover = Music_Cover(0, gd);
    float coverH = sh * 0.25f;
    float coverW = 0.0f;
    if (cover.id && cover.height > 0) {
        coverW = coverH * (float)cover.width / (float)cover.height;
        if (coverW > w * 0.36f) coverW = w * 0.36f;
    }
    float gap = coverW > 0.0f ? sh * 0.045f : 0.0f;
    float maxText = w - coverW - gap;
    float titleSize = sh * 0.060f, subSize = sh * 0.028f;
    float textW = fmaxf(MeasureTextEx(f, song, titleSize, 0).x, MeasureTextEx(f, sub, subSize, 0).x);
    textW = fminf(textW, maxText);
    float start = x + (w - coverW - gap - textW) * 0.5f;
    float cy = sh * 0.265f;
    if (coverW > 0.0f)
        Music_DrawCover(0, gd, (Rectangle){ start, cy - coverH * 0.5f, coverW, coverH }, 1);
    Music_Text(f, song, start + coverW + gap, cy - sh * 0.025f, titleSize, textW, 0, fg);
    Music_Text(f, sub, start + coverW + gap, cy + sh * 0.040f, subSize, textW, 0, mid);

    Music_Spectrum();
    float bottom = sh * 0.575f, maxH = sh * 0.155f;
    float step = w / (float)MUSIC_BANDS;
    float bw = fminf(step * 0.52f, sh * 0.018f);
    bw = fmaxf(2.0f, bw);
    for (int b = 0; b < MUSIC_BANDS; b++) {
        float h = fmaxf(bw, musicBand[b] * maxH);
        DrawRectangleRounded((Rectangle){ x + ((float)b + 0.5f) * step - bw * 0.5f,
                                          bottom - h, bw, h }, 1.0f, 12, fg);
    }

    double elapsed;
    double length = 0;
    if (musicUi.playingFile) {
        elapsed = GetMusicTimePlayed(musicUi.fileMusic);
        length = GetMusicTimeLength(musicUi.fileMusic);
    } else {
        elapsed = Music_LiveElapsed();
        if (musicRenderDone) length = (double)musicPcmLen / MUSIC_SAMPLE_RATE;
    }
    float frac = length > 0 ? Clamp((float)(elapsed / length), 0.0f, 1.0f) : 0.0f;
    float py = sh * 0.640f, ph = fmaxf(3.0f, sh * 0.008f);
    DrawRectangleRounded((Rectangle){ x, py - ph * 0.5f, w, ph }, 1.0f, 8, Music_Gray(190));
    if (frac > 0.0f)
        DrawRectangleRounded((Rectangle){ x, py - ph * 0.5f, fmaxf(ph, w * frac), ph }, 1.0f, 8, fg);
    DrawCircleV((Vector2){ x + w * frac, py }, sh * 0.017f, fg);
    Music_Hit((Rectangle){ x, py - sh * 0.025f, w, sh * 0.05f }, MA_PROGRESS, 0);
    if (musicFocus == 3)
        DrawCircleLinesV((Vector2){ x + w * frac, py }, sh * 0.024f, fg);
    Music_Text(f, Music_Time(elapsed), x, sh * 0.680f, sh * 0.022f, w * 0.3f, 0, mid);
    if (length > 0)
        Music_Text(f, Music_Time(length), x + w, sh * 0.680f, sh * 0.022f, w * 0.3f, 2, mid);

    float k = fminf(sh * 0.026f, w * 0.019f);
    float controlY = sh * 0.795f;
    for (int i = 0; i < 5; i++) {
        Vector2 p = { x + w * (0.5f + (float)(i - 2) * 0.17f), controlY };
        float radius = i == 2 ? k * 3.25f : k * 1.9f;
        if (musicFocus == 0 && musicControl == i) {
            float ring = fmaxf(2.0f, sh * 0.0028f);
            DrawCircleV(p, radius + sh * 0.012f + ring, fg);
            DrawCircleV(p, radius + sh * 0.012f, bg);
        }
        Music_Icon(i, p, k);
        if (i == 4 && musicRepeat == 2)
            Music_Text(f, "1", p.x, p.y, k * 0.85f, k, 1, fg);
        Music_Hit((Rectangle){ p.x - radius, p.y - radius, radius * 2, radius * 2 }, MA_CONTROL, i);
    }
    const char *state = musicRepeat == 2 ? "Repeat one" : musicRepeat == 1 ? "Repeat all" : "";
    if (musicShuffle)
        Music_Text(f, musicRepeat ? TextFormat("Shuffle  /  %s", state) : "Shuffle",
                   x + w * 0.5f, sh * 0.905f, sh * 0.021f, w, 1, mid);
    else if (musicRepeat)
        Music_Text(f, state, x + w * 0.5f, sh * 0.905f, sh * 0.021f, w, 1, mid);
}

static void Music_Draw(Font f, float sw, float sh)
{
    musicHitN = 0;
    Color fg = Music_Gray(0), bg = Music_Gray(255), mid = Music_Gray(95);
    DrawRectangle(0, 0, (int)sw, (int)sh, bg);
    float w = fminf(sw * 0.86f, sh * 1.52f);
    float x = (sw - w) * 0.5f;

    const char *heading = "Music";
    Music_Text(f, heading, x, sh * 0.065f, sh * 0.040f, w * 0.4f, 0, fg);
    if (musicUi.col != MUS_COL_SYS && musicUi.sysCount > 0) {
        float hw = MeasureTextEx(f, heading, sh * 0.040f, 0).x;
        const MusicSysGroup *cur = &musicUi.sys[musicUi.selSys];
        const MusicGameDef *g = Music_GameAt(musicUi.selSys, musicUi.selGame);
        char crumb[320];
        if (g && musicUi.col == MUS_COL_TRACK) snprintf(crumb, sizeof crumb, "/  %s  /  %s", cur->name, g->title);
        else if (musicUi.col == MUS_COL_PLAYER) snprintf(crumb, sizeof crumb, "/  Now playing");
        else snprintf(crumb, sizeof crumb, "/  %s", cur->name);
        Music_Text(f, crumb, x + hw + sh * 0.018f, sh * 0.068f, sh * 0.026f, w * 0.62f - hw, 0, mid);
    }
    Music_Hit((Rectangle){ x, sh * 0.035f, w * 0.6f, sh * 0.06f }, MA_BACK, 0);

    float th = sh * 0.032f, tw = th * 1.85f;
    Rectangle toggle = { x + w - tw, sh * 0.065f - th * 0.5f, tw, th };
    DrawRectangleRounded(toggle, 1.0f, 16, fg);
    DrawRectangleRounded((Rectangle){ toggle.x + 2, toggle.y + 2, tw - 4, th - 4 }, 1.0f, 16, bg);
    float knob = th * 0.5f - fmaxf(3.0f, th * 0.18f);
    DrawCircleV((Vector2){ musicDark ? toggle.x + tw - th * 0.5f : toggle.x + th * 0.5f,
                           sh * 0.065f }, knob, fg);
    const char *theme = musicDark ? "Black theme" : "White theme";
    float themeSize = sh * 0.023f;
    float themeW = MeasureTextEx(f, theme, themeSize, 0).x;
    Music_Text(f, theme, toggle.x - sh * 0.015f, sh * 0.065f, themeSize, 0, 2, fg);
    Rectangle themeHit = { toggle.x - themeW - sh * 0.030f, sh * 0.035f,
                           tw + themeW + sh * 0.045f, sh * 0.060f };
    if (musicFocus == 1)
        DrawRectangleRoundedLinesEx(themeHit, 0.5f, 12, fmaxf(2.0f, sh * 0.0025f), fg);
    Music_Hit(themeHit, MA_THEME, 0);
    DrawLineEx((Vector2){ x, sh * 0.115f }, (Vector2){ x + w, sh * 0.115f }, 1.0f, Music_Gray(215));

    const char *hint = "Left/Right choose    A open    B back";
    if (musicUi.sysCount == 0) {
        Music_Text(f, "No installed games with music tracks found.", sw * 0.5f, sh * 0.45f, sh * 0.03f, w, 1, mid);
        Music_Text(f, "B back", sw * 0.5f, sh * 0.955f, sh * 0.021f, w, 1, mid);
        return;
    }

    if (musicUi.col == MUS_COL_PLAYER && musicUi.playing) {
        Music_DrawPlayer(f, x, w, sh);
        hint = "Left/Right choose    A select    L/R prev / next track    Up theme    B back";
    } else {
        if (musicUi.col == MUS_COL_SYS) {
            float centerY = musicUi.playing ? sh * 0.46f : sh * 0.50f;
            Music_Text(f, "Choose a system", sw * 0.5f, centerY - sh * 0.25f, sh * 0.050f, w, 1, fg);
            int perRow = musicUi.sysCount < 4 ? musicUi.sysCount : 4;
            int rows = (musicUi.sysCount + perRow - 1) / perRow;
            float gap = sh * 0.028f;
            float tileW = fminf(sh * 0.34f, (w - gap * (float)(perRow - 1)) / (float)perRow);
            float tileH = rows == 1 ? fminf(sh * 0.30f, tileW * 0.95f) : sh * 0.23f;
            float top = centerY + sh * 0.04f - ((float)rows * tileH + (float)(rows - 1) * gap) * 0.5f;
            for (int i = 0; i < musicUi.sysCount; i++) {
                int row = i / perRow, col = i % perRow;
                int inRow = musicUi.sysCount - row * perRow;
                if (inRow > perRow) inRow = perRow;
                float rowW = (float)inRow * tileW + (float)(inRow - 1) * gap;
                Rectangle r = { (sw - rowW) * 0.5f + (float)col * (tileW + gap),
                                top + (float)row * (tileH + gap), tileW, tileH };
                bool active = i == musicUi.selSys;
                if (active) {
                    DrawRectangleRounded(r, 0.10f, 12, fg);
                    if (musicFocus != 0) {
                        float e = fmaxf(2.0f, sh * 0.003f);
                        DrawRectangleRounded((Rectangle){ r.x + e, r.y + e, r.width - 2*e, r.height - 2*e },
                                             0.10f, 12, bg);
                    }
                }
                Color ink = active && musicFocus == 0 ? bg : fg;
                const MusicSysGroup *s = &musicUi.sys[i];
                Music_Text(f, s->name, r.x + r.width * 0.5f, r.y + r.height * 0.43f,
                           fminf(sh * 0.075f, tileW * 0.24f), r.width * 0.85f, 1, ink);
                const char *count = s->isFolder ? TextFormat("%d tracks", musicUi.fileCount)
                                                : TextFormat("%d games", s->gameCount);
                Music_Text(f, count, r.x + r.width * 0.5f, r.y + r.height * 0.65f,
                           sh * 0.024f, r.width * 0.85f, 1,
                           active && musicFocus == 0 ? Music_Gray(255) : mid);
                Music_Hit(r, MA_SYS, i);
            }
        } else {
            bool tracks = musicUi.col == MUS_COL_TRACK;
            const MusicSysGroup *sg = &musicUi.sys[musicUi.selSys];
            const MusicGameDef *gd = Music_GameAt(musicUi.selSys, musicUi.selGame);
            float listW = w * 0.56f;
            float rightX = x + w * 0.62f, rightW = w * 0.38f;
            Music_Text(f, tracks ? "Tracks" : "Games", x, sh * 0.165f, sh * 0.040f, listW, 0, fg);

            int n = tracks ? Music_CurrentTrackCount() : sg->gameCount;
            int sel = tracks ? musicUi.selTrack : musicUi.selGame;
            int *top = tracks ? &musicUi.topTrack : &musicUi.topGame;
            float listY = sh * 0.215f;
            float listH = (musicUi.playing ? sh * 0.625f : sh * 0.705f);
            float rowH = sh * 0.070f;
            int visible = (int)(listH / rowH);
            if (visible < 1) visible = 1;
            if (sel < *top) *top = sel;
            if (sel >= *top + visible) *top = sel - visible + 1;
            if (*top < 0) *top = 0;

            for (int i = *top; i < n && i < *top + visible; i++) {
                Rectangle r = { x, listY + (float)(i - *top) * rowH, listW, rowH - sh * 0.008f };
                bool active = i == sel;
                bool inverse = active && musicFocus == 0;
                if (inverse) DrawRectangleRounded(r, 0.22f, 12, fg);
                else if (active) DrawRectangleRoundedLinesEx(r, 0.22f, 12, fmaxf(1.0f, sh * 0.002f), fg);
                bool isPlay = musicUi.playing && musicUi.playSys == musicUi.selSys &&
                    (tracks ? musicUi.playTrack == i && (sg->isFolder || musicUi.playGame == musicUi.selGame)
                            : musicUi.playGame == i);
                const char *name;
                const char *extra = "";
                if (tracks) name = sg->isFolder ? musicUi.fileName[i] : gd ? gd->tracks[i].name : "";
                else {
                    const MusicGameDef *g = &musicCatalog[sg->games[i]];
                    name = g->title;
                    extra = TextFormat("%d", g->trackCount);
                }
                Color ink = inverse ? bg : fg;
                float pad = sh * 0.022f, numW = sh * 0.055f;
                float y = r.y + r.height * 0.5f, fs = sh * 0.028f;
                if (isPlay) {
                    float k = sh * 0.009f;
                    Music_Triangle((Vector2){ r.x + pad, y - k }, (Vector2){ r.x + pad, y + k },
                                   (Vector2){ r.x + pad + k * 1.6f, y }, ink);
                } else {
                    char num[16];
                    snprintf(num, sizeof num, "%02d", i + 1);
                    Music_Text(f, num, r.x + pad, y, sh * 0.022f, numW, 0, inverse ? bg : mid);
                }
                Music_Text(f, name, r.x + pad + numW, y, fs, r.width - numW - pad * 2 - sh * 0.055f, 0, ink);
                if (extra[0])
                    Music_Text(f, extra, r.x + r.width - pad, y, sh * 0.022f, sh * 0.05f, 2, inverse ? bg : mid);
                Music_Hit(r, tracks ? MA_TRACK : MA_GAME, i);
            }

            DrawLineEx((Vector2){ x + w * 0.59f, sh * 0.16f },
                       (Vector2){ x + w * 0.59f, listY + listH }, 1.0f, Music_Gray(215));
            float artY = sh * 0.18f;
            float artH = musicUi.playing ? sh * 0.43f : sh * 0.49f;
            Music_DrawCover(0, gd, (Rectangle){ rightX + sh * 0.02f, artY, rightW - sh * 0.04f, artH }, 1);
            float titleY = artY + artH + sh * 0.055f;
            Music_Text(f, gd ? gd->title : "Music Folder", rightX + rightW * 0.5f, titleY,
                       sh * 0.036f, rightW, 1, fg);
            Music_Text(f, TextFormat("%d tracks", Music_CurrentTrackCount()), rightX + rightW * 0.5f,
                       titleY + sh * 0.045f, sh * 0.023f, rightW, 1, mid);
            hint = tracks ? (musicUi.playing ? "Up/Down choose    Left games    Right now playing    A play    B back"
                                            : "Up/Down choose    Left back    A play    B back")
                          : "Up/Down choose    Left systems    Right / A tracks    B back";
        }

        if (musicUi.playing) {
            Rectangle r = { x, sh * 0.855f, w, sh * 0.070f };
            bool active = musicFocus == 2;
            if (active) DrawRectangleRounded(r, 0.25f, 12, fg);
            else DrawLineEx((Vector2){ x, r.y }, (Vector2){ x + w, r.y }, 1.0f, Music_Gray(215));
            Color ink = active ? bg : fg;
            const MusicGameDef *gd = Music_GameAt(musicUi.playSys, musicUi.playGame);
            float pad = sh * 0.012f;
            float art = 0;
            if (gd) {
                Music_DrawCover(1, gd, (Rectangle){ r.x + pad, r.y + pad, r.height * 1.4f, r.height - 2 * pad }, 1);
                art = r.height * 1.4f + pad;
            }
            const char *song = gd ? gd->tracks[musicUi.playTrack].name : musicUi.nowTitle;
            char line[600];
            snprintf(line, sizeof line, "%s   /   %s", song, gd ? gd->title : "Music Folder");
            Music_Text(f, line, r.x + pad + art, r.y + r.height * 0.5f, sh * 0.025f, w * 0.72f - art, 0, ink);
            Music_Text(f, musicUi.paused ? "Paused" : "Now playing", r.x + w - pad, r.y + r.height * 0.5f,
                       sh * 0.023f, w * 0.2f, 2, ink);
            Music_Hit(r, MA_PLAYER, 0);
        }
    }

    if (musicFocus == 1) hint = "A switch black / white theme    Down / B back";
    else if (musicFocus == 2) hint = "A open now playing    Up / B back";
    else if (musicUi.col != MUS_COL_PLAYER) {
        char full[256];
        snprintf(full, sizeof full, "%s    T theme", hint);
        Music_Text(f, full, sw * 0.5f, sh * 0.955f, sh * 0.020f, w, 1, mid);
        return;
    }
    Music_Text(f, hint, sw * 0.5f, sh * 0.955f, sh * 0.020f, w, 1, mid);
}

#endif /* NSO_MUSIC_UI_H */
