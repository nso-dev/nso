/* main.c - NSO's frontend: one translation unit. The libraries (raylib, the *_IMPLEMENTATION headers) are
 * included first; then come the global state, the forward declarations and the module headers, each
 * included where its code sits in the file, after everything it uses (they are not standalone headers):
 *   boxart.h                    covers of the active system
 *   instance.h                  one NSO at a time (with the signal handlers)
 *   menuring.h, selfupdate.h,   systems menu: cursors, self-update job, the menu itself,
 *   sysmenu_ui.h, hint_ui.h,    pad watch and hint glyphs, shadows / info bars / blur
 *   fx_ui.h
 *   reveal_ui.h, repo_ui.h      new-cover reveal, repository downloads
 *   sidebar_ui.h, then syslist.h (implementation), padui.h, ctl_ui.h
 *   portget_ui.h, catpick.h, version_ui.h, sortpanel.h, details_ui.h, statuspanel.h
 *   gamelaunch.h, transitions.h, home_ui.h, fonts.h
 * then main(). */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/inotify.h>

#include "menu_launcher.h"

#include "launch.h"
#include "update.h"
#include "updcore.h"
#include "screenanim.h"
#include "raylib.h"
#define RAYMATH_STATIC_INLINE   /* header-only: no libraylib symbol needed */
#include "raymath.h"
#include "rlgl.h"   /* blend factors: erase inside the sidebar icon texture */
#ifdef NSO_RELEASE
#include "assetpack.h"
#endif

#define GAMESEL_IMPLEMENTATION
#include "gamesel.h"
#include "syslist.h"

#define SAVESTATE_IMPLEMENTATION
#include "savestate.h"
#define LANG_IMPLEMENTATION
#include "lang.h"
#define REPOS_IMPLEMENTATION
#include "repos.h"
#define PORTGET_IMPLEMENTATION
#include "portget.h"
#define DOWNLOADS_IMPLEMENTATION
#include "downloads.h"
#include "portsrc.h"
#define COVERS_IMPLEMENTATION
#include "covers.h"
#include <time.h>

#define NSO_IMPLEMENTATION
#include "nso.h"
#define SFX_IMPLEMENTATION
#include "sfx.h"
#define ENTERANIM_IMPLEMENTATION
#include "enteranim.h"
#define HIDEANIM_IMPLEMENTATION
#include "hideanim.h"
#define CRTPARAMS_IMPLEMENTATION
#include "crtparams.h"
#define CRTGEOM_IMPLEMENTATION
#include "crtgeom.h"
#define EMBED_IMPLEMENTATION
static bool Ctl_GuidePressed(bool raylibPressed);   /* ctl_ui.h: Home / guide from raylib or raw js; embed.h calls it */
#include "sysmod.h"
#include "embed.h"
#define REWIND_IMPLEMENTATION
#include "rewind.h"

#define SCREEN_WIDTH 1920
#define SCREEN_HEIGHT 1080
#define FPS 60

/* Grid capacity, derived from the catalogs: every static entry plus the
 * wiki-live display rows one system can add (SYSLIST_MAX). Adding games to a
 * system header raises this automatically. */
#define NSO_COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define MAX_GAMES (50 + SYSLIST_MAX)   /* 50: the NES catalog size nes_games[] used to give */

#define ORDER_IMPLEMENTATION
#include "order.h"
#define COVERREVEAL_IMPLEMENTATION
#include "coverreveal.h"
#include "gridlayout.h"
#define SORT_IMPLEMENTATION
#include "sort.h"
#define HIDE_IMPLEMENTATION
#include "hide.h"
#define SYSSTATUS_IMPLEMENTATION
#include "sysstatus.h"
#define FAV_IMPLEMENTATION
#include "fav.h"
#define VERSION_IMPLEMENTATION
#include "version.h"

/* Forward declarations: functions defined further down this translation unit (or in a module
 * header main.c includes later) that earlier code calls. Kept together here, one per function. */
static void Hide_Toggle(void);
static void Hide_Resync(bool live);
static void CoverSize_Note(int index, int w, int h);
static void EnsureDirectoryTree(const char *path);
static const char *GameSlug(const GameEntry *game, char *slug, size_t cap);
static void Lang_ConfigPath(char *dst, size_t n);
static bool GameIsLaunchable(const GameEntry *game);
static void GameExit_Reset(void);
static void GameExit_Begin(void);
static void GameExit_Step(float dt);
static void GameEnter_Reset(void);
static void GameEnter_Begin(void);
static void GameEnter_Step(float dt);
static void BeginMosaicEnterIntro(void);
static bool GameMenuDirectory(char *out, size_t cap, const GameEntry *game);
static const char *PadUi_BarText(void);
static float PadUi_RingProgress(int which);
static bool PadUi_SwallowBack(void);
static const char *Status_LegendText(void);
static float StatusHudK(float sw, float sh);
static float SystemTileScale(int i);
static float SysNudgeX(void);
static void Downloads_DrawSmooth(float sw, float sh);
static void Album_DrawSmooth(float sw, float sh);
static void Album_Close(void);
static void Album_Open(void);
static void Album_Input(bool up, bool down, bool left, bool right, bool ok, bool back);
static void Album_CaptureInput(void);
static void Album_CaptureFrame(void);
static int HomeCount(void);
static void Systems_Discover(void);
const char *GetBaseDirectory(void);
static void PlatformArts_Load(void);
static void Ctl_Draw(float sw, float sh);
static void Ctl_DrawSmooth(float sw, float sh);
static int Ctl_PlayerOfPad(int gp);
static int Ctl_BatteryOfPad(int gp);
static int Ctl_N64Pad(void);
static NsoPadLink Ctl_LinkOfPad(int gp);
static int Ctl_TypeOfPad(int gp);
static void Ctl_DrawType(Rectangle a, int type, bool dim, Color bg);
static void Ctl_TipPoll(void);
static void Ctl_TipPush(int gp);
static bool SortPanel_Active(void);
static Image LoadBoxartImage(const char *path);
static bool CoverLoader_Owns(int gameIdx);
static bool coverLoaderHasWork(void);
static void CoverReload_Stamp(const char *ev);
static void MosaicBlur_HoldBegin(void);
static void Version_Install(int sys);
static int Pad_N64Index(void);
static NsoPadLink Pad_LinkNow(void);
static void DrawSystemTileBody(const PlatformEntry *p, Rectangle dst, float r);
static void System_Prepare(int s);
static bool SysIdIsRetro(const char *id);
static bool PortGet_RomSeen(const PortAsset *a, char *dst, size_t n);
static void EnterFonts_Load(void);

typedef struct {
    PlatformEntry *platform;
    GameEntry     *games;
    const int     *gameCount;
} System;

#define MAX_SYSTEMS 16   /* capacity of systems[]; the systems themselves are discovered on disk */

/* systems[]: the installed systems, discovered by Systems_Discover() from the systems/ folder, never a
 * hardcoded list. A system is listed only once its download put its own files in systems/<id>/
 * (Dl_IsInstalled); systems/n64/ with only the user's roms/ is not. Its name, card art and games come
 * from the systems/<id>/<id>.h that its download ships (Dl_LoadSystemDef), else from the folder itself.
 * New systems found later (a download finished) are appended, so existing indices stay valid. */
static System systems[MAX_SYSTEMS];
static int systemCount = 0;

static System sysNone = { .games = (GameEntry[1]){ { .title = NULL } }, .gameCount = &(int){ 0 },
                          .platform = &(PlatformEntry){ .id = "", .name = "" } };

static char *Sys_Dup(const char *v) { return v ? strdup(v) : NULL; }

static void Systems_Add(const char *id)
{
    DlSysDef def = { 0 };
    bool have = Dl_LoadSystemDef(GetBaseDirectory(), id, &def);
    PlatformEntry *pl = calloc(1, sizeof *pl);
    int n = have ? def.gameCount : 0;
    GameEntry *games = calloc((size_t)n + 1, sizeof *games);
    int *count = calloc(1, sizeof *count);
    if (!pl || !games || !count || systemCount >= MAX_SYSTEMS) {
        free(pl); free(games); free(count);
        if (have) Dl_FreeSystemDef(&def);
        return;
    }
    pl->id = strdup(have && def.id ? def.id : id);
    if (have && def.name) pl->name = strdup(def.name);
    else {   /* no header: the folder name in capitals */
        char *nm = strdup(id);
        for (char *c = nm; *c; c++) *c = (char)toupper((unsigned char)*c);
        pl->name = nm;
    }
    pl->imagePath = have && def.imagePath ? strdup(def.imagePath)
                  : strdup(TextFormat("systems/%s/assets/%s.png", id, id));
    pl->openSoundPath = have ? Sys_Dup(def.openSoundPath) : NULL;
    pl->orient = have && def.orient == 1 ? SLOT_ORIENT_JAPAN : SLOT_ORIENT_USA;
    for (int i = 0; i < n; i++) {
        const DlGameDef *d = &def.games[i];
        games[i] = (GameEntry){
            .title = Sys_Dup(d->title), .boxartPath = Sys_Dup(d->boxartPath), .dir = Sys_Dup(d->dir),
            .binary = Sys_Dup(d->binary), .stateDir = Sys_Dup(d->stateDir), .orient = d->orient,
            .embedRomKey = Sys_Dup(d->embedRomKey), .embedDataDefault = Sys_Dup(d->embedDataDefault),
            .appDir = Sys_Dup(d->appDir), .args = Sys_Dup(d->args), .env = Sys_Dup(d->env),
            .startKeys = Sys_Dup(d->startKeys), .group = Sys_Dup(d->group), .version = Sys_Dup(d->version),
            .externalMenu = d->externalMenu, .externalSlots = d->externalSlots, .crtHook = d->crtHook,
            .embeddedModule = d->embeddedModule,
        };
    }
    *count = n;
    systems[systemCount++] = (System){ .platform = pl, .games = games, .gameCount = count };
    if (have) Dl_FreeSystemDef(&def);
}

static void Systems_Discover(void)
{
    char ids[MAX_SYSTEMS][DL_SYS_ID];
    int n = Dl_InstalledSystems(GetBaseDirectory(), ids, MAX_SYSTEMS);
    for (int i = 0; i < n; i++) {
        bool known = false;
        for (int s = 0; s < systemCount; s++)
            if (!strcmp(systems[s].platform->id, ids[i])) known = true;
        if (!known) Systems_Add(ids[i]);
    }
}

/* Hide unplayable / Favorites filter (hide.h, fav.h, per system): the games
 * array keeps every title; hidden ones are moved to the back and only the
 * first hideShown are shown while hideReady (a filter is on). */
static bool hideOn[MAX_SYSTEMS];
static bool hideReady[MAX_SYSTEMS];
static int hideShown[MAX_SYSTEMS];
static bool favOn[MAX_SYSTEMS];
static char *favText[MAX_SYSTEMS];
static bool showHidden[MAX_SYSTEMS];
static char *hiddenText[MAX_SYSTEMS];
static char *coverRevealText[MAX_SYSTEMS];

static Texture2D gameBoxarts[MAX_GAMES];
/* A newly installed cover not yet shown: the tile stays the red NEW placeholder
 * until A plays the hide-game flip. Unrevealed keys live in
 * coverRevealText (saved per system); these arrays are the in-flight flip. */
static unsigned char coverRevealFlip[MAX_GAMES];
static float coverRevealT[MAX_GAMES];
/* Cached even after the GPU texture is unloaded, so the mosaic does not jump. */
static float boxartMetaW[MAX_GAMES];
static float boxartMetaH[MAX_GAMES];
/* Covers are keyed by game/group, not by slot index, so a hide or filter
 * rebuild can move textures and size metadata with their titles. */
static char coverSlotKey[MAX_GAMES][COVER_KEY_MAX];
static int coverSlotN;

static void Cover_RememberGame(int index, const GameEntry *g)
{
    if (index < 0 || index >= MAX_GAMES) return;
    Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL,
               coverSlotKey[index], sizeof(coverSlotKey[index]));
    if (coverSlotN <= index) coverSlotN = index + 1;
}


static void BoxartMetaRemember(int index, int w, int h)
{
    if (index < 0 || index >= MAX_GAMES) return;
    if (w > 0 && h > 0) {
        boxartMetaW[index] = (float)w;
        boxartMetaH[index] = (float)h;
        CoverSize_Note(index, w, h);
    }
}

static const int ASSET_MAX_BOXART_W = 512;
static const int ASSET_MAX_BOXART_H = 384;
static const float SLIDE_SPEED = 100.0f;
static const float SIDEBAR_RAIL_FRAC = 0.06f; // side bar size 
static const float SIDEBAR_OPEN_FRAC = 0.385f;   /* video: ~38.6% */
static const float SIDEBAR_OVERSHOOT = 0.08f; /* past target, then settle */
static const float SIDEBAR_WIDTH_LERP = 0.44f;
/* The side menu's open / close slides, read frame by frame off the Switch Online side-menu reference clip
 * (30 fps, one knot per video frame, as the fraction of the way to full width). Open: out past full width
 * and back, 0.2 s. Close: speeds up straight to the rail with no bounce, 0.17 s. */
enum { SB_KNOT_N = 7 };
static const float SB_KNOT_SEC = 1.0f / 30.0f;
static const float SB_OPEN_KNOTS[SB_KNOT_N] = { 0.00f, 0.24f, 0.58f, 1.02f, 1.08f, 1.04f, 1.00f };
static const float SB_CLOSE_KNOTS[SB_KNOT_N] = { 1.00f, 0.98f, 0.92f, 0.76f, 0.42f, 0.02f, 0.00f };
/* Settings panel (and the row highlight tint) fade in / out, with a slight slide from the right. */
static const float SB_PANEL_IN_SEC = 0.17f;
static const float SB_PANEL_OUT_SEC = 0.12f;
static const float SB_PANEL_SLIDE_FRAC = 0.012f;
/* 3 full rows + ~10% of a fourth so the user sees more games below */
static const float MOSAIC_VISIBLE_ROWS = 3.1f;
static const float MOSAIC_GAP = 1.0f; /* px between covers, and between grid and sidebar */
static const float MOSAIC_GROW_DELAY_SEC = 0.3f;
static const float INFO_BAR_FADE_SEC = 0.4f;
static const float INFO_BAR_SLIDE_PX = 13.0f;
static const float MOSAIC_SELECT_SCALE = 1.18f;
static const float MOSAIC_LIFT_SCALE = 0.92f;   /* Y Move: lifted tile (video: ~0.92 of its cell) */
/* Details fade = picom's default fade (the user runs `picom -fc`, no config):
 * linear, fade-in-step 0.028 / fade-out-step 0.03 every fade-delta 10 ms,
 * i.e. ~0.36 s in and ~0.33 s out, time-based. */
static const float DETAILS_FADE_IN_STEP = 0.028f;
static const float DETAILS_FADE_OUT_STEP = 0.03f;
static const float DETAILS_FADE_DELTA_MS = 10.0f;


static char baseDir[1024] = {0};
static int baseDirInitialized = 0;

/* Active system index (systems menu + mosaic) */
static int currentSystem = 0;

/* Systems menu: plain gray backdrop, cards in a centred W/2 x H/2 box. */
static const Color MENU_BG = { 28, 28, 28, 255 };
static const float MENU_CARD_ROUNDNESS = 0.10f;

typedef struct {
    int screenW;
    int screenH;
    int originX;   /* left inset reserved for sidebar rail */
    int contentW;  /* usable width for game slots */
    float totalH;
    Rectangle slots[MAX_GAMES];
    Rectangle items[MAX_GAMES];
    int itemRows[MAX_GAMES];
    float selectScale[MAX_GAMES]; /* selected grow target (1.18, or full size if larger) */
    int rowCount;
} GridLayout;

static float SidebarRailWidth(void) {
    return (float)GetScreenWidth() * SIDEBAR_RAIL_FRAC;
}

static float SidebarOpenWidth(void) {
    return (float)GetScreenWidth() * SIDEBAR_OPEN_FRAC;
}

static System *ActiveSystem(void) {
    if (currentSystem < 0 || currentSystem >= systemCount) {
        return systemCount > 0 ? &systems[0] : &sysNone;
    }
    return &systems[currentSystem];
}

/* Every title of the active system, shown or not. */
static int ActiveGameTotal(void) {
    return *ActiveSystem()->gameCount;
}

/* Titles in the grid: all of them, or the filtered prefix (hide unplayable
 * and/or Favorites). */
static int ActiveGameCount(void) {
    int s = (int)(ActiveSystem() - systems);
    return hideReady[s] ? hideShown[s] : ActiveGameTotal();
}

static GameEntry *ActiveGames(void) {
    return ActiveSystem()->games;
}

static SlotOrientation ActivePlatformOrient(void) {
    PlatformEntry *p = ActiveSystem()->platform;
    return p ? p->orient : SLOT_ORIENT_USA;
}

static SlotOrientation GameOrientAt(int gameIdx) {
    GameEntry *games = ActiveGames();
    int count = ActiveGameCount();
    if (gameIdx < 0 || gameIdx >= count || !games) {
        return ActivePlatformOrient();
    }
    return Nso_ResolveOrient(ActiveSystem()->platform, &games[gameIdx]);
}

/* Fit an aspect-correct (w/h) rect inside a cell. */
static void FitAspectInCell(float cellW, float cellH, float aspect,
                            float *outW, float *outH) {
    if (aspect <= 0.0f) aspect = 4.0f / 3.0f;
    if (cellW / cellH > aspect) {
        *outH = cellH;
        *outW = cellH * aspect;
    } else {
        *outW = cellW;
        *outH = cellW / aspect;
    }
}

/* Cover sizes read from file headers (no decode) by a background thread when a
 * system is first opened, for its covers, at the size the loader will give them.
 * So a grid is laid out with each cover's real shape on its first frame and
 * slots do not jump as textures arrive. Keyed by full path; the table is
 * built on the main thread while no thread runs, the thread only fills sizes
 * (state 0 -> 1/2). */
#define COVER_SIZE_CAP 8192
static struct {
    char *path[COVER_SIZE_CAP];
    int w[COVER_SIZE_CAP], h[COVER_SIZE_CAP];
    atomic_int state[COVER_SIZE_CAP];   /* 0 pending, 1 sized, 2 no header */
    int hash[COVER_SIZE_CAP * 2];       /* index + 1, 0 = empty */
    int n, from;   /* the thread sizes entries [from, n) */
    pthread_t thread;
    bool running;
    atomic_bool cancel;
} coverSize;

static unsigned CoverSize_Hash(const char *p)
{
    unsigned h = 2166136261u;
    while (*p) { h ^= (unsigned char)*p++; h *= 16777619u; }
    return h;
}

static int CoverSize_Find(const char *path, int add)
{
    if (!path || !path[0]) return -1;
    unsigned m = COVER_SIZE_CAP * 2 - 1, k = CoverSize_Hash(path) & m;
    for (;;) {
        int e = coverSize.hash[k];
        if (e == 0) break;
        if (strcmp(coverSize.path[e - 1], path) == 0) return e - 1;
        k = (k + 1) & m;
    }
    if (!add || coverSize.n >= COVER_SIZE_CAP) return -1;
    char *dup = strdup(path);
    if (!dup) return -1;
    int i = coverSize.n++;
    coverSize.path[i] = dup;
    coverSize.hash[k] = i + 1;
    return i;
}

static void *CoverSizeThread(void *arg)
{
    (void)arg;
    static unsigned char head[65536];
    for (int i = coverSize.from; i < coverSize.n; i++) {
        if (atomic_load(&coverSize.cancel)) break;
        int w = 0, h = 0, ok = 0;
        FILE *f = fopen(coverSize.path[i], "rb");
        if (f) {
            size_t n = fread(head, 1, 32, f);
            if (n >= 2 && head[0] == 0xFF && head[1] == 0xD8) {
                n += fread(head + n, 1, sizeof(head) - n, f);
            }
            fclose(f);
            ok = Grid_ImageHeaderSize(head, n, &w, &h);
        }
        if (ok) {
            Grid_BoxartFitSize(w, h, ASSET_MAX_BOXART_W, ASSET_MAX_BOXART_H,
                               &coverSize.w[i], &coverSize.h[i]);
        }
        atomic_store(&coverSize.state[i], ok ? 1 : 2);
    }
    return NULL;
}

static void CoverSize_Probe(int s)
{
    const GameEntry *games = systems[s].games;
    int count = systems[s].gameCount ? *systems[s].gameCount : 0;
    if (count > MAX_GAMES) count = MAX_GAMES;
    if (coverSize.running) { pthread_join(coverSize.thread, NULL); coverSize.running = false; }
    coverSize.from = coverSize.n;
    for (int i = 0; games && i < count; i++) {
        const char *rel = games[i].boxartPath;
        if (rel && rel[0]) CoverSize_Find(GetDataPath(rel), 1);
    }
    atomic_store(&coverSize.cancel, false);
    coverSize.running = pthread_create(&coverSize.thread, NULL, CoverSizeThread, NULL) == 0;
}

static void CoverSize_Stop(void)
{
    atomic_store(&coverSize.cancel, true);
    if (coverSize.running) {
        pthread_join(coverSize.thread, NULL);
        coverSize.running = false;
    }
    for (int i = 0; i < coverSize.n; i++) { free(coverSize.path[i]); coverSize.path[i] = NULL; }
    memset(coverSize.hash, 0, sizeof coverSize.hash);
    coverSize.n = 0;
}

/* A cover was loaded (or replaced on disk): keep its header size current so
 * the next visit lays it out at this size. Main thread; entries the size
 * thread has not reached yet (state 0) are left to it. */
static void CoverSize_Note(int index, int w, int h)
{
    if (index < 0 || index >= ActiveGameCount()) return;
    const char *rel = ActiveGames()[index].boxartPath;
    int c = (rel && rel[0]) ? CoverSize_Find(GetDataPath(rel), 0) : -1;
    if (c < 0 || atomic_load(&coverSize.state[c]) == 0) return;
    coverSize.w[c] = w;
    coverSize.h[c] = h;
    atomic_store(&coverSize.state[c], 1);
}

/* Known cover aspect: loaded size, else the header size; 0 = not known yet.
 * meta -1 = no header size (texture size arrives with the cover). */
static float GridItemKnownAspect(int index) {
    if (index < 0 || index >= MAX_GAMES) return 0.0f;
    if (boxartMetaW[index] == 0.0f && index < ActiveGameCount()) {
        const char *rel = ActiveGames()[index].boxartPath;
        int c = (rel && rel[0]) ? CoverSize_Find(GetDataPath(rel), 0) : -1;
        int st = c >= 0 ? atomic_load(&coverSize.state[c]) : 2;
        if (st == 1) BoxartMetaRemember(index, coverSize.w[c], coverSize.h[c]);
        else if (st == 2) { boxartMetaW[index] = -1.0f; boxartMetaH[index] = -1.0f; }
    }
    if (boxartMetaW[index] > 0.0f && boxartMetaH[index] > 0.0f) {
        return boxartMetaW[index] / boxartMetaH[index];
    }
    if (gameBoxarts[index].id != 0
        && gameBoxarts[index].width > 0
        && gameBoxarts[index].height > 0) {
        return (float)gameBoxarts[index].width / (float)gameBoxarts[index].height;
    }
    return 0.0f;
}

static float GridItemAspect(int index) {
    float a = GridItemKnownAspect(index);
    return a > 0.0f ? a : Nso_OrientAspect(GameOrientAt(index));
}

GridLayout GetGridLayout(void) {
    GridLayout g;
    g.screenW = GetScreenWidth();
    g.screenH = GetScreenHeight();
    /* Any window shape (monitor resolution, fullscreen, free resize): lay the covers out on the largest
     * 16:9 area that fits the window, centred, so the grid keeps its 1920x1080 arrangement (the 10%
     * stretch / shrink limit and at least 4 covers per row). At 16:9 this is the whole window. */
    float layK = fminf((float)g.screenW / (float)SCREEN_WIDTH, (float)g.screenH / (float)SCREEN_HEIGHT);
    int layW = (int)lroundf((float)SCREEN_WIDTH * layK), layH = (int)lroundf((float)SCREEN_HEIGHT * layK);
    if (layW < 1) layW = 1;
    if (layH < 1) layH = 1;
    float layOffX = (float)(g.screenW - layW) * 0.5f;
    g.originX = (int)((float)layW * SIDEBAR_RAIL_FRAC);
    if (g.originX < 0) g.originX = 0;
    g.contentW = layW - g.originX;
    if (g.contentW < 1) g.contentW = 1;
    int layOriginX = g.originX;   /* rail offset inside the 16:9 area; Grid_Pack places covers from it */
    g.originX += (int)layOffX;

    int count = ActiveGameCount();
    if (count > MAX_GAMES) count = MAX_GAMES;
    if (count <= 0) {
        g.totalH = 0.0f;
        g.rowCount = 0;
        return g;
    }

    /* Per-system base slot, ±10% flex to the cover aspect, 1px MOSAIC_GAP
     * between covers and between the grid and the sidebar. Full rows fill
     * the width; a short last row stays at the standard scale. */
    const char *sysId = (ActiveSystem()->platform && ActiveSystem()->platform->id)
        ? ActiveSystem()->platform->id : "";
    float aspects[MAX_GAMES];
    GridLaidItem laid[MAX_GAMES];
    /* A cover not sized yet takes the system's base shape (Grid_Pack's
     * fallback), not a 4:3 guess; SNES keeps the per-game orientation. */
    int mixSys = Grid_Lookup(sysId)->mix;
    for (int i = 0; i < count; i++) {
        aspects[i] = mixSys ? GridItemAspect(i) : GridItemKnownAspect(i);
    }
    Grid_Pack(sysId, layW, layH, layOriginX, g.contentW,
              aspects, count, MOSAIC_GAP, MOSAIC_VISIBLE_ROWS,
              laid, MAX_GAMES, &g.totalH, &g.rowCount);
    g.contentW = g.screenW - g.originX;
    for (int i = 0; i < count; i++) {
        Rectangle slot = { laid[i].x + layOffX, laid[i].y, laid[i].w, laid[i].h };
        g.slots[i] = slot;
        g.items[i] = slot;
        g.itemRows[i] = laid[i].row;
        float target = MOSAIC_SELECT_SCALE;
        if (laid[i].fullScale > target) target = laid[i].fullScale;
        g.selectScale[i] = target;
    }
    return g;
}

