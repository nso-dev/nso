/* embed.h - games that run inside NSO's window instead of as a child process.
 *
 * A GameEntry with embeddedModule set names an in-process module (dir/binary,
 * e.g. systems/snes/smw/build/libsmwmod.so; API in sdk/nsomod.h). Its optional
 * embedRomKey supplies runtime data. NSO dlopen()s it, calls one game frame per
 * console frame from its own loop, uploads the
 * RGB framebuffer (NES 256x240, SNES 256x224, N64 640x480) to a texture drawn per
 * the system's screen settings, feeds the samples (mono or stereo) to a raylib
 * AudioStream, and draws a pause menu on top (End or
 * the Guide button) laid out like Switch Online's: items right-aligned left
 * of a divider over the blurred, dimmed, frozen game frame. Load / Create
 * Suspend Point list four slots right of the divider, kept as the grid's
 * Save States files ("<stateDir>/Suspend point N.sav" + .bmp thumbnail).
 *
 * The inline helpers are pure (no raylib calls) and unit-tested in
 * embed_test.c; the rest is the EMBED_IMPLEMENTATION part main.c includes. */
#ifndef NSO_EMBED_H
#define NSO_EMBED_H

#include <math.h>
#include <stdbool.h>
#include "raylib.h"
#include "rlgl.h"
#define RAYMATH_STATIC_INLINE   /* header-only: no libraylib symbol needed */
#include "raymath.h"
#include "../sdk/nsomod.h"
#include "padmap.h"
#include "crtgeom.h"

/* Legacy "<system>.screen" values for N64/GameCube embeds (not shown in Settings).
 * NES/SNES use EmbedScreen (Pixel Perfect + Scanlines toggles) instead. */
enum { EMBED_SCREEN_43 = 0, EMBED_SCREEN_PIXEL = 1, EMBED_SCREEN_CRT = 2 };
/* crtgeom: shaders/crtgeom.glsl; scale: NES Integer Scaling, 0 = off (pixel decides), 1 = Original, 2 = 2x, 4 = 4x */
typedef struct { bool pixel; bool scanlines; bool fill43; bool crtgeom; int scale; } EmbedScreen;
enum { EMBED_MENU_CONTINUE = 0, EMBED_MENU_LOAD, EMBED_MENU_SAVE, EMBED_MENU_RESTART, EMBED_MENU_CRT,
       EMBED_MENU_PORTSET, EMBED_MENU_PAD, EMBED_MENU_LIMITS, EMBED_MENU_QUIT, EMBED_MENU_CLOSE, EMBED_MENU_COUNT };
/* Embed_Draw texts: the items, then the slot label ("%d"), empty slot, date (strftime), loading, and the
 * CRT Effect sub-screen's twelve slider labels (crtparams.h order), its reset row, and the switch's On / Off
 * values and "next launch" note. */
enum { EMBED_TXT_SLOT = EMBED_MENU_COUNT, EMBED_TXT_NODATA, EMBED_TXT_DATE,
       EMBED_TXT_LOADING, EMBED_TXT_CRT0, EMBED_TXT_CRT_RESET = EMBED_TXT_CRT0 + CRTP_COUNT,
       EMBED_TXT_CRT_ON, EMBED_TXT_CRT_OFF, EMBED_TXT_CRT_NEXT, EMBED_TXT_COUNT };
#define EMBED_SLOTS 4
enum { EMBED_EXTERNAL_NONE, EMBED_EXTERNAL_RESUME, EMBED_EXTERNAL_QUIT, EMBED_EXTERNAL_RESTART };

/* Where a fw x fh picture goes on a sw x sh screen.
 * Pixel Perfect: largest integer scale, square pixels (1080p: 4x, NES 1024x960).
 * 4:3 and CRT: full height at 4:3 (1080p: 1440x1080). Centred, whole pixels.
 * Used for N64/GameCube embeds. */
static inline Rectangle Embed_DestRect(int mode, float sw, float sh, int fw, int fh)
{
    float w, h;
    if (mode == EMBED_SCREEN_PIXEL) {
        int s = (int)fminf(sw / fw, sh / fh);
        if (s < 1) s = 1;
        w = (float)(fw * s);
        h = (float)(fh * s);
    } else {
        h = sh;
        w = floorf(h * 4.0f / 3.0f);
        if (w > sw) { w = sw; h = floorf(w * 3.0f / 4.0f); }
    }
    return (Rectangle){ floorf((sw - w) * 0.5f), floorf((sh - h) * 0.5f), w, h };
}

/* NES/SNES Game Screen: Pixel Perfect on = largest integer scale, square
 * pixels; off = as large as fits (non-integer), same aspect. Centred, whole
 * pixels. */
static inline Rectangle Embed_DestRectFit(bool pixel, float sw, float sh, int fw, int fh)
{
    float w, h;
    if (pixel) {
        int s = (int)fminf(sw / (float)fw, sh / (float)fh);
        if (s < 1) s = 1;
        w = (float)(fw * s);
        h = (float)(fh * s);
    } else {
        float s = fminf(sw / (float)fw, sh / (float)fh);
        if (s < 1.0f) s = 1.0f;
        w = floorf((float)fw * s);
        h = floorf((float)fh * s);
    }
    return (Rectangle){ floorf((sw - w) * 0.5f), floorf((sh - h) * 0.5f), w, h };
}

/* NES Integer Scaling: the chosen whole-number scale of the fw x fh picture, at most the largest that fits
 * (never below 1x). Centred, whole pixels. */
static inline Rectangle Embed_DestRectScale(int scale, float sw, float sh, int fw, int fh)
{
    int fit = (int)fminf(sw / (float)fw, sh / (float)fh), s = scale < fit ? scale : fit;
    if (s < 1) s = 1;
    float w = (float)(fw * s), h = (float)(fh * s);
    return (Rectangle){ floorf((sw - w) * 0.5f), floorf((sh - h) * 0.5f), w, h };
}

/* Mednafen's scanlines (src/drivers/opengl.cpp, OpenGL_Blitter): a texture of alternating rows, the odd
 * ones at alpha 255 - 255 * strength / 100, stretched over the picture (srcH rows -> 2 * srcH texture rows,
 * nearest) and multiplied in. Dest row y (0 = the picture's top row) is dark when the texture row its
 * centre samples is odd; no lines unless the picture is taller than its source. Strength: the
 * -<system>.scanlines NSO ran Mednafen with. */
#define EMBED_SCANLINES 90
static inline bool Embed_ScanlineDark(int y, int srcH, int destH)
{
    if (srcH <= 0 || destH <= srcH || y < 0) return false;
    return ((long long)(2 * y + 1) * srcH / destH) & 1;
}

/* The black overlay alpha that multiplies a dark row by Mednafen's 255 - 255 * strength / 100 (of 255). */
static inline unsigned char Embed_ScanlineAlpha(void) { return (unsigned char)(0xFF * EMBED_SCANLINES / 100); }

/* The scanlines over a picture at dst (whole pixels) with srcH source rows: each run of dark rows is one
 * black rectangle; fade 1 = full strength. */
static inline void Embed_DrawScanlines(Rectangle dst, int srcH, float fade)
{
    int x = (int)dst.x, y0 = (int)dst.y, w = (int)dst.width, h = (int)dst.height;
    Color c = { 0, 0, 0, (unsigned char)((float)Embed_ScanlineAlpha() * fade + 0.5f) };
    for (int y = 0; y < h; y++) {
        if (!Embed_ScanlineDark(y, srcH, h)) continue;
        int run = 1;
        while (y + run < h && Embed_ScanlineDark(y + run, srcH, h)) run++;
        DrawRectangle(x, y0 + y, w, run, c);
        y += run - 1;
    }
}

static inline Rectangle Embed_DestForScreen(EmbedScreen sc, float sw, float sh, int fw, int fh)
{
    if (sc.scale > 0) return Embed_DestRectScale(sc.scale, sw, sh, fw, fh);
    if (sc.fill43) return Embed_DestRect(EMBED_SCREEN_43, sw, sh, fw, fh);
    return Embed_DestRectFit(sc.pixel, sw, sh, fw, fh);
}

/* One game frame of a module. A version 2 module returns NsomodFrameV2 (no display aspect), so
 * it is called as that; its picture then reports aspect 0:0 (= its width:height). */
static inline NsomodFrame Embed_CallFrameApi(const NsomodApi *api, const NsomodInput *in)
{
    if (api->version >= 3) return api->frame(in);
    NsomodFrameV2 (*legacy)(const NsomodInput *) =
        (NsomodFrameV2 (*)(const NsomodInput *))(void (*)(void))api->frame;
    NsomodFrameV2 old = legacy(in);
    return (NsomodFrame){ old.rgb24, old.width, old.height, 0, 0 };
}

/* PC ports (docs/PORT_CONTRACT.md): where a picture goes in the sw x sh NSO window.
 * fw x fh is the frame, nw x nh the module's native frame (NsomodApi.fb_w/fb_h), ax:ay the
 * display aspect the frame reports (0 = fw:fh). Only the aspect and the window decide the size,
 * never the frame's pixel count, so more internal resolution can't shrink the picture:
 *  - aspect of the window: fills it edge to edge, no bars;
 *  - aspect of the native frame: the largest whole-number multiple of nw x nh that fits (sharp,
 *    Mednafen style; below 1x it scales down to fit);
 *  - another aspect narrower than the window: full height, bars at the sides;
 *  - wider than the window (not offered): full width.
 * Centred, whole pixels. */
static inline Rectangle Embed_DestRectWindow(float sw, float sh, int fw, int fh, int nw, int nh, int ax, int ay)
{
    if (fw <= 0 || fh <= 0 || sw < 1.0f || sh < 1.0f)
        return (Rectangle){ 0, 0, 0, 0 };
    const float tol = 0.005f;   /* relative: 1366x768 still counts as 16:9 */
    float a = (ax > 0 && ay > 0) ? (float)ax / (float)ay : (float)fw / (float)fh;
    float win = sw / sh;
    float w, h;
    if (fabsf(a - win) <= win * tol) {
        w = sw;
        h = sh;
    } else if (a > win) {
        w = sw;
        h = floorf(sw / a);
    } else {
        float k = 0.0f;
        if (nw > 0 && nh > 0 && fabsf(a - (float)nw / (float)nh) <= a * tol)
            k = floorf(fminf(sw / (float)nw, sh / (float)nh));
        if (k >= 1.0f) {
            w = (float)nw * k;
            h = (float)nh * k;
        } else {
            h = sh;
            w = floorf(sh * a);
            if (w > sw) { w = sw; h = floorf(sw / a); }
        }
    }
    if (w < 1.0f) w = 1.0f;
    if (h < 1.0f) h = 1.0f;
    return (Rectangle){ floorf((sw - w) * 0.5f), floorf((sh - h) * 0.5f), w, h };
}

/* How to draw a module (or host) texture onto a top-left canvas (the screen, or BeginTextureMode,
 * which uses the same origin). flip_y true: the texture's rows are bottom-up (OpenGL's order, as in
 * a RenderTexture); the source height is negative so the picture is upright. flip_y false: rows are
 * top-down (a regular Texture2D); the source height is positive. NSO copies a module texture into
 * its own RenderTexture with this rect, then presents that RenderTexture with flip_y true. */
static inline Rectangle Embed_TextureSrc(int width, int height, bool flip_y)
{
    return (Rectangle){ 0, 0, (float)width, flip_y ? -(float)height : (float)height };
}

/* An embedded game's data source: the config key's value, else the card's embedDataDefault;
 * NULL when neither exists (a ROM key has no default, so the game does not start). */
static inline const char *Embed_DataSource(const char *cfgValue, const char *dataDefault)
{
    if (cfgValue && cfgValue[0]) return cfgValue;
    if (dataDefault && dataDefault[0]) return dataDefault;
    return NULL;
}

/* LUS-based ports (libultraship's Fast3dGui) ask the host for the size they may render at through
 * NsoLusEmbedHost(&w, &h); a module may also carry that function itself, else NSO answers (the
 * implementation part below, exported to modules by nobuild.c (write_dynlist)). The answer is the
 * module's own NsoLusHostSize (the picture's size inside the window) when it has one, else the NSO
 * window; false when there is neither (not embedded). */
typedef void (*nsolus_host_size_fn)(unsigned int *width, unsigned int *height);
static inline bool Embed_LusHostSize(nsolus_host_size_fn moduleSize, int hostW, int hostH, int *w, int *h)
{
    unsigned int mw = 0, mh = 0;
    if (moduleSize) moduleSize(&mw, &mh);
    if (mw == 0 || mh == 0) {
        if (hostW < 1 || hostH < 1) return false;
        mw = (unsigned int)hostW;
        mh = (unsigned int)hostH;
    }
    if (w) *w = (int)mw;
    if (h) *h = (int)mh;
    return true;
}

/* Live dest: PC ports that follow the host window use Embed_DestRectWindow;
 * emulated in-process games keep Embed_DestForScreen. */
#ifdef EMBED_IMPLEMENTATION
Rectangle Embed_Dest(EmbedScreen screen, float sw, float sh, int fw, int fh);
#else
static inline Rectangle Embed_Dest(EmbedScreen screen, float sw, float sh, int fw, int fh)
{
    return Embed_DestForScreen(screen, sw, sh, fw, fh);
}
#endif

/* NSO draws at its loop rate (60 FPS), the console ran at fps (NES/SNES ~60.0988): frames to
 * run this tick from an accumulator (seconds). At most maxN per tick; a longer stall is
 * dropped instead of fast-forwarding. */
static inline int Embed_PaceFramesMax(double *acc, double dt, double fps, int maxN)
{
    const double step = 1.0 / fps;
    if (dt > 0.1) dt = 0.1;
    *acc += dt;
    int n = 0;
    while (*acc >= step - 1e-9 && n < maxN) { *acc -= step; n++; }   /* 1e-9: 2 x (1/60) is a 1/30 step */
    if (*acc >= step) *acc = 0.0;
    return n;
}
static inline int Embed_PaceFrames(double *acc, double dt, double fps)
{
    return Embed_PaceFramesMax(acc, dt, fps, 2);
}
/* Frames per tick a game rate allows at a loop rate: 2 (one late frame caught up) while the game
 * runs at about the loop's rate or slower (a console's 60.1 at NSO's 60 included, as before); a game
 * faster than the loop (e.g. 240 fps on a 60 Hz display, where the loop stays at the refresh) runs
 * every one of its frames: ceil(fps / loop) + 1. */
static inline int Embed_PaceMax(double fps, int loopFps)
{
    if (loopFps < 1 || fps <= (double)loopFps * 1.05) return 2;
    int n = (int)ceil(fps / (double)loopFps - 1e-9) + 1;
    return n > 16 ? 16 : n;
}
/* Shared raylib (nsomod_raylib_version): a module built against another raylib.h would call NSO's
 * raylib with another ABI. A module without the export is not checked. */
static inline bool Embed_RaylibVersionOk(nsomod_raylib_version_fn fn)
{
    if (!fn) return true;
    const char *v = fn(), *h = RAYLIB_VERSION;
    if (!v) return false;
    while (*v && *v == *h) { v++; h++; }
    return *v == *h;
}
/* nsomod_frame_dt: the real time each of this tick's n game frames covers. *pend gathers the measured
 * time of every tick since the last one that ran frames (a 30 fps game at NSO's 60 runs a frame every
 * other tick and gets both ticks' time); a tick with frames spreads it over them (at most 0.1 s, as
 * Embed_PaceFrames) and empties it. Fast forward's extra frames get the same step. */
static inline double Embed_FrameDt(double *pend, double dt, int n)
{
    if (dt > 0.0) *pend += dt;
    if (n <= 0) { if (*pend > 0.1) *pend = 0.1; return 0.0; }
    double t = *pend > 0.1 ? 0.1 : *pend;
    *pend = 0.0;
    return t / (double)n;
}

/* nsomod_game_fps overlay: draw only when the module exports it and the port setting is on.
 * The integer is a rounded rate; the box is the top-right of the picture (dest), padded by a
 * fraction of the text height, never a fixed 1080p pixel. */
static inline int Embed_GameFpsCount(float fps)
{
    if (!(fps > 0.0f)) return 0;
    return (int)(fps + 0.5f);
}
static inline bool Embed_GameFpsOn(nsomod_game_fps_fn fn, int show)
{
    return fn != NULL && show;
}
static inline Rectangle Embed_GameFpsBox(Rectangle dst, float textW, float textH)
{
    float pad = textH * 0.35f;
    return (Rectangle){ dst.x + dst.width - textW - pad, dst.y + pad, textW, textH };
}

/* Pause menu entry/exit, t = linear 0..1 over EMBED_MENU_ANIM_SEC:
 * Switch Online's ease-out (fitted to its 60 fps capture). Exit runs it backwards. */
#define EMBED_MENU_ANIM_SEC 0.22f
static inline float Embed_MenuEase(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return 1.0f - powf(1.0f - t, 1.6f);
}

/* Card <-> game zoom (Switch Online capture). Back to the grid (frames
 * 5848-5861): after the menu exit the frozen frame shrinks into the selected
 * card while fading. Launch, every game (frames 5519-5533): a dark panel
 * grows out of the card to the game picture, same ease, grid dimming. */
#define EMBED_BACK_SEC 0.35f
static inline float Embed_BackEase(float t)
{
    t = Clamp(t, 0.0f, 1.0f);
    return 1.0f - powf(1.0f - t, 4.0f);
}

/* Loading a suspend point (Switch Online): after the menu exit the screen hard-cuts to black (no fade
 * out), holds for EMBED_LOAD_SEC, then hard-cuts straight into the loaded game (no fade in). Black's
 * opacity, t = seconds left. */
#define EMBED_LOAD_SEC 0.50f
static inline float Embed_LoadBlack(float t)
{
    return t > 0.0f ? 1.0f : 0.0f;
}

/* Suspend Menu -> Rewind (ZL / Backspace / Star): only from the top level of the menu, never from a
 * sub-screen (slots, CRT Effect, port settings), while it is closing for something else, or while a
 * suspend point is loading, so no half-open state is left behind. */
static inline bool Embed_RewindHandoffOk(bool menuOpen, bool slotsFocus, bool subScreen, bool leaving,
                                         bool loadChosen, bool loading)
{
    return menuOpen && !slotsFocus && !subScreen && !leaving && !loadChosen && !loading;
}

/* p = 0: card, 1: game rect. */
static inline Rectangle Embed_ZoomRect(Rectangle card, Rectangle game, float p)
{
    return (Rectangle){ Lerp(card.x, game.x, p), Lerp(card.y, game.y, p),
                        Lerp(card.width, game.width, p), Lerp(card.height, game.height, p) };
}

/* dataPath: the module's game data (nsomod.h); stateDir: where suspend points go
 * (NULL: none); stateLoad: a state file to resume, or NULL. */
bool Embed_Start(const char *modulePath, const char *dataPath, const char *stateDir, const char *stateLoad);
/* The player's NES controller mapping (padmap.h) for the NES game about to start; NULL = the
 * default controls. */
void Embed_SetPadMap(const PadSysMap *map, int kind);   /* kind: 0 NES, 1 SNES, 2 N64 */
/* One NSO frame: input, game frames, audio. false = the player chose Quit. */
bool Embed_Update(float dt);
void Embed_SetRewindTap(bool on);
/* blur/blurDirLoc: main.c's separable 5-tap shader (id 0 = downscale only). */
void Embed_Draw(Font font, EmbedScreen screen, const char *const text[EMBED_TXT_COUNT], Shader blur, int blurDirLoc);
/* After Embed_Update returned false: the frozen frame at t (0..1) of the way into card. */
void Embed_DrawBack(EmbedScreen screen, Rectangle card, float t);
void Embed_DrawExternalResumeFrame(EmbedScreen screen);
void Embed_DrawZoom(Texture2D tex, Rectangle game, Rectangle card, float p, float alpha, float dim);
/* The same, the game frame drawn with CRT Effect (crt) and its beam scanlines (scan). */
void Embed_DrawZoomCrt(Texture2D tex, Rectangle game, Rectangle card, float p, float alpha, float dim, bool crt, bool scan, bool flip_y);
float Embed_MenuOpacity(void);
/* The CRT Effect sub-screen of the pause menu is open (main.c switches the info bar). */
bool Embed_CrtOpen(void);
/* The per-port settings sub-screen (below CRT Effect; same legend). */
bool Embed_PortSetOpen(void);
/* The Suspend Menu's Controller item (NES games with their own map: Mednafen, SMBR). main.c opens padui.h's
 * screen while Embed_PadOpen and calls Embed_PadDone when it closes (back to the Suspend Menu). */
