/* portset.h - per-port settings for the pause-menu page under CRT Geometry
 * (embed.h). The page copies that menu's layout; this file is only the list,
 * values and visibility: one table per port (Starship, SpaghettiKart, sm64ex), picked by
 * the port's save folder. Values live in the port's own CVars (starship.cfg.json,
 * spaghettify.cfg.json) or, for sm64ex, its sm64config.txt variables. */
#ifndef NSO_PORTSET_H
#define NSO_PORTSET_H

#include "lang.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    PORTSET_GROUP = 0,
    PORTSET_BOOL,
    PORTSET_INT,
    PORTSET_FLOAT,
    PORTSET_ENUM,
    PORTSET_ASPECT,   /* writes gAdvancedResolution.AspectRatioX/Y */
    PORTSET_RESET
};

/* Visible if needCvar is NULL, or get_int(needCvar, 0) == needVal.
 * PORTSET_NEED_ADV / _VRES / _PP / _CUSTOM are extra Starship rules (see
 * Portset_Visible). */
#define PORTSET_NEED_ADV    1   /* gAdvancedResolution.Enabled */
#define PORTSET_NEED_VRES   2   /* that, and vertical-resolution toggle */
#define PORTSET_NEED_PP     3   /* that, and pixel-perfect */
#define PORTSET_NEED_CUSTOM 4   /* aspect preset is Custom */
#define PORTSET_NEED_GAME_FPS 5 /* the running module exports nsomod_game_fps */

/* Saved like the other port settings (the port's CVars). Off by default. The name matches
 * SpaghettiKart's existing gNsoShowFps key so a toggle here is the same setting. */
#define PORTSET_CVAR_GAME_FPS "gNsoShowFps"

typedef struct PortsetItem {
    int type;
    int label;              /* StrId; group title or row */
    const char *cvar;
    float min, max, def, step;
    const int *evals;       /* ENUM stored values; NULL => 0..n-1 */
    const int *elabels;     /* StrId per choice; NULL => print the number */
    int nchoice;
    bool restart;
    int need;               /* 0, a PORTSET_NEED_* flag, or 0 with needCvar */
    const char *needCvar;
    int needVal;
} PortsetItem;

typedef struct PortsetTable {
    const char *id;         /* folder name under systems/<system>/ */
    int title;              /* StrId, e.g. "Starship settings" */
    const PortsetItem *items;
    int nitems;
    /* The port's own widescreen switch, NULL = none: on while the aspect setting (Force aspect
     * ratio) is wider than 4:3, which Portset_SetWindow keeps at or below the window's aspect
     * (Portset_SyncWide; SpaghettiKart's gNsoWidescreen, docs/PORT_CONTRACT.md 3). */
    const char *wideCvar;
} PortsetTable;

typedef int (*PortsetGetInt)(const char *name, int def);
typedef float (*PortsetGetFloat)(const char *name, float def);
typedef void (*PortsetSetInt)(const char *name, int val);
typedef void (*PortsetSetFloat)(const char *name, float val);

/* Star Fox 64 / Starship -------------------------------------------------- */

static const int portsetFpsVal[] = { 20, 30, 60, 120, 144, 165, 240, 360 };
static const int portsetFpsLab[] = {
    S_PORTSET_FPS_ORIG, S_PORTSET_FPS_30, S_PORTSET_FPS_60, S_PORTSET_FPS_120,
    S_PORTSET_FPS_144, S_PORTSET_FPS_165, S_PORTSET_FPS_240, S_PORTSET_FPS_360
};
static const int portsetMsaaVal[] = { 1, 2, 4, 8 };
static const int portsetFilterVal[] = { 0, 1, 2 };
static const int portsetFilterLab[] = { S_PORTSET_FILT_3P, S_PORTSET_FILT_LIN, S_PORTSET_FILT_NONE };
/* Old fixed aspect list (always offered 21:9, whatever the window), kept for reference:
static const int portsetAspectLab[] = {
    S_PORTSET_ASP_OFF, S_PORTSET_ASP_CUSTOM, S_PORTSET_ASP_43, S_PORTSET_ASP_169,
    S_PORTSET_ASP_53, S_PORTSET_ASP_1610, S_PORTSET_ASP_219
};
static const float portsetAspectX[] = { 0.f, 12.f, 4.f, 16.f, 5.f, 16.f, 21.f };
static const float portsetAspectY[] = { 0.f, 9.f,  3.f,  9.f,  3.f, 10.f,  9.f };
*/

/* Aspect options (docs/PORT_CONTRACT.md): Off, Custom, then the known ratios that are at or
 * below the NSO window's own aspect, then the window's own ratio if none of them is it (a
 * 1920x1080 window offers 4:3 .. 16:9 and no 21:9; 21:9 shows up only in a 21:9 window).
 * Portset_SetWindow(w, h) rebuilds this when a port starts and when the window is resized;
 * before any window is known only 4:3 (the native N64 picture) is offered. */