float GridMaxScroll(const GridLayout *g, int itemCount) {
    if (!g || itemCount <= 0) {
        return 0.0f;
    }

    return fmaxf(0.0f, g->totalH - (float)g->screenH);
}

float GridTargetViewportY(const GridLayout *g, int selectedIndex, int itemCount,
                          float currentViewportY) {
    if (!g || itemCount <= 0) {
        return 0.0f;
    }

    if (selectedIndex < 0 || selectedIndex >= itemCount) return 0.0f;
    Rectangle item = g->slots[selectedIndex];
    float target = currentViewportY;
    if (item.y < currentViewportY) target = item.y;
    else if (item.y + item.height > currentViewportY + (float)g->screenH)
        target = item.y + item.height - (float)g->screenH;
    return Clamp(target, 0.0f, GridMaxScroll(g, itemCount));
}

static int GridNavigate(const GridLayout *g, int idx, int count, OrderNav dir) {
    if (!g || count <= 0 || idx < 0 || idx >= count) return idx;
    int row = g->itemRows[idx];
    if (dir == ORDER_NAV_LEFT) return idx > 0 ? idx - 1 : idx;
    if (dir == ORDER_NAV_RIGHT) return idx + 1 < count ? idx + 1 : idx;
    if (g->rowCount <= 1) return idx;
    int targetRow = dir == ORDER_NAV_UP ? row - 1 : row + 1;
    float center = g->items[idx].x + g->items[idx].width * 0.5f;
    int best = idx;
    float bestDistance = INFINITY;
    for (int i = 0; i < count; i++) {
        if (g->itemRows[i] != targetRow) continue;
        float candidate = g->items[i].x + g->items[i].width * 0.5f;
        float distance = fabsf(candidate - center);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = i;
        }
    }
    return best;
}

float GridClampViewportY(const GridLayout *g, float viewportY, int itemCount) {
    float maxScroll = GridMaxScroll(g, itemCount);
    if (viewportY < 0.0f) {
        return 0.0f;
    }
    if (viewportY > maxScroll) {
        return maxScroll;
    }
    return viewportY;
}

static void InitBaseDirectory(void) {
    if (baseDirInitialized) return;

    const char *env = getenv("NSO_BASE_DIR");
    if (env && env[0] != '\0') {
        strncpy(baseDir, env, sizeof(baseDir) - 1);
        baseDir[sizeof(baseDir) - 1] = '\0';
        baseDirInitialized = 1;
        return;
    }

    const char *appDir = GetApplicationDirectory();
    if (appDir && appDir[0] != '\0') {
        strncpy(baseDir, appDir, sizeof(baseDir) - 1);
        baseDir[sizeof(baseDir) - 1] = '\0';
        baseDirInitialized = 1;
        return;
    }

    const char *cwd = GetWorkingDirectory();
    if (cwd && cwd[0] != '\0') {
        strncpy(baseDir, cwd, sizeof(baseDir) - 1);
        baseDir[sizeof(baseDir) - 1] = '\0';
    } else {
        strcpy(baseDir, ".");
    }

    baseDirInitialized = 1;
}

const char *GetBaseDirectory(void) {
    InitBaseDirectory();
    return baseDir;
}

/* The home row shows systems[]: the installed systems, and only those (Systems_Discover). */
static int HomeCount(void)
{
    return systemCount;
}

const char *GetDataPath(const char *relativePath) {
    static char fullPath[2048];

    const char *base = GetBaseDirectory();

    if (!relativePath || relativePath[0] == '\0') {
        snprintf(fullPath, sizeof(fullPath), "%s", base);
    } else {
        size_t bl = strlen(base), room = bl + 1 < sizeof(fullPath) ? sizeof(fullPath) - bl - 2 : 0;
        /* bounded copy: a longer relative path is cut, as a plain snprintf would cut it */
        snprintf(fullPath, sizeof(fullPath), "%s/%.*s", base, (int)room, relativePath);
    }

    return fullPath;
}


/* Directory containing this NSO executable (/proc/self/exe), not the CWD. */
static char nsoExeDirBuf[2048];
static int nsoExeDirReady;

static const char *NsoExeDir(void)
{
    if (nsoExeDirReady) return nsoExeDirBuf;
    nsoExeDirBuf[0] = '\0';
#ifndef _WIN32
    {
        char link[2048];
        ssize_t n = readlink("/proc/self/exe", link, sizeof(link) - 1);
        if (n > 0) {
            char *slash;
            static const char deleted[] = " (deleted)";
            link[n] = '\0';
            if ((size_t)n > sizeof(deleted) - 1
                && strcmp(link + (size_t)n - (sizeof(deleted) - 1), deleted) == 0)
                link[(size_t)n - (sizeof(deleted) - 1)] = '\0';
            slash = strrchr(link, '/');
            if (slash) {
                if (slash == link) slash[1] = '\0';
                else *slash = '\0';
                snprintf(nsoExeDirBuf, sizeof(nsoExeDirBuf), "%s", link);
            }
        }
    }
#endif
    if (!nsoExeDirBuf[0]) {
        const char *app = GetApplicationDirectory();
        if (app && app[0]) {
            size_t L = strlen(app);
            snprintf(nsoExeDirBuf, sizeof(nsoExeDirBuf), "%s", app);
            if (L > 1 && nsoExeDirBuf[L - 1] == '/') nsoExeDirBuf[L - 1] = '\0';
        } else {
            snprintf(nsoExeDirBuf, sizeof(nsoExeDirBuf), "%s", ".");
        }
    }
    nsoExeDirReady = 1;
    return nsoExeDirBuf;
}

/* Materialize shaders/crtgeom.glsl on disk so a child port can load it
 * (the pack hook only serves this process). */
static void NsoEnsureShaderFile(void)
{
    char dest[2048], dir[2048];
    char *text;
    snprintf(dest, sizeof(dest), "%s", GetDataPath("shaders/crtgeom.glsl"));
    if (FileExists(dest) && GetFileLength(dest) > 0) return;
    text = LoadFileText("shaders/crtgeom.glsl");
    if (!text) text = LoadFileText(dest);
    if (!text) return;
    snprintf(dir, sizeof(dir), "%s", GetDataPath("shaders"));
    EnsureDirectoryTree(dir);
    SaveFileText(dest, text);
    UnloadFileText(text);
}

/* Copy the folder tree from -> to (to and its parents made here). */
static bool SaveTree_Copy(const char *from, const char *to)
{
    EnsureDirectoryTree(to);
    if (!DirectoryExists(to)) return false;
    FilePathList list = LoadDirectoryFiles(from);
    bool ok = true;
    for (unsigned int i = 0; ok && i < list.count; i++) {
        const char *name = GetFileName(list.paths[i]);
        char dst[2400];
        if (snprintf(dst, sizeof(dst), "%s/%s", to, name) >= (int)sizeof(dst)) { ok = false; break; }
        if (DirectoryExists(list.paths[i])) ok = SaveTree_Copy(list.paths[i], dst);
        else ok = Ss_CopyFile(list.paths[i], dst) == 0;
    }
    UnloadDirectoryFiles(list);
    return ok;
}

/* The game's saves used to live in saves/<system>/<id>; they now live in the game's own folder
 * (systems/<system>/<id>/saves, the GameEntry.stateDir). At startup a copy of the old folder goes
 * there once, so existing suspend points carry over (the old folder stays); through a temp folder
 * so a failed copy leaves no half-done save folder (the next start copies over the temp folder
 * again). */
static void Saves_CopyOldPerGame(void)
{
    for (int s = 0; s < systemCount; s++) {
        const char *sys = systems[s].platform->id;
        for (int i = 0; i < *systems[s].gameCount; i++) {
            const GameEntry *g = &systems[s].games[i];
            const char *slash;
            char rel[512], from[2112], to[2112], tmp[2200];
            if (!g->stateDir || !g->stateDir[0] || !g->dir || !g->dir[0]) continue;
            slash = strrchr(g->dir, '/');
            snprintf(rel, sizeof(rel), "saves/%s/%s", sys, slash ? slash + 1 : g->dir);
            snprintf(from, sizeof(from), "%s", GetDataPath(rel));
            snprintf(to, sizeof(to), "%s", GetDataPath(g->stateDir));
            if (!DirectoryExists(from) || DirectoryExists(to) || FileExists(to)) continue;
            snprintf(tmp, sizeof(tmp), "%s.copying", to);
            if (!SaveTree_Copy(from, tmp) || rename(tmp, to) != 0)
                fprintf(stderr, "NSO: could not copy %s to %s\n", from, to);
        }
    }
}

/* The CRT Effect per-game steps used to live in config/crtgeom/<system>/<title slug>.cfg; they now
 * live in the game's own folder (<dir>/config/crtgeom.cfg). At startup the file matching each
 * catalog game moves there and the cfgs whose game no longer exists are removed; the system
 * default _default.cfg stays. */
static void Crtgeom_MovePerGame(void)
{
    for (int s = 0; s < systemCount; s++) {
        const char *sys = systems[s].platform->id;
        for (int i = 0; i < *systems[s].gameCount; i++) {
            const GameEntry *g = &systems[s].games[i];
            char slug[128], old[2112], dir[2112], to[2112];
            if (!g->dir || !g->dir[0]) continue;
            GameSlug(g, slug, sizeof(slug));
            snprintf(old, sizeof(old), "%s", GetDataPath(TextFormat("config/crtgeom/%s/%s.cfg", sys, slug)));
            if (!FileExists(old)) continue;
            snprintf(dir, sizeof(dir), "%s", GetDataPath(TextFormat("%s/config", g->dir)));
            snprintf(to, sizeof(to), "%s", GetDataPath(TextFormat("%s/config/crtgeom.cfg", g->dir)));
            EnsureDirectoryTree(dir);
            if (FileExists(to)) { remove(old); continue; }   /* stale duplicate: the game folder is the live one */
            if (rename(old, to) != 0)
                fprintf(stderr, "NSO: could not move %s to %s\n", old, to);
        }
    }
    DIR *root = opendir(GetDataPath("config/crtgeom"));
    if (!root) return;
    struct dirent *sy;
    while ((sy = readdir(root)) != NULL) {
        if (sy->d_name[0] == '.') continue;
        char sysDir[2200];
        snprintf(sysDir, sizeof(sysDir), "%s", GetDataPath(TextFormat("config/crtgeom/%s", sy->d_name)));
        DIR *sd = opendir(sysDir);
        if (!sd) continue;
        struct dirent *fl;
        while ((fl = readdir(sd)) != NULL) {
            size_t n = strlen(fl->d_name);
            if (n < 5 || strcmp(fl->d_name + n - 4, ".cfg") != 0) continue;
            if (strcmp(fl->d_name, "_default.cfg") == 0) continue;   /* system default: kept */
            char path[2300];
            snprintf(path, sizeof(path), "%s", GetDataPath(TextFormat("config/crtgeom/%s/%s", sy->d_name, fl->d_name)));
            if (remove(path) != 0)
                fprintf(stderr, "NSO: could not remove %s\n", path);
        }
        closedir(sd);
    }
    closedir(root);
}

/* The per-system state files used to live in config/<kind>-<id>.txt; they now live in the
 * system's own folder (systems/<id>/config/<kind>.txt). At startup the file matching each
 * catalog system moves there; a stale duplicate loses to the new one. Systems no longer in
 * the catalog keep their files in config/ (nothing reads them anymore). */
static void SysCfg_MovePerSystem(void)
{
    static const char *const kinds[] = { "dates", "favorites", "hidden", "order", "played", "versions" };
    for (int s = 0; s < systemCount; s++) {
        const char *id = systems[s].platform->id;
        for (size_t k = 0; k < sizeof kinds / sizeof *kinds; k++) {
            char old[2112], to[2112], dir[2112];
            snprintf(old, sizeof(old), "%s", GetDataPath(TextFormat("config/%s-%s.txt", kinds[k], id)));
            if (!FileExists(old)) continue;
            snprintf(dir, sizeof(dir), "%s", GetDataPath(TextFormat("systems/%s/config", id)));
            EnsureDirectoryTree(dir);
            snprintf(to, sizeof(to), "%s", GetDataPath(TextFormat("systems/%s/config/%s.txt", id, kinds[k])));
            if (FileExists(to)) { remove(old); continue; }
            if (rename(old, to) != 0)
                fprintf(stderr, "NSO: could not move %s to %s\n", old, to);
        }
    }
}

/* The ROM trees used to live in roms/<FOLDER>; they now live in the system's own folder
 * (systems/<id>/roms). At startup the tree of each system the catalog still knows moves
 * there; the folders of systems it no longer knows keep their place in roms/. */
static void Roms_MovePerSystem(void)
{
    static const struct { const char *id, *old; } pairs[] = {
        { "nes", "NES" }, { "snes", "SNES" }, { "n64", "N64" }, { "gamecube", "GameCube" },
    };
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) {
        char old[2112], to[2112], parent[2112];
        snprintf(old, sizeof(old), "%s", GetDataPath(TextFormat("roms/%s", pairs[i].old)));
        if (!DirectoryExists(old)) continue;
        snprintf(parent, sizeof(parent), "%s", GetDataPath(TextFormat("systems/%s", pairs[i].id)));
        EnsureDirectoryTree(parent);
        snprintf(to, sizeof(to), "%s", GetDataPath(TextFormat("systems/%s/roms", pairs[i].id)));
        if (DirectoryExists(to)) continue;   /* already migrated */
        if (rename(old, to) != 0)
            fprintf(stderr, "NSO: could not move %s to %s\n", old, to);
    }
}

/* ---- the config layout (lang.h Cfg_SetLayout): a key's owner file and the catalog's
 * config files. "<sys>.game.<slug>.*" and "crteffect.<sys>.<slug>" belong to the game's
 * folder; "<sys>.*" to systems/<sys>/config/; everything else (ctrl.*, language, keys of
 * gone systems) stays in the global config/nso.cfg. ---- */
static bool Cfg_GameOwner(const char *sys, const char *slug, char *out, size_t n)
{
    for (int s = 0; s < systemCount; s++) {
        if (strcmp(systems[s].platform->id, sys) != 0) continue;
        for (int i = 0; i < *systems[s].gameCount; i++) {
            const GameEntry *g = &systems[s].games[i];
            char gs[128], rel[2112];
            int w;
            if (!g->dir || !g->dir[0]) continue;
            GameSlug(g, gs, sizeof(gs));
            if (strcmp(gs, slug) != 0) continue;
            snprintf(rel, sizeof(rel), "%s/config/nso.cfg", g->dir);
            w = snprintf(out, n, "%s", GetDataPath(rel));
            return w > 0 && (size_t)w < n;
        }
    }
    return false;
}

static const char *Cfg_LayoutOwner(const char *key, char *out, size_t n)
{
    const char *rest, *d1, *d2;
    char sys[32], slug[128];
    size_t sl;
    int w;
    if (strncmp(key, "crteffect.", 10) == 0) {
        /* crteffect.<sys>.<slug>: the game's on / off switch; the slug is the rest */
        rest = key + 10;
        d1 = strchr(rest, '.');
        if (!d1) return NULL;
        sl = (size_t)(d1 - rest);
        if (sl == 0 || sl >= sizeof sys) return NULL;
        memcpy(sys, rest, sl);
        sys[sl] = '\0';
        rest = d1 + 1;
        sl = strlen(rest);
    } else {
        const char *dot = strchr(key, '.');
        if (!dot || dot == key) return NULL;
        sl = (size_t)(dot - key);
        if (sl >= sizeof sys) return NULL;
        memcpy(sys, key, sl);
        sys[sl] = '\0';
        rest = dot + 1;
        if (strncmp(rest, "game.", 5) != 0) {
            for (int s = 0; s < systemCount; s++)
                if (strcmp(systems[s].platform->id, sys) == 0) {
                    char rel[2112];
                    snprintf(rel, sizeof(rel), "systems/%s/config/nso.cfg", sys);
                    w = snprintf(out, n, "%s", GetDataPath(rel));
                    return (w > 0 && (size_t)w < n) ? out : NULL;
                }
            return NULL;
        }
        rest += 5;
        d2 = strchr(rest, '.');
        if (!d2) return NULL;
        sl = (size_t)(d2 - rest);
    }
    if (sl == 0 || sl >= sizeof slug) return NULL;
    memcpy(slug, rest, sl);
    slug[sl] = '\0';
    return Cfg_GameOwner(sys, slug, out, n) ? out : NULL;
}

static void Cfg_LayoutFiles(Cfg_FileEach each, void *u)
{
    for (int s = 0; s < systemCount; s++) {
        char path[2112];
        snprintf(path, sizeof(path), "systems/%s/config/nso.cfg", systems[s].platform->id);
        each(GetDataPath(path), u);
        for (int i = 0; i < *systems[s].gameCount; i++) {
            const GameEntry *g = &systems[s].games[i];
            if (!g->dir || !g->dir[0]) continue;
            snprintf(path, sizeof(path), "%s/config/nso.cfg", g->dir);
            each(GetDataPath(path), u);
        }
    }
}

/* The global config used to live in config/nso.cfg; it now lives at the NSO root (nso.cfg).
 * Move an existing one once, and remove the now-empty config folder. */
static void NsoConfig_ToRoot(void)
{
    char old[2112], to[2112];
    snprintf(old, sizeof(old), "%s/config/nso.cfg", GetBaseDirectory());
    snprintf(to, sizeof(to), "%s/nso.cfg", GetBaseDirectory());
    if (FileExists(old) && !FileExists(to)) {
        if (rename(old, to) != 0) fprintf(stderr, "NSO: could not move %s to %s\n", old, to);
    }
    rmdir(GetDataPath("config"));   /* empty now; rmdir fails harmlessly if not */
}

/* The config used to be one file, config/nso.cfg; its keys now live per system and per
 * game (Cfg_SetLayout). Split the old file once: every line goes to its owner. */
static void NsoSplitConfig(void)
{
    char cfg[2112];
    Lang_ConfigPath(cfg, sizeof(cfg));
    char *text = Cfg_ReadRaw(cfg);
    if (!text || !text[0]) { free(text); return; }   /* fresh install: nothing to split */
    Cfg_SplitWrite(text);
    free(text);
}

/* Installed = the game's binary exists (built / downloaded). */
static bool GameBinaryPresent(const GameEntry *game) {
    char path[2304];
    if (!game) return false;
    if (!game->dir || !game->dir[0] || !game->binary || !game->binary[0]) return false;
    snprintf(path, sizeof(path), "%s/%s/%s", GetBaseDirectory(), game->dir, game->binary);
    return FileExists(path);
}


/* Borrow / Completionist modes (modes.h, included later with the UI). */
static bool Modes_Allows(int sys, const GameEntry *g);
typedef enum { MODES_OPEN = 0, MODES_BLOCK_BORROW, MODES_BLOCK_LENT, MODES_BLOCK_LOCKED } ModesBlock;
static ModesBlock Modes_BlockOf(int sys, const GameEntry *g);
static const char *Modes_BlockText(ModesBlock b);

/* Grid tint: games that cannot launch yet are dimmed. */
static Color GameTint(int gameIdx) {
    /* Launchability costs several stat() calls; the grid asks for every
     * visible game each frame, so keep the answer for a second. */
    static const char *tTitle[MAX_GAMES];
    static double tAt[MAX_GAMES];
    static bool tVal[MAX_GAMES];
    const GameEntry *g = &ActiveGames()[gameIdx];
    bool launchable;
    if (gameIdx >= 0 && gameIdx < MAX_GAMES) {
        double now = GetTime();
        if (tAt[gameIdx] <= 0.0 || tTitle[gameIdx] != g->title
            || now - tAt[gameIdx] >= 1.0 || now < tAt[gameIdx]) {
            tVal[gameIdx] = GameIsLaunchable(g);
            tTitle[gameIdx] = g->title;
            tAt[gameIdx] = now > 0.0 ? now : 0.001;
        }
        launchable = tVal[gameIdx];
    } else {
        launchable = GameIsLaunchable(g);
    }
    if (launchable && !Modes_Allows(currentSystem, g)) launchable = false;   /* Borrow / Completionist modes */
    return launchable ? WHITE : (Color){ 110, 110, 110, 255 };
}

#include "boxart.h"


/* The system-card art: each PNG decodes on its own thread (CPU only), the textures upload here (GL). */
typedef struct { char path[2112]; Image img; } CardArt;

static void *CardArt_Decode(void *arg)
{
    CardArt *a = arg;
    a->img = LoadImage(a->path);
    return NULL;
}

static void PlatformArts_Load(void)
{
    CardArt art[MAX_SYSTEMS] = {};
    pthread_t th[MAX_SYSTEMS];
    bool threaded[MAX_SYSTEMS] = {}, wanted[MAX_SYSTEMS] = {};
    for (int i = 0; i < systemCount; i++) {
        const PlatformEntry *p = systems[i].platform;
        Nso_PlatformInit(systems[i].platform);
        if (!p || !p->imagePath || p->texture.id) continue;
        snprintf(art[i].path, sizeof(art[i].path), "%s", GetDataPath(p->imagePath));
        if (!FileExists(art[i].path)) continue;   /* art is not shipped: no file, the name is drawn */
        wanted[i] = true;
        threaded[i] = pthread_create(&th[i], NULL, CardArt_Decode, &art[i]) == 0;
        if (!threaded[i]) CardArt_Decode(&art[i]);
    }
    for (int i = 0; i < systemCount; i++) {
        if (threaded[i]) pthread_join(th[i], NULL);
        if (wanted[i]) Nso_PlatformUpload(systems[i].platform, art[i].img);
    }
}

/* Boot: only what the systems menu draws. A system's games (wiki covers, ROM versions, order, sort) wait
 * for System_Prepare, the first time the system is opened. */
static void InitSystems(void) {
    PlatformArts_Load();
}

static void UnloadSystems(void) {
    for (int i = 0; i < systemCount; i++) {
        Nso_PlatformUnload(systems[i].platform);
    }
}

typedef enum State {
    LAUNCHING,
    SPLASH,     /* full-screen system art fading in before the game grid */
    SYSTEMS,
    MOSAIC,
    EMBED,      /* in-process game drawn in this window (embed.h) */
} State;

static State currentState = SYSTEMS;

static int Modes_MenuColors(void);   /* Settings > Menu colors (modes.h) */
#include "theme.h"

/* Loads the module library of each discovered system (systems/<id>/lib<id>core.so) and keeps the
 * data descriptor it exports (src/sysmod.h). A system without one contributes nothing. */
static void SysMod_LoadAll(void) {
    for (int i = 0; i < systemCount && sysModCount < SYSMOD_MAX; i++) {
        const char *id = systems[i].platform ? systems[i].platform->id : NULL;
        if (!id || !id[0] || SysMod_Find(id)) continue;   /* loaded already */
        char path[2304];
        snprintf(path, sizeof path, "%s/systems/%s/lib%score.so", GetBaseDirectory(), id, id);
        void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!h) continue;
        nsomod_system_fn get = (nsomod_system_fn)dlsym(h, NSOMOD_SYSTEM_ENTRY);
        const NsomodSystemDesc *d = get ? get() : NULL;
        if (!d || d->version != NSOMOD_SYSTEM_VERSION) { dlclose(h); continue; }
        sysModHandles[sysModCount] = h;
        nsomod_controller_fn controller = (nsomod_controller_fn)dlsym(h, NSOMOD_CONTROLLER_ENTRY);
        sysModControllers[sysModCount] = controller ? controller() : NULL;
        sysMods[sysModCount++] = d;
    }
    Theme_LoadDefs();
}

/* Menu sounds go through the per-system controller theme (theme.h) when it has a sound for them. */
static void Theme_SfxPlay(SfxId id) {
    ThemeSfx s;
    switch (id) {
        case SFX_NAVIGATE: case SFX_SIDE_MOVE: case SFX_MENU_TICK: s = THEME_MOVE; break;
        case SFX_CLICK: case SFX_SIDE_ACCEPT: case SFX_MENU_ENTER: case SFX_SIDE_ENTER: s = THEME_SELECT; break;
        case SFX_SIDE_BACK: case SFX_SIDE_LEAVE: s = THEME_BACK; break;
        case SFX_GAME_OPEN: s = THEME_START; break;
        case SFX_EDGE: s = THEME_EDGE; break;
        default: Sfx_Play(id); return;
    }
    if (!Theme_Play(s)) Sfx_Play(id);
}
#define Sfx_Play Theme_SfxPlay

/* GameIdx, launchingGameIdx, isLaunching, viewportY: declared with the cover loader. */

/* Y Move (hold): selected game follows the arrows; saved on release. */
static bool gridLifted = false;
static bool gridLiftMoved = false;
static int gridLiftFrom = 0;   /* index the lifted game had on entering move mode (B restores) */
/* Move-mode look (0..1): dark gaps, smaller covers, slot markers, rail dimmed.
 * Same linear picom-default fade as the Details card. */