void Embed_SetPadItem(bool on);
bool Embed_PadOpen(void);
void Embed_PadDone(void);
/* The port-settings menu row's StrId ("Starship settings", "SpaghettiKart settings"). */
int Embed_PortsetTitle(void);
/* NES "No Hardware Limits" (sdk/nsomod.h nsomod_no_limits), after Embed_Start: the game's own on / off at key in
 * the config file cfgPath (unset: sysOn, the system's toggle) goes to the module, and the Suspend Menu gets its
 * switch. A module without the export: nothing. */
void Embed_SetNoLimits(const char *cfgPath, const char *key, bool sysOn);
void Embed_Stop(void);
/* Full teardown: Embed_Stop plus discarding a keep_loaded module (switch game / quit NSO). */
void Embed_Unload(void);
bool Embed_StartExternal(const char *stateDir, unsigned long childWindow, bool stateSlots);
void Embed_ExternalSetChildVisible(bool visible);
/* Raise a parked external child's window again (the overlay is already gone). */
void Embed_ShowExternalWindow(unsigned long window);
/* Result is 0 when no child-menu result is pending, otherwise resume/quit/restart.
 * EMBED_EXTERNAL_QUIT now means "To Game Selection": keep the child paused; main parks it. */
int Embed_ExternalResult(void);
bool Embed_IsActive(void);
/* The in-process game keeps a rewind history (its module exports nsomod_snapshot). */
bool Embed_CanRewind(void);
/* The in-process game's frame size (0 x 0 when none runs). */
void Embed_FrameSize(int *w, int *h);
/* The in-process game's frame rate (0 when none runs). */
double Embed_Fps(void);
/* Opens the Suspend Menu (ZR, rewind.h). */
void Embed_OpenMenu(void);
/* The Suspend Menu is open at its top level: the rewind screen may take over (ZL). Embed_CloseMenuForRewind
 * closes the menu like Continue, but keeps the game's sound flushed and silent until the rewind screen
 * (which the caller asked for with Rewind_RequestOpen) is open. */
bool Embed_RewindHandoffReady(void);
void Embed_CloseMenuForRewind(void);
bool Embed_NeedsFastExit(void);
bool Embed_IsParked(void);
bool Embed_IsExternal(void);
unsigned long Embed_ExternalWindow(void);
const char *Embed_StateDir(void);
/* Pause audio and stop ticking; keep the module/session for an instant resume. */
void Embed_Park(void);
void Embed_Unpark(void);
/* Write an action for a parked external child (menuDir from Embed_StateDir before Stop). */
bool Embed_WriteMenuAction(const char *menuDir, const char *action, int slot);
/* True once To Game Selection or Close Game was chosen, including while the menu is still closing. */
bool Embed_IsLeaving(void);
/* True once Close Game was chosen, including while the menu is still closing. */
bool Embed_IsClosing(void);
/* Override-redirect black window raised above a hosted child, opacity 0..1.
 * With no compositor the window is mapped only at full opacity, so a GL fade stays visible. */
void Embed_ExitOverlaySet(float opacity);
void Embed_ExitOverlayDestroy(void);
/* True when there is no hosted child, or it is unmapped or destroyed. */
bool Embed_ExternalChildGone(void);
bool Embed_WindowIsViewable(unsigned long window);
/* Map without raising, so a covering overlay can stay on top. */
void Embed_MapExternalWindow(unsigned long window);
void Embed_UnmapWindow(unsigned long window);
void Embed_FocusWindow(unsigned long window);

#endif /* NSO_EMBED_H */

#ifdef EMBED_IMPLEMENTATION
#ifndef EMBED_IMPLEMENTATION_ONCE
#define EMBED_IMPLEMENTATION_ONCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "nso.h"
#include "savestate.h"
#include "sfx.h"
#include "n64pad.h"
#include "lang.h"
#include "portset.h"

/* The hosted game's X window id from <menuDir>/nso-menu-window; 0 until the game has written it. */
static unsigned long Embed_MenuWindowId(const char *menuDir)
{
    char path[1240];
    snprintf(path, sizeof(path), "%s/nso-menu-window", menuDir);
    if (!FileExists(path)) return 0;
    char *text = LoadFileText(path);
    unsigned long id = text ? strtoul(text, NULL, 10) : 0;
    UnloadFileText(text);
    return id;
}

bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src);   /* rewind.h */
void Rewind_SetCrt(bool on);   /* rewind.h */
void Rewind_LocalCtl(bool *paused, bool *rewind, bool *ff);
unsigned Rewind_LocalHistory(void);
void Rewind_LocalPublish(const unsigned char *rgb24, int w, int h, bool rewound);
void Rewind_LocalPublishCount(void);
bool Rewind_LocalPixelsDue(void);
void Rewind_LocalShow(const unsigned char *rgb24, int w, int h);
void Rewind_LocalClear(void);
void Rewind_LocalSetOldest(bool any, uint32_t frame);
uint32_t Rewind_LocalStopAt(void);
uint32_t Rewind_LocalStride(void);

/* Screen dimmed by dim, then tex (id 0: a black panel) at p of the way from card to game. */
void Embed_DrawZoomCrt(Texture2D tex, Rectangle game, Rectangle card, float p, float alpha, float dim, bool crt, bool scan, bool flip_y)
{
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, dim));
    Rectangle r = Embed_ZoomRect(card, game, p);
    Rectangle src = Embed_TextureSrc(tex.width, tex.height, flip_y);
    if (tex.id && crt) CrtGeom_Draw(tex, src, r, scan, Fade(WHITE, alpha));
    else if (tex.id) DrawTexturePro(tex, src, r, (Vector2){ 0 }, 0.0f, Fade(WHITE, alpha));
    else DrawRectangleRec(r, Fade(BLACK, alpha));
}

void Embed_DrawZoom(Texture2D tex, Rectangle game, Rectangle card, float p, float alpha, float dim)
{
    Embed_DrawZoomCrt(tex, game, card, p, alpha, dim, false, false, false);
}

static const PadSysMap *embedPadMap = NULL;   /* a custom controller mapping (padmap.h), NULL = the defaults */
static int embedPadKind = 0;                   /* ... of this system: 0 NES, 1 SNES, 2 N64, 3 GameCube */
void Embed_SetPadMap(const PadSysMap *map, int kind)
{
    embedPadMap = map;
    embedPadKind = kind;
}

/* The in-game menus read the nav pad as raylib sees it (its mapping holds what Controllers > Map
 * Controller taught), the same input as every NSO menu; the system's map is the game's buttons. */
static bool Embed_MenuConfirmPressed(void) { return Nso_PadConfirmPressed(nsoNavPad); }
static bool Embed_MenuBackPressed(void) { return Nso_PadBackPressed(nsoNavPad); }

#if defined(_WIN32)
/* Not built for Windows yet: embedded cards stay unlaunchable there. */
bool Embed_Start(const char *modulePath, const char *dataPath, const char *stateDir, const char *stateLoad)
{ (void)modulePath; (void)dataPath; (void)stateDir; (void)stateLoad; return false; }
bool Embed_StartExternal(const char *stateDir, unsigned long childWindow, bool stateSlots)
{ (void)stateDir; (void)childWindow; (void)stateSlots; return false; }
void Embed_ExternalSetChildVisible(bool visible) { (void)visible; }
void Embed_ShowExternalWindow(unsigned long window) { (void)window; }
int Embed_ExternalResult(void) { return EMBED_EXTERNAL_NONE; }
bool Embed_Update(float dt) { (void)dt; return false; }
void Embed_SetRewindTap(bool on) { (void)on; }
void Embed_Draw(Font font, EmbedScreen screen, const char *const text[EMBED_TXT_COUNT], Shader blur, int blurDirLoc)
{ (void)font; (void)screen; (void)text; (void)blur; (void)blurDirLoc; }
void Embed_DrawBack(EmbedScreen screen, Rectangle card, float t) { (void)screen; (void)card; (void)t; }
void Embed_DrawZoomCrt(Texture2D tex, Rectangle game, Rectangle card, float p, float alpha, float dim, bool crt, bool scan, bool flip_y)
{ (void)tex; (void)game; (void)card; (void)p; (void)alpha; (void)dim; (void)crt; (void)scan; (void)flip_y; }
void Embed_DrawExternalResumeFrame(EmbedScreen screen) { (void)screen; }
float Embed_MenuOpacity(void) { return 0.0f; }
bool Embed_CrtOpen(void) { return false; }
bool Embed_PortSetOpen(void) { return false; }
void Embed_SetPadItem(bool on) { (void)on; }
bool Embed_PadOpen(void) { return false; }
void Embed_PadDone(void) {}
int Embed_PortsetTitle(void) { return S_EMB_PORTSET; }
void Embed_SetNoLimits(const char *cfgPath, const char *key, bool sysOn) { (void)cfgPath; (void)key; (void)sysOn; }
void Embed_Stop(void) {}
void Embed_Unload(void) {}
bool Embed_IsActive(void) { return false; }
bool Embed_CanRewind(void) { return false; }
void Embed_FrameSize(int *w, int *h) { *w = *h = 0; }
double Embed_Fps(void) { return 0.0; }
void Embed_OpenMenu(void) {}
bool Embed_RewindHandoffReady(void) { return false; }
void Embed_CloseMenuForRewind(void) {}
bool Embed_NeedsFastExit(void) { return false; }
bool Embed_IsParked(void) { return false; }
bool Embed_IsExternal(void) { return false; }
unsigned long Embed_ExternalWindow(void) { return 0; }
const char *Embed_StateDir(void) { return ""; }
void Embed_Park(void) {}
void Embed_Unpark(void) {}
bool Embed_WriteMenuAction(const char *menuDir, const char *action, int slot)
{ (void)menuDir; (void)action; (void)slot; return false; }
bool Embed_IsLeaving(void) { return false; }
bool Embed_IsClosing(void) { return false; }
Rectangle Embed_Dest(EmbedScreen screen, float sw, float sh, int fw, int fh)
{ return Embed_DestForScreen(screen, sw, sh, fw, fh); }
void Embed_ExitOverlaySet(float opacity) { (void)opacity; }
void Embed_ExitOverlayDestroy(void) {}
bool Embed_ExternalChildGone(void) { return true; }
bool Embed_WindowIsViewable(unsigned long window) { (void)window; return false; }
void Embed_MapExternalWindow(unsigned long window) { (void)window; }
void Embed_UnmapWindow(unsigned long window) { (void)window; }
void Embed_FocusWindow(unsigned long window) { (void)window; }
#else
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#if defined(__linux__)
#define Font X11Font
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#undef Font
#endif

#define EMBED_SAMPLE_RATE 48000
#define EMBED_AUDIO_CHUNK 1024
/* Menu backdrop: the frozen frame at half resolution plus a black
 * margin (so the blur bleeds into the bars), blurred once per opening. */
#define EMBED_BLUR_W (embed.fbw / 2)
#define EMBED_BLUR_H (embed.fbh / 2)
#define EMBED_BLUR_PAD 16

static struct {
    bool active;
    bool external;
    bool externalResumeRequested;
    bool externalRestartRequested;
    bool externalLoadRequested;
    bool externalLoadPending;   /* the black hold runs; the child gets "load" when it ends */
    bool externalLoaded;        /* "load" sent: the resume frame stays black, the child shows the loaded state */
    int externalLoadSlot;
    bool externalSlots;
    int externalResult;
    float externalScanTimer;
    unsigned long externalWindow;
    unsigned long externalParent;
    void *externalDisplay;
    unsigned char *externalFrameRGB;
    NsoPadAxisArm navArmX, navArmY;   /* left stick as menu d-pad (edge, like the d-pad buttons) */
    int navX, navY;                   /* this frame: -1 / 0 / +1 */
    void *so;
    bool reusedRetainedSo;
    bool moduleInitialized;
    const NsomodApi *api;
    nsomod_rumble_fn rumble;               /* optional (nsomod.h) */
    nsomod_no_limits_fn noLimitsFn;        /* optional: the NES ports' "No Hardware Limits" */
    signed char noLimitsGame;              /* the game's own switch: -1 unset (the system's), 0 off, 1 on */
    bool noLimitsSys;
    char noLimitsCfg[2112], noLimitsKey[160];
    const NsomodSnapshot *snap;            /* optional: the rewind history below (rewind.h local mode) */
    uint8_t *ring;                         /* EMBED_RW_FRAMES snapshots, by frame number */
    uint32_t rwFrame;                      /* the frame on display, as rewind.h counts it */
    NsomodConfig cfg;
    char data[2048], module[2048];
    int fbw, fbh, channels;   /* the module's, kept even if a reload fails */
    double fps;
    Texture2D tex;
    bool audio, ownAudioDevice;
    AudioStream stream;
    int16_t pend[2 * EMBED_AUDIO_CHUNK];   /* up to stereo */
    size_t pendN;                          /* sample frames */
    double acc;
    bool menuOpen;
    int menuSel;
    float menuT;
    bool crtOpen, crtWait;                 /* CRT Effect sub-screen; crtWait: a held key must be let go first */
    float crtT, crtRepT, crtHold;          /* its slide (0..1), the Left/Right repeat clock, the A hold (s) */
    int crtSel, crtRepDir;
    bool crtHoldDone;
    const NsomodCvar *cvar;                /* optional: per-port settings (portset.h) */
    nsomod_present_fps_fn presentFps;
    nsomod_will_logic_fn willLogic;
    nsomod_skip_interp_fn skipInterp;
    nsomod_host_size_fn hostSize;          /* optional: PC ports that follow the NSO window */
    int hostW, hostH;                      /* cached NSO window; set at start and on resize */
    nsolus_host_size_fn lusHostSize;       /* optional: the module's NsoLusHostSize (NsoLusEmbedHost's answer) */
    int nativeW, nativeH;                  /* the module's declared (native) frame size */
    int aspX, aspY;                        /* display aspect of the last frame (0 = its width:height) */
    bool fillWindow;                       /* dest touches the NSO window, keeping aspect */
    /* Zero-copy picture (nsomod_frame_texture, MK64): the module draws in NSO's GL context */
    nsomod_frame_texture_fn frameTexture;
    nsomod_set_target_fn setTarget;
    nsomod_rumble_pad_fn rumblePad;
    nsomod_input_pads_fn inputPads;
    nsomod_frame_dt_fn frameDt;            /* API v3: the real time the next frame() covers */
    nsomod_raylib_version_fn raylibVersion;
    nsomod_game_fps_fn gameFps;            /* optional: rolling 1 s game logic fps */
    int refreshHz;                         /* the display's, read with the window size (start, resize) */
    double dtPend;                         /* nsomod_frame_dt: measured time not yet given to a frame */
    Texture2D cpuTex;                      /* the RGB24 texture embed.tex was, while the module's stands in */
    bool gpu;                              /* embed.tex is the module's own texture (nsomod_frame_texture) */
    bool texFlip;                          /* ... stored bottom-up (its flip_y) */
    RenderTexture2D holdRt;                /* the last picture while a restart recreates the module's texture */
    bool portsetOpen, portsetWait;
    bool padItem, padOpen;                 /* the Controller item is offered / its screen (padui.h) is open */
    float padT;
    float portsetT, portsetRepT, portsetHold;
    int portsetSel, portsetScroll, portsetRepDir;
    bool portsetHoldDone;
    signed char crtSteps[CRTP_COUNT];      /* the game's steps being edited (-1 = unset: inherits) */
    signed char crtEffect;                 /* the game's CRT Effect switch being edited (-1 = inherits the system's) */
    RenderTexture2D blurA, blurB;
    bool blurReady;
    bool quitting;   /* To Game Selection: false once the menu exit ends */
    bool closing;    /* Close Game: false once the menu exit ends */
    bool parked;     /* left running behind the grid; audio paused, no ticks */
    char stateDir[1100];                   /* "" = no suspend points */
    const uint8_t *last;                   /* last frame (thumbnail), module-owned */
    bool slotsFocus;
    int slotSel, loadSlot;                 /* loadSlot: 1..EMBED_SLOTS once the menu exit ends */
    float blackT;                          /* Embed_LoadBlack countdown */
    bool rewindHandoff;                    /* closing for the rewind screen: the game's sound is flushed, not resumed */
    float loadWaitT;                       /* seconds the load thread has run (the "Restoring" text shows only for a slow one) */
    long slotTime[EMBED_SLOTS];            /* .sav mtime, 0 = empty */
    char statusText[96];
    float statusTimer;
    Texture2D thumb[EMBED_SLOTS];
    pthread_t loadThread;
    bool loadThreadStarted;
    _Atomic bool loadDone, loadOk;
    char loadPath[1200];
} embed;
static void *embedRetainedSo;
/* A keep_loaded engine leaves worker threads whose static destructors block at exit(). */
static bool embedPersistentSeen;
static char embedRetainedPath[2048];

static bool Embed_BeginLoad(const char *path);
static void Embed_SetMenu(bool open);

/* Rewind history (rewind.h local mode): the snapshot taken before each frame, 600 frames as Mednafen's
 * -srwframes 600; only for a module exporting nsomod_snapshot. */
#define EMBED_RW_FRAMES 600
#define EMBED_FF_SPEED 4   /* Mednafen's default fast-forward speed */
static void Embed_SnapBind(void)
{
    nsomod_snapshot_fn get = embed.so ? (nsomod_snapshot_fn)dlsym(embed.so, NSOMOD_SNAPSHOT_ENTRY) : NULL;
    const NsomodSnapshot *sn = get ? get() : NULL;
    if (sn && (!sn->save || !sn->load || sn->size == 0 || sn->size > (1u << 20))) sn = NULL;
    if (sn && (!embed.snap || embed.snap->size != sn->size)) {
        free(embed.ring);
        embed.ring = malloc(sn->size * EMBED_RW_FRAMES);
        if (!embed.ring) sn = NULL;
    }
    if (!sn) { free(embed.ring); embed.ring = NULL; }
    embed.snap = sn;
}

static int embedLoopFps = 60;   /* NSO's loop rate while a game runs (main.c's FPS otherwise) */
/* In-process games present on the display's vsync, as the ports do standalone, instead of NSO's
 * 60 FPS sleep timer (no vsync: frames drifted against the refresh, tore, and the pacing below saw
 * a jittery dt). embedVsyncOff: the swap interval had no effect (e.g. Xvfb): the timer again. */
static bool embedVsync = false, embedVsyncOff = false;
static int embedVsyncFast = 0;
/* In-process games: a module snapshot every second of the game (not every frame: that cost SM64 ~13 ms and
 * SpaghettiKart ~4 ms of a 16.7 ms frame), at the rewind thumbnails' frames, the last EMBED_RW_SNAPS kept; the
 * rewind screen goes to the chosen one in one step (rewind.h Rewind_SetTap). Each snapshot is taken whole, in one
 * frame. Snapshot k is the state before game frame k * stride; slot (k % EMBED_RW_SNAPS). */
#define EMBED_RW_SNAPS 30   /* 30 s back, one per thumbnail */
static bool embedRewindTap = false;
void Embed_SetRewindTap(bool on) { embedRewindTap = on; }
static uint32_t embedSnapFrame[EMBED_RW_SNAPS];   /* the frame each slot holds, 0 = empty */
static double embedSnapDt[EMBED_RW_SNAPS];
static bool embedSnapPrimed;   /* the module's first snapshot (it copies the whole state, 0.1-0.3 s) is taken at once */
/* Tell rewind.h which snapshots exist (its thumbnails and how far back a tap can go). */
static void Embed_SnapWindow(void)
{
    bool any = false;
    uint32_t oldest = 0;
    for (int i = 0; i < EMBED_RW_SNAPS; i++)
        if (embedSnapFrame[i] && (!any || embedSnapFrame[i] < oldest)) { any = true; oldest = embedSnapFrame[i]; }
    Rewind_LocalSetOldest(any, oldest);
}
/* The module's history is gone (restart, suspend point loaded): no snapshot leads anywhere now. */
static void Embed_RewindClear(void)
{
    memset(embedSnapFrame, 0, sizeof(embedSnapFrame));
    embedSnapPrimed = false;
    Rewind_LocalClear();
}

/* The whole game texture: an RGB24 upload is top-down; a zero-copy picture lives in a RenderTexture
 * (bottom-up), so it is presented with flip_y. */
static inline Rectangle Embed_TexSrc(void)
{
    return Embed_TextureSrc(embed.tex.width, embed.tex.height, embed.gpu && embed.texFlip);
}

/* Zero-copy picture (nsomod_frame_texture): embed.tex is the module's texture itself (no copy, no
 * readback), so the game view, the zoom, the blur and CRT Effect draw it directly; Embed_TexSrc
 * flips it when it is bottom-up. Placement comes from frame()'s aspect and the native size
 * (Embed_Dest); the texture's size is detail only. */
