/* sfx.h - optional UI sounds from assets/sounds/. Missing files are skipped. */
#ifndef NSO_SFX_H
#define NSO_SFX_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "raylib.h"

typedef enum {
    SFX_NAVIGATE = 0,
    SFX_CLICK,
    SFX_COIN,
    SFX_AUDIO,
    SFX_SNES,
    SFX_NES,
    SFX_GAME_OPEN,     /* opening a game from the grid */
    SFX_REWIND_OPEN,   /* opening the rewind / fast-forward screen */
    SFX_MENU_OPEN,     /* Switch Online Suspend Menu: opening (sliced from the reference clip; not wired over audio.ogg) */
    SFX_MENU_TICK,     /* Suspend Menu: moving the focus (list, slots, sub-screens) */
    SFX_MENU_ENTER,    /* Suspend Menu: stepping into the slot list */
    SFX_SIDE_ENTER,    /* side menu: sliding open (sliced from the Switch Online side-menu reference clip) */
    SFX_SIDE_LEAVE,    /* side menu: closing back to the rail */
    SFX_SIDE_MOVE,     /* side menu / its panel: moving the focus (registered; main.c still plays navigate) */
    SFX_SIDE_ACCEPT,   /* side menu: opening the Settings panel (registered; main.c still plays the click) */
    SFX_SIDE_BACK,     /* side menu: leaving the Settings panel back to the menu */
    SFX_EDGE,          /* blocked movement at the end of a list */
    SFX_COUNT
} SfxId;

void Sfx_Init(void);
void Sfx_Shutdown(void);
void Sfx_Play(SfxId id);
int  Sfx_Has(SfxId id);       /* 1 when the sound is loaded (audio device and file present) */
int  Sfx_Playing(SfxId id);   /* 1 until the whole sound has actually been heard (see Sfx_StillAudible) */
/* A system's open sound, systems/<id>/assets/<id>_open.ogg, loaded on first use (a missing file stays
 * silent). Returns 1 when the sound is loaded, so the caller knows it plays. */
int  Sfx_PlayOpen(const char *systemId);

/* raylib clears "playing" the moment the mixer has handed the LAST frame to the output device, but
 * the device still holds that audio (period buffers + backend latency): the sound is heard for a
 * while after IsSoundPlaying() turns false. So a sound counts as finished only when the mixer is done
 * AND its real length (frames / sample rate) plus the output latency margin has elapsed since the
 * moment it was started. */
#define SFX_OUTPUT_LATENCY_SEC 0.25
int  Sfx_StillAudible(int mixerPlaying, double elapsedSec, double lengthSec);

#endif /* NSO_SFX_H */

#ifdef SFX_IMPLEMENTATION
#ifndef SFX_IMPLEMENTATION_ONCE
#define SFX_IMPLEMENTATION_ONCE

const char *GetDataPath(const char *relativePath);

static Sound sfxSounds[SFX_COUNT];
static bool sfxOwnDevice;
static double sfxStartedAt[SFX_COUNT];   /* GetTime() of the last Sfx_Play, 0 = never */