static float liftT = 0.0f;
static const Color MOVE_BG = { 64, 66, 66, 255 };     /* video's gap grey */
static const float MOVE_OTHERS_SCALE = 0.80f;        /* other covers in move mode */
/* Video timings (60 fps frames 000319..000390): the rail slides out/in over
 * ~8.5 frames with a symmetric ease; the lifted cover glides to its new slot
 * over ~9 frames, ease-in-out. */
static const float MOVE_RAIL_SLIDE_SEC = 0.14f;
static const float MOVE_GLIDE_SEC = 0.15f;
static float railSlideT = 0.0f;   /* 0 = rail in place, 1 = slid off to the left */

/* Keyboard Y, gamepad Y, and C-Down on the games grid: hold this long
 * (same 0.9 s convention as PADUI_HOLD_SEC / EMBED_CRT_HOLD_SEC) to open
 * the sort panel; a shorter tap starts Move. */
#define SORT_HOLD_SEC 0.9f
#define SORT_Y_HINT_CP 0x1F168  /* 🅨 in the mosaic action bar */
static bool sortYHeld = false;
static bool sortYConsumed = false;
static double sortYT0 = 0.0;
static bool padCDownHeld = false;    /* right-stick / C-Down held past the deadzone */

static float SortHold_Progress(bool held, double t0) {
    if (!held) return 0.0f;
    float p = (float)((GetTime() - t0) / (double)SORT_HOLD_SEC);
    if (p < 0.0f) return 0.0f;
    if (p > 1.0f) return 1.0f;
    return p;
}

static float SortY_Progress(void) { return SortHold_Progress(sortYHeld, sortYT0); }

/* X Details card: fades in over the frosted grid (detailsT 0..1). */
static bool detailsOpen = false;
static float detailsT = 0.0f;

/* Hide from the info menu: flip the cover out, then close the grid gap. */
typedef enum {
    HIDEFLIP_NONE = 0,
    HIDEFLIP_WAIT_DETAILS,   /* Details fading out; cover still in the list */
    HIDEFLIP_FLIP,           /* horizontal scale 1→0 about the vertical centre */
    HIDEFLIP_CLOSE           /* remaining tiles slide into the hole */
} HideFlipPhase;
static HideFlipPhase hideFlipPhase = HIDEFLIP_NONE;
static float hideFlipT = 0.0f;
static int hideFlipIdx = -1;    /* index of the leaving cover while it is still listed */
static int hideFlipKeep = 0;    /* slot the cursor lands on after the list is rebuilt */
static bool hideFlipApplied = false;
static Rectangle hideFrom[MAX_GAMES], hideTo[MAX_GAMES];
static int hideCloseN = 0;
static float hideFromViewY = 0.0f, hideToViewY = 0.0f;
/* S Status card: same fade (statusT 0..1), see statuspanel.h. */
static bool statusOpen = false;
static float statusT = 0.0f;

/* viewportY / isLaunching / launchingGameIdx: declared with the cover loader. */

static NsoProc gamePid;
static bool waitingForGame = false;
static bool externalRestartOnExit = false;
#ifndef _WIN32
static volatile sig_atomic_t externalMenuSignal = 0;
#include "instance.h"
static volatile sig_atomic_t nsoQuitSignal = 0;   /* SIGTERM / SIGHUP / SIGINT: leave the main loop */
static void NsoQuitSignal(int signalNumber) { (void)signalNumber; nsoQuitSignal = 1; }

static void NsoExternalMenuSignal(int signalNumber) {
    (void)signalNumber;
    externalMenuSignal = 1;
}
static volatile sig_atomic_t externalHomeSignal = 0;
static void NsoExternalHomeSignal(int signalNumber) {
    (void)signalNumber;
    externalHomeSignal = 1;
}
#endif

/* The in-system sidebar (sidebar_ui.h): rail / open state and the Settings focus. */
static struct {
    bool open;
    float width, targetWidth;
    bool expandPending;   /* waiting for the selected tile to shrink before expanding the menu */
    bool closing;
    int item;             /* SidebarItem, starts at SB_ITEM_SINGLE (0) */
    bool panelFocus;      /* Settings: focus in the right panel */
    int setRow;
} sidebar;

typedef enum {
    SB_WIDTH_IDLE = 0,
    SB_WIDTH_TO_PEAK,  /* past full open width */
    SB_WIDTH_TO_REST,  /* settle to full open */
    SB_WIDTH_TO_RAIL,  /* after close bounce: direct to rail (no min overshoot) */
} SidebarWidthPhase;

static SidebarWidthPhase sbWidthPhase = SB_WIDTH_IDLE;
static float sbWidthRest = 0.0f;  /* full open width during bounce */
static float sbWidthT = 0.0f;     /* seconds into the open / close curve */
static float sbWidthFrom = 0.0f;  /* width the open curve starts from */


/* Settings-icon spin / highlight morph from sidebar width progress (rail→open maps to 0→1). */
static const float SIDEBAR_HIGHLIGHT_ROUNDNESS = 0.26f;

/* Blur backdrop RTs + optional shader (recreated on resize). */
static RenderTexture2D mosaicRT = {0};
static RenderTexture2D blurRT_A = {0};
static RenderTexture2D blurRT_B = {0};
static Shader blurShader = {0};
static int blurDirLoc = -1;
static int blurRT_W = 0;
static int blurRT_H = 0;
static bool blurShaderOk = false;

static bool SidebarWantsBlur(void) {
    return sidebar.open || sidebar.closing || sbWidthPhase != SB_WIDTH_IDLE
        || sidebar.width > SidebarRailWidth() + 2.0f;
}

static float animScales[MAX_GAMES];


/* Mosaic enter intro: delay → selected grow → info bar available for fade-in */
typedef enum {
    MOSAIC_INTRO_NONE = 0,
    MOSAIC_INTRO_DELAY,
    MOSAIC_INTRO_GROW,
} MosaicIntroPhase;

static MosaicIntroPhase mosaicIntroPhase = MOSAIC_INTRO_NONE;
static float mosaicIntroTimer = 0.0f;
/* Leave-game: fade a full-window black rect over the still-visible game (0.3 s),
 * close or park only once it is fully black, then shrink that rect into the cover. */
#define GAME_FADE_SEC 0.20f    /* black fade in on exit, fade out on enter */
#define GAME_COVER_SEC 0.15f   /* shrink into the cover on exit, grow from it on enter */
typedef enum {
    GAME_EXIT_NONE = 0,
    GAME_EXIT_FADE,    /* black opacity 0→1 over the game / pause menu */
    GAME_EXIT_CLOSE,   /* fully black; unmap/park; wait until gone + covers ready */
    GAME_EXIT_REVEAL,  /* black rectangle shrinks into the cover, grid visible */
} GameExitPhase;
static GameExitPhase gameExitPhase = GAME_EXIT_NONE;
static float gameExitT = 0.0f;
static bool gameExitCloseStarted = false;
static bool gameExitHandoff = false;   /* this frame drew mosaic under full black; drop the X overlay after the swap */
static bool GameExitActive(void) { return gameExitPhase != GAME_EXIT_NONE; }

/* Open a game: the exit animation run in reverse. */
typedef enum {
    GAME_ENTER_NONE = 0,
    GAME_ENTER_GROW,    /* black rectangle grows from the cover to the full window */
    GAME_ENTER_START,   /* fully black; launch/resume behind the veil; wait for the first frame */
    GAME_ENTER_FADE,    /* black opacity 1→0 once the game is showing */
} GameEnterPhase;
static GameEnterPhase gameEnterPhase = GAME_ENTER_NONE;
static float gameEnterT = 0.0f;
static bool gameEnterStarted = false;
static bool gameEnterHadFrame = false;
static bool gameEnterHandoff = false;   /* first game frame presented under full black; fade after the swap */
static bool gameEnterFailed = false;
static bool GameEnterActive(void) { return gameEnterPhase != GAME_ENTER_NONE; }

/* NSO menu > Quit of an external game: its process is still shutting down while the card-return
 * animation plays and after it. No black cover and no second enter intro for that wait. */
static bool externalQuitting = false;

/* One game kept alive behind the grid (End → To Game Selection). Re-opening the
 * same title resumes it; opening another asks to close this one first. */
static struct {
    bool parked;
    bool embedded;           /* in-process module (embed.h) */
    bool external;           /* child with the menu-action protocol */
    int sys, game;
    char title[96];
    NsoProc pid;
    char menuDir[1200];
    unsigned long window;
    bool slots;
} live;
static bool liveParking = false;   /* fade/close will park after the screen is fully black */
static int liveConfirm = 0;        /* 0 off, 1 launch another game, 2 enter another system */
static int liveConfirmSystem = -1;
static int liveConfirmSel = 0;     /* 0 Yes, 1 No */
static int liveConfirmGame = -1;   /* grid index to launch after Yes */
static float liveConfirmT = 0.0f;

static bool Live_Busy(void) { return waitingForGame && !live.parked; }

typedef enum {
    HOME_RET_NONE = 0,
    HOME_RET_SYSTEMS,
    HOME_RET_SIDEBAR,
    HOME_RET_DETAILS,
    HOME_RET_STATUS,
    HOME_RET_SORT,
    HOME_RET_LIFT,
    HOME_RET_GAME,
    HOME_RET_MOSAIC,
} HomeReturn;
/* Home only: fade the system menu over a snapshot of the previous screen
 * (the game, or mosaic/manage). Other transitions are unchanged. */
#define HOME_XFADE_SEC 0.15f
typedef enum { HOME_XFADE_NONE = 0, HOME_XFADE_IN, HOME_XFADE_OUT } HomeXFadePhase;
/* Home trips (home_ui.h): the overlay / grid to restore, the system-menu cross-fade and the work
 * deferred until after a swapped frame. */
static struct {
    HomeReturn returnTo;
    int retSidebarItem, retSetRow;
    bool retPanelFocus, retPad;
    int retSys, retGame;
    float retViewY;
    bool resumePending;
    int enterGame;
    float enterViewY;
    HomeXFadePhase xFade;   /* Home only: fade the system menu over a snapshot of the previous screen */
    float xFadeT;
    Texture2D underlay;
    RenderTexture2D menuRt;
    bool unmapAfterFrame, resumeAfterFrame, applyAfterFrame;
} home = { .returnTo = HOME_RET_NONE, .enterGame = -1, .xFade = HOME_XFADE_NONE };

static void Live_Clear(void)
{
    if (home.returnTo == HOME_RET_GAME) home.returnTo = HOME_RET_NONE;
    live.parked = false;
    live.embedded = false;
    live.external = false;
    live.sys = live.game = -1;
    live.title[0] = '\0';
    live.pid = NsoProcNone();
    live.menuDir[0] = '\0';
    live.window = 0;
    live.slots = false;
    liveParking = false;
}

/* Capture identity while the overlay/module is still up; finish after the card anim. */
static void Live_BeginPark(void)
{
    const GameEntry *g = (launchingGameIdx >= 0 && launchingGameIdx < ActiveGameCount())
        ? &ActiveGames()[launchingGameIdx] : NULL;
    live.sys = currentSystem;
    live.game = launchingGameIdx;
    snprintf(live.title, sizeof(live.title), "%s", g && g->title ? g->title : "?");
    live.embedded = Embed_IsActive() && !Embed_IsExternal();
    live.external = Embed_IsExternal();
    if (live.external) {
        live.window = Embed_ExternalWindow();
        snprintf(live.menuDir, sizeof(live.menuDir), "%s", Embed_StateDir());
        live.pid = gamePid;
        live.slots = g && g->externalSlots;
    } else if (!live.embedded && NsoProcOk(gamePid) && g && !g->embeddedModule) {
        /* Running child with no End menu overlay: still park it as an external. */
        live.external = true;
        live.pid = gamePid;
        live.slots = g->externalSlots;
        live.window = 0;
        if (GameMenuDirectory(live.menuDir, sizeof(live.menuDir), g)) {
            live.window = Embed_MenuWindowId(live.menuDir);
        } else {
            live.menuDir[0] = '\0';
        }
    } else {
        live.window = 0;
        live.menuDir[0] = '\0';
        live.pid = NsoProcNone();
        live.slots = false;
    }
    liveParking = true;
}

static void Live_FinishPark(void)
{
    if (live.embedded) {
        Embed_Park();
    } else if (live.external) {
        /* Child stays paused (SIGSTOP / its own bridge). Drop the overlay only. */
        Embed_Stop();
    } else {
        Embed_Park();
    }
    live.parked = true;
    liveParking = false;
    externalQuitting = false;
    if (live.embedded) waitingForGame = false;
    /* external: waitingForGame stays true so process-exit is still watched */
}