static bool Embed_GpuFrame(const NsomodFrame *f)
{
    /* frame() leaves the module's framebuffer and viewport bound: back to the screen's (raylib's
     * own restore; the copy this replaced did it with its BeginTextureMode/EndTextureMode) */
    EndTextureMode();
    NsomodTexture nt = { 0 };
    if (!embed.frameTexture || !embed.frameTexture(&nt) || !nt.id || nt.width <= 0 || nt.height <= 0) return false;
    Texture2D src = { .id = nt.id, .width = nt.width, .height = nt.height, .mipmaps = 1,
                      .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    if (!embed.gpu) { embed.cpuTex = embed.tex; embed.gpu = true; embed.tex = (Texture2D){ 0 }; }
    if (embed.tex.id != src.id || embed.tex.width != src.width || embed.tex.height != src.height)
        SetTextureFilter(src, TEXTURE_FILTER_BILINEAR);   /* a detail texture is scaled down */
    embed.tex = src;
    embed.texFlip = nt.flip_y;
    if (f && f->aspect_x > 0 && f->aspect_y > 0) { embed.aspX = f->aspect_x; embed.aspY = f->aspect_y; }
    else embed.aspX = embed.aspY = 0;
    if (nt.width != embed.fbw || nt.height != embed.fbh) embed.blurReady = false;
    embed.fbw = nt.width;
    embed.fbh = nt.height;
    return true;
}

/* Zero-copy picture: Restart shuts the module down, and its texture with it: copy the picture once
 * into holdRt and show that until the new module's first frame (Embed_GpuFrame). */
static void Embed_HoldPicture(void)
{
    if (!embed.gpu || !embed.tex.id || (embed.holdRt.id && embed.tex.id == embed.holdRt.texture.id)) return;   /* already held */
    if (!embed.holdRt.id || embed.holdRt.texture.width != embed.tex.width || embed.holdRt.texture.height != embed.tex.height) {
        if (embed.holdRt.id) UnloadRenderTexture(embed.holdRt);
        embed.holdRt = LoadRenderTexture(embed.tex.width, embed.tex.height);
        SetTextureFilter(embed.holdRt.texture, TEXTURE_FILTER_BILINEAR);
    }
    BeginTextureMode(embed.holdRt);
    ClearBackground(BLACK);
    DrawTexturePro(embed.tex, Embed_TexSrc(), (Rectangle){ 0, 0, (float)embed.tex.width, (float)embed.tex.height },
                   (Vector2){ 0 }, 0.0f, WHITE);
    EndTextureMode();
    embed.tex = embed.holdRt.texture;
    embed.texFlip = true;   /* a RenderTexture is bottom-up */
}

/* Zero-copy picture: a CPU picture only when one is needed (suspend thumbnail, rewind strip): read back the module's texture. */
static Image Embed_GpuImage(void)
{
    if (!embed.gpu) return (Image){ 0 };
    Image img = LoadImageFromTexture(embed.tex);
    if (img.data && embed.texFlip) ImageFlipVertical(&img);   /* bottom-up rows; CPU rows are top-down */
    return img;
}

/* Zero-copy picture: a rewind-strip picture (at most 256 x 240, RGB24): the picture scaled down on the GPU, then read back.
 * Only for thumbnails and the picture shown while rewinding, not every frame. */
static unsigned char *Embed_GpuRewindPixels(int *w, int *h)
{
    static RenderTexture2D small;
    static unsigned char rgb[256 * 192 * 3];
    if (!embed.gpu) return NULL;
    /* 256 wide at the picture's aspect (rewind's frame is at most 256 x 240) */
    int sh = embed.fbw > 0 ? 256 * embed.fbh / embed.fbw : 192;
    if (sh > 192) sh = 192;   /* rgb[] above; a taller than 4:3 picture is not offered */
    if (sh < 1) sh = 1;
    if (!small.id || small.texture.height != sh) {
        if (small.id) UnloadRenderTexture(small);
        small = LoadRenderTexture(256, sh);
    }
    BeginTextureMode(small);
    ClearBackground(BLACK);
    DrawTexturePro(embed.tex, Embed_TexSrc(),
                   (Rectangle){ 0, 0, 256, (float)sh }, (Vector2){ 0 }, 0.0f, WHITE);
    EndTextureMode();
    Image img = LoadImageFromTexture(small.texture);
    if (!img.data) return NULL;
    ImageFlipVertical(&img);   /* small is a RenderTexture: readback is bottom-up */
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    memcpy(rgb, img.data, (size_t)256 * (size_t)sh * 3);
    UnloadImage(img);
    *w = 256;
    *h = sh;
    return rgb;
}

/* The raylib pad of each player (Controllers > Change Grip/Order); -1 = none. */
static int embedPlayerPad[4] = { 0, 1, 2, 3 };

[[maybe_unused]] static void Embed_SetPlayerPads(const int pads[4])
{
    for (int i = 0; i < 4; i++) embedPlayerPad[i] = pads ? pads[i] : i;   /* -1: no controller (keyboard only) */
}

/* Gamepads 2-4 (default layout; the keyboard and pad remapping stay player 1's). */
static NsomodInput Embed_ReadExtraPad(int gp)
{
    NsomodInput in = { 0 };
    if (gp < 0 || !IsGamepadAvailable(gp)) return in;
    float lx = GetGamepadAxisMovement(gp, GAMEPAD_AXIS_LEFT_X), ly = GetGamepadAxisMovement(gp, GAMEPAD_AXIS_LEFT_Y);
    N64Pad_RightAxes(gp, &in.rx, &in.ry);
    in.lx = lx;
    in.ly = ly;
    in.up = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_FACE_UP) || ly < -0.5f;
    in.down = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || ly > 0.5f;
    in.left = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || lx < -0.5f;
    in.right = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || lx > 0.5f;
    in.a = IsGamepadButtonDown(gp, NSO_BTN_A);
    in.b = IsGamepadButtonDown(gp, NSO_BTN_B);
    in.x = IsGamepadButtonDown(gp, NSO_BTN_X);
    in.y = IsGamepadButtonDown(gp, NSO_BTN_Y);
    in.l = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_TRIGGER_1);
    in.r = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
    in.z = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
    in.start = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_MIDDLE_RIGHT);
    in.select = IsGamepadButtonDown(gp, GAMEPAD_BUTTON_MIDDLE_LEFT);
    return in;
}

static void Embed_BindPort(void)
{
    nsomod_cvar_fn get = embed.so ? (nsomod_cvar_fn)dlsym(embed.so, NSOMOD_CVAR_ENTRY) : NULL;
    const NsomodCvar *cv = get ? get() : NULL;
    if (cv && (cv->version != NSOMOD_CVAR_VERSION || !cv->get_int || !cv->set_int
               || !cv->get_float || !cv->set_float))
        cv = NULL;
    embed.cvar = cv;
    embed.presentFps = embed.so ? (nsomod_present_fps_fn)dlsym(embed.so, NSOMOD_PRESENT_FPS_ENTRY) : NULL;
    embed.willLogic = embed.so ? (nsomod_will_logic_fn)dlsym(embed.so, NSOMOD_WILL_LOGIC_ENTRY) : NULL;
    embed.skipInterp = embed.so ? (nsomod_skip_interp_fn)dlsym(embed.so, NSOMOD_SKIP_INTERP_ENTRY) : NULL;
    embed.hostSize = embed.so ? (nsomod_host_size_fn)dlsym(embed.so, NSOMOD_HOST_SIZE_ENTRY) : NULL;
    embed.lusHostSize = embed.so ? (nsolus_host_size_fn)dlsym(embed.so, "NsoLusHostSize") : NULL;
    embed.fillWindow = (embed.hostSize != NULL);
    embed.frameTexture = embed.so ? (nsomod_frame_texture_fn)dlsym(embed.so, NSOMOD_FRAME_TEXTURE_ENTRY) : NULL;
    embed.setTarget = embed.so ? (nsomod_set_target_fn)dlsym(embed.so, NSOMOD_SET_TARGET_ENTRY) : NULL;
    embed.rumblePad = embed.so ? (nsomod_rumble_pad_fn)dlsym(embed.so, NSOMOD_RUMBLE_PAD_ENTRY) : NULL;
    embed.inputPads = embed.so ? (nsomod_input_pads_fn)dlsym(embed.so, NSOMOD_INPUT_PADS_ENTRY) : NULL;
    embed.frameDt = embed.so ? (nsomod_frame_dt_fn)dlsym(embed.so, NSOMOD_FRAME_DT_ENTRY) : NULL;
    embed.raylibVersion = embed.so ? (nsomod_raylib_version_fn)dlsym(embed.so, NSOMOD_RAYLIB_VERSION_ENTRY) : NULL;
    embed.gameFps = embed.so ? (nsomod_game_fps_fn)dlsym(embed.so, NSOMOD_GAME_FPS_ENTRY) : NULL;
    embed.noLimitsFn = embed.so ? (nsomod_no_limits_fn)dlsym(embed.so, NSOMOD_NO_LIMITS_ENTRY) : NULL;
    Portset_SetGameFps(embed.gameFps != NULL);   /* the HUD toggle is only offered when this exists */
    /* a GPU-drawn port is placed by the window rules too (docs/PORT_CONTRACT.md 3) */
    embed.fillWindow = (embed.hostSize != NULL || embed.frameTexture != NULL);
}


/* The real time the next frame() covers (nsomod_frame_dt); rewind keeps each frame's step. */
static double embedRwDt[EMBED_RW_FRAMES];
static inline void Embed_SendDt(double seconds)
{
    if (embed.frameDt && seconds > 0.0) embed.frameDt(seconds);
}

/* Cache the NSO window size only when a port starts or the window is resized.
 * IsWindowResized() is raylib's one-shot flag, not a size poll. */
static void Embed_PublishHostSize(int w, int h)
{
    char bw[16], bh[16];
    if (w < 1 || h < 1) return;
    embed.refreshHz = GetMonitorRefreshRate(GetCurrentMonitor());   /* start and resize only */
    if (embed.hostW == w && embed.hostH == h) {
        if (embed.hostSize) embed.hostSize(w, h);
        if (embed.setTarget) embed.setTarget(w, h, embed.refreshHz);
        return;
    }
    embed.hostW = w;
    embed.hostH = h;
    Portset_SetWindow(w, h);   /* the aspect options follow this window (start and resize only) */
    snprintf(bw, sizeof bw, "%d", w);
    snprintf(bh, sizeof bh, "%d", h);
    setenv("NSO_WINDOW_WIDTH", bw, 1);
    setenv("NSO_WINDOW_HEIGHT", bh, 1);
    if (embed.hostSize) embed.hostSize(w, h);
    if (embed.setTarget) embed.setTarget(w, h, embed.refreshHz);   /* + refresh rate */
}

static void Embed_CacheHostSize(void)
{
    Embed_PublishHostSize(GetScreenWidth(), GetScreenHeight());
}

static void Embed_PortsetSyncWideNow(void);
static void Embed_SyncHostSize(void)
{
    if (!IsWindowResized()) return;
    Embed_CacheHostSize();
    Embed_PortsetSyncWideNow();   /* the window's aspect options changed: the port's widescreen switch follows */
}

/* NES turbo (padmap.h): the game's A / B with turbo fire rapidly while held, counted in the frames the game runs. */
static NsomodFrame Embed_CallFrame(const NsomodInput *in)
{
    static unsigned turboFrame;
    NsomodInput t;
    if (embedPadMap && embedPadKind == 0 && (embedPadMap->turbo[0] || embedPadMap->turbo[1])) {
        t = *in;
        t.a = PadMap_TurboPress(t.a, embedPadMap->turbo[0], turboFrame);
        t.b = PadMap_TurboPress(t.b, embedPadMap->turbo[1], turboFrame);
        turboFrame++;
        in = &t;
    }
    return Embed_CallFrameApi(embed.api, in);
}