void Sfx_Init(void)
{
    static const char *const files[SFX_COUNT] = {
        [SFX_NAVIGATE] = "assets/sounds/navigate.ogg",
        [SFX_CLICK]    = "assets/sounds/click.ogg",
        [SFX_COIN]     = "assets/sounds/coin.ogg",
        [SFX_AUDIO]    = "assets/sounds/audio.ogg",
        [SFX_NES]      = "systems/nes/assets/nes_open.ogg",
        [SFX_GAME_OPEN]   = "assets/sounds/game_open.ogg",
        [SFX_REWIND_OPEN] = "assets/sounds/rewind_open.ogg",
        [SFX_MENU_OPEN]   = "assets/sounds/menu_open.ogg",
        [SFX_MENU_TICK]   = "assets/sounds/menu_tick.ogg",
        [SFX_MENU_ENTER]  = "assets/sounds/menu_enter.ogg",
        [SFX_SIDE_ENTER]  = "assets/sounds/side_enter.ogg",
        [SFX_SIDE_LEAVE]  = "assets/sounds/side_leave.ogg",
        [SFX_SIDE_MOVE]   = "assets/sounds/side_nav.ogg",
        [SFX_SIDE_ACCEPT] = "assets/sounds/side_accept.ogg",
        [SFX_SIDE_BACK]   = "assets/sounds/side_back.ogg",
        [SFX_EDGE]        = "assets/sounds/click.ogg",
    };

    if (!IsAudioDeviceReady()) {
        InitAudioDevice();
        sfxOwnDevice = IsAudioDeviceReady();
    }
    if (getenv("NSO_PERF_LOG")) SetMasterVolume(0.0f);   /* tools/perfgate: silent runs */
    if (!IsAudioDeviceReady()) return;

    for (int i = 0; i < SFX_COUNT; i++) {
        if (!files[i]) continue;   /* no sound for this id (e.g. SFX_SNES) */
        const char *path = GetDataPath(files[i]);
        if (!FileExists(path) || DirectoryExists(path)) continue;
        Sound s = LoadSound(path);
        if (IsSoundValid(s)) sfxSounds[i] = s;
    }
}

static struct { char id[32]; Sound sound; bool tried; } sfxOpen[8];

int Sfx_PlayOpen(const char *systemId)
{
    if (!systemId || !systemId[0] || !IsAudioDeviceReady()) return 0;
    for (int i = 0; i < 8; i++) {
        if (sfxOpen[i].tried && strcmp(sfxOpen[i].id, systemId) != 0) continue;
        if (!sfxOpen[i].tried) {
            snprintf(sfxOpen[i].id, sizeof sfxOpen[i].id, "%s", systemId);
            sfxOpen[i].tried = true;
            const char *path = GetDataPath(TextFormat("systems/%s/assets/%s_open.ogg", systemId, systemId));
            if (FileExists(path) && !DirectoryExists(path)) {
                Sound s = LoadSound(path);
                if (IsSoundValid(s)) sfxOpen[i].sound = s;
            }
        }
        if (!IsSoundValid(sfxOpen[i].sound)) return 0;
        PlaySound(sfxOpen[i].sound);
        return 1;
    }
    return 0;
}

void Sfx_Shutdown(void)
{
    for (int i = 0; i < 8; i++) {
        if (IsSoundValid(sfxOpen[i].sound)) UnloadSound(sfxOpen[i].sound);
        sfxOpen[i] = (typeof(sfxOpen[i])){ 0 };
    }
    for (int i = 0; i < SFX_COUNT; i++) {
        if (IsSoundValid(sfxSounds[i])) UnloadSound(sfxSounds[i]);
        sfxSounds[i] = (Sound){ 0 };
    }
    if (sfxOwnDevice) {
        CloseAudioDevice();
        sfxOwnDevice = false;
    }
}

void Sfx_Play(SfxId id)
{
    if ((int)id < 0 || id >= SFX_COUNT) return;
    if (!IsSoundValid(sfxSounds[id])) return;
    if (id == SFX_EDGE) SetSoundPitch(sfxSounds[id], 0.6f);   /* short low thud */
    PlaySound(sfxSounds[id]);
    sfxStartedAt[id] = GetTime() + 1e-9;   /* never exactly 0 */
}

int Sfx_Has(SfxId id)
{
    return (int)id >= 0 && id < SFX_COUNT && IsSoundValid(sfxSounds[id]);
}

int Sfx_StillAudible(int mixerPlaying, double elapsedSec, double lengthSec)
{
    return mixerPlaying || elapsedSec < lengthSec + SFX_OUTPUT_LATENCY_SEC;
}

int Sfx_Playing(SfxId id)
{
    if (!Sfx_Has(id) || sfxStartedAt[id] == 0.0) return 0;
    Sound s = sfxSounds[id];
    double length = s.stream.sampleRate ? (double)s.frameCount / (double)s.stream.sampleRate : 0.0;
    return Sfx_StillAudible(IsSoundPlaying(s), GetTime() - sfxStartedAt[id], length);
}

#endif /* SFX_IMPLEMENTATION_ONCE */
#endif /* SFX_IMPLEMENTATION */