/* Close the parked (or still-running overlay) game for good. */
static void Live_Close(void)
{
    /* NsoSpawnExited writes NsoProcNone() into the pid it reaped, so a later
     * live.pid == gamePid test would miss and leave waitingForGame set: the
     * exit fade handed back to the grid, then Live_Busy painted it black. */
    NsoProc pid = NsoProcOk(live.pid) ? live.pid : gamePid;
    liveConfirm = 0;
    liveConfirmT = 0.0f;
    if (live.external && live.menuDir[0])
        Embed_WriteMenuAction(live.menuDir, "quit", 0);
    if (NsoProcOk(pid)) {
        for (int i = 0; i < 40; i++) {
            if (NsoSpawnExited(&pid, NULL)) break;
            struct timespec ts = { 0, 50 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
        if (NsoProcOk(pid)) {
            NsoSpawnKill(pid);
            for (int i = 0; i < 20; i++) {
                if (NsoSpawnExited(&pid, NULL)) break;
                struct timespec ts = { 0, 50 * 1000 * 1000 };
                nanosleep(&ts, NULL);
            }
        }
        if (NsoProcOk(pid)) {
#if !defined(_WIN32)
            /* The launcher may have gone while a game child lived on. */
            char path[64];
            snprintf(path, sizeof(path), "/proc/%ld/task/%ld/children", (long)pid, (long)pid);
            FILE *f = fopen(path, "r");
            if (f) {
                long child;
                while (fscanf(f, "%ld", &child) == 1) {
                    if (child > 1) {
                        kill(-(pid_t)child, SIGKILL);
                        kill((pid_t)child, SIGKILL);
                    }
                }
                fclose(f);
            }
            kill(pid, SIGKILL);
            for (int i = 0; i < 20; i++) {
                if (NsoSpawnExited(&pid, NULL)) break;
                struct timespec ts = { 0, 10 * 1000 * 1000 };
                nanosleep(&ts, NULL);
            }
#endif
            if (NsoProcOk(pid)) {
#if !defined(_WIN32)
                kill(pid, SIGKILL);
#endif
                NsoSpawnExited(&pid, NULL);
            }
        }
    }
    Embed_Unload();
    gamePid = NsoProcNone();
    waitingForGame = false;
    Live_Clear();
}

/* Tear down a parked game without mapping, resuming, or showing a frame.
 * "quit" is not sent: the menu launcher would SIGCONT the child to end it. */
static void Live_CloseHidden(void)
{
    liveConfirm = 0;
    liveConfirmT = 0.0f;
#if !defined(_WIN32)
    if (live.window) Embed_UnmapWindow(live.window);
    if (live.parked && live.external && NsoProcOk(live.pid)) {
        NsoProc pid = live.pid;
        char path[64];
        snprintf(path, sizeof(path), "/proc/%ld/task/%ld/children", (long)pid, (long)pid);
        FILE *f = fopen(path, "r");
        if (f) {
            long child;
            while (fscanf(f, "%ld", &child) == 1) {
                if (child > 1) {
                    kill(-(pid_t)child, SIGKILL);
                    kill((pid_t)child, SIGKILL);
                }
            }
            fclose(f);
        }
        kill(pid, SIGKILL);
        for (int i = 0; i < 20; i++) {
            if (NsoSpawnExited(&pid, NULL)) break;
            struct timespec ts = { 0, 10 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
        if (live.pid == gamePid || pid == gamePid) {
            gamePid = NsoProcNone();
            waitingForGame = false;
        }
    }
#endif
    Embed_Unload();
    Live_Clear();
}

static bool Live_IsSame(int sys, int game)
{
    return live.parked && live.sys == sys && live.game == game;
}

static bool liveShowAfterFrame;
static void Notify_Show(const char *text, Texture2D img, bool own);

static void Live_Resume(void)
{
    if (!live.parked) return;
    if (live.sys >= 0 && live.sys < systemCount && live.game >= 0 && live.game < *systems[live.sys].gameCount
        && !Modes_Allows(live.sys, &systems[live.sys].games[live.game])) {   /* Borrow / Completionist modes */
        Notify_Show(Modes_BlockText(Modes_BlockOf(live.sys, &systems[live.sys].games[live.game])), (Texture2D){ 0 }, false);
        return;
    }
    if (live.embedded) {
        Embed_Unpark();
        live.parked = false;
        currentState = EMBED;
        return;
    }
    if (live.external && live.menuDir[0]) {
        Embed_WriteMenuAction(live.menuDir, "resume", 0);
        gamePid = live.pid;
        waitingForGame = true;
        live.parked = false;
        currentState = MOSAIC;
        /* Raise the hidden window after one clean host frame (as on Continue). */
        liveShowAfterFrame = true;
        return;
    }
    Live_Clear();
}

static void HomeAnim_Press(void);
static void StartEnterMosaic(void);

static void Live_ConfirmInput(bool gpLeft, bool gpRight, bool gpConfirm, bool gpBack)
{
    if (liveConfirm == 0) return;
    int previous = liveConfirmSel;
    if (IsKeyPressed(KEY_LEFT) || gpLeft) liveConfirmSel = 1;
    else if (IsKeyPressed(KEY_RIGHT) || gpRight) liveConfirmSel = 0;
    if (previous != liveConfirmSel) Sfx_Play(SFX_NAVIGATE);
    if (liveConfirm == 2) {
        if (IsKeyPressed(KEY_B) || IsKeyPressed(KEY_BACKSPACE) || gpBack) {
            liveConfirm = 0;
            liveConfirmT = 0.0f;
            Sfx_Play(SFX_CLICK);
        } else if (IsKeyPressed(KEY_A) || gpConfirm) {
            int target = liveConfirmSystem;
            Sfx_Play(SFX_CLICK);
            liveConfirm = 0;
            liveConfirmT = 0.0f;
            if (liveConfirmSel == 0 && target >= 0 && target < systemCount) {
                Live_Close();
                currentSystem = target;
                HomeAnim_Press();
                StartEnterMosaic();
            }
        }
        return;
    }
    if (IsKeyPressed(KEY_B) || IsKeyPressed(KEY_BACKSPACE) || gpBack) {
        liveConfirm = 0;
        Sfx_Play(SFX_CLICK);
        return;
    }
    if (IsKeyPressed(KEY_A) || gpConfirm) {
        if (liveConfirmSel == 0) {
            /* Yes: play the same opening animation; the parked game is closed
             * behind full black in GameEnter_StartGame, then the new one launches.
             * The opening sound plays there (GameEnter_Begin) instead of the click. */
            int next = liveConfirmGame;
            liveConfirm = 0;
            liveConfirmT = 0.0f;
            if (next >= 0 && next < ActiveGameCount() && GameIsLaunchable(&ActiveGames()[next])
                && !Modes_Allows(currentSystem, &ActiveGames()[next])) {
                Notify_Show(Modes_BlockText(Modes_BlockOf(currentSystem, &ActiveGames()[next])), (Texture2D){ 0 }, false);
                liveConfirm = 0;
            } else if (next >= 0 && next < ActiveGameCount() && GameIsLaunchable(&ActiveGames()[next])) {
                isLaunching = true;
                launchingGameIdx = next;
                GameIdx = next;
                currentState = LAUNCHING;
                GameEnter_Begin();
            } else {
                Sfx_Play(SFX_CLICK);
            }
        } else {
            liveConfirm = 0;
            Sfx_Play(SFX_CLICK);
        }
    }
}

/* The same fade rates as Details (DETAILS_FADE_*), once per frame. */
static void Live_ConfirmStep(void)
{
    float st = GetFrameTime() * 1000.0f / DETAILS_FADE_DELTA_MS;
    if (liveConfirm) liveConfirmT = fminf(1.0f, liveConfirmT + st * DETAILS_FADE_IN_STEP);
    else liveConfirmT = fmaxf(0.0f, liveConfirmT - st * DETAILS_FADE_OUT_STEP);
}

static void DrawUserAvatar(Vector2 c, float radius);
static void Ctl_DrawRing(Rectangle r, float rad, float k, float alpha);

/* Home unloads the game-list covers; hold the running game's cover only
 * while the confirmation is visible. */
static Texture2D liveConfirmArt;
static bool liveConfirmArtSource;

static void DrawMissingCover(Texture2D tex, Rectangle r, Color tint, const GameEntry *g);

static void Live_ConfirmArtUnload(void)
{
    if (!liveConfirmArtSource) return;
    if (liveConfirmArt.id) UnloadTexture(liveConfirmArt);
    liveConfirmArt = (Texture2D){ 0 };
    liveConfirmArtSource = false;
}

static void Live_ConfirmDraw(Font font)
{
    float t = liveConfirmT;
    if (t <= 0.0f || !live.parked || live.sys < 0 || live.sys >= systemCount) return;
    const System *sys = &systems[live.sys];
    const GameEntry *game = (live.game >= 0 && live.game < *sys->gameCount) ? &sys->games[live.game] : NULL;
    if (!game || !game->title || strncmp(game->title, live.title, sizeof(live.title) - 1) != 0) {
        game = NULL;
        for (int i = 0; i < *sys->gameCount; i++) {
            const GameEntry *g = &sys->games[i];
            if (g->title && strncmp(g->title, live.title, sizeof(live.title) - 1) == 0) { game = g; break; }
        }
    }
    float e = t * t * (3.0f - 2.0f * t);
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    float k = fminf((float)sw / 1500.0f, (float)sh / 850.0f);
    float w = 842.0f * k, h = 432.0f * k;
    float x = ((float)sw - w) * 0.5f, y = ((float)sh - h) * 0.5f;
    const Color panel = { 64, 64, 64, 255 };
    const Color divider = { 91, 91, 91, 255 };
    const Color blue = { 137, 190, 239, 255 };

    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.45f * e));
    DrawRectangleRounded((Rectangle){ x, y, w, h }, 24.0f / 432.0f, 16, panel);

    float side = 218.0f * k;
    Rectangle tile = { x + 74.0f * k, y + 59.0f * k, side, side };
    if (!liveConfirmArtSource) {
        liveConfirmArtSource = true;
        if (game && game->boxartPath && game->boxartPath[0])
            liveConfirmArt = Boxart_LoadTexture(GetDataPath(game->boxartPath));
    }
    Rectangle cover = Boxart_DrawFitted(liveConfirmArt, tile, 1);
    if (!liveConfirmArt.id) {
        cover = tile;
        DrawMissingCover(liveConfirmArt, cover, WHITE, game);
    }
    DrawUserAvatar((Vector2){ cover.x + cover.width * 0.5f, cover.y + cover.height - 7.0f * k }, 35.0f * k);

    char message[256];
    const char *name = game && game->title ? game->title : live.title;
    snprintf(message, sizeof(message), T(S_LIVE_CLOSE), name);
    float fs = 38.0f * k, textX = x + 347.0f * k;
    float maxW = x + w - 35.0f * k - textX;
    char *second = NULL;
    if (MeasureTextEx(font, message, fs, 0.0f).x > maxW) {
        char *best = NULL;
        float bestWidth = 1.0e30f;
        for (char *p = message; *p; p++) {
            if (*p != ' ') continue;
            *p = 0;
            float lw = fmaxf(MeasureTextEx(font, message, fs, 0.0f).x,
                             MeasureTextEx(font, p + 1, fs, 0.0f).x);
            *p = ' ';
            if (lw < bestWidth) { bestWidth = lw; best = p; }
        }
        if (best) { *best = 0; second = best + 1; }
    }
    float width = MeasureTextEx(font, message, fs, 0.0f).x;
    if (second) width = fmaxf(width, MeasureTextEx(font, second, fs, 0.0f).x);
    if (width > maxW) fs *= maxW / width;
    float scale = fs / (float)font.baseSize;
    GlyphInfo titleGlyph = GetGlyphInfo(font, 'C');
    Rectangle titleAtlas = GetGlyphAtlasRec(font, 'C');
    float lineH = 46.0f * k;
    float titleY = y + 171.0f * k - (second ? lineH * 0.5f : 0.0f)
                   - ((float)titleGlyph.offsetY + fabsf(titleAtlas.height) * 0.5f) * scale;
    Color ink = { 225, 225, 225, 255 };
    DrawTextEx(font, message, (Vector2){ textX, titleY }, fs, 0.0f, ink);
    if (second)
        DrawTextEx(font, second, (Vector2){ textX, titleY + lineH }, fs, 0.0f, ink);

    float bottom = y + 342.0f * k, buttonH = y + h - bottom;
    Rectangle focus = { x + (liveConfirmSel == 1 ? 0.0f : w * 0.5f - 4.0f * k),
                        bottom - 3.0f * k, w * 0.5f + 4.0f * k, buttonH + 3.0f * k };
    DrawRectangleRounded(focus, 0.13f, 12, (Color){ 77, 78, 80, 255 });
    DrawRectangleRec((Rectangle){ x, bottom, w, fmaxf(1.0f, 1.3f * k) }, divider);
    DrawRectangleRec((Rectangle){ x + w * 0.5f, bottom, fmaxf(1.0f, 1.3f * k), buttonH }, divider);

    const char *labels[2] = { T(S_PWR_CANCEL), T(S_LIVE_YES) };
    GlyphInfo glyph = GetGlyphInfo(font, 'C');
    Rectangle atlas = GetGlyphAtlasRec(font, 'C');
    float bfs = 40.0f * k;
    for (int i = 0; i < 2; i++) {
        Vector2 m = MeasureTextEx(font, labels[i], bfs, 0.0f);
        float cy = bottom + buttonH * 0.5f;
        float ty = cy - ((float)glyph.offsetY + fabsf(atlas.height) * 0.5f) * bfs / (float)font.baseSize;
        DrawTextEx(font, labels[i], (Vector2){ x + w * (0.25f + 0.5f * (float)i) - m.x * 0.5f, ty },
                   bfs, 0.0f, blue);
    }
    float gap = 4.0f * k;
    for (int i = 3; i >= 1; i--) {
        float g = (float)i * 2.0f * k;
        DrawRectangleRoundedLinesEx((Rectangle){ focus.x - g, focus.y - g, focus.width + 2*g, focus.height + 2*g },
                                    0.16f, 12, 2.0f * k, Fade(blue, 0.08f));
    }
    Ctl_DrawRing((Rectangle){ focus.x + gap, focus.y + gap, focus.width - 2*gap, focus.height - 2*gap },
                 3.0f * k, 0.8f * k, 1.0f);
}

/* Leave mosaic → systems: reverse of enter (info out → shrink → slide; no delay). */
typedef enum {
    MOSAIC_EXIT_NONE = 0,
    MOSAIC_EXIT_INFO,
    MOSAIC_EXIT_SHRINK,
} MosaicExitPhase;

static MosaicExitPhase mosaicExitPhase = MOSAIC_EXIT_NONE;

/* ---- Info bars: one at a time (close fully, then open next) ---- */
typedef enum {
    INFO_BAR_NONE = 0,
    INFO_BAR_MOSAIC,
    INFO_BAR_SIDEBAR,
    INFO_BAR_STATUS,
    /* future: INFO_BAR_ORG, INFO_BAR_DETAILS, ... */
    INFO_BAR_COUNT
} InfoBarId;

static float infoBarOpacity[INFO_BAR_COUNT];
static InfoBarId infoBarActive = INFO_BAR_NONE;
static InfoBarId infoBarWanted = INFO_BAR_NONE;

/* C-up / C-down / C-left this frame (right stick edges on any pad), set in the main loop. */
static bool padCUp, padCDown, padCLeft;

static void StepInfoOpacity(float *cur, float target, float dt) {
    if (INFO_BAR_FADE_SEC <= 0.0f) {
        *cur = target;
        return;
    }
    float step = dt / INFO_BAR_FADE_SEC;
    if (*cur < target) {
        *cur += step;
        if (*cur > target) *cur = target;
    } else if (*cur > target) {
        *cur -= step;
        if (*cur < target) *cur = target;
    }
}

static void InfoBar_Request(InfoBarId id) {
    if (id < INFO_BAR_NONE || id >= INFO_BAR_COUNT) {
        id = INFO_BAR_NONE;
    }
    infoBarWanted = id;
}

static void InfoBar_Reset(void) {
    infoBarActive = INFO_BAR_NONE;
    infoBarWanted = INFO_BAR_NONE;
    for (int i = 0; i < INFO_BAR_COUNT; i++) {
        infoBarOpacity[i] = 0.0f;
    }
}

static bool InfoBar_IsHidden(void) {
    if (infoBarWanted != INFO_BAR_NONE || infoBarActive != INFO_BAR_NONE) {
        return false;
    }
    for (int i = 1; i < INFO_BAR_COUNT; i++) {
        if (infoBarOpacity[i] > 0.001f) {
            return false;
        }
    }
    return true;
}

static void InfoBar_Update(float dt) {
    /* Advance queue: only open after previous is fully closed. */
    if (infoBarActive != INFO_BAR_NONE && infoBarWanted != infoBarActive) {
        if (infoBarOpacity[infoBarActive] <= 0.001f) {
            infoBarOpacity[infoBarActive] = 0.0f;
            infoBarActive = infoBarWanted;
        }
    } else if (infoBarActive == INFO_BAR_NONE && infoBarWanted != INFO_BAR_NONE) {
        infoBarActive = infoBarWanted;
    }

    for (int i = 1; i < INFO_BAR_COUNT; i++) {
        float target = 0.0f;
        if ((InfoBarId)i == infoBarActive && infoBarWanted == infoBarActive) {
            target = 1.0f;
        }
        StepInfoOpacity(&infoBarOpacity[i], target, dt);
    }
}

static const char *InfoBar_Text(InfoBarId id) {
    switch (id) {
        case INFO_BAR_MOSAIC:  return T(gridLifted ? S_MOVE_INFO : S_MOSAIC_INFO);
        case INFO_BAR_SIDEBAR:
            if (PadUi_BarText()) return PadUi_BarText();
            return T(S_SIDEBAR_INFO);
        case INFO_BAR_STATUS:  return Status_LegendText();
        default: return NULL;
    }
}

/* Constant scale velocity (units/sec); grow 1→1.18 ≈ 0.05s (2× the original 0.10s). No exponential lerp. */
static const float MOSAIC_SCALE_VEL = 3.6f;
/* Outline sits outside the image (draw at -1); keep cursor flush with content edge. */
static const float MOSAIC_CURSOR_PAD = 1.0f;

static bool UpdateAnimScaleToward(float *scale, float target, float dt) {
    float diff = target - *scale;
    float step = MOSAIC_SCALE_VEL * dt;
    if (fabsf(diff) <= step) {
        *scale = target;
        return true;
    }
    *scale += (diff > 0.0f) ? step : -step;
    return false;
}

/*
 * growSelected: true → selected → MOSAIC_SELECT_SCALE; false → all → 1.0.
 * Returns true when the selected tile has reached its target.
 */
static bool UpdateMosaicItemScales(int gameCount, float dt, bool growSelected) {
    bool selectedDone = (gameCount <= 0);
    GridLayout laid = GetGridLayout();
    for (int i = 0; i < gameCount; i++) {
        float target = 1.0f;
        if (i == GameIdx && growSelected) {
            if (gridLifted) {
                target = MOSAIC_LIFT_SCALE;
            } else if (i < MAX_GAMES && laid.selectScale[i] > 0.0f) {
                target = laid.selectScale[i];
            } else {
                target = MOSAIC_SELECT_SCALE;
            }
        }
        bool done = UpdateAnimScaleToward(&animScales[i], target, dt);
        if (i == GameIdx) {
            selectedDone = done;
        }
    }
    return selectedDone;
}

/* ---- transitions ---- */
static float introOpacity = 1.0f;
#define INTRO_FRAMES (FPS / 2)   /* the app-open black fade: half a second */
static int introFrames = 0;

/* System splash: reuses the app-open fade (introFrames/introOpacity, half
 * a second), then holds the full-bright art before sliding to the grid. */
/* The splash is the loading screen: covers decode on a worker thread and
 * upload on the main thread (CoverLoader_*). It slides away once
 * loading is done AND the fade finished, after a short minimum hold. */
static float splashTimer = 0.0f;   /* time since the image was 100% shown; it slides after ENTER_MIN_SHOW_SEC */
/* Enter-a-system transition (enteranim.h): seconds since A on the system tile, the
 * wordmark glyph (Nerd Font U+E22A, the Nintendo logo) and the "PC Ports" text. */
static float enterT = 0.0f;
static Font enterLogoFont, enterTextFont;
static bool enterLogoOk = false, enterTextOk = false;
#define ENTER_LOGO_CP 0xE22A
/* Per-system "select jingle": plays once the system's full-screen image is completely shown
 * (the gray transition finished, no overlay), after the click of the A press. Nintendo 64
 * uses the coin, SNES and NES have their own; -1 = none. */
static int SystemSelectJingle(const PlatformEntry *p)
{
    (void)p;
    return -1;
}
static bool enterJinglePending = false;
static int splashJingle = -1;   /* the select jingle started for this entry, -1 if none */


/* The slide between the systems menu and a system's games (transitions.h). */
static struct {
    bool sliding;
    float offset;
    int direction;        /* -1 enter mosaic, +1 back to systems */
    /* Leaving a system's menu (direction > 0): seconds into the gray fade-through (enteranim.h)
     * and whether the main menu has already replaced the games grid behind the layer. */
    float leaveT;
    bool leaveSwitched;
    /* Fade-in clock of the leave-to-main-menu veil; -1 while fading out or holding
     * black until the system-card textures are loaded. */
    float leaveFadeInT;
} trans = { .leaveFadeInT = -1.0f };
/* Fade-to-black of that leave, in the spirit of SIDEBAR_WIDTH_LERP 0.44f
 * (snappy settle). Fade-in keeps ENTER_FADE_SEC. */
static const float LEAVE_FADE_OUT_SEC = 0.12f;


#include "menuring.h"

/* Draw the systems menu shifted by offsetX (used by the mosaic slide). The cards and the
 * selection ring are laid out by SystemRow below. */
static Font slotFont;   /* menu font, defined (and set in main) below */
/* Nerd Font (Symbols Only): N64 C-Up / C-Down, and the status-legend Y. */
#define HINT_NERD_CUP   0xF0062  /* md-arrow_up_drop_circle */
#define HINT_NERD_CDOWN 0xF004A  /* md-arrow_down_drop_circle */
/* Official Nerd Fonts 3.5.1 glyphnames.json:
 * nf-md-alpha_y_circle = U+F0C34, nf-md-alpha_x_circle = U+F0C31
 * (not outline variants U+F0C35 / U+F0C32). */
#define HINT_NERD_Y_CIRCLE 0xF0C34
#define HINT_NERD_X_CIRCLE 0xF0C31
static Font hintNerdFont;
static bool hintNerdLoaded;
static bool rewindN64;    /* the in-process game's rewind screen is an N64 one (rewind.h Rewind_SetN64) */
static float rewindJsT;   /* when to look for js devices again (the Star button) */
static Font rwStarGlyphFont;   /* nf-fa-star for the N64 rewind captions */
/* The rewind screen's Left (dir -1) / Right (dir 1): the pad's D-pad or its left stick pushed past half way. */
static bool RewindPadDir(bool pad, int dir)
{
    if (!pad) return false;
    if (IsGamepadButtonDown(nsoNavPad, dir < 0 ? GAMEPAD_BUTTON_LEFT_FACE_LEFT : GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) return true;
    float x = GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_X);
    return dir < 0 ? x < -0.5f : x > 0.5f;
}
static Font hintLetterFont;   /* X/Y at display size, drawn 1:1 like 🅐/🅑 */
static bool hintYNerdLoaded;
static bool hintXNerdLoaded;
static bool hintCNerdLoaded;   /* N64 C-Up / C-Down in hintLetterFont: drawn like X/Y, at 🅐's size */
#define FAV_HEART   0xF004  /* nf-fa-heart */
#define FAV_HEART_O 0xF08A  /* nf-fa-heart_o */
#define HIDE_BLOCK  0xF00AD /* nf-md-block_helper */
static Font favNerdFont;
static bool favNerdLoaded;
static bool hideNerdLoaded;
/* The sidebar Settings gear: nf-cod-gear (Nerd Fonts 3.5.1 glyphnames.json), drawn
 * rotated like the drawn gear; sbGearUtf8 holds its 3-byte UTF-8 (filled at load). */
#define SB_NERD_GEAR 0xEAF8 /* nf-cod-gear */
static Font sbGearNerdFont;
static bool sbGearNerdLoaded;
static char sbGearUtf8[4];


/* Switch 2 home carousel (1920x1080), tile size, gap and row y measured from a 4K capture and halved.
 * Like the Switch 2 row, the tiles start at the left (SYS_ROW_LEFT), not centred, and empty slots fill
 * the rest of the row. The cursor moves freely over the visible tiles; the row only pans (ease-out)
 * when the focused tile would come closer than the edge margin to either side of the screen. */
typedef struct { float x0, y, card, gap; } SystemRowLayout;

static const float SYS_TILE           = 386.0f;
static const float SYS_TILE_GAP       =  20.0f;
static const float SYS_TILE_Y         = 300.0f;
static const float SYS_ROW_LEFT       = 164.0f;   /* tile 0's left edge at rest */
static const float SYS_ROW_EDGE_L     = 112.0f;   /* the focused tile stays this far from the left edge... */
static const float SYS_ROW_EDGE_R     = 112.0f;   /* ...and from the right edge (the row pans to keep it) */
static const float SYS_ROW_SCROLL_SEC = 0.18f;    /* edge pan, ease-out */

static float sysScrollX    = 0.0f;   /* 1920-space x of tile 0 */
static float sysScrollFrom = 0.0f;
static float sysScrollTo   = 0.0f;
static float sysScrollT    = 1.0f;
static bool  sysScrollInited;


static float SystemRowScrollTarget(void)
{
    float pitch = SYS_TILE + SYS_TILE_GAP;
    float s = sysScrollInited ? sysScrollTo : SYS_ROW_LEFT;
    float x = s + (float)currentSystem * pitch;
    if (x < SYS_ROW_EDGE_L) s = SYS_ROW_EDGE_L - (float)currentSystem * pitch;
    if (x + SYS_TILE > 1920.0f - SYS_ROW_EDGE_R) s = 1920.0f - SYS_ROW_EDGE_R - SYS_TILE - (float)currentSystem * pitch;
    if (s > SYS_ROW_LEFT) s = SYS_ROW_LEFT;   /* never past the resting start */
    return s;
}

static float HomeEaseOut(float u)
{
    float t;
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    t = 1.0f - u;
    return 1.0f - t * t * t;
}

static void SystemRow_Update(float dt)
{
    float target;
    if (!sysScrollInited) {
        sysScrollX = sysScrollFrom = sysScrollTo = SystemRowScrollTarget();
        sysScrollT = 1.0f;
        sysScrollInited = true;
        return;
    }
    target = SystemRowScrollTarget();
    if (fabsf(target - sysScrollTo) > 0.5f) {   /* retarget from where the row is now */
        sysScrollFrom = sysScrollX;
        sysScrollTo = target;
        sysScrollT = 0.0f;
    }
    if (sysScrollT < 1.0f) {
        sysScrollT += dt / SYS_ROW_SCROLL_SEC;
        if (sysScrollT >= 1.0f) {
            sysScrollT = 1.0f;
            sysScrollX = sysScrollTo;
        } else {
            sysScrollX = sysScrollFrom + (sysScrollTo - sysScrollFrom) * HomeEaseOut(sysScrollT);
        }
    }
}

static SystemRowLayout SystemRow(float sw, float sh) {
    float k = StatusHudK(sw, sh);
    float ox = (sw - 1920.0f * k) * 0.5f;
    float oy = (sh - 1080.0f * k) * 0.5f;
    if (!sysScrollInited) {
        sysScrollX = sysScrollFrom = sysScrollTo = SystemRowScrollTarget();
        sysScrollT = 1.0f;
        sysScrollInited = true;
    }
    return (SystemRowLayout){
        ox + sysScrollX * k,
        oy + SYS_TILE_Y * k,
        SYS_TILE * k,
        SYS_TILE_GAP * k
    };
}

/* Geometry of system tile i in DrawSystemMenu (offsetX 0), with its focus lift / press dip. */
static Rectangle SystemTileRect(int i, float *radius) {
    SystemRowLayout L = SystemRow((float)GetScreenWidth(), (float)GetScreenHeight());
    float s = SystemTileScale(i), c = L.card * s;
    float x = L.x0 + (float)i * (L.card + L.gap) - (c - L.card) * 0.5f;
    if (i == currentSystem) x += SysNudgeX() * L.card / SYS_TILE;
    if (radius) *radius = c * MENU_CARD_ROUNDNESS * 0.5f;
    return (Rectangle){ x, L.y - (c - L.card) * 0.5f, c, c };
}

/* Switch-home HUD on the system carousel only. Layout is 1:1 at 1920x1080
 * (measured from a 4K capture of the reference, then divided by 2). */
#define STATUS_NERD_WIFI      0xF05A9  /* md-wifi */
#define STATUS_NERD_WIFI_OFF  0xF05AA  /* md-wifi-off */
#define STATUS_NERD_WIFI_DISC 0xF092F  /* md-wifi-strength-outline */
#define STATUS_NERD_BAT_FULL  0xF240   /* fa-battery-full */
#define STATUS_NERD_BAT_75    0xF241
#define STATUS_NERD_BAT_50    0xF242
#define STATUS_NERD_BAT_25    0xF243
#define STATUS_NERD_BAT_0     0xF244
#define STATUS_NERD_BOLT      0xF0E7   /* fa-bolt, shown when charging */
#define STATUS_NERD_CIRCLE_PLUS 0xF055 /* nf-fa-circle_plus */
#define STATUS_A_GLYPH        0x1F150  /* 🅐, same glyph as the games-menu legend */
#define MENU_BAR_DOWNLOAD     0xF019   /* nf-fa-download */
#define MENU_BAR_CONTROLLERS  0xF02B4  /* nf-md-google_controller */
#define MENU_BAR_POWER        0xF0425  /* nf-md-power */
#define MENU_BAR_CLOUD        0xF0ED   /* nf-fa-cloud_download: the Downloads screen */
#define MENU_BAR_IMAGE        0xF03E   /* nf-fa-image: the Screenshots album */
#define MENU_BAR_MUSIC        0xF075A  /* nf-md-music: the Music player */
#define MENU_BAR_ICON_COUNT   7
enum { MENU_BAR_DL = 0, MENU_BAR_GET = 1, MENU_BAR_SHOT = 2, MENU_BAR_CTL = 3, MENU_BAR_MUS = 4, MENU_BAR_SET = 5, MENU_BAR_PWR = 6 };   /* menuBarFocus */
static bool ctlOpen;   /* the Controllers screen (ctl_ui.h) */
static bool dlOpen;    /* the Downloads screen (downloads_ui.h) */
static bool albumOpen; /* the Screenshots album (album_ui.h) */
static bool uiInRt;   /* drawing into an offscreen target already (the home cross-fade) */
struct CtlTip { char name[128]; int player, type; bool gone; };   /* gone: a disconnect tip */
typedef struct CtlTip CtlTip;
static bool Ctl_TipCurrent(const CtlTip **out);
static void Ctl_DrawPlayerBar(float cx0, float bot, float boxW, float boxH, float step, float scale,
                              float ledGap, float sq, float g, Color bg);
static Font statusNerdFont;
static bool statusNerdLoaded;
static Font menuBarFont;
static bool menuBarFontLoaded;
#include "selfupdate.h"

#include "sysmenu_ui.h"

#include "hint_ui.h"



#include "fx_ui.h"
/* Progress 0 at rail (or narrower), 1 at full open. Overshoot clamps to 1. */
static float SidebarExpandProgress(void) {
    float rail = SidebarRailWidth();
    float open = SidebarOpenWidth();
    float span = open - rail;
    if (span <= 1.0f) return 0.0f;
    float w = Clamp(sidebar.width, rail, open);
    return Clamp((w - rail) / span, 0.0f, 1.0f);
}

static bool SidebarMenuSettled(void)
{
    return sidebar.open && !sidebar.closing && sbWidthPhase == SB_WIDTH_IDLE;
}


#include "reveal_ui.h"

#include "repo_ui.h"

static void Lang_ConfigPath(char *dst, size_t n) {
    snprintf(dst, n, "%s/nso.cfg", GetBaseDirectory());
}

#include "sidebar_ui.h"
#define SYSLIST_IMPLEMENTATION
#include "syslist.h"
#include "padui.h"
#include "ctl_ui.h"
#include "upd_ui.h"
#include "padgame_ui.h"
#include "notify.h"
#include "modes.h"
#include "music_ui.h"
#include "modes_ui.h"

/* The games NSO runs itself read this map (embed.h); their menus do not. */
static void Embed_UseMenuPadMap(void)
{
    int kind = PadUi_KindOf(currentSystem);
    const PadSys *ps = Pad_System(kind);
    const PadSysMap *map = NULL;
    if (SysMod_Controller(systems[currentSystem].platform->id)) {
        const PadSysMap *own = gamePadPrefix[0] && gamePadKind == kind ? &gamePad : Pad_SystemMap(kind);
        /* SNES keeps its built-in controls until the player saves a mapping. */
        if (kind == 0 || (gamePadPrefix[0] && own->custom)) map = Ctl_GameMap(ps, own);
    }
    Embed_SetPadMap(map, kind);
}

/* Suspend Menu > Controller (NES games with their own map): padgame_ui.h's screen edits the game's map; B goes
 * back to the Suspend Menu. The NES modules play with the new map at once. The Suspend Menu takes over a frame after the screen closed, so
 * the B that closed it is not also its Back. */
static void EmbedPad_Tick(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    static bool open;
    if (!Embed_PadOpen()) {
        if (open && padOpen) PadUi_Close();   /* the Suspend Menu went away under it */
        open = false;
        return;
    }
    if (!open) { PadUi_OpenGame(); open = true; return; }   /* just chosen in the Suspend Menu */
    if (!padOpen) {
        open = false;
        Embed_PadDone();
        Embed_UseMenuPadMap();
        return;
    }
    PadGame_Input(up || IsKeyPressed(KEY_UP), down || IsKeyPressed(KEY_DOWN), left || IsKeyPressed(KEY_LEFT),
                  right || IsKeyPressed(KEY_RIGHT), ok || IsKeyPressed(KEY_A) || IsKeyPressed(KEY_ENTER),
                  back || IsKeyPressed(KEY_B));
}

/* Settings panel; scrolls down only to the controller mapping page. */
static void SidebarPanels_DrawContent(Font font, Color red) {
    float sh = (float)GetScreenHeight();
    rlPushMatrix();
    rlTranslatef(0.0f, -sbPanelShift, 0.0f);
    SidebarPanel_Draw(font, red);
    if (SysHasPad(currentSystem) && sbPanelShift > sh * 1.0f) PadUi_Draw(font, red);
    rlPopMatrix();
}

/* a < 1: the panel is fading in / out (and sliding in from the right). */
static void SidebarPanels_Draw(Font font, Color red, float a) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float target = padOpen ? sh * PADUI_PAGE_Y : 0.0f;
    sbPanelShift += (target - sbPanelShift) * fminf(1.0f, GetFrameTime() * 16.0f);
    if (fabsf(sbPanelShift - target) < 0.5f) sbPanelShift = target;
    if (SysHasPad(currentSystem) && sbPanelShift > sh * 1.0f) PadUi_Prepare();   /* its texture, outside the translation */
    if (a >= 1.0f) { SidebarPanels_DrawContent(font, red); return; }

    int w = GetScreenWidth(), h = GetScreenHeight();
    if (sbPanelRT.id == 0 || sbPanelRT.texture.width != w || sbPanelRT.texture.height != h) {
        if (sbPanelRT.id) UnloadRenderTexture(sbPanelRT);
        sbPanelRT = LoadRenderTexture(w, h);
    }
    BeginTextureMode(sbPanelRT);
    ClearBackground(BLANK);
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ONE, RL_ONE_MINUS_SRC_ALPHA, RL_FUNC_ADD, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);   /* premultiplied result: composited below */
    SidebarPanels_DrawContent(font, red);
    EndBlendMode();
    EndTextureMode();
    float e = 1.0f - (1.0f - a) * (1.0f - a);   /* quick start, soft landing */
    unsigned char v = (unsigned char)(255.0f * e + 0.5f);
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    DrawTextureRec(sbPanelRT.texture, (Rectangle){ 0.0f, 0.0f, (float)w, -(float)h },
                   (Vector2){ (1.0f - e) * sw * SB_PANEL_SLIDE_FRAC, 0.0f }, (Color){ v, v, v, v });
    EndBlendMode();
}