static void Embed_AdoptFrameSize(int w, int h, int aspX, int aspY)
{
    Image img;
    if (w <= 0 || h <= 0) return;
    if (aspX > 0 && aspY > 0) { embed.aspX = aspX; embed.aspY = aspY; }
    else embed.aspX = embed.aspY = 0;
    if (embed.gpu) return;   /* zero-copy: embed.tex is the module's (Embed_GpuFrame) */
    if (w == embed.fbw && h == embed.fbh && embed.tex.id) return;
    if (embed.tex.id) UnloadTexture(embed.tex);
    img = GenImageColor(w, h, BLACK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    embed.tex = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(embed.tex, TEXTURE_FILTER_POINT);
    embed.fbw = w;
    embed.fbh = h;
    embed.blurReady = false;
}

static bool Embed_UseCrt(EmbedScreen sc);

/* A picture at the module's native size (NES ports: 256x240): pixel art, drawn with no filtering. */
static bool Embed_NativePicture(int w, int h)
{
    return embed.nativeW > 0 && w == embed.nativeW && h == embed.nativeH;
}

Rectangle Embed_Dest(EmbedScreen screen, float sw, float sh, int fw, int fh)
{
    if (screen.scale > 0 && embed.nativeW > 0 && embed.nativeH > 0)   /* SMBR: whole multiples of its native frame */
        return Embed_DestRectScale(screen.scale, sw, sh, embed.nativeW, embed.nativeH);
    if (embed.fillWindow && Embed_NativePicture(fw, fh) && !Embed_UseCrt(screen) && sw >= fw && sh >= fh)
        return Embed_DestRectFit(true, sw, sh, fw, fh);   /* Mednafen's integer scale: square pixels, centred */
    if (embed.fillWindow)
        return Embed_DestRectWindow(sw, sh, fw, fh, embed.nativeW, embed.nativeH, embed.aspX, embed.aspY);
    return Embed_DestForScreen(screen, sw, sh, fw, fh);
}


bool Embed_CanRewind(void) { return embed.active && !embed.external && embed.snap && embed.ring; }

void Embed_FrameSize(int *w, int *h)
{
    *w = embed.active ? embed.fbw : 0;
    *h = embed.active ? embed.fbh : 0;
}

double Embed_Fps(void) { return embed.active ? embed.fps : 0.0; }

void Embed_OpenMenu(void)
{
    if (embed.active && !embed.menuOpen && !embed.loadThreadStarted) Embed_SetMenu(true);
}

bool Embed_RewindHandoffReady(void)
{
    return embed.active && !embed.parked
        && Embed_RewindHandoffOk(embed.menuOpen, embed.slotsFocus, embed.crtOpen || embed.crtT > 0.0f
                                 || embed.portsetOpen || embed.portsetT > 0.0f
                                 || embed.padOpen || embed.padT > 0.0f,
                                 embed.quitting || embed.closing || embed.externalRestartRequested,
                                 embed.loadSlot != 0, embed.loadThreadStarted || embed.blackT > 0.0f);
}

void Embed_CloseMenuForRewind(void)
{
    if (!Embed_RewindHandoffReady()) return;
    embed.rewindHandoff = true;
    if (embed.external) embed.externalResumeRequested = true;   /* like Continue: the child is shown again (still paused) */
    Embed_SetMenu(false);
}

/* The game's sound made while rewinding or fast-forwarding is dropped. */
static void Embed_DropAudio(void)
{
    int16_t tmp[2 * EMBED_AUDIO_CHUNK];
    while (embed.api->audio_pull(tmp, EMBED_AUDIO_CHUNK) > 0) {}
}

static void Embed_DiscardRetainedModule(void)
{
    if (!embedRetainedSo) return;
    nsomod_get_api_fn get = (nsomod_get_api_fn)dlsym(embedRetainedSo, NSOMOD_ENTRY);
    const NsomodApi *api = get ? get() : NULL;
    if (api && api->keep_loaded) embedPersistentSeen = true;
    if (api && api->keep_loaded && api->shutdown) api->shutdown();
    dlclose(embedRetainedSo);
    embedRetainedSo = NULL;
    embedRetainedPath[0] = '\0';
}

static void Embed_SetStatus(const char *message)
{
    snprintf(embed.statusText, sizeof(embed.statusText), "%s", message ? message : "");
    embed.statusTimer = 2.5f;
}

bool Embed_Start(const char *modulePath, const char *dataPath, const char *stateDir, const char *stateLoad)
{
    if (embed.active) return false;
    memset(&embed, 0, sizeof(embed));
    memset(embedSnapFrame, 0, sizeof(embedSnapFrame));
    embedSnapPrimed = false;
    if (embedRetainedSo && strcmp(embedRetainedPath, modulePath) != 0)
        Embed_DiscardRetainedModule();
    if (embedRetainedSo && strcmp(embedRetainedPath, modulePath) == 0) {
        embed.so = embedRetainedSo;
        embed.reusedRetainedSo = true;
    } else {
        embed.so = dlopen(modulePath, RTLD_NOW | RTLD_LOCAL);
    }
    if (!embed.so) return false;
    nsomod_get_api_fn get = (nsomod_get_api_fn)dlsym(embed.so, NSOMOD_ENTRY);
    embed.api = get ? get() : NULL;
    embed.rumble = (nsomod_rumble_fn)dlsym(embed.so, NSOMOD_RUMBLE_ENTRY);
    Embed_SnapBind();
    Embed_BindPort();
    snprintf(embed.data, sizeof(embed.data), "%s", dataPath);
    snprintf(embed.module, sizeof(embed.module), "%s", modulePath);
    embed.cfg = (NsomodConfig){ .data_path = embed.data, .sample_rate = EMBED_SAMPLE_RATE };
    Embed_CacheHostSize();
    if (!embed.api || embed.api->version < NSOMOD_API_VERSION_MIN || embed.api->version > NSOMOD_API_VERSION
        || !Embed_RaylibVersionOk(embed.raylibVersion) || embed.api->fb_w <= 0 || embed.api->fb_h <= 0
        || (embed.api->channels != 1 && embed.api->channels != 2) || !embed.api->init(&embed.cfg)) {
        if (embed.so && !embed.reusedRetainedSo) dlclose(embed.so);
        free(embed.ring);
        memset(&embed, 0, sizeof(embed));
        return false;
    }
    embed.moduleInitialized = true;
    Embed_PortsetSyncWideNow();   /* the port's widescreen switch follows its aspect setting */
    if (stateLoad && stateLoad[0] && !embed.api->state_load) {
        embed.api->shutdown();
        embed.moduleInitialized = false;
        if (!embed.reusedRetainedSo) dlclose(embed.so);
        free(embed.ring);
        memset(&embed, 0, sizeof(embed));
        return false;
    }
    embed.nativeW = embed.api->fb_w;
    embed.nativeH = embed.api->fb_h;
    embed.fbw = embed.api->fb_w;
    embed.fbh = embed.api->fb_h;
    embed.channels = embed.api->channels;
    embed.fps = embed.api->fps;
    if (stateDir && embed.api->state_save && embed.api->state_load
        && (DirectoryExists(stateDir) || MakeDirectory(stateDir) == 0))
        snprintf(embed.stateDir, sizeof(embed.stateDir), "%s", stateDir);

    Image img = GenImageColor(embed.fbw, embed.fbh, BLACK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    embed.tex = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(embed.tex, TEXTURE_FILTER_POINT);

    if (!IsAudioDeviceReady()) {
        InitAudioDevice();
        embed.ownAudioDevice = IsAudioDeviceReady();
    }
    if (IsAudioDeviceReady()) {
        SetAudioStreamBufferSizeDefault(EMBED_AUDIO_CHUNK);
        embed.stream = LoadAudioStream(EMBED_SAMPLE_RATE, 16, (unsigned int)embed.channels);
        SetAudioStreamBufferSizeDefault(0);
        embed.audio = IsAudioStreamValid(embed.stream);
        if (embed.audio) PlayAudioStream(embed.stream);
    } else {
        embed.audio = false;
    }
    atomic_init(&embed.loadDone, false);
    atomic_init(&embed.loadOk, false);

    SetExitKey(KEY_NULL);   /* ESC must not close NSO mid-game */
    embed.active = true;
    if (stateLoad && stateLoad[0] && !Embed_BeginLoad(stateLoad)) {
        Embed_Stop();
        return false;
    }
    return true;
}

void Embed_Stop(void)
{
    if (!embed.active) return;
    N64Pad_Rumble(0.0f);
    for (int p = 1; p < N64PAD_MAX_RUMBLE; p++) N64Pad_RumblePad(p, 0.0f);
    if (embedVsync) { ClearWindowState(FLAG_VSYNC_HINT); embedVsync = false; }   /* the menus keep main.c's timer */
    if (embedLoopFps != 60) { SetTargetFPS(60); embedLoopFps = 60; }   /* main.c's FPS */
    if (embed.loadThreadStarted) {
        pthread_join(embed.loadThread, NULL);
        embed.loadThreadStarted = false;
    }
    if (embed.so) {
        if (embed.api && embed.api->keep_loaded) {
            /* A persistent module may keep its live session while NSO is at
               Game Selection. Re-entry calls init() to resume that session. */
            embedRetainedSo = embed.so;
            embedPersistentSeen = true;
            snprintf(embedRetainedPath, sizeof(embedRetainedPath), "%s", embed.module);
        } else {
            if (embed.moduleInitialized && embed.api) embed.api->shutdown();
            embed.moduleInitialized = false;
            dlclose(embed.so);
            if (embed.so == embedRetainedSo) {
                embedRetainedSo = NULL;
                embedRetainedPath[0] = '\0';
            }
        }
    }
    if (embed.audio) UnloadAudioStream(embed.stream);
    if (embed.ownAudioDevice) CloseAudioDevice();
    if (embed.gpu) {   /* Zero-copy picture: embed.tex is the module's (not NSO's to unload); the RGB24 one waits in cpuTex */
        if (embed.holdRt.id) UnloadRenderTexture(embed.holdRt);
        embed.holdRt = (RenderTexture2D){ 0 };
        embed.tex = embed.cpuTex;
        embed.gpu = false;
    }
    UnloadTexture(embed.tex);
    if (embed.blurA.id) { UnloadRenderTexture(embed.blurA); UnloadRenderTexture(embed.blurB); }
    for (int i = 0; i < EMBED_SLOTS; i++) if (embed.thumb[i].id) UnloadTexture(embed.thumb[i]);
#if defined(__linux__)
    if (embed.externalDisplay) XCloseDisplay((Display *)embed.externalDisplay);
#endif
    free(embed.externalFrameRGB);
    free(embed.ring);
    SetExitKey(KEY_ESCAPE);
    memset(&embed, 0, sizeof(embed));
}

void Embed_Unload(void)
{
    Embed_Stop();
    Embed_DiscardRetainedModule();
}

bool Embed_IsActive(void) { return embed.active; }

/* Host symbol of LUS-based module games (libultraship src/fast/Fast3dGui.cpp calls it every frame):
 * the largest size the game may render at in NSO's window. Exported with the raylib API
 * (nobuild.c (write_dynlist), tools/host-exports.txt), so a module that leaves it undefined still
 * loads. A module built with its own copy (-Bsymbolic) keeps using that one. */
__attribute__((visibility("default"), used)) bool NsoLusEmbedHost(int *w, int *h)
{
    return Embed_LusHostSize(embed.lusHostSize, embed.hostW, embed.hostH, w, h);
}
bool Embed_IsLeaving(void) { return embed.active && (embed.quitting || embed.closing); }
bool Embed_IsClosing(void) { return embed.active && embed.closing; }
bool Embed_NeedsFastExit(void) { return embedPersistentSeen; }
bool Embed_IsParked(void) { return embed.active && embed.parked; }
bool Embed_IsExternal(void) { return embed.active && embed.external; }
unsigned long Embed_ExternalWindow(void) { return embed.externalWindow; }
const char *Embed_StateDir(void) { return embed.stateDir; }

void Embed_Park(void)
{
    if (!embed.active || embed.parked) return;
    N64Pad_Rumble(0.0f);
    if (embed.audio) PauseAudioStream(embed.stream);
    embed.menuOpen = false;
    embed.menuT = 0.0f;
    embed.crtOpen = false;
    embed.crtT = 0.0f;
    embed.portsetOpen = false;
    embed.portsetT = 0.0f;
    embed.padOpen = false;
    embed.padT = 0.0f;
    embed.quitting = false;
    embed.closing = false;
    embed.externalResumeRequested = false;
    embed.externalRestartRequested = false;
    embed.externalLoadRequested = embed.externalLoadPending = embed.externalLoaded = false;
    embed.acc = 0.0; embed.dtPend = 0.0;
    embed.parked = true;
    SetExitKey(KEY_ESCAPE);   /* at Game Selection ESC quits NSO as usual (the game is closed first) */
}

void Embed_Unpark(void)
{
    if (!embed.active || !embed.parked) return;
    embed.parked = false;
    Embed_CacheHostSize();
    SetExitKey(KEY_NULL);
    if (embed.audio && embed.blackT <= 0.0f && !embed.loadThreadStarted)
        ResumeAudioStream(embed.stream);
}

bool Embed_WriteMenuAction(const char *menuDir, const char *action, int slot)
{
    char path[1200], tmp[1240];
    int n;
    if (!menuDir || !menuDir[0] || !action || !action[0]) return false;
    n = snprintf(path, sizeof(path), "%s/nso-menu-action", menuDir);
    if (n < 0 || (size_t)n >= sizeof(path)) return false;
    n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return false;
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%s %d\n", action, slot) > 0;
    if (fclose(f) != 0) ok = false;
    if (ok && rename(tmp, path) != 0) ok = false;
    if (!ok) remove(tmp);
    return ok;
}

static bool Embed_BindDown(const PadBind *b)
{
    const int gp1 = embedPlayerPad[0];
    return (b->key && IsKeyDown(b->key))
        || (b->pad >= 0 && IsGamepadAvailable(gp1) && IsGamepadButtonDown(gp1, b->pad))
        || (b->jsKind != PAD_JS_NONE && JsPad_Down(b->jsKind, b->jsIdx));
}

/* Keyboard: arrows, X = A, Z = B, Enter = Start, Right Shift = Select (an NES or SNES game
 * with a custom controller mapping, padmap.h, reads its buttons from it);
 * SNES also S = X, A = Y, C = L, V = R (the smw port's own defaults);
 * N64 also Left Shift = Z, I / J / K / L = C buttons (right stick); an N64 custom map
 * (embedPadMap, kind 2) replaces all of these: D-pad, stick directions (full tilt, the analog stick still
 * counts when none is held), Start, A, B, Z, L, R and the C directions.
 * Gamepad: D-pad / left stick, Nintendo A / B / X / Y (nso.h), L1 / R1, Start, Select;
 * N64 also the sticks as analog, ZL = Z (the N64 pad's Z trigger; ZR opens the Suspend Menu). */
static NsomodInput Embed_ReadPad(void)
{
    const int gp1 = embedPlayerPad[0];
    NsomodInput in = {
        .up = IsKeyDown(KEY_UP), .down = IsKeyDown(KEY_DOWN),
        .left = IsKeyDown(KEY_LEFT), .right = IsKeyDown(KEY_RIGHT),
        .a = IsKeyDown(KEY_X), .b = IsKeyDown(KEY_Z), .x = IsKeyDown(KEY_S), .y = IsKeyDown(KEY_A),
        .l = IsKeyDown(KEY_C), .r = IsKeyDown(KEY_V),
        .start = IsKeyDown(KEY_ENTER), .select = IsKeyDown(KEY_RIGHT_SHIFT),
        .rx = (float)(IsKeyDown(KEY_L) - IsKeyDown(KEY_J)), .ry = (float)(IsKeyDown(KEY_K) - IsKeyDown(KEY_I)),
        .z = IsKeyDown(KEY_LEFT_SHIFT),
    };
    if (IsGamepadAvailable(gp1)) {
        float lx = GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_X);
        float ly = GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_Y);
        float rx, ry;
        N64Pad_RightAxes(gp1, &rx, &ry);   /* Switch-mode N64 pad: its C buttons */
        in.lx = lx;
        in.ly = ly;
        if (fabsf(rx) > fabsf(in.rx)) in.rx = rx;
        if (fabsf(ry) > fabsf(in.ry)) in.ry = ry;
        in.z |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
        in.up |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_FACE_UP) || ly < -0.5f;
        in.down |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || ly > 0.5f;
        in.left |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || lx < -0.5f;
        in.right |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || lx > 0.5f;
        in.a |= IsGamepadButtonDown(gp1, NSO_BTN_A);
        in.b |= IsGamepadButtonDown(gp1, NSO_BTN_B);
        in.x |= IsGamepadButtonDown(gp1, NSO_BTN_X);
        in.y |= IsGamepadButtonDown(gp1, NSO_BTN_Y);
        in.l |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_LEFT_TRIGGER_1);
        in.r |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
        in.start |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_MIDDLE_RIGHT);
        in.select |= IsGamepadButtonDown(gp1, GAMEPAD_BUTTON_MIDDLE_LEFT);
    }
    if (embedPadMap && embedPadKind == 2) {   /* N64: D-pad, stick (digital, over the analog), buttons, C buttons */
        const PadSysMap *m = embedPadMap;
        bool gp = IsGamepadAvailable(gp1);
        float lx = gp ? GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_X) : 0.0f;
        float ly = gp ? GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_Y) : 0.0f;
        float rx = 0.0f, ry = 0.0f;
        float sx = (float)(Embed_BindDown(&m->b[N64_BTN_SRIGHT]) - Embed_BindDown(&m->b[N64_BTN_SLEFT]));
        float sy = (float)(Embed_BindDown(&m->b[N64_BTN_SDOWN]) - Embed_BindDown(&m->b[N64_BTN_SUP]));
        float cx = (float)(Embed_BindDown(&m->b[N64_BTN_CRIGHT]) - Embed_BindDown(&m->b[N64_BTN_CLEFT]));
        float cy = (float)(Embed_BindDown(&m->b[N64_BTN_CDOWN]) - Embed_BindDown(&m->b[N64_BTN_CUP]));
        if (gp) N64Pad_RightAxes(gp1, &rx, &ry);
        in.up = Embed_BindDown(&m->b[N64_BTN_UP]);
        in.down = Embed_BindDown(&m->b[N64_BTN_DOWN]);
        in.left = Embed_BindDown(&m->b[N64_BTN_LEFT]);
        in.right = Embed_BindDown(&m->b[N64_BTN_RIGHT]);
        in.lx = sx != 0.0f ? sx : lx;
        in.ly = sy != 0.0f ? sy : ly;
        in.rx = cx != 0.0f ? cx : rx;
        in.ry = cy != 0.0f ? cy : ry;
        in.start = Embed_BindDown(&m->b[N64_BTN_START]);
        in.a = Embed_BindDown(&m->b[N64_BTN_A]);
        in.b = Embed_BindDown(&m->b[N64_BTN_B]);
        in.z = Embed_BindDown(&m->b[N64_BTN_Z]);
        in.l = Embed_BindDown(&m->b[N64_BTN_L]);
        in.r = Embed_BindDown(&m->b[N64_BTN_R]);
        in.x = in.y = in.select = false;
    } else if (embedPadMap && embedPadKind <= 1) {   /* only the systems the modules run take the NES / SNES order */
        const PadSysMap *m = embedPadMap;
        bool gp = IsGamepadAvailable(gp1);
        float lx = gp ? GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_X) : 0.0f;
        float ly = gp ? GetGamepadAxisMovement(gp1, GAMEPAD_AXIS_LEFT_Y) : 0.0f;
        in.up = Embed_BindDown(&m->b[NES_BTN_UP]) || ly < -0.5f;
        in.down = Embed_BindDown(&m->b[NES_BTN_DOWN]) || ly > 0.5f;
        in.left = Embed_BindDown(&m->b[NES_BTN_LEFT]) || lx < -0.5f;
        in.right = Embed_BindDown(&m->b[NES_BTN_RIGHT]) || lx > 0.5f;
        in.select = Embed_BindDown(&m->b[NES_BTN_SELECT]);
        in.start = Embed_BindDown(&m->b[NES_BTN_START]);
        if (embedPadKind == 1) {   /* the SNES order; ZL / ZR are not the games' */
            in.b = Embed_BindDown(&m->b[SNES_BTN_B]);
            in.a = Embed_BindDown(&m->b[SNES_BTN_A]);
            in.y = Embed_BindDown(&m->b[SNES_BTN_Y]);
            in.x = Embed_BindDown(&m->b[SNES_BTN_X]);
            in.l = Embed_BindDown(&m->b[SNES_BTN_L]);
            in.r = Embed_BindDown(&m->b[SNES_BTN_R]);
        } else {
            in.b = Embed_BindDown(&m->b[NES_BTN_B]);
            in.a = Embed_BindDown(&m->b[NES_BTN_A]);
        }
    }
    return in;
}

/* Samples go out in whole chunks; while none is ready raylib plays silence. */
/* NSO_PERF_LOG=<file>: the performance gate's log (tools/perfgate/perfgate.sh): one line per NSO tick
 * that ran the game ("F <time> <ms in frame()> <frames>"), per rewind snapshot ("S <time> <ms>") and per
 * audio underrun ("U <time>": the sound NSO had queued ran out before the next 1024 samples). Its runs
 * are silent: the master volume stays 0 (the device still plays, so the underruns are real). */
static FILE *embedPerf;
static bool embedPerfChecked;
static double embedPerfPlayEnd;   /* when the queued sound runs out (GetTime) */
static int embedPerfLines;
static FILE *Embed_Perf(void)
{
    if (!embedPerfChecked) {
        embedPerfChecked = true;
        const char *path = getenv("NSO_PERF_LOG");
        if (path && path[0]) embedPerf = fopen(path, "w");
    }
    if (embedPerf) SetMasterVolume(0.0f);
    return embedPerf;
}
static void Embed_PerfLine(char kind, double t, double ms, int n)
{
    FILE *f = Embed_Perf();
    if (!f) return;
    fprintf(f, "%c %.6f %.3f %d\n", kind, t, ms, n);
    if (++embedPerfLines % 64 == 0) fflush(f);
}
static void Embed_PerfSave(void *buf)
{
    if (!Embed_Perf()) { embed.snap->save(buf); return; }
    const double t0 = GetTime();
    embed.snap->save(buf);
    Embed_PerfLine('S', t0, (GetTime() - t0) * 1000.0, 0);
}

static void Embed_PumpAudio(void)
{
    if (!embed.audio) return;
    for (;;) {
        embed.pendN += embed.api->audio_pull(embed.pend + embed.pendN * embed.channels,
                                             EMBED_AUDIO_CHUNK - embed.pendN);
        if (embed.pendN == 0) return;   /* no more audio available */
        if (!IsAudioStreamProcessed(embed.stream)) return;
        /* Push whatever we have immediately, whatever size.  Waiting for a
         * full EMBED_AUDIO_CHUNK causes burst-pushing (crackling) when the
         * stream alternates between full and empty. */
        {
            int pushed = embed.pendN;
            UpdateAudioStream(embed.stream, embed.pend, pushed);
            embed.pendN = 0;
            if (embedPerf) {
                const double now = GetTime(), chunk = (double)pushed / 48000.0;
                if (embedPerfPlayEnd > 0.0 && now > embedPerfPlayEnd + 0.002) Embed_PerfLine('U', now, (now - embedPerfPlayEnd) * 1000.0, 0);
                embedPerfPlayEnd = (now > embedPerfPlayEnd ? now : embedPerfPlayEnd) + chunk;
            }
        }
    }
}

/* Reset Game: a fresh copy of the module, so no static of the port survives
 * (smw cannot reset itself without a ROM). */
static bool Embed_NoLimitsOn(void) { return CrtEffect_Resolve(embed.noLimitsGame, embed.noLimitsSys); }
static void Embed_SendNoLimits(void)
{
    if (embed.noLimitsFn && embed.noLimitsKey[0]) embed.noLimitsFn(Embed_NoLimitsOn());
}

void Embed_SetNoLimits(const char *cfgPath, const char *key, bool sysOn)
{
    snprintf(embed.noLimitsCfg, sizeof(embed.noLimitsCfg), "%s", cfgPath ? cfgPath : "");
    snprintf(embed.noLimitsKey, sizeof(embed.noLimitsKey), "%s", key ? key : "");
    embed.noLimitsSys = sysOn;
    embed.noLimitsGame = (signed char)CrtEffect_Load(embed.noLimitsCfg, embed.noLimitsKey);
    Embed_SendNoLimits();
}

static bool Embed_Reload(void)
{
    if (!embed.so || !embed.api || !embed.moduleInitialized) return false;
    Embed_HoldPicture();
    if (embed.api->keep_loaded) {
        embed.api->shutdown();
        embed.moduleInitialized = false;
        Embed_CacheHostSize();
        if (!embed.api->init(&embed.cfg)) return false;
        embed.moduleInitialized = true;
        Embed_PortsetSyncWideNow();   /* the port's widescreen switch follows its aspect setting */
        Embed_SendNoLimits();
        embed.pendN = 0;
        embed.last = NULL;
        Embed_RewindClear();
        return true;
    }
    embed.api->shutdown();
    embed.moduleInitialized = false;
    void *oldSo = embed.so;
    embed.so = NULL;
    embed.api = NULL;
    embed.rumble = NULL;
    embed.snap = NULL;   /* the old copy's */
    N64Pad_Rumble(0.0f);
    if (oldSo == embedRetainedSo) {
        embedRetainedSo = NULL;
        embedRetainedPath[0] = '\0';
    }
    dlclose(oldSo);

    embed.so = dlopen(embed.module, RTLD_NOW | RTLD_LOCAL);
    nsomod_get_api_fn get = embed.so ? (nsomod_get_api_fn)dlsym(embed.so, NSOMOD_ENTRY) : NULL;
    embed.rumble = embed.so ? (nsomod_rumble_fn)dlsym(embed.so, NSOMOD_RUMBLE_ENTRY) : NULL;
    Embed_SnapBind();
    Embed_BindPort();
    const NsomodApi *api = get ? get() : NULL;
    if (!api || api->version < NSOMOD_API_VERSION_MIN || api->version > NSOMOD_API_VERSION
        || !Embed_RaylibVersionOk(embed.raylibVersion) || api->fb_w != embed.nativeW
        || api->fb_h != embed.nativeH || api->channels != embed.channels || !api->init) {
        if (embed.so) dlclose(embed.so);
        embed.so = NULL;
        embed.api = NULL;
        return false;
    }
    embed.api = api;
    Embed_CacheHostSize();
    if (!api->init(&embed.cfg)) return false;
    embed.moduleInitialized = true;
    Embed_PortsetSyncWideNow();   /* the port's widescreen switch follows its aspect setting */
    Embed_SendNoLimits();
    embed.pendN = 0;
    embed.last = NULL;   /* the old copy's buffer */
    Embed_RewindClear();
    return true;
}

/* Slot i (0-based) file with ext; false if it does not fit. */
static bool Embed_SlotPath(char *out, size_t n, int i, const char *ext)
{
    char name[32];
    snprintf(name, sizeof(name), "Suspend point %d", i + 1);
    return Ss_Path(out, n, embed.stateDir, name, ext) == 0;
}

static bool Embed_ExternalCommand(const char *action, int slot)
{
    char path[1200], tmp[1240];
    int n = snprintf(path, sizeof(path), "%s/nso-menu-action", embed.stateDir);
    if (!embed.external || n < 0 || (size_t)n >= sizeof(path)) return false;
    n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return false;
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%s %d\n", action, slot) > 0;
    if (fclose(f) != 0) ok = false;
    if (ok && rename(tmp, path) != 0) ok = false;
    if (!ok) remove(tmp);
    return ok;
}

static unsigned char Embed_XChannel(unsigned long pixel, unsigned long mask)
{
    if (!mask) return 0;
    unsigned int shift = (unsigned int)__builtin_ctzl(mask);
    unsigned long maxValue = mask >> shift;
    return (unsigned char)((((pixel & mask) >> shift) * 255UL + maxValue / 2) / maxValue);
}

static int embedXErrorCode;
static int Embed_XErrorTrap(Display *display, XErrorEvent *error)
{
    (void)display;
    embedXErrorCode = error->error_code;
    return 0;
}