typedef struct { float x, y; int label; } PortsetAspect;   /* label < 0: shown as "x:y" */
static const PortsetAspect portsetAspectKnown[] = {        /* candidates, not the offered list */
    { 4.f, 3.f, S_PORTSET_ASP_43 }, { 16.f, 9.f, S_PORTSET_ASP_169 }, { 5.f, 3.f, S_PORTSET_ASP_53 },
    { 16.f, 10.f, S_PORTSET_ASP_1610 }, { 21.f, 9.f, S_PORTSET_ASP_219 },
};
#define PORTSET_ASPECT_KNOWN ((int)(sizeof(portsetAspectKnown) / sizeof(portsetAspectKnown[0])))
#define PORTSET_ASPECT_MAX (2 + PORTSET_ASPECT_KNOWN + 1)
static PortsetAspect portsetAsp[PORTSET_ASPECT_MAX];
static int portsetAspN;
static float portsetWinAspect;   /* NSO window w / h; 0 = not known yet */
static bool portsetHasGameFps;   /* the running module exports nsomod_game_fps (Embed_BindPort) */

/* The settings page can know this cheaply: the port is already running when the page is open. */
static inline void Portset_SetGameFps(bool offered) { portsetHasGameFps = offered; }
static inline bool Portset_HasGameFps(void) { return portsetHasGameFps; }

static inline float Portset_AspectCap(void)
{
    return portsetWinAspect > 0.f ? portsetWinAspect : 4.f / 3.f;
}

static inline int Portset_Gcd(int a, int b)
{
    while (b) { int t = a % b; a = b; b = t; }
    return a;
}

static inline void Portset_SetWindow(int w, int h)
{
    const float eps = 0.01f;
    int n = 0;
    portsetWinAspect = (w > 0 && h > 0) ? (float)w / (float)h : 0.f;
    float cap = Portset_AspectCap();
    portsetAsp[n++] = (PortsetAspect){ 0.f, 0.f, S_PORTSET_ASP_OFF };
    portsetAsp[n++] = (PortsetAspect){ 12.f, 9.f, S_PORTSET_ASP_CUSTOM };
    bool hasWin = false;
    for (int i = 0; i < PORTSET_ASPECT_KNOWN; i++) {
        float r = portsetAspectKnown[i].x / portsetAspectKnown[i].y;
        if (r > cap + eps) continue;
        portsetAsp[n++] = portsetAspectKnown[i];
        if (fabsf(r - cap) <= eps) hasWin = true;
    }
    if (portsetWinAspect > 0.f && !hasWin) {
        int g = Portset_Gcd(w, h);
        portsetAsp[n++] = (PortsetAspect){ (float)(w / g), (float)(h / g), -1 };
    }
    portsetAspN = n;
}

static inline int Portset_AspectCount(void)
{
    if (portsetAspN == 0) Portset_SetWindow(0, 0);
    return portsetAspN;
}

/* Starship's HUD aspect choices (Expand, Custom, 4:3, 16:9, 5:3, 8:5, 21:9) */
static const int portsetHudXY[][2] = { { 0, 0 }, { 1, 1 }, { 4, 3 }, { 16, 9 }, { 5, 3 }, { 8, 5 }, { 21, 9 } };

/* The HUD choice i is offered if it is Expand / Custom or at or below the window's aspect. */
static inline bool Portset_HudAspectOffered(int i)
{
    if (i < 2 || i > 6) return true;
    return (float)portsetHudXY[i][0] / (float)portsetHudXY[i][1] <= Portset_AspectCap() + 0.01f;
}
static const int portsetRadioVal[] = { 0, 1 };
static const int portsetRadioLab[] = { S_PORTSET_RADIO_ORIG, S_PORTSET_RADIO_EXPAND };
static const int portsetHudLab[] = {
    S_PORTSET_HUD_EXPAND, S_PORTSET_ASP_CUSTOM, S_PORTSET_ASP_43, S_PORTSET_ASP_169,
    S_PORTSET_ASP_53, S_PORTSET_ASP_1610, S_PORTSET_ASP_219
};

#define PS_BOOL(lab, cvar, defOn, ...) \
    { PORTSET_BOOL, lab, cvar, 0, 1, (defOn) ? 1.f : 0.f, 1, NULL, NULL, 0, __VA_ARGS__ }
#define PS_NEED_CVAR(cvar, val) 0, cvar, val
#define PS_NEED_FLAG(flag) flag, NULL, 0
#define PS_NONE 0, NULL, 0