static void DrawSidebar(Color systemBg, Font font) {
    /* Draw down to 1px width; hide only when thinner than 1px. */
    if (sidebar.width < 1.0f) return;

    float sh = (float)GetScreenHeight();
    float sw = (float)GetScreenWidth();
    float railW = SidebarRailWidth();
    float t = SidebarExpandProgress();
    Color pink = ColorLerp(systemBg, WHITE, 0.5f);

    float iconS = sh * 0.052f;
    float boxS = sh * 0.066f;                        /* rail highlight square / row height */
    float iconX = railW * 0.5f + (sw * 0.0645f - railW * 0.5f) * t;
    float labelX = sw * 0.092f;
    bool settled = SidebarMenuSettled();
    float iconBox = iconS * 1.5f;

    {   /* Settings panel and the pink row highlight follow the panel focus */
        bool panelOn = settled && sidebar.item == SB_ITEM_SETTINGS;
        float dt = GetFrameTime() > 0.05f ? 0.05f : GetFrameTime();
        if (!panelOn) sbPanelA = 0.0f;
        else if (sidebar.panelFocus) sbPanelA = fminf(1.0f, sbPanelA + dt / SB_PANEL_IN_SEC);
        else sbPanelA = fmaxf(0.0f, sbPanelA - dt / SB_PANEL_OUT_SEC);
    }

    /* Icon textures first: render-texture passes cannot run inside the scissor. */
    Texture2D iconTex[SB_ITEM_COUNT];
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        Color fg = (i == sidebar.item) ? Theme_SelectedIcon(systemBg) : Theme_Text();
        iconTex[i] = SidebarIcon_Render(i, iconBox, iconS, fg, SidebarAnim_Progress(i), sbAnimDir[i]);
    }

    /* Blurred mosaic is drawn behind when expanded; dim it like the video. */
    if (t > 0.0f) DrawRectangle((int)sidebar.width, 0, (int)(sw - sidebar.width) + 1, (int)sh, Fade(BLACK, 0.35f * t));

    /* Move mode: the whole rail slides off to the left (after the icon
     * render-texture passes, which reset the matrix). */
    float slide = 0.5f - 0.5f * cosf(PI * railSlideT);
    bool slid = slide > 0.0f;
    if (slid) { rlPushMatrix(); rlTranslatef(-(sidebar.width + 1.0f) * slide, 0.0f, 0.0f); }
    /* Half-strength cover/legend shadow on the exposed edge; follows width and the move-mode slide. */
    DrawSoftShadow((Rectangle){ 0.0f, 0.0f, sidebar.width, sh }, 0.0f, 8, 0.5f);
    DrawRectangle(0, 0, (int)sidebar.width, (int)sh, systemBg);

    BeginScissorMode(0, 0, (int)sidebar.width, (int)sh);
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        float y = SidebarRowY(i);
        bool sel = (i == sidebar.item);
        Color fg = Theme_Text();
        if (sel) {
            /* Morph like the old gear strip: rail = padded rounded square,
             * open = full-width sharp bar (pink while the panel has focus). */
            float pad = (railW - boxS) * 0.5f * (1.0f - t);
            float roundness = SIDEBAR_HIGHLIGHT_ROUNDNESS * (1.0f - t);
            Rectangle bar = { pad, y - boxS * 0.5f, boxS + (sidebar.width - boxS) * t, boxS };
            if (t <= 0.0f) bar.width = boxS;
            Color bc = ColorLerp(Theme_Text(), pink, sbPanelA);
            if (roundness < 0.001f) DrawRectangleRec(bar, bc);
            else DrawRectangleRounded(bar, roundness, 8, bc);
            fg = Theme_SelectedIcon(systemBg);
        }
        {
            float ts = (float)iconTex[i].width;
            DrawTexturePro(iconTex[i], (Rectangle){ 0, 0, ts, -ts },   /* RT is upside down */
                           (Rectangle){ iconX - iconBox * 0.5f, y - iconBox * 0.5f, iconBox, iconBox },
                           (Vector2){ 0 }, 0.0f, WHITE);
        }
        if (t > 0.0f) {
            static const StrId labels[SB_ITEM_COUNT] = { S_SB_SINGLE, S_SB_TOGETHER, S_SB_ONLINE, S_SB_SETTINGS };
            DrawFitText(font, T(labels[i]), (Vector2){ labelX, y }, (float)font.baseSize * 1.2f,
                        SidebarOpenWidth() - labelX - 12.0f, Fade(fg, t));
        }
    }
    EndScissorMode();
    if (slid) rlPopMatrix();

    if (sbPanelA > 0.0f) SidebarPanels_Draw(font, systemBg, sbPanelA);
}

static void ClampTileToContent(float *x, float *y, float w, float h,
                               int originX, int contentW, int screenH,
                               float pad) {
    float left = (float)originX + pad;
    float top = pad;
    float right = (float)(originX + contentW) - pad;
    float bottom = (float)screenH - pad;
    if (*x < left) *x = left;
    if (*y < top) *y = top;
    if (*x + w > right) *x = right - w;
    if (*y + h > bottom) *y = bottom - h;
}

static Font slotFont = { 0 };   /* menu font, set in main() */

/* No cover texture: playable games get a red "NEW" tile drawn in code;
 * anything else keeps a centred "?" (same tint as the cover). */
static const Color NO_COVER_RED = { 0xF2, 0x17, 0x17, 255 };  /* #F21717 */

static void DrawMissingCover(Texture2D tex, Rectangle r, Color tint, const GameEntry *g) {
    if (tex.id != 0) return;
    if (g && GameIsLaunchable(g)) {
        Color fill = ColorTint(NO_COVER_RED, tint);
        Color ink = ColorTint(WHITE, tint);
        int x = (int)(r.x + 0.5f), y = (int)(r.y + 0.5f);
        int w = (int)(r.width + 0.5f), h = (int)(r.height + 0.5f);
        int inset = 5, thick = 2, i, fs, tw;
        int x0, y0, x1, y1;
        if (w < 1 || h < 1) return;
        DrawRectangle(x, y, w, h, fill);
        if (w < 2 * (inset + thick) || h < 2 * (inset + thick)) {
            inset = 2;
            if (w < 2 * (inset + thick) || h < 2 * (inset + thick)) inset = 0;
        }
        x0 = x + inset;
        y0 = y + inset;
        x1 = x + w - 1 - inset;
        y1 = y + h - 1 - inset;
        if (x1 > x0 && y1 > y0) {
            for (i = 0; i < thick; i++) {
                DrawLine(x0, y0 + i, x1, y0 + i, ink);
                DrawLine(x0, y1 - i, x1, y1 - i, ink);
                DrawLine(x0 + i, y0, x0 + i, y1, ink);
                DrawLine(x1 - i, y0, x1 - i, y1, ink);
            }
        }
        fs = (int)(fminf(r.width, r.height) * 0.12f);
        if (fs < 8) fs = 8;
        tw = MeasureText("NEW", fs);
        DrawText("NEW", x + (w - tw) / 2, y + (h - fs) / 2, fs, ink);
        return;
    }
    if (slotFont.texture.id == 0) return;
    float fs = r.height * 0.4f;
    Vector2 m = MeasureTextEx(slotFont, "?", fs, 0.0f);
    DrawTextEx(slotFont, "?", (Vector2){ r.x + (r.width - m.x) * 0.5f, r.y + (r.height - m.y) * 0.5f },
               fs, 0.0f, ColorTint(LIGHTGRAY, tint));
}


/* Fit a cover to its slot (scale up or down, keep aspect). The scale
 * argument is then applied from that fitted size (1.18 for the selected
 * cover's grow; other covers stay at 1 or shrink in move/lift). */
static void CoverDestInSlot(Rectangle slot, Texture2D tex, float scale,
                            float v_offset,
                            float *ox, float *oy, float *dw, float *dh)
{
    float aspect = (tex.id > 0 && tex.width > 0 && tex.height > 0)
        ? (float)tex.width / (float)tex.height
        : (slot.height > 0.0f ? slot.width / slot.height : 4.0f / 3.0f);
    float fitW, fitH;
    FitAspectInCell(slot.width, slot.height, aspect, &fitW, &fitH);
    if (scale < 0.0f) scale = 0.0f;
    *dw = fitW * scale;
    *dh = fitH * scale;
    *ox = slot.x + (slot.width - *dw) * 0.5f;
    *oy = slot.y - v_offset + (slot.height - *dh) * 0.5f;
}

/* The covers other than the selected one, shrunk and dimmed by the lift mode mv. */
static void DrawSlotImages_Others(const GridLayout *layout, Texture2D *images, int numImgs, float mv) {
    int screen_h = layout->screenH;
    float v_offset = viewportY;
    float othersScale = 1.0f - (1.0f - MOVE_OTHERS_SCALE) * mv;
    Color othersTint = ColorLerp(WHITE, (Color){ 222, 222, 222, 255 }, mv);

    for (int i = 0; i < numImgs; i++) {
        if (i == GameIdx) continue;

        Rectangle item = layout->items[i];
        Rectangle slot = layout->slots[i];
        float x = item.x;
        float y = item.y;

        float tile_scale = animScales[i] * othersScale;
        float ox, oy, draw_w, draw_h;
        int showNew = CoverReveal_ShowNew(i);
        Texture2D lay = showNew ? (Texture2D){ 0 } : images[i];
        CoverDestInSlot((Rectangle){ x, y, item.width, item.height },
                        lay, tile_scale, v_offset,
                        &ox, &oy, &draw_w, &draw_h);
        CoverReveal_ApplyScale(i, &ox, &draw_w);

        if (slot.y + slot.height - v_offset > 0.0f
            && slot.y - v_offset < (float)screen_h) {
            if (!showNew) {
                DrawTexturePro(images[i],
                               (Rectangle){0, 0, (float)images[i].width, (float)images[i].height},
                               (Rectangle){ox, oy, draw_w, draw_h},
                               (Vector2){0, 0},
                               0.0f,
                               ColorTint(GameTint(i), othersTint));
            }
            DrawMissingCover(lay, (Rectangle){ox, oy, draw_w, draw_h}, ColorTint(GameTint(i), othersTint),
                             (i < ActiveGameCount()) ? &ActiveGames()[i] : NULL);
        }
    }
}

/* The selected cover: lift glide, shadow, flip and the cursor outline. */
static void DrawSlotImages_Selected(const GridLayout *layout, Texture2D *images, float mv) {
    int origin_x = layout->originX;
    int content_w = layout->contentW;
    int screen_h = layout->screenH;
    float v_offset = viewportY;
    Rectangle item = layout->items[GameIdx];
    float x = item.x;
    float y = item.y;

    /* Lifted cover glides between slots (also back on B) instead of
     * jumping; plain cursor moves outside move mode still jump. */
    static int glideIdx = -1;
    static float gFromX, gFromY, gCurX, gCurY;
    static double gStart = 0.0;
    double now = GetTime();
    bool gliding = glideIdx >= 0 && now - gStart < (double)MOVE_GLIDE_SEC;
    if (gridLifted || liftT > 0.0f || gliding) {
        if (glideIdx < 0) {
            glideIdx = GameIdx; gCurX = x; gCurY = y; gStart = now - MOVE_GLIDE_SEC;
        } else if (glideIdx != GameIdx) {
            glideIdx = GameIdx; gFromX = gCurX; gFromY = gCurY; gStart = now;
        }
        float u = fminf(1.0f, (float)(now - gStart) / MOVE_GLIDE_SEC);
        float e = u < 0.5f ? 4.0f * u * u * u : 1.0f - powf(-2.0f * u + 2.0f, 3.0f) * 0.5f;
        if (u < 1.0f) { x = gFromX + (x - gFromX) * e; y = gFromY + (y - gFromY) * e; }
        gCurX = x; gCurY = y;
    } else {
        glideIdx = -1;
    }

    float scale = animScales[GameIdx];
    float draw_x, draw_y_scaled, scaled_w, scaled_h;
    bool hideFlip = hideFlipPhase == HIDEFLIP_FLIP && GameIdx == hideFlipIdx;
    bool hideFlipGone = hideFlip && !HideAnim_CoverVisible(hideFlipT);
    int showNew = !hideFlip && CoverReveal_ShowNew(GameIdx);
    Texture2D lay = showNew ? (Texture2D){ 0 } : images[GameIdx];
    CoverDestInSlot((Rectangle){ x, y, item.width, item.height },
                    lay, scale, v_offset,
                    &draw_x, &draw_y_scaled, &scaled_w, &scaled_h);
    ClampTileToContent(&draw_x, &draw_y_scaled, scaled_w, scaled_h,
                       origin_x, content_w, screen_h, MOSAIC_CURSOR_PAD);
    if (hideFlip && !hideFlipGone) {
        float sx = HideAnim_FlipScale(hideFlipT);
        float cx = draw_x + scaled_w * 0.5f;
        scaled_w *= sx;
        draw_x = cx - scaled_w * 0.5f;
    } else if (!hideFlip) {
        CoverReveal_ApplyScale(GameIdx, &draw_x, &scaled_w);
    }
    if (hideFlipGone) return;

    if (gridLifted || mv > 0.0f) {
        /* Picked up (video): soft shadow all round, fading in with the mode. */
        for (int k = 1; k <= 8; k++) {
            float g = (float)k * 2.5f;
            DrawRectangleRounded((Rectangle){ draw_x - g, draw_y_scaled - g + 4.0f,
                                              scaled_w + 2.0f * g, scaled_h + 2.0f * g },
                                 0.04f, 6, Fade(BLACK, 0.07f * mv));
        }
    } else {
        /* Selected cover: the shared soft shadow, fading in with grow. */
        float grow = (MOSAIC_SELECT_SCALE > 1.0f)
            ? (scale - 1.0f) / (MOSAIC_SELECT_SCALE - 1.0f) : 1.0f;
        grow = Clamp(grow, 0.0f, 1.0f);
        if (grow > 0.0f) {
            DrawSoftShadow((Rectangle){ draw_x, draw_y_scaled, scaled_w, scaled_h },
                           0.04f, 8, grow);
        }
    }

    if (!showNew) {
        DrawTexturePro(images[GameIdx],
                       (Rectangle){0, 0, (float)images[GameIdx].width,
                                   (float)images[GameIdx].height},
                       (Rectangle){draw_x, draw_y_scaled, scaled_w, scaled_h},
                       (Vector2){0, 0},
                       0.0f,
                       GameTint(GameIdx));
    }
    DrawMissingCover(lay, (Rectangle){draw_x, draw_y_scaled, scaled_w, scaled_h},
                     GameTint(GameIdx),
                     (GameIdx < ActiveGameCount()) ? &ActiveGames()[GameIdx] : NULL);

    float pulse = sinf((float)GetTime() * 5.6f) * 0.5f + 0.5f;
    unsigned char r = (unsigned char)(255 * (1.0f - pulse));
    unsigned char g = (unsigned char)(255 * (1.0f - pulse));
    unsigned char b = (unsigned char)(255 * (1.0f - pulse));
    unsigned char a = (unsigned char)(255 * (1.0f - pulse * 0.95f));
    Color line_color = {r, g, b, a};
    line_color = Theme_Border(line_color);   /* themed: the red selection border */

    if (!hideFlip && !coverRevealFlip[GameIdx]) {
        if (gridLifted) {
            /* Video: thin light edge on the lifted cover, no cursor pulse. */
            DrawRectangleLinesEx(
                (Rectangle){draw_x - 1.0f, draw_y_scaled - 1.0f, scaled_w + 2.0f, scaled_h + 2.0f},
                2.0f,
                (Color){ 225, 228, 228, 255 });
        } else {
            DrawRectangleLinesEx(
                (Rectangle){draw_x - 1.0f, draw_y_scaled - 1.0f, scaled_w + 2.0f, scaled_h + 2.0f},
                2.0f,
                line_color);
        }
    }
}

static void DrawSlotImages(const GridLayout *layout, Texture2D *images, int numImgs) {
    if (numImgs <= 0 || !layout) return;
    if (layout->rowCount < 1) return;

    float mv = liftT;
    if (mv > 0.0f) DrawRectangle(0, 0, GetScreenWidth(), layout->screenH, Fade(MOVE_BG, mv));
    DrawSlotImages_Others(layout, images, numImgs, mv);
    if (GameIdx >= 0 && GameIdx < numImgs) DrawSlotImages_Selected(layout, images, mv);
}

static float SidebarCurve(const float *k, float t) {
    float f = t / SB_KNOT_SEC;
    if (f <= 0.0f) return k[0];
    if (f >= (float)(SB_KNOT_N - 1)) return k[SB_KNOT_N - 1];
    int i = (int)f;
    float u = f - (float)i;
    float p0 = k[i > 0 ? i - 1 : 0], p1 = k[i], p2 = k[i + 1], p3 = k[i + 2 < SB_KNOT_N ? i + 2 : SB_KNOT_N - 1];
    float v = 0.5f * (2.0f * p1 + (p2 - p0) * u + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u * u
                      + (3.0f * p1 - p0 - 3.0f * p2 + p3) * u * u * u);
    return v < 0.0f ? 0.0f : v;
}

static void CollapseSidebarToRail(void) {
    if (sidebar.closing || sbWidthPhase != SB_WIDTH_IDLE) return;
    if (!sidebar.open) return;

    sidebar.expandPending = false;
    sidebar.closing = true;
    sidebar.open = true; /* stay open until rail settle */
    sidebar.panelFocus = false;
    if (sidebar.item != SB_ITEM_SINGLE) {   /* rail highlight rests on Single player (video); a reset, not a move */
        sidebar.item = SB_ITEM_SINGLE;
        SidebarAnim_Play(SB_ITEM_SINGLE, +1);
    }

    sbWidthRest = SidebarOpenWidth();
    sbWidthFrom = SidebarRailWidth();
    sbWidthT = 0.0f;
    sbWidthPhase = SB_WIDTH_TO_RAIL;
    sidebar.targetWidth = sbWidthFrom;

    /* Close sidebar bar fully, then open mosaic (no overlap). */
    if (currentState == MOSAIC || currentState == LAUNCHING) {
        InfoBar_Request(INFO_BAR_MOSAIC);
    } else {
        InfoBar_Request(INFO_BAR_NONE);
    }
}

/* Actually expand width + info bars (call after selected tile has shrunk). */
static void ExpandSidebarMenu(void) {
    sidebar.expandPending = false;
    sidebar.panelFocus = false;
    SidebarAnim_Play(sidebar.item, +1);   /* play the selected row as the menu opens */
    sidebar.closing = false;
    sidebar.open = true;

    sbWidthRest = SidebarOpenWidth();
    sbWidthFrom = sidebar.width < SidebarRailWidth() ? sidebar.width : SidebarRailWidth();
    sbWidthT = 0.0f;
    sbWidthPhase = SB_WIDTH_TO_PEAK;
    sidebar.targetWidth = sbWidthRest;

    /* Close mosaic bar fully, then open sidebar bar (no overlap). */
    InfoBar_Request(INFO_BAR_SIDEBAR);
}

/* Start open sequence: shrink selection first, then expand. */
static void RequestSidebarExpand(void) {
    if (sidebar.open || sidebar.expandPending || sidebar.closing || sbWidthPhase != SB_WIDTH_IDLE) {
        return;
    }
    sidebar.expandPending = true;
}

static void UpdateSidebarWidth(void) {
    float rail = SidebarRailWidth();
    float open = SidebarOpenWidth();

    if (sbWidthPhase != SB_WIDTH_IDLE) {
        float dt = GetFrameTime();
        sbWidthT += dt > 0.05f ? 0.05f : dt;
        float end = (float)(SB_KNOT_N - 1) * SB_KNOT_SEC;
        if (sidebar.closing) {
            /* Close: straight to the rail, speeding up (no bounce). */
            sbWidthPhase = SB_WIDTH_TO_RAIL;
            sidebar.targetWidth = rail;
            sidebar.width = rail + (sbWidthRest - rail) * SidebarCurve(SB_CLOSE_KNOTS, sbWidthT);
            if (sbWidthT >= end) {
                sidebar.width = rail;
                sbWidthPhase = SB_WIDTH_IDLE;
                sidebar.closing = false;
                sidebar.open = false;
            }
        } else {
            /* Open: out past full width, then settle back. */
            sbWidthPhase = sbWidthT < 4.0f * SB_KNOT_SEC ? SB_WIDTH_TO_PEAK : SB_WIDTH_TO_REST;
            sidebar.targetWidth = sbWidthRest;
            sidebar.width = sbWidthFrom + (sbWidthRest - sbWidthFrom) * SidebarCurve(SB_OPEN_KNOTS, sbWidthT);
            if (sbWidthT >= end) {
                sidebar.width = sbWidthRest;
                sbWidthPhase = SB_WIDTH_IDLE;
            }
        }
        return;
    }

    if ((currentState == MOSAIC || currentState == LAUNCHING ||
                (trans.sliding && trans.direction < 0)) && !sidebar.open
               && !sidebar.closing) {
        if (trans.sliding && trans.direction > 0) {
            /* Leave mosaic: collapse strip to 0 (shrink through 1px). */
            sidebar.targetWidth = 0.0f;
        } else {
            /* Idle rail while browsing mosaic. */
            sidebar.targetWidth = rail;
        }
    } else if (sidebar.open && !sidebar.closing) {
        /* Keep settled open width if display resizes. */
        sidebar.targetWidth = open;
        sbWidthRest = open;
    }

    sidebar.width += (sidebar.targetWidth - sidebar.width) * SIDEBAR_WIDTH_LERP;
    if (fabsf(sidebar.width - sidebar.targetWidth) < 1.0f) {
        sidebar.width = sidebar.targetWidth;
    }

}

/* Open menu input. Menu focus: Up/Down pick an item, A/Right on Settings
 * enters its panel (the other three items have no function), B closes to
 * the rail. Panel focus: Up/Down pick an option, A sets it (saved at once),
 * B/Left return to the menu. */
static void Sidebar_HandleInput(bool gpUp, bool gpDown, bool gpLeft, bool gpRight,
                                bool gpConfirm, bool gpBack) {
    bool up = IsKeyPressed(KEY_UP) || gpUp, down = IsKeyPressed(KEY_DOWN) || gpDown;
    bool ok = IsKeyPressed(KEY_A) || gpConfirm;
    bool back = IsKeyPressed(KEY_B) || gpBack;
    if (PadUi_SwallowBack()) back = false;
    if (padOpen && sidebar.panelFocus) {   /* the controller screen owns the panel */
        PadUi_Input(up, down, ok, back, IsKeyPressed(KEY_LEFT) || gpLeft);
        return;
    }
    if (sidebar.panelFocus) {
        if (back || IsKeyPressed(KEY_LEFT) || gpLeft) { sidebar.panelFocus = false; Sfx_Play(SFX_SIDE_BACK); Hide_Resync(true); return; }
        int rows[8], nRows = SetRows(rows), at = 0;
        for (int i = 0; i < nRows; i++) if (rows[i] == sidebar.setRow) at = i;
        if (up && at > 0) { sidebar.setRow = rows[at - 1]; Sfx_Play(SB_SFX_MOVE); }
        if (down && at < nRows - 1) { sidebar.setRow = rows[at + 1]; Sfx_Play(SB_SFX_MOVE); }
        if (ok) {
            Sfx_Play(SFX_CLICK);
            SysSettings *st = &sysSettings[currentSystem];
            if (sidebar.setRow == SB_SET_PAD) {
                PadUi_Open(PadUi_KindOf(currentSystem));
                return;
            }
            if (sidebar.setRow == SB_RETRO_SCALE) st->scale = NsoScaleNext(st->scale);
            else if (SysIsRetro(currentSystem) && sidebar.setRow == SB_RETRO_PIXEL) st->pixel = !st->pixel;
            else if (SysIsRetro(currentSystem) && sidebar.setRow == SB_RETRO_SCANLINES) st->scanlines = !st->scanlines;
            else if (SysIsRetro(currentSystem) && sidebar.setRow == SB_RETRO_CRTGEOM) {
                st->crtgeom = !st->crtgeom;
            }
            else if (SysIsRetro(currentSystem)) st->showControls = !st->showControls;
            else if (sidebar.setRow == SB_SET_VER_NA) st->versions = 0;
            else if (sidebar.setRow == SB_SET_VER_NA_EU) st->versions = 1;
            else if (sidebar.setRow == SB_SET_RUMBLE) st->rumble = !st->rumble;
            else if (sidebar.setRow == SB_SET_CRTGEOM) {
                st->crtgeom = !st->crtgeom;
            }
            else st->showControls = !st->showControls;
            SysSettings_Save(currentSystem);
        }
        return;
    }
    if (back) { Sfx_Play(SFX_SIDE_LEAVE); CollapseSidebarToRail(); return; }
    if (up && sidebar.item > 0) Sidebar_Select(sidebar.item - 1);
    if (down && sidebar.item < SB_ITEM_COUNT - 1) Sidebar_Select(sidebar.item + 1);
    if (sidebar.item == SB_ITEM_SETTINGS && (ok || IsKeyPressed(KEY_RIGHT) || gpRight)) {
        sidebar.panelFocus = true;
        sidebar.setRow = 0;
        sbPanelShift = 0.0f;
        if (padOpen) PadUi_Close();
        Sfx_Play(SB_SFX_ACCEPT);
    } else if (ok) {
        SidebarAnim_Play(sidebar.item, +1);   /* no function: replay the one-shot */
        Sfx_Play(SFX_CLICK);
        if (sidebar.item == SB_ITEM_TOGETHER || sidebar.item == SB_ITEM_ONLINE)
            Notify_Show(T(S_COMING_SOON), (Texture2D){ 0 }, false);
    }
}


static bool OverlayActive(void) {
    return SortPanel_Active() || sidebar.open || sidebar.expandPending || sidebar.closing
        || sbWidthPhase != SB_WIDTH_IDLE
        || mosaicExitPhase != MOSAIC_EXIT_NONE
        || liveConfirm != 0
        || powerDialogOpen || ctlOpen || dlOpen || albumOpen
        || modesUi.open || modesUi.confirm || musicUi.open;
}

/* A game is launchable once its configured binary exists. */
static bool GameIsLaunchable(const GameEntry *game) {
    return GameBinaryPresent(game);
}

/* Path consumed by the next LaunchGame / StartEmbeddedGame (NSO_STATE_LOAD). */
static char stateLoadPath[1200];

/* ---- Y Move: user game order, systems/<system id>/config/order.txt ---- */
static void Order_Path(int sys, char *dst, size_t n) {
    snprintf(dst, n, "%s/systems/%s/config/order.txt", GetBaseDirectory(), systems[sys].platform->id);
}

/* Move loaded covers and slot sizes onto the rebuilt list by game key, not
 * slot index. shown < count unloads textures for the hidden tail. */