bool Embed_StartExternal(const char *stateDir, unsigned long childWindow, bool stateSlots)
{
    if (embed.active || !stateDir || !stateDir[0] || !childWindow) return false;
    memset(&embed, 0, sizeof(embed));
    embed.external = true;
    embed.externalSlots = stateSlots;
    embed.active = true;
    embed.fps = 60.0;
    snprintf(embed.stateDir, sizeof(embed.stateDir), "%s", stateDir);
#if defined(__linux__)
    Display *display = XOpenDisplay(NULL);
    XWindowAttributes attrs = {};
    Window root = 0, parent = 0;
    Window *children = NULL;
    unsigned int childCount = 0;
    void *hostHandle = GetWindowHandle();
    unsigned long expectedParent = hostHandle ? *(unsigned long *)hostHandle : 0;
    XErrorHandler previousHandler = display ? XSetErrorHandler(Embed_XErrorTrap) : NULL;
    embedXErrorCode = 0;
    Status attrsOk = display ? XGetWindowAttributes(display, (Window)childWindow, &attrs) : 0;
    Status treeOk = attrsOk ? XQueryTree(display, (Window)childWindow, &root, &parent, &children, &childCount) : 0;
    if (display) XSync(display, False);
    int queryError = embedXErrorCode;
    if (display) XSetErrorHandler(previousHandler);
    if (!display || !attrsOk || !treeOk || queryError != 0
        || attrs.map_state != IsViewable || attrs.width <= 0 || attrs.height <= 0
        || attrs.width > 8192 || attrs.height > 8192 || parent == root
        || expectedParent == 0 || (unsigned long)parent != expectedParent) {
        if (children) XFree(children);
        if (display) XCloseDisplay(display);
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
    if (children) XFree(children);
    previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XImage *shot = XGetImage(display, (Window)childWindow, 0, 0, (unsigned int)attrs.width,
                             (unsigned int)attrs.height, AllPlanes, ZPixmap);
    XSync(display, False);
    int captureError = embedXErrorCode;
    XSetErrorHandler(previousHandler);
    if (!shot || captureError != 0) {
        if (shot) XDestroyImage(shot);
        XCloseDisplay(display);
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
    embed.fbw = attrs.width;
    embed.fbh = attrs.height;
    Image img = GenImageColor(embed.fbw, embed.fbh, BLACK);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    if (!img.data) {
        XDestroyImage(shot);
        XCloseDisplay(display);
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
    unsigned char *pixels = (unsigned char *)img.data;
    for (int y = 0; y < embed.fbh; y++) {
        for (int x = 0; x < embed.fbw; x++) {
            unsigned long px = XGetPixel(shot, x, y);
            size_t i = ((size_t)y * (size_t)embed.fbw + (size_t)x) * 3;
            pixels[i + 0] = Embed_XChannel(px, shot->red_mask);
            pixels[i + 1] = Embed_XChannel(px, shot->green_mask);
            pixels[i + 2] = Embed_XChannel(px, shot->blue_mask);
        }
    }
    XDestroyImage(shot);
    size_t frameBytes = (size_t)embed.fbw * (size_t)embed.fbh * 3;
    embed.externalFrameRGB = (unsigned char *)malloc(frameBytes);
    if (!embed.externalFrameRGB) {
        UnloadImage(img);
        XCloseDisplay(display);
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
    memcpy(embed.externalFrameRGB, img.data, frameBytes);
    embed.externalWindow = childWindow;
    embed.externalParent = (unsigned long)parent;
    embed.externalDisplay = display;
    SetExitKey(KEY_NULL);
    embed.tex = LoadTextureFromImage(img);
    UnloadImage(img);
    SetTextureFilter(embed.tex, crtSession.rawFrames ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);   /* rawFrames: the CRT shader sees 480 lines */
    if (!embed.tex.id) {
        XCloseDisplay(display);
        embed.externalDisplay = NULL;
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
    previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XUnmapWindow(display, (Window)childWindow);
    XSetInputFocus(display, parent, RevertToParent, CurrentTime);
    XSync(display, False);
    int hideError = embedXErrorCode;
    XSetErrorHandler(previousHandler);
    if (hideError != 0) {
        previousHandler = XSetErrorHandler(Embed_XErrorTrap);
        embedXErrorCode = 0;
        XMapRaised(display, (Window)childWindow);
        XSetInputFocus(display, (Window)childWindow, RevertToParent, CurrentTime);
        XSync(display, False);
        XSetErrorHandler(previousHandler);
        Embed_ExternalCommand("resume", 0);
        Embed_Stop();
        return false;
    }
#else
    Embed_ExternalCommand("resume", 0);
    Embed_Stop();
    return false;
#endif
    Embed_SetMenu(true);
    embed.menuT = 0.0f;
    return true;
}

int Embed_ExternalResult(void)
{
    return embed.externalResult;
}

void Embed_ExternalSetChildVisible(bool visible)
{
#if defined(__linux__)
    Display *display = (Display *)embed.externalDisplay;
    if (!embed.external || !display || !embed.externalWindow) return;
    XErrorHandler previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    if (visible) {
        XMapRaised(display, (Window)embed.externalWindow);
        XSetInputFocus(display, (Window)embed.externalWindow, RevertToParent, CurrentTime);
    } else {
        XUnmapWindow(display, (Window)embed.externalWindow);
        if (embed.externalParent) XSetInputFocus(display, (Window)embed.externalParent, RevertToParent, CurrentTime);
    }
    XSync(display, False);
    int errorCode = embedXErrorCode;
    XSetErrorHandler(previousHandler);
    if (errorCode != 0) fprintf(stderr, "NSO: X11 error %d while changing hosted game visibility\n", errorCode);
#else
    (void)visible;
#endif
}

void Embed_ShowExternalWindow(unsigned long window)
{
#if defined(__linux__)
    if (!window) return;
    Display *display = XOpenDisplay(NULL);
    if (!display) return;
    XErrorHandler previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XMapRaised(display, (Window)window);
    XSync(display, False);
    if (embedXErrorCode == 0) XSetInputFocus(display, (Window)window, RevertToParent, CurrentTime);
    XSync(display, False);
    XSetErrorHandler(previousHandler);
    XCloseDisplay(display);
#else
    (void)window;
#endif
}

#if defined(__linux__)
static Display *exitOvDpy;
static Window exitOvWin;
static bool exitOvMapped;

static Window Embed_HostWindow(void)
{
    void *hostHandle = GetWindowHandle();
    return hostHandle ? (Window)*(unsigned long *)hostHandle : 0;
}

static bool Embed_CompositorActive(Display *dpy)
{
    if (!dpy) return false;
    Atom cm = XInternAtom(dpy, "_NET_WM_CM_S0", False);
    return XGetSelectionOwner(dpy, cm) != None;
}

static void Embed_ExitOverlaySetOpacity(Display *dpy, Window win, float opacity)
{
    unsigned long val;
    Atom atom;
    if (opacity <= 0.0f) val = 0;
    else if (opacity >= 1.0f) val = 0xffffffffUL;
    else val = (unsigned long)(opacity * 65535.0f) * 0x10001UL;
    atom = XInternAtom(dpy, "_NET_WM_WINDOW_OPACITY", False);
    XChangeProperty(dpy, win, atom, XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)&val, 1);
}

static Atom Embed_ExitOverlayAtom(Display *dpy)
{
    return XInternAtom(dpy, "NSO_EXIT_OVERLAY", False);
}

static void Embed_ExitOverlayMark(Display *dpy, Window win)
{
    unsigned long one = 1;
    Atom atom = Embed_ExitOverlayAtom(dpy);
    XChangeProperty(dpy, win, atom, XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)&one, 1);
}

/* Keep (or return) keyboard focus on NSO so the overlay never steals it
 * under a focus-follows-mouse WM, and so Destroy does not leave NSO unfocused. */
static void Embed_ExitOverlayFocusHost(Display *dpy)
{
    Window parent = Embed_HostWindow();
    if (!dpy || !parent) return;
    XSetInputFocus(dpy, parent, RevertToParent, CurrentTime);
}

/* Destroy any leftover overlay from a previous exit (failed destroy, or a
 * previous Display connection) so a second leave cannot stack another one. */
static void Embed_ExitOverlaySweep(Display *dpy, Window parent)
{
    Window root = 0, p = 0, *children = NULL;
    unsigned int n = 0;
    Atom atom;
    if (!dpy || !parent) return;
    atom = Embed_ExitOverlayAtom(dpy);
    if (!XQueryTree(dpy, parent, &root, &p, &children, &n) || !children) return;
    for (unsigned int i = 0; i < n; i++) {
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nitems = 0, bytes = 0;
        unsigned char *data = NULL;
        if (children[i] == exitOvWin) continue;
        if (XGetWindowProperty(dpy, children[i], atom, 0, 1, False, XA_CARDINAL,
                               &actualType, &actualFormat, &nitems, &bytes, &data) == Success
            && actualType == XA_CARDINAL) {
            Embed_ExitOverlaySetOpacity(dpy, children[i], 0.0f);
            XUnmapWindow(dpy, children[i]);
            XDestroyWindow(dpy, children[i]);
        }
        if (data) XFree(data);
    }
    XFree(children);
}
#endif

void Embed_ExitOverlaySet(float opacity)
{
#if defined(__linux__)
    Window parent = Embed_HostWindow();
    int sw, sh;
    XErrorHandler previousHandler;
    bool compositor;
    if (!parent) return;
    opacity = Clamp(opacity, 0.0f, 1.0f);
    if (!exitOvDpy) {
        exitOvDpy = XOpenDisplay(NULL);
        if (!exitOvDpy) return;
    }
    sw = GetScreenWidth();
    sh = GetScreenHeight();
    if (sw < 1) sw = 1;
    if (sh < 1) sh = 1;
    previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    Embed_ExitOverlaySweep(exitOvDpy, parent);
    if (!exitOvWin) {
        XSetWindowAttributes swa = { 0 };
        swa.override_redirect = True;
        swa.background_pixel = BlackPixel(exitOvDpy, DefaultScreen(exitOvDpy));
        swa.border_pixel = 0;
        swa.event_mask = 0;
        swa.do_not_propagate_mask = KeyPressMask | KeyReleaseMask | ButtonPressMask
            | ButtonReleaseMask | PointerMotionMask;
        exitOvWin = XCreateWindow(exitOvDpy, parent, 0, 0,
                                  (unsigned)sw, (unsigned)sh, 0,
                                  CopyFromParent, InputOutput, CopyFromParent,
                                  CWOverrideRedirect | CWBackPixel | CWBorderPixel
                                  | CWEventMask | CWDontPropagate, &swa);
        if (exitOvWin) {
            Embed_ExitOverlayMark(exitOvDpy, exitOvWin);
            Embed_ExitOverlaySetOpacity(exitOvDpy, exitOvWin, 0.0f);
        }
    } else {
        XMoveResizeWindow(exitOvDpy, exitOvWin, 0, 0, (unsigned)sw, (unsigned)sh);
    }
    if (!exitOvWin) {
        XSetErrorHandler(previousHandler);
        return;
    }
    compositor = Embed_CompositorActive(exitOvDpy);
    Embed_ExitOverlaySetOpacity(exitOvDpy, exitOvWin, opacity);
    /* No compositor: an unmapped-to-mapped window is instantly opaque, so keep
     * it hidden until the fade reaches 1 and a GL fade can run underneath. */
    if (!compositor && opacity < 1.0f) {
        if (exitOvMapped) {
            XUnmapWindow(exitOvDpy, exitOvWin);
            exitOvMapped = false;
        }
    } else if (!exitOvMapped) {
        XMapRaised(exitOvDpy, exitOvWin);
        exitOvMapped = true;
    } else {
        XRaiseWindow(exitOvDpy, exitOvWin);
    }
    Embed_ExitOverlayFocusHost(exitOvDpy);
    XSync(exitOvDpy, False);
    XSetErrorHandler(previousHandler);
#else
    (void)opacity;
#endif
}

void Embed_ExitOverlayDestroy(void)
{
#if defined(__linux__)
    Window parent = Embed_HostWindow();
    Display *dpy = exitOvDpy;
    XErrorHandler previousHandler;
    bool opened = false;
    if (!dpy) {
        dpy = XOpenDisplay(NULL);
        opened = (dpy != NULL);
    }
    if (dpy) {
        previousHandler = XSetErrorHandler(Embed_XErrorTrap);
        embedXErrorCode = 0;
        /* Drop opacity to 0 and sync before unmap so picom's unmap fade has
         * nothing visible to leave behind as a ghost rectangle. */
        if (exitOvWin) {
            Embed_ExitOverlaySetOpacity(dpy, exitOvWin, 0.0f);
            XSync(dpy, False);
            if (exitOvMapped) XUnmapWindow(dpy, exitOvWin);
            XSync(dpy, False);
            XDestroyWindow(dpy, exitOvWin);
            XSync(dpy, False);
        }
        exitOvWin = 0;
        exitOvMapped = false;
        Embed_ExitOverlaySweep(dpy, parent);
        Embed_ExitOverlayFocusHost(dpy);
        XSync(dpy, False);
        XSetErrorHandler(previousHandler);
        if (exitOvDpy) {
            XCloseDisplay(exitOvDpy);
            exitOvDpy = NULL;
        } else if (opened) {
            XCloseDisplay(dpy);
        }
    } else {
        exitOvWin = 0;
        exitOvMapped = false;
    }
#endif
}

bool Embed_ExternalChildGone(void)
{
#if defined(__linux__)
    Display *display;
    XWindowAttributes attrs = { 0 };
    XErrorHandler previousHandler;
    Status ok;
    int err;
    if (!embed.external || !embed.externalWindow) return true;
    display = (Display *)embed.externalDisplay;
    if (!display) return true;
    previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    ok = XGetWindowAttributes(display, (Window)embed.externalWindow, &attrs);
    XSync(display, False);
    err = embedXErrorCode;
    XSetErrorHandler(previousHandler);
    if (!ok || err != 0) return true;
    return attrs.map_state != IsViewable;
#else
    return true;
#endif
}

bool Embed_WindowIsViewable(unsigned long window)
{
#if defined(__linux__)
    Display *display;
    XWindowAttributes attrs = { 0 };
    XErrorHandler previousHandler;
    Status ok;
    int err;
    if (!window) return false;
    display = XOpenDisplay(NULL);
    if (!display) return false;
    previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    ok = XGetWindowAttributes(display, (Window)window, &attrs);
    XSync(display, False);
    err = embedXErrorCode;
    XSetErrorHandler(previousHandler);
    XCloseDisplay(display);
    return ok && err == 0 && attrs.map_state == IsViewable;
#else
    (void)window;
    return false;
#endif
}

void Embed_MapExternalWindow(unsigned long window)
{
#if defined(__linux__)
    if (!window) return;
    Display *display = XOpenDisplay(NULL);
    if (!display) return;
    XErrorHandler previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XMapWindow(display, (Window)window);
    XSync(display, False);
    XSetErrorHandler(previousHandler);
    XCloseDisplay(display);
#else
    (void)window;
#endif
}

void Embed_UnmapWindow(unsigned long window)
{
#if defined(__linux__)
    if (!window) return;
    Display *display = XOpenDisplay(NULL);
    if (!display) return;
    XErrorHandler previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XUnmapWindow(display, (Window)window);
    XSync(display, False);
    XSetErrorHandler(previousHandler);
    XCloseDisplay(display);
#else
    (void)window;
#endif
}

void Embed_FocusWindow(unsigned long window)
{
#if defined(__linux__)
    if (!window) return;
    Display *display = XOpenDisplay(NULL);
    if (!display) return;
    XErrorHandler previousHandler = XSetErrorHandler(Embed_XErrorTrap);
    embedXErrorCode = 0;
    XSetInputFocus(display, (Window)window, RevertToParent, CurrentTime);
    XSync(display, False);
    XSetErrorHandler(previousHandler);
    XCloseDisplay(display);
#else
    (void)window;
#endif
}

static void Embed_ScanSlot(int i)
{
    char p[1200];
    if (embed.thumb[i].id) UnloadTexture(embed.thumb[i]);
    embed.thumb[i] = (Texture2D){ 0 };
    embed.slotTime[i] = 0;
    if (!embed.stateDir[0] || !Embed_SlotPath(p, sizeof(p), i, ".sav") || !FileExists(p)) return;
    embed.slotTime[i] = GetFileModTime(p);
    if (Embed_SlotPath(p, sizeof(p), i, ".bmp") && FileExists(p)) {
        embed.thumb[i] = LoadTexture(p);
        SetTextureFilter(embed.thumb[i], TEXTURE_FILTER_BILINEAR);
    }
}

/* Create Suspend Point: the state goes to a temp file first so a failed save
 * never clobbers the slot; the thumbnail is the frozen frame. */
static void Embed_SaveSlot(int i)
{
    if (embed.external) {
        char bmp[1200];
        if (!embed.externalFrameRGB || !Embed_SlotPath(bmp, sizeof(bmp), i, ".bmp")) return;
        Image frame = { .data = embed.externalFrameRGB, .width = embed.fbw, .height = embed.fbh,
                        .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8 };
        if (!ExportImage(frame, bmp)) return;
        if (!Embed_ExternalCommand("save", i)) { remove(bmp); return; }
        Embed_ScanSlot(i);
        return;
    }
    char sav[1200], tmp[1200], bmp[1200];
    if (!embed.moduleInitialized || !embed.api || !embed.api->state_save) {
        Embed_SetStatus("Game cannot create suspend points");
        return;
    }
    if (!Embed_SlotPath(sav, sizeof(sav), i, ".sav") || !Embed_SlotPath(tmp, sizeof(tmp), i, ".sav.tmp")
        || !Embed_SlotPath(bmp, sizeof(bmp), i, ".bmp")) {
        Embed_SetStatus("Could not create suspend point path");
        return;
    }
    if (!embed.api->state_save(tmp) || rename(tmp, sav) != 0) {
        remove(tmp);
        Embed_SetStatus("Suspend point save failed");
        return;
    }
    if (embed.gpu) {   /* Zero-copy picture: read the picture back once, for the slot's thumbnail */
        Image img = Embed_GpuImage();
        if (img.data) {
            ExportImage(img, bmp);   /* Embed_GpuImage already flipped the readback upright */
            UnloadImage(img);
        }
    } else if (embed.last) {
        Image img = { .data = (void *)embed.last, .width = embed.fbw, .height = embed.fbh,
                      .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8 };
        ExportImage(img, bmp);
    }
    Embed_ScanSlot(i);
    Embed_SetStatus("Suspend point saved");
}

/* After the menu exit: load the slot, show its first frame under the black. */
static void *Embed_LoadWorker(void *unused)
{
    (void)unused;
    bool ok = embed.api->state_load(embed.loadPath);
    atomic_store_explicit(&embed.loadOk, ok, memory_order_relaxed);
    atomic_store_explicit(&embed.loadDone, true, memory_order_release);
    return NULL;
}

static bool Embed_BeginLoad(const char *path)
{
    if (!path || !path[0] || !embed.moduleInitialized || !embed.api || !embed.api->state_load
        || embed.loadThreadStarted) return false;
    snprintf(embed.loadPath, sizeof(embed.loadPath), "%s", path);
    atomic_store_explicit(&embed.loadDone, false, memory_order_relaxed);
    atomic_store_explicit(&embed.loadOk, false, memory_order_relaxed);
    embed.loadWaitT = 0.0f;
    if (embed.audio) PauseAudioStream(embed.stream);
    if (pthread_create(&embed.loadThread, NULL, Embed_LoadWorker, NULL) != 0) {
        if (embed.audio) ResumeAudioStream(embed.stream);
        return false;
    }
    embed.loadThreadStarted = true;
    return true;
}

static void Embed_LoadSlot(int i)
{
    if (embed.external) {   /* the child loads once the black hold ends (Embed_Update) */
        embed.externalLoadSlot = i;
        embed.externalResumeRequested = true;
        embed.externalLoadRequested = true;
        return;
    }
    char sav[1200];
    if (!Embed_SlotPath(sav, sizeof(sav), i, ".sav") || !Embed_BeginLoad(sav)) return;
}

static bool Embed_FinishLoad(void)
{
    if (!embed.loadThreadStarted) return false;
    if (!atomic_load_explicit(&embed.loadDone, memory_order_acquire)) return false;
    pthread_join(embed.loadThread, NULL);
    embed.loadThreadStarted = false;
    if (!atomic_load_explicit(&embed.loadOk, memory_order_relaxed)) {
        if (embed.audio) ResumeAudioStream(embed.stream);
        Embed_SetStatus("Suspend point load failed");
        return true;
    }
    if (!embed.moduleInitialized || !embed.api) {
        Embed_SetStatus("Game module stopped during load");
        return true;
    }
    NsomodInput none = { 0 };
    Embed_SendDt(1.0 / (embed.fps > 0.0 ? embed.fps : 60.0));   /* the frame shown after a load: one game step */
    NsomodFrame f = Embed_CallFrame(&none);
    if (embed.frameTexture && Embed_GpuFrame(&f)) {}   /* zero-copy picture */
    else if (f.rgb24 && !embed.gpu) {
        Embed_AdoptFrameSize(f.width, f.height, f.aspect_x, f.aspect_y);
        UpdateTexture(embed.tex, f.rgb24);
        embed.last = f.rgb24;
    }
    embed.blackT = EMBED_LOAD_SEC;
    Embed_RewindClear();   /* the history led to the frame before the load */
    Embed_SetStatus("Suspend point loaded");
    return true;
}

/* Opening pauses game and audio; both resume once the exit animation ends. */
static void Embed_SetMenu(bool open)
{
    embed.menuOpen = open;
    if (!open) return;
    embed.rewindHandoff = false;
    embed.menuSel = EMBED_MENU_CONTINUE;
    embed.crtOpen = false;
    embed.crtT = 0.0f;
    embed.portsetOpen = false;
    embed.portsetT = 0.0f;
    embed.padOpen = false;
    embed.padT = 0.0f;
    embed.slotsFocus = false;
    embed.blurReady = false;
    if (!embed.external || embed.externalSlots)
        for (int i = 0; i < EMBED_SLOTS; i++) Embed_ScanSlot(i);
    if (embed.audio) PauseAudioStream(embed.stream);
    Sfx_Play(SFX_MENU_OPEN);   /* the Switch Online menu-open sound (was audio.ogg; restore to revert) */
}

static bool Embed_MenuItemAvailable(int item)
{
    if (item == EMBED_MENU_CRT) return crtSession.active;   /* the game can run CRT Effect (on or off: the switch is inside) */
    if (item == EMBED_MENU_PORTSET) return embed.cvar && Portset_TableForPath(embed.data);
    if (item == EMBED_MENU_PAD) return embed.padItem;
    if (item == EMBED_MENU_LIMITS) return embed.noLimitsFn && embed.noLimitsKey[0];
    if (item != EMBED_MENU_LOAD && item != EMBED_MENU_SAVE) return true;
    if (!embed.external) return embed.stateDir[0] != 0;   /* no suspend points (no state_save): no Load / Save */
    return embed.externalSlots;
}

int Embed_PortsetTitle(void)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    return t ? t->title : S_EMB_PORTSET;
}

static int Embed_NextMenuItem(int item, int direction)
{
    do {
        item = (item + direction + EMBED_MENU_COUNT) % EMBED_MENU_COUNT;
    } while (!Embed_MenuItemAvailable(item));
    return item;
}

/* Left stick edges for menu navigation: crossing the deadzone is one press,
 * exactly like a d-pad button (no auto-repeat). Armed only after the stick
 * has been centred, so a stick held when the menu opens does not move it. */
static void Embed_NavUpdate(void)
{
    float lx = 0.0f, ly = 0.0f;
    if (IsGamepadAvailable(nsoNavPad)) {
        lx = GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_X);
        ly = GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_Y);
    }
    embed.navX = Nso_PadAxisEdgeArmed(&embed.navArmX, lx);
    embed.navY = Nso_PadAxisEdgeArmed(&embed.navArmY, ly);
}