static const PortsetItem portsetStarship[] = {
    { PORTSET_GROUP, S_PORTSET_GFX, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_FPS, "gInterpolationFPS", 0, 0, 20, 1,
      portsetFpsVal, portsetFpsLab, 8, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_MSAA, "gMSAAValue", 1, 8, 1, 1,
      portsetMsaaVal, NULL, 4, false, PS_NONE },
    { PORTSET_FLOAT, S_PORTSET_IRES, "gInternalResolution", 0.5f, 2.f, 1.f, 0.05f,
      NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_ADV, "gAdvancedResolution.Enabled", false, false, PS_NONE),
    { PORTSET_ASPECT, S_PORTSET_FORCE_AR, NULL, 0, 0, 0, 1, NULL, NULL, 0,
      false, PS_NEED_FLAG(PORTSET_NEED_ADV) },
    { PORTSET_FLOAT, S_PORTSET_AR_X, "gAdvancedResolution.AspectRatioX", 0.1f, 32.f, 16.f, 0.1f,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_CUSTOM) },
    { PORTSET_FLOAT, S_PORTSET_AR_Y, "gAdvancedResolution.AspectRatioY", 0.1f, 32.f, 9.f, 0.1f,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_CUSTOM) },
    PS_BOOL(S_PORTSET_VRES, "gAdvancedResolution.VerticalResolutionToggle", false, false,
            PS_NEED_FLAG(PORTSET_NEED_ADV)),
    { PORTSET_INT, S_PORTSET_VPIX, "gAdvancedResolution.VerticalPixelCount", 240, 4320, 480, 16,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_ADV) },
    PS_BOOL(S_PORTSET_PP, "gAdvancedResolution.PixelPerfectMode", false, false,
            PS_NEED_FLAG(PORTSET_NEED_VRES)),
    { PORTSET_INT, S_PORTSET_ISCALE, "gAdvancedResolution.IntegerScale.Factor", 1, 8, 1, 1,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_PP) },
    PS_BOOL(S_PORTSET_IFIT, "gAdvancedResolution.IntegerScale.FitAutomatically", false, false,
            PS_NEED_FLAG(PORTSET_NEED_PP)),
    PS_BOOL(S_PORTSET_IBOUND, "gAdvancedResolution.IntegerScale.NeverExceedBounds", true, false,
            PS_NEED_FLAG(PORTSET_NEED_PP)),
    { PORTSET_ENUM, S_PORTSET_FILTER, "gTextureFilter", 0, 2, 0, 1,
      portsetFilterVal, portsetFilterLab, 3, true, PS_NONE },
    PS_BOOL(S_PORTSET_HUDPOINT, "gHUDPointFiltering", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_ALTASSETS, "gEnhancements.Mods.AlternateAssets", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOSTAR, "gDisableStarsInterpolation", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOGAMMA, "gGraphics.GammaMode", false, true, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_GAMEPLAY, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_NOLOD, "gDisableLOD", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_FACES, "gTeamFaces", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_REDRADIO, "gEnemyRedRadio", false, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_COCKPIT, "gCockpitOpacity", 0, 255, 120, 1, NULL, NULL, 0, false, PS_NONE },

    { PORTSET_GROUP, S_PORTSET_FIXES, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_MACBETH, "gMaCameraFix", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_SZACTOR, "gSzActorFix", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_RESTO, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_SZMISSILE, "gSzMissileBug", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_BETABOMB, "gRestoreBetaBombExplosion", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_BETACOIN, "gRestoreBetaCoin", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_BETAGAUGE, "gRestoreBetaBoostGauge", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_HUD, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_GAMEFPS, PORTSET_CVAR_GAME_FPS, false, false, PS_NEED_FLAG(PORTSET_NEED_GAME_FPS)),
    { PORTSET_ENUM, S_PORTSET_RADIO, "gRadioCommBox.Selection", 0, 1, 0, 1,
      portsetRadioVal, portsetRadioLab, 2, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_HUDAR, "gHUDAspectRatio.Selection", 0, 6, 0, 1,
      NULL, portsetHudLab, 7, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_HUDX, "gHUDAspectRatio.X", 1, 100, 1, 1,
      NULL, NULL, 0, false, PS_NEED_CVAR("gHUDAspectRatio.Selection", 1) },
    { PORTSET_INT, S_PORTSET_HUDY, "gHUDAspectRatio.Y", 1, 100, 1, 1,
      NULL, NULL, 0, false, PS_NEED_CVAR("gHUDAspectRatio.Selection", 1) },

    { PORTSET_GROUP, S_PORTSET_CHEATS, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_ILIVES, "gInfiniteLives", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_INVINC, "gInvincible", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_UWINGS, "gUnbreakableWings", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_IBOMBS, "gInfiniteBombs", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_IBOOST, "gInfiniteBoost", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_HYPER, "gHyperLaser", false, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_LASER, "gLaserRangeMult", 15, 800, 100, 5, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_RAPID, "gRapidFire", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_LCHARGE, "gLtoCharge", false, false, PS_NEED_CVAR("gRapidFire", 1)),
    PS_BOOL(S_PORTSET_SELFDE, "gHit64SelfDestruct", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_FALCO, "gHit64FalcoDead", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_SLIPPY, "gHit64SlippyDead", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_PEPPY, "gHit64PeppyDead", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_SCOREED, "gScoreEditor", false, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_SCORE, "gScoreEditValue", 0, 999, 0, 1, NULL, NULL, 0, false,
      PS_NEED_CVAR("gScoreEditor", 1) },

    { PORTSET_GROUP, S_PORTSET_DEV, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_LEVSEL, "gLevelSelector", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_SKIPBR, "gSkipBriefing", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_EXPERT, "gForceExpertMode", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_JUKEBOX, "gSfxJukebox", false, false, PS_NONE),

    { PORTSET_RESET, S_CRT_RESET, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
};