static void Covers_SyncToGames(const GameEntry *games, int count, int shown)
{
    static char newK[MAX_GAMES][COVER_KEY_MAX];
    static int from[MAX_GAMES];
    static Texture2D art[MAX_GAMES];
    static float scale[MAX_GAMES], metaW[MAX_GAMES], metaH[MAX_GAMES];
    static char keys[MAX_GAMES][COVER_KEY_MAX];
    static unsigned char used[MAX_GAMES];
    static unsigned char flip[MAX_GAMES];
    static float revT[MAX_GAMES];
    int oldN = coverSlotN, i;
    if (count < 0) count = 0;
    if (count > MAX_GAMES) count = MAX_GAMES;
    if (shown < 0 || shown > count) shown = count;
    if (oldN < 0) oldN = 0;
    if (oldN > MAX_GAMES) oldN = MAX_GAMES;
    for (i = 0; i < count; i++) {
        const GameEntry *g = games ? &games[i] : NULL;
        Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL,
                   newK[i], sizeof(newK[i]));
    }
    Covers_PlanMoves(coverSlotKey, oldN, newK, count, from);
    memset(used, 0, sizeof used);
    for (i = 0; i < count; i++) {
        int s = from[i];
        if (s >= 0 && s < oldN) {
            art[i] = gameBoxarts[s];
            scale[i] = animScales[s];
            metaW[i] = boxartMetaW[s];
            metaH[i] = boxartMetaH[s];
            memcpy(keys[i], coverSlotKey[s], sizeof keys[i]);
            flip[i] = coverRevealFlip[s];
            revT[i] = coverRevealT[s];
            used[s] = 1;
        } else {
            art[i] = (Texture2D){ 0 };
            scale[i] = 1.0f;
            metaW[i] = 0.0f;
            metaH[i] = 0.0f;
            memcpy(keys[i], newK[i], sizeof keys[i]);
            flip[i] = 0;
            revT[i] = 0.0f;
        }
    }
    for (i = 0; i < oldN; i++) {
        if (!used[i] && gameBoxarts[i].id != 0) UnloadTexture(gameBoxarts[i]);
    }
    for (i = 0; i < count; i++) {
        gameBoxarts[i] = art[i];
        animScales[i] = scale[i];
        boxartMetaW[i] = metaW[i];
        boxartMetaH[i] = metaH[i];
        memcpy(coverSlotKey[i], keys[i], sizeof coverSlotKey[i]);
        coverRevealFlip[i] = flip[i];
        coverRevealT[i] = revT[i];
    }
    for (i = shown; i < count; i++) {   /* hidden covers are not kept on the GPU */
        if (gameBoxarts[i].id != 0) UnloadTexture(gameBoxarts[i]);
        gameBoxarts[i] = (Texture2D){ 0 };
    }
    for (i = count; i < oldN && i < MAX_GAMES; i++) {
        gameBoxarts[i] = (Texture2D){ 0 };
        coverSlotKey[i][0] = '\0';
        boxartMetaW[i] = 0.0f;
        boxartMetaH[i] = 0.0f;
        coverRevealFlip[i] = 0;
        coverRevealT[i] = 0.0f;
    }
    coverSlotN = count;
}

#include "portget_ui.h"
#include "downloads_ui.h"

/* At startup, before any cover is loaded: apply each system's saved order. */
#include "catpick.h"
#include "version_ui.h"

static void Cover_Replace(int gameIdx)
{
    if (gameIdx < 0 || gameIdx >= MAX_GAMES) return;
    CoverLoader_Stop();
    UnloadBoxart(gameIdx);
    {
        const char *rel = ActiveGames()[gameIdx].boxartPath;
        Image img = LoadBoxartImage(GetDataPath(rel));
        if (img.data) {
            gameBoxarts[gameIdx] = LoadTextureFromImage(img);
            BoxartMetaRemember(gameIdx, img.width, img.height);
            UnloadImage(img);
        }
        Cover_RememberGame(gameIdx, &ActiveGames()[gameIdx]);
    }
}

static void Order_Load(int s) {
    GameEntry *games = systems[s].games;
    int count = *systems[s].gameCount;
    char path[2112];
    if (count <= 1 || count > MAX_GAMES) return;
    Order_Path(s, path, sizeof(path));
    if (!FileExists(path)) return;
    char *text = LoadFileText(path);
    if (!text) return;
    const char *titles[MAX_GAMES];
    int perm[MAX_GAMES];
    GameEntry tmp[MAX_GAMES];
    static char rewritten[MAX_GAMES * 256];
    const char *orderText = text;
    Version_RewriteOrder(s, text, rewritten, sizeof(rewritten));
    if (rewritten[0]) orderText = rewritten;
    for (int i = 0; i < count; i++) titles[i] = games[i].title;
    Order_Perm(orderText, titles, count, perm);
    UnloadFileText(text);
    for (int k = 0; k < count; k++) tmp[k] = games[perm[k]];
    memcpy(games, tmp, sizeof(GameEntry) * (size_t)count);
}

static void Order_SaveActive(void) {
    static char buf[MAX_GAMES * 256];
    const char *titles[MAX_GAMES], *full[MAX_GAMES];
    char path[2112];
    int count = ActiveGameTotal(), shown = ActiveGameCount();
    if (count <= 0 || count > MAX_GAMES) return;
    for (int i = 0; i < count; i++) titles[i] = ActiveGames()[i].title;
    Order_Path(currentSystem, path, sizeof(path));
    if (shown < count) {   /* Hide unplayable: the hidden titles keep their old slots */
        char *old = FileExists(path) ? LoadFileText(path) : NULL;
        Hide_MergeOrder(old, titles, count, shown, full);
        if (old) UnloadFileText(old);
        memcpy(titles, full, sizeof(titles[0]) * (size_t)count);
    }
    if (Order_Format(buf, sizeof(buf), titles, count) != 0) {
        fprintf(stderr, "NSO: game order too long, not saved\n");
        return;
    }
    EnsureParentDirectory(path);
    if (!SaveFileText(path, buf)) fprintf(stderr, "NSO: cannot save %s\n", path);
}

/* Lifted game to slot `target`; covers and tile scales travel with it. */
static void Grid_MoveLifted(int target) {
    int count = ActiveGameCount();
    if (target == GameIdx || target < 0 || target >= count || count > MAX_GAMES) return;
    Order_Move(ActiveGames(), sizeof(GameEntry), count, GameIdx, target);
    Order_Move(gameBoxarts, sizeof(Texture2D), count, GameIdx, target);
    Order_Move(animScales, sizeof(float), count, GameIdx, target);
    GameIdx = target;
    gridLiftMoved = true;
}

/* First pressed direction (Right, Left, Down, Up) or -1. */
static int GridNavPressed(bool gpLeft, bool gpRight, bool gpUp, bool gpDown) {
    if (IsKeyPressed(KEY_RIGHT) || gpRight) return ORDER_NAV_RIGHT;
    if (IsKeyPressed(KEY_LEFT) || gpLeft) return ORDER_NAV_LEFT;
    if (IsKeyPressed(KEY_DOWN) || gpDown) return ORDER_NAV_DOWN;
    if (IsKeyPressed(KEY_UP) || gpUp) return ORDER_NAV_UP;
    return -1;
}

#include "sortpanel.h"

static bool HideFlip_Active(void)
{
    return hideFlipPhase != HIDEFLIP_NONE;
}

static void HideFlip_Begin(int idx)
{
    hideFlipPhase = HIDEFLIP_WAIT_DETAILS;
    hideFlipT = 0.0f;
    hideFlipIdx = idx;
    hideFlipKeep = idx;
    hideFlipApplied = false;
    hideCloseN = 0;
}

static void HideFlip_ApplyClose(void)
{
    static char titles[MAX_GAMES][SYSLIST_NAME];
    static Rectangle oldSlots[MAX_GAMES];
    int oldN, i, j, keep;
    float oldView;
    GridLayout old, neu;

    if (hideFlipApplied) return;
    keep = hideFlipKeep;
    old = GetGridLayout();
    oldView = viewportY;
    oldN = ActiveGameCount();
    if (oldN > MAX_GAMES) oldN = MAX_GAMES;
    for (i = 0; i < oldN; i++) {
        const char *title = ActiveGames()[i].title;
        snprintf(titles[i], sizeof titles[i], "%s", title ? title : "");
        oldSlots[i] = old.items[i];
    }
    SortPanel_Apply(currentSystem, sortMode[currentSystem], true);
    GameIdx = Hide_Clamp(keep, ActiveGameCount());
    hideFlipApplied = true;

    neu = GetGridLayout();
    hideCloseN = ActiveGameCount();
    if (hideCloseN > MAX_GAMES) hideCloseN = MAX_GAMES;
    for (i = 0; i < hideCloseN; i++) {
        const char *title = ActiveGames()[i].title;
        hideTo[i] = neu.items[i];
        hideFrom[i] = hideTo[i];
        if (!title) continue;
        for (j = 0; j < oldN; j++) {
            if (j == hideFlipIdx) continue;
            if (titles[j][0] && strcmp(titles[j], title) == 0) {
                hideFrom[i] = oldSlots[j];
                break;
            }
        }
    }
    hideFromViewY = oldView;
    hideToViewY = GridClampViewportY(&neu,
        GridTargetViewportY(&neu, GameIdx, hideCloseN, oldView), hideCloseN);
    targetViewportY = hideToViewY;
    viewportSlideT = 1.0f;
    viewportY = hideFromViewY;
}

static void HideFlip_Finish(void)
{
    if (hideFlipPhase == HIDEFLIP_NONE) return;
    HideFlip_ApplyClose();
    hideFlipPhase = HIDEFLIP_NONE;
    hideFlipT = 0.0f;
    hideFlipIdx = -1;
    viewportY = hideToViewY;
    targetViewportY = hideToViewY;
    viewportSlideT = 1.0f;
}

static void HideFlip_Update(float dt)
{
    if (hideFlipPhase == HIDEFLIP_NONE) return;
    if (hideFlipPhase == HIDEFLIP_WAIT_DETAILS) {
        if (detailsT > 0.0f) return;
        hideFlipPhase = HIDEFLIP_FLIP;
        hideFlipT = 0.0f;
        Sfx_Play(SFX_NAVIGATE);
        return;
    }
    if (hideFlipPhase == HIDEFLIP_FLIP) {
        hideFlipT += dt;
        if (!HideAnim_CoverVisible(hideFlipT)) {
            HideFlip_ApplyClose();
            if (hideCloseN <= 0) {
                HideFlip_Finish();
                return;
            }
            hideFlipPhase = HIDEFLIP_CLOSE;
            hideFlipT = 0.0f;
        }
        return;
    }
    if (hideFlipPhase == HIDEFLIP_CLOSE) {
        hideFlipT += dt;
        viewportY = HideAnim_Lerp(hideFromViewY, hideToViewY,
                                  HideAnim_CloseEase(hideFlipT));
        if (hideFlipT >= HIDEANIM_CLOSE_SEC) HideFlip_Finish();
    }
}

#include "details_ui.h"


#include "statuspanel.h"

#include "gamelaunch.h"

/* Moves along the home row's installed systems (systems[]). */
static void SelectSystem(int direction) {
    int next = currentSystem + direction;
    if (HomeCount() == 0) return;
    if (currentSystem < 0 || currentSystem >= HomeCount()) { currentSystem = 0; return; }
    if (next >= 0 && next < HomeCount()) {
        currentSystem = next;
        Sfx_Play(SFX_NAVIGATE);
    } else {
        HomeAnim_Nudge(direction);
        Sfx_Play(SFX_EDGE);
    }
}

/* Unload large frontend images once a game is running, keeping the current
 * cover so the return-card animation still has art. Reload starts the moment
 * the user presses the button to leave, during the exit animation: the
 * visible screen first, then the first and last screens, then the middle. */
static bool frontendArtsParked = false;
static bool menuArtsParked = false;

/* System-card textures only: a system's games (System_Prepare) are built once and stay. */
static void FrontendArts_ReloadPlatforms(void)
{
    PlatformArts_Load();
}

static void FrontendArts_Unload(int keepIdx)
{
    CoverLoader_Stop();
    for (int i = 0; i < MAX_GAMES; i++) {
        if (i != keepIdx) UnloadBoxart(i);
    }
    UnloadSystems();
    menuArtsParked = true;
    RetroShots_Unload();
    SortPanel_Unload();
    SidebarIcons_Unload();
    UnloadBlurResources();
    frontendArtsParked = true;
    CoverReload_Stamp("unload");
}

static void FrontendArts_Reload(void)
{
    if (!frontendArtsParked) return;
    /* System-card art stays parked while the games grid is showing; it is
     * reloaded only when returning to the main menu (MenuArts_Reload). */
    coverReloadVisibleLogged = false;
    MosaicBlur_HoldEnd();
    mosaicRevealWait = true;
    CoverReload_Stamp("reveal-wait");
    CoverLoader_Start();
    frontendArtsParked = false;
    CoverReload_Stamp("reload-start");
}

/* Main-menu system-card textures (PlatformEntry.texture). Unloaded once the
 * enter-a-system animation has finished and the games grid is showing. */
static void MenuArts_Unload(void)
{
    if (menuArtsParked) return;
    UnloadSystems();
    menuArtsParked = true;
}

static void MenuArts_Reload(void)
{
    if (!menuArtsParked) return;
    FrontendArts_ReloadPlatforms();
    menuArtsParked = false;
}

static bool MenuArts_Ready(void)
{
    return !menuArtsParked;
}

#include "transitions.h"

#include "home_ui.h"
#include "album_ui.h"

// ====================== MAIN PROGRAM ======================

/* The window must land on a real monitor. On some X11 setups raylib/GLFW
 * centres it on a monitor rectangle that is not on the visible display (seen at
 * -3840+0 on a single 1920x1080 screen). If the window is not on a monitor,
 * centre it on the primary (or first usable) one. Returns 1 if it moved it. */
static int Window_EnsureOnScreen(void)
{
    int n = GetMonitorCount();
    Vector2 wp = GetWindowPosition();
    int ww = GetScreenWidth(), wh = GetScreenHeight();
    int cx = (int)wp.x + ww / 2, cy = (int)wp.y + wh / 2;
    int best = -1;
    if (n <= 0) {
        if (wp.x < -ww / 2 || wp.y < -wh / 2) { SetWindowPosition(0, 0); return 1; }
        return 0;
    }
    for (int m = 0; m < n; m++) {
        Vector2 mp = GetMonitorPosition(m);
        int mw = GetMonitorWidth(m), mh = GetMonitorHeight(m);
        if (mw <= 0 || mh <= 0) continue;
        if (cx >= (int)mp.x && cx < (int)mp.x + mw && cy >= (int)mp.y && cy < (int)mp.y + mh)
            return 0;   /* already on a monitor */
        if (best < 0) best = m;   /* monitor 0 is GLFW's primary */
    }
    if (best < 0) { SetWindowPosition(0, 0); return 1; }
    {
        Vector2 mp = GetMonitorPosition(best);
        int mw = GetMonitorWidth(best), mh = GetMonitorHeight(best);
        int x = (int)mp.x + (mw - ww) / 2, y = (int)mp.y + (mh - wh) / 2;
        if (x < (int)mp.x) x = (int)mp.x;
        if (y < (int)mp.y) y = (int)mp.y;
        SetWindowPosition(x, y);
    }
    return 1;
}

/* Borderless fullscreen at the current monitor's resolution: the window takes the monitor's size. */
static void Window_FitMonitor(void)
{
    if (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) return;
    ToggleBorderlessWindowed();
}

/* F11: leave borderless fullscreen for a resizable window, or go back to it. */
static void Window_FullscreenKey(void)
{
    if (!IsKeyPressed(KEY_F11)) return;
    if (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) {
        int m = GetCurrentMonitor();
        ToggleBorderlessWindowed();
        SetWindowSize(GetMonitorWidth(m) * 3 / 4, GetMonitorHeight(m) * 3 / 4);
        Window_EnsureOnScreen();
    } else {
        Window_FitMonitor();
    }
}

/* The Suspend Menu -> Rewind half of the handoff: ZL / Backspace / the N64 Star button, pressed on the top
 * level of the open menu (never from CRT Effect, port settings or the save slots), closes the menu like
 * Continue and opens the rewind screen, with the game paused and silent all the way. A press that was
 * already held when the menu opened waits for its release. */
static void RewindMenuHandoff(bool menuUp, bool zl)
{
    static bool prev = true;
    bool now = zl || IsKeyDown(KEY_BACKSPACE);
    if (!menuUp) { prev = true; return; }
    if (now && !prev && Embed_RewindHandoffReady() && Rewind_RequestOpen()) Embed_CloseMenuForRewind();
    prev = now;
}

#include "fonts.h"

/* One frame's menu input from the nav pad (Ctl_NavOnce edges, see main). */
typedef struct { bool gp, left, right, up, down, confirm, back; } NavInput;

#ifndef _WIN32
/* Quit signals end the main loop; SIGUSR1 / SIGUSR2 are the external menu and Home requests. */
static void Signals_Install(void)
{
    {   /* SIGTERM / SIGHUP / SIGINT end NSO like its own Close: the main loop stops and the cleanup after it
         * closes a running game, so no emulator is left behind */
        struct sigaction quitAction = { 0 };
        quitAction.sa_handler = NsoQuitSignal;
        sigemptyset(&quitAction.sa_mask);
        sigaction(SIGTERM, &quitAction, NULL);
        sigaction(SIGHUP, &quitAction, NULL);
        sigaction(SIGINT, &quitAction, NULL);
    }
    struct sigaction externalMenuAction = { 0 };
    externalMenuAction.sa_handler = NsoExternalMenuSignal;
    sigemptyset(&externalMenuAction.sa_mask);
    sigaction(SIGUSR1, &externalMenuAction, NULL);
    struct sigaction externalHomeAction = { 0 };
    externalHomeAction.sa_handler = NsoExternalHomeSignal;
    sigemptyset(&externalHomeAction.sa_mask);
    sigaction(SIGUSR2, &externalHomeAction, NULL);
}
#endif

/* Debug hooks driven by environment variables (focus, open screens, auto select / launch). */
static void Debug_EnvHooks(void)
{
    /* Debug: NSO_SCREENSHOT=<path> focuses the dock (download icon) after
     * the intro fade; the capture itself happens just before EndDrawing. */
    if (getenv("NSO_SCREENSHOT") && getenv("NSO_SCREENSHOT")[0]
        && currentState == SYSTEMS && introFrames >= INTRO_FRAMES && menuBarFocus < 0 && !getenv("NSO_HOME_FOCUS")) {
        menuBarFocus = 0;
    }
    {   /* Debug: NSO_HOME_FOCUS=<n> focuses system tile n, bar:<i> dock icon i, after the intro (home captures) */
        static bool homeAuto = false;
        const char *hf = getenv("NSO_HOME_FOCUS");
        if (hf && hf[0] && !homeAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES) {
            homeAuto = true;
            if (strncmp(hf, "bar:", 4) == 0) {
                int b = atoi(hf + 4);
                if (b >= 0 && b < MENU_BAR_ICON_COUNT) menuBarFocus = b;
            } else {
                int n = atoi(hf);
                if (n >= 0 && n < systemCount) { menuBarFocus = -1; currentSystem = n; }
            }
        }
    }
    {   /* Debug: NSO_OPEN_CONTROLLERS=bar focuses the dock's controller icon after the intro;
         * 1 / grip / search / map / teach open the Controllers screen (on that view) */
        static bool ctlAuto = false;
        const char *oc = getenv("NSO_OPEN_CONTROLLERS");
        if (oc && oc[0] && !ctlAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES) {
            ctlAuto = true;
            menuBarFocus = MENU_BAR_CTL;
            if (strcmp(oc, "bar") != 0) {
                Ctl_Open();
                if (strcmp(oc, "grip") == 0) { ctlView = CTL_VIEW_GRIP; ctlGripNext = 1; }
                else if (strcmp(oc, "search") == 0) { ctlRow = CTL_ROW_SEARCH; ctlView = CTL_VIEW_BT; Ctl_BtStart(); }
                else if (strcmp(oc, "map") == 0) { ctlRow = CTL_ROW_MAPPING; ctlView = CTL_VIEW_MAP; }
                else if (strcmp(oc, "teach") == 0) { int pads[CTL_PADS]; ctlRow = CTL_ROW_MAPPING; if (Ctl_Pads(pads) > 0) { Ctl_Rescan(); Ctl_TeachStart(pads[0]); } }
                /* NSO_CTL_DOWN=n: n Down presses once open (the clamp and the scrolling) */
                for (int n = 0, dn = getenv("NSO_CTL_DOWN") ? atoi(getenv("NSO_CTL_DOWN")) : 0; n < dn; n++)
                    Ctl_Input(false, true, false, false, false, false);
            }
        }
    }

    {   /* Debug: NSO_OPEN_DOWNLOADS=bar focuses the dock's cloud icon after the intro; 1 opens the
         * Downloads screen, detail its first system's page, run that page with its download started */
        static bool dlAuto = false;
        const char *od = getenv("NSO_OPEN_DOWNLOADS");
        if (od && od[0] && !dlAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES) {
            dlAuto = true;
            menuBarFocus = MENU_BAR_GET;
            if (strcmp(od, "bar") != 0) Downloads_Open();
            if (!strcmp(od, "detail") || !strcmp(od, "run")) Downloads_Input(false, false, false, false, true, false);
            if (!strcmp(od, "run")) Downloads_Input(false, false, false, false, true, false);
        }
    }

    {   /* Debug: NSO_OPEN_ALBUM=bar focuses the dock's Screenshots icon after the intro; 1 opens the
         * album, full opens it with its first screenshot full screen */
        static bool alAuto = false;
        const char *oa = getenv("NSO_OPEN_ALBUM");
        if (oa && oa[0] && !alAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES) {
            alAuto = true;
            menuBarFocus = MENU_BAR_SHOT;
            if (strcmp(oa, "bar") != 0) Album_Open();
            if (!strcmp(oa, "full")) Album_Input(false, false, false, false, true, false);
        }
    }

    {   /* Debug: NSO_OPEN_UPDATES=bar focuses the dock's Updates icon after the intro (when it shows);
         * install presses it as soon as an update is found (the install test) */
        static bool updAuto = false, updAutoInstall = false;
        const char *ou = getenv("NSO_OPEN_UPDATES");
        if (ou && ou[0] && !updAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES && MenuBar_Shown(MENU_BAR_DL)) {
            updAuto = true;
            menuBarFocus = MENU_BAR_DL;
        }
        if (ou && !strcmp(ou, "install") && !updAutoInstall && updState == UPD_AVAILABLE) {
            updAutoInstall = true;
            UpdateAll_Begin();
        }
    }

    /* Debug: NSO_AUTOSELECT=<system index> enters that system after 1.5s
     * (lets the splash be captured without a keyboard). */
    static bool autoSelected = false;
    const char *autoSel = getenv("NSO_AUTOSELECT");
    if (autoSel && !autoSelected && currentState == SYSTEMS && GetTime() > 1.5) {
        autoSelected = true;
        int idx = atoi(autoSel);
        if (idx >= 0 && idx < systemCount) currentSystem = idx;
        Sfx_Play(SFX_CLICK);
        StartEnterMosaic();
    }

    /* Debug: NSO_AUTOLAUNCH=<seconds> (with NSO_AUTOSELECT) opens the grid's first game that long
     * after start, as A does (tools/perfgate: no key presses on the user's display). */
    static bool autoLaunched = false;
    const char *autoLaunch = getenv("NSO_AUTOLAUNCH");
    if (autoLaunch && !autoLaunched && currentState == MOSAIC && GetTime() > atof(autoLaunch)
        && ActiveGameCount() > 0) {
        int autoIdx = 0;
        const char *autoTitle = getenv("NSO_AUTOLAUNCH_TITLE");
        if (autoTitle && autoTitle[0]) {
            for (int k = 0; k < ActiveGameCount(); k++)
                if (ActiveGames()[k].title && strstr(ActiveGames()[k].title, autoTitle)) {
                    autoIdx = k;
                    break;
                }
            fprintf(stderr, "NSO_AUTOLAUNCH_TITLE=%s -> slot %d (%s)\n", autoTitle, autoIdx, ActiveGames()[autoIdx].title);
        }
        if (GameIsLaunchable(&ActiveGames()[autoIdx])) {
            autoLaunched = true;
            GameIdx = autoIdx;
            isLaunching = true;
            launchingGameIdx = GameIdx;
            currentState = LAUNCHING;
            GameEnter_Begin();
        }
    }

    /* Debug: NSO_PORTBUILD=<id> starts that port's get/build job at once (scripted runs). */
    static bool portStarted = false;
    const char *portBuild = getenv("NSO_PORTBUILD");
    if (portBuild && !portStarted) {
        portStarted = true;
        for (int k = 0; k < port_asset_count; k++)
            if (strcmp(port_assets[k].id, portBuild) == 0) PortGet_Start(&port_assets[k]);
    }
}

/* Systems menu input: the Updates / Controllers screens and the power dialog take it first, then the
 * card row and the dock. */