/* Slot list (Load / Create focused right of the divider). */
static void Embed_SlotsInput(bool gp)
{
    bool load = (embed.menuSel == EMBED_MENU_LOAD);
    if (IsKeyPressed(KEY_B) || IsKeyPressed(KEY_LEFT) || Embed_MenuBackPressed()
        || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_LEFT)) || embed.navX < 0) {
        embed.slotsFocus = false;
        return;
    }
    if ((IsKeyPressed(KEY_UP) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_UP)) || embed.navY < 0) && embed.slotSel > 0) {
        embed.slotSel--;
        Sfx_Play(SFX_MENU_TICK);
    }
    if ((IsKeyPressed(KEY_DOWN) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_DOWN)) || embed.navY > 0)
        && embed.slotSel + 1 < EMBED_SLOTS) {
        embed.slotSel++;
        Sfx_Play(SFX_MENU_TICK);
    }
    if (!(IsKeyPressed(KEY_A) || Embed_MenuConfirmPressed())) return;
    Sfx_Play(load && embed.slotTime[embed.slotSel] ? SFX_GAME_OPEN : SFX_CLICK);   /* loading: the game-launch chime */
    if (!load) Embed_SaveSlot(embed.slotSel);
    else if (embed.slotTime[embed.slotSel]) { embed.loadSlot = embed.slotSel + 1; Embed_SetMenu(false); }
}

/* ---- CRT Effect sub-screen: the game's On / Off switch, then the sliders and a reset row. Back / End commit:
 * the switch and steps are saved per game and (Mednafen) written to the run file the emulator re-reads when it
 * resumes. ---- */
/* rows: the switch (only when the game has the per-game switch), the sliders, reset */
static int Embed_CrtSlider0(void) { return crtSession.perGame ? 1 : 0; }
static int Embed_CrtRows(void) { return CRTP_COUNT + 1 + Embed_CrtSlider0(); }
#define EMBED_CRT_HOLD_SEC 0.9f           /* the 0.9 s hold convention (padui.h) */
#define EMBED_CRT_REPEAT_DELAY 0.35f
#define EMBED_CRT_REPEAT_SEC 0.04f

static void Embed_CrtOpenScreen(void)
{
    memcpy(embed.crtSteps, crtSession.game, sizeof(embed.crtSteps));
    embed.crtEffect = crtSession.effect;
    embed.crtOpen = true;
    embed.crtWait = true;
    embed.crtSel = 0;
    embed.crtRepDir = 0;
    embed.crtRepT = 0.0f;
    embed.crtHold = 0.0f;
    embed.crtHoldDone = true;   /* until the key that opened it is let go */
    Sfx_Play(SFX_MENU_ENTER);
}

static void Embed_CrtLeave(void)
{
    if (memcmp(embed.crtSteps, crtSession.game, sizeof(embed.crtSteps)) != 0 || embed.crtEffect != crtSession.effect) {
        CrtSession_Commit(embed.crtSteps, embed.crtEffect);
        CrtGeom_SetParams(crtSession.val, crtSession.angleSet);
        if (crtSession.live) Rewind_SetCrt(crtSession.shown);   /* an in-process game: the new look at once */
    }
    embed.crtOpen = false;
}

/* The switch as edited: its own value, else the system's. */
static bool Embed_CrtEditOn(void) { return CrtEffect_Resolve(embed.crtEffect, crtSession.sysOn); }

static void Embed_CrtStep(int dir)
{
    if (embed.crtSel < Embed_CrtSlider0()) {
        embed.crtEffect = Embed_CrtEditOn() ? 0 : 1;
        Sfx_Play(SFX_CLICK);
        return;
    }
    int param = embed.crtSel - Embed_CrtSlider0();
    if (param < 0 || param >= CRTP_COUNT) return;
    int cur = CrtSteps_Shown(embed.crtSteps, crtSession.def, param);
    int next = CrtStep_Clamp(cur + dir);
    if (next == cur) return;
    embed.crtSteps[param] = (signed char)next;
    Sfx_Play(SFX_MENU_TICK);
}

static void Embed_CrtInput(float dt, bool gp, bool end)
{
    if (IsKeyPressed(KEY_B) || Embed_MenuBackPressed() || end) { Embed_CrtLeave(); return; }
    if (IsKeyPressed(KEY_UP) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_UP)) || embed.navY < 0) {
        embed.crtSel = (embed.crtSel + Embed_CrtRows() - 1) % Embed_CrtRows();
        Sfx_Play(SFX_MENU_TICK);
        embed.crtHold = 0.0f;
    }
    if (IsKeyPressed(KEY_DOWN) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_DOWN)) || embed.navY > 0) {
        embed.crtSel = (embed.crtSel + 1) % Embed_CrtRows();
        Sfx_Play(SFX_MENU_TICK);
        embed.crtHold = 0.0f;
    }
    /* Left / Right: one step per press, then auto-repeat while held */
    float lx = gp ? GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_X) : 0.0f;
    bool l = IsKeyDown(KEY_LEFT) || (gp && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_LEFT))
          || lx < -NSO_PAD_DEADZONE;
    bool r = IsKeyDown(KEY_RIGHT) || (gp && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT))
          || lx > NSO_PAD_DEADZONE;
    int dir = (r ? 1 : 0) - (l ? 1 : 0);
    if (dir == 0) { embed.crtWait = false; embed.crtRepDir = 0; }
    else if (!embed.crtWait) {
        if (dir != embed.crtRepDir) {
            embed.crtRepDir = dir;
            embed.crtRepT = EMBED_CRT_REPEAT_DELAY;
            Embed_CrtStep(dir);
        } else if (embed.crtSel >= Embed_CrtSlider0()) {   /* the switch flips once per press */
            embed.crtRepT -= dt;
            while (embed.crtRepT <= 0.0f) { Embed_CrtStep(dir); embed.crtRepT += EMBED_CRT_REPEAT_SEC; }
        }
    }
    /* A on the switch flips it */
    if (embed.crtSel < Embed_CrtSlider0() && (IsKeyPressed(KEY_A) || Embed_MenuConfirmPressed())) Embed_CrtStep(1);
    /* Hold A: this slider back to inherit its default; on the last row, all of them and the switch */
    bool down = IsKeyDown(KEY_A) || (gp && IsGamepadButtonDown(nsoNavPad, NSO_BTN_A));
    if (!down) { embed.crtHold = 0.0f; embed.crtHoldDone = false; }
    else if (!embed.crtHoldDone && embed.crtSel >= Embed_CrtSlider0()) {
        embed.crtHold += dt;
        if (embed.crtHold >= EMBED_CRT_HOLD_SEC) {
            if (embed.crtSel >= Embed_CrtSlider0() + CRTP_COUNT) {
                memset(embed.crtSteps, -1, sizeof(embed.crtSteps));
                embed.crtEffect = -1;
            }
            else embed.crtSteps[embed.crtSel - Embed_CrtSlider0()] = -1;
            embed.crtHoldDone = true;
            embed.crtHold = 0.0f;
            Sfx_Play(SFX_CLICK);
        }
    }
}

bool Embed_CrtOpen(void) { return embed.active && embed.crtOpen; }

static int Embed_PsGetI(const char *name, int def)
{
    return (embed.cvar && embed.cvar->get_int) ? embed.cvar->get_int(name, def) : def;
}
static float Embed_PsGetF(const char *name, float def)
{
    return (embed.cvar && embed.cvar->get_float) ? embed.cvar->get_float(name, def) : def;
}
static void Embed_PsSetI(const char *name, int val)
{
    if (!embed.cvar || !embed.cvar->set_int) return;
    embed.cvar->set_int(name, val);
    if (embed.cvar->apply) embed.cvar->apply(name);
}
static void Embed_PsSetF(const char *name, float val)
{
    if (!embed.cvar || !embed.cvar->set_float) return;
    embed.cvar->set_float(name, val);
    if (embed.cvar->apply) embed.cvar->apply(name);
}
static void Embed_PsSave(void)
{
    if (embed.cvar && embed.cvar->save) embed.cvar->save();
}
/* Portset_SyncWide for the running port, once its module is up (its CVars exist after init()). */
static void Embed_PortsetSyncWideNow(void)
{
    if (!embed.moduleInitialized || !embed.cvar) return;
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t || !t->wideCvar || Embed_PsGetI(t->wideCvar, 0) == Portset_WideValue(Embed_PsGetI, Embed_PsGetF)) return;
    Portset_SyncWide(t, Embed_PsGetI, Embed_PsGetF, Embed_PsSetI);
    Embed_PsSave();
}

static int Embed_PortsetRows(int *out, int cap)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    int n = 0;
    if (!t) return 0;
    for (int i = 0; i < t->nitems && n < cap; i++)
        if (Portset_Visible(t, i, Embed_PsGetI, Embed_PsGetF)) out[n++] = i;
    return n;
}

static int Embed_PortsetVis(void)
{
    float k = (float)GetScreenHeight() / 1080.0f;
    float pitch = roundf(62.0f * k), top = roundf(70.0f * k);
    int v = (int)(((float)GetScreenHeight() - top - roundf(40.0f * k)) / pitch);
    return v < 1 ? 1 : v;
}

static void Embed_PortsetFollow(void)
{
    int rows[128], n = Embed_PortsetRows(rows, 128), vis = Embed_PortsetVis(), pos = 0;
    for (int i = 0; i < n; i++)
        if (rows[i] == embed.portsetSel) { pos = i; break; }
    if (embed.portsetScroll > pos) embed.portsetScroll = pos;
    if (embed.portsetScroll < pos - vis + 1) embed.portsetScroll = pos - vis + 1;
    if (embed.portsetScroll < 0) embed.portsetScroll = 0;
}

static int Embed_PortsetFirst(void)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t) return 0;
    for (int i = 0; i < t->nitems; i++)
        if (Portset_Visible(t, i, Embed_PsGetI, Embed_PsGetF) && Portset_Selectable(&t->items[i]))
            return i;
    return 0;
}

static int Embed_PortsetNext(int from, int dir)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t || t->nitems <= 0) return from;
    int i = from;
    for (int n = 0; n < t->nitems; n++) {
        i = (i + dir + t->nitems) % t->nitems;
        if (Portset_Visible(t, i, Embed_PsGetI, Embed_PsGetF) && Portset_Selectable(&t->items[i]))
            return i;
    }
    return from;
}

static void Embed_PortsetClampSel(void)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t) return;
    if (embed.portsetSel < 0 || embed.portsetSel >= t->nitems
        || !Portset_Visible(t, embed.portsetSel, Embed_PsGetI, Embed_PsGetF)
        || !Portset_Selectable(&t->items[embed.portsetSel]))
        embed.portsetSel = Embed_PortsetFirst();
    Embed_PortsetFollow();
}

static void Embed_PortsetOpenScreen(void)
{
    embed.portsetOpen = true;
    embed.portsetWait = true;
    embed.portsetSel = Embed_PortsetFirst();
    embed.portsetScroll = 0;
    embed.portsetRepDir = 0;
    embed.portsetRepT = 0.0f;
    embed.portsetHold = 0.0f;
    embed.portsetHoldDone = true;
    Embed_PortsetFollow();
    Sfx_Play(SFX_MENU_ENTER);
}

static void Embed_PortsetLeave(void)
{
    Embed_PsSave();
    embed.portsetOpen = false;
}

static void Embed_PortsetStep(int dir)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t || embed.portsetSel < 0 || embed.portsetSel >= t->nitems) return;
    const PortsetItem *it = &t->items[embed.portsetSel];
    if (!Portset_Step(it, dir, Embed_PsGetI, Embed_PsGetF, Embed_PsSetI, Embed_PsSetF)) return;
    Portset_SyncWide(t, Embed_PsGetI, Embed_PsGetF, Embed_PsSetI);   /* the port's widescreen switch */
    Embed_PsSave();
    Embed_PortsetClampSel();
    Sfx_Play(SFX_MENU_TICK);
}

static void Embed_PortsetInput(float dt, bool gp, bool end)
{
    const PortsetTable *t = Portset_TableForPath(embed.data);
    if (!t) { Embed_PortsetLeave(); return; }
    Embed_PortsetClampSel();
    if (IsKeyPressed(KEY_B) || Embed_MenuBackPressed() || end) { Embed_PortsetLeave(); return; }
    if (IsKeyPressed(KEY_UP) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_UP)) || embed.navY < 0) {
        embed.portsetSel = Embed_PortsetNext(embed.portsetSel, -1);
        Sfx_Play(SFX_MENU_TICK);
        embed.portsetHold = 0.0f;
        Embed_PortsetFollow();
    }
    if (IsKeyPressed(KEY_DOWN) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_DOWN)) || embed.navY > 0) {
        embed.portsetSel = Embed_PortsetNext(embed.portsetSel, 1);
        Sfx_Play(SFX_MENU_TICK);
        embed.portsetHold = 0.0f;
        Embed_PortsetFollow();
    }
    float lx = gp ? GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_X) : 0.0f;
    bool l = IsKeyDown(KEY_LEFT) || (gp && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_LEFT))
          || lx < -NSO_PAD_DEADZONE;
    bool r = IsKeyDown(KEY_RIGHT) || (gp && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT))
          || lx > NSO_PAD_DEADZONE;
    int dir = (r ? 1 : 0) - (l ? 1 : 0);
    if (dir == 0) { embed.portsetWait = false; embed.portsetRepDir = 0; }
    else if (!embed.portsetWait) {
        if (dir != embed.portsetRepDir) {
            embed.portsetRepDir = dir;
            embed.portsetRepT = EMBED_CRT_REPEAT_DELAY;
            Embed_PortsetStep(dir);
        } else {
            embed.portsetRepT -= dt;
            while (embed.portsetRepT <= 0.0f) { Embed_PortsetStep(dir); embed.portsetRepT += EMBED_CRT_REPEAT_SEC; }
        }
    }
    bool down = IsKeyDown(KEY_A) || (gp && IsGamepadButtonDown(nsoNavPad, NSO_BTN_A));
    if (!down) { embed.portsetHold = 0.0f; embed.portsetHoldDone = false; }
    else if (!embed.portsetHoldDone) {
        embed.portsetHold += dt;
        if (embed.portsetHold >= EMBED_CRT_HOLD_SEC) {
            if (t->items[embed.portsetSel].type == PORTSET_RESET) Portset_ResetAll(t, Embed_PsSetI, Embed_PsSetF);
            else Portset_ResetItem(&t->items[embed.portsetSel], Embed_PsSetI, Embed_PsSetF);
            Portset_SyncWide(t, Embed_PsGetI, Embed_PsGetF, Embed_PsSetI);
            Embed_PsSave();
            embed.portsetHoldDone = true;
            embed.portsetHold = 0.0f;
            Embed_PortsetClampSel();
            Sfx_Play(SFX_CLICK);
        }
    }
}

bool Embed_PortSetOpen(void) { return embed.active && embed.portsetOpen; }

void Embed_SetPadItem(bool on) { embed.padItem = on; }
bool Embed_PadOpen(void) { return embed.active && embed.padOpen; }
void Embed_PadDone(void) { embed.padOpen = false; }


/* The rewind screen shows the frame just played (zero-copy: read back from the GPU). */
static void Embed_RewindShow(NsomodFrame *f)
{
    if (embed.frameTexture) {
        int rw_, rh_;
        Embed_GpuFrame(f);
        const unsigned char *px = Embed_GpuRewindPixels(&rw_, &rh_);
        if (px) Rewind_LocalShow(px, rw_, rh_);
    } else Rewind_LocalShow(f->rgb24, f->width, f->height);
}

/* A tap: back to the snapshot the step stops at (its frame, which holds one), then that frame again.
 * True when the screen moved. */
static bool Embed_RewindTap(NsomodFrame *f, size_t sz)
{
    const uint32_t stride = Rewind_LocalStride(), to = Rewind_LocalStopAt();
    const int slot = (int)((to / stride) % EMBED_RW_SNAPS);
    if (!(to > 0 && to < embed.rwFrame && to % stride == 0 && embedSnapFrame[slot] == to && Rewind_LocalHistory() > 0))
        return false;
    while (embed.rwFrame > to && Rewind_LocalHistory() > 0) {
        embed.rwFrame--;
        Rewind_LocalPublish(NULL, 0, 0, true);   /* counts down; at `to` the screen pauses */
    }
    NsomodInput none = { 0 };
    if (embed.rwFrame == to && embed.snap->load(embed.ring + (size_t)slot * sz)) {
        for (int k = 0; k < EMBED_RW_SNAPS; k++) if (embedSnapFrame[k] > to) embedSnapFrame[k] = 0;   /* the future is gone */
        Embed_SendDt(embedSnapDt[slot]);
        *f = Embed_CallFrame(&none);
        Embed_RewindShow(f);
    } else {   /* the module cannot go there: nothing to rewind */
        for (int k = 0; k < EMBED_RW_SNAPS; k++) embedSnapFrame[k] = 0;
        Rewind_LocalClear();
    }
    Embed_SnapWindow();
    return true;
}

/* Every frame back this tick allows (counted one by one, so a step stops at its frame), then one jump to the
 * last one's snapshot and that frame again: one restore and one game frame per tick, not one per frame.
 * i is the first frame of the tick still to run; true when the screen moved. */
static bool Embed_RewindBack(int i, int n, NsomodFrame *f, size_t sz)
{
    bool rwPaused, rwBack, rwFf;
    uint32_t from = embed.rwFrame;
    for (; i < n; i++) {
        Rewind_LocalCtl(&rwPaused, &rwBack, &rwFf);
        if (rwPaused || !rwBack || Rewind_LocalHistory() == 0) break;
        embed.rwFrame--;
        Rewind_LocalPublish(NULL, 0, 0, true);
    }
    if (embed.rwFrame == from) return false;
    NsomodInput none = { 0 };
    if (embed.snap->load(embed.ring + (size_t)(embed.rwFrame % EMBED_RW_FRAMES) * sz)) {
        Embed_SendDt(embedRwDt[embed.rwFrame % EMBED_RW_FRAMES]);   /* the step it had */
        *f = Embed_CallFrame(&none);
        Embed_RewindShow(f);
    } else {   /* older than the game's history: stay here, nothing more to rewind */
        embed.rwFrame = from;
        Rewind_LocalClear();
    }
    return true;
}

/* One forward frame with rewind on: keep the snapshots and thumbnails the rewind screen needs. */
static void Embed_PlayRecorded(double stepDt, size_t sz, NsomodInput *p1, NsomodFrame *f)
{
    bool logic = !embed.willLogic || embed.willLogic();
    const bool rec = logic;
    bool snapped = false;
    if (rec && embedRewindTap) {   /* one whole snapshot a second, in this frame */
        const uint32_t stride = Rewind_LocalStride(), next = embed.rwFrame + 1;
        if (!embedSnapPrimed && next % stride != 0) {   /* not kept: the first one is the slow one, so it comes
                                                          * with the game's first frame, not a second later */
            Embed_PerfSave(embed.ring);
            embedSnapPrimed = true;
        }
        if (next % stride == 0) {
            embedSnapPrimed = true;
            const int slot = (int)((next / stride) % EMBED_RW_SNAPS);
            Embed_PerfSave(embed.ring + (size_t)slot * sz);
            embedSnapFrame[slot] = next;
            embedSnapDt[slot] = stepDt;
            snapped = true;
        }
    } else if (rec) {
        Embed_PerfSave(embed.ring + (size_t)((embed.rwFrame + 1) % EMBED_RW_FRAMES) * sz);
        embedRwDt[(embed.rwFrame + 1) % EMBED_RW_FRAMES] = stepDt;
    }
    Embed_SendDt(stepDt);
    *f = Embed_CallFrame(p1);
    if (!rec) return;
    embed.rwFrame++;
    if (snapped) Embed_SnapWindow();
    if (embed.frameTexture) {   /* Zero-copy picture: read a picture back only for a thumbnail */
        int rw_, rh_;
        const unsigned char *px = NULL;
        if (Rewind_LocalPixelsDue()) { Embed_GpuFrame(f); px = Embed_GpuRewindPixels(&rw_, &rh_); }
        if (px) Rewind_LocalPublish(px, rw_, rh_, false);
        else Rewind_LocalPublishCount();
    } else Rewind_LocalPublish(f->rgb24, f->width, f->height, false);
}