/* Mario Kart 64 / SpaghettiKart ------------------------------------------ */

/* SpaghettiKart's "Original" is 30 (the game's own rate); its slider goes up to 480. */
static const int portsetSkFpsVal[] = { 30, 60, 120, 144, 165, 240, 360 };
static const int portsetSkFpsLab[] = {
    S_PORTSET_FPS_ORIG, S_PORTSET_FPS_60, S_PORTSET_FPS_120,
    S_PORTSET_FPS_144, S_PORTSET_FPS_165, S_PORTSET_FPS_240, S_PORTSET_FPS_360
};
static const int portsetSkStartLab[] = {
    S_PORTSET_START_BOTH, S_PORTSET_START_AUTH, S_PORTSET_START_MENU, S_PORTSET_START_MAIN
};

/* The groups Starship's page has (no Restoration in SpaghettiKart); not its audio, controls,
 * window / renderer / vsync settings, menu look or debug windows. Defaults are the game's own. */
static const PortsetItem portsetSpaghettiKart[] = {
    { PORTSET_GROUP, S_PORTSET_GFX, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_FPS, "gInterpolationFPS", 0, 0, 30, 1,
      portsetSkFpsVal, portsetSkFpsLab, 7, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_MSAA, "gMSAAValue", 1, 8, 1, 1,
      portsetMsaaVal, NULL, 4, false, PS_NONE },
    { PORTSET_FLOAT, S_PORTSET_IRES, "gInternalResolution", 0.5f, 2.f, 1.f, 0.05f,
      NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_ADV, "gAdvancedResolution.Enabled", false, false, PS_NONE),
    { PORTSET_ASPECT, S_PORTSET_FORCE_AR, NULL, 0, 0, 0, 1, NULL, NULL, 0,
      false, PS_NEED_FLAG(PORTSET_NEED_ADV) },
    { PORTSET_FLOAT, S_PORTSET_AR_X, "gAdvancedResolution.AspectRatioX", 0.1f, 32.f, 16.f, 0.1f,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_CUSTOM) },
    { PORTSET_FLOAT, S_PORTSET_AR_Y, "gAdvancedResolution.AspectRatioY", 0.1f, 32.f, 9.f, 0.1f,
      NULL, NULL, 0, false, PS_NEED_FLAG(PORTSET_NEED_CUSTOM) },
    { PORTSET_ENUM, S_PORTSET_FILTER, "gTextureFilter", 0, 2, 0, 1,
      portsetFilterVal, portsetFilterLab, 3, true, PS_NONE },
    PS_BOOL(S_PORTSET_ALTASSETS, "gEnhancements.Mods.AlternateAssets", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOLOD, "gDisableLod", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOCULL, "gNoCulling", false, false, PS_NONE),
    { PORTSET_FLOAT, S_PORTSET_FARFRUST, "gFarFrustrum", 0.f, 10000.f, 10000.f, 100.f,
      NULL, NULL, 0, false, PS_NEED_CVAR("gNoCulling", 1) },

    { PORTSET_GROUP, S_PORTSET_GAMEPLAY, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_STARTUP, "gSkipIntro", 0, 3, 0, 1,
      NULL, portsetSkStartLab, 4, false, PS_NONE },
    PS_BOOL(S_PORTSET_PAKSCREEN, "gControllerPakScreen", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_HARDCPU, "gHarderCPU", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_NORUBBER, "gDisableRubberbanding", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_CUSTOMCC, "gEnableCustomCC", false, false, PS_NONE),
    { PORTSET_FLOAT, S_PORTSET_CCVAL, "gCustomCC", 0.f, 1000.f, 150.f, 10.f,
      NULL, NULL, 0, false, PS_NEED_CVAR("gEnableCustomCC", 1) },
    PS_BOOL(S_PORTSET_LOOKBACK, "gLookBehind", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MPNOCUTS, "gMultiplayerNoFeatureCuts", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_UNIQUECHAR, "gUniqueCharacterSelections", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOITEMBOX, "gDisableItemboxes", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MARTY, "gAllThwompsAreMarty", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_BOMBCHASE, "gAllBombKartsChase", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_GOFISH, "gGoFish", false, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_TRAINS, "gNumTrains", 0, 19, 2, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_CARRIAGES, "gNumCarriages", 0, 74, 5, 1, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_TENDER, "gHasTender", true, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_TRUCKS, "gNumTrucks", 0, 50, 7, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_BUSES, "gNumBuses", 0, 50, 7, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_TANKERS, "gNumTankerTrucks", 0, 50, 7, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_CARS, "gNumCars", 0, 50, 7, 1, NULL, NULL, 0, false, PS_NONE },

    { PORTSET_GROUP, S_PORTSET_FIXES, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_SHELLS, "gShellsShootStraight", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_FIXVIS, "gFixVisuals", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_HUD, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_GAMEFPS, PORTSET_CVAR_GAME_FPS, false, false, PS_NEED_FLAG(PORTSET_NEED_GAME_FPS)),
    PS_BOOL(S_PORTSET_SPEEDO, "gEnableDigitalSpeedometer", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_SKVER, "gShowSpaghettiVersion", true, false, PS_NONE),
    PS_BOOL(S_PORTSET_PORTRAITS, "gBetterResultPortraits", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_CHEATS, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_MOONJUMP, "gEnableMoonJump", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_NOWALL, "gNoWallColision", false, false, PS_NONE),
    { PORTSET_FLOAT, S_PORTSET_MINH, "gMinHeight", -50.f, 50.f, 0.f, 1.f,
      NULL, NULL, 0, false, PS_NEED_CVAR("gNoWallColision", 1) },

    { PORTSET_GROUP, S_PORTSET_DEV, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_DEBUG, "gEnableDebugMode", false, false, PS_NONE),

    { PORTSET_RESET, S_CRT_RESET, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
};