static void HandleSystemsInput(const NavInput *in, bool canNavigate, bool overlayConsumedConfirm)
{
    bool gpLeft = in->left, gpRight = in->right, gpUp = in->up, gpDown = in->down;
    bool gpConfirm = in->confirm, gpBack = in->back;
    if (liveConfirm == 2) {
        if (!live.parked) {
            liveConfirm = 0;
            liveConfirmT = 0.0f;
            return;
        }
        /* This dialog is itself an overlay, which disables background
         * navigation (canNavigate); it still needs its own input. */
        if (!overlayConsumedConfirm && !isLaunching && !Live_Busy()
            && !GameExitActive() && !GameEnterActive()) {
            Live_ConfirmInput(gpLeft, gpRight, gpConfirm, gpBack);
        }
        return;
    }
    /* KEY_END leaves NSO only from this menu (not in-game). */
    if (canNavigate && !Home_XFadeActive() && !Home_InGame()
        && IsKeyPressed(KEY_END)) {
        nsoQuit = true;
        return;
    }
    if (musicUi.open) {
        Music_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                    IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                    IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (modesUi.open) {
        Modes_ScreenInput(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                          IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                          IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (albumOpen) {
        Album_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                    IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                    IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (dlOpen) {
        Downloads_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                        IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                        IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (HomeCount() == 0 && menuBarFocus < 0) menuBarFocus = MenuBar_First();   /* nothing installed: the dock has focus */
    if (ctlOpen) {
        Ctl_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                  IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                  IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (powerDialogOpen) {
        bool up = IsKeyPressed(KEY_UP) || gpUp;
        bool down = IsKeyPressed(KEY_DOWN) || gpDown;
        bool ok = IsKeyPressed(KEY_A) || gpConfirm;
        bool back = IsKeyPressed(KEY_B) || gpBack;
        if (up && powerDialogRow > 0) { powerDialogRow--; Sfx_Play(SFX_NAVIGATE); }
        if (down && powerDialogRow < 2) { powerDialogRow++; Sfx_Play(SFX_NAVIGATE); }
        if (back) { powerDialogOpen = false; Sfx_Play(SFX_CLICK); }
        else if (ok) {
            Sfx_Play(SFX_CLICK);
            if (powerDialogRow == 0) Power_ShutDown();
            else if (powerDialogRow == 1) nsoQuit = true;
            powerDialogOpen = false;
        }
        return;
    }
    /* X on the system whose game is parked in the background closes that game. */
    if (canNavigate && menuBarFocus < 0 && live.parked && currentSystem == live.sys
        && (IsKeyPressed(KEY_X) || padCUp
            || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X)))) {
        Live_Close();
        Sfx_Play(SFX_CLICK);
        return;
    }
    if (canNavigate && menuBarFocus < 0 && HomeCount() > 0) {
        if (IsKeyPressed(KEY_LEFT) || gpLeft) {
            SelectSystem(-1);
        }
        if (IsKeyPressed(KEY_RIGHT) || gpRight) {
            SelectSystem(1);
        }
    }
    if (canNavigate && menuBarFocus >= 0) {
        if ((IsKeyPressed(KEY_LEFT) || gpLeft) && menuBarFocus > 0) {
            menuBarFocus = MenuBar_Step(menuBarFocus, -1);
            Sfx_Play(SFX_NAVIGATE);
        }
        if ((IsKeyPressed(KEY_RIGHT) || gpRight) && menuBarFocus < MENU_BAR_ICON_COUNT - 1) {
            menuBarFocus = MenuBar_Step(menuBarFocus, 1);
            Sfx_Play(SFX_NAVIGATE);
        }
    }
    if (canNavigate && (IsKeyPressed(KEY_DOWN) || gpDown) && menuBarFocus < 0) {
        menuBarFocus = MenuBar_First();
        Sfx_Play(SFX_NAVIGATE);
    }
    if (canNavigate && (IsKeyPressed(KEY_UP) || gpUp) && menuBarFocus >= 0 && HomeCount() > 0) {
        menuBarFocus = -1;
        Sfx_Play(SFX_NAVIGATE);
    }

    if (canNavigate && !overlayConsumedConfirm) {
        bool ok = IsKeyPressed(KEY_A) || gpConfirm;
        bool okBar = ok;
        if (menuBarFocus == MENU_BAR_DL && okBar) {
            UpdateAll_Begin();   /* updates everything installed (downloads_ui.h) */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_GET && okBar) {
            Downloads_Open();   /* the Downloads screen (downloads_ui.h) */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_SHOT && okBar) {
            Album_Open();   /* the Screenshots album (album_ui.h) */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_CTL && okBar) {
            Ctl_Open();
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_MUS && okBar) {
            Music_Open();         /* the Music player (music_ui.h) */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_SET && okBar) {
            Modes_OpenScreen();   /* the Settings screen (modes_ui.h) */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus == MENU_BAR_PWR && okBar) {
            powerDialogOpen = true;
            powerDialogRow = 2;   /* Cancel */
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus < 0 && ok && HomeCount() > 0 && live.parked && currentSystem != live.sys) {
            liveConfirm = 2;
            liveConfirmSel = 0;
            liveConfirmSystem = currentSystem;
            liveConfirmT = 1.0f;
            Sfx_Play(SFX_CLICK);
        } else if (menuBarFocus < 0 && ok && HomeCount() > 0) {
            HomeAnim_Press();
            Sfx_Play(SFX_CLICK);   /* the selection; the system's jingle follows the transition */
            StartEnterMosaic();
        }
    }
}

/* Games grid input: open overlays (sort, status, details, move mode) take it first, then the grid. */
static void HandleMosaicInput(const NavInput *in, bool canNavigate, bool overlayConsumedConfirm, int gameCount,
                              const GridLayout *grid)
{
    bool gp = in->gp, gpLeft = in->left, gpRight = in->right, gpUp = in->up, gpDown = in->down;
    bool gpConfirm = in->confirm, gpBack = in->back;
    /* Enter-games-menu animation (tile delay+grow after the
     * slide): no games-menu input until it has finished. */
    if (mosaicIntroPhase != MOSAIC_INTRO_NONE) return;
    bool mosaicIdle = liveConfirm == 0 && !Live_Busy()
        && !GameExitActive() && !GameEnterActive()
        && !SortPanel_Active()
        && !sidebar.open && !sidebar.expandPending && !sidebar.closing
        && sbWidthPhase == SB_WIDTH_IDLE && !gridLifted
        && !statusOpen && statusT <= 0.0f
        && !detailsOpen && detailsT <= 0.0f
        && !HideFlip_Active();
    SortY_Update(canNavigate && mosaicIdle,
                 canNavigate && mosaicIdle && gameCount > 0 && GameIdx < gameCount);
    if (modesUi.confirm) {
        Modes_ConfirmInput(IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                           IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (modesUi.open) {
        Modes_ScreenInput(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                          IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                          IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
        return;
    }
    if (mosaicIdle && modes.borrowOn && !Modes_Borrowed() && Modes_SelectPressed()) {
        Modes_GridSelect();
        return;
    }
    if (liveConfirm != 0) {
        Live_ConfirmInput(gpLeft || IsKeyPressed(KEY_UP), gpRight || IsKeyPressed(KEY_DOWN), gpConfirm, gpBack);
        return;
    }
    if (Live_Busy()) return;
    if (GameExitActive() || GameEnterActive()) return;

    if (SortPanel_Active()) {
        SortPanel_Input(gpUp, gpDown, gpConfirm, gpBack);
        return;
    }

    /* C-Left on the pad: shrink selection, then expand full menu (no Select). */
    if (canNavigate && mosaicIdle && padCLeft) {
        RequestSidebarExpand();
        return;
    }

    if (sidebar.open || sidebar.expandPending || sidebar.closing
        || sbWidthPhase != SB_WIDTH_IDLE) {
        return;
    }

    if (statusOpen || statusT > 0.0f) {
        Status_HandleInput(gpUp, gpDown, gpBack, gpConfirm, gpLeft, gpRight);
        return;
    }

    if (detailsOpen || detailsT > 0.0f) {
        Details_HandleInput(gpBack, gpLeft, gpRight);
        return;
    }

    /* Move mode (Y tap): arrows move the lifted game; A confirms
     * and saves, B puts it back where it was (no save); Y ignored. */
    if (gridLifted) {
        if (GameIdx >= gameCount) {
            gridLifted = false;
            gridLiftMoved = false;
            return;
        }
        if (IsKeyPressed(KEY_A) || gpConfirm) {
            gridLifted = false;
            if (gridLiftMoved) { Order_SaveActive(); SortPanel_SetCustom(); }
            gridLiftMoved = false;
            return;
        }
        if (IsKeyPressed(KEY_B) || gpBack) {
            /* Only the lifted game moved, so moving it back restores
             * the order exactly. */
            if (gridLiftFrom >= 0 && gridLiftFrom < gameCount) Grid_MoveLifted(gridLiftFrom);
            gridLifted = false;
            gridLiftMoved = false;
            return;
        }
        int dir = GridNavPressed(gpLeft, gpRight, gpUp, gpDown);
        if (dir >= 0) {
            int next = GridNavigate(grid, GameIdx, gameCount, (OrderNav)dir);
            if (next != GameIdx) Sfx_Play(SFX_NAVIGATE);
            else if (grid && GameIdx >= 0 && GameIdx < gameCount) Sfx_Play(SFX_EDGE);
            Grid_MoveLifted(next);
        }
        return;
    }

    /* Keyboard Y / gamepad Y / C-Down: hold (SortY_Update)
     * opens the sort panel; C-Right does not. */

    /* S: port status overlay. */
    if (canNavigate && !gridLifted && IsKeyPressed(KEY_S)) {
        Status_Open();
        return;
    }

    bool onGame = canNavigate && gameCount > 0 && GameIdx < gameCount;
    /* Keyboard Y is SortY_Update (hold = sort, tap = Move). */

    /* Keyboard X / gamepad X / C-Up: details panel. */
    if (onGame && (IsKeyPressed(KEY_X) || padCUp || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X)))) {
        Details_Open();
        return;
    }

    /* Left on the leftmost tile of any row (or on an empty grid)
     * opens the sidebar, as on the original NSO. */
    bool onRowStart = gameCount == 0
        || (GameIdx >= 0 && GameIdx < gameCount
            && (GameIdx == 0 || grid->itemRows[GameIdx] != grid->itemRows[GameIdx - 1]));
    if (canNavigate && mosaicIdle && onRowStart
        && GridNavPressed(gpLeft, gpRight, gpUp, gpDown) == ORDER_NAV_LEFT) {
        RequestSidebarExpand();
        return;
    }

    if (gameCount > 0) {
        int dir = GridNavPressed(gpLeft, gpRight, gpUp, gpDown);
        if (dir >= 0) {
            int next = GridNavigate(grid, GameIdx, gameCount, (OrderNav)dir);
            if (next != GameIdx) Sfx_Play(SFX_NAVIGATE);
            else if (canNavigate && grid && GameIdx >= 0 && GameIdx < gameCount) Sfx_Play(SFX_EDGE);
            GameIdx = next;
        }
    }

    if (!overlayConsumedConfirm && liveConfirm == 0
        && (IsKeyPressed(KEY_A) || gpConfirm)) {
        if (gameCount > 0 && GameIdx < gameCount
            && CoverReveal_OnConfirm(GameIdx)) {
            /* First A on a newly installed, not yet revealed NEW tile
             * only plays the flip; the next A opens the game. */
        } else if (gameCount > 0 && GameIdx < gameCount) {
            if (GameIsLaunchable(&ActiveGames()[GameIdx])
                && !Modes_Allows(currentSystem, &ActiveGames()[GameIdx])) {
                Notify_Show(Modes_BlockText(Modes_BlockOf(currentSystem, &ActiveGames()[GameIdx])), (Texture2D){ 0 }, false);
            } else if (GameIsLaunchable(&ActiveGames()[GameIdx])) {
                if (live.parked && !Live_IsSame(currentSystem, GameIdx)) {
                    Sfx_Play(SFX_CLICK);
                    liveConfirm = 1;
                    liveConfirmSel = 0;
                    liveConfirmGame = GameIdx;
                    liveConfirmT = 0.0f;
                } else {
                    isLaunching = true;
                    launchingGameIdx = GameIdx;
                    currentState = LAUNCHING;
                    GameEnter_Begin();
                }
            }
        }
    }

    if (canNavigate && (IsKeyPressed(KEY_B) || gpBack)) {
        RequestLeaveMosaic();
    }
}

/* The current screen, between BeginDrawing and the notices drawn over it. */
static void DrawScreen(Font font, Color Mosaicbg, bool gridHold, bool gameOwnsScreen, bool externalResumeAfterFrame)
{
    if (trans.sliding) {
        SlideEffect(Mosaicbg, font);
    } else if (currentState == SYSTEMS) {
        if (Home_XFadeActive() || home.applyAfterFrame || home.resumeAfterFrame) {
            Home_DrawXFade(Home_XFadeActive() ? Home_MenuAlpha() : 0.0f);
        } else {
            DrawSystemMenu(0.0f);
            if (introOpacity > 0.0f) {
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                              Fade(BLACK, introOpacity));
            }
        }
        if (liveConfirm == 2) Live_ConfirmDraw(font);
    } else if (currentState == SPLASH) {
        DrawEnterTransition();
    } else if (currentState == EMBED) {
        const char *const text[EMBED_TXT_COUNT] = { T(S_EMB_CONTINUE), T(S_EMB_LOAD), T(S_EMB_SAVE),
            T(S_EMB_RESTART), T(S_EMB_CRT), T(Embed_PortsetTitle()), T(S_PC_ENTRY), T(S_EMB_QUIT), T(S_EMB_SLOT), T(S_EMB_NODATA), T(S_EMB_DATE),
            T(S_EMB_LOADING),
            T(S_CRT_GAMMA), T(S_CRT_MGAMMA), T(S_CRT_OVERSCAN), T(S_CRT_SAT), T(S_CRT_CURV), T(S_CRT_DIST),
            T(S_CRT_ANGLE), T(S_CRT_ASPECT), T(S_CRT_CORNER), T(S_CRT_CSMOOTH), T(S_CRT_HALATION),
            T(S_CRT_FILMIC), T(S_CRT_RESET), T(S_PORTSET_ON), T(S_PORTSET_OFF), T(S_EMB_CRT_NEXT) };
        if (Embed_MenuOpacity() > 0.0f) EnsureBlurResources(GetScreenWidth(), GetScreenHeight());
        if (Rewind_IsLocal() && Rewind_HidesGame()) ClearBackground(BLACK);   /* the rewind screen draws it */
        else Embed_Draw(font, ActiveEmbedScreen(), text, blurShaderOk ? blurShader : (Shader){ 0 }, blurDirLoc);
        if (Embed_PadOpen()) PadGame_Draw(font, Embed_MenuOpacity());
        if (Rewind_IsLocal() && Embed_MenuOpacity() <= 0.0f)
            Rewind_Draw(font, T(S_RW_SUSPEND), T(S_RW_REWIND), T(S_RW_SELECT), T(S_RW_APPLY), T(S_RW_BACK));
        DrawInfoBarEx(font, padOpen && Embed_PadOpen() ? PadUi_BarText()
                      : (Embed_CrtOpen() || Embed_PortSetOpen()) ? T(S_EMB_CRT_INFO) : T(S_SIDEBAR_INFO), Embed_MenuOpacity(), 0.0f);
        if (gameExitPhase == GAME_EXIT_FADE || gameExitPhase == GAME_EXIT_CLOSE)
            DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, gameExitT));
        if (gameEnterPhase == GAME_ENTER_START || gameEnterPhase == GAME_ENTER_FADE) {
            float a = (gameEnterPhase == GAME_ENTER_START) ? 1.0f : (1.0f - gameEnterT);
            DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, a));
        }
    } else if (currentState == MOSAIC || currentState == LAUNCHING) {
        if (home.resumeAfterFrame && home.underlay.id) {
            Home_DrawXFade(0.0f);
        } else
        /* A child already owns the screen: skip the grid (the black cover
         * plus Rewind_Draw are enough). Enter/leave still draw it when
         * gameOwnsScreen is false. */
        if (gameExitPhase == GAME_EXIT_CLOSE && !gameExitHandoff) {
            ClearBackground(BLACK);
        } else if (gameExitPhase == GAME_EXIT_CLOSE || gameExitPhase == GAME_EXIT_REVEAL) {
            DrawMosaic(Mosaicbg, font);
            Details_Draw(font);
            Status_Draw(font);
            float shrink = (gameExitPhase == GAME_EXIT_REVEAL) ? gameExitT : 0.0f;
            Rectangle full = { 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() };
            DrawRectangleRec(Embed_ZoomRect(SelectedCardRect(1.0f), full, 1.0f - shrink), BLACK);
        } else if (gameEnterPhase == GAME_ENTER_GROW) {
            DrawMosaic(Mosaicbg, font);
            Details_Draw(font);
            Status_Draw(font);
            Rectangle full = { 0, 0, (float)GetScreenWidth(), (float)GetScreenHeight() };
            DrawRectangleRec(Embed_ZoomRect(SelectedCardRect(animScales[GameIdx]), full, gameEnterT), BLACK);
        } else if (gameEnterPhase == GAME_ENTER_START || gameEnterPhase == GAME_ENTER_FADE) {
            ClearBackground(BLACK);
            if (gameEnterPhase == GAME_ENTER_FADE && gameEnterFailed) {
                DrawMosaic(Mosaicbg, font);
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                              Fade(BLACK, 1.0f - gameEnterT));
            }
        } else if (gridHold) {
            if (mosaicBlurHeld) {
                /* Hide/filter re-list: keep the pre-toggle blur, not black. */
                DrawMosaic(Mosaicbg, font);
                Details_Draw(font);
                Status_Draw(font);
            } else {
                ClearBackground(BLACK);   /* the held frame: game / black, never empty slots */
            }
        } else if (!gameOwnsScreen) {
            DrawMosaic(Mosaicbg, font);
            Details_Draw(font);
            Status_Draw(font);
        }
        if (externalResumeAfterFrame)
            Embed_DrawExternalResumeFrame(ActiveEmbedScreen());
    }
}

/* Debug: NSO_SCREENSHOT=<path> saves a frame of the systems menu and quits. */
static void Debug_Screenshot(void)
{
    const char *shot = getenv("NSO_SCREENSHOT");
    if (shot && shot[0] && currentState == SYSTEMS && introFrames >= INTRO_FRAMES
        && (menuBarFocus == 0 || getenv("NSO_HOME_FOCUS")
            || (getenv("NSO_OPEN_CONTROLLERS") && menuBarFocus == MENU_BAR_CTL)
            || (getenv("NSO_OPEN_DOWNLOADS") && menuBarFocus == MENU_BAR_GET))) {
        static int shotFrames = 0;
        shotFrames++;
        if (ctlOpen && ctlView == CTL_VIEW_BT) Ctl_BtPoll();
        /* NSO_SCREENSHOT_FRAMES=<n>: after n frames instead (n=4: a screen mid-way through opening) */
        const char *sfr = getenv("NSO_SCREENSHOT_FRAMES");
        int shotAt = sfr && atoi(sfr) > 0 ? atoi(sfr)
                   : ctlOpen && ctlView == CTL_VIEW_BT ? 8 * FPS
                   : (ctlOpen || getenv("NSO_OPEN_UPDATES") || getenv("NSO_OPEN_DOWNLOADS") || getenv("NSO_HOME_FOCUS")) ? 2 * FPS : 2;
        if (shotFrames >= shotAt) {   /* a full frame is in the back buffer */
            rlDrawRenderBatchActive();   /* what is still batched (after an offscreen pass) */
            TakeScreenshot(shot);
            nsoQuit = true;
        }
    }
}

/* Work that waits for a swapped frame: overlay handoffs of game enter / exit and the Home return. */
static void AfterFrame_Handoffs(void)
{
    /* After a fully black host frame has been swapped, drop the X overlay
     * and start shrinking the GL black rectangle into the cover. */
    if (gameExitHandoff && gameExitPhase == GAME_EXIT_CLOSE) {
        Embed_ExitOverlayDestroy();
        gameExitHandoff = false;
        gameExitPhase = GAME_EXIT_REVEAL;
        gameExitT = 0.0f;
        BeginMosaicEnterIntro();
    }
    if (gameEnterHandoff && gameEnterPhase == GAME_ENTER_START) {
        gameEnterHandoff = false;
        gameEnterPhase = GAME_ENTER_FADE;
        gameEnterT = 0.0f;
    }

    Home_ParkAfterFrame();
    if (home.applyAfterFrame) {
        home.applyAfterFrame = false;
        Home_ApplyReturn();
        if (liveShowAfterFrame) {
            Embed_ShowExternalWindow(live.window);
            liveShowAfterFrame = false;
        }
        if (!home.resumeAfterFrame) Home_UnloadGfx();
    }
    if (home.resumeAfterFrame) {
        home.resumeAfterFrame = false;
        if (liveShowAfterFrame) {
            Embed_ShowExternalWindow(live.window);
            liveShowAfterFrame = false;
        }
        Home_UnloadGfx();
    }
    if (liveShowAfterFrame) {
        Embed_ShowExternalWindow(live.window);
        liveShowAfterFrame = false;
    }
}

/* After the main loop: games, workers and every loaded font / texture, then the window. */
static void App_Shutdown(Font font)
{
    GameEnter_Reset();
    GameExit_Reset();
    if (live.parked || Embed_IsActive() || NsoProcOk(gamePid)) Live_Close();
    else Embed_Stop();
    CoverLoader_Stop();
    CoverSize_Stop();
    for (int i = 0; i < port_asset_count && i < PG_MAX; i++)
        if (pgState[i] == PG_BUSY) atomic_store(&pgJob[i].cancel, true);
    UnloadAllBoxarts();
    if (enterLogoOk) UnloadFont(enterLogoFont);
    if (enterTextOk) UnloadFont(enterTextFont);
    UnloadFont(font);
    if (hintNerdLoaded) {
        UnloadFont(hintNerdFont);
        hintNerdFont = (Font){ 0 };
        hintNerdLoaded = false;
    }
    if (hintLetterFont.texture.id) {
        UnloadFont(hintLetterFont);
        hintLetterFont = (Font){ 0 };
        hintYNerdLoaded = false;
        hintXNerdLoaded = false;
        hintCNerdLoaded = false;
    }
    if (favNerdLoaded) {
        UnloadFont(favNerdFont);
        favNerdFont = (Font){ 0 };
        favNerdLoaded = false;
        hideNerdLoaded = false;
    }
    if (statusNerdLoaded) {
        UnloadFont(statusNerdFont);
        statusNerdFont = (Font){ 0 };
        statusNerdLoaded = false;
    }
    if (sbGearNerdLoaded) {
        UnloadFont(sbGearNerdFont);
        sbGearNerdFont = (Font){ 0 };
        sbGearNerdLoaded = false;
    }
    Ctl_BtStop();   /* discovery off, the BlueZ worker ended */
    Bz_Stop();
    if (menuBarFontLoaded) {
        UnloadFont(menuBarFont);
        menuBarFont = (Font){ 0 };
        menuBarFontLoaded = false;
    }
    MenuBarCursorTex_Unload();
    SysCursorTex_Unload();
    EnterFalloff_Unload();
    EnterGhost_Unload();
    PadUi_Unload();
    RetroShots_Unload();
    UnloadBlurResources();
    CrtGeom_Unload();
    SortPanel_Unload();
    SidebarIcons_Unload();
    Live_ConfirmArtUnload();
    UnloadSystems();
    Theme_Unload();
    Music_Close();
    Sfx_Shutdown();
    CloseWindow();
}