/* The n game frames due this tick; f is the last one. True when the audio must drop instead of play out
 * (a rewind step or fast forward). */
static bool Embed_RunFrames(int n, double stepDt, NsomodInput *p1, NsomodFrame *f)
{
    bool fast = false;
    for (int i = 0; i < n; i++) {
        bool rwPaused, rwBack, rwFf;
        if (!embed.ring) { Embed_SendDt(stepDt); *f = Embed_CallFrame(p1); continue; }
        Rewind_LocalCtl(&rwPaused, &rwBack, &rwFf);   /* a step stops by itself */
        if (rwPaused) break;
        size_t sz = embed.snap->size;
        if (rwBack && embedRewindTap) { if (Embed_RewindTap(f, sz)) fast = true; break; }
        if (rwBack) { if (Embed_RewindBack(i, n, f, sz)) fast = true; break; }
        Embed_PlayRecorded(stepDt, sz, p1, f);
        fast |= rwFf;
    }
    return fast;
}

/* The menu closing: still paused. Returns what Embed_Update returns. */
static bool Embed_MenuExit(float st)
{
    embed.menuT = fmaxf(0.0f, embed.menuT - st);
    embed.acc = 0.0; embed.dtPend = 0.0;
    if (embed.menuT <= 0.0f && embed.loadSlot) { Embed_LoadSlot(embed.loadSlot - 1); embed.loadSlot = 0; }
    if (embed.menuT <= 0.0f && embed.external) {
        if (embed.quitting || embed.closing) {
            /* Keep the child paused; main parks it, and closes it when closing. */
            embed.externalResult = EMBED_EXTERNAL_QUIT;
            return false;
        }
        if (embed.externalRestartRequested) {
            Embed_ExternalCommand("restart", 0);
            embed.externalResult = EMBED_EXTERNAL_RESTART;
            return false;
        }
        if (embed.externalResumeRequested) {
            if (embed.externalLoadRequested) {   /* hard cut to black first; the child loads when it ends */
                embed.externalLoadRequested = false;
                embed.externalLoadPending = true;
                embed.blackT = EMBED_LOAD_SEC;
                return true;
            }
            Embed_ExternalCommand("resume", 0);
            embed.externalResult = EMBED_EXTERNAL_RESUME;
            return false;
        }
    }
    if (embed.menuT <= 0.0f && (embed.quitting || embed.closing)) return false;
    if (embed.menuT <= 0.0f && embed.audio && embed.blackT <= 0.0f && !embed.loadThreadStarted) {
        if (embed.rewindHandoff) {   /* the rewind screen follows: nothing the menu paused may play out */
            StopAudioStream(embed.stream);
            PlayAudioStream(embed.stream);
            embed.pendN = 0;
        } else ResumeAudioStream(embed.stream);
    }
    if (embed.menuT <= 0.0f) embed.rewindHandoff = false;
    return true;
}

/* Suspend point loading: still paused. Returns what Embed_Update returns. */
static bool Embed_BlackHold(float dt)
{
    embed.blackT = fmaxf(0.0f, embed.blackT - dt);
    embed.acc = 0.0; embed.dtPend = 0.0;
    if (embed.blackT <= 0.0f && embed.audio) ResumeAudioStream(embed.stream);
    if (embed.blackT <= 0.0f && embed.externalLoadPending) {   /* straight into the loaded state */
        embed.externalLoadPending = false;
        embed.externalLoaded = true;
        Embed_ExternalCommand("load", embed.externalLoadSlot);
        embed.externalResult = EMBED_EXTERNAL_RESUME;
        return false;
    }
    return true;
}

/* The pause menu is open: no game frames. Returns what Embed_Update returns. */
static bool Embed_MenuInput(float dt, bool gp, bool toggle)
{
    embed.acc = 0.0; embed.dtPend = 0.0;
    if (embed.crtOpen) { Embed_CrtInput(dt, gp, toggle); return true; }
    if (embed.portsetOpen) { Embed_PortsetInput(dt, gp, toggle); return true; }
    if (embed.padOpen) return true;   /* main.c runs the controller screen */
    if (toggle) {
        if (embed.external) embed.externalResumeRequested = true;
        Embed_SetMenu(false);
        return true;
    }
    if (embed.slotsFocus) { Embed_SlotsInput(gp); return true; }
    if (IsKeyPressed(KEY_B) || Embed_MenuBackPressed()) {
        if (embed.external) embed.externalResumeRequested = true;
        Embed_SetMenu(false);
        return true;
    }
    if (IsKeyPressed(KEY_UP) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_UP)) || embed.navY < 0) {
        embed.menuSel = Embed_NextMenuItem(embed.menuSel, -1);
        Sfx_Play(SFX_MENU_TICK);
    }
    if (IsKeyPressed(KEY_DOWN) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_DOWN)) || embed.navY > 0) {
        embed.menuSel = Embed_NextMenuItem(embed.menuSel, 1);
        Sfx_Play(SFX_MENU_TICK);
    }
    bool slots = embed.menuSel == EMBED_MENU_LOAD || embed.menuSel == EMBED_MENU_SAVE;
    bool right = IsKeyPressed(KEY_RIGHT) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) || embed.navX > 0;
    bool ok = IsKeyPressed(KEY_A) || Embed_MenuConfirmPressed();
    if (embed.menuSel == EMBED_MENU_CRT && (ok || right)) {
        Embed_CrtOpenScreen();
    } else if (embed.menuSel == EMBED_MENU_PORTSET && (ok || right)) {
        Embed_PortsetOpenScreen();
    } else if (embed.menuSel == EMBED_MENU_PAD && (ok || right)) {
        embed.padOpen = true;
        Sfx_Play(SFX_MENU_ENTER);
    } else if (embed.menuSel == EMBED_MENU_LIMITS && ok) {   /* the game's own switch, saved and live at once */
        embed.noLimitsGame = Embed_NoLimitsOn() ? 0 : 1;
        if (!CrtEffect_Save(embed.noLimitsCfg, embed.noLimitsKey, embed.noLimitsGame))
            fprintf(stderr, "NSO: cannot save %s\n", embed.noLimitsKey);
        Embed_SendNoLimits();
        Sfx_Play(SFX_CLICK);
    } else if (slots && Embed_MenuItemAvailable(embed.menuSel) && (ok || right)) {
        if (embed.stateDir[0]) { embed.slotsFocus = true; embed.slotSel = 0; Sfx_Play(SFX_MENU_ENTER); }
    } else if (ok) {
        Sfx_Play(SFX_CLICK);
        if (embed.menuSel == EMBED_MENU_QUIT) embed.quitting = true;
        if (embed.menuSel == EMBED_MENU_CLOSE) embed.closing = true;
        if (embed.menuSel == EMBED_MENU_RESTART) {
            if (embed.external) embed.externalRestartRequested = true;
            else if (!Embed_Reload()) return false;
        }
        if (embed.external && embed.menuSel == EMBED_MENU_CONTINUE) embed.externalResumeRequested = true;
        Embed_SetMenu(false);
    }
    return true;
}

/* Loop rate and vsync for the game's pace; returns dt, snapped to one refresh on a vsync tick. */
static float Embed_LoopPace(float dt, double paceFps)
{
    {   /* Zero-copy picture: a game above 60 fps (its FPS setting) draws every one of its frames: NSO's loop runs at
         * that rate (at most the display's refresh), and back at 60 (main.c FPS) otherwise */
        int want = 60;
        if (embed.frameTexture && paceFps > 60.0) {
            int hz = embed.refreshHz;
            want = (int)(paceFps + 0.5);
            if (hz >= 60 && want > hz) want = hz;
        }
        const int hz = embed.refreshHz >= 30 ? embed.refreshHz : 60;
        if (!embedVsync && !embedVsyncOff) { SetWindowState(FLAG_VSYNC_HINT); embedVsync = true; embedVsyncFast = 0; }
        else if (embedVsync) {   /* far faster than the refresh for half a second: vsync does nothing here */
            embedVsyncFast = dt > 0.0f && dt < 1.0 / (1.5 * hz) ? embedVsyncFast + 1 : 0;
            if (embedVsyncFast > hz / 2) { ClearWindowState(FLAG_VSYNC_HINT); embedVsync = false; embedVsyncOff = true; }
        }
        if (embedVsync) {   /* the refresh paces the loop: no second limiter on top; a vsync tick's dt is one refresh */
            if (embedLoopFps != 0) { SetTargetFPS(0); embedLoopFps = 0; }
            if (fabs(dt - 1.0 / hz) < 0.25 / hz) dt = (float)(1.0 / hz);
        } else if (want != embedLoopFps) { SetTargetFPS(want); embedLoopFps = want; }
    }
    return dt;
}

bool Embed_Update(float dt)
{
    if (!embed.active) return false;
    Embed_SyncHostSize();
    Embed_NavUpdate();
    if (embed.statusTimer > 0.0f) embed.statusTimer = fmaxf(0.0f, embed.statusTimer - dt);
    if (embed.external) {
        embed.externalScanTimer += dt;
        if (embed.externalScanTimer >= 0.35f) {
            embed.externalScanTimer = 0.0f;
            if (!embed.external || embed.externalSlots)
                for (int i = 0; i < EMBED_SLOTS; i++) Embed_ScanSlot(i);
        }
    }
    if (embed.loadThreadStarted) {
        embed.loadWaitT += dt;
        Embed_FinishLoad();
        if (embed.loadThreadStarted) { embed.acc = 0.0; embed.dtPend = 0.0; return true; }
    }
    bool gp = IsGamepadAvailable(nsoNavPad);
    /* Hosted child games open this menu themselves. The opening End/Guide
     * press may also reach Raylib after focus moves to NSO; don't consume that
     * same press as an immediate close. Continue/Back remain the close actions. */
    bool toggle = !embed.external
        && Ctl_GuidePressed(IsKeyPressed(KEY_END) || (gp && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_MIDDLE)));

    float st = dt / EMBED_MENU_ANIM_SEC;
    embed.crtT = embed.crtOpen ? fminf(1.0f, embed.crtT + st) : fmaxf(0.0f, embed.crtT - st);
    embed.portsetT = embed.portsetOpen ? fminf(1.0f, embed.portsetT + st) : fmaxf(0.0f, embed.portsetT - st);
    embed.padT = embed.padOpen ? fminf(1.0f, embed.padT + st) : fmaxf(0.0f, embed.padT - st);
    if (embed.menuOpen) embed.menuT = fminf(1.0f, embed.menuT + st);
    else if (embed.menuT > 0.0f) return Embed_MenuExit(st);   /* exit animation: still paused */
    if (embed.blackT > 0.0f) return Embed_BlackHold(dt);   /* suspend point loading: still paused */

    if (embed.menuOpen) return Embed_MenuInput(dt, gp, toggle);   /* paused: no game frames */
    if (toggle) { Embed_SetMenu(true); return true; }

    if (embed.external) return true;

    bool rwPaused = false, rwBack = false, rwFf = false, fast = false;
    if (embed.ring) Rewind_LocalCtl(&rwPaused, &rwBack, &rwFf);
    if (embed.skipInterp) embed.skipInterp(rwFf || rwBack);
    double paceFps = (embed.presentFps && !rwFf && !rwBack && !rwPaused) ? embed.presentFps() : embed.fps;
    if (paceFps < 1.0) paceFps = embed.fps;
    dt = Embed_LoopPace(dt, paceFps);
    int n = Embed_PaceFramesMax(&embed.acc, dt, paceFps, Embed_PaceMax(paceFps, embedLoopFps ? embedLoopFps : (embed.refreshHz >= 30 ? embed.refreshHz : 60)));
    if (rwPaused) n = 0;
    const double stepDt = Embed_FrameDt(&embed.dtPend, dt, n);   /* before fast forward multiplies n */
    if (rwPaused) { embed.acc = 0.0; embed.dtPend = 0.0; }
    else if (rwFf) n *= EMBED_FF_SPEED;
    if (n > 0) {
        NsomodInput p1 = Embed_ReadPad();
        if (embed.inputPads) {   /* Zero-copy picture: players 2-4 on their pads */
            NsomodInput pads[4] = { p1, Embed_ReadExtraPad(embedPlayerPad[1]), Embed_ReadExtraPad(embedPlayerPad[2]),
                                   Embed_ReadExtraPad(embedPlayerPad[3]) };
            embed.inputPads(pads, 4);
        }
        NsomodFrame f = { 0 };
        const double perfT0 = Embed_Perf() ? GetTime() : 0.0;
        fast = Embed_RunFrames(n, stepDt, &p1, &f);
        if (embedPerf) Embed_PerfLine('F', perfT0, (GetTime() - perfT0) * 1000.0, n);
        if (embed.rumblePad)   /* each player's motor on that player's pad */
            for (int p = 0; p < N64PAD_MAX_RUMBLE; p++) N64Pad_RumblePad(p, embed.rumblePad(p));
        else if (embed.rumble) N64Pad_Rumble(embed.rumble());   /* held N64PAD_HOLD_MS: stops when frames stop */
        if (embed.frameTexture && Embed_GpuFrame(&f)) {}   /* zero-copy picture; else its rgb24, if any */
        else if (f.rgb24 && !embed.gpu) {
            Embed_AdoptFrameSize(f.width, f.height, f.aspect_x, f.aspect_y);
            UpdateTexture(embed.tex, f.rgb24);
            embed.last = f.rgb24;
        }
    }
    if (fast) Embed_DropAudio();
    else Embed_PumpAudio();
    return true;
}

float Embed_MenuOpacity(void) { return embed.active ? Embed_MenuEase(embed.menuT) : 0.0f; }

static void Embed_BlurPass(RenderTexture2D dst, RenderTexture2D src, Shader sh, int loc, float dx, float dy)
{
    float dir[2] = { dx / dst.texture.width, dy / dst.texture.height };
    BeginTextureMode(dst);
    ClearBackground(BLACK);
    BeginShaderMode(sh);
    SetShaderValue(sh, loc, dir, SHADER_UNIFORM_VEC2);
    DrawTexturePro(src.texture, (Rectangle){ 0, 0, (float)src.texture.width, -(float)src.texture.height },
                   (Rectangle){ 0, 0, (float)dst.texture.width, (float)dst.texture.height }, (Vector2){ 0 }, 0.0f, WHITE);
    EndShaderMode();
    EndTextureMode();
}

/* embed.tex's filter between draws. Zero-copy picture: a detail texture is scaled down. */
static int Embed_RestFilter(void)
{
    return embed.gpu || (embed.external && crtSession.rawFrames) ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT;
}