/* sm64ex's own options (src/pc/configfile.c, its options menu): the CVar names are the C variables,
 * read and written by systems/n64/sm64's nsomod_cvar; saved to sm64config.txt in the save folder.
 * Filtering stores 0 nearest, 1 linear (the default), 2 three-point. Defaults are sm64ex's. */
static const int portsetSm64FilterVal[] = { 2, 1, 0 };
static const PortsetItem portsetSm64[] = {
    { PORTSET_GROUP, S_PORTSET_GFX, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_FILTER, "configFiltering", 0, 2, 1, 1,
      portsetSm64FilterVal, portsetFilterLab, 3, true, PS_NONE },
    { PORTSET_GROUP, S_PORTSET_GAMEPLAY, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_SKIPINTRO, "configSkipIntro", false, false, PS_NONE),
    { PORTSET_GROUP, S_PORTSET_AUDIO, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_VOL_MASTER, "configMasterVolume", 0, 127, 127, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_VOL_MUSIC, "configMusicVolume", 0, 127, 127, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_VOL_SFX, "configSfxVolume", 0, 127, 127, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_INT, S_PORTSET_VOL_ENV, "configEnvVolume", 0, 127, 127, 1, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_RESET, S_CRT_RESET, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
};

/* Majora's Mask / 2 Ship 2 Harkinian (its CVars, the names its menu uses) ----- */
static const PortsetItem portsetMm[] = {
    { PORTSET_GROUP, S_PORTSET_GFX, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_FPS, "gInterpolationFPS", 0, 0, 60, 1,   /* Original = the game's 20; at most
                                                                       * the display's refresh (nsomod_present_fps) */
      portsetFpsVal, portsetFpsLab, 8, false, PS_NONE },
    { PORTSET_ENUM, S_PORTSET_FILTER, "gTextureFilter", 0, 2, 0, 1,
      portsetFilterVal, portsetFilterLab, 3, true, PS_NONE },

    { PORTSET_GROUP, S_PORTSET_GAMEPLAY, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_MM_FILESEL, "gEnhancements.Cutscenes.SkipToFileSelect", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_INTROSEQ, "gEnhancements.Cutscenes.SkipIntroSequence", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_FASTTEXT, "gEnhancements.Dialogue.FastText", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_PUTAWAY, "gEnhancements.Player.InstantPutaway", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_DPAD, "gEnhancements.Dpad.DpadEquips", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_AUTOSAVE, "gEnhancements.Saving.Autosave", false, false, PS_NONE),
    { PORTSET_INT, S_PORTSET_MM_AUTOSAVEMIN, "gEnhancements.Saving.AutosaveInterval", 1, 60, 5, 1, NULL, NULL, 0, false,
      PS_NEED_CVAR("gEnhancements.Saving.Autosave", 1) },
    PS_BOOL(S_PORTSET_MM_KAFEI, "gModes.PlayAsKafei", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_MM_MASKS, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_MM_FDANY, "gEnhancements.Masks.FierceDeitysAnywhere", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_BUNNY, "gEnhancements.Masks.PersistentBunnyHood.Enabled", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_SWIM, "gEnhancements.Masks.EquipWhileSwimming", false, false, PS_NONE),

    { PORTSET_GROUP, S_PORTSET_CHEATS, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
    PS_BOOL(S_PORTSET_MM_IHEALTH, "gCheats.InfiniteHealth", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_IMAGIC, "gCheats.InfiniteMagic", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_IRUPEES, "gCheats.InfiniteRupees", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_ICONSUM, "gCheats.InfiniteConsumables", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MOONJUMP, "gCheats.MoonJumpOnL", false, false, PS_NONE),
    PS_BOOL(S_PORTSET_MM_ELEGY, "gCheats.ElegyAnywhere", false, false, PS_NONE),

    { PORTSET_RESET, S_CRT_RESET, NULL, 0, 0, 0, 0, NULL, NULL, 0, false, PS_NONE },
};

static const PortsetTable portsetTables[] = {
    { "starship", S_EMB_PORTSET, portsetStarship, (int)(sizeof(portsetStarship) / sizeof(portsetStarship[0])), NULL },
    { "spaghettikart", S_EMB_PORTSET_SK, portsetSpaghettiKart,
      (int)(sizeof(portsetSpaghettiKart) / sizeof(portsetSpaghettiKart[0])), "gNsoWidescreen" },
    { "sm64ex", S_EMB_PORTSET_SM64, portsetSm64, (int)(sizeof(portsetSm64) / sizeof(portsetSm64[0])), NULL },
    { "mm", S_EMB_PORTSET_MM, portsetMm, (int)(sizeof(portsetMm) / sizeof(portsetMm[0])), NULL },
};

static inline const char *Portset_Basename(const char *path)
{
    const char *s = path ? path : "";
    const char *slash = strrchr(s, '/');
    return slash ? slash + 1 : s;
}

static inline const PortsetTable *Portset_TableForPath(const char *dataPath)
{
    const char *id = Portset_Basename(dataPath);
    for (int i = 0; i < (int)(sizeof(portsetTables) / sizeof(portsetTables[0])); i++)
        if (strcmp(portsetTables[i].id, id) == 0) return &portsetTables[i];
    return NULL;
}

static inline int Portset_AspectPreset(float x, float y)
{
    const float eps = 0.001f;
    if (x <= eps && y <= eps) return 0;
    int n = Portset_AspectCount();
    for (int i = 2; i < n; i++)
        if (fabsf(x - portsetAsp[i].x) < eps && fabsf(y - portsetAsp[i].y) < eps) return i;
    return 1;   /* Custom */
}

static inline bool Portset_Visible(const PortsetTable *t, int i, PortsetGetInt geti, PortsetGetFloat getf)
{
    if (!t || i < 0 || i >= t->nitems || !geti) return false;
    const PortsetItem *it = &t->items[i];
    if (it->needCvar && geti(it->needCvar, 0) != it->needVal) return false;
    int adv = geti("gAdvancedResolution.Enabled", 0);
    int vres = geti("gAdvancedResolution.VerticalResolutionToggle", 0);
    int pp = geti("gAdvancedResolution.PixelPerfectMode", 0);
    if (it->need == PORTSET_NEED_ADV && !adv) return false;
    if (it->need == PORTSET_NEED_VRES && (!adv || !vres)) return false;
    if (it->need == PORTSET_NEED_PP && (!adv || !vres || !pp)) return false;
    if (it->need == PORTSET_NEED_CUSTOM) {
        if (!adv || !getf) return false;
        if (Portset_AspectPreset(getf("gAdvancedResolution.AspectRatioX", 16.f),
                                 getf("gAdvancedResolution.AspectRatioY", 9.f)) != 1)
            return false;
    }
    if (it->need == PORTSET_NEED_GAME_FPS && !portsetHasGameFps) return false;
    /* Internal resolution is disabled in Starship when fixed vertical resolution is on. */
    if (it->cvar && strcmp(it->cvar, "gInternalResolution") == 0 && adv && vres) return false;
    /* Auto-fit hides the integer scale factor (Starship disables it). */
    if (it->cvar && strcmp(it->cvar, "gAdvancedResolution.IntegerScale.Factor") == 0
        && geti("gAdvancedResolution.IntegerScale.FitAutomatically", 0))
        return false;
    return true;
}

/* Selectable rows only (not group headers). */
static inline bool Portset_Selectable(const PortsetItem *it)
{
    return it && it->type != PORTSET_GROUP;
}

static inline int Portset_EnumIndex(const PortsetItem *it, int stored)
{
    if (!it || it->nchoice <= 0) return 0;
    if (it->evals) {
        for (int i = 0; i < it->nchoice; i++)
            if (it->evals[i] == stored) return i;
        return 0;
    }
    if (stored < 0) return 0;
    if (stored >= it->nchoice) return it->nchoice - 1;
    return stored;
}

static inline int Portset_EnumStore(const PortsetItem *it, int index)
{
    if (index < 0) index = 0;
    if (it->nchoice > 0 && index >= it->nchoice) index = it->nchoice - 1;
    return it->evals ? it->evals[index] : index;
}

/* Apply side-effects that are not the CVar itself (HUD aspect fields, radio expand). */
static inline void Portset_SideEffects(const PortsetItem *it, int stored, PortsetSetInt seti)
{
    if (!it || !it->cvar || !seti) return;
    if (strcmp(it->cvar, "gRadioCommBox.Selection") == 0)
        seti("gRadioCommBox.expand", stored == 1 ? 1 : 0);
    if (strcmp(it->cvar, "gHUDAspectRatio.Selection") == 0) {
        seti("gHUDAspectRatio.Enabled", stored == 0 ? 0 : 1);
        if (stored >= 0 && stored <= 6) {
            seti("gHUDAspectRatio.X", portsetHudXY[stored][0] < 1 && stored != 0 ? 1 : portsetHudXY[stored][0]);
            seti("gHUDAspectRatio.Y", portsetHudXY[stored][1] < 1 && stored != 0 ? 1 : portsetHudXY[stored][1]);
        }
    }
}

static inline bool Portset_Step(const PortsetItem *it, int dir,
                                PortsetGetInt geti, PortsetGetFloat getf,
                                PortsetSetInt seti, PortsetSetFloat setf)
{
    if (!it || !dir || it->type == PORTSET_GROUP || it->type == PORTSET_RESET) return false;
    if (it->type == PORTSET_BOOL) {
        int cur = geti(it->cvar, (int)it->def);
        int next = dir > 0 ? 1 : 0;
        if (cur == next) return false;
        seti(it->cvar, next);
        return true;
    }
    if (it->type == PORTSET_ENUM) {
        int cur = Portset_EnumIndex(it, geti(it->cvar, (int)it->def));
        int next = cur + dir;
        if (it->cvar && strcmp(it->cvar, "gHUDAspectRatio.Selection") == 0)   /* skip what the window can't show */
            while (next >= 0 && next < it->nchoice && !Portset_HudAspectOffered(next)) next += dir;
        if (next < 0 || next >= it->nchoice) return false;
        int stored = Portset_EnumStore(it, next);
        seti(it->cvar, stored);
        Portset_SideEffects(it, stored, seti);
        return true;
    }
    if (it->type == PORTSET_ASPECT) {
        int cur = Portset_AspectPreset(getf("gAdvancedResolution.AspectRatioX", 16.f),
                                       getf("gAdvancedResolution.AspectRatioY", 9.f));
        int next = cur + dir;
        if (next < 0 || next >= Portset_AspectCount()) return false;
        setf("gAdvancedResolution.AspectRatioX", portsetAsp[next].x);
        setf("gAdvancedResolution.AspectRatioY", portsetAsp[next].y);
        return true;
    }
    if (it->type == PORTSET_INT) {
        int cur = geti(it->cvar, (int)it->def);
        int step = it->step > 0.f ? (int)(it->step + 0.5f) : 1;
        int next = cur + dir * step;
        int lo = (int)it->min, hi = (int)it->max;
        if (next < lo) next = lo;
        if (next > hi) next = hi;
        if (next == cur) return false;
        seti(it->cvar, next);
        return true;
    }
    if (it->type == PORTSET_FLOAT) {
        float cur = getf(it->cvar, it->def);
        float next = cur + (float)dir * it->step;
        if (next < it->min) next = it->min;
        if (next > it->max) next = it->max;
        if (fabsf(next - cur) < it->step * 0.25f) return false;
        setf(it->cvar, next);
        /* A custom aspect never goes past the window's own (stepping X up, or Y down, stops there). */
        bool isX = strcmp(it->cvar, "gAdvancedResolution.AspectRatioX") == 0;
        bool isY = strcmp(it->cvar, "gAdvancedResolution.AspectRatioY") == 0;
        if (isX || isY) {
            float ax = getf("gAdvancedResolution.AspectRatioX", 16.f), ay = getf("gAdvancedResolution.AspectRatioY", 9.f);
            float cap = Portset_AspectCap();
            if (ay > 0.f && ax / ay > cap + 0.001f) {   /* tenths, rounded toward the window's aspect (no libm) */
                if (isX) setf(it->cvar, (float)(int)(ay * cap * 10.f) / 10.f);
                else setf(it->cvar, (float)((int)(ax / cap * 10.f) + 1) / 10.f);
            }
        }
        return true;
    }
    return false;
}

static inline void Portset_ResetItem(const PortsetItem *it, PortsetSetInt seti, PortsetSetFloat setf)
{
    if (!it || it->type == PORTSET_GROUP || it->type == PORTSET_RESET) return;
    if (it->type == PORTSET_ASPECT) {
        setf("gAdvancedResolution.AspectRatioX", 0.f);
        setf("gAdvancedResolution.AspectRatioY", 0.f);
        return;
    }
    if (it->type == PORTSET_FLOAT) setf(it->cvar, it->def);
    else {
        seti(it->cvar, (int)it->def);
        if (it->type == PORTSET_ENUM) Portset_SideEffects(it, (int)it->def, seti);
    }
}

/* wideCvar's value: 1 if Advanced resolution is on and its aspect is wider than 4:3 and offered
 * by this window (Portset_AspectPreset finds it, or Custom within the window's aspect), else 0. */
static inline int Portset_WideValue(PortsetGetInt geti, PortsetGetFloat getf)
{
    if (!geti || !getf || !geti("gAdvancedResolution.Enabled", 0)) return 0;
    float x = getf("gAdvancedResolution.AspectRatioX", 16.f), y = getf("gAdvancedResolution.AspectRatioY", 9.f);
    if (x <= 0.001f || y <= 0.001f) return 0;
    float r = x / y;
    return r > 4.f / 3.f + 0.01f && r <= Portset_AspectCap() + 0.01f ? 1 : 0;
}

/* Write the table's widescreen switch from the aspect setting (after a step or reset, and when the
 * window size is published). Only writes when it changes. */
static inline void Portset_SyncWide(const PortsetTable *t, PortsetGetInt geti, PortsetGetFloat getf,
                                    PortsetSetInt seti)
{
    if (!t || !t->wideCvar || !geti || !seti) return;
    int v = Portset_WideValue(geti, getf);
    if (geti(t->wideCvar, 0) != v) seti(t->wideCvar, v);
}

static inline void Portset_ResetAll(const PortsetTable *t, PortsetSetInt seti, PortsetSetFloat setf)
{
    if (!t) return;
    for (int i = 0; i < t->nitems; i++) Portset_ResetItem(&t->items[i], seti, setf);
}

/* 0..1 for a fill bar, or <0 if the row shows text instead. */
static inline float Portset_BarT(const PortsetItem *it, PortsetGetInt geti, PortsetGetFloat getf)
{
    if (!it || it->type == PORTSET_GROUP || it->type == PORTSET_RESET
        || it->type == PORTSET_BOOL || it->type == PORTSET_ENUM || it->type == PORTSET_ASPECT)
        return -1.f;
    float lo = it->min, hi = it->max, cur;
    if (hi <= lo) return 0.f;
    if (it->type == PORTSET_FLOAT) cur = getf(it->cvar, it->def);
    else cur = (float)geti(it->cvar, (int)it->def);
    if (cur < lo) cur = lo;
    if (cur > hi) cur = hi;
    return (cur - lo) / (hi - lo);
}

static inline void Portset_ValueText(const PortsetItem *it, char *out, int outn,
                                     PortsetGetInt geti, PortsetGetFloat getf, NsoLang lang)
{
    if (!out || outn <= 0) return;
    out[0] = '\0';
    if (!it || it->type == PORTSET_GROUP || it->type == PORTSET_RESET) return;
    if (it->type == PORTSET_BOOL) {
        int on = geti(it->cvar, (int)it->def);
        snprintf(out, (size_t)outn, "%s", nso_strings[lang][on ? S_PORTSET_ON : S_PORTSET_OFF]);
        return;
    }
    if (it->type == PORTSET_ENUM) {
        int idx = Portset_EnumIndex(it, geti(it->cvar, (int)it->def));
        if (it->elabels) snprintf(out, (size_t)outn, "%s", nso_strings[lang][it->elabels[idx]]);
        else snprintf(out, (size_t)outn, "%d", it->evals ? it->evals[idx] : idx);
        return;
    }
    if (it->type == PORTSET_ASPECT) {
        int p = Portset_AspectPreset(getf("gAdvancedResolution.AspectRatioX", 16.f),
                                     getf("gAdvancedResolution.AspectRatioY", 9.f));
        if (portsetAsp[p].label < 0) snprintf(out, (size_t)outn, "%d:%d", (int)portsetAsp[p].x, (int)portsetAsp[p].y);
        else snprintf(out, (size_t)outn, "%s", nso_strings[lang][portsetAsp[p].label]);
        return;
    }
    if (it->type == PORTSET_FLOAT) {
        float v = getf(it->cvar, it->def);
        if (it->cvar && strcmp(it->cvar, "gInternalResolution") == 0)
            snprintf(out, (size_t)outn, "%d%%", (int)(v * 100.f + 0.5f));
        else if (it->step >= 1.f) snprintf(out, (size_t)outn, "%.0f", v);   /* whole steps: no decimals */
        else snprintf(out, (size_t)outn, "%.1f", v);
        return;
    }
    int v = geti(it->cvar, (int)it->def);
    if (it->cvar && strcmp(it->cvar, "gLaserRangeMult") == 0) snprintf(out, (size_t)outn, "%d%%", v);
    else snprintf(out, (size_t)outn, "%d", v);
}

#endif