int main(int argc, char **argv) {
    nsoArgv = argv;
#ifndef _WIN32
    if (argc >= 3 && strcmp(argv[1], "--menu-launcher") == 0) {
        return NsoMenuLauncherMain(argc - 2, argv + 2);
    }
    {   /* one NSO at a time (instance.h) */
        char lockPath[256];
        long other = 0;
        NsoInstance_LockPath(lockPath, sizeof(lockPath));
        if (NsoInstance_Lock(lockPath, &other) == -1) {
            if (other > 0) fprintf(stderr, "NSO: already running (PID %ld)\n", other);
            else fprintf(stderr, "NSO: already running\n");
            return EXIT_SUCCESS;
        }
    }
    Signals_Install();
#endif
#ifdef NSO_RELEASE
    AssetPack_Install();
#endif
    if (!getenv("NSO_PERF_NOMSAA")) SetConfigFlags(FLAG_MSAA_4X_HINT);   /* tools/perfgate off-screen: software GL */
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);   /* free resize; the layout follows the window */
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "NSO");
    Window_EnsureOnScreen();
    Window_FitMonitor();   /* borderless fullscreen at the monitor's resolution; F11 leaves / returns */
    N64Pad_CButtonsHook = Ctl_PadUsesCButtons;   /* pads get their mappings from ctl_ui.h (Ctl_Tick) */
    SetWindowTitle("NSO");
    SetTargetFPS(FPS);

    const char *base = GetBaseDirectory();
    if (NsoChdir(base) != 0) {
        perror("Failed to chdir to base directory");
    }
    NsoEnsureShaderFile();
    Saves_CopyOldPerGame();   /* saves/<system>/<id> -> systems/<system>/<id>/saves (a copy) */
    Crtgeom_MovePerGame();    /* config/crtgeom/<system>/<slug>.cfg -> <game dir>/config/crtgeom.cfg */
    SysCfg_MovePerSystem();   /* config/<kind>-<system>.txt -> systems/<system>/config/<kind>.txt */
    Roms_MovePerSystem();     /* roms/<FOLDER> -> systems/<system>/roms */
    NsoConfig_ToRoot();       /* config/nso.cfg -> nso.cfg */
    {   /* the config layout: a key's owner file and the catalog's config files */
        char cfg[2112];
        Lang_ConfigPath(cfg, sizeof(cfg));
        Cfg_SetLayout(cfg, Cfg_LayoutOwner, Cfg_LayoutFiles);
    }
    NsoSplitConfig();         /* config/nso.cfg -> systems/<id>/config/ + <game>/config/ */
    Systems_Discover();   /* the installed systems under systems/, for the home row */
    SysMod_LoadAll();     /* their data descriptors (theme, music, pad art, audio adapter) */
    InitSystems();
    {
        char cfg[2112];
        Lang_ConfigPath(cfg, sizeof(cfg));
        Lang_Set(Lang_Load(cfg));
    }
    SysSettings_LoadAll();
    Modes_Load();
    Pad_LoadMaps();
    CoverReveal_LoadAll();
    SortPanel_LoadAll();
    Update_Start();


    int Count = 0;
    FontFile noto = FontFile_Open(FONT_NOTO);
    int *Codepoints = LoadCodepoints(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz"
        "0123456789"
        " .,!?()[]{}@'#-:/_+%&\"~*$=;<>|"
        "áàâãéêíóôõúçÁÂÃÉÊÍÓÔÕÚÇëË"
        "āēīōūÿäöüĀĒĪŌŪÄÖÜ"
        "×½²³☆‼—–′‹›"
        "🅐🅑🅧🅨",
        &Count
    );

    Font font = noto.data ? FontFile_Load(&noto, 36, Codepoints, Count) : GetFontDefault();
    FontFile_Close(&noto);
    if (Codepoints) UnloadCodepoints(Codepoints);

    SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
    slotFont = font;

    Fonts_LoadNerd(font);

    for (int i = 0; i < MAX_GAMES; i++) {
        gameBoxarts[i] = (Texture2D){0};
        animScales[i] = 1.0f;
    }

    Color Mosaicbg = GetColor(0x303030FF);

    bool externalResumeAfterFrame = false;
    bool lateInitDone = false;   /* what only games need waits for the first frame */
    int winFixFrames = 120;   /* a window manager may move the window right after it maps */
    while (!WindowShouldClose() && !nsoQuit && !nsoQuitSignal) {
        Window_FullscreenKey();
        if (winFixFrames > 0 && (--winFixFrames % 10) == 0) Window_EnsureOnScreen();

        N64Pad_Poll();   /* rumble devices */
        {   /* raw js controls: the controller map's js bindings also drive the menus */
            static double jsPadNextOpen = 0.0;
            if (GetTime() >= jsPadNextOpen) {
                jsPadNextOpen = GetTime() + 2.0;
                JsPad_Open();
            }
            JsPad_Update();
        }
        Ctl_Tick();   /* connected pads and their mappings, player order, the menu pad (ctl_ui.h) */
        if (currentState == EMBED) {   /* a controller that came or left mid-game takes / frees its player */
            int pads[4];
            Ctl_PlayerPads(pads);
            Embed_SetPlayerPads(pads);
        }
        bool gp = IsGamepadAvailable(nsoNavPad);
        static bool padWasAvail = false;
        static int padWasNav = 0;
        static double padSettleUntil = 0.0;
        static NsoPadAxisArm armLX, armLY, armRX, armRY;
        if (gp && padWasAvail && nsoNavPad != padWasNav && ctlNavByInput) {
            /* another connected pad took the menus with a press or push: that input counts at once */
            padWasNav = nsoNavPad;
            armLX = armLY = armRX = armRY = (NsoPadAxisArm){ .prev = 0.0f, .armed = true };
        } else if (gp != padWasAvail || nsoNavPad != padWasNav) {
            padWasNav = nsoNavPad;
            Nso_PadAxisArmReset(&armLX);
            Nso_PadAxisArmReset(&armLY);
            Nso_PadAxisArmReset(&armRX);
            Nso_PadAxisArmReset(&armRY);
            if (gp) padSettleUntil = GetTime() + (double)NSO_PAD_SETTLE_SEC;
            padWasAvail = gp;
        }
        bool gpReady = gp && GetTime() >= padSettleUntil;

        float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
        if (gp) {
            lx = GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_X);
            ly = GetGamepadAxisMovement(nsoNavPad, GAMEPAD_AXIS_LEFT_Y);
            N64Pad_RightAxes(nsoNavPad, &rx, &ry);
        }
        int eLX = Nso_PadAxisEdgeArmed(&armLX, lx);
        int eLY = Nso_PadAxisEdgeArmed(&armLY, ly);
        int eRX = Nso_PadAxisEdgeArmed(&armRX, rx);
        int eRY = Nso_PadAxisEdgeArmed(&armRY, ry);

        /* NSO's menus read one input on every screen, whatever system is selected: the nav pad as raylib
         * reads it (its mapping is built from the pad's capabilities and what Controllers > Map Controller
         * taught), and raw js for a pad raylib cannot read (ctl_ui.h). No per-system map takes part: those
         * hold the games' buttons, recorded on any pad. One press, one move. */
        bool gpLeft = Ctl_NavOnce(CTRL_NAV_LEFT, (gpReady && (IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || eLX < 0)));
        bool gpRight = Ctl_NavOnce(CTRL_NAV_RIGHT, (gpReady && (IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || eLX > 0)));
        bool gpUp = Ctl_NavOnce(CTRL_NAV_UP, (gpReady && (IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_UP) || eLY < 0)));
        bool gpDown = Ctl_NavOnce(CTRL_NAV_DOWN, (gpReady && (IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || eLY > 0)));
        bool gpConfirm = Ctl_NavOnce(CTRL_NAV_OK, (gpReady && Nso_PadConfirmPressed(nsoNavPad)) || Ctl_RawEdge(CTRL_NAV_START));
        /* Select opens the full sidebar; keep Back as B only (not Select). */
//        bool gpSelect = gpReady && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_MIDDLE_LEFT);
        bool gpBack = Ctl_NavOnce(CTRL_NAV_BACK, gpReady && Nso_PadBackPressed(nsoNavPad));
        if (getenv("NSO_PAD_LOG") && (gpLeft || gpRight || gpUp || gpDown || gpConfirm || gpBack))   /* debug: menu input */
            fprintf(stderr, "NSO: nav%s%s%s%s%s%s pad %d (%s)%s\n", gpUp ? " up" : "", gpDown ? " down" : "", gpLeft ? " left" : "",
                    gpRight ? " right" : "", gpConfirm ? " ok" : "", gpBack ? " back" : "", nsoNavPad,
                    IsGamepadAvailable(nsoNavPad) ? GetGamepadName(nsoNavPad) : "-", Ctl_RawEdge(CTRL_NAV_UP) || Ctl_RawEdge(CTRL_NAV_DOWN)
                    || Ctl_RawEdge(CTRL_NAV_LEFT) || Ctl_RawEdge(CTRL_NAV_RIGHT) || Ctl_RawEdge(CTRL_NAV_OK) || Ctl_RawEdge(CTRL_NAV_BACK) ? " raw js" : "");

        Home_Poll();

        padCUp = gpReady && eRY < 0;
        padCDown = gpReady && eRY > 0;
        padCDownHeld = gpReady && ry > NSO_PAD_DEADZONE;
        padCLeft = gpReady && eRX < 0;

        bool overlayConsumedConfirm = false;
        /* Returning to the grid: hold the previous (game / splash) frame until
         * the visible screen's covers are uploaded (no empty slots, no loading
         * screen). Only while mosaicRevealWait: browsing must not blank the grid. */
        if (mosaicRevealWait && CoverLoader_VisibleReady()) {
            mosaicRevealWait = false;
            MosaicBlur_HoldEnd();
            CoverReload_Stamp("reveal-ready");
        }
        bool gridHold = mosaicRevealWait && !CoverLoader_VisibleReady();
        bool canNavigate = !OverlayActive() && !isLaunching && !Live_Busy()
            && !trans.sliding && !gridHold && !GameExitActive() && !GameEnterActive();

        if (introFrames < INTRO_FRAMES) {
            introOpacity = 1.0f - ((float)introFrames / (float)INTRO_FRAMES);
            introFrames++;
        } else {
            introOpacity = 0.0f;
        }

        Debug_EnvHooks();

        if (waitingForGame && NsoProcOk(gamePid)) {
            if (NsoSpawnExited(&gamePid, NULL)) {
                if (currentState == EMBED) Embed_Stop();
                bool wasParked = live.parked && live.pid == gamePid;
                if (wasParked) Live_Clear();
                if (externalRestartOnExit && launchingGameIdx < ActiveGameCount()) {
                    externalRestartOnExit = false;
                    const GameEntry *restartGame = &ActiveGames()[launchingGameIdx];
                    gamePid = LaunchGame(restartGame);
                    if (NsoProcOk(gamePid)) {
                        waitingForGame = true;
                        externalQuitting = false;
                        currentState = MOSAIC;
                        if (!GameHasExternalMenu(restartGame)) MinimizeWindow();
                    } else {
                        waitingForGame = false;
                        RestoreWindow();
                        currentState = MOSAIC;
                        BeginMosaicEnterIntro();
                    }
                } else {
                    externalRestartOnExit = false;
                    waitingForGame = false;
                    RestoreWindow();
                    currentState = MOSAIC;
                    /* Same enter intro as systems → mosaic (delay, grow, then info fade);
                     * after a Quit the card-return animation already started it. */
                    if (!GameExitActive() && !GameEnterActive() && !externalQuitting && !wasParked) BeginMosaicEnterIntro();
                    if (gameExitPhase == GAME_EXIT_FADE) {
                        gameExitT = 1.0f;
                        gameExitPhase = GAME_EXIT_CLOSE;
                        Embed_ExitOverlaySet(1.0f);
                    }
                    if (GameEnterActive() && !wasParked) {
                        gameEnterFailed = true;
                        if (gameEnterPhase != GAME_ENTER_FADE) gameEnterT = 0.0f;
                        gameEnterPhase = GAME_ENTER_FADE;
                    }
                    externalQuitting = false;
                }
            }
        }
#ifndef _WIN32
        if (externalMenuSignal) {
            externalMenuSignal = 0;
            if (Live_Busy() && currentState != EMBED && launchingGameIdx < ActiveGameCount()) {
                const GameEntry *runningGame = &ActiveGames()[launchingGameIdx];
                if (GameHasExternalMenu(runningGame)) {
                    char menuDir[1200];
                    unsigned long childWindow = 0;
                    if (GameMenuDirectory(menuDir, sizeof(menuDir), runningGame)) {
                        childWindow = Embed_MenuWindowId(menuDir);
                        Rewind_Reset();   /* the window must be showing when its frame is captured */
                        Embed_UseMenuPadMap();   /* the hosted game's controller map drives this menu too */
                        if (Embed_StartExternal(menuDir, childWindow, runningGame->externalSlots)) {
                            Embed_SetPadItem(SysMod_Controller(systems[currentSystem].platform->id) && GameHasPadOverride(runningGame));
                            currentState = EMBED;
                            RestoreWindow();
                        }
                    }
                }
            }
        }
#endif

#ifndef _WIN32
        /* Generic child launchers own the game process and translate the
         * Guide request into a pause plus a signal back to the host. */
        if (Live_Busy() && currentState != EMBED && launchingGameIdx < ActiveGameCount()) {
            const GameEntry *runningGame = &ActiveGames()[launchingGameIdx];
            bool menuPressed = Ctl_GuidePressed(IsKeyPressed(KEY_END)
                || (IsGamepadAvailable(nsoNavPad)
                    && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_MIDDLE)));
            if (GameUsesMenuLauncher(runningGame) && menuPressed && NsoProcOk(gamePid))
                kill(gamePid, SIGUSR1);
        }
#endif

        int gameCount = ActiveGameCount();
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;
        SystemRow_Update(dt);
        HomeAnim_Update(dt);
        HideFlip_Update(dt);
        CoverReveal_Update(dt);
        gameCount = ActiveGameCount();
        if (HideFlip_Active()) canNavigate = false;
        Pad_Update(dt);
#ifndef _WIN32
        if (currentState != EMBED) {   /* a finished port install relists its folder: not on a game's frames */
            PortGet_Poll();
            Downloads_Poll();
        }
        if (Rewind_IsLocal()) {   /* an in-process game: its own history (embed.h) */
            if (!Embed_IsActive()) Rewind_End();
            else {
                bool inGame = currentState == EMBED && !Embed_IsParked() && !Embed_IsLeaving()
                              && Embed_MenuOpacity() <= 0.0f && !GameExitActive();
                bool pad = IsGamepadAvailable(nsoNavPad);
                bool zl = pad && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
                bool zr = pad && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_RIGHT_TRIGGER_2);
                bool menuUp = currentState == EMBED && !Embed_IsParked() && !Embed_IsLeaving()
                              && Embed_RewindHandoffReady();
                if (rewindN64) {   /* N64: Z (ZL) is the game's; the Star button taught in Button Mapping rewinds */
                    zl = false;
                    if (inGame || menuUp) {
                        rewindJsT -= dt;
                        if (rewindJsT <= 0.0f) { rewindJsT = 2.0f; JsPad_Open(); }   /* plugged in later too */
                        JsPad_Update();
                        zl = Ctl_StarDown();
                    } else rewindJsT = 0.0f;
                }
                Rewind_Frame(dt, inGame, zl, zr, pad && IsGamepadButtonDown(nsoNavPad, NSO_BTN_A),
                             pad && IsGamepadButtonDown(nsoNavPad, NSO_BTN_B), RewindPadDir(pad, -1), RewindPadDir(pad, 1));
                if (Rewind_MenuTap() && inGame) Embed_OpenMenu();
                RewindMenuHandoff(menuUp, zl);
            }
        } else if (Rewind_Session()) {
            if (!waitingForGame) {
                Rewind_End();
            } else {
                bool inGame = currentState != EMBED && !GameExitActive() && !externalResumeAfterFrame
                              && !externalQuitting && !isLaunching && !live.parked;
                bool pad = IsGamepadAvailable(nsoNavPad);
                bool zlMed = pad && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
                Rewind_Frame(dt, inGame,
                             zlMed,
                             pad && IsGamepadButtonDown(nsoNavPad, GAMEPAD_BUTTON_RIGHT_TRIGGER_2),
                             pad && IsGamepadButtonDown(nsoNavPad, NSO_BTN_A),
                             pad && IsGamepadButtonDown(nsoNavPad, NSO_BTN_B), RewindPadDir(pad, -1), RewindPadDir(pad, 1));
                if (Rewind_MenuTap() && inGame && NsoProcOk(gamePid)) kill(gamePid, SIGUSR1);
                RewindMenuHandoff(currentState == EMBED && Embed_IsExternal() && !Embed_IsLeaving()
                                  && Embed_RewindHandoffReady(), zlMed);
            }
        }
#endif
        {
            static bool padNoticeEnvDone = false;
            const char *force = getenv("NSO_PAD_NOTICE");
            if (!padNoticeEnvDone && force && force[0] && force[0] != '0'
                && currentState == MOSAIC && !InfoBar_IsHidden()) {
                int pads[CTL_PADS], n;
                padNoticeEnvDone = true;
                Ctl_TipPoll();
                n = Ctl_Pads(pads);
                for (int i = 0; i < n; i++) Ctl_TipPush(pads[i]);
            }
        }

        bool layoutLocked = trans.sliding;

        if (currentState == MOSAIC && !Live_Busy() && !layoutLocked) {
            if (mosaicExitPhase == MOSAIC_EXIT_INFO) {
                /* Hold grown selection while info bar closes (reverse of grow→info). */
                if (InfoBar_IsHidden()) {
                    mosaicExitPhase = MOSAIC_EXIT_SHRINK;
                }
            } else if (mosaicExitPhase == MOSAIC_EXIT_SHRINK) {
                if (UpdateMosaicItemScales(gameCount, dt, false)) {
                    BeginLeaveMosaicSlide();
                }
            } else if (mosaicIntroPhase == MOSAIC_INTRO_DELAY) {
                /* Hold flat for enter delay; only difference vs normal selection grow. */
                for (int i = 0; i < gameCount; i++) {
                    animScales[i] = 1.0f;
                }
                if (!gridHold) mosaicIntroTimer -= dt;
                if (mosaicIntroTimer <= 0.0f) {
                    mosaicIntroTimer = 0.0f;
                    mosaicIntroPhase = MOSAIC_INTRO_GROW;
                }
            } else if (mosaicIntroPhase == MOSAIC_INTRO_GROW) {
                /* Same constant-velocity grow as normal menu; then info bar fades in. */
                if (UpdateMosaicItemScales(gameCount, dt, !sidebar.open && !sidebar.expandPending)) {
                    mosaicIntroPhase = MOSAIC_INTRO_NONE;
                    if (!sidebar.open && !sidebar.expandPending) {
                        InfoBar_Request(INFO_BAR_MOSAIC);
                    }
                }
            } else if (sidebar.expandPending) {
                /* Shrink selected first; only then open the full sidebar. */
                if (UpdateMosaicItemScales(gameCount, dt, false)) {
                    Sfx_Play(SFX_SIDE_ENTER);
                    ExpandSidebarMenu();
                }
            } else {
                /* Grow when rail-only; shrink while full sidebar is open / animating. */
                bool grow = !sidebar.open && !sidebar.expandPending && !sidebar.closing
                    && sbWidthPhase == SB_WIDTH_IDLE;
                UpdateMosaicItemScales(gameCount, dt, grow);
            }
        } else if (!layoutLocked && currentState != MOSAIC) {
            for (int i = 0; i < MAX_GAMES; i++) {
                animScales[i] = 1.0f;
            }
        }

        /* Info bars: sequential close→open, no overlap. */
        InfoBar_Update(dt);

        GridLayout grid = GetGridLayout();

        if (currentState == MOSAIC && !layoutLocked) {
            if (gameCount > 0 && GameIdx >= gameCount) {
                GameIdx = gameCount - 1;
            }

            if (!HideFlip_Active() || hideFlipPhase == HIDEFLIP_WAIT_DETAILS) {
                float nextTarget = GridTargetViewportY(&grid, GameIdx, gameCount, viewportY);
                nextTarget = GridClampViewportY(&grid, nextTarget, gameCount);
                if (nextTarget != targetViewportY) {
                    viewportSlideFromY = viewportY;
                    viewportSlideT = 0.0f;
                    targetViewportY = nextTarget;
                }
            }
            CoverLoader_Poll();
            ManageVisibleBoxarts(gameCount, viewportY);
        } else {
            CoverLoader_Poll();
        }

        if (viewportSlideT < 1.0f) {
            viewportSlideT += dt / GRID_PAGE_SLIDE_SEC;
            if (viewportSlideT >= 1.0f) {
                viewportSlideT = 1.0f;
                viewportY = targetViewportY;
            } else {
                viewportY = viewportSlideFromY
                    + (targetViewportY - viewportSlideFromY) * viewportSlideT;
            }
        }
        if (currentState == MOSAIC && !layoutLocked) {
            viewportY = GridClampViewportY(&grid, viewportY, gameCount);
        }
        UpdateSidebarWidth();

        if (Home_XFadeActive()) Home_XFadeStep(dt);
        Home_ApplyDeferredOverlay();
        if (currentState == EMBED && !GameEnterActive() && !GameExitActive()) EmbedPad_Tick(gpUp, gpDown, gpLeft, gpRight, gpConfirm, gpBack);
        if (GameEnterActive()) {
            GameEnter_Step(dt);
        } else if (GameExitActive()) {
            GameExit_Step(dt);
        } else if (currentState == EMBED && !Embed_Update(dt)) {
            const int externalResult = Embed_ExternalResult();
            if (externalResult != EMBED_EXTERNAL_NONE) {
                if (externalResult == EMBED_EXTERNAL_QUIT) {
                    /* To Game Selection: fade to black first; park only when covered. */
                    Live_BeginPark();
                    GameExit_Begin();
                } else {
                    if (externalResult == EMBED_EXTERNAL_RESUME) {
                        /* Present one clean host frame before raising the SDL
                         * child; swapping the GL window after XMapRaised can
                         * expose a stale parent buffer for a frame. */
                        externalResumeAfterFrame = true;
                    } else if (externalResult == EMBED_EXTERNAL_RESTART) {
                        Embed_ExternalSetChildVisible(false);
                        externalRestartOnExit = true;
                    }
                    if (!externalResumeAfterFrame) Embed_Stop();
                    currentState = MOSAIC;
                }
                overlayConsumedConfirm = true;
            } else {
                /* In-process module: fade to black, then park behind the grid. */
                Live_BeginPark();
                GameExit_Begin();
                overlayConsumedConfirm = true;   /* the Quit press must not relaunch */
            }
        } else if (currentState == EMBED && Embed_IsLeaving() && !GameExitActive()) {
            /* Start the black fade on the To Game Selection press, over the still-open menu. */
            Live_BeginPark();
            GameExit_Begin();
            overlayConsumedConfirm = true;
        }

        if (currentState == MOSAIC && SidebarMenuSettled()) {
            Sidebar_HandleInput(gpUp, gpDown, gpLeft, gpRight, gpConfirm, gpBack);
        }

        Update_Poll();
        UpdateAll_Poll();
        UpdateAll_Finish();
        if (menuBarFocus == MENU_BAR_DL && !MenuBar_Shown(MENU_BAR_DL)) menuBarFocus = MenuBar_First();
        Details_Update(dt);
        Status_Update(dt);
        {   /* move-mode look: linear, picom default rates (see Details) */
            float st = dt * 1000.0f / DETAILS_FADE_DELTA_MS;
            if (gridLifted) liftT = fminf(1.0f, liftT + st * DETAILS_FADE_IN_STEP);
            else liftT = fmaxf(0.0f, liftT - st * DETAILS_FADE_OUT_STEP);
            float rs = dt / MOVE_RAIL_SLIDE_SEC;
            railSlideT = gridLifted ? fminf(1.0f, railSlideT + rs) : fmaxf(0.0f, railSlideT - rs);
        }

        if (!trans.sliding) {
            NavInput nav = { gp, gpLeft, gpRight, gpUp, gpDown, gpConfirm, gpBack };
            if (currentState == SYSTEMS) HandleSystemsInput(&nav, canNavigate, overlayConsumedConfirm);
            else if (currentState == MOSAIC) HandleMosaicInput(&nav, canNavigate, overlayConsumedConfirm, gameCount, &grid);
            /* LAUNCHING and SPLASH take no input; EMBED: embed.h reads its own. */
        }

        SortPanel_Play(Live_Busy() || currentState == EMBED);
        Modes_Tick();
        Music_Update();
        Modes_PollCompletion();

        if (!trans.sliding) UpdateSplash(dt);

        /* While a child (reparented port) owns the screen, do not keep
         * redrawing the 4x-MSAA 1920x1080 grid under it. Poll End / exit only. */
        static bool frontendIdleBlanked = false;
        /* A Home trip sets SYSTEMS / xfade / unmap-after-frame while the
         * child is still Live_Busy(); those frames must keep drawing and
         * reach Home_ParkAfterFrame. Skipping them latched the Home action
         * until End (or another wakeup) left this idle path. */
        bool gameOwnsScreen = Live_Busy() && currentState != EMBED
            && !GameExitActive() && !GameEnterActive() && !externalResumeAfterFrame && !externalQuitting
            && !isLaunching
            && !Home_XFadeActive() && !home.unmapAfterFrame && !home.resumeAfterFrame
            && !home.applyAfterFrame;
        bool frontendIdle = gameOwnsScreen && !Rewind_NeedsDraw();
#ifndef _WIN32
        if (frontendIdle) {
            if (!frontendIdleBlanked) {
                BeginDrawing();
                ClearBackground(BLACK);
                EndDrawing();
                frontendIdleBlanked = true;
            } else {
                PollInputEvents();
                WaitTime(1.0 / (double)FPS);
            }
            Album_CaptureCleanup();
            Album_CaptureInput();   /* F12: a hosted game's window is copied from the X screen */
            Album_CaptureFrame();
            continue;
        }
        frontendIdleBlanked = false;
#endif

        if (liveConfirmArtSource &&
            !(live.parked && ((currentState == SYSTEMS && liveConfirm == 2) ||
                             (currentState == MOSAIC && (liveConfirm == 1 || liveConfirmT > 0.0f)))))
            Live_ConfirmArtUnload();

        BeginDrawing();
        Theme_Update();

        DrawScreen(font, Mosaicbg, gridHold, gameOwnsScreen, externalResumeAfterFrame);

        if (Live_Busy() && currentState != EMBED && !GameExitActive() && !externalResumeAfterFrame && !externalQuitting) {
            DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), BLACK);
            if (Rewind_Session())
                Rewind_Draw(font, T(S_RW_SUSPEND), T(S_RW_REWIND), T(S_RW_SELECT), T(S_RW_APPLY), T(S_RW_BACK));
        } else if (!isLaunching && currentState != EMBED) {
            PadNotice_Draw(font);
        }

        Album_CaptureCleanup();
        Album_CaptureInput();
        if (modesUi.open) Modes_ScreenDraw(font, (float)GetScreenWidth(), (float)GetScreenHeight());
        if (musicUi.open) Music_Draw(font, (float)GetScreenWidth(), (float)GetScreenHeight());
        Modes_ConfirmDraw(font, (float)GetScreenWidth(), (float)GetScreenHeight());
        Modes_SelectedNoteDraw(font);
        Modes_IndicatorDraw(font);
        Notify_Draw();   /* the floating notification, over everything */
        Album_CaptureFrame();
        Debug_Screenshot();

        EndDrawing();

        if (!lateInitDone) {
            lateInitDone = true;
            /* CRT Effect for the games NSO draws itself (embedded, rewind): built once, before any game */
            if (!CrtGeom_Load(GetDataPath("shaders/crtgeom.glsl"))) fprintf(stderr, "NSO: CRT Effect shader unavailable\n");
            Sfx_Init();   /* silent until now: Sfx_Play ignores sounds that are not loaded */
        }

        AfterFrame_Handoffs();
        if (externalResumeAfterFrame) {
            Embed_ExternalSetChildVisible(true);
            Embed_Stop();
            externalResumeAfterFrame = false;
        }
    }

    App_Shutdown(font);

#ifndef _WIN32
    if (nsoRestart && nsoSelfPath[0] && nsoArgv) {   /* updated: start the new binary */
        fflush(NULL);
        execv(nsoSelfPath, nsoArgv);
        perror("NSO: restart after update failed");
    }
#endif

    /* Skip static destructors of a persistent port engine (they wait on its threads). */
    if (Embed_NeedsFastExit()) { fflush(NULL); _exit(EXIT_SUCCESS); }
    return EXIT_SUCCESS;
}