/* Gaussian-ish, sigma ~ 3.7 half-res texels (~30 px at 1080p): 3 H/V pairs, wider each time. */
static void Embed_BuildBlur(Shader sh, int loc)
{
    int w = EMBED_BLUR_W + 2 * EMBED_BLUR_PAD, h = EMBED_BLUR_H + 2 * EMBED_BLUR_PAD;
    if (!embed.blurA.id) {
        embed.blurA = LoadRenderTexture(w, h);
        embed.blurB = LoadRenderTexture(w, h);
        RenderTexture2D *rt[2] = { &embed.blurA, &embed.blurB };
        for (int i = 0; i < 2; i++) {
            SetTextureFilter(rt[i]->texture, TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(rt[i]->texture, TEXTURE_WRAP_CLAMP);
        }
    }
    SetTextureFilter(embed.tex, TEXTURE_FILTER_BILINEAR);
    BeginTextureMode(embed.blurA);
    ClearBackground(BLACK);
    DrawTexturePro(embed.tex, Embed_TexSrc(),
                   (Rectangle){ EMBED_BLUR_PAD, EMBED_BLUR_PAD, EMBED_BLUR_W, EMBED_BLUR_H }, (Vector2){ 0 }, 0.0f, WHITE);
    EndTextureMode();
    SetTextureFilter(embed.tex, Embed_RestFilter());
    if (sh.id > 0 && loc >= 0)
        for (int k = 1; k <= 3; k++) {
            Embed_BlurPass(embed.blurB, embed.blurA, sh, loc, (float)k, 0.0f);
            Embed_BlurPass(embed.blurA, embed.blurB, sh, loc, 0.0f, (float)k);
        }
    embed.blurReady = true;
}

/* Right of the divider at 1080p (frames 124-142): four 626 x 168 boxes, 210
 * apart, thumbnail left; the focused one white with red text. */
static void Embed_DrawSlots(Font font, const char *const text[EMBED_TXT_COUNT], float k, float ox, float a,
                            Color panel, Color selInk)
{
    float fs = roundf(40.0f * k), bw = roundf(2.0f * k);
    for (int i = 0; i < EMBED_SLOTS; i++) {
        Rectangle box = { roundf(1071.0f * k) + ox, roundf((141.0f + 210.0f * i) * k), roundf(626.0f * k), roundf(168.0f * k) };
        Rectangle th = { box.x, box.y, roundf(216.0f * k), box.height };
        bool sel = embed.slotsFocus && i == embed.slotSel;
        if (sel) DrawRectangleRec((Rectangle){ th.x + th.width, box.y, box.width - th.width, box.height }, Fade(panel, a));
        if (embed.thumb[i].id)
            DrawTexturePro(embed.thumb[i], (Rectangle){ 0, 0, (float)embed.thumb[i].width, (float)embed.thumb[i].height },
                           th, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
        else {
            DrawRectangleRec(th, Fade((Color){ 65, 67, 67, 255 }, a));
            if (!embed.slotTime[i]) {
                Vector2 m = MeasureTextEx(font, text[EMBED_TXT_NODATA], roundf(32.0f * k), 0.0f);
                DrawTextEx(font, text[EMBED_TXT_NODATA], (Vector2){ roundf(th.x + (th.width - m.x) * 0.5f),
                           roundf(th.y + (th.height - m.y) * 0.5f) }, roundf(32.0f * k), 0.0f, Fade(WHITE, a));
            }
        }
        DrawRectangleLinesEx(box, bw, Fade(panel, a));
        char line[64];
        Color ink = Fade(sel ? selInk : WHITE, a);
        float tx = th.x + th.width + roundf(53.0f * k);
        snprintf(line, sizeof(line), text[EMBED_TXT_SLOT], i + 1);
        Vector2 m = MeasureTextEx(font, line, fs, 0.0f);
        if (!embed.slotTime[i]) {   /* label alone, centred */
            DrawTextEx(font, line, (Vector2){ tx, roundf(box.y + (box.height - m.y) * 0.5f) }, fs, 0.0f, ink);
            continue;
        }
        DrawTextEx(font, line, (Vector2){ tx, roundf(box.y + 65.0f * k - m.y * 0.5f) }, fs, 0.0f, ink);
        time_t t = (time_t)embed.slotTime[i];
        struct tm tm;
        if (localtime_r(&t, &tm) && strftime(line, sizeof(line), text[EMBED_TXT_DATE], &tm))
            DrawTextEx(font, line, (Vector2){ tx, roundf(box.y + 105.0f * k - m.y * 0.5f) }, fs, 0.0f, ink);
    }
}

/* CRT Effect applies when the toggle is on and the shader built. Its beam scanlines follow
 * EmbedScreen.scanlines (NES/SNES: the Scanlines toggle; N64/GameCube: main.c sets it with
 * CRT Effect, they have no Scanlines toggle). The plain overlay lines are replaced by it. */
static bool Embed_UseCrt(EmbedScreen sc)
{
    /* a hosted Mednafen game's picture already comes out of Mednafen's own CRT shader */
    return sc.crtgeom && CrtGeom_Ready() && (!embed.external || crtSession.rawFrames);
}
static bool Embed_CrtScan(EmbedScreen sc) { return sc.scanlines; }

static void DrawTexturePro_OrCrt(bool crt, EmbedScreen sc, Rectangle dst)
{
    Rectangle src = Embed_TexSrc();
    if (crt) CrtGeom_Draw(embed.tex, src, dst, Embed_CrtScan(sc), WHITE);
    else if (Embed_NativePicture(embed.tex.width, embed.tex.height)) {   /* no filtering (Mednafen videoip 0) */
        SetTextureFilter(embed.tex, TEXTURE_FILTER_POINT);
        DrawTexturePro(embed.tex, src, dst, (Vector2){ 0 }, 0.0f, WHITE);
        rlDrawRenderBatchActive();   /* drawn now, while the filter is still point */
        SetTextureFilter(embed.tex, Embed_RestFilter());
    } else DrawTexturePro(embed.tex, src, dst, (Vector2){ 0 }, 0.0f, WHITE);
}

/* The CRT Effect sub-screen at 1080p, scaled by height: the switch and sliders on the left (the menu's white bar and
 * coral ink on the selected row, fill bars with a tick at the middle = the stock value), a live preview of
 * the paused picture on the right. a: the sub-screen's opacity. */
static void Embed_DrawCrt(Font font, EmbedScreen screen, const char *const text[EMBED_TXT_COUNT], float k, float divX,
                          float a, Color panel, Color selInk)
{
    float ox = roundf(-28.0f * k * (1.0f - a));
    float fs = roundf(34.0f * k), pitch = roundf(62.0f * k), barH = roundf(56.0f * k);
    float bx = roundf(150.0f * k) + ox, top = roundf(70.0f * k);
    bool editOn = Embed_CrtEditOn();
    int slider0 = Embed_CrtSlider0();
    for (int i = 0; i < Embed_CrtRows(); i++) {
        float cy = top + pitch * (float)i;
        bool sel = (i == embed.crtSel);
        bool slider = i >= slider0 && i < slider0 + CRTP_COUNT;
        float ra = a * (slider && !editOn ? 0.4f : 1.0f);   /* the sliders dim while the effect is off (still adjustable) */
        Color ink = sel ? selInk : WHITE;
        if (sel) DrawRectangleRec((Rectangle){ bx, cy - barH * 0.5f, divX - bx, barH }, Fade(panel, a));
        const char *label = i < slider0 ? text[EMBED_MENU_CRT]
            : slider ? text[EMBED_TXT_CRT0 + (i - slider0)]
            : text[EMBED_TXT_CRT_RESET];
        Vector2 m = MeasureTextEx(font, label, fs, 0.0f);
        DrawTextEx(font, label, (Vector2){ bx + roundf(34.0f * k), roundf(cy - m.y * 0.5f) }, fs, 0.0f, Fade(ink, ra));
        if (i < slider0) {
            float x0 = roundf(640.0f * k) + ox;
            const char *value = text[editOn ? EMBED_TXT_CRT_ON : EMBED_TXT_CRT_OFF];
            Vector2 vm = MeasureTextEx(font, value, fs, 0.0f);
            DrawTextEx(font, value, (Vector2){ x0, roundf(cy - vm.y * 0.5f) }, fs, 0.0f, Fade(ink, a));
            if (editOn != crtSession.shown && !crtSession.live) {   /* Mednafen / hooked ports: the next launch */
                const char *note = text[EMBED_TXT_CRT_NEXT];
                Vector2 nm = MeasureTextEx(font, note, fs * 0.7f, 0.0f);
                DrawTextEx(font, note, (Vector2){ x0 + vm.x + roundf(24.0f * k), roundf(cy - nm.y * 0.5f) }, fs * 0.7f, 0.0f,
                           Fade(ink, a * 0.7f));
            }
        }
        if (slider) {
            int step = CrtSteps_Shown(embed.crtSteps, crtSession.def, i - slider0);
            float x0 = roundf(640.0f * k) + ox, w = roundf(300.0f * k), h = roundf(16.0f * k), bw = fmaxf(1.0f, roundf(2.0f * k));
            Rectangle box = { x0, roundf(cy - h * 0.5f), w, h };
            DrawRectangleLinesEx(box, bw, Fade(ink, ra));
            float inner = w - 4.0f * bw;
            DrawRectangleRec((Rectangle){ x0 + 2.0f * bw, box.y + 2.0f * bw, inner * (float)step / (float)CRTP_STEPS, h - 4.0f * bw },
                             Fade(ink, ra));
            float mid = roundf(x0 + w * 0.5f);   /* the stock value: a notch above and below the bar */
            DrawRectangleRec((Rectangle){ mid - bw * 0.5f, box.y - roundf(7.0f * k), bw, roundf(7.0f * k) }, Fade(ink, ra * 0.8f));
            DrawRectangleRec((Rectangle){ mid - bw * 0.5f, box.y + h, bw, roundf(7.0f * k) }, Fade(ink, ra * 0.8f));
        }
        if (sel && i >= slider0 && embed.crtHold > 0.0f && !embed.crtHoldDone)
            DrawRectangleRec((Rectangle){ bx, cy + barH * 0.5f - roundf(5.0f * k), (divX - bx) * (embed.crtHold / EMBED_CRT_HOLD_SEC),
                             roundf(5.0f * k) }, Fade(selInk, a));
    }
    /* preview: the picture as it will look, CRT Effect with the values being edited (plain when it is off) */
    Rectangle area = { roundf(1040.0f * k) + ox, roundf(240.0f * k), roundf(800.0f * k), roundf(600.0f * k) };
    Texture2D tex = embed.tex;
    Rectangle src = Embed_TexSrc();
    bool raw = !embed.external || crtSession.rawFrames;   /* the capture of a rawFrames port is unfiltered */
    if (!raw && Rewind_LiveFrame(&tex, &src)) raw = true;
    int srcW = (int)(src.width < 0.0f ? -src.width : src.width);
    int srcH = (int)(src.height < 0.0f ? -src.height : src.height);
    if (srcW < 1) srcW = 1;
    if (srcH < 1) srcH = 1;
    Rectangle fit = Embed_Dest(screen, area.width, area.height, srcW, srcH);
    if (fit.width > area.width || fit.height > area.height) {   /* a window-sized capture: shrink it into the box */
        float sc = fminf(area.width / (float)srcW, area.height / (float)srcH);
        fit = (Rectangle){ 0, 0, floorf((float)srcW * sc), floorf((float)srcH * sc) };
        fit.x = floorf((area.width - fit.width) * 0.5f);
        fit.y = floorf((area.height - fit.height) * 0.5f);
    }
    Rectangle dst = { area.x + fit.x, area.y + fit.y, fit.width, fit.height };
    DrawRectangleRec(area, Fade(BLACK, a));
    if (raw && editOn && CrtGeom_Ready()) {
        float v[CRTP_COUNT];
        bool angleSet;
        CrtSteps_Resolve(embed.crtSteps, crtSession.def, v, &angleSet);
        CrtGeom_SetParams(v, angleSet);
        CrtGeom_Draw(tex, src, dst, Embed_CrtScan(screen), Fade(WHITE, a));
        CrtGeom_SetParams(crtSession.val, crtSession.angleSet);
    } else {
        DrawTexturePro(tex, src, dst, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    }
    DrawRectangleLinesEx(area, fmaxf(1.0f, roundf(2.0f * k)), Fade(panel, a));
}


/* Same layout as the CRT Effect sub-screen: labels and values on the left, a
 * live preview of the paused picture on the right. a: the sub-screen's opacity. */
static void Embed_DrawPortSet(Font font, EmbedScreen screen, float k, float divX,
                              float a, Color panel, Color selInk)
{
    const PortsetTable *tab = Portset_TableForPath(embed.data);
    if (!tab) return;
    int rows[128], n = Embed_PortsetRows(rows, 128), vis = Embed_PortsetVis();
    float ox = roundf(-28.0f * k * (1.0f - a));
    float fs = roundf(34.0f * k), pitch = roundf(62.0f * k), barH = roundf(56.0f * k);
    float bx = roundf(150.0f * k) + ox, top = roundf(70.0f * k);
    int scroll = embed.portsetScroll;
    if (scroll < 0) scroll = 0;
    if (n > vis && scroll > n - vis) scroll = n - vis;
    for (int j = 0; j < vis && scroll + j < n; j++) {
        int i = rows[scroll + j];
        const PortsetItem *it = &tab->items[i];
        float cy = top + pitch * (float)j;
        bool sel = (i == embed.portsetSel) && Portset_Selectable(it);
        Color ink = sel ? selInk : WHITE;
        if (sel) DrawRectangleRec((Rectangle){ bx, cy - barH * 0.5f, divX - bx, barH }, Fade(panel, a));
        const char *label = T(it->label);
        Vector2 m = MeasureTextEx(font, label, fs, 0.0f);
        float lx = bx + roundf(34.0f * k);
        if (it->type == PORTSET_GROUP) lx = bx + roundf(8.0f * k);
        DrawTextEx(font, label, (Vector2){ lx, roundf(cy - m.y * 0.5f) }, fs, 0.0f, Fade(ink, a * (it->type == PORTSET_GROUP ? 0.7f : 1.0f)));
        if (it->type != PORTSET_GROUP && it->type != PORTSET_RESET) {
            float x0 = roundf(640.0f * k) + ox, w = roundf(300.0f * k), h = roundf(16.0f * k), bw = fmaxf(1.0f, roundf(2.0f * k));
            float bt = Portset_BarT(it, Embed_PsGetI, Embed_PsGetF);
            if (bt >= 0.0f) {
                Rectangle box = { x0, roundf(cy - h * 0.5f), w, h };
                DrawRectangleLinesEx(box, bw, Fade(ink, a));
                float inner = w - 4.0f * bw;
                DrawRectangleRec((Rectangle){ x0 + 2.0f * bw, box.y + 2.0f * bw, inner * bt, h - 4.0f * bw },
                                 Fade(ink, a));
                float mid = roundf(x0 + w * (it->max > it->min ? (it->def - it->min) / (it->max - it->min) : 0.5f));
                DrawRectangleRec((Rectangle){ mid - bw * 0.5f, box.y - roundf(7.0f * k), bw, roundf(7.0f * k) }, Fade(ink, a * 0.8f));
                DrawRectangleRec((Rectangle){ mid - bw * 0.5f, box.y + h, bw, roundf(7.0f * k) }, Fade(ink, a * 0.8f));
            } else {
                char val[64];
                Portset_ValueText(it, val, (int)sizeof(val), Embed_PsGetI, Embed_PsGetF, Lang_Get());
                Vector2 vm = MeasureTextEx(font, val, fs, 0.0f);
                DrawTextEx(font, val, (Vector2){ x0 + w - vm.x, roundf(cy - vm.y * 0.5f) }, fs, 0.0f, Fade(ink, a));
            }
        }
        if (sel && embed.portsetHold > 0.0f && !embed.portsetHoldDone)
            DrawRectangleRec((Rectangle){ bx, cy + barH * 0.5f - roundf(5.0f * k), (divX - bx) * (embed.portsetHold / EMBED_CRT_HOLD_SEC),
                             roundf(5.0f * k) }, Fade(selInk, a));
    }
    Rectangle area = { roundf(1040.0f * k) + ox, roundf(240.0f * k), roundf(800.0f * k), roundf(600.0f * k) };
    Texture2D tex = embed.tex;
    Rectangle src = Embed_TexSrc();
    bool raw = !embed.external || crtSession.rawFrames;
    if (!raw && Rewind_LiveFrame(&tex, &src)) raw = true;
    int srcW = (int)(src.width < 0.0f ? -src.width : src.width);
    int srcH = (int)(src.height < 0.0f ? -src.height : src.height);
    if (srcW < 1) srcW = 1;
    if (srcH < 1) srcH = 1;
    Rectangle fit = Embed_Dest(screen, area.width, area.height, srcW, srcH);
    if (fit.width > area.width || fit.height > area.height) {
        float sc = fminf(area.width / (float)srcW, area.height / (float)srcH);
        fit = (Rectangle){ 0, 0, floorf((float)srcW * sc), floorf((float)srcH * sc) };
        fit.x = floorf((area.width - fit.width) * 0.5f);
        fit.y = floorf((area.height - fit.height) * 0.5f);
    }
    Rectangle dst = { area.x + fit.x, area.y + fit.y, fit.width, fit.height };
    DrawRectangleRec(area, Fade(BLACK, a));
    if (raw && Embed_UseCrt(screen) && CrtGeom_Ready())
        CrtGeom_Draw(tex, src, dst, Embed_CrtScan(screen), Fade(WHITE, a));
    else
        DrawTexturePro(tex, src, dst, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    DrawRectangleLinesEx(area, fmaxf(1.0f, roundf(2.0f * k)), Fade(panel, a));
}

static void Embed_DrawGameFps(Font font, Rectangle dst)
{
    if (!Embed_GameFpsOn(embed.gameFps, Embed_PsGetI(PORTSET_CVAR_GAME_FPS, 0))) return;
    if (dst.width < 1.0f || dst.height < 1.0f) return;
    const char *s = TextFormat("%d FPS", Embed_GameFpsCount(embed.gameFps()));
    float fs = fmaxf(16.0f, dst.height * 0.045f);
    Vector2 m = MeasureTextEx(font, s, fs, 0.0f);
    Rectangle box = Embed_GameFpsBox(dst, m.x, m.y);
    float pad = m.y * 0.35f;
    DrawRectangleRec((Rectangle){ box.x - pad * 0.5f, box.y - pad * 0.25f,
                                  box.width + pad, box.height + pad * 0.5f }, Fade(BLACK, 0.72f));
    DrawTextEx(font, s, (Vector2){ box.x, box.y }, fs, 0.0f, WHITE);
}

void Embed_Draw(Font font, EmbedScreen screen, const char *const text[EMBED_TXT_COUNT], Shader blur, int blurDirLoc)
{
    if (!embed.active) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float k = sh / 1080.0f;
    float a = Embed_MenuOpacity();
    ClearBackground(BLACK);
    Rectangle dst = Embed_Dest(screen, sw, sh, embed.fbw, embed.fbh);
    bool crt = Embed_UseCrt(screen);
    DrawTexturePro_OrCrt(crt, screen, dst);
    if (screen.scanlines && !crt) Embed_DrawScanlines(dst, embed.fbh, 1.0f - a);   /* Mednafen's */
    if (!embed.loadThreadStarted) Embed_DrawGameFps(font, dst);   /* on top of the picture, under the menu */
    if (embed.blackT > 0.0f) DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, Embed_LoadBlack(embed.blackT)));
    if (embed.loadThreadStarted) {
        const float fs = fmaxf(24.0f, sh * 0.045f);
        Vector2 size = MeasureTextEx(font, text[EMBED_TXT_LOADING], fs, 0.0f);
        DrawRectangle(0, 0, (int)sw, (int)sh, BLACK);   /* the hard cut: no dimming */
        if (embed.loadWaitT > 0.4f)   /* the text only for a slow load, never a one-frame flash */
            DrawTextEx(font, text[EMBED_TXT_LOADING], (Vector2){ (sw - size.x) * 0.5f,
                       (sh - size.y) * 0.5f }, fs, 0.0f, WHITE);
        if (embed.statusTimer > 0.0f) {
            Vector2 status = MeasureTextEx(font, embed.statusText, fs * 0.55f, 0.0f);
            DrawTextEx(font, embed.statusText, (Vector2){ (sw - status.x) * 0.5f, sh - 70.0f * k },
                       fs * 0.55f, 0.0f, WHITE);
        }
        return;
    }
    if (a <= 0.0f) {
        if (embed.statusTimer > 0.0f) {
            float fs = fmaxf(20.0f, sh * 0.026f);
            Vector2 status = MeasureTextEx(font, embed.statusText, fs, 0.0f);
            DrawRectangle((int)((sw - status.x) * 0.5f - 20.0f), (int)(sh - 88.0f * k),
                          (int)(status.x + 40.0f), (int)(52.0f * k), Fade(BLACK, 0.72f));
            DrawTextEx(font, embed.statusText, (Vector2){ (sw - status.x) * 0.5f, sh - 76.0f * k },
                       fs, 0.0f, WHITE);
        }
        return;
    }

    /* Backdrop: blurred frame cross-faded in, then dimmed to ~65%. */
    if (!embed.blurReady) Embed_BuildBlur(blur, blurDirLoc);
    float px = dst.width / EMBED_BLUR_W * EMBED_BLUR_PAD, py = dst.height / EMBED_BLUR_H * EMBED_BLUR_PAD;
    DrawTexturePro(embed.blurA.texture,
                   (Rectangle){ 0, 0, (float)embed.blurA.texture.width, -(float)embed.blurA.texture.height },
                   (Rectangle){ dst.x - px, dst.y - py, dst.width + 2.0f * px, dst.height + 2.0f * py },
                   (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.35f * a));

    /* Switch Online layout at 1080p, scaled by height; slides in 28 px from the left.
     * Text at 1.5x the 36 px atlas: the reference's widths with this font. */
    const Color panel = { 240, 245, 244, 255 }, selInk = { 246, 80, 59, 255 };
    float ox = roundf(-28.0f * k * (1.0f - a));
    float fs = roundf(54.0f * k), divX = roundf(978.0f * k) + ox;
    DrawRectangleRec((Rectangle){ divX, roundf(40.0f * k), fmaxf(1.0f, roundf(2.0f * k)), roundf(1000.0f * k) },
                     Fade(panel, a * (1.0f - Embed_MenuEase(embed.padT))));   /* none under the controller screen */
    int visibleRow = 0;
    const float ce = Embed_MenuEase(fmaxf(fmaxf(embed.crtT, embed.portsetT), embed.padT)), aMain = a * (1.0f - ce);   /* the main list gives way to the sub-screen */
    for (int i = 0; i < EMBED_MENU_COUNT && aMain > 0.0f; i++) {
        if (!Embed_MenuItemAvailable(i)) continue;
        float cy = roundf((300.0f + 92.0f * visibleRow++) * k);
        bool sel = (i == embed.menuSel);
        const bool dimSel = embed.slotsFocus && !embed.loadSlot;   /* a chosen Load flashes the item white again */
        if (sel) {   /* grey with black text while the slots have the focus */
            float bx = roundf(240.0f * k) + ox;
            DrawRectangleRec((Rectangle){ bx, cy - roundf(36.0f * k), divX - bx, roundf(72.0f * k) },
                             Fade(dimSel ? (Color){ 192, 191, 200, 255 } : panel, aMain));
        }
        const char *label = i != EMBED_MENU_LIMITS ? text[i]   /* the switch shows its state */
            : TextFormat("%s: %s", text[i], text[Embed_NoLimitsOn() ? EMBED_TXT_CRT_ON : EMBED_TXT_CRT_OFF]);
        Vector2 m = MeasureTextEx(font, label, fs, 0.0f);
        DrawTextEx(font, label, (Vector2){ roundf(889.0f * k) + ox - m.x, roundf(cy - m.y * 0.5f) },
                   fs, 0.0f, Fade(!sel ? WHITE : dimSel ? BLACK : selInk, aMain));
    }
    if (embed.stateDir[0] && (!embed.external || embed.externalSlots) && aMain > 0.0f
        && (embed.menuSel == EMBED_MENU_LOAD || embed.menuSel == EMBED_MENU_SAVE))
        Embed_DrawSlots(font, text, k, ox, aMain, panel, selInk);
    if (embed.crtT > 0.0f) Embed_DrawCrt(font, screen, text, k, divX, a * Embed_MenuEase(embed.crtT), panel, selInk);
    if (embed.portsetT > 0.0f) Embed_DrawPortSet(font, screen, k, divX, a * Embed_MenuEase(embed.portsetT), panel, selInk);
    if (embed.statusTimer > 0.0f) {
        float statusFs = fmaxf(20.0f, 28.0f * k);
        Vector2 status = MeasureTextEx(font, embed.statusText, statusFs, 0.0f);
        DrawRectangle((int)((sw - status.x) * 0.5f - 20.0f), (int)(sh - 88.0f * k),
                      (int)(status.x + 40.0f), (int)(52.0f * k), Fade(BLACK, 0.72f * a));
        DrawTextEx(font, embed.statusText, (Vector2){ (sw - status.x) * 0.5f, sh - 76.0f * k },
                   statusFs, 0.0f, Fade(WHITE, a));
    }
}

void Embed_DrawBack(EmbedScreen screen, Rectangle card, float t)
{
    if (!embed.active) return;
    Rectangle a = Embed_Dest(screen, (float)GetScreenWidth(), (float)GetScreenHeight(),
                                 embed.fbw, embed.fbh);
    float q = 1.0f - t;
    Embed_DrawZoomCrt(embed.tex, a, card, 1.0f - Embed_BackEase(t), q * q, 0.35f * q,
                      Embed_UseCrt(screen), Embed_CrtScan(screen), embed.gpu && embed.texFlip);
}

void Embed_DrawExternalResumeFrame(EmbedScreen screen)
{
    if (!embed.active || !embed.external) return;
    Rectangle dst = Embed_Dest(screen, (float)GetScreenWidth(), (float)GetScreenHeight(),
                                   embed.fbw, embed.fbh);
    ClearBackground(BLACK);
    if (embed.externalLoaded) return;   /* a loaded suspend point: black until the child shows its state */
    DrawTexturePro_OrCrt(Embed_UseCrt(screen), screen, dst);
}
#endif /* _WIN32 */

#endif /* EMBED_IMPLEMENTATION_ONCE */
#endif /* EMBED_IMPLEMENTATION */
