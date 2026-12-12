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
#ifndef _WIN32
#include <unistd.h>
#endif
#ifdef __linux__
#include <fcntl.h>
#include <sys/inotify.h>
#endif

#include "menu_launcher.h"

#include "launch.h"
#include "update.h"
#include "updcore.h"
#include "screenanim.h"
#include "raylib.h"
#include "rlgl.h"   /* blend factors: erase inside the sidebar icon texture */
#ifdef NSO_RELEASE
#include "assetpack.h"
#endif

#define SCRAPE_IMPLEMENTATION
#include "scrape.h"
#define GAMESEL_IMPLEMENTATION
#include "gamesel.h"
#include "sneslist.h"
#define ROMID_IMPLEMENTATION
#include "romid.h"

#define SAVESTATE_IMPLEMENTATION
#include "savestate.h"
#define LANG_IMPLEMENTATION
#include "lang.h"
#define REPOS_IMPLEMENTATION
#include "repos.h"
#define PORTGET_IMPLEMENTATION
#include "portget.h"
#include "portsrc.h"
#define COVERS_IMPLEMENTATION
#include "covers.h"
#define COVERREVEAL_IMPLEMENTATION
#include "coverreveal.h"
#include <time.h>

#define NSO_IMPLEMENTATION
#include "nso.h"
#define NES_IMPLEMENTATION
#include "systems/nes.h"
#define SNES_IMPLEMENTATION
#include "systems/snes.h"
#define N64_IMPLEMENTATION
#include "systems/n64.h"
#define GAMECUBE_IMPLEMENTATION
#include "systems/gamecube.h"
#define MEGADRIVE_IMPLEMENTATION
#include "systems/megadrive.h"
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
static bool Ctl_GuidePressed(bool raylibPressed);   /* ctl_ui.h: Home / guide from raylib or raw js */
#define EMBED_IMPLEMENTATION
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
#define MAX_GAMES ((int)(NSO_COUNT(nes_games) + NSO_COUNT(snes_games) \
                       + NSO_COUNT(n64_games) + NSO_COUNT(gamecube_games) \
                       + NSO_COUNT(megadrive_games) + SYSLIST_MAX))

#define ORDER_IMPLEMENTATION
#include "order.h"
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

typedef struct {
    PlatformEntry *platform;
    GameEntry     *games;
    const int     *gameCount;
} System;

static System systems[] = {
    { &nes_platform,      nes_games,      &nes_game_count },
    { &snes_platform,     snes_games,     &snes_game_count },
    /* N64: the PC ports (Super Mario 64 built from its official source, portget.h, and the
     * other ports in repos.h). */
    { &n64_platform,      n64_games,      &n64_game_count },
#if !defined(NSO_RELEASE) || defined(NSO_SHOW_ALL_SYSTEMS)
    /* No GameCube core in the bundled Mednafen: the release build hides GameCube (all its code
     * stays; build with -DNSO_SHOW_ALL_SYSTEMS to show it). */
    { &gamecube_platform, gamecube_games, &gamecube_game_count },
#endif
    { &megadrive_platform, megadrive_games, &megadrive_game_count },
};

static const int SYSTEM_COUNT = (int)(sizeof(systems) / sizeof(systems[0]));

/* Hide unplayable / Favorites filter (hide.h, fav.h, per system): the games
 * array keeps every title; hidden ones are moved to the back and only the
 * first hideShown are shown while hideReady (a filter is on). */
static bool hideOn[sizeof(systems) / sizeof(systems[0])];
static bool hideReady[sizeof(systems) / sizeof(systems[0])];
static int hideShown[sizeof(systems) / sizeof(systems[0])];
static bool favOn[sizeof(systems) / sizeof(systems[0])];
static char *favText[sizeof(systems) / sizeof(systems[0])];
static bool showHidden[sizeof(systems) / sizeof(systems[0])];
static char *hiddenText[sizeof(systems) / sizeof(systems[0])];
static char *coverRevealText[sizeof(systems) / sizeof(systems[0])];
static void Hide_Toggle(void);
static void Hide_Resync(bool live);

static Texture2D gameBoxarts[MAX_GAMES];
/* Scraped cover not yet shown: the tile stays the red NEW placeholder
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
    Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL, g ? g->rom : NULL,
               coverSlotKey[index], sizeof(coverSlotKey[index]));
    if (coverSlotN <= index) coverSlotN = index + 1;
}

static void CoverSize_Note(int index, int w, int h);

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
    if (currentSystem < 0 || currentSystem >= SYSTEM_COUNT) {
        return &systems[0];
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
    g.originX = (int)SidebarRailWidth();
    if (g.originX < 0) g.originX = 0;
    g.contentW = g.screenW - g.originX;
    if (g.contentW < 1) g.contentW = 1;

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
    Grid_Pack(sysId, g.screenW, g.screenH, g.originX, g.contentW,
              aspects, count, MOSAIC_GAP, MOSAIC_VISIBLE_ROWS,
              laid, MAX_GAMES, &g.totalH, &g.rowCount);
    for (int i = 0; i < count; i++) {
        Rectangle slot = { laid[i].x, laid[i].y, laid[i].w, laid[i].h };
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
    return fminf(GridMaxScroll(g, itemCount), fmaxf(0.0f, target));
}

static int GridNavigate(const GridLayout *g, int idx, int count, OrderNav dir) {
    if (!g || count <= 0 || idx < 0 || idx >= count) return idx;
    int row = g->itemRows[idx];
    if (dir == ORDER_NAV_LEFT) return idx > 0 ? idx - 1 : idx;
    if (dir == ORDER_NAV_RIGHT) return idx + 1 < count ? idx + 1 : idx;
    if (g->rowCount <= 1) return idx;
    int targetRow = dir == ORDER_NAV_UP ? (row + g->rowCount - 1) % g->rowCount
                                        : (row + 1) % g->rowCount;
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

const char *GetDataPath(const char *relativePath) {
    static char fullPath[2048];

    const char *base = GetBaseDirectory();

    if (!relativePath || relativePath[0] == '\0') {
        snprintf(fullPath, sizeof(fullPath), "%s", base);
    } else {
        snprintf(fullPath, sizeof(fullPath), "%s/%s", base, relativePath);
    }

    return fullPath;
}

static void EnsureDirectoryTree(const char *path);

/* Directory containing this NSO executable (/proc/self/exe), not the CWD. */
static char nsoExeDirBuf[2048];
static int nsoExeDirReady;
static char nsoMednafenPath[2400];
static int nsoMednafenState;   /* 0 unknown, 1 present, -1 missing */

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

static void NsoMednafenRecheck(void)
{
    nsoMednafenState = 0;
}

static int NsoMednafenIsExe(const char *path)
{
    return path && path[0] && FileExists(path) && !DirectoryExists(path);
}

/* First and only emulator: a `mednafen` file next to this binary, then the
 * in-tree dev path <exe>/mednafen/src/mednafen. No PATH / system fallback.
 * The result is cached; call NsoMednafenRecheck() when about to launch. */
static const char *NsoBundledMednafen(void)
{
    const char *dir;
    char cand[2400];
    if (nsoMednafenState == 1) return nsoMednafenPath;
    if (nsoMednafenState == -1) return NULL;
    nsoMednafenPath[0] = '\0';
    dir = NsoExeDir();
    snprintf(cand, sizeof(cand), "%s/mednafen", dir);
    if (NsoMednafenIsExe(cand)) {
        snprintf(nsoMednafenPath, sizeof(nsoMednafenPath), "%s", cand);
        nsoMednafenState = 1;
        return nsoMednafenPath;
    }
    snprintf(cand, sizeof(cand), "%s/mednafen/src/mednafen", dir);
    if (NsoMednafenIsExe(cand)) {
        snprintf(nsoMednafenPath, sizeof(nsoMednafenPath), "%s", cand);
        nsoMednafenState = 1;
        return nsoMednafenPath;
    }
    nsoMednafenState = -1;
    return NULL;
}

static void NsoMednafenDir(char *dst, size_t n)
{
    const char *bin = NsoBundledMednafen();
    char *slash;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!bin) return;
    snprintf(dst, n, "%s", bin);
    slash = strrchr(dst, '/');
    if (!slash) return;
    if (slash == dst) slash[1] = '\0';
    else *slash = '\0';
}

static void NsoEnsureConfigDir(void)
{
    char dir[2112];
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    EnsureDirectoryTree(dir);
}

/* Materialize shaders/crtgeom.glsl on disk so a child Mednafen can load it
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

/* Installed = the game's binary exists (built / downloaded). Mednafen games
 * use the bundled emulator next to this executable, cached until launch. */
static bool GameBinaryPresent(const GameEntry *game) {
    char path[2304];
    if (!game) return false;
    if (game->mednafen && game->mednafen[0])
        return NsoBundledMednafen() != NULL;
    if (!game->dir || !game->dir[0] || !game->binary || !game->binary[0]) return false;
    snprintf(path, sizeof(path), "%s/%s/%s", GetBaseDirectory(), game->dir, game->binary);
    return FileExists(path);
}

static bool GameIsLaunchable(const GameEntry *game);

/* Grid tint: games that cannot launch yet are dimmed. */
static Color GameTint(int gameIdx) {
    /* Launchability costs several stat() calls; the grid asks for every
     * visible game each frame, so keep the answer for a second. */
    static const char *tTitle[MAX_GAMES], *tRom[MAX_GAMES];
    static double tAt[MAX_GAMES];
    static bool tVal[MAX_GAMES];
    const GameEntry *g = &ActiveGames()[gameIdx];
    bool launchable;
    if (gameIdx >= 0 && gameIdx < MAX_GAMES) {
        double now = GetTime();
        if (tAt[gameIdx] <= 0.0 || tTitle[gameIdx] != g->title || tRom[gameIdx] != g->rom
            || now - tAt[gameIdx] >= 1.0 || now < tAt[gameIdx]) {
            tVal[gameIdx] = GameIsLaunchable(g);
            tTitle[gameIdx] = g->title;
            tRom[gameIdx] = g->rom;
            tAt[gameIdx] = now > 0.0 ? now : 0.001;
        }
        launchable = tVal[gameIdx];
    } else {
        launchable = GameIsLaunchable(g);
    }
    return launchable ? WHITE : (Color){ 110, 110, 110, 255 };
}

/* gameIdx is local to the active system */
static Image LoadBoxartImage(const char *path);
static bool CoverLoader_Owns(int gameIdx);
static bool coverLoaderHasWork(void);
static void CoverReload_Stamp(const char *ev);
void UnloadBoxart(int gameIdx);

/* Negative cover cache: a game with no cover file used to cost a few stat()
 * calls per frame. The miss is remembered per slot (keyed like the loaded
 * slots, so a re-sort invalidates it) and only re-checked after a scrape or
 * when the covers are unloaded (system change). */
static char boxartMissKey[MAX_GAMES][COVER_KEY_MAX];

static void Boxart_MissReset(void)
{
    memset(boxartMissKey, 0, sizeof boxartMissKey);
}

Texture2D GetBoxart(int gameIdx) {
    int count = ActiveGameCount();
    if (gameIdx < 0 || gameIdx >= count || gameIdx >= MAX_GAMES) {
        return (Texture2D){0};
    }

    if (gameBoxarts[gameIdx].id != 0) {
        char now[COVER_KEY_MAX];
        const GameEntry *g = &ActiveGames()[gameIdx];
        Covers_Key(g->title, g->boxartPath, g->rom, now, sizeof(now));
        if (coverSlotKey[gameIdx][0] && strcmp(coverSlotKey[gameIdx], now) != 0) {
            UnloadBoxart(gameIdx);
        } else {
            Cover_RememberGame(gameIdx, g);
            return gameBoxarts[gameIdx];
        }
    }

    /* The background loader owns this slot; wait for CoverLoader_Poll. */
    if (CoverLoader_Owns(gameIdx)) {
        return (Texture2D){0};
    }

    const char *rel = ActiveGames()[gameIdx].boxartPath;
    Image img;
    if (!rel || !rel[0]) {
        return (Texture2D){0};
    }
    {
        char mk[COVER_KEY_MAX];
        const GameEntry *mg = &ActiveGames()[gameIdx];
        Covers_Key(mg->title, mg->boxartPath, mg->rom, mk, sizeof(mk));
        if (boxartMissKey[gameIdx][0] && strcmp(boxartMissKey[gameIdx], mk) == 0)
            return (Texture2D){0};
        img = LoadBoxartImage(GetDataPath(rel));
        if (!img.data) {
            snprintf(boxartMissKey[gameIdx], sizeof(boxartMissKey[gameIdx]), "%s", mk);
            return (Texture2D){0};
        }
    }

    gameBoxarts[gameIdx] = LoadTextureFromImage(img);
    BoxartMetaRemember(gameIdx, img.width, img.height);
    Cover_RememberGame(gameIdx, &ActiveGames()[gameIdx]);
    UnloadImage(img);

    return gameBoxarts[gameIdx];
}

/* CPU-only cover decode + downscale (no GL, safe on the loader thread). */
static Image LoadBoxartImage(const char *path) {
    if (!path || path[0] == '\0') {
        return (Image){0};
    }

    if (!FileExists(path) || DirectoryExists(path)) {   /* quiet: missing covers are retried every frame */
        return (Image){0};
    }
    /* Decode by content: raylib's LoadImage picks the codec from the file
     * extension, so a download still named *.part failed with "Data format
     * not supported" even for a valid PNG. */
    Image img = (Image){0};
    {
        int fsz = 0;
        unsigned char *fdata = LoadFileData(path, &fsz);
        if (fdata) {
            const char *ext = NULL;
            if (fsz >= 8 && fdata[0] == 0x89 && fdata[1] == 'P' && fdata[2] == 'N' && fdata[3] == 'G') ext = ".png";
            else if (fsz >= 3 && fdata[0] == 0xFF && fdata[1] == 0xD8 && fdata[2] == 0xFF) ext = ".jpg";
            if (ext) img = LoadImageFromMemory(ext, fdata, fsz);
            else img = LoadImage(path);
            UnloadFileData(fdata);
        }
    }
    if (!img.data) {
        return img;
    }

    int nw, nh;
    Grid_BoxartFitSize(img.width, img.height, ASSET_MAX_BOXART_W, ASSET_MAX_BOXART_H, &nw, &nh);
    if (nw != img.width || nh != img.height) {
        ImageResize(&img, nw, nh);
    }
    return img;
}

void UnloadBoxart(int gameIdx) {
    if (gameIdx < 0 || gameIdx >= MAX_GAMES) return;

    if (gameBoxarts[gameIdx].id != 0) {
        UnloadTexture(gameBoxarts[gameIdx]);
        gameBoxarts[gameIdx] = (Texture2D){0};
    }
}

void UnloadAllBoxarts(void) {
    Boxart_MissReset();
    for (int i = 0; i < MAX_GAMES; i++) {
        UnloadBoxart(i);
        coverSlotKey[i][0] = '\0';
        boxartMetaW[i] = 0.0f;
        boxartMetaH[i] = 0.0f;
        coverRevealFlip[i] = 0;
        coverRevealT[i] = 0.0f;
    }
    coverSlotN = 0;
}

/* Safety net for the visible screen only. While the reload worker is running
 * it owns the queue; Poll uploads in priority order without blocking input. */
void ManageVisibleBoxarts(int gameCount, float viewportY) {
    if (gameCount <= 0) return;
    if (coverLoaderHasWork()) return;

    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    int n = gameCount;
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (int i = 0; i < n; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    int vis[MAX_GAMES];
    int vn = Covers_Screen(slots, n, viewportY, (float)g.screenH, vis, MAX_GAMES);
    int budget = 4;
    for (int k = 0; k < vn && budget > 0; k++) {
        int i = vis[k];
        if (gameBoxarts[i].id == 0 && GetBoxart(i).id != 0) budget--;
    }
}

/* ---- Background cover loader (splash, and reload after a game) ----
 * A worker thread decodes/resizes cover images (LoadImage, CPU only); the
 * main thread uploads finished ones with LoadTextureFromImage, since GL
 * textures must be created on the main thread.
 *
 * Decode and upload follow Covers_ReloadOrder: the visible screen first
 * (what the user will see on return), then the first and last screens of
 * the list, then the remaining middle. Visible covers are uploaded as soon
 * as they are ready; later blocks use a per-frame budget so input and
 * frames stay unblocked. */
static struct {
    pthread_t thread;
    bool running;              /* thread started and not yet joined */
    int count;
    int order[MAX_GAMES];
    int orderN;
    int visibleN;              /* prefix of order[] that is the visible screen */
    int prefetchN;             /* prefix that is visible + first + last */
    char *paths[MAX_GAMES];
    Image images[MAX_GAMES];
    atomic_int ready[MAX_GAMES];  /* 1 = images[i] decoded (maybe empty) */
    bool uploaded[MAX_GAMES];
    char keys[MAX_GAMES][COVER_KEY_MAX];
    atomic_bool cancel;
    atomic_uint gen;               /* bumped on cancel/stop; stale work must not apply */
    unsigned batchGen;             /* generation of the in-flight batch */
} coverLoader;

static bool coverLoaderHasWork(void)
{
    return coverLoader.running || coverLoader.count > 0;
}

static bool CoverLoader_Owns(int gameIdx)
{
    if (gameIdx < 0 || gameIdx >= coverLoader.count) return false;
    if (coverLoader.uploaded[gameIdx]) return false;
    return coverLoader.running || coverLoader.count > 0;
}

/* Declared here so the cover loader can aim at the cursor's screen; the
 * later block only comments and related mosaic state. */
static int GameIdx = 0;
static int launchingGameIdx = 0;
static bool isLaunching = false;
static float viewportY = 0.0f;
static float targetViewportY = 0.0f;
static float viewportSlideFromY = 0.0f;
static float viewportSlideT = 1.0f;   /* 0..1; 1 = already at the target */
/* Linear page slide (~15 frames at 60 fps). */
static const float GRID_PAGE_SLIDE_SEC = 15.0f / 60.0f;

static void CoverLoader_BuildOrder(int count)
{
    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    int n = count;
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (int i = 0; i < n; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    float viewH = (float)g.screenH;
    if (viewH < 1.0f) viewH = 1.0f;
    float totalH = g.totalH;
    int cursor = GameIdx;
    if (isLaunching && launchingGameIdx >= 0 && launchingGameIdx < n) {
        cursor = launchingGameIdx;
    }
    if (cursor < 0) cursor = 0;
    if (n > 0 && cursor >= n) cursor = n - 1;
    float curY = GridTargetViewportY(&g, cursor, n, viewportY);
    curY = GridClampViewportY(&g, curY, n);

    coverLoader.orderN = Covers_ReloadOrder(slots, n, viewH, totalH, curY,
                                            coverLoader.order, MAX_GAMES);
    int vis[MAX_GAMES], first[MAX_GAMES], lastv[MAX_GAMES];
    int vn = Covers_Screen(slots, n, curY, viewH, vis, MAX_GAMES);
    float lastY = totalH > viewH ? totalH - viewH : 0.0f;
    int fn = Covers_Screen(slots, n, 0.0f, viewH, first, MAX_GAMES);
    int ln = Covers_Screen(slots, n, lastY, viewH, lastv, MAX_GAMES);
    unsigned char seen[MAX_GAMES];
    memset(seen, 0, sizeof seen);
    int pref = 0;
    for (int k = 0; k < vn; k++) {
        int i = vis[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    for (int k = 0; k < fn; k++) {
        int i = first[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    for (int k = 0; k < ln; k++) {
        int i = lastv[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    coverLoader.visibleN = vn;
    coverLoader.prefetchN = pref;
}

static void *CoverLoaderThread(void *arg) {
    (void)arg;
    unsigned gen = coverLoader.batchGen;
    int walkN = coverLoader.orderN > 0 ? coverLoader.orderN : coverLoader.count;
    for (int k = 0; k < walkN; k++) {
        if (atomic_load(&coverLoader.cancel) || atomic_load(&coverLoader.gen) != gen) break;
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count) continue;
        if (coverLoader.uploaded[i] || atomic_load(&coverLoader.ready[i])) continue;
        if (!coverLoader.paths[i]) {
            if (atomic_load(&coverLoader.gen) != gen) break;
            atomic_store(&coverLoader.ready[i], 1);
            continue;
        }
        Image img = LoadBoxartImage(coverLoader.paths[i]);
        if (atomic_load(&coverLoader.gen) != gen) {
            if (img.data) UnloadImage(img);
            break;
        }
        coverLoader.images[i] = img;
        atomic_store(&coverLoader.ready[i], 1);
    }
    return NULL;
}

/* Cancel, bump the generation so stale decodes are ignored, join, and free
 * anything not handed to the GPU. */
static void CoverLoader_Stop(void) {
    atomic_fetch_add(&coverLoader.gen, 1);
    atomic_store(&coverLoader.cancel, true);
    if (coverLoader.running) {
        pthread_join(coverLoader.thread, NULL);
        coverLoader.running = false;
    }
    for (int i = 0; i < coverLoader.count; i++) {
        if (atomic_load(&coverLoader.ready[i]) && !coverLoader.uploaded[i]) {
            UnloadImage(coverLoader.images[i]);
        }
        free(coverLoader.paths[i]);
        coverLoader.paths[i] = NULL;
    }
    coverLoader.count = 0;
    coverLoader.orderN = 0;
    coverLoader.visibleN = 0;
    coverLoader.prefetchN = 0;
}

static void CoverLoader_Start(void) {
    CoverLoader_Stop();
    int count = ActiveGameCount();
    if (count > MAX_GAMES) count = MAX_GAMES;
    if (count <= 0) return;
    CoverLoader_BuildOrder(count);
    for (int i = 0; i < count; i++) {
        coverLoader.images[i] = (Image){0};
        Cover_RememberGame(i, &ActiveGames()[i]);
        memcpy(coverLoader.keys[i], coverSlotKey[i], sizeof(coverLoader.keys[i]));
        if (gameBoxarts[i].id != 0) {
            /* Already on the GPU (kept through a game, or still loaded). */
            coverLoader.paths[i] = NULL;
            atomic_store(&coverLoader.ready[i], 1);
            coverLoader.uploaded[i] = true;
        } else {
            const char *rel = ActiveGames()[i].boxartPath;
            coverLoader.paths[i] = (rel && rel[0]) ? strdup(GetDataPath(rel)) : NULL;
            atomic_store(&coverLoader.ready[i], 0);
            coverLoader.uploaded[i] = false;
        }
    }
    coverLoader.count = count;
    coverLoader.batchGen = atomic_load(&coverLoader.gen);
    atomic_store(&coverLoader.cancel, false);
    coverLoader.running = pthread_create(&coverLoader.thread, NULL,
                                         CoverLoaderThread, NULL) == 0;
    if (!coverLoader.running) {
        coverLoader.count = 0; /* fall back: grid loads covers itself */
        coverLoader.orderN = 0;
        for (int i = 0; i < count; i++) { free(coverLoader.paths[i]); coverLoader.paths[i] = NULL; }
    }
}

/* Test harness only: NSO_COVER_RELOAD_LOG=path appends monotonic-ms stamps.
 * No stdout. Absent env = no file I/O. */
static bool coverReloadVisibleLogged = false;

static void CoverReload_Stamp(const char *ev)
{
    const char *path = getenv("NSO_COVER_RELOAD_LOG");
    if (!path || !path[0] || !ev) return;
    FILE *f = fopen(path, "a");
    if (!f) return;
    struct timespec ts;
    long long ms = 0;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        ms = (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
    fprintf(f, "%lld %s\n", ms, ev);
    fclose(f);
}

/* Upload decoded covers; returns true when every cover is on the GPU.
 * The visible screen has no per-frame cap; first/last then the middle do,
 * so the menu stays usable while the rest fills in. */
/* Set when a grid is about to be shown (splash, or return from a game);
 * cleared once the visible screen's covers are on the GPU. */
static bool mosaicRevealWait = false;
/* Frozen blurred snapshot of the grid as it was before a hide/filter re-list.
 * The new list and covers are built behind it; the grid is shown once ready. */
static bool mosaicBlurHeld = false;
static void MosaicBlur_HoldBegin(void);
static void MosaicBlur_HoldEnd(void)
{
    mosaicBlurHeld = false;
}

/* True once every cover of the screen the user will see is on the GPU (or
 * has no file). The grid is not revealed before this: the exit animation /
 * splash holds its frame instead, so no empty slot is ever shown. */
static bool CoverLoader_VisibleReady(void)
{
    if (coverLoader.count > 0) {
        if (coverLoader.visibleN <= 0) return true;
        for (int k = 0; k < coverLoader.visibleN && k < coverLoader.orderN; k++) {
            int i = coverLoader.order[k];
            if (i >= 0 && i < coverLoader.count && !coverLoader.uploaded[i]) return false;
        }
        return true;
    }
    int count = ActiveGameCount();
    if (count <= 0) return true;
    if (count > MAX_GAMES) count = MAX_GAMES;
    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    for (int i = 0; i < count; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    int cursor = GameIdx;
    if (isLaunching && launchingGameIdx >= 0 && launchingGameIdx < count)
        cursor = launchingGameIdx;
    float curY = GridTargetViewportY(&g, cursor, count, viewportY);
    curY = GridClampViewportY(&g, curY, count);
    int vis[MAX_GAMES];
    int vn = Covers_Screen(slots, count, curY, (float)g.screenH, vis, MAX_GAMES);
    for (int k = 0; k < vn; k++) {
        int i = vis[k];
        if (i < 0 || i >= count) continue;
        if (gameBoxarts[i].id != 0) continue;
        const char *rel = ActiveGames()[i].boxartPath;
        const char *path;
        if (!rel || !rel[0]) continue;
        path = GetDataPath(rel);
        if (path && path[0] && FileExists(path) && !DirectoryExists(path)) return false;
    }
    return true;
}

static bool CoverLoader_Poll(void) {
    if (coverLoader.count <= 0) return true;
    if (atomic_load(&coverLoader.gen) != coverLoader.batchGen) return false;
    int visLeft = 0, prefLeft = 0;
    int walkN = coverLoader.orderN > 0 ? coverLoader.orderN : coverLoader.count;
    for (int k = 0; k < walkN; k++) {
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count || coverLoader.uploaded[i]) continue;
        if (k < coverLoader.visibleN) visLeft++;
        else if (k < coverLoader.prefetchN) prefLeft++;
    }
    if (visLeft == 0 && !coverReloadVisibleLogged && coverLoader.visibleN > 0) {
        coverReloadVisibleLogged = true;
        CoverReload_Stamp("reload-visible");
    }
    int budget;
    if (visLeft > 0) budget = visLeft;          /* finish the on-screen block now */
    else if (prefLeft > 0) budget = 12;         /* first and last screens next */
    else budget = 6;                            /* middle, progressively */

    bool done = true;
    for (int k = 0; k < walkN; k++) {
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count) continue;
        if (coverLoader.uploaded[i]) continue;
        if (!atomic_load(&coverLoader.ready[i])) { done = false; continue; }
        if (budget <= 0) { done = false; break; }
        if (atomic_load(&coverLoader.gen) != coverLoader.batchGen) return false;
        {
            int dest = i, n = ActiveGameTotal(), shown = ActiveGameCount(), j;
            char now[COVER_KEY_MAX];
            if (n > MAX_GAMES) n = MAX_GAMES;
            dest = -1;
            for (j = 0; j < n; j++) {
                const GameEntry *g = &ActiveGames()[j];
                Covers_Key(g->title, g->boxartPath, g->rom, now, sizeof(now));
                if (coverLoader.keys[i][0] && strcmp(now, coverLoader.keys[i]) == 0) {
                    dest = j;
                    break;
                }
            }
            if (dest < 0) dest = i;
            if (dest >= shown) {
                if (coverLoader.images[i].data) UnloadImage(coverLoader.images[i]);
                coverLoader.images[i] = (Image){0};
                coverLoader.uploaded[i] = true;
                budget--;
                continue;
            }
            if (coverLoader.images[i].data) {
                if (gameBoxarts[dest].id != 0) UnloadTexture(gameBoxarts[dest]);
                gameBoxarts[dest] = LoadTextureFromImage(coverLoader.images[i]);
                BoxartMetaRemember(dest, coverLoader.images[i].width, coverLoader.images[i].height);
                Cover_RememberGame(dest, &ActiveGames()[dest]);
                UnloadImage(coverLoader.images[i]);
            }
        }
        coverLoader.images[i] = (Image){0};
        coverLoader.uploaded[i] = true;
        budget--;
    }
    if (done) {
        CoverReload_Stamp("reload-done");
        CoverLoader_Stop();
    }
    return done;
}

/* Writable catalog plus display-only rows for wiki titles whose covers have
 * been scraped into assets/images/systems/<id>/. The static *_games[] arrays
 * cannot grow, and those titles are not in them. Used by SNES and GameCube. */
typedef struct {
    const char *id;
    const char *titlesRel;
    GameEntry *srcGames;
    const int *srcCount;
    GameEntry liveGames[MAX_GAMES];
    char liveTitle[MAX_GAMES][SYSLIST_NAME];
    char livePath[MAX_GAMES][256];
    int liveCount;
    int catalogCount;
    int liveSys; /* index in systems[], or -1 if not installed */
} WikiLive;

static WikiLive wikiSnes;
static WikiLive wikiGc;
static WikiLive wikiMd;

static void WikiLive_Setup(WikiLive *w, const char *id, const char *titlesRel,
                           GameEntry *src, const int *srcCount)
{
    if (!w) return;
    w->id = id;
    w->titlesRel = titlesRel;
    w->srcGames = src;
    w->srcCount = srcCount;
    w->liveSys = -1;
    w->liveCount = 0;
    w->catalogCount = 0;
}

static WikiLive *WikiLive_ById(const char *id)
{
    if (id && strcmp(id, "snes") == 0) return &wikiSnes;
    if (id && strcmp(id, "gamecube") == 0) return &wikiGc;
    if (id && strcmp(id, "megadrive") == 0) return &wikiMd;
    return NULL;
}

static int WikiLive_SysIndex(const WikiLive *w)
{
    if (!w || !w->id) return -1;
    for (int i = 0; i < SYSTEM_COUNT; i++)
        if (strcmp(systems[i].platform->id, w->id) == 0) return i;
    return -1;
}

static void WikiLive_Install(WikiLive *w)
{
    int s, n;
    if (!w || !w->srcGames || !w->srcCount) return;
    s = WikiLive_SysIndex(w);
    if (s < 0 || w->liveSys >= 0) return;
    n = *w->srcCount;
    if (n > MAX_GAMES) n = MAX_GAMES;
    memcpy(w->liveGames, w->srcGames, sizeof(GameEntry) * (size_t)n);
    w->liveCount = n;
    w->catalogCount = n;
    w->liveSys = s;
    systems[s].games = w->liveGames;
    systems[s].gameCount = &w->liveCount;
}

static int WikiLive_FindTitle(const WikiLive *w, const char *title)
{
    if (!w || !title || !title[0]) return -1;
    for (int i = 0; i < w->liveCount; i++)
        if (w->liveGames[i].title && strcmp(w->liveGames[i].title, title) == 0)
            return i;
    return -1;
}

static int WikiLive_CatalogOf(const WikiLive *w, const char *title, const char *alias)
{
    const GameEntry *games;
    int n;
    char nt[256], na[256], ng[256];
    if (!w) return -1;
    games = w->liveSys >= 0 ? w->liveGames : w->srcGames;
    n = w->catalogCount > 0 ? w->catalogCount : (w->srcCount ? *w->srcCount : 0);
    if (!games) return -1;
    Gs_Norm(title ? title : "", nt, sizeof(nt));
    if (alias && alias[0]) Gs_Norm(alias, na, sizeof(na));
    else na[0] = '\0';
    for (int i = 0; i < n; i++) {
        if (!games[i].title) continue;
        if (title && strcmp(games[i].title, title) == 0) return i;
        if (alias && alias[0] && strcmp(games[i].title, alias) == 0) return i;
        Gs_Norm(games[i].title, ng, sizeof(ng));
        if (nt[0] && strcmp(ng, nt) == 0) return i;
        if (na[0] && strcmp(ng, na) == 0) return i;
    }
    return -1;
}

static void WikiLive_CoverDest(WikiLive *w, const SysListGame *g, char *dst, size_t n)
{
    int cat;
    GameEntry *games;
    char slug[SYSLIST_NAME];
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!w) return;
    cat = WikiLive_CatalogOf(w, g ? g->title : NULL, g && g->alias[0] ? g->alias : NULL);
    games = w->liveSys >= 0 ? w->liveGames : w->srcGames;
    if (cat >= 0 && games) {
        const char *rel = games[cat].boxartPath;
        if (rel && rel[0]) { snprintf(dst, n, "%s", rel); return; }
    }
    SysList_Slug(g && g->title[0] ? g->title : "untitled", slug, sizeof(slug));
    if (!slug[0]) snprintf(slug, sizeof(slug), "untitled");
    snprintf(dst, n, "assets/images/systems/%s/%s.png", w->id ? w->id : "snes", slug);
}

static void Version_Install(int sys);
static void Version_Refresh(int sys);

/* Display-only mosaic row: cover exists, no ROM / pipeline. */
static int Wiki_AddCover(const char *sysId, const char *title, const char *alias,
                         const char *rel)
{
    WikiLive *w = WikiLive_ById(sysId);
    char full[2304];
    int i;
    if (!w) return -1;
    if (w->liveSys < 0) WikiLive_Install(w);
    if (w->liveSys < 0 || !title || !title[0] || !rel || !rel[0]) return -1;
    i = WikiLive_FindTitle(w, title);
    if (i >= 0) return i;
    /* Same game already in the catalog under a close spelling, or under the
     * other region's name (wiki "Aero Fighters", catalog "Sonic Wings"). */
    i = WikiLive_CatalogOf(w, title, alias);
    if (i >= 0) return i;
    if (w->liveCount >= MAX_GAMES) return -1;
    if (strlen(rel) >= sizeof(w->livePath[0])) return -1;
    snprintf(full, sizeof(full), "%s/%s", GetBaseDirectory(), rel);
    if (!FileExists(full) || GetFileLength(full) <= 0) return -1;
    i = w->liveCount;
    snprintf(w->liveTitle[i], sizeof(w->liveTitle[0]), "%s", title);
    snprintf(w->livePath[i], sizeof(w->livePath[0]), "%s", rel);
    memset(&w->liveGames[i], 0, sizeof(w->liveGames[i]));
    w->liveGames[i].title = w->liveTitle[i];
    w->liveGames[i].boxartPath = w->livePath[i];
    w->liveGames[i].orient = SLOT_ORIENT_INHERIT;
    w->liveCount++;
    if (w->liveSys >= 0) Version_Refresh(w->liveSys);
    return i;
}

static void WikiLive_LoadScrapedCovers(WikiLive *w)
{
    char path[2112];
    char *text;
    SysListGame *list;
    int n, i;
    if (!w || !w->titlesRel) return;
    WikiLive_Install(w);
    if (w->liveSys < 0) return;
    snprintf(path, sizeof(path), "%s", GetDataPath(w->titlesRel));
    text = FileExists(path) ? LoadFileText(path) : NULL;
    if (!text) return;
    list = calloc((size_t)SYSLIST_MAX, sizeof(*list));
    if (!list) { UnloadFileText(text); return; }
    n = SysList_Parse(text, list, SYSLIST_MAX);
    UnloadFileText(text);
    if (n < 0) n = 0;
    for (i = 0; i < n && w->liveCount < MAX_GAMES; i++) {
        char dest[256];
        WikiLive_CoverDest(w, &list[i], dest, sizeof(dest));
        Wiki_AddCover(w->id, list[i].title,
                      list[i].alias[0] ? list[i].alias : NULL, dest);
    }
    free(list);
}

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
    CardArt art[SYSTEM_COUNT] = {};
    pthread_t th[SYSTEM_COUNT];
    bool threaded[SYSTEM_COUNT] = {}, wanted[SYSTEM_COUNT] = {};
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        const PlatformEntry *p = systems[i].platform;
        if (!p || !p->imagePath || p->texture.id) continue;
        snprintf(art[i].path, sizeof(art[i].path), "%s", GetDataPath(p->imagePath));
        if (!FileExists(art[i].path)) continue;   /* art is not shipped: no file, the name is drawn */
        wanted[i] = true;
        threaded[i] = pthread_create(&th[i], NULL, CardArt_Decode, &art[i]) == 0;
        if (!threaded[i]) CardArt_Decode(&art[i]);
    }
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        if (threaded[i]) pthread_join(th[i], NULL);
        if (wanted[i]) Nso_PlatformUpload(systems[i].platform, art[i].img);
    }
}

/* Boot: only what the systems menu draws. A system's games (wiki covers, ROM versions, order, sort) wait
 * for System_Prepare, the first time the system is opened. */
static void InitSystems(void) {
    WikiLive_Setup(&wikiSnes, "snes", "assets/data/snes-titles.txt",
                   snes_games, &snes_game_count);
    WikiLive_Setup(&wikiGc, "gamecube", "assets/data/gamecube-titles.txt",
                   gamecube_games, &gamecube_game_count);
    WikiLive_Setup(&wikiMd, "megadrive", "assets/data/megadrive-titles.txt",
                   megadrive_games, &megadrive_game_count);
    PlatformArts_Load();
}

static void UnloadSystems(void) {
    for (int i = 0; i < SYSTEM_COUNT; i++) {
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

static bool sidebarOpen = false;
static float sidebarWidth = 0.0f;
static float targetSidebarWidth = 0.0f;
/* True while waiting for selected tile to shrink before expanding the menu. */
static bool sidebarExpandPending = false;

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
static bool sidebarClosing = false;

typedef enum {
    SCRAPE_IDLE = 0,
    SCRAPE_INDEX,
    SCRAPE_FILE,
    SCRAPE_DATES,   /* release year + month files, then done */
    SCRAPE_ROMDB,   /* No-Intro / Redump DAT for ROM identification (once per system) */
    SCRAPE_SCAN,    /* walk the title list without a curl in flight */
    SCRAPE_CHOOSE,  /* 2+ box-art candidates: wait for the user to pick one */
} ScrapePhase;

static ScrapePhase scrapePhase = SCRAPE_IDLE;
static bool scrapeBusy = false;
static bool scrapeCancel = false;
static bool scrapeReplace = false;
static int scrapeGame = 0;
static int scrapeMisses = 0;
static int scrapeActive = -1;
static NsoProc scrapeProc;
static char **scrapeNames = NULL;
static int scrapeNameCount = 0;
static char scrapeId[32];
static char scrapePart[2200];
static char scrapePart2[2200];   /* second download of the dates phase */
static bool scrapeIndexNext;     /* covers follow the dates phase */
static char scrapeDest[2200];
static int scrapeAliasHops = 0;   /* Named_Boxarts text alias follow, per file */
static NsoMsg scrapeMsg = { -1, 0, "" };
static bool scrapeOnly[MAX_GAMES];   /* with scrapeOnlyOn: covers of these games only (Select games) */
static bool scrapeOnlyOn = false;
static bool scrapeRomOnly = false;     /* next Start() is scoped to ROMs in roms/<System>/ */
static bool scrapeAutoPick = false;    /* Download all: pick the best No-Intro name, no picker */
static void ScrapeMenu_ChoicePrevPoll(void);
static void ScrapeMenu_ChoicePrevStop(void);
static Texture2D ScrapeMenu_ChoicePreview(void);
enum { SCRAPE_CHOICE_MAX = 16 };
static int scrapeChoiceN = 0;
static int scrapeChoiceCur = 0;
static const char *scrapeChoices[SCRAPE_CHOICE_MAX];
static char scrapeChoiceTitle[160];
/* Select games (SNES region list): scrape these titles instead of the catalog. */
static char scrapeListTitle[SNESLIST_MAX][SNESLIST_NAME];
static char scrapeListAlias[SNESLIST_MAX][SNESLIST_NAME];
static char scrapeListDest[SNESLIST_MAX][256];
static char scrapeListFile[SNESLIST_MAX][SNESLIST_NAME]; /* exact Named_Boxarts filename */
static int scrapeListCount = 0;
/* ROM identification: DAT keys of scrapeDbId, per-game DAT name (0 = not yet
 * hashed, 1 = not in the DAT, 2 = scrapeIdName), cover path for games with none. */
static RomIdDb scrapeDb;
static char scrapeDbId[32];
static unsigned char scrapeIdState[MAX_GAMES];
static char scrapeIdName[MAX_GAMES][200];
static char scrapeDerived[MAX_GAMES][256];

/* Settings-icon spin / highlight morph from sidebar width progress (rail→open maps to 0→1). */
static float gearSpinAngle = 0.0f;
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
    return sidebarOpen || sidebarClosing || sbWidthPhase != SB_WIDTH_IDLE
        || sidebarWidth > SidebarRailWidth() + 2.0f;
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
static void GameExit_Reset(void);
static void GameExit_Begin(void);
static void GameExit_Step(float dt);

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

static NsoMsg launchMsg = { -1, 0, "" };
static double launchMsgUntil;

static void LaunchMsg_Show(int id)
{
    Msg_Set(&launchMsg, id, 0, NULL);
    launchMsgUntil = GetTime() + 4.0;
}

static void LaunchMsg_Draw(Font font)
{
    char text[192];
    float sw, sh, fs, tw, pad, w, h, x, y;
    if (launchMsg.id < 0 || GetTime() >= launchMsgUntil) return;
    Msg_Format(&launchMsg, text, sizeof(text));
    if (!text[0] || font.texture.id == 0) return;
    sw = (float)GetScreenWidth();
    sh = (float)GetScreenHeight();
    fs = sh * 0.028f;
    tw = MeasureTextEx(font, text, fs, 1.0f).x;
    pad = sh * 0.018f;
    w = tw + pad * 2.0f;
    if (w > sw * 0.9f) w = sw * 0.9f;
    h = fs + pad;
    x = (sw - w) * 0.5f;
    y = sh * 0.86f;
    DrawRectangleRounded((Rectangle){ x, y, w, h }, 0.25f, 8,
                         (Color){ 20, 20, 20, 230 });
    DrawTextEx(font, text, (Vector2){ x + pad, y + (h - fs) * 0.5f },
               fs, 1.0f, WHITE);
}
static void GameEnter_Reset(void);
static void GameEnter_Begin(void);
static void GameEnter_Step(float dt);
static void BeginMosaicEnterIntro(void);
static bool GameMenuDirectory(char *out, size_t cap, const GameEntry *game);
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
static bool liveClosing = false;   /* Close Game: Live_Close after the exit fade parks it */
static int liveConfirm = 0;        /* 0 off, 1 open */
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
static HomeReturn homeReturn = HOME_RET_NONE;
static int homeRetSidebarItem = 0, homeRetSetRow = 0;
static bool homeRetPanelFocus = false, homeRetPad = false, homeRetGameSel = false;
static int homeRetSys = 0, homeRetGame = 0;
static float homeRetViewY = 0.0f;
static bool homeResumePending = false;
static int homeEnterGame = -1;
static float homeEnterViewY = 0.0f;
/* Home only: fade the system menu over a snapshot of the previous screen
 * (the game, or mosaic/manage). Other transitions are unchanged. */
#define HOME_XFADE_SEC 0.15f
typedef enum { HOME_XFADE_NONE = 0, HOME_XFADE_IN, HOME_XFADE_OUT } HomeXFadePhase;
static HomeXFadePhase homeXFade = HOME_XFADE_NONE;
static float homeXFadeT = 0.0f;
static Texture2D homeUnderlay;
static RenderTexture2D homeMenuRt;
static bool homeUnmapAfterFrame = false;
static bool homeResumeAfterFrame = false;
static bool homeApplyAfterFrame = false;

static void Live_Clear(void)
{
    if (homeReturn == HOME_RET_GAME) homeReturn = HOME_RET_NONE;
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
    liveClosing = false;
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
            char windowPath[1240];
            snprintf(windowPath, sizeof(windowPath), "%s/nso-menu-window", live.menuDir);
            FILE *fp = fopen(windowPath, "rb");
            if (fp) {
                if (fscanf(fp, "%lu", &live.window) != 1) live.window = 0;
                fclose(fp);
            }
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
static void Live_Resume(void)
{
    if (!live.parked) return;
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

static void Live_ConfirmInput(bool gpUp, bool gpDown, bool gpConfirm, bool gpBack)
{
    if (liveConfirm == 0) return;
    if (IsKeyPressed(KEY_UP) || gpUp || IsKeyPressed(KEY_DOWN) || gpDown) {
        liveConfirmSel = 1 - liveConfirmSel;
        Sfx_Play(SFX_NAVIGATE);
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
            if (next >= 0 && next < ActiveGameCount() && GameIsLaunchable(&ActiveGames()[next])) {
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

static void Live_ConfirmDraw(Font font)
{
    float t = liveConfirmT;
    if (t <= 0.0f) return;
    float e = t * t * (3.0f - 2.0f * t);
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    /* over the blurred grid: the pause menu's dark veil */
    DrawRectangle(0, 0, sw, sh, Fade(BLACK, 0.45f * e));
    const Color panel = { 240, 245, 244, 255 }, selInk = { 246, 80, 59, 255 };
    float k = fminf((float)sw / 1920.0f, (float)sh / 1080.0f);
    float fs = fmaxf(22.0f, roundf(36.0f * k));
    float rowH = fmaxf(40.0f, roundf(56.0f * k));
    float boxW = fminf((float)sw * 0.55f, 720.0f * k);
    float boxH = rowH * 3.4f;
    float bx = ((float)sw - boxW) * 0.5f;
    float by = ((float)sh - boxH) * 0.5f;
    char title[192];
    snprintf(title, sizeof(title), T(S_LIVE_CLOSE), live.title[0] ? live.title : "?");
    float tw = MeasureTextEx(font, title, fs, 0.0f).x;
    DrawTextEx(font, title, (Vector2){ bx + (boxW - tw) * 0.5f, by }, fs, 0.0f, Fade(WHITE, e));
    const char *labels[2] = { T(S_LIVE_YES), T(S_LIVE_NO) };
    for (int i = 0; i < 2; i++) {
        float ry = by + rowH * (1.2f + (float)i);
        bool sel = (i == liveConfirmSel);
        if (sel) DrawRectangleRec((Rectangle){ bx, ry, boxW, rowH }, Fade(panel, e));
        Color ink = Fade(sel ? selInk : WHITE, e);
        float lw = MeasureTextEx(font, labels[i], fs, 0.0f).x;
        DrawTextEx(font, labels[i], (Vector2){ bx + (boxW - lw) * 0.5f, ry + (rowH - fs) * 0.5f },
                   fs, 0.0f, ink);
    }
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

static const char *PadUi_BarText(void);   /* padui.h: the controller screen's own hint bar */
static float PadUi_RingProgress(int which);
static bool PadUi_SwallowBack(void);
static const char *Status_LegendText(void); /* statuspanel.h: X entry only on Scraper tab */
static const char *InfoBar_Text(InfoBarId id) {
    switch (id) {
        case INFO_BAR_MOSAIC:  return T(gridLifted ? S_MOVE_INFO : S_MOSAIC_INFO);
        case INFO_BAR_SIDEBAR:
            if (PadUi_BarText()) return PadUi_BarText();
            return scrapeBusy ? T(S_INFO_CANCEL) : T(S_SIDEBAR_INFO);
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
    if (p == &n64_platform)  return (int)SFX_COIN;
    if (p == &snes_platform) return (int)SFX_SNES;
    if (p == &nes_platform)  return (int)SFX_NES;
    return -1;
}
static bool enterJinglePending = false;
static int splashJingle = -1;   /* the select jingle started for this entry, -1 if none */


static bool screenSliding = false;
static float slideOffset = 0.0f;
static int slideDirection = 0; /* -1 enter mosaic, +1 back to systems */
/* Leaving a system's menu (slideDirection > 0): seconds into the gray fade-through (enteranim.h)
 * and whether the main menu has already replaced the games grid behind the layer. */
static float leaveT = 0.0f;
static bool leaveSwitched = false;
/* Fade-in clock of the leave-to-main-menu veil; -1 while fading out or holding
 * black until the system-card textures are loaded. */
static float leaveFadeInT = -1.0f;
/* Fade-to-black of that leave, in the spirit of SIDEBAR_WIDTH_LERP 0.44f
 * (snappy settle). Fade-in keeps ENTER_FADE_SEC. */
static const float LEAVE_FADE_OUT_SEC = 0.12f;


/* Bar-icon cursor (Switch home): a filled disc slightly lighter than the
 * pill (#4a4a4a) and a thin ring with a soft pastel gradient around the
 * circumference. The gradient rotates at the same GetTime()*3 rate as
 * MenuGlow. Diameter is computed from the bar height so the circle sits
 * fully inside the pill with a small equal top/bottom margin. Ring width
 * is 2.5% of the diameter plus 3px inward (outer radius stays put; the
 * fill shrinks). */
static const float MENU_BAR_CURSOR_MARGIN = 4.5f;   /* px at 1920, times kHud */
static const float MENU_BAR_CURSOR_RING = 0.025f;   /* fraction of diameter */
static const float MENU_BAR_CURSOR_RING_ADD = 3.0f; /* extra thickness toward center, px at 1920 */
static const Color MENU_BAR_CURSOR_FILL = { 74, 74, 74, 255 };     /* #4a4a4a */
static const Color MENU_BAR_LABEL_COL = { 94, 200, 240, 255 };     /* #5ec8f0 */

/* Pastel stops (Y-down UVs): BR mint, BL violet, TL pink/lavender, TR periwinkle. */
static const Color MENU_BAR_RING_COL[4] = {
    { 184, 232, 224, 255 },
    { 204, 180, 228, 255 },
    { 236, 204, 224, 255 },
    { 184, 204, 242, 255 },
};

static Image menuBarCursorImg;
static Texture2D menuBarCursorTex;
static Color *menuBarCursorPix;
static int menuBarCursorSize;

static void MenuBarCursorTex_Unload(void)
{
    if (menuBarCursorTex.id) UnloadTexture(menuBarCursorTex);
    menuBarCursorTex = (Texture2D){ 0 };
    /* Image.data is the same buffer; UnloadImage would free it. */
    if (menuBarCursorPix) {
        RL_FREE(menuBarCursorPix);
        menuBarCursorPix = NULL;
    }
    menuBarCursorImg = (Image){ 0 };
    menuBarCursorSize = 0;
}

static bool MenuBarCursorTex_Ensure(int size)
{
    if (size < 2) size = 2;
    if (menuBarCursorTex.id && menuBarCursorSize == size && menuBarCursorPix) return true;
    MenuBarCursorTex_Unload();
    menuBarCursorPix = (Color *)RL_CALLOC((size_t)size * (size_t)size, sizeof(Color));
    if (!menuBarCursorPix) return false;
    menuBarCursorImg = (Image){
        .data = menuBarCursorPix,
        .width = size,
        .height = size,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
    };
    menuBarCursorTex = LoadTextureFromImage(menuBarCursorImg);
    if (!menuBarCursorTex.id) {
        MenuBarCursorTex_Unload();
        return false;
    }
    SetTextureFilter(menuBarCursorTex, TEXTURE_FILTER_BILINEAR);
    menuBarCursorSize = size;
    return true;
}

static float MenuBarSmoothstep(float e0, float e1, float x)
{
    float t;
    if (e1 <= e0) return (x >= e1) ? 1.0f : 0.0f;
    t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

/* Slight saturation bump for the shared main-menu cursor (system tiles and dock). */
static Color MenuBarRingSaturate(Color c, float k)
{
    float r = (float)c.r, g = (float)c.g, b = (float)c.b;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b));
    float s;
    if (mx < 1.0f) return c;
    s = (mx - mn) / mx;
    if (s * k > 1.0f) k = 1.0f / s;
    r = mx - (mx - r) * k;
    g = mx - (mx - g) * k;
    b = mx - (mx - b) * k;
    if (r < 0.0f) r = 0.0f;
    if (r > 255.0f) r = 255.0f;
    if (g < 0.0f) g = 0.0f;
    if (g > 255.0f) g = 255.0f;
    if (b < 0.0f) b = 0.0f;
    if (b > 255.0f) b = 255.0f;
    return (Color){
        (unsigned char)(r + 0.5f),
        (unsigned char)(g + 0.5f),
        (unsigned char)(b + 0.5f),
        c.a
    };
}

static Color MenuBarRingGrad(float ang)
{
    /* Y-down: BR mint 0.125, BL violet 0.375, TL pink 0.625, TR periwinkle 0.875. */
    float t = ang * (0.5f / 3.14159265f);
    t -= floorf(t);
    const Color *c = MENU_BAR_RING_COL;
    int i0;
    float u;
    if (t >= 0.125f && t < 0.375f) { i0 = 0; u = (t - 0.125f) / 0.25f; }
    else if (t >= 0.375f && t < 0.625f) { i0 = 1; u = (t - 0.375f) / 0.25f; }
    else if (t >= 0.625f && t < 0.875f) { i0 = 2; u = (t - 0.625f) / 0.25f; }
    else {
        i0 = 3;
        u = ((t >= 0.875f) ? (t - 0.875f) : (t + 0.125f)) / 0.25f;
    }
    Color a = c[i0], b = c[(i0 + 1) & 3];
    Color col = {
        (unsigned char)(a.r + (int)((float)(b.r - a.r) * u + 0.5f)),
        (unsigned char)(a.g + (int)((float)(b.g - a.g) * u + 0.5f)),
        (unsigned char)(a.b + (int)((float)(b.b - a.b) * u + 0.5f)),
        255
    };
    return MenuBarRingSaturate(col, 1.15f);
}

static void DrawMenuBarCursor(Vector2 c, float diam, float ringW, float scale, float alpha)
{
    float pad = 2.0f;
    float side = diam + 2.0f * pad;
    int size = (int)ceilf(side);
    float cx, cy, outer, inner, angle, aa;
    if (!MenuBarCursorTex_Ensure(size)) return;
    cx = (float)size * 0.5f;
    cy = (float)size * 0.5f;
    outer = diam * 0.5f;
    inner = fmaxf(0.0f, outer - ringW);
    angle = (float)GetTime() * 3.0f;
    aa = 0.75f;   /* ~1px analytical AA */
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float px = (float)x + 0.5f - cx;
            float py = (float)y + 0.5f - cy;
            float d = sqrtf(px * px + py * py);
            float fillA = 1.0f - MenuBarSmoothstep(inner - aa, inner + aa, d);
            float ringA = MenuBarSmoothstep(inner - aa, inner + aa, d)
                        * (1.0f - MenuBarSmoothstep(outer - aa, outer + aa, d));
            float a = fillA + ringA;
            Color out = { 0, 0, 0, 0 };
            if (a > 0.001f) {
                Color fill = MENU_BAR_CURSOR_FILL;
                Color rg = MenuBarRingGrad(atan2f(py, px) + angle);
                float rf = (fill.r * fillA + rg.r * ringA) / a;
                float gf = (fill.g * fillA + rg.g * ringA) / a;
                float bf = (fill.b * fillA + rg.b * ringA) / a;
                if (a > 1.0f) a = 1.0f;
                out = (Color){
                    (unsigned char)(rf + 0.5f),
                    (unsigned char)(gf + 0.5f),
                    (unsigned char)(bf + 0.5f),
                    (unsigned char)(a * 255.0f + 0.5f)
                };
            }
            menuBarCursorPix[y * size + x] = out;
        }
    }
    UpdateTexture(menuBarCursorTex, menuBarCursorPix);
    /* Default shader only: a custom shader on the backbuffer left later
     * textured draws in the same frame (icons, label, HUD) invisible. */
    DrawTexturePro(menuBarCursorTex,
                   (Rectangle){ 0, 0, (float)size, (float)size },
                   (Rectangle){ c.x - (float)size * scale * 0.5f, c.y - (float)size * scale * 0.5f,
                                (float)size * scale, (float)size * scale },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
}

/* Rounded-rect outline around the selected system tile. Same pastel
 * gradient (including the shared 1.15x saturation bump), GetTime()*3
 * spin, and 0.75px analytical AA as the dock cursor. The ring sits
 * just outside the tile with the same shortened gap as before. */
static void MenuSelectRingParams(float size, float *gapT, float *ringT)
{
    /* Old reach was gap 0.015 + ring 0.02 = 0.035 of the tile (13.51px at 386).
     * Shorten both by 27.5% so the outline sits closer to the tile. */
    *gapT = size * 0.015f * 0.725f;
    *ringT = size * 0.02f * 0.725f;
}

static float SdRoundBox(float px, float py, float hx, float hy, float rad)
{
    float qx = fabsf(px) - (hx - rad);
    float qy = fabsf(py) - (hy - rad);
    float mx = (qx > 0.0f) ? qx : 0.0f;
    float my = (qy > 0.0f) ? qy : 0.0f;
    float inside = (qx > qy) ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(mx * mx + my * my) + inside - rad;
}

static Texture2D sysCursorTex;
static Color *sysCursorPix;
static float *sysCursorAng;
static float *sysCursorA;
static int *sysCursorIdx;
static int sysCursorN, sysCursorSize;
static float sysCursorCard, sysCursorRad, sysCursorInner, sysCursorOuter;

static void SysCursorTex_Unload(void)
{
    if (sysCursorTex.id) UnloadTexture(sysCursorTex);
    sysCursorTex = (Texture2D){ 0 };
    if (sysCursorPix) { RL_FREE(sysCursorPix); sysCursorPix = NULL; }
    if (sysCursorAng) { RL_FREE(sysCursorAng); sysCursorAng = NULL; }
    if (sysCursorA) { RL_FREE(sysCursorA); sysCursorA = NULL; }
    if (sysCursorIdx) { RL_FREE(sysCursorIdx); sysCursorIdx = NULL; }
    sysCursorN = sysCursorSize = 0;
}

static bool SysCursorTex_Ensure(float card, float radius, float inner, float outer)
{
    const float aa = 0.75f;
    float reach = fmaxf(outer, 0.0f) + aa + 2.0f;
    int size = (int)ceilf(card + 2.0f * reach);
    int n, x, y;
    float cx, cy, hx, hy;
    Image img;

    if (size < 2) size = 2;
    if (sysCursorTex.id && sysCursorPix && sysCursorSize == size
        && fabsf(sysCursorCard - card) < 0.01f && fabsf(sysCursorRad - radius) < 0.01f
        && fabsf(sysCursorInner - inner) < 0.01f && fabsf(sysCursorOuter - outer) < 0.01f)
        return true;

    SysCursorTex_Unload();
    n = size * size;
    sysCursorPix = (Color *)RL_CALLOC((size_t)n, sizeof(Color));
    sysCursorAng = (float *)RL_CALLOC((size_t)n, sizeof(float));
    sysCursorA = (float *)RL_CALLOC((size_t)n, sizeof(float));
    sysCursorIdx = (int *)RL_CALLOC((size_t)n, sizeof(int));
    if (!sysCursorPix || !sysCursorAng || !sysCursorA || !sysCursorIdx) {
        SysCursorTex_Unload();
        return false;
    }
    cx = (float)size * 0.5f;
    cy = (float)size * 0.5f;
    hx = card * 0.5f;
    hy = card * 0.5f;
    if (radius > hx) radius = hx;
    if (radius < 0.5f) radius = 0.5f;
    sysCursorN = 0;
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            int i = y * size + x;
            float px = (float)x + 0.5f - cx;
            float py = (float)y + 0.5f - cy;
            float d = SdRoundBox(px, py, hx, hy, radius);
            float ringA = MenuBarSmoothstep(inner - aa, inner + aa, d)
                        * (1.0f - MenuBarSmoothstep(outer - aa, outer + aa, d));
            if (ringA < 0.001f) continue;
            sysCursorAng[i] = atan2f(py, px);
            sysCursorA[i] = ringA;
            sysCursorIdx[sysCursorN++] = i;
        }
    }
    img = (Image){
        .data = sysCursorPix,
        .width = size,
        .height = size,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
    };
    sysCursorTex = LoadTextureFromImage(img);
    if (!sysCursorTex.id) {
        SysCursorTex_Unload();
        return false;
    }
    SetTextureFilter(sysCursorTex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(sysCursorTex, TEXTURE_WRAP_CLAMP);
    sysCursorSize = size;
    sysCursorCard = card;
    sysCursorRad = radius;
    sysCursorInner = inner;
    sysCursorOuter = outer;
    return true;
}

static void DrawMenuSelectRing(Rectangle tile, float radius, float gapT, float ringT, float scale, float alpha)
{
    float inner, outer, ang0, sz, dz;
    int i;

    if (radius <= 0.0f || gapT <= 0.0f || ringT <= 0.0f) return;
    inner = gapT;
    outer = gapT + ringT;
    if (!SysCursorTex_Ensure(tile.width, radius, inner, outer)) return;

    ang0 = (float)GetTime() * 3.0f;
    for (i = 0; i < sysCursorN; i++) {
        int p = sysCursorIdx[i];
        float a = sysCursorA[p];
        Color rg = MenuBarRingGrad(sysCursorAng[p] + ang0);
        if (a > 1.0f) a = 1.0f;
        sysCursorPix[p] = (Color){
            rg.r, rg.g, rg.b,
            (unsigned char)(a * 255.0f + 0.5f)
        };
    }
    UpdateTexture(sysCursorTex, sysCursorPix);
    sz = (float)sysCursorSize;
    dz = sz * scale;   /* the lift / dip scales the baked ring, no re-bake per frame */
    DrawTexturePro(sysCursorTex,
                   (Rectangle){ 0, 0, sz, sz },
                   (Rectangle){ tile.x + (tile.width - dz) * 0.5f,
                                tile.y + (tile.height - dz) * 0.5f, dz, dz },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
}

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
static const float SYS_ROW_SCROLL_SEC = 0.30f;    /* edge pan, ease-out */

static float sysScrollX    = 0.0f;   /* 1920-space x of tile 0 */
static float sysScrollFrom = 0.0f;
static float sysScrollTo   = 0.0f;
static float sysScrollT    = 1.0f;
static bool  sysScrollInited;

static float StatusHudK(float sw, float sh);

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
static float SystemTileScale(int i);
static Rectangle SystemTileRect(int i, float *radius) {
    SystemRowLayout L = SystemRow((float)GetScreenWidth(), (float)GetScreenHeight());
    float s = SystemTileScale(i), c = L.card * s;
    float x = L.x0 + (float)i * (L.card + L.gap) - (c - L.card) * 0.5f;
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
#define MENU_BAR_ICON_COUNT   3
enum { MENU_BAR_DL = 0, MENU_BAR_CTL = 1, MENU_BAR_PWR = 2 };   /* menuBarFocus */
static bool ctlOpen;   /* the Controllers screen (ctl_ui.h) */
static bool updOpen;   /* the Updates screen (upd_ui.h) */
static void Upd_Open(void);
static void Upd_Close(void);
static void Upd_Input(bool up, bool down, bool ok, bool back);
static void Upd_DrawSmooth(float sw, float sh);
static void Ctl_Draw(float sw, float sh);
static void Ctl_DrawSmooth(float sw, float sh);
static bool uiInRt;   /* drawing into an offscreen target already (the home cross-fade) */
static int Ctl_PlayerOfPad(int gp);
static int Ctl_BatteryOfPad(int gp);
static int Ctl_N64Pad(void);
static NsoPadLink Ctl_LinkOfPad(int gp);
static int Ctl_TypeOfPad(int gp);
static void Ctl_DrawType(Rectangle a, int type, bool dim, Color bg);
static void Ctl_TipPoll(void);
static void Ctl_TipPush(int gp);
struct CtlTip { char name[128]; int player, type; bool gone; };   /* gone: a disconnect tip */
typedef struct CtlTip CtlTip;
static bool Ctl_TipCurrent(const CtlTip **out);
static void Ctl_DrawPlayerBar(float cx0, float bot, float boxW, float boxH, float step, float scale,
                              float ledGap, float sq, float g, Color bg);
static Font statusNerdFont;
static bool statusNerdLoaded;
static Font menuBarFont;
static bool menuBarFontLoaded;
/* ---- Self-update (Downloads button, the Updates screen in upd_ui.h). On startup, every 6 hours and when
 * the Updates screen opens (after 10 minutes), a worker thread (updcore.h, plain C: no curl, sh, tar or
 * sha256sum process) asks the GitHub API for the latest nso-dev/nso release; if its tag is newer than
 * NSO_VERSION the download icon glows with "Update Available". Update on the Updates screen runs the
 * install on the same worker: download (its bytes shown live), SHA-256 check when GitHub reports one,
 * gzip + tar extraction to a temp dir inside the install dir, ELF check of nso + mednafen, swap by
 * rename with rollback; then NSO execv()s the new binary. Offline or on any error nothing changes.
 * Only the release build (NSO_RELEASE) installs: a dev tree never overwrites itself, except into
 * NSO_UPDATE_DIR (tests). NSO_UPDATE_API overrides the API URL (file:// or http:// mock for tests). ---- */
#ifndef NSO_VERSION
#define NSO_VERSION "0.2.2"
#endif
static bool nsoQuit = false;
typedef enum { UPD_IDLE = 0, UPD_CHECKING, UPD_LATEST, UPD_OFFLINE, UPD_AVAILABLE, UPD_INSTALLING, UPD_RESTARTING } UpdState;
typedef enum { UPD_STAGE_START = 0, UPD_STAGE_DOWNLOAD, UPD_STAGE_VERIFY, UPD_STAGE_EXTRACT, UPD_STAGE_INSTALL } UpdStage;
static UpdState updState = UPD_IDLE;
static UpdStage updStage;
static char updTag[64];
static UpdateInfo updInfo;
static char updSummary[2048];
static int updSummaryN, updMore;
static long long updGot, updTotal;  /* bytes downloaded so far / the package's size */
static double updCheckedAt = -1e9, updRestartAt;
static bool updFailed;              /* the last install failed (nothing changed) */
static UpdJob updJob;
static char updDest[2300];
static bool updAnyUrl;
static double updFailUntil;
static bool nsoRestart;
static char nsoSelfPath[2400];
static char **nsoArgv;

/* Where an update installs: the release's own folder; a dev build only into NSO_UPDATE_DIR. "" = none. */
static const char *Update_DestDir(void)
{
#ifndef _WIN32
    const char *t = getenv("NSO_UPDATE_DIR");
    if (t && t[0]) return t;
#ifdef NSO_RELEASE
    return NsoExeDir();
#endif
#endif
    return "";
}

static bool Update_CanInstall(void) { return Update_DestDir()[0] != '\0'; }

static void Update_Start(void)
{
    const char *api = getenv("NSO_UPDATE_API");
    if (updState == UPD_CHECKING || updState == UPD_INSTALLING || updState == UPD_RESTARTING) return;
    if (atomic_load(&updJob.running)) return;
    updAnyUrl = api && api[0];
    if (!updAnyUrl) api = UPDATE_API_LATEST;
    snprintf(updJob.url, sizeof(updJob.url), "%s", api);
    updJob.kind = UPDJ_CHECK;
    updCheckedAt = GetTime();
    if (UpdJob_Start(&updJob)) updState = UPD_CHECKING;
    else if (updState != UPD_AVAILABLE) updState = UPD_OFFLINE;
}

/* A check when the last one is older than maxAge seconds; a failed one (offline) is retried after a minute
 * at most, never in a loop; Check Again (Update_Start) asks at once. */
static void Update_CheckIfStale(double maxAge)
{
    double age = GetTime() - updCheckedAt;
    if (updState == UPD_CHECKING || updState == UPD_INSTALLING || updState == UPD_RESTARTING) return;
    if (updState == UPD_IDLE || age >= maxAge || (updState == UPD_OFFLINE && age >= 60.0)) Update_Start();
}

static void Update_Poll(void)
{
    if (updState == UPD_RESTARTING) {   /* "Restarting NSO..." stays up a moment, then the new binary starts */
        if (GetTime() >= updRestartAt) { nsoRestart = true; nsoQuit = true; }
        return;
    }
    if (updState != UPD_CHECKING && updState != UPD_INSTALLING) {
        Update_CheckIfStale(6.0 * 3600.0);   /* without anyone asking: every 6 hours */
        return;
    }
    if (updState == UPD_INSTALLING) {   /* live progress straight from the worker */
        updStage = (UpdStage)atomic_load(&updJob.stage);
        updGot = atomic_load(&updJob.got);
        updTotal = atomic_load(&updJob.total);
    }
    if (!UpdJob_Done(&updJob)) return;
    if (updState == UPD_CHECKING) {
        UpdateInfo info;
        updState = UPD_OFFLINE;
        if (updJob.result == 0 && updJob.body && Update_ParseInfo(updJob.body, &info, updAnyUrl)) {
            updInfo = info;
            snprintf(updTag, sizeof(updTag), "%s", info.tag);
            updSummaryN = Update_Summary(info.body, updSummary, sizeof(updSummary), 6, &updMore);
            if (Update_VersionNewer(info.tag, NSO_VERSION)) {
                updState = UPD_AVAILABLE;
                fprintf(stderr, "NSO: update %s available (running %s)\n", updTag, NSO_VERSION);
            } else {
                updState = UPD_LATEST;
            }
        }
        free(updJob.body);
        updJob.body = NULL;
        updJob.bodyN = updJob.bodyCap = 0;
    } else if (updJob.result == 0) {
        updStage = UPD_STAGE_INSTALL;
        updState = UPD_RESTARTING;
        updRestartAt = GetTime() + 1.2;
        snprintf(nsoSelfPath, sizeof(nsoSelfPath), "%s/nso", updDest);   /* the new binary */
    } else {
        fprintf(stderr, "NSO: update failed (code %d), nothing changed\n", updJob.result);
        updState = UPD_AVAILABLE;
        updFailed = true;
        updFailUntil = GetTime() + 5.0;
    }
}

/* Update on the Updates screen: only does anything when an update is waiting and can be installed. */
static bool Update_Install(void)
{
    if (updState != UPD_AVAILABLE || !Update_CanInstall() || atomic_load(&updJob.running)) return false;
    snprintf(updDest, sizeof(updDest), "%s", Update_DestDir());
    snprintf(updJob.url, sizeof(updJob.url), "%s", updInfo.url);
    snprintf(updJob.digest, sizeof(updJob.digest), "%s", updInfo.digest);
    snprintf(updJob.dest, sizeof(updJob.dest), "%s", updDest);
    updJob.size = updInfo.size;
    updJob.kind = UPDJ_INSTALL;
    if (!UpdJob_Start(&updJob)) { updFailed = true; updFailUntil = GetTime() + 5.0; return false; }
    updState = UPD_INSTALLING;
    updStage = UPD_STAGE_START;
    updGot = 0;
    updTotal = updInfo.size;
    updFailed = false;
    updFailUntil = 0.0;
    return true;
}

static bool Update_Glow(void) { return updState == UPD_AVAILABLE || updState == UPD_INSTALLING || updState == UPD_RESTARTING; }

static int menuBarFocus = -1;     /* -1 = system cards, else MENU_BAR_DL / _CTL / _PWR */
static bool powerDialogOpen = false;
static int powerDialogRow = 2;    /* Cancel is the default */

static const Color STATUS_INK     = { 227, 229, 228, 255 };
static const Color STATUS_DIM     = { 129, 131, 130, 255 };
static const Color STATUS_LED_ON  = { 156, 217,  79, 255 };
static const Color STATUS_LED_OFF = { 129, 131, 130, 255 };

static float StatusHudK(float sw, float sh)
{
    float k = sw / 1920.0f;
    float ky = sh / 1080.0f;
    if (ky < k) k = ky;
    if (k < 0.01f) k = 1.0f;
    return k;
}

static void StatusCpUtf8(int cp, char out[5])
{
    if (cp < 0x80) {
        out[0] = (char)cp; out[1] = 0;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = 0;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = 0;
    } else {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        out[4] = 0;
    }
}

static Vector2 StatusMeasureCp(Font font, int cp, float size)
{
    char u[5];
    StatusCpUtf8(cp, u);
    return MeasureTextEx(font, u, size, 0.0f);
}

static float StatusDrawCp(Font font, int cp, float x, float midY, float size, Color c)
{
    Vector2 m = StatusMeasureCp(font, cp, size);
    if (m.x <= 1.0f) return 0.0f;
    DrawTextCodepoint(font, cp, (Vector2){ x, midY - m.y * 0.5f }, size, c);
    return m.x;
}

static float StatusGlyphInkH(Font font, int cp, float size)
{
    int i = GetGlyphIndex(font, cp);
    if (i < 0 || font.recs[i].height <= 0.0f) return 0.0f;
    return font.recs[i].height * (size / (float)font.baseSize);
}

static float StatusGlyphOffY(Font font, int cp, float size)
{
    int i = GetGlyphIndex(font, cp);
    if (i < 0) return 0.0f;
    return (float)font.glyphs[i].offsetY * (size / (float)font.baseSize);
}

/* Draw cp so its ink is the same height as inkH and vertically centred on midY. */
static float StatusDrawCpMatched(Font font, int cp, float x, float midY,
                                 float size, float inkH, Color c)
{
    Vector2 m = StatusMeasureCp(font, cp, size);
    float offY = StatusGlyphOffY(font, cp, size);
    if (m.x <= 1.0f) return 0.0f;
    DrawTextCodepoint(font, cp, (Vector2){ x, midY - offY - inkH * 0.5f }, size, c);
    return m.x;
}

static void StatusDrawText(Font font, const char *s, float x, float midY, float size, Color c)
{
    Vector2 m = MeasureTextEx(font, s, size, 0.0f);
    DrawTextEx(font, s, (Vector2){ x, midY - m.y * 0.5f }, size, 0.0f, c);
}

static int StatusBatteryGlyph(int cap)
{
    if (cap >= 90) return STATUS_NERD_BAT_FULL;
    if (cap >= 65) return STATUS_NERD_BAT_75;
    if (cap >= 40) return STATUS_NERD_BAT_50;
    if (cap >= 15) return STATUS_NERD_BAT_25;
    return STATUS_NERD_BAT_0;
}

static int StatusWifiGlyph(int wifi)
{
    if (wifi == SYSSTATUS_WIFI_ON) return STATUS_NERD_WIFI;
    if (wifi == SYSSTATUS_WIFI_DISCONNECTED) return STATUS_NERD_WIFI_DISC;
    return STATUS_NERD_WIFI_OFF;
}

static int Pad_N64Index(void);
static NsoPadLink Pad_LinkNow(void);

static void DrawSystemMenuHud(float offsetX, float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    const float fs = 44.0f * k;
    const float midTop = 113.5f * k;
    Font textFont = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    SysStatus st;
    float x, gapTw, gapWp, gapPb, iconWifi, iconBat;
    char percent[8];
    Vector2 timeM, pctM, optM, startM, aM;
    float iconHint, midBot, startX, aX, optX, plusH, aH0, aSize;
    float bodyCx, bodyBot;

    SysStatus_Poll(&st, GetTime());

    /* Top right: time, Wi-Fi, [percent + battery]. Right-aligned to sw-72. */
    timeM = MeasureTextEx(textFont, st.time, fs, 0.0f);
    gapTw = 29.0f * k;
    gapWp = 31.0f * k;
    gapPb = 22.0f * k;
    iconWifi = 32.0f * k;
    iconBat = 36.0f * k;
    x = sw - 72.0f * k;
    if (st.hasBattery && statusNerdLoaded) {
        int bcp = StatusBatteryGlyph(st.capacity);
        Vector2 bm = StatusMeasureCp(statusNerdFont, bcp, iconBat);
        Vector2 boltM = { 0 };
        if (st.charging) boltM = StatusMeasureCp(statusNerdFont, STATUS_NERD_BOLT, iconBat * 0.72f);
        if (st.charging && boltM.x > 1.0f) {
            x -= boltM.x;
            StatusDrawCp(statusNerdFont, STATUS_NERD_BOLT, x, midTop, iconBat * 0.72f, STATUS_INK);
            x -= 6.0f * k;
        }
        x -= bm.x;
        StatusDrawCp(statusNerdFont, bcp, x, midTop, iconBat, STATUS_INK);
        x -= gapPb;
        snprintf(percent, sizeof(percent), "%d%%", st.capacity);
        pctM = MeasureTextEx(textFont, percent, fs, 0.0f);
        x -= pctM.x;
        StatusDrawText(textFont, percent, x, midTop, fs, STATUS_INK);
        x -= gapWp;
    }
    if (statusNerdLoaded) {
        int wcp = StatusWifiGlyph(st.wifi);
        Vector2 wm = StatusMeasureCp(statusNerdFont, wcp, iconWifi);
        Color wc = (st.wifi == SYSSTATUS_WIFI_ON) ? STATUS_INK : STATUS_DIM;
        x -= wm.x;
        StatusDrawCp(statusNerdFont, wcp, x, midTop, iconWifi, wc);
        x -= gapTw;
    }
    StatusDrawText(textFont, st.time, x - timeM.x, midTop, fs, STATUS_INK);

    /* Bottom right: Options   (🅐) Start — no key binds.
     * A is the same 🅐 glyph as the games-menu legend, scaled so its ink
     * height and vertical alignment match nf-fa-circle_plus. */
    midBot = sh - 61.0f * k;
    iconHint = 36.0f * k;
    startM = MeasureTextEx(textFont, "Start", fs, 0.0f);
    optM = MeasureTextEx(textFont, "Options", fs, 0.0f);
    plusH = (statusNerdLoaded
             ? StatusGlyphInkH(statusNerdFont, STATUS_NERD_CIRCLE_PLUS, iconHint)
             : iconHint);
    aH0 = StatusGlyphInkH(textFont, STATUS_A_GLYPH, iconHint);
    aSize = (aH0 > 0.1f && plusH > 0.1f) ? iconHint * (plusH / aH0) : iconHint;
    aM = StatusMeasureCp(textFont, STATUS_A_GLYPH, aSize);
    if (menuBarFocus >= 0) {
        Vector2 okM = MeasureTextEx(textFont, "OK", fs, 0.0f);
        float okX = sw - 97.0f * k - okM.x;
        aX = okX - 15.0f * k - aM.x;
        StatusDrawCpMatched(textFont, STATUS_A_GLYPH, aX, midBot, aSize, plusH, STATUS_INK);
        StatusDrawText(textFont, "OK", okX, midBot, fs, STATUS_INK);
    } else {
        startX = sw - 97.0f * k - startM.x;
        aX = startX - 15.0f * k - aM.x;
        optX = aX - 43.0f * k - optM.x;
        StatusDrawText(textFont, "Options", optX, midBot, fs, STATUS_INK);
        StatusDrawCpMatched(textFont, STATUS_A_GLYPH, aX, midBot, aSize, plusH, STATUS_INK);
        StatusDrawText(textFont, "Start", startX, midBot, fs, STATUS_INK);
    }

    /* Bottom left: one mini pad + its player lights per connected pad, player order (ctl_ui.h). */
    {
        float boxW = 120.0f * k, boxH = 76.0f * k;
        bodyCx = offsetX + 131.5f * k;
        bodyBot = sh - 36.5f * k;
        Ctl_DrawPlayerBar(bodyCx, bodyBot, boxW, boxH, boxW + 28.0f * k, k, 10.0f * k, 12.0f * k, 5.0f * k, MENU_BG);
    }
}




/* Pill under the system cards (Switch-home dock). Sizes are 1:1 at 1920x1080,
 * then scaled slightly down. Width follows the items (slots + equal end pads)
 * and the bar is centred horizontally. Vertically it sits in the middle of the
 * space between the cards and the bottom Options/Start legend, so both gaps match. */
static const Color MENU_BAR_FILL = { 58, 58, 58, 255 };     /* #3a3a3a */
static const Color MENU_BAR_ICON_COL = { 192, 192, 192, 255 }; /* #c0c0c0 */
static const float MENU_BAR_H = 140.0f;
static const float MENU_BAR_ICON = 84.0f;
static const float MENU_BAR_END_PAD = 5.0f;      /* circle edge to bar end, px at 1920 */
static const float MENU_BAR_CIRCLE_GAP = 20.0f;  /* gap between cursor circles, px at 1920 */
static const float MENU_BAR_SCALE = 0.85f;

/* Home motion (Switch 2): the tile ring glides between tiles, the focused tile lifts a little and
 * dips on A, the dock cursor glides between icons and scales in
 * when focus moves down from the row, and the Power dialog zooms in/out. Input never waits on these. */
static const float SYS_RING_GLIDE_SEC = 0.13f;
static const float SYS_FOCUS_LIFT     = 0.025f;   /* focused tile scale: 1 + this */
static const float SYS_PRESS_SEC      = 0.16f;
static const float SYS_PRESS_DIP      = 0.04f;
static const float HOME_TITLE_SEC     = 0.18f;
static const float HOME_FOCUS_SWAP_SEC = 0.12f;   /* ring <-> dock cursor fade */
static const float POWER_DLG_SEC      = 0.16f;
static const Color SYS_SLOT_EMPTY     = { 38, 38, 38, 255 };   /* the row's empty slots */

static float sysRingI, sysRingFrom, sysRingTo, sysRingT = 1.0f;
static bool sysRingInited;
static float sysFocus[sizeof(systems) / sizeof(systems[0])];
static float sysPressT = 1.0f;
static float sysRowFocusA = 1.0f;     /* 1 = the row has focus (ring + title shown) */
static float barFocusA = 0.0f;        /* 1 = the dock has focus */
static float barCurI, barCurFrom, barCurTo, barCurT = 1.0f;
static int barPrevFocus = -1;
static float barIconF[MENU_BAR_ICON_COUNT];
static float barLabelT = 1.0f;
static float powerDlgA = 0.0f;

static void HomeApproach(float *v, float target, float sec, float dt)
{
    float step = (sec > 0.0f) ? dt / sec : 1.0f;
    if (*v < target) { *v += step; if (*v > target) *v = target; }
    else if (*v > target) { *v -= step; if (*v < target) *v = target; }
}

static void HomeGlide(float *cur, float *from, float *to, float *t, float want, float sec, float dt)
{
    if (want != *to) { *from = *cur; *to = want; *t = 0.0f; }
    if (*t < 1.0f) {
        *t += dt / sec;
        if (*t > 1.0f) *t = 1.0f;
        *cur = *from + (*to - *from) * HomeEaseOut(*t);
    }
}

static void HomeAnim_Press(void) { sysPressT = 0.0f; }

static void HomeAnim_Update(float dt)
{
    bool row = menuBarFocus < 0;
    if (!sysRingInited) {
        sysRingI = sysRingFrom = sysRingTo = (float)currentSystem;
        sysRingT = 1.0f;
        sysRingInited = true;
    }
    HomeGlide(&sysRingI, &sysRingFrom, &sysRingTo, &sysRingT, (float)currentSystem, SYS_RING_GLIDE_SEC, dt);
    for (int i = 0; i < SYSTEM_COUNT; i++)
        HomeApproach(&sysFocus[i], (row && i == currentSystem) ? 1.0f : 0.0f, 0.14f, dt);
    if (sysPressT < 1.0f) { sysPressT += dt / SYS_PRESS_SEC; if (sysPressT > 1.0f) sysPressT = 1.0f; }
    HomeApproach(&sysRowFocusA, row ? 1.0f : 0.0f, HOME_FOCUS_SWAP_SEC, dt);
    HomeApproach(&barFocusA, row ? 0.0f : 1.0f, HOME_FOCUS_SWAP_SEC, dt);
    if (!row) {
        if (barPrevFocus < 0) {   /* coming down from the row: the cursor appears on the icon, no glide */
            barCurI = barCurFrom = barCurTo = (float)menuBarFocus;
            barCurT = 1.0f;
            barLabelT = 0.0f;
        } else if (barPrevFocus != menuBarFocus) {
            barLabelT = 0.0f;
        }
        HomeGlide(&barCurI, &barCurFrom, &barCurTo, &barCurT, (float)menuBarFocus, SYS_RING_GLIDE_SEC, dt);
    }
    if (barLabelT < 1.0f) { barLabelT += dt / HOME_TITLE_SEC; if (barLabelT > 1.0f) barLabelT = 1.0f; }
    barPrevFocus = menuBarFocus;
    for (int i = 0; i < MENU_BAR_ICON_COUNT; i++)
        HomeApproach(&barIconF[i], (menuBarFocus == i) ? 1.0f : 0.0f, 0.14f, dt);
    HomeApproach(&powerDlgA, powerDialogOpen ? 1.0f : 0.0f, POWER_DLG_SEC, dt);
}

static float SystemTileScale(int i)
{
    float s;
    if (i < 0 || i >= SYSTEM_COUNT) return 1.0f;
    s = 1.0f + SYS_FOCUS_LIFT * HomeEaseOut(sysFocus[i]);
    if (i == currentSystem && sysPressT < 1.0f) s *= 1.0f - SYS_PRESS_DIP * sinf(sysPressT * 3.14159265f);
    return s;
}

static void DrawSystemMenuBar(float offsetX, float sw, float sh, SystemRowLayout L)
{
    const float kHud = StatusHudK(sw, sh);
    const float k = kHud * MENU_BAR_SCALE;
    float margin = MENU_BAR_CURSOR_MARGIN * kHud;
    float endPad = MENU_BAR_END_PAD * kHud;
    float gap = MENU_BAR_CIRCLE_GAP * kHud;
    float bh = MENU_BAR_H * k;
    float diam = fmaxf(1.0f, bh - 2.0f * margin);
    /* Horizontal: 5px end pad (circle edge to bar edge) and 20px gap
     * between the two cursor circles, at 1920x1080. Vertical margin and
     * circle size are unchanged. */
    float span = diam + gap;
    float pad = endPad + diam * 0.5f;
    float bw = diam + 2.0f * endPad + (float)(MENU_BAR_ICON_COUNT - 1) * span;
    Font textFont = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    float fs = 44.0f * kHud, midBot = sh - 61.0f * kHud, plusH, textH, legendTop, cardsBot;
    float bx, by, midY, icon, firstCx;
    textH = MeasureTextEx(textFont, "Start", fs, 0.0f).y;
    plusH = statusNerdLoaded
          ? StatusGlyphInkH(statusNerdFont, STATUS_NERD_CIRCLE_PLUS, 36.0f * kHud)
          : 36.0f * kHud;
    legendTop = midBot - fmaxf(textH, plusH) * 0.5f;
    cardsBot = L.y + L.card;
    bx = offsetX + (sw - bw) * 0.5f;
    by = cardsBot + (legendTop - cardsBot - bh) * 0.5f;
    midY = by + bh * 0.5f;
    icon = MENU_BAR_ICON * k;
    firstCx = bx + pad;
    const int cps[MENU_BAR_ICON_COUNT] = { MENU_BAR_DOWNLOAD, MENU_BAR_CONTROLLERS, MENU_BAR_POWER };
    Rectangle bar = { bx, by, bw, bh };

    DrawRectangleRounded(bar, 1.0f, 64, MENU_BAR_FILL);
    if (!menuBarFontLoaded) return;
    {
        float ringW = diam * MENU_BAR_CURSOR_RING + MENU_BAR_CURSOR_RING_ADD * kHud;
        float fa = HomeEaseOut(barFocusA);
        for (int i = 0; i < MENU_BAR_ICON_COUNT; i++) {   /* the halo of a waiting update, under everything */
            float cx = firstCx + (float)i * span;
            if (i == MENU_BAR_DL && Update_Glow()) {   /* a soft, slowly breathing halo behind the download icon */
                float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 2.2f);
                for (int g = 6; g >= 1; g--)
                    DrawCircleV((Vector2){ cx, midY }, diam * (0.47f + 0.075f * (float)g * (0.85f + 0.15f * pulse)),
                                Fade(MENU_BAR_LABEL_COL, (0.035f + 0.05f * pulse) * (float)(7 - g) / 6.0f));
            }
        }
        if (fa > 0.001f)   /* the cursor glides between icons and scales in when focus comes down */
            DrawMenuBarCursor((Vector2){ firstCx + barCurI * span, midY }, diam, ringW, 0.86f + 0.14f * fa, fa);
        for (int i = 0; i < MENU_BAR_ICON_COUNT; i++) {
            float cx = firstCx + (float)i * span;
            bool sel = (menuBarFocus == i);
            bool glow = (i == MENU_BAR_DL && Update_Glow());
            float f = HomeEaseOut(barIconF[i]);
            float isz = icon * (1.0f + 0.06f * f);
            Color ic = (glow || sel) ? WHITE : MENU_BAR_ICON_COL;
            Vector2 m;
            if (!glow) ic = ColorLerp(MENU_BAR_ICON_COL, WHITE, f);
            m = StatusMeasureCp(menuBarFont, cps[i], isz);
            StatusDrawCp(menuBarFont, cps[i], cx - m.x * 0.5f, midY, isz, ic);
            if (i == MENU_BAR_DL && (Update_Glow() || GetTime() < updFailUntil)) {
                /* the legend above the icon, always on while an update waits (no need to select it) */
                char note[96];
                float nfs = 32.0f * kHud;
                Vector2 nm;
                if (GetTime() < updFailUntil) snprintf(note, sizeof(note), "%s", T(S_UPD_FAILED));
                else if (updState == UPD_INSTALLING || updState == UPD_RESTARTING)
                    snprintf(note, sizeof(note), T(S_UPD_INSTALLING), updTag);
                else snprintf(note, sizeof(note), "%s", T(S_UPD_BADGE));
                nm = MeasureTextEx(textFont, note, nfs, 0.0f);
                {
                    float nx = fmaxf(cx - nm.x * 0.5f, 8.0f * kHud), ny = by - nm.y - 14.0f * kHud;
                    float a = 0.8f + 0.2f * sinf((float)GetTime() * 2.2f);
                    DrawTextEx(textFont, note, (Vector2){ nx, ny }, nfs, 0.0f, Fade(MENU_BAR_LABEL_COL, a));
                }
            }
            if (sel) {   /* the focused icon's name floats under it, fading/rising in on each move */
                const char *lab = T(i == MENU_BAR_PWR ? S_BAR_SHUTDOWN : i == MENU_BAR_CTL ? S_BAR_CONTROLLERS : S_BAR_DOWNLOADS);
                float lfs = 36.0f * kHud, u = HomeEaseOut(barLabelT);
                Vector2 lm = MeasureTextEx(textFont, lab, lfs, 0.0f);
                float ly = midY + diam * 0.5f + 10.0f * kHud + (1.0f - u) * 6.0f * kHud;
                float lx = fminf(fmaxf(cx - lm.x * 0.5f, offsetX + 24.0f * kHud), offsetX + sw - 24.0f * kHud - lm.x);
                DrawTextEx(textFont, lab, (Vector2){ lx, ly }, lfs, 0.0f,
                           Fade(MENU_BAR_LABEL_COL, u * fa));
            }
        }
    }
}

static void DrawPowerDialog(float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    Font font = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    const float a = HomeEaseOut(powerDlgA), z = 0.94f + 0.06f * a;   /* zoom + fade in/out */
    const float fs = 44.0f * k * z, rowH = 72.0f * k * z, pad = 28.0f * k * z;
    const float pw = 560.0f * k * z, ph = pad * 2.0f + rowH * 3.0f;
    float px = (sw - pw) * 0.5f, py = (sh - ph) * 0.5f;
    static const StrId labels[3] = { S_PWR_SHUTDOWN, S_PWR_CLOSE, S_PWR_CANCEL };

    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.45f * a));
    DrawRectangleRounded((Rectangle){ px, py, pw, ph }, 0.12f, 16, Fade(MENU_BG, a));
    for (int i = 0; i < 3; i++) {
        float y = py + pad + rowH * (float)i;
        bool sel = (powerDialogRow == i);
        const char *s = T(labels[i]);
        Vector2 m;
        if (sel) {
            DrawRectangleRounded((Rectangle){ px + pad * 0.4f, y, pw - pad * 0.8f, rowH },
                                 0.35f, 12, Fade(MENU_BAR_FILL, a));
        }
        m = MeasureTextEx(font, s, fs, 0.0f);
        DrawTextEx(font, s, (Vector2){ px + (pw - m.x) * 0.5f, y + (rowH - m.y) * 0.5f },
                   fs, 0.0f, Fade(sel ? WHITE : MENU_BAR_ICON_COL, a));
    }
}

static void Power_ShutDown(void)
{
#ifndef _WIN32
    pid_t pid = fork();
    if (pid == 0) {
        execlp("doas", "doas", "poweroff", (char *)NULL);
        _exit(127);
    }
#endif
}

/* System-card art. 16:9 banners keep the existing square centre crop; wider
 * art (Mega Drive is 2:1) is fitted in full so the logo is not cropped. */
static void DrawSystemCardArt(const PlatformEntry *p, Rectangle dst, float r, Color tint)
{
    float tw, th, side, k;
    Rectangle src;
    if (!p || p->texture.id == 0) return;
    tw = (float)p->texture.width;
    th = (float)p->texture.height;
    if (th < 1.0f || tw < 1.0f) return;
    if (tw * 9.0f > th * 16.0f + 1.0f) {
        float scale = fminf(dst.width / tw, dst.height / th);
        float w = tw * scale, h = th * scale;
        Rectangle d = { dst.x + (dst.width - w) * 0.5f,
                        dst.y + (dst.height - h) * 0.5f, w, h };
        DrawTexturePro(p->texture, (Rectangle){ 0, 0, tw, th }, d,
                       (Vector2){ 0 }, 0.0f, tint);
        return;
    }
    side = th;
    src = (Rectangle){ (tw - side) * 0.5f, 0.0f, side, side };
    k = side / dst.width;
    DrawTexturePro(p->texture,
                   (Rectangle){ src.x, src.y + r * k, side, side - 2.0f * r * k },
                   (Rectangle){ dst.x, dst.y + r, dst.width, dst.height - 2.0f * r },
                   (Vector2){ 0 }, 0.0f, tint);
    DrawTexturePro(p->texture,
                   (Rectangle){ src.x + r * k, src.y, side - 2.0f * r * k, side },
                   (Rectangle){ dst.x + r, dst.y, dst.width - 2.0f * r, dst.height },
                   (Vector2){ 0 }, 0.0f, tint);
}

static void DrawSystemTileBody(const PlatformEntry *p, Rectangle dst, float r);

static void DrawSystemMenu(float offsetX) {
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    DrawRectangleRec((Rectangle){ offsetX, 0.0f, sw, sh }, MENU_BG);

    SystemRowLayout L = SystemRow(sw, sh);
    float gap = L.gap, card = L.card, pitch = card + gap;
    float x0 = offsetX + L.x0, y = L.y;
    float r = card * MENU_CARD_ROUNDNESS * 0.5f; /* corner radius in px */

    /* Empty slots fill the rest of the row, as on the Switch 2 home. */
    for (int i = SYSTEM_COUNT; i < SYSTEM_COUNT + 16; i++) {
        float x = x0 + (float)i * pitch;
        if (x >= offsetX + sw) break;
        DrawRectangleRounded((Rectangle){ x, y, card, card }, MENU_CARD_ROUNDNESS, 16, SYS_SLOT_EMPTY);
    }
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        float s = SystemTileScale(i), c = card * s;
        Rectangle dst = { x0 + (float)i * pitch - (c - card) * 0.5f, y - (c - card) * 0.5f, c, c };
        if (dst.x > offsetX + sw || dst.x + c < offsetX) continue;
        DrawSystemTileBody(systems[i].platform, dst, r * s);
    }

    /* The ring glides between tiles (sysRingI) and fades over to the dock cursor when the dock has focus. */
    if (sysRowFocusA > 0.001f && SYSTEM_COUNT > 0) {
        float gapT, ringT, a = HomeEaseOut(sysRowFocusA), s = SystemTileScale(currentSystem);
        float ringX = x0 + sysRingI * pitch;
        MenuSelectRingParams(card, &gapT, &ringT);
        DrawMenuSelectRing((Rectangle){ ringX, y, card, card }, r, gapT, ringT, s * (0.97f + 0.03f * a), a);
    }

    DrawSystemMenuBar(offsetX, sw, sh, L);
    DrawSystemMenuHud(offsetX, sw, sh);
    if (powerDialogOpen || powerDlgA > 0.001f) DrawPowerDialog(sw, sh);
    Ctl_DrawSmooth(sw, sh);   /* draws while open and while its close animation runs */
    Upd_DrawSmooth(sw, sh);
}

/* Live pad profile + the existing info-bar close/open (INFO_BAR_FADE_SEC /
 * INFO_BAR_SLIDE_PX) when the hint labels change. fade starts at 1 so a
 * frame before the first Pad_Update stays pixel-identical. */
static NsoPadWatch padWatch = { .fade = 1.0f };
static const float PAD_NOTICE_SEC = 4.0f;

static NsoPadLink Pad_LinkNow(void);

static NsoPadProfile Pad_Detect(void) {
    NsoPadProfile env;
    const char *flip = getenv("NSO_PAD_FLIP_AT");
    if (Nso_PadStyleEnvOverride(&env)) return env;
    if (flip && flip[0] && GetTime() >= atof(flip)) return NSO_PAD_PROFILE_N64;
    /* USB and Bluetooth both get N64 labels; no N64 pad keeps the default bar. */
    return Nso_PadProfileFromLink(Pad_LinkNow());
}

/* The controller-connected tip comes from the live pad list (Ctl_TipPoll, ctl_ui.h): any newly connected
 * pad, not the ones already connected at startup. */
static void Pad_Update(float dt) {
    Nso_PadWatchUpdate(&padWatch, Pad_Detect(), dt, INFO_BAR_FADE_SEC);
    padWatch.notice = false;
    Ctl_TipPoll();
}

static NsoPadProfile Pad_ActiveProfile(void) {
    return padWatch.drawn;
}

/* The pad the player typed N64 (Controllers > Button Mapping), and its link. */
static int Pad_N64Index(void) {
    return Ctl_N64Pad();
}

static NsoPadLink Pad_LinkNow(void) {
    int gp = Pad_N64Index();
    return gp >= 0 ? Ctl_LinkOfPad(gp) : NSO_PAD_LINK_NONE;
}


/* opacity 0..1; ySlide = (1-opacity)*INFO_BAR_SLIDE_PX so close is reverse of open.
 * Far-right aligned; 10px margin between text and rounded border. */

static int Hint_N64NerdCodepoint(int cp) {
    if (cp == 0x1F167) return HINT_NERD_CUP;    /* 🅧 Details → C-Up */
    if (cp == 0x1F168) return HINT_NERD_CDOWN;  /* 🅨 Move    → C-Down */
    return 0;
}

static float Hint_GlyphAdvance(Font font, int cp, float fontSize) {
    float scale = fontSize / (float)font.baseSize;
    int index = GetGlyphIndex(font, cp);
    if (font.glyphs[index].advanceX == 0) return font.recs[index].width * scale;
    return (float)font.glyphs[index].advanceX * scale;
}

static float Hint_GlyphHeight(Font font, int cp, float fontSize) {
    float scale = fontSize / (float)font.baseSize;
    int index = GetGlyphIndex(font, cp);
    return font.recs[index].height * scale;
}

/* X/Y are rasterized at 🅐's ink height (hintLetterFont.baseSize) and drawn 1:1. */
static float Hint_LetterCircleSize(Font ui, int cp, float fontSize) {
    if (hintLetterFont.texture.id != 0 && hintLetterFont.baseSize > 0)
        return (float)hintLetterFont.baseSize;
    float aH = Hint_GlyphHeight(ui, 0x1F150, fontSize);
    float cH = Hint_GlyphHeight(hintNerdFont, cp, fontSize);
    if (aH <= 0.0f || cH <= 0.0f) return fontSize;
    return fontSize * (aH / cH);
}

static int Hint_TextHasCp(const char *text, int want) {
    const char *p = text;
    if (!p) return 0;
    while (*p) {
        int sz = 0, cp = GetCodepointNext(p, &sz);
        p += sz;
        if (cp == want) return 1;
    }
    return 0;
}

/* The glyph drawn from hintLetterFont (at 🅐's ink height, 1:1) for cp, or 0: the status-legend
 * X / Y (nf-md-alpha_x/y_circle) and the N64 bar's 🅧 Details / 🅨 Move as C-Up / C-Down
 * (nf-md-arrow_up/down_drop_circle). */
static int Hint_LetterCp(int cp) {
    if ((cp == HINT_NERD_Y_CIRCLE && hintYNerdLoaded) || (cp == HINT_NERD_X_CIRCLE && hintXNerdLoaded)) return cp;
    int nerd = Hint_N64NerdCodepoint(cp);
    return (nerd && hintCNerdLoaded) ? nerd : 0;
}

/* N64 bar: same string as default, but 🅧/🅨 are drawn as the C-Up / C-Down Nerd Font glyphs.
 * Those and the status-legend Y (nf-md-alpha_y_circle) are sized and aligned to the 🅐/🅑 glyphs. */
static float Hint_N64Width(Font font, const char *text, float fontSize, float spacing) {
    float w = 0.0f;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            w += Hint_GlyphAdvance(hintLetterFont, lcp, ys) + spacing;
            continue;
        }
        int nerd = Hint_N64NerdCodepoint(cp);
        Font f = nerd ? hintNerdFont : font;
        int drawcp = nerd ? nerd : cp;
        w += Hint_GlyphAdvance(f, drawcp, fontSize) + spacing;
    }
    if (w > 0.0f) w -= spacing;
    return w;
}

static void Hint_N64Draw(Font font, const char *text, Vector2 pos, float fontSize, float spacing, float lineH, Color tint) {
    float x = pos.x;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            float aOff = StatusGlyphOffY(font, 0x1F150, fontSize);
            float yOff = StatusGlyphOffY(hintLetterFont, lcp, ys);
            float aH = Hint_GlyphHeight(font, 0x1F150, fontSize);
            float yH = Hint_GlyphHeight(hintLetterFont, lcp, ys);
            float y = pos.y + aOff - yOff + (aH - yH) * 0.5f;
            DrawTextCodepoint(hintLetterFont, lcp, (Vector2){ x, y }, ys, tint);
            x += Hint_GlyphAdvance(hintLetterFont, lcp, ys) + spacing;
            continue;
        }
        int nerd = Hint_N64NerdCodepoint(cp);
        Font f = nerd ? hintNerdFont : font;
        int drawcp = nerd ? nerd : cp;
        float y = pos.y;
        if (nerd) {
            float h = Hint_GlyphHeight(f, drawcp, fontSize);
            y = pos.y + (lineH - h) * 0.5f;
        }
        DrawTextCodepoint(f, drawcp, (Vector2){ x, y }, fontSize, tint);
        x += Hint_GlyphAdvance(f, drawcp, fontSize) + spacing;
    }
}

/* The ink of codepoint `cp` of `f`, drawn at (x, y) with size: its centre and size, in screen pixels. */
static void Hint_GlyphInk(Font f, int cp, float x, float y, float size, Vector2 *c, Vector2 *ink)
{
    float k = size / (float)f.baseSize;
    int gi = GetGlyphIndex(f, cp);
    float ox = (float)f.glyphs[gi].offsetX * k, oy = (float)f.glyphs[gi].offsetY * k;
    float w = f.recs[gi].width * k, h = f.recs[gi].height * k;
    *ink = (Vector2){ w, h };
    *c = (Vector2){ x + ox + w * 0.5f, y + oy + h * 0.5f };
}

/* Centre and size of the ink of `want` (the source codepoint, e.g. 🅨) as Hint_N64Draw draws it, so a charge
 * ring sits round the glyph actually drawn. false if the text has none. */
static bool Hint_N64Center(Font font, const char *text, Vector2 pos, float fontSize, float spacing, float lineH,
                           int want, Vector2 *c, Vector2 *ink) {
    float x = pos.x;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        float adv;
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            adv = Hint_GlyphAdvance(hintLetterFont, lcp, ys);
            if (cp == want) {
                float aOff = StatusGlyphOffY(font, 0x1F150, fontSize);
                float yOff = StatusGlyphOffY(hintLetterFont, lcp, ys);
                float aH = Hint_GlyphHeight(font, 0x1F150, fontSize);
                float yH = Hint_GlyphHeight(hintLetterFont, lcp, ys);
                Hint_GlyphInk(hintLetterFont, lcp, x, pos.y + aOff - yOff + (aH - yH) * 0.5f, ys, c, ink);
                return true;
            }
        } else {
            int nerd = Hint_N64NerdCodepoint(cp);
            Font f = nerd ? hintNerdFont : font;
            int drawcp = nerd ? nerd : cp;
            adv = Hint_GlyphAdvance(f, drawcp, fontSize);
            if (cp == want) {
                float y = pos.y;
                if (nerd) y = pos.y + (lineH - Hint_GlyphHeight(f, drawcp, fontSize)) * 0.5f;
                Hint_GlyphInk(f, drawcp, x, y, fontSize, c, ink);
                return true;
            }
        }
        x += adv + spacing;
    }
    return false;
}

/* The same for a codepoint drawn in the bar's own font (DrawTextEx). */
static bool Hint_TextCenter(Font font, const char *text, Vector2 pos, float fontSize, float spacing,
                            int want, Vector2 *c, Vector2 *ink)
{
    float x = pos.x;
    for (const char *p = text; p && *p; ) {
        int sz = 0, cp = GetCodepointNext(p, &sz);
        if (cp == want) {
            Hint_GlyphInk(font, cp, x, pos.y, fontSize, c, ink);
            return true;
        }
        x += Hint_GlyphAdvance(font, cp, fontSize) + spacing;
        p += sz;
    }
    return false;
}

/* A charge ring round an ink box: centred on it, a little outside its larger side (the reach the rings
 * always had round the 🅐/🅑 glyphs: 0.62 of their advance). */
static void Hint_DrawChargeRing(Vector2 c, Vector2 ink, float fontSize, float prog, float opacity)
{
    float th = fmaxf(2.0f, fontSize * 0.07f);
    float r = fmaxf(ink.x, ink.y) * 0.62f;
    DrawRing(c, r - th * 0.5f, r + th * 0.5f, -90.0f, -90.0f + 360.0f * prog, 48, Fade(WHITE, opacity));
}



/* Soft shadow shared by the selected cover and the bottom button-legend
 * bars: 15 px gaussian falloff, 16 steps, peak alpha 0.315. `alpha` scales
 * the peak (cover grow, or the bar's own opacity). */
static const int SOFT_SHADOW_LAYERS = 16;
static const float SOFT_SHADOW_RADIUS = 15.0f;
static const float SOFT_SHADOW_PEAK = 0.315f;

static void DrawSoftShadow(Rectangle rec, float roundness, int segments, float alpha)
{
    if (alpha <= 0.0f) return;
    const float sigma = SOFT_SHADOW_RADIUS / 2.2f;
    const float step = SOFT_SHADOW_RADIUS / (float)SOFT_SHADOW_LAYERS;
    float aEdge = expf(-(SOFT_SHADOW_RADIUS / sigma) * (SOFT_SHADOW_RADIUS / sigma));
    float denom = 1.0f - aEdge;
    if (denom <= 0.0f) return;
    for (int k = 1; k <= SOFT_SHADOW_LAYERS; k++) {
        float r0 = (float)(k - 1) * step;
        float r1 = (float)k * step;
        float a0 = expf(-(r0 / sigma) * (r0 / sigma));
        float a1 = expf(-(r1 / sigma) * (r1 / sigma));
        float a = SOFT_SHADOW_PEAK * (a0 - a1) / denom;
        DrawRectangleRounded(
            (Rectangle){ rec.x - r1, rec.y - r1,
                         rec.width + 2.0f * r1, rec.height + 2.0f * r1 },
            roundness, segments, Fade(BLACK, a * alpha));
    }
}

static void DrawInfoBarEx(Font font, const char *text, float opacity, float ySlide) {
    /* When the hint labels switch, reuse the stock close/open: multiply the
     * caller's opacity by padWatch.fade and add the stock slide on top.
     * At rest fade is 1, so this is a no-op (pixel-identical). */
    opacity *= padWatch.fade;
    ySlide += (1.0f - padWatch.fade) * INFO_BAR_SLIDE_PX;
    if (opacity <= 0.001f || !text) return;

    const float textPad = 10.0f;
    float fontSize = (float)font.baseSize + 1.0f;
    float spacing = 2.0f;
    char hintBuf[256];
    const char *draw = Nso_HintTextForProfile(Pad_ActiveProfile(), text, hintBuf, sizeof hintBuf);
    bool padBar = (text == PadUi_BarText());   /* the controller screen's bar: rings round its A / B glyphs */
    bool n64Hints = !padBar && (Pad_ActiveProfile() == NSO_PAD_PROFILE_N64) && hintNerdLoaded;
    bool yHint = !padBar && hintYNerdLoaded && Hint_TextHasCp(draw, HINT_NERD_Y_CIRCLE);
    bool xHint = !padBar && hintXNerdLoaded && Hint_TextHasCp(draw, HINT_NERD_X_CIRCLE);
    bool mixedHints = n64Hints || yHint || xHint;
    const char *mix = n64Hints ? text : draw;
    float glyphGap = 0.0f, glyphGapZ = 0.0f;
    Vector2 textSize;
    if (mixedHints) {
        textSize.x = Hint_N64Width(font, mix, fontSize, spacing);
        textSize.y = MeasureTextEx(font, n64Hints ? text : draw, fontSize, spacing).y;
        if (yHint)
            textSize.y = MeasureTextEx(font, "🅐", fontSize, spacing).y;
    } else {
        textSize = MeasureTextEx(font, draw, fontSize, spacing);
    }
    if (padBar) {
        /* room after each ringed A / B glyph / ZR word: the ring's edge ends 3 px short of the ':' */
        float th = fmaxf(2.0f, fontSize * 0.07f);
        float adv = Hint_GlyphAdvance(font, 0x1F151, fontSize);
        float zw = Hint_GlyphAdvance(font, 'Z', fontSize) + spacing + Hint_GlyphAdvance(font, 'R', fontSize);
        float zr = fmaxf(adv * 0.62f, zw * 0.5f + th);
        glyphGap = fmaxf(0.0f, adv * 0.12f + th * 0.5f + 3.0f - spacing);
        glyphGapZ = fmaxf(0.0f, (zr - zw * 0.5f) + th * 0.5f + 3.0f - spacing);
        for (const char *q = draw; *q; ) {
            int sz = 0, cp = GetCodepointNext(q, &sz);
            q += sz;
            if ((cp == 0x1F150 || cp == 0x1F151) && *q == ':') textSize.x += glyphGap;
            if (cp == 'R' && q - sz > draw && q[-sz - 1] == 'Z' && *q == ':') textSize.x += glyphGapZ;
        }
    }
    float barW = textSize.x + textPad * 2.0f;
    if (barW < 40.0f) barW = 40.0f;
    float barH = 61.0f;

    float screenW = (float)GetScreenWidth();
    float baseY = (float)GetScreenHeight() - 75.0f;
    /* Flush to far right; textPad is only inside the rounded rect. */
    float barX = screenW - barW +10;
    if (barX < 0.0f) {
        barX = 0.0f;
    }

    Rectangle rec = {
        .x = barX,
        .y = baseY + ySlide,
        .width = barW,
        .height = barH
    };

    DrawSoftShadow(rec, 0.35f, 8, opacity);
    DrawRectangleRounded(
        rec,
        0.35f,
        8,
        Fade(BLACK, 0.8f * opacity)
    );

    Vector2 textPosition = {
        .x = barX + textPad,
        .y = rec.y + (barH - textSize.y) * 0.5f
    };

    if (padBar) {
        float x = textPosition.x, zx = 0.0f;
        for (const char *q = draw; *q; ) {
            int sz = 0, cp = GetCodepointNext(q, &sz);
            float adv = Hint_GlyphAdvance(font, cp, fontSize);
            bool zrEnd = (cp == 'R' && q > draw && q[-1] == 'Z');
            if (cp == 'Z' && q[sz] == 'R') zx = x;
            q += sz;
            DrawTextCodepoint(font, cp, (Vector2){ x, textPosition.y }, fontSize, Fade(WHITE, opacity));
            if (cp == 0x1F150 || cp == 0x1F151 || zrEnd) {   /* A: remap, B: back, ZR: reset; the ring fills while held */
                float prog = PadUi_RingProgress(zrEnd ? 2 : cp == 0x1F150 ? 1 : 0);
                if (prog > 0.001f) {   /* centred on the ink of the glyph drawn (ZR: the two letters) */
                    Vector2 c, ink;
                    if (zrEnd) {
                        Vector2 c2, ink2;
                        Hint_GlyphInk(font, 'Z', zx, textPosition.y, fontSize, &c, &ink);
                        Hint_GlyphInk(font, 'R', zx + Hint_GlyphAdvance(font, 'Z', fontSize) + spacing, textPosition.y, fontSize, &c2, &ink2);
                        float l = fminf(c.x - ink.x * 0.5f, c2.x - ink2.x * 0.5f), rr = fmaxf(c.x + ink.x * 0.5f, c2.x + ink2.x * 0.5f);
                        float t = fminf(c.y - ink.y * 0.5f, c2.y - ink2.y * 0.5f), b = fmaxf(c.y + ink.y * 0.5f, c2.y + ink2.y * 0.5f);
                        c = (Vector2){ (l + rr) * 0.5f, (t + b) * 0.5f };
                        ink = (Vector2){ rr - l, b - t };
                    } else Hint_GlyphInk(font, cp, x, textPosition.y, fontSize, &c, &ink);
                    Hint_DrawChargeRing(c, ink, fontSize, prog, opacity);
                }
                if (*q == ':') x += zrEnd ? glyphGapZ : glyphGap;
            }
            x += adv + spacing;
        }
    } else if (mixedHints) {
        Hint_N64Draw(font, mix, textPosition, fontSize, spacing, textSize.y, Fade(WHITE, opacity));
    } else {
        DrawTextEx(font,
                   draw,
                   textPosition,
                   fontSize,
                   spacing,
                   Fade(WHITE, opacity));
    }

    /* Charging arc around the existing 🅨 while Y is held, centred on the ink of the glyph actually drawn
     * (🅨, the nerd Y circle or the N64 C-Down) and sized from it. Layout unchanged. */
    float holdY = padBar ? 0.0f : SortY_Progress();
    Vector2 holdC, holdInk;
    if (holdY > 0.001f) {
        bool found = mixedHints
            ? Hint_N64Center(font, mix, textPosition, fontSize, spacing, textSize.y, SORT_Y_HINT_CP, &holdC, &holdInk)
            : Hint_TextCenter(font, draw, textPosition, fontSize, spacing, SORT_Y_HINT_CP, &holdC, &holdInk);
        if (!found && n64Hints)   /* the N64 bar draws `text`, whose 🅨 is a C glyph from the nerd font */
            found = Hint_N64Center(font, text, textPosition, fontSize, spacing, textSize.y, SORT_Y_HINT_CP, &holdC, &holdInk);
        if (found) Hint_DrawChargeRing(holdC, holdInk, fontSize, holdY, opacity);
    }
}

static void InfoBar_Draw(Font font) {
    for (int i = 1; i < INFO_BAR_COUNT; i++) {
        const char *text = InfoBar_Text((InfoBarId)i);
        float op = infoBarOpacity[i];
        DrawInfoBarEx(font, text, op, (1.0f - op) * INFO_BAR_SLIDE_PX);
    }
}

static void UnloadBlurResources(void) {
    if (mosaicRT.id) UnloadRenderTexture(mosaicRT);
    if (blurRT_A.id) UnloadRenderTexture(blurRT_A);
    if (blurRT_B.id) UnloadRenderTexture(blurRT_B);
    if (blurShader.id) UnloadShader(blurShader);
    mosaicRT = (RenderTexture2D){0};
    blurRT_A = (RenderTexture2D){0};
    blurRT_B = (RenderTexture2D){0};
    blurShader = (Shader){0};
    blurDirLoc = -1;
    blurRT_W = 0;
    blurRT_H = 0;
    blurShaderOk = false;
}

static void EnsureBlurResources(int screenW, int screenH) {
    if (screenW < 1) screenW = 1;
    if (screenH < 1) screenH = 1;
    if (mosaicRT.id && blurRT_W == screenW && blurRT_H == screenH) {
        return;
    }

    if (mosaicRT.id) UnloadRenderTexture(mosaicRT);
    if (blurRT_A.id) UnloadRenderTexture(blurRT_A);
    if (blurRT_B.id) UnloadRenderTexture(blurRT_B);

    mosaicRT = LoadRenderTexture(screenW, screenH);
    int hw = screenW / 2;
    int hh = screenH / 2;
    if (hw < 1) hw = 1;
    if (hh < 1) hh = 1;
    blurRT_A = LoadRenderTexture(hw, hh);
    blurRT_B = LoadRenderTexture(hw, hh);
    SetTextureFilter(mosaicRT.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(blurRT_A.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(blurRT_B.texture, TEXTURE_FILTER_BILINEAR);
    blurRT_W = screenW;
    blurRT_H = screenH;

    if (!blurShader.id) {
        /* Separable 5-tap blur; dir is UV step (texel * axis). */
        const char *blurFs =
            "#version 330\n"
            "in vec2 fragTexCoord;\n"
            "in vec4 fragColor;\n"
            "out vec4 finalColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec2 dir;\n"
            "void main() {\n"
            "    vec4 c = vec4(0.0);\n"
            "    c += texture(texture0, fragTexCoord + dir * -2.0) * 0.06136;\n"
            "    c += texture(texture0, fragTexCoord + dir * -1.0) * 0.24477;\n"
            "    c += texture(texture0, fragTexCoord) * 0.38774;\n"
            "    c += texture(texture0, fragTexCoord + dir *  1.0) * 0.24477;\n"
            "    c += texture(texture0, fragTexCoord + dir *  2.0) * 0.06136;\n"
            "    finalColor = c * fragColor;\n"
            "}\n";
        blurShader = LoadShaderFromMemory(NULL, blurFs);
        blurShaderOk = (blurShader.id > 0);
        if (blurShaderOk) {
            blurDirLoc = GetShaderLocation(blurShader, "dir");
        }
    }
}

/* Draw RT texture upright to dest (raylib RTs are flipped on Y). */
static void DrawRT(Texture2D tex, Rectangle dest, Color tint) {
    Rectangle src = { 0.0f, 0.0f, (float)tex.width, -(float)tex.height };
    DrawTexturePro(tex, src, dest, (Vector2){0, 0}, 0.0f, tint);
}

/* strength scales the tap spacing of every pass (1 = the standard frosted look). */
static void DrawBlurredMosaicBackdrop(Color clearColor, float strength) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    EnsureBlurResources(sw, sh);
    if (!mosaicRT.id) return;

    float fw = (float)sw;
    float fh = (float)sh;
    float hw = (float)blurRT_A.texture.width;
    float hh = (float)blurRT_A.texture.height;

    if (blurShaderOk && blurDirLoc >= 0) {
        /* Downsample to half-res */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        DrawRT(mosaicRT.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        EndTextureMode();

        /* H blur A -> B */
        BeginTextureMode(blurRT_B);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { strength / hw, 0.0f };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_A.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        /* V blur B -> A */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 0.0f, strength / hh };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_B.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        /* Second pass for stronger frosted look */
        BeginTextureMode(blurRT_B);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 1.5f * strength / hw, 0.0f };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_A.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 0.0f, 1.5f * strength / hh };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_B.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        DrawRT(blurRT_A.texture, (Rectangle){0, 0, fw, fh}, WHITE);
    } else {
        /* Fallback: soft downsample + upscale */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        DrawRT(mosaicRT.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        EndTextureMode();
        DrawRT(blurRT_A.texture, (Rectangle){0, 0, fw, fh}, WHITE);
    }
}

/* Progress 0 at rail (or narrower), 1 at full open. Overshoot clamps to 1. */
static float SidebarExpandProgress(void) {
    float rail = SidebarRailWidth();
    float open = SidebarOpenWidth();
    float span = open - rail;
    if (span <= 1.0f) return 0.0f;
    float w = sidebarWidth;
    if (w < rail) w = rail;
    if (w > open) w = open;
    float t = (w - rail) / span;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t;
}

static void UpdateGearSpin(void) {
    gearSpinAngle = SidebarExpandProgress() * 360.0f;
}

static bool SidebarMenuSettled(void)
{
    return sidebarOpen && !sidebarClosing && sbWidthPhase == SB_WIDTH_IDLE;
}

static int SortPanel_DatesMissing(void);
static void SortPanel_DatesScrape(const char *yearText, const char *monthText);

static void ScrapeMenu_ClearNames(void)
{
    Scrape_FreeNames(scrapeNames, scrapeNameCount);
    scrapeNames = NULL;
    scrapeNameCount = 0;
}

static void ScrapeMenu_Idle(int status)
{
    Boxart_MissReset();
    if (scrapePart[0] != '\0') FileRemove(scrapePart);
    if (scrapePart2[0] != '\0') FileRemove(scrapePart2);
    scrapePart2[0] = '\0';
    ScrapeMenu_ClearNames();
    scrapeProc = NsoProcNone();
    scrapePhase = SCRAPE_IDLE;
    scrapeBusy = false;
    scrapeCancel = false;
    scrapePart[0] = '\0';
    scrapeAliasHops = 0;
    if (status >= 0) Msg_Set(&scrapeMsg, status, 0, NULL);
}

static int ScrapeMenu_SpawnCurl(const char *url, const char *outPath)
{
    char *argv[13];
    snprintf(scrapePart, sizeof(scrapePart), "%s", outPath);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "120";   /* NES index alone is ~16 MB */
    argv[4] = "--retry";   /* transient 5xx / timeouts: two spaced retries, no hammering */
    argv[5] = "2";
    argv[6] = "--retry-delay";
    argv[7] = "3";
    argv[8] = "--create-dirs";   /* fresh clone: assets/images/systems/<id>/ is absent */
    argv[9] = "-o";
    argv[10] = scrapePart;
    argv[11] = (char *)url;
    argv[12] = NULL;
    scrapeProc = NsoSpawnArgv(NULL, argv);
    return NsoProcOk(scrapeProc);
}

/* A download only replaces a cover once it fully decodes. */
static int ScrapeMenu_Decodes(const char *path)
{
    Image img = LoadBoxartImage(path);
    if (!img.data) return 0;
    UnloadImage(img);
    return 1;
}

static void ScrapeMenu_Finish(void)
{
    Boxart_MissReset();
    if (scrapeMisses > 0) {
        Msg_Set(&scrapeMsg, S_SCRAPE_DONE_MISSED, scrapeMisses, NULL);
    } else {
        Msg_Set(&scrapeMsg, S_SCRAPE_DONE, 0, NULL);
    }
    ScrapeMenu_ClearNames();
    scrapeProc = NsoProcNone();
    scrapePhase = SCRAPE_IDLE;
    scrapeBusy = false;
    scrapeAutoPick = false;
    scrapePart[0] = '\0';
}

static void Version_SetBoxart(int sys, GameEntry *g, const char *rel);

/* Absolute path of a game's ROM file on disk; 0 when there is none. */
static int ScrapeMenu_RomPath(const GameEntry *g, char *dst, size_t n)
{
    if (!g || !g->rom || !g->rom[0]) return 0;
    snprintf(dst, n, "%s/%s", GetBaseDirectory(), g->rom);
    if (FileExists(dst) && !DirectoryExists(dst)) return 1;
    if (strncmp(g->rom, "repos/roms/", 11) == 0) {
        snprintf(dst, n, "%s/%s/%s", GetBaseDirectory(), Gs_RomRoot(), g->rom + 11);
        if (FileExists(dst) && !DirectoryExists(dst)) return 1;
    }
    return 0;
}

/* No-Intro / Redump name of the shown system's game gi, from its ROM content
 * (hashed once per scrape). NULL when unknown. */
static const char *ScrapeMenu_IdName(int gi)
{
    if (gi < 0 || gi >= MAX_GAMES || gi >= ActiveGameTotal() || scrapeDb.n <= 0
        || strcmp(scrapeDbId, ActiveSystem()->platform->id) != 0)
        return NULL;
    if (scrapeIdState[gi] == 0) {
        char rom[2400];
        const char *id = NULL;
        if (ScrapeMenu_RomPath(&ActiveGames()[gi], rom, sizeof(rom)))
            id = RomId_Identify(&scrapeDb, scrapeDbId, rom);
        scrapeIdState[gi] = id ? 2 : 1;
        if (id) snprintf(scrapeIdName[gi], sizeof(scrapeIdName[gi]), "%s", id);
    }
    return scrapeIdState[gi] == 2 ? scrapeIdName[gi] : NULL;
}

static void ScrapeMenu_DbPath(char *dst, size_t n)
{
    snprintf(dst, n, "%s/romid-%s.txt", GetDataPath("assets/cache"), scrapeId);
}

/* The DAT is fetched once per system and kept as a compact key list in
 * assets/cache. True = a download is running (SCRAPE_ROMDB). */
static bool ScrapeMenu_StartDb(void)
{
    char path[2304], url[1024];
    if (scrapeDb.n > 0 && strcmp(scrapeDbId, scrapeId) == 0) return false;
    RomId_Free(&scrapeDb);
    scrapeDbId[0] = '\0';
    ScrapeMenu_DbPath(path, sizeof(path));
    if (RomId_LoadCache(path, &scrapeDb) == 0) {
        snprintf(scrapeDbId, sizeof(scrapeDbId), "%s", scrapeId);
        return false;
    }
    if (RomId_DatUrl(url, sizeof(url), scrapeId) != 0) return false;
    MakeDirectory(GetDataPath("assets"));
    MakeDirectory(GetDataPath("assets/cache"));
    snprintf(path + strlen(path), sizeof(path) - strlen(path), ".part");
    if (!ScrapeMenu_SpawnCurl(url, path)) {
        scrapePart[0] = '\0';
        return false;
    }
    scrapePhase = SCRAPE_ROMDB;
    Msg_Set(&scrapeMsg, S_SCRAPE_STEP_INDEX, 0, NULL);
    return true;
}

static void ScrapeMenu_DbDone(int code)
{
    char *text = code == 0 ? LoadFileText(scrapePart) : NULL;
    if (text) {
        RomIdDb db;
        char path[2304];
        if (RomId_ParseDat(text, scrapeId, &db) == 0 && db.n > 0) {
            ScrapeMenu_DbPath(path, sizeof(path));
            if (RomId_SaveCache(&db, path) != 0) fprintf(stderr, "NSO: cannot save %s\n", path);
            scrapeDb = db;
            snprintf(scrapeDbId, sizeof(scrapeDbId), "%s", scrapeId);
        } else {
            RomId_Free(&db);
        }
        UnloadFileText(text);
    }
    if (scrapePart[0] != '\0') FileRemove(scrapePart);
    scrapePart[0] = '\0';
}

/* Release year + month of the shown system's games that have no date yet,
 * from libretro-database's metadat (one curl, two files). False = nothing to do. */
static bool ScrapeMenu_StartDates(void)
{
    const char *playlist = Scrape_Playlist(scrapeId);
    char urlYear[1024], urlMonth[1024], cache[2048];
    char *argv[16];
    if (!playlist || SortPanel_DatesMissing() == 0) return false;
    if (Scrape_DatUrl(urlYear, sizeof(urlYear), "releaseyear", playlist) != 0
        || Scrape_DatUrl(urlMonth, sizeof(urlMonth), "releasemonth", playlist) != 0) return false;
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(cache);
    snprintf(scrapePart, sizeof(scrapePart), "%s/dates-year.dat.part", cache);
    snprintf(scrapePart2, sizeof(scrapePart2), "%s/dates-month.dat.part", cache);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "60";
    argv[4] = "--retry";
    argv[5] = "2";
    argv[6] = "--retry-delay";
    argv[7] = "3";
    argv[8] = "-o";
    argv[9] = scrapePart;
    argv[10] = urlYear;
    argv[11] = "-o";
    argv[12] = scrapePart2;
    argv[13] = urlMonth;
    argv[14] = NULL;
    scrapeProc = NsoSpawnArgv(NULL, argv);
    if (!NsoProcOk(scrapeProc)) {
        scrapePart[0] = '\0';
        scrapePart2[0] = '\0';
        return false;
    }
    scrapePhase = SCRAPE_DATES;
    Msg_Set(&scrapeMsg, S_SCRAPE_STEP_DATES, 0, NULL);
    return true;
}

static void ScrapeMenu_StartIndex(void)
{
    const char *playlist = Scrape_Playlist(scrapeId);
    char cache[2048];
    char indexPath[2200];
    char url[1024];
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(cache);
    snprintf(indexPath, sizeof(indexPath), "%s/index.json.part", cache);
    if (!playlist || Scrape_IndexUrl(url, sizeof(url), playlist) != 0) {
        ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
        return;
    }
    scrapeBusy = true;
    scrapePhase = SCRAPE_INDEX;
    Msg_Set(&scrapeMsg, S_SCRAPE_STEP_INDEX, 0, NULL);
    if (!ScrapeMenu_SpawnCurl(url, indexPath)) {
        scrapeBusy = false;
        scrapePhase = SCRAPE_IDLE;
        Msg_Set(&scrapeMsg, S_SCRAPE_NO_CURL, 0, NULL);
    }
}

static int ScrapeMenu_IsNes(void)
{
    const char *id = scrapeId[0] ? scrapeId : ActiveSystem()->platform->id;
    return id && strcmp(id, "nes") == 0;
}

static int ScrapeMenu_NesProbeSize(const char *url, int *w, int *h)
{
    char path[2400], cache[2048];
    char *argv[12];
    unsigned char buf[24];
    FILE *f;
    size_t n;
    int st;
    if (w) *w = 0;
    if (h) *h = 0;
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(GetDataPath("assets"));
    MakeDirectory(cache);
    snprintf(path, sizeof(path), "%s/nes-art-probe.part", cache);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "8";
    argv[4] = "-r";
    argv[5] = "0-32";
    argv[6] = "-o";
    argv[7] = path;
    argv[8] = (char *)url;
    argv[9] = NULL;
    st = NsoRunArgv(NULL, argv);
    f = fopen(path, "rb");
    n = f ? fread(buf, 1, sizeof(buf), f) : 0;
    if (f) fclose(f);
    FileRemove(path);
    if (st != 0) return 0;
    return Scrape_PngSize(buf, n, w, h);
}

/* Rank NES candidates by closeness to 512x731 portrait. One candidate
 * is used as-is. Probe failures stay last among the list. */
static int ScrapeMenu_NesBestIndex(const char **cands, int cn)
{
    const char *playlist;
    char url[2048];
    int i, best = 0, bestS = 0x7fffffff;
    if (cn <= 1) return 0;
    playlist = Scrape_Playlist(scrapeId[0] ? scrapeId : ActiveSystem()->platform->id);
    if (!playlist) return 0;
    for (i = 0; i < cn; i++) {
        int w = 0, h = 0, s;
        if (!cands[i] || Scrape_ImageUrl(url, sizeof(url), playlist, cands[i]) != 0)
            s = 0x7fffffff;
        else if (!ScrapeMenu_NesProbeSize(url, &w, &h))
            s = 0x7ffffffe;
        else
            s = Scrape_NesArtScore(w, h);
        if (s < bestS) {
            bestS = s;
            best = i;
        }
    }
    return best;
}

static const char *ScrapeMenu_CatalogTitle(const GameEntry *g);

static void ScrapeMenu_Advance(void)
{
    int count = scrapeListCount > 0 ? scrapeListCount : ActiveGameTotal();   /* hidden titles get their covers too */
    GameEntry *games = ActiveGames();
    const char *playlist = Scrape_Playlist(scrapeId);

    int work = 0;
    scrapePhase = SCRAPE_SCAN;
    while (scrapeGame < count) {
        char dest[2048];
        char part[2064];
        char url[2048];
        const char *file;
        const char *title;
        const char *rel;
        const char *alias = NULL;
        const char *catalog = NULL;
        int present, byId = 0;
        enum { SCRAPE_SCAN_BURST = 8 };

        if (scrapeListCount > 0) {
            title = scrapeListTitle[scrapeGame];
            rel = scrapeListDest[scrapeGame];
            alias = scrapeListAlias[scrapeGame][0] ? scrapeListAlias[scrapeGame] : NULL;
        } else {
            GameEntry *game = &games[scrapeGame];
            title = game->title ? game->title : "";
            rel = game->boxartPath;
            catalog = ScrapeMenu_CatalogTitle(game);
            if (scrapeOnlyOn && (scrapeGame >= MAX_GAMES || !scrapeOnly[scrapeGame])) {
                scrapeGame++;
                continue;
            }
            if (!rel || rel[0] == '\0') {
                /* No cover path yet: a ROM on disk gets the slug path the
                 * startup cover guess finds again. */
                char rom[2400];
                if (scrapeGame >= MAX_GAMES || !ScrapeMenu_RomPath(game, rom, sizeof(rom))) {
                    scrapeGame++;
                    continue;
                }
                RomId_DestPath(scrapeId, title, scrapeDerived[scrapeGame],
                               sizeof(scrapeDerived[scrapeGame]));
                if (scrapeDerived[scrapeGame][0])
                    Version_SetBoxart(currentSystem, game, scrapeDerived[scrapeGame]);
                rel = game->boxartPath;
            }
        }

        {
            char prog[160];
            snprintf(prog, sizeof(prog), "%.130s  %d/%d", title, scrapeGame + 1, count);
            Msg_Set(&scrapeMsg, S_RAW, 0, prog);
        }
        if (!rel || rel[0] == '\0') {
            scrapeGame++;
            continue;
        }
        snprintf(dest, sizeof(dest), "%s", GetDataPath(rel));
        present = FileExists(dest) && Scrape_LooksLikeImage(dest);
        if (!scrapeReplace && present) {
            scrapeGame++;
            if (++work >= SCRAPE_SCAN_BURST) return;
            continue;
        }
        if (scrapeListCount > 0) {
            file = scrapeListFile[scrapeGame][0] ? scrapeListFile[scrapeGame] : NULL;
            if (file && scrapeNameCount > 0) {
                int found = 0, ni;
                for (ni = 0; ni < scrapeNameCount; ni++) {
                    if (scrapeNames[ni] && strcmp(scrapeNames[ni], file) == 0) { found = 1; break; }
                }
                if (!found) file = NULL;
            }
        } else {
            file = NULL;
        }
        if (!file) {
            /* The ROM's DAT name is the box-art filename; title rules only
             * for ROMs the DAT does not know. */
            const char *idName = scrapeListCount > 0 ? NULL : ScrapeMenu_IdName(scrapeGame);
            file = RomId_PickCover(idName, title, catalog, (const char **)scrapeNames,
                                   scrapeNameCount, &byId);
            if (!file && alias)
                file = Scrape_MatchLooseCatalog(alias, catalog, (const char **)scrapeNames, scrapeNameCount);
        }
        /* Same-game region/revision box arts: pause for a choice when there
         * are two or more. An exact filename from Select games or the ROM's
         * own DAT name is already a pick, so it skips the picker. */
        if (file && !byId && !(scrapeListCount > 0 && scrapeListFile[scrapeGame][0])) {
            /* NES collects more than the picker cap so dated/hack names
             * earlier in the index cannot hide a 512x731 official art. */
            enum { NES_ART_CAND_MAX = 256 };
            const char *cands[NES_ART_CAND_MAX];
            const char *q = title;
            int nes = ScrapeMenu_IsNes();
            int cap = nes ? NES_ART_CAND_MAX : SCRAPE_CHOICE_MAX;
            int cn = Scrape_CollectMatchesCatalog(q, catalog, (const char **)scrapeNames,
                                           scrapeNameCount, cands, cap);
            if (cn <= 0 && alias) {
                q = alias;
                cn = Scrape_CollectMatchesCatalog(q, catalog, (const char **)scrapeNames,
                                           scrapeNameCount, cands, cap);
            }
            {
                int best = 0;
                if (nes && cn >= 1)
                    best = ScrapeMenu_NesBestIndex(cands, cn);
                if (cn >= 2 && !scrapeAutoPick) {
                    int ci, shown = 0;
                    const char *win = cands[best];
                    scrapeChoiceCur = 0;
                    if (nes && win) {
                        scrapeChoices[shown++] = win;
                        for (ci = 0; ci < cn && shown < SCRAPE_CHOICE_MAX; ci++)
                            if (cands[ci] && strcmp(cands[ci], win) != 0)
                                scrapeChoices[shown++] = cands[ci];
                    } else {
                        for (ci = 0; ci < cn && shown < SCRAPE_CHOICE_MAX; ci++) {
                            scrapeChoices[shown] = cands[ci];
                            if (file && cands[ci] && strcmp(cands[ci], file) == 0)
                                scrapeChoiceCur = shown;
                            shown++;
                        }
                    }
                    scrapeChoiceN = shown;
                    snprintf(scrapeChoiceTitle, sizeof(scrapeChoiceTitle), "%s", title);
                    snprintf(scrapeDest, sizeof(scrapeDest), "%s", dest);
                    scrapeActive = scrapeGame;
                    scrapeAliasHops = 0;
                    scrapePhase = SCRAPE_CHOOSE;
                    return;
                }
                if (cn >= 1) {
                    if (nes) {
                        file = cands[best];
                    } else {
                        int ci, keep = 0;
                        for (ci = 0; ci < cn; ci++)
                            if (file && cands[ci] && strcmp(cands[ci], file) == 0)
                                keep = 1;
                        if (!keep) file = cands[0];
                    }
                }
            }
        }
        if (!file || !playlist || Scrape_ImageUrl(url, sizeof(url), playlist, file) != 0) {
            scrapeMisses++;
            Msg_Set(&scrapeMsg, S_SCRAPE_NO_ART, 0, title);
            scrapeGame++;
            if (++work >= SCRAPE_SCAN_BURST) return;
            continue;
        }
        snprintf(part, sizeof(part), "%s.part", dest);
        snprintf(scrapeDest, sizeof(scrapeDest), "%s", dest);
        scrapeActive = scrapeGame;
        scrapeAliasHops = 0;
        scrapePhase = SCRAPE_FILE;
        if (!ScrapeMenu_SpawnCurl(url, part)) {
            scrapeMisses++;
            scrapeGame++;
            continue;
        }
        return;
    }

    ScrapeMenu_Finish();
}

/* On-disk folder for the current system (NES, SNES, ...), same names
 * the games menu uses. GameCube has no Gs_RomFolder, so "GameCube". */
static const char *ScrapeMenu_RomFolder(void)
{
    const char *id, *folder;
    if (!ActiveSystem() || !ActiveSystem()->platform) return NULL;
    id = ActiveSystem()->platform->id;
    folder = Gs_RomFolder(id);
    if (!folder && id && strcmp(id, "gamecube") == 0) folder = "GameCube";
    return folder;
}

static void ScrapeMenu_NoRomsText(char *dst, size_t n)
{
    const char *folder = ScrapeMenu_RomFolder();
    snprintf(dst, n, T(S_EMU_NO_ROMS), folder ? folder : "");
}

/* Catalog indices of titles that have a ROM in roms/<System>/.
 * Uses the same listing as the games menu (loose files and one level of
 * per-game folders). Read only: does not touch scrapeOnly or write files. */
static int ScrapeMenu_ListRoms(int *dst, int max)
{
    enum { SCRAPE_ROM_FILES = 1024 };
    static char baseBuf[SCRAPE_ROM_FILES][256];
    const char *bases[SCRAPE_ROM_FILES];
    const char *titles[MAX_GAMES];
    int matched[SCRAPE_ROM_FILES];
    unsigned char has[MAX_GAMES];
    int total = ActiveGameTotal();
    int n = 0, i, cap, nfiles = 0;
    const char *folder;
    char dir[2400];
    GameEntry *games = ActiveGames();
    VersionScanItem *items;
    int nscan, j;

    memset(has, 0, sizeof has);
    cap = total < MAX_GAMES ? total : MAX_GAMES;
    for (i = 0; i < cap; i++) {
        titles[i] = games[i].title ? games[i].title : "";
        if (games[i].rom && games[i].rom[0]) {
            char path[2400];
            snprintf(path, sizeof(path), "%s/%s", GetBaseDirectory(), games[i].rom);
            if (FileExists(path) && !DirectoryExists(path)) has[i] = 1;
            else if (strncmp(games[i].rom, "repos/roms/", 11) == 0) {
                snprintf(path, sizeof(path), "%s/%s/%s", GetBaseDirectory(),
                         Gs_RomRoot(), games[i].rom + 11);
                if (FileExists(path) && !DirectoryExists(path)) has[i] = 1;
            }
        }
    }
    folder = ScrapeMenu_RomFolder();
    if (folder) {
        snprintf(dir, sizeof(dir), "%s/%s/%s", GetBaseDirectory(), Gs_RomRoot(), folder);
        items = (VersionScanItem *)calloc((size_t)MAX_GAMES, sizeof(*items));
        if (items) {
            nscan = Version_ScanDir(dir, folder, items, MAX_GAMES);
            for (j = 0; j < nscan; j++) {
                const char *rel, *name;
                if (items[j].isPatch) continue;
                rel = items[j].rel;
                name = items[j].name;
                if (nfiles < SCRAPE_ROM_FILES) {
                    Gs_RomBase(name, baseBuf[nfiles], sizeof(baseBuf[0]));
                    bases[nfiles] = baseBuf[nfiles];
                    nfiles++;
                }
                for (i = 0; i < cap; i++) {
                    const char *bn;
                    if (has[i]) continue;
                    if (games[i].rom && games[i].rom[0] && strcmp(games[i].rom, rel) == 0) {
                        has[i] = 1;
                        continue;
                    }
                    if (!games[i].rom || !games[i].rom[0] || !name || !name[0]) continue;
                    bn = GetFileName(games[i].rom);
                    if (bn && strcmp(bn, name) == 0) has[i] = 1;
                }
            }
            if (nfiles > 0) {
                Gs_MatchAll(bases, nfiles, titles, cap, matched);
                for (i = 0; i < nfiles; i++) {
                    int ti = matched[i];
                    if (ti >= 0 && ti < cap) has[ti] = 1;
                }
            }
            free(items);
        }
    }
    for (i = 0; i < cap; i++) {
        if (!has[i]) continue;
        if (dst && n < max) dst[n] = i;
        n++;
    }
    if (dst && n > max) n = max;
    return n;
}

static int ScrapeMenu_MarkRoms(void)
{
    int idx[MAX_GAMES], n, i;
    memset(scrapeOnly, 0, sizeof scrapeOnly);
    n = ScrapeMenu_ListRoms(idx, MAX_GAMES);
    for (i = 0; i < n; i++) scrapeOnly[idx[i]] = true;
    return n;
}

static void ScrapeMenu_Start(int replace);

static void ScrapeMenu_StartFromRoms(int replace)
{
    scrapeRomOnly = true;
    scrapeAutoPick = true;
    ScrapeMenu_Start(replace);
}

static int ScrapeMenu_Choosing(void)
{
    return scrapeBusy && scrapePhase == SCRAPE_CHOOSE;
}

static const char *ScrapeMenu_ChoiceTitle(void)
{
    return scrapeChoiceTitle;
}

static int ScrapeMenu_ChoiceCount(void)
{
    return scrapeChoiceN;
}

static int ScrapeMenu_ChoiceCur(void)
{
    return scrapeChoiceCur;
}


static int ScrapeMenu_ChoiceGame(void)
{
    return scrapeActive >= 0 ? scrapeActive : scrapeGame;
}

static const char *ScrapeMenu_ChoiceName(int i)
{
    if (i < 0 || i >= scrapeChoiceN || !scrapeChoices[i]) return "";
    return scrapeChoices[i];
}

static void ScrapeMenu_StartChosenFile(const char *file)
{
    const char *playlist = Scrape_Playlist(scrapeId);
    char url[2048], part[2304];
    ScrapeMenu_ChoicePrevStop();
    if (!file || !playlist || Scrape_ImageUrl(url, sizeof(url), playlist, file) != 0) {
        scrapeMisses++;
        Msg_Set(&scrapeMsg, S_SCRAPE_NO_ART, 0, scrapeChoiceTitle);
        scrapeGame++;
        scrapeChoiceN = 0;
        scrapePhase = SCRAPE_SCAN;
        return;
    }
    snprintf(part, sizeof(part), "%s.part", scrapeDest);
    scrapeActive = scrapeGame;
    scrapeAliasHops = 0;
    scrapeChoiceN = 0;
    scrapePhase = SCRAPE_FILE;
    if (!ScrapeMenu_SpawnCurl(url, part)) {
        scrapeMisses++;
        scrapeGame++;
        scrapePhase = SCRAPE_SCAN;
    }
}

/* 1 if the picker consumed the input. accept/back/prev/next are edge flags. */
static int ScrapeMenu_HandleChoice(int accept, int back, int prev, int next)
{
    if (!ScrapeMenu_Choosing()) return 0;
    if (prev && scrapeChoiceN > 0)
        scrapeChoiceCur = (scrapeChoiceCur + scrapeChoiceN - 1) % scrapeChoiceN;
    if (next && scrapeChoiceN > 0)
        scrapeChoiceCur = (scrapeChoiceCur + 1) % scrapeChoiceN;
    if (accept && scrapeChoiceN > 0 && scrapeChoices[scrapeChoiceCur]) {
        ScrapeMenu_StartChosenFile(scrapeChoices[scrapeChoiceCur]);
        return 1;
    }
    if (back) {
        scrapeMisses++;
        scrapeGame++;
        scrapeChoiceN = 0;
        scrapePhase = SCRAPE_SCAN;
        return 1;
    }
    return 1;
}

/* ROM DAT ready (or unavailable: name matching only): dates, then covers. */
static void ScrapeMenu_AfterDb(void)
{
    if (ScrapeMenu_StartDates()) return;
    if (scrapeIndexNext) {
        ScrapeMenu_StartIndex();
    } else {
        scrapePhase = SCRAPE_IDLE;
        scrapeBusy = false;
        Msg_Set(&scrapeMsg, S_SCRAPE_DONE, 0, NULL);
    }
}

static void ScrapeMenu_Start(int replace)
{
    const char *playlist;
    int count;
    int need = 0;

    if (scrapeBusy) return;
    if (scrapeRomOnly) {
        scrapeRomOnly = false;
        scrapeListCount = 0;
        if (ScrapeMenu_MarkRoms() == 0) {
            scrapeOnlyOn = false;
            Msg_Set(&scrapeMsg, S_EMU_NO_ROMS, 0, ScrapeMenu_RomFolder() ? ScrapeMenu_RomFolder() : "");
            return;
        }
        scrapeOnlyOn = true;
    }
    playlist = Scrape_Playlist(ActiveSystem()->platform->id);
    if (!playlist) {
        Msg_Set(&scrapeMsg, S_SCRAPE_NO_SOURCE, 0, NULL);
        return;
    }
    count = scrapeListCount > 0 ? scrapeListCount : ActiveGameTotal();
    if (!replace) {
        for (int i = 0; i < count; i++) {
            const char *rel = scrapeListCount > 0 ? scrapeListDest[i] : ActiveGames()[i].boxartPath;
            char path[2304];
            if (scrapeListCount == 0 && scrapeOnlyOn && (i >= MAX_GAMES || !scrapeOnly[i])) continue;
            if (!rel || rel[0] == '\0') {
                if (scrapeListCount == 0 && ScrapeMenu_RomPath(&ActiveGames()[i], path, sizeof(path)))
                    need = 1;   /* a ROM with no cover path yet */
                continue;
            }
            if (strlen(rel) >= 1024) continue;
            snprintf(path, sizeof(path), "%s/%s", GetBaseDirectory(), rel);
            if (!FileExists(path) || !Scrape_LooksLikeImage(path)) need = 1;
        }
    }
    snprintf(scrapeId, sizeof(scrapeId), "%s", ActiveSystem()->platform->id);
    scrapeReplace = replace;
    scrapeMisses = 0;
    scrapeCancel = false;
    scrapeBusy = true;
    scrapeIndexNext = replace || need;   /* dates first (own files), then the covers */
    memset(scrapeIdState, 0, sizeof scrapeIdState);
    if ((scrapeIndexNext || SortPanel_DatesMissing() > 0) && ScrapeMenu_StartDb()) return;
    ScrapeMenu_AfterDb();
}

static void ScrapeMenu_Cancel(void)
{
    if (!scrapeBusy) return;
    scrapeCancel = true;
    if (NsoProcOk(scrapeProc)) NsoSpawnKill(scrapeProc);
    ScrapeMenu_ChoicePrevStop();
    Msg_Set(&scrapeMsg, S_SCRAPE_CANCELLED, 0, NULL);
}

static void CoverReveal_Path(int sys, char *dst, size_t n)
{
    const char *id = (sys >= 0 && sys < SYSTEM_COUNT && systems[sys].platform)
        ? systems[sys].platform->id : "sys";
    snprintf(dst, n, "%s/config/unrevealed-%s.txt", GetBaseDirectory(), id);
}

static void CoverReveal_SetText(int sys, const char *text)
{
    if (sys < 0 || sys >= SYSTEM_COUNT) return;
    free(coverRevealText[sys]);
    coverRevealText[sys] = NULL;
    if (text && text[0]) {
        size_t n = strlen(text) + 1;
        coverRevealText[sys] = malloc(n);
        if (coverRevealText[sys]) memcpy(coverRevealText[sys], text, n);
    }
}

static const char *CoverReveal_TextOf(int sys)
{
    if (sys < 0 || sys >= SYSTEM_COUNT) return "";
    return coverRevealText[sys] ? coverRevealText[sys] : "";
}

static void CoverReveal_Save(int sys)
{
    char dir[2048], path[2112];
    const char *text;
    if (sys < 0 || sys >= SYSTEM_COUNT) return;
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    MakeDirectory(dir);
    CoverReveal_Path(sys, path, sizeof(path));
    text = CoverReveal_TextOf(sys);
    if (!text[0]) {
        if (FileExists(path)) remove(path);
        return;
    }
    if (!SaveFileText(path, text)) fprintf(stderr, "NSO: cannot save %s\n", path);
}

static void CoverReveal_LoadAll(void)
{
    int s;
    for (s = 0; s < SYSTEM_COUNT; s++) {
        char path[2112];
        char *text;
        CoverReveal_Path(s, path, sizeof(path));
        if (!FileExists(path)) continue;
        text = LoadFileText(path);
        if (!text) continue;
        CoverReveal_SetText(s, text);
        UnloadFileText(text);
    }
}

static int CoverReveal_Sys(void)
{
    int s;
    if (scrapeId[0]) {
        for (s = 0; s < SYSTEM_COUNT; s++)
            if (systems[s].platform && systems[s].platform->id
                && strcmp(systems[s].platform->id, scrapeId) == 0)
                return s;
    }
    return currentSystem;
}

static void CoverReveal_KeyOf(const GameEntry *g, char *dst, size_t n)
{
    Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL, g ? g->rom : NULL,
               dst, n);
}

static int CoverReveal_IsKey(int idx)
{
    char key[COVER_KEY_MAX];
    if (idx < 0 || idx >= MAX_GAMES || idx >= ActiveGameCount()) return 0;
    CoverReveal_KeyOf(&ActiveGames()[idx], key, sizeof(key));
    return CoverReveal_Has(CoverReveal_TextOf(currentSystem), key);
}

static int CoverReveal_Commit(int sys, const char *key, int want)
{
    static char buf[MAX_GAMES * 512];
    if (!key || !key[0] || sys < 0 || sys >= SYSTEM_COUNT) return 0;
    if (CoverReveal_Write(CoverReveal_TextOf(sys), key, want, buf, sizeof(buf)) != 0) {
        fprintf(stderr, "NSO: unrevealed list too long, not saved\n");
        return 0;
    }
    CoverReveal_SetText(sys, buf);
    CoverReveal_Save(sys);
    return 1;
}

/* Show the NEW face while a scraped cover is still unrevealed, including
 * the first half of the flip (scale 1→0 with HideAnim_FlipScale). */
static int CoverReveal_ShowNew(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES || !CoverReveal_IsKey(idx)) return 0;
    if (!coverRevealFlip[idx]) return 1;
    return coverRevealT[idx] < HIDEANIM_FLIP_SEC;
}

static void CoverReveal_Start(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES || !CoverReveal_IsKey(idx)) return;
    if (coverRevealFlip[idx]) return;
    coverRevealFlip[idx] = 1;
    coverRevealT[idx] = 0.0f;
    Sfx_Play(SFX_NAVIGATE);
}

static int CoverReveal_GridIndex(int scrapeIdx)
{
    int n, i, total;
    if (scrapeIdx < 0) return -1;
    n = ActiveGameCount();
    total = ActiveGameTotal();
    if (n > MAX_GAMES) n = MAX_GAMES;
    if (total > MAX_GAMES) total = MAX_GAMES;
    if (scrapeListCount > 0) {
        const char *title = (scrapeIdx < scrapeListCount) ? scrapeListTitle[scrapeIdx] : NULL;
        const char *rel = (scrapeIdx < scrapeListCount) ? scrapeListDest[scrapeIdx] : NULL;
        if (title && title[0]) {
            for (i = 0; i < total; i++) {
                const GameEntry *g = &ActiveGames()[i];
                if (g->title && strcmp(g->title, title) == 0) return i;
            }
        }
        if (rel && rel[0]) {
            for (i = 0; i < total; i++) {
                const GameEntry *g = &ActiveGames()[i];
                if (g->boxartPath && strcmp(g->boxartPath, rel) == 0) return i;
            }
        }
        return -1;
    }
    return (scrapeIdx < total) ? scrapeIdx : -1;
}

/* Mark as unrevealed and persist. Do not start the flip; A does that.
 * The cover may already be on disk or still loading — the placeholder
 * is drawn from this list, not from whether a texture exists. */
static void CoverReveal_Arm(int gi)
{
    char key[COVER_KEY_MAX];
    int sys, total;
    const GameEntry *g;
    if (gi < 0 || gi >= MAX_GAMES) return;
    total = ActiveGameTotal();
    if (gi >= total) return;
    g = &ActiveGames()[gi];
    CoverReveal_KeyOf(g, key, sizeof(key));
    sys = CoverReveal_Sys();
    CoverReveal_Commit(sys, key, 1);
    coverRevealFlip[gi] = 0;
    coverRevealT[gi] = 0.0f;
}

/* A on an unrevealed (or still flipping) tile only starts/keeps the flip. */
static int CoverReveal_OnConfirm(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES) return 0;
    if (!CoverReveal_IsKey(idx) && !coverRevealFlip[idx]) return 0;
    if (CoverReveal_IsKey(idx) && !coverRevealFlip[idx]) CoverReveal_Start(idx);
    return 1;
}

static void CoverReveal_ApplyScale(int idx, float *x, float *w)
{
    float t, sx, cx;
    if (idx < 0 || idx >= MAX_GAMES || !coverRevealFlip[idx] || !x || !w) return;
    t = coverRevealT[idx];
    sx = (t < HIDEANIM_FLIP_SEC)
        ? HideAnim_FlipScale(t)
        : HideAnim_FlipScale(2.0f * HIDEANIM_FLIP_SEC - t);
    cx = *x + *w * 0.5f;
    *w *= sx;
    *x = cx - *w * 0.5f;
}

static void CoverReveal_Finish(int idx)
{
    char key[COVER_KEY_MAX];
    if (idx < 0 || idx >= MAX_GAMES) return;
    if (idx < ActiveGameCount()) {
        CoverReveal_KeyOf(&ActiveGames()[idx], key, sizeof(key));
        CoverReveal_Commit(currentSystem, key, 0);
    }
    coverRevealFlip[idx] = 0;
    coverRevealT[idx] = 0.0f;
}

static void CoverReveal_Update(float dt)
{
    int i, n = ActiveGameCount();
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (i = 0; i < n; i++) {
        if (!coverRevealFlip[i]) continue;
        coverRevealT[i] += dt;
        if (coverRevealT[i] >= 2.0f * HIDEANIM_FLIP_SEC)
            CoverReveal_Finish(i);
    }
}

static void ScrapeMenu_Poll(void)
{

    int code = 1;
    if (!scrapeBusy || scrapePhase == SCRAPE_IDLE) return;
    if (scrapeCancel) {
        if (NsoProcOk(scrapeProc) && !NsoSpawnExited(&scrapeProc, NULL)) return;
        ScrapeMenu_Idle(S_SCRAPE_CANCELLED);
        return;
    }
    if (scrapePhase == SCRAPE_SCAN) {
        ScrapeMenu_Advance();
        return;
    }
    if (scrapePhase == SCRAPE_CHOOSE) {
        ScrapeMenu_ChoicePrevPoll();
        return;
    }
    if (!NsoProcOk(scrapeProc) || !NsoSpawnExited(&scrapeProc, &code)) return;

    if (scrapePhase == SCRAPE_ROMDB) {
        ScrapeMenu_DbDone(code);
        ScrapeMenu_AfterDb();
        return;
    }

    if (scrapePhase == SCRAPE_INDEX) {
        int size = 0;
        unsigned char *data;
        char *text;
        int parsed;
        if (code != 0) {
            ScrapeMenu_Idle(code == 127 ? S_SCRAPE_NO_CURL : S_SCRAPE_DOWNLOAD_FAILED);
            return;
        }
        data = LoadFileData(scrapePart, &size);
        FileRemove(scrapePart);
        scrapePart[0] = '\0';
        if (!data || size <= 0) {
            if (data) UnloadFileData(data);
            ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
            return;
        }
        text = malloc((size_t)size + 1);
        if (!text) {
            UnloadFileData(data);
            ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
            return;
        }
        memcpy(text, data, (size_t)size);
        text[size] = '\0';
        UnloadFileData(data);
        parsed = Scrape_ParseIndex(text, &scrapeNames, &scrapeNameCount);
        free(text);
        if (parsed != 0) {
            ScrapeMenu_Idle(S_SCRAPE_INDEX_TOO_LARGE);
            return;
        }
        if (scrapeNameCount == 0) {
            ScrapeMenu_Idle(S_SCRAPE_NO_INDEX);
            return;
        }
        scrapeGame = 0;
        ScrapeMenu_Advance();
        return;
    }

    if (scrapePhase == SCRAPE_FILE) {
        int ok = code == 0 && FileExists(scrapePart) && GetFileLength(scrapePart) > 0;
        if (ok && scrapeAliasHops < 2) {
            char alias[256];
            if (Scrape_AliasTarget(scrapePart, alias, sizeof(alias))) {
                char url[2048];
                char part[2200];
                const char *playlist = Scrape_Playlist(scrapeId);
                snprintf(part, sizeof(part), "%s", scrapePart);
                FileRemove(scrapePart);
                scrapePart[0] = '\0';
                scrapeAliasHops++;
                if (playlist && Scrape_ImageUrl(url, sizeof(url), playlist, alias) == 0
                    && ScrapeMenu_SpawnCurl(url, part))
                    return;
                scrapeMisses++;
                scrapeAliasHops = 0;
                scrapeGame++;
                ScrapeMenu_Advance();
                return;
            }
        }
        if (ok && Scrape_LooksLikeImage(scrapePart) && ScrapeMenu_Decodes(scrapePart)) {
            FileRemove(scrapeDest);
            if (FileMove(scrapePart, scrapeDest) != 0) {
                FileRemove(scrapePart);
                scrapeMisses++;
            } else {
                Boxart_MissReset();
                if (scrapeActive >= 0) {
                    int gi = CoverReveal_GridIndex(scrapeActive);
                    int wasNew = 0;
                    if (gi >= 0 && gi < MAX_GAMES && gi < ActiveGameTotal()) {
                        const GameEntry *g = &ActiveGames()[gi];
                        wasNew = GameIsLaunchable(g)
                            && (gameBoxarts[gi].id == 0 || CoverReveal_IsKey(gi)
                                || CoverReveal_ShowNew(gi));
                    }
                    UnloadBoxart(scrapeActive);
                    GetBoxart(scrapeActive);
                    if (gi >= 0 && gi < ActiveGameCount() && gi != scrapeActive)
                        GetBoxart(gi);
                    if (wasNew) CoverReveal_Arm(gi);
                }
            }
        } else {
            FileRemove(scrapePart);
            scrapeMisses++;
            Msg_Set(&scrapeMsg, S_SCRAPE_DOWNLOAD_FAILED, 0, NULL);
        }
        scrapePart[0] = '\0';
        scrapeAliasHops = 0;
        scrapeGame++;
        ScrapeMenu_Advance();
        return;
    }

    if (scrapePhase == SCRAPE_DATES) {
        char *year = code == 0 ? LoadFileText(scrapePart) : NULL;
        char *month = code == 0 ? LoadFileText(scrapePart2) : NULL;
        if (year && month) SortPanel_DatesScrape(year, month);
        if (year) UnloadFileText(year);
        if (month) UnloadFileText(month);
        FileRemove(scrapePart);
        FileRemove(scrapePart2);
        scrapePart[0] = '\0';
        scrapePart2[0] = '\0';
        if (scrapeIndexNext) ScrapeMenu_StartIndex();
        else if (year && month) ScrapeMenu_Finish();
        else ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
    }
}

/* ---- Repository download (gear screen). One background job at a time:
 * tools/repo_sync.sh checks deps, clones or fast-forwards (only when the
 * remote moved), checks the ROM and builds; it writes logs/repos/<name>.log
 * and a one-line logs/repos/<name>.status. ---- */
#define REPO_MAX NSO_REPO_MAX
static NsoMsg repoMsg[REPO_MAX];
static bool repoHasResult[REPO_MAX];
static int repoQueue[REPO_MAX];
static int repoQueueLen = 0;
static int repoRunning = -1;
static NsoProc repoProc;
static int repoPollTick = 0;
static bool repoBuildOnly[REPO_MAX];   /* queued as Install: build mode, no fetch */
static int repoExitPlus1[REPO_MAX];    /* last repo_sync exit + 1; 0 = none */

static void Repo_Paths(int i, char *log, size_t ln, char *st, size_t sn) {
    snprintf(log, ln, "%s/logs/repos/%s.log", GetBaseDirectory(), nso_repos[i].name);
    snprintf(st, sn, "%s/logs/repos/%s.status", GetBaseDirectory(), nso_repos[i].name);
}

static bool Repo_ReadStatus(int i, char *dst, size_t n) {
    char log[2048], st[2048];
    Repo_Paths(i, log, sizeof(log), st, sizeof(st));
    FILE *f = fopen(st, "r");
    if (!f) return false;
    bool ok = fgets(dst, (int)n, f) != NULL;
    fclose(f);
    if (ok) dst[strcspn(dst, "\r\n")] = '\0';
    return ok && dst[0] != '\0';
}

/* "<key> [detail]" from repo_sync.sh -> translated message. */
static void Repo_SetFromStatus(int i, const char *line) {
    char key[64] = "";
    const char *detail = line + strcspn(line, " ");
    snprintf(key, sizeof(key), "%.*s", (int)strcspn(line, " "), line);
    while (*detail == ' ') detail++;
    int id = Repo_StatusKey(key);
    if (id < 0) Msg_Set(&repoMsg[i], S_RAW, 0, line);
    else Msg_Set(&repoMsg[i], id, 0, detail);
}

/* Disk-only state (no network): a few stat() calls. */
static RepoLocalState Repo_DiskState(int i, bool *binOut) {
    const RepoEntry *r = &nso_repos[i];
    char dir[2048], path[2304];
    snprintf(dir, sizeof(dir), "%s/%s", GetBaseDirectory(), r->dir);
    bool exists = DirectoryExists(dir);
    snprintf(path, sizeof(path), "%s/.git", dir);
    bool git = DirectoryExists(path);
    snprintf(path, sizeof(path), "%s/%s", dir, r->binary);
    bool bin = FileExists(path);
    bool rom = false;
    if (r->rom) {
        snprintf(path, sizeof(path), "%s/%s", dir, r->rom);
        rom = FileExists(path);
    }
    if (binOut) *binOut = bin;
    return Repo_LocalState(exists, git, bin, r->rom != NULL, rom);
}

static bool Repo_Busy(int i) {
    if (i == repoRunning) return true;
    for (int q = 0; q < repoQueueLen; q++) if (repoQueue[q] == i) return true;
    return false;
}

/* Install watch state (Repo_Watch below). */
static RepoLocalState repoDisk[REPO_MAX];
static bool repoDiskKnown[REPO_MAX];

/* One press can build it now (badge, notice, Install button). */
static bool Repo_Offer(int i) {
    if (i < 0 || i >= nso_repo_count || i >= REPO_MAX || !repoDiskKnown[i] || Repo_Busy(i)) return false;
    return Repo_CanInstall(repoDisk[i], repoExitPlus1[i] - 1);
}

/* Disk-only state for repos without a job result yet. */
static void Repo_RefreshLocal(void) {
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (repoHasResult[i] || Repo_Busy(i)) continue;
        bool bin = false;
        RepoLocalState ls = Repo_DiskState(i, &bin);
        int id = (ls == REPO_LOCAL_COPY && bin) ? S_REPO_LOCAL_READY : Repo_LocalStr(ls);
        if (repoDiskKnown[i] && repoDisk[i] == ls && Repo_Offer(i)) id = S_REPO_INSTALLABLE;
        Msg_Set(&repoMsg[i], id, 0, NULL);
    }
}

static void Repo_StartNext(void) {
    static char a[10][2304];
    char *argv[12];
    if (repoRunning >= 0 || repoQueueLen == 0) return;
    int i = repoQueue[0];
    memmove(repoQueue, repoQueue + 1, sizeof(int) * (size_t)(--repoQueueLen));
    const RepoEntry *r = &nso_repos[i];
    snprintf(a[0], sizeof(a[0]), "%s/tools/repo_sync.sh", GetBaseDirectory());
    Repo_Paths(i, a[1], sizeof(a[1]), a[2], sizeof(a[2]));
    snprintf(a[3], sizeof(a[3]), "%s/%s", GetBaseDirectory(), r->dir);
    snprintf(a[4], sizeof(a[4]), "%s", r->url);
    snprintf(a[5], sizeof(a[5]), "%s", r->binary);
    snprintf(a[6], sizeof(a[6]), "%s", r->rom ? r->rom : "-");
    snprintf(a[7], sizeof(a[7]), "%s", r->deps ? r->deps : "-");
    snprintf(a[8], sizeof(a[8]), "%s", r->build);
    snprintf(a[9], sizeof(a[9]), "%s", repoBuildOnly[i] ? "build" : "sync");
    argv[0] = "sh";
    for (int k = 0; k < 10; k++) argv[k + 1] = a[k];
    argv[11] = NULL;
    FileRemove(a[2]);
    repoProc = NsoSpawnArgv(NULL, argv);
    repoHasResult[i] = true;
    if (!NsoProcOk(repoProc)) {
        Msg_Set(&repoMsg[i], S_REPO_START_FAILED, 0, NULL);
        return;
    }
    repoRunning = i;
    Msg_Set(&repoMsg[i], S_REPO_CHECKING, 0, NULL);
}

/* buildOnly = Install: build the checkout on disk, never clone or fetch. */
static void Repo_Enqueue(int i, bool buildOnly) {
    if (i < 0 || i >= nso_repo_count || i >= REPO_MAX || Repo_Busy(i)) return;
    repoBuildOnly[i] = buildOnly;
    repoQueue[repoQueueLen++] = i;
    repoHasResult[i] = true;
    Msg_Set(&repoMsg[i], S_REPO_QUEUED, 0, NULL);
    Repo_StartNext();
}

static bool repoWatchNow = true;   /* re-check disk state on the next frame */

static void Repo_Poll(void) {
    int code = 1;
    if (repoRunning < 0) return;
    if (!NsoSpawnExited(&repoProc, &code)) {
        char line[160];
        if (++repoPollTick % 15 == 0 && Repo_ReadStatus(repoRunning, line, sizeof(line))) {
            Repo_SetFromStatus(repoRunning, line);
        }
        return;
    }
    char line[160];
    if (Repo_ReadStatus(repoRunning, line, sizeof(line))) {
        Repo_SetFromStatus(repoRunning, line);
    } else {
        Msg_Set(&repoMsg[repoRunning], Repo_ExitStr(code), 0, NULL);
    }
    repoExitPlus1[repoRunning] = code + 1;
    repoRunning = -1;
    repoWatchNow = true;
    Repo_StartNext();
}

/* ---- Install watch. Disk-only (no network), every REPO_WATCH_SEC, when the
 * window regains focus and right after a repo_sync job exits. A transition
 * into "can build now" (downloaded, ROM present if needed, not built) shows
 * a notice; A on it, the repo row or Details > Install runs repo_sync.sh in
 * build mode. ROMs are never fetched: ROM needed only says where to put it. */
#define REPO_WATCH_SEC 3.0
static struct { int repo; RepoNote note; double until; } repoNotice = { -1, REPO_NOTE_NONE, 0.0 };

/* Grid title of the game this repo builds (same system + dir), else its name. */
static void System_Prepare(int s);

static const char *Repo_Title(int i) {
    for (int s = 0; s < SYSTEM_COUNT; s++) {
        if (strcmp(systems[s].platform->id, nso_repos[i].system) != 0) continue;
        System_Prepare(s);   /* the grid's titles, not the raw catalog's */
        for (int g = 0; g < *systems[s].gameCount; g++) {
            const GameEntry *e = &systems[s].games[g];
            if (e->dir && e->title && strcmp(e->dir, nso_repos[i].dir) == 0) return e->title;
        }
    }
    return nso_repos[i].name;
}

static void Repo_Watch(void) {
    static double next = 0.0;
    static bool wasFocused = true;
    bool focused = IsWindowFocused();
    double now = GetTime();
    if (focused && !wasFocused) repoWatchNow = true;
    wasFocused = focused;
    if (!repoWatchNow && now < next) return;
    repoWatchNow = false;
    next = now + REPO_WATCH_SEC;
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (Repo_Busy(i)) continue;   /* mid-job: judge it when it exits */
        if (!repoDiskKnown[i] && repoExitPlus1[i] == 0) {
            char line[160];   /* earlier run's result (logs/repos/<name>.status) */
            if (Repo_ReadStatus(i, line, sizeof(line))) repoExitPlus1[i] = Repo_StatusExit(line) + 1;
        }
        RepoLocalState st = Repo_DiskState(i, NULL);
        RepoNote note = Repo_Transition(repoDiskKnown[i], repoDisk[i], st);
        bool changed = repoDiskKnown[i] && repoDisk[i] != st;
        repoDisk[i] = st;
        repoDiskKnown[i] = true;
        /* Disk moved on from the last job's message (ROM dropped in, binary
         * deleted...): show the disk state. ROM needed / installed keep the
         * job's more detailed line. */
        if (changed && (note == REPO_NOTE_NONE || note == REPO_NOTE_INSTALLABLE)) repoHasResult[i] = false;
        if (note == REPO_NOTE_INSTALLABLE) repoExitPlus1[i] = 0;   /* new state: offer again */
        if (note == REPO_NOTE_NONE) continue;
        repoNotice.repo = i;
        repoNotice.note = note;
        repoNotice.until = now + (note == REPO_NOTE_INSTALLABLE ? 10.0 : 7.0);
    }
    Repo_RefreshLocal();
}

/* The notice takes A only while it offers an install that is still valid. */
static bool Repo_NoticeActionable(void) {
    return repoNotice.repo >= 0 && repoNotice.note == REPO_NOTE_INSTALLABLE
        && GetTime() < repoNotice.until && Repo_Offer(repoNotice.repo);
}

/* Top-centre toast, same look as the info bar. */
static void Repo_NoticeDraw(Font font) {
    int i = repoNotice.repo;
    double left = repoNotice.until - GetTime();
    if (i < 0 || left <= 0.0) return;
    if (repoNotice.note == REPO_NOTE_INSTALLABLE && !Repo_Offer(i)) return;
    char text[512];
    const RepoEntry *r = &nso_repos[i];
    if (repoNotice.note == REPO_NOTE_ROM_NEEDED) {
        snprintf(text, sizeof(text), T(S_NOTE_ROM), Repo_Title(i), r->rom ? r->rom : "-", r->dir);
    } else {
        snprintf(text, sizeof(text), T(repoNotice.note == REPO_NOTE_INSTALLABLE ? S_NOTE_INSTALL
                                                                              : S_NOTE_INSTALLED),
                 Repo_Title(i));
    }
    float op = (float)fmin(1.0, fmin(left / 0.4, (GetTime() - (repoNotice.until
                 - (repoNotice.note == REPO_NOTE_INSTALLABLE ? 10.0 : 7.0))) / 0.25));
    if (op <= 0.0f) return;
    float fs = (float)font.baseSize;
    char hintBuf[512];
    const char *draw = Nso_HintTextForProfile(Pad_ActiveProfile(), text, hintBuf, sizeof hintBuf);
    Vector2 m = MeasureTextEx(font, draw, fs, 2.0f);
    float w = m.x + 48.0f, h = 56.0f;   /* clears the gear screen's tabs */
    float x = ((float)GetScreenWidth() - w) * 0.5f, y = 14.0f - (1.0f - op) * 20.0f;
    DrawRectangleRounded((Rectangle){ x, y, w, h }, 0.35f, 8, Fade(BLACK, 0.85f * op));
    DrawCircleV((Vector2){ x + 14.0f, y + h * 0.5f }, 5.0f,
                Fade(repoNotice.note == REPO_NOTE_ROM_NEEDED ? ORANGE : (Color){ 0, 190, 255, 255 }, op));
    DrawTextEx(font, draw, (Vector2){ x + 24.0f, y + (h - m.y) * 0.5f }, fs, 2.0f, Fade(WHITE, op));
}

/* The controller-connected tip: a line in the bottom legend bar's own style (its font, size and ink),
 * a small picture of the pad plus "<pad> connected (Player N)", in the middle of the legend bar, for
 * PAD_NOTICE_SEC. No panel and no drop animation. */
static void PadNotice_Draw(Font font) {
    const CtlTip *tip;
    if (!Ctl_TipCurrent(&tip)) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const float k = StatusHudK(sw, sh), fs = 44.0f * k, midBot = sh - 61.0f * k;
    Font f = slotFont.texture.id ? slotFont : font;
    const char *name = tip->name[0] ? tip->name : T(S_PAD_CONTROLLER);
    const char *text = tip->player > 0 ? TextFormat(T(tip->gone ? S_PAD_DISCONNECTED_PLAYER : S_PAD_CONNECTED_PLAYER), name, tip->player)
                                       : TextFormat(T(tip->gone ? S_PAD_DISCONNECTED : S_PAD_CONNECTED), name);
    Vector2 tm = MeasureTextEx(f, text, fs, 0.0f);
    float iconW = 64.0f * k, iconH = 44.0f * k, gap = 16.0f * k;
    float total = iconW + gap + tm.x, x = (sw - total) * 0.5f;
    Ctl_DrawType((Rectangle){ x, midBot - iconH * 0.5f, iconW, iconH }, tip->type, false, MENU_BG);
    StatusDrawText(f, text, x + iconW + gap, midBot, fs, STATUS_INK);
}

/* Repository entry that builds this game of the active system (same dir), or -1. */
static int Game_Repo(const GameEntry *g) {
    if (!g || !g->dir) return -1;
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (strcmp(nso_repos[i].system, ActiveSystem()->platform->id) == 0
            && strcmp(nso_repos[i].dir, g->dir) == 0) return i;
    }
    return -1;
}

/* Small "Install" pill used on game tiles. */
static void Repo_BadgeDraw(Font font, Rectangle tile) {
    float fs = fmaxf(14.0f, fminf(24.0f, tile.height * 0.09f));
    const char *t = T(S_DET_INSTALL);
    Vector2 m = MeasureTextEx(font, t, fs, 1.0f);
    Rectangle b = { tile.x + tile.width - m.x - 22.0f, tile.y + 8.0f, m.x + 14.0f, m.y + 6.0f };
    DrawRectangleRounded(b, 0.5f, 8, (Color){ 0, 150, 220, 235 });
    DrawTextEx(font, t, (Vector2){ b.x + 7.0f, b.y + 3.0f }, fs, 1.0f, WHITE);
}

static void Lang_ConfigPath(char *dst, size_t n) {
    snprintf(dst, n, "%s/config/nso.cfg", GetBaseDirectory());
}

/* ---- In-system sidebar (grid rail + B/O menu), as in the reference video:
 * four line icons (Single player, Play together, Play online, Settings),
 * icon + label rows when open, and a Settings panel over the blurred grid.
 * Icons are raylib primitives (no art). The first three have no function;
 * Two Players and Play online show a short Coming soon toast. ---- */
typedef enum { SB_ITEM_SINGLE = 0, SB_ITEM_TOGETHER, SB_ITEM_ONLINE, SB_ITEM_SETTINGS,
               SB_ITEM_COUNT } SidebarItem;
enum { SB_SET_VER_NA = 0, SB_SET_VER_NA_EU, SB_SET_RUMBLE, SB_SET_CONTROLS, SB_SET_CRTGEOM,
       SB_SET_PAD,
       SB_SET_COUNT };   /* PAD: the controller screen (NES/SNES/N64/GameCube);
                          * CRTGEOM: N64/GameCube only (NES/SNES have it as SB_RETRO_CRTGEOM) */

/* Stored per system in config/nso.cfg ("<id>.versions", "<id>.rumble",
 * "<id>.show_controls"; NES/SNES also independent "<id>.pixel" and
 * "<id>.scanlines", each "0" or "1", default both on). A one-time
 * "<id>.screen_ver" = "2" stamp forces both on and drops leftover
 * "<id>.screen"; after that, the user's choices are kept. N64/GameCube
 * embeds still use .screen as EMBED_SCREEN_* (default Pixel Perfect; not
 * shown in Settings). */
typedef struct {
    int versions;
    bool rumble;
    bool showControls;
    int screen;       /* N64/GC embeds: EMBED_SCREEN_*; unused for NES/SNES */
    bool pixel;       /* NES/SNES: largest integer scale, square pixels */
    bool scanlines;   /* NES/SNES: scanlines at 90% opacity */
    bool crtgeom;     /* "CRT Geometry" (shaders/crtgeom.glsl), off by default */
} SysSettings;
static const char *const SCREEN_MODE_KEYS[3] = { "4:3", "pixel", "crt" };
static SysSettings sysSettings[sizeof(systems) / sizeof(systems[0])];

static bool SysIdIsRetro(const char *id);

static void SysSettings_LoadAll(void) {
    char cfg[2112], v[32];
    bool retroReset = false;
    Lang_ConfigPath(cfg, sizeof(cfg));
    char *text = Cfg_ReadAll(cfg);   /* the whole file: it outgrew 4 KB */
    if (!text) return;
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        const char *id = systems[i].platform->id;
        char key[64];
        /* defaults: NA, rumble on, controls shown, Pixel Perfect + Scanlines on */
        SysSettings s = { 0, true, true, 1, true, true, false };
        snprintf(key, sizeof(key), "%s.versions", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.versions = strcmp(v, "na_eu") == 0 ? 1 : 0;
        snprintf(key, sizeof(key), "%s.rumble", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.rumble = strcmp(v, "0") != 0;
        snprintf(key, sizeof(key), "%s.show_controls", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.showControls = strcmp(v, "0") != 0;
        if (SysIdIsRetro(id)) {
            if (Cfg_RetroScreenLoad(text, id, &s.pixel, &s.scanlines)
                && strcmp(id, "megadrive") != 0)
                retroReset = true;
        } else {
            snprintf(key, sizeof(key), "%s.screen", id);
            if (Cfg_Get(text, key, v, sizeof(v)))
                for (int m = 0; m < 3; m++) if (strcmp(v, SCREEN_MODE_KEYS[m]) == 0) s.screen = m;
        }
        snprintf(key, sizeof(key), "%s.crtgeom", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.crtgeom = strcmp(v, "1") == 0;
        sysSettings[i] = s;
    }
    if (retroReset) {
        static char a[65536], b[65536];
        bool ok = Cfg_RetroScreenStamp(text, "nes", a, sizeof(a))
               && Cfg_RetroScreenStamp(a, "snes", b, sizeof(b));
        if (ok) {
            FILE *w = fopen(cfg, "w");
            if (w) { ok = fputs(b, w) >= 0; ok = (fclose(w) == 0) && ok; }
            else ok = false;
        }
        if (!ok) fprintf(stderr, "NSO: cannot reset NES/SNES Game Screen in %s\n", cfg);
    }
    free(text);
}

static void SysSettings_Save(int sys) {
    char dir[2048], cfg[2112], key[64];
    const char *id = systems[sys].platform->id;
    const SysSettings *s = &sysSettings[sys];
    bool ok = true;
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    MakeDirectory(dir);
    Lang_ConfigPath(cfg, sizeof(cfg));
    snprintf(key, sizeof(key), "%s.versions", id);
    ok &= Cfg_SaveKey(cfg, key, s->versions ? "na_eu" : "na");
    snprintf(key, sizeof(key), "%s.rumble", id);
    ok &= Cfg_SaveKey(cfg, key, s->rumble ? "1" : "0");
    snprintf(key, sizeof(key), "%s.show_controls", id);
    ok &= Cfg_SaveKey(cfg, key, s->showControls ? "1" : "0");
    if (SysIdIsRetro(id)) {
        snprintf(key, sizeof(key), "%s.pixel", id);
        ok &= Cfg_SaveKey(cfg, key, s->pixel ? "1" : "0");
        snprintf(key, sizeof(key), "%s.scanlines", id);
        ok &= Cfg_SaveKey(cfg, key, s->scanlines ? "1" : "0");
        snprintf(key, sizeof(key), "%s.screen_ver", id);
        ok &= Cfg_SaveKey(cfg, key, NSO_RETRO_SCREEN_VER);
    }
    snprintf(key, sizeof(key), "%s.crtgeom", id);
    ok &= Cfg_SaveKey(cfg, key, s->crtgeom ? "1" : "0");
    if (!ok) fprintf(stderr, "NSO: cannot save %s\n", cfg);
}

static bool SysIsNes(int sys) {
    return strcmp(systems[sys].platform->id, "nes") == 0;
}
static bool SysIsSnes(int sys) {
    return strcmp(systems[sys].platform->id, "snes") == 0;
}
static bool SysIsN64(int sys) {
    return strcmp(systems[sys].platform->id, "n64") == 0;
}
static bool SysIsGamecube(int sys) {
    return strcmp(systems[sys].platform->id, "gamecube") == 0;
}
static bool SysIdIsRetro(const char *id) {
    return id && (strcmp(id, "nes") == 0 || strcmp(id, "snes") == 0
                  || strcmp(id, "megadrive") == 0);
}
/* The systems with a controller screen (padui.h): NES, SNES, N64 and GameCube. */
static bool SysHasPad(int sys) {
    return SysIsNes(sys) || SysIsSnes(sys) || SysIsN64(sys) || SysIsGamecube(sys);
}
static StrId PadEntryLabel(int sys) {
    return SysIsGamecube(sys) ? S_PC_ENTRY_GC : SysIsN64(sys) ? S_PC_ENTRY_N64
         : SysIsSnes(sys) ? S_PC_ENTRY_SNES : S_PC_ENTRY;
}
/* 0 NES, 1 SNES, 2 N64, 3 GameCube — the PadUi_Open / PadUi_Select kind. */
static int PadUi_KindOf(int sys) {
    if (SysIsGamecube(sys)) return 3;
    if (SysIsN64(sys)) return 2;
    if (SysIsSnes(sys)) return 1;
    return 0;
}

/* The last Settings row of the current system: the controller entry exists for NES, SNES, N64 and GameCube. */
static int SetRowLast(void) {
    if (SysHasPad(currentSystem)) return SB_SET_PAD;
    return SysIdIsRetro(systems[currentSystem].platform->id) ? SB_SET_CONTROLS : SB_SET_CRTGEOM;
}

static int sidebarItem = SB_ITEM_SINGLE;
static bool sidebarPanelFocus = false;   /* Settings: focus in the right panel */
static int sidebarSetRow = 0;
/* One-shot icon animation per item; selection changes animate only the new
 * item, while opening or confirming can replay the current item. */
static double sbAnimStart[SB_ITEM_COUNT] = { -100.0, -100.0, -100.0, -100.0 };
static int sbAnimDir[SB_ITEM_COUNT];
static const float SB_ANIM_ENTER_SEC = 0.55f;
static float sbGearRestAngle = 0.0f;
static float sbGearFromAngle = 0.0f;

static void SidebarAnim_Play(int item, int dir) {
    sbAnimStart[item] = GetTime();
    sbAnimDir[item] = dir;
    if (item == SB_ITEM_SETTINGS) {
        sbGearFromAngle = sbGearRestAngle;
        sbGearRestAngle += (float)dir * 80.0f;
    }
}

/* Side menu sounds sliced from the Switch Online side-menu reference clip (SFX_SIDE_*). Moving the focus and
 * opening the Settings panel still play NSO's earlier navigate / click; the clip's own sounds are SFX_SIDE_MOVE
 * and SFX_SIDE_ACCEPT: point these two at them to switch. */
#define SB_SFX_MOVE   SFX_NAVIGATE
#define SB_SFX_ACCEPT SFX_CLICK

static void Sidebar_Select(int item) {
    if (item == sidebarItem) return;
    sidebarItem = item;
    SidebarAnim_Play(item, +1);
    Sfx_Play(SB_SFX_MOVE);
}

/* Progress 0..1 of the item's one-shot, or -1 when it is at rest. */
static float SidebarAnim_Progress(int item) {
    float p = (float)(GetTime() - sbAnimStart[item]) / SB_ANIM_ENTER_SEC;
    return (p >= 0.0f && p < 1.0f) ? p : -1.0f;
}

/* Icon fills erase (alpha 0) inside the icon texture so overlapping people
 * hide what is behind them without knowing the background colour. */
static void IconErase(bool on) {
    if (on) {
        rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
    } else {
        EndBlendMode();
    }
}

/* Polyline arc / ellipse of thickness th; angles in degrees (0 = right, 90 = down). */
static void IconArc(Vector2 c, float rx, float ry, float a0, float a1, float th, Color col) {
    int seg = 48;
    Vector2 prev = { c.x + rx * cosf(a0 * DEG2RAD), c.y + ry * sinf(a0 * DEG2RAD) };
    DrawCircleV(prev, th * 0.5f, col);
    for (int k = 1; k <= seg; k++) {
        float a = (a0 + (a1 - a0) * (float)k / (float)seg) * DEG2RAD;
        Vector2 p = { c.x + rx * cosf(a), c.y + ry * sinf(a) };
        DrawLineEx(prev, p, th, col);
        DrawCircleV(p, th * 0.5f, col);
        prev = p;
    }
}

/* Head + shoulders outline in a box of height s centred at c; fill hides
 * what is behind (used where people overlap). */
static void IconPerson(Vector2 c, float s, float th, Color col, Color fill, bool solidFill) {
    Vector2 head = { c.x, c.y - s * 0.22f };
    float hr = s * 0.2f;
    Rectangle body = { c.x - s * 0.34f, c.y + s * 0.06f, s * 0.68f, s * 0.42f };
    if (solidFill) {
        IconErase(true);
        DrawRectangleRounded(body, 0.9f, 24, fill);
        DrawCircleV(head, hr + th * 0.5f, fill);
        IconErase(false);
    }
    DrawRectangleRoundedLinesEx(body, 0.9f, 24, th, col);
    IconArc(head, hr, hr, 0.0f, 360.0f, th, col);
}

static float IconBump(float x) {   /* 0..1..0 over x in [0,1], 0 elsewhere */
    return (x <= 0.0f || x >= 1.0f) ? 0.0f : sinf(x * PI);
}

/* Video's settings gear as line art: six flat-topped teeth (one pointing
 * up) with rounded corners, traced as one closed outline, plus a round hole. */
static void IconGear(Vector2 c, float s, float th, float rotDeg, Color col) {
    const int n = 240;
    const float R = s * 0.40f, root = s * 0.315f;     /* tooth tip / valley radius */
    const float aTop = 14.0f, aBase = 26.5f;          /* half-angles: tooth top / flank foot */
    Vector2 prev = { 0 }, first = { 0 };
    for (int k = 0; k <= n; k++) {
        float a = 360.0f * (float)k / (float)n;
        float d = fmodf(a, 60.0f);                    /* angle from the nearest tooth centre */
        if (d > 30.0f) d = 60.0f - d;
        float u = (d <= aTop) ? 1.0f : (d >= aBase) ? 0.0f : 1.0f - (d - aTop) / (aBase - aTop);
        u = u * u * (3.0f - 2.0f * u);                /* smoothstep rounds tip and valley */
        float r = root + (R - root) * u;
        float ang = (a - 90.0f + rotDeg) * DEG2RAD;
        Vector2 pt = { c.x + r * cosf(ang), c.y + r * sinf(ang) };
        if (k == 0) first = pt;
        else DrawLineEx(prev, k == n ? first : pt, th, col);
        DrawCircleV(pt, th * 0.5f, col);
        prev = pt;
    }
    IconArc(c, s * 0.135f, s * 0.135f, 0.0f, 360.0f, th, col);
}

/* p: one-shot progress 0..1 (or < 0 at rest); dir: +1 enter, -1 leave (softer). */
static void DrawSidebarIcon(int item, Vector2 c, float s, Color col, Color fill, float p, int dir) {
    float th = fmaxf(2.0f, s * 0.065f);
    float amp = dir < 0 ? 0.5f : 1.0f;
    bool on = p >= 0.0f;
    switch (item) {
        case SB_ITEM_SINGLE: {   /* one small hop */
            float hop = on ? IconBump(p) * s * 0.10f * amp : 0.0f;
            IconPerson((Vector2){ c.x, c.y - hop }, s * 0.95f, th, col, fill, false);
        } break;
        case SB_ITEM_TOGETHER: {   /* members pop once in turn: left, right, front */
            Vector2 pos[3] = { { c.x - s * 0.2f, c.y - s * 0.12f }, { c.x + s * 0.2f, c.y - s * 0.12f },
                               { c.x, c.y + s * 0.16f } };
            for (int k = 0; k < 3; k++) {
                float sc = on ? 1.0f + 0.2f * amp * IconBump(p * 2.0f - (float)k * 0.5f) : 1.0f;
                IconPerson(pos[k], s * (k == 2 ? 0.62f : 0.55f) * sc, th * 0.85f, col, fill, true);
            }
        } break;
        case SB_ITEM_ONLINE: {   /* globe stays still; person hops like Single */
            Vector2 g = { c.x + s * 0.12f, c.y - s * 0.1f };
            float r = s * 0.36f;
            float ith = th * 0.8f;
            float hop = on ? IconBump(p) * s * 0.10f * amp : 0.0f;
            IconArc(g, r, r, 0.0f, 360.0f, th, col);
            /* 3 latitudes (north, equator, south) as chords */
            DrawLineEx((Vector2){ g.x - r, g.y }, (Vector2){ g.x + r, g.y }, ith, col);
            float lat = 0.38f * r;
            float hx = sqrtf(r * r - lat * lat);
            DrawLineEx((Vector2){ g.x - hx, g.y - lat }, (Vector2){ g.x + hx, g.y - lat }, ith, col);
            DrawLineEx((Vector2){ g.x - hx, g.y + lat }, (Vector2){ g.x + hx, g.y + lat }, ith, col);
            /* 3 meridians, 30° apart; one is the vertical diameter */
            for (int i = -1; i <= 1; i++) {
                float lon = (float)i * (PI / 6.0f);
                float sl = sinf(lon);
                float rx = r * fabsf(sl);
                if (rx < 0.5f)
                    DrawLineEx((Vector2){ g.x, g.y - r }, (Vector2){ g.x, g.y + r }, ith, col);
                else if (rx < r * 0.97f) {
                    if (sl >= 0.0f) IconArc(g, rx, r, -90.0f,  90.0f, ith, col);
                    else            IconArc(g, rx, r,  90.0f, 270.0f, ith, col);
                }
            }
            IconPerson((Vector2){ c.x - s * 0.22f, c.y + s * 0.22f - hop }, s * 0.55f, th * 0.85f, col, fill, true);
        } break;
        default: {   /* gear turns 80 degrees and holds its new position */
            float e = on ? 1.0f - (1.0f - p) * (1.0f - p) : 0.0f;  /* ease out */
            float angle = on ? sbGearFromAngle + (sbGearRestAngle - sbGearFromAngle) * e
                             : sbGearRestAngle;
            IconGear(c, s, th, angle, col);
        } break;
    }
}

/* Icons are drawn SB_ICON_SS x larger into a transparent texture, mipmapped,
 * then drawn down with trilinear filtering: smooth edges on any background
 * without touching the rest of the UI (no global MSAA). */
#define SB_ICON_SS 4
static RenderTexture2D sbIconRT[SB_ITEM_COUNT];
static int sbIconRTSize = 0;
static bool sbIconAtRest[SB_ITEM_COUNT];   /* texture holds the resting icon in sbIconCol */
static Color sbIconCol[SB_ITEM_COUNT];

/* Settings panel pass: the panel is drawn here while it fades / slides, then composited with its alpha. */
static RenderTexture2D sbPanelRT = {0};
static float sbPanelA = 0.0f;   /* 0 = hidden, 1 = shown; follows the panel focus */

static void SidebarIcons_Unload(void) {
    if (sbPanelRT.id) UnloadRenderTexture(sbPanelRT);
    sbPanelRT = (RenderTexture2D){ 0 };
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        if (sbIconRT[i].id) UnloadRenderTexture(sbIconRT[i]);
        sbIconRT[i] = (RenderTexture2D){ 0 };
        sbIconAtRest[i] = false;
    }
    sbIconRTSize = 0;
}

/* Renders item's icon (box = logical size in px) and returns its texture. */
static Texture2D SidebarIcon_Render(int item, float box, float iconS, Color col, float p, int dir) {
    int size = (int)ceilf(box) * SB_ICON_SS;
    if (size != sbIconRTSize) {
        SidebarIcons_Unload();
        for (int i = 0; i < SB_ITEM_COUNT; i++) sbIconRT[i] = LoadRenderTexture(size, size);
        sbIconRTSize = size;
    }
    RenderTexture2D *rt = &sbIconRT[item];
    bool rest = p < 0.0f;
    if (rest && sbIconAtRest[item] && ColorIsEqual(sbIconCol[item], col)) return rt->texture;
    sbIconAtRest[item] = rest;   /* re-render only while animating or on a colour change */
    sbIconCol[item] = col;
    Color clear = { col.r, col.g, col.b, 0 };   /* same RGB: no dark fringe when filtered */
    BeginTextureMode(*rt);
    ClearBackground(clear);
    DrawSidebarIcon(item, (Vector2){ size * 0.5f, size * 0.5f }, iconS * SB_ICON_SS, col, clear, p, dir);
    EndTextureMode();
    GenTextureMipmaps(&rt->texture);
    SetTextureFilter(rt->texture, TEXTURE_FILTER_TRILINEAR);
    return rt->texture;
}

static float SidebarRowY(int item) {
    return (float)GetScreenHeight() * (0.590f + 0.085f * (float)item);
}

static void DrawFitText(Font font, const char *text, Vector2 at, float size, float maxW, Color col) {
    Vector2 m = MeasureTextEx(font, text, size, 1.0f);
    if (m.x > maxW && m.x > 0.0f) { size *= maxW / m.x; m = MeasureTextEx(font, text, size, 1.0f); }
    DrawTextEx(font, text, (Vector2){ at.x, at.y - m.y * 0.5f }, size, 1.0f, col);
}

/* ---- NES / SNES Settings panel: "Game Screen" with two independent toggles
 * (Pixel Perfect and Scanlines), a preview of the current combination, then
 * "Control Display". N64 keeps SidebarPanel_Draw as is. ---- */
enum { SB_RETRO_PIXEL = 0, SB_RETRO_SCANLINES = 1, SB_RETRO_CRTGEOM = 2 };
static bool SysIsRetro(int sys) {
    return SysIdIsRetro(systems[sys].platform->id);
}

static EmbedScreen ActiveEmbedScreen(void) {
    const SysSettings *s = &sysSettings[currentSystem];
    if (SysIsRetro(currentSystem))
        return (EmbedScreen){ s->pixel, s->scanlines, false, s->crtgeom };
    return (EmbedScreen){
        s->screen == EMBED_SCREEN_PIXEL,
        s->screen == EMBED_SCREEN_CRT || s->crtgeom,   /* no Scanlines toggle: the CRT look has its beam lines */
        s->screen != EMBED_SCREEN_PIXEL,
        s->crtgeom
    };
}

/* Optional local screenshot (never shipped; assets/images/ is gitignored):
 * assets/images/settings_<id>.png. Loaded once; code-drawn scene otherwise. */
static Texture2D retroShot[2];
static bool retroShotTried[2];

static Texture2D RetroShot(bool snes) {
    int k = snes ? 1 : 0;
    if (!retroShotTried[k]) {
        retroShotTried[k] = true;
        const char *p = GetDataPath(snes ? "assets/images/settings_snes.png" : "assets/images/settings_nes.png");
        if (FileExists(p)) {
            retroShot[k] = LoadTexture(p);
            if (retroShot[k].id) SetTextureFilter(retroShot[k], TEXTURE_FILTER_BILINEAR);
        }
    }
    return retroShot[k];
}

static void RetroShots_Unload(void) {
    for (int k = 0; k < 2; k++) {
        if (retroShot[k].id) UnloadTexture(retroShot[k]);
        retroShot[k] = (Texture2D){ 0 };
        retroShotTried[k] = false;
    }
}

/* Generic platformer scene on a 64 x 48 cell canvas: sky, clouds, blocks,
 * a pipe, bushes, ground and a status bar. NES palette or a richer SNES one. */
static void DrawRetroScene(Rectangle r, bool snes) {
    float u = r.width / 64.0f, v = r.height / 48.0f;
#define RS_CELL(cx, cy, cw, chh, col) DrawRectangleRec((Rectangle){ r.x + (cx) * u, r.y + (cy) * v, (cw) * u, (chh) * v }, col)
    if (snes) {
        DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.8f),
                               (Color){ 96, 160, 248, 255 }, (Color){ 200, 232, 255, 255 });
        DrawCircleV((Vector2){ r.x + 14 * u, r.y + 37 * v }, 11 * u, (Color){ 72, 176, 96, 255 });
        DrawCircleV((Vector2){ r.x + 44 * u, r.y + 38 * v }, 14 * u, (Color){ 48, 152, 80, 255 });
        DrawCircleV((Vector2){ r.x + 12 * u, r.y + 34 * v }, 3 * u, (Color){ 120, 208, 128, 255 });
    } else {
        RS_CELL(0, 0, 64, 39, ((Color){ 164, 228, 252, 255 }));
    }
    Color cloud = WHITE;
    RS_CELL(6, 5, 7, 3, cloud); RS_CELL(8, 4, 3, 1, cloud);
    RS_CELL(44, 3, 8, 3, cloud); RS_CELL(46, 2, 4, 1, cloud);
    Color blk = snes ? (Color){ 248, 200, 40, 255 } : (Color){ 228, 160, 72, 255 };
    Color blkD = snes ? (Color){ 176, 112, 16, 255 } : (Color){ 136, 80, 24, 255 };
    RS_CELL(18, 12, 8, 4, blkD); RS_CELL(18.5f, 12.5f, 7, 3, blk);
    RS_CELL(7, 22, 8, 4, blkD); RS_CELL(7.5f, 22.5f, 7, 3, blk);
    /* hero */
    Color hat = snes ? (Color){ 232, 40, 40, 255 } : (Color){ 200, 56, 32, 255 };
    RS_CELL(28, 9, 4, 2, hat); RS_CELL(28, 11, 4, 2, ((Color){ 252, 188, 148, 255 }));
    RS_CELL(28, 13, 4, 3, (snes ? (Color){ 40, 72, 216, 255 } : hat));
    /* big blocks */
    RS_CELL(30, 18, 10, 20, ((Color){ 152, 184, 248, 255 }));
    RS_CELL(22, 25, 10, 13, ((Color){ 248, 200, 192, 255 }));
    RS_CELL(40, 19, 1.5f, 19, ((Color){ 24, 24, 24, 255 }));
    /* pipe */
    Color pipe = snes ? (Color){ 24, 200, 72, 255 } : (Color){ 56, 168, 40, 255 };
    Color pipeD = snes ? (Color){ 8, 120, 40, 255 } : (Color){ 24, 104, 16, 255 };
    RS_CELL(48, 24, 10, 3, pipeD); RS_CELL(49, 27, 8, 11, pipe); RS_CELL(50, 27, 1.5f, 11, ((Color){ 160, 240, 160, 255 }));
    /* bushes */
    for (int k = 0; k < 3; k++) {
        DrawCircleV((Vector2){ r.x + (4.5f + k * 4.0f) * u, r.y + 36.5f * v }, 2.0f * u, pipe);
    }
    /* ground + status bar */
    RS_CELL(0, 38, 64, 3, (snes ? (Color){ 216, 160, 88, 255 } : (Color){ 228, 200, 120, 255 }));
    for (int k = 0; k < 16; k++) RS_CELL(k * 4.0f, 38.5f, 2, 1, ((Color){ 96, 64, 24, 255 }));
    RS_CELL(0, 41, 64, 7, ((Color){ 16, 16, 16, 255 }));
    RS_CELL(2, 42, 36, 5, ((Color){ 232, 232, 232, 255 })); RS_CELL(3, 43, 34, 3, ((Color){ 24, 24, 24, 255 }));
    for (int k = 0; k < 3; k++) { RS_CELL(42 + k * 7.0f, 42, 6, 5, ((Color){ 232, 232, 232, 255 }));
                                  RS_CELL(43 + k * 7.0f, 43, 4, 3, ((Color){ 176, 216, 216, 255 })); }
#undef RS_CELL
}

/* Preview of the current Pixel Perfect + Scanlines combination. The picture
 * keeps the game's aspect (dark side bars in a 4:3 frame); scanlines are
 * overlaid when that toggle is on. */
static void DrawRetroThumb(Rectangle r, bool snes, bool scanlines, bool allowShot) {
    float w = r.width * 0.82f;
    DrawRectangleRec(r, (Color){ 66, 68, 68, 255 });
    Rectangle img = { r.x + (r.width - w) * 0.5f, r.y, w, r.height };
    Texture2D shot = allowShot ? RetroShot(snes) : (Texture2D){ 0 };
    if (shot.id) {
        DrawTexturePro(shot, (Rectangle){ 0, 0, (float)shot.width, (float)shot.height }, img,
                       (Vector2){ 0 }, 0.0f, WHITE);
    } else {
        BeginScissorMode((int)img.x, (int)img.y, (int)ceilf(img.width), (int)ceilf(img.height));
        DrawRetroScene(img, snes);
        EndScissorMode();
    }
    if (scanlines) {
        float step = fmaxf(2.0f, img.height / 48.0f);
        for (float y = img.y; y < img.y + img.height; y += step)
            DrawRectangleRec((Rectangle){ img.x, y, img.width, step * 0.45f }, Fade((Color){ 40, 60, 70, 255 }, 0.28f));
    }
}

static void SidebarPanelRetro_Draw(Font font, Color red) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const SysSettings *st = &sysSettings[currentSystem];
    bool snes = strcmp(systems[currentSystem].platform->id, "snes") == 0;
    float hx = sw * 0.446f, cx = sw * 0.455f, bx = sw * 0.481f, bw = sw * 0.390f;
    float th = fmaxf(2.0f, sh * 0.0028f);
    float hsize = (float)font.baseSize * 0.85f, osize = (float)font.baseSize * 1.2f;
    Color pink = { 238, 139, 144, 255 }, curFill = { 223, 233, 231, 255 };

    DrawFitText(font, T(S_SET_SCREEN), (Vector2){ hx, sh * 0.092f }, hsize, sw - hx, WHITE);
    DrawFitText(font, T(S_SET_CTRL_DISPLAY), (Vector2){ hx, sh * 0.774f }, hsize, sw - hx, WHITE);

    float r = sh * 0.016f;
    /* Same thumbnail size as the pre-ba98df1 Game Screen cards. */
    float ch = sh * 0.155f;
    Rectangle frame = { bx, sh * 0.132f, sw * 0.112f + 2.0f * th, ch };
    DrawRectangleLinesEx(frame, th * 0.6f, WHITE);
    Rectangle thumb = { frame.x + th, frame.y + th, sw * 0.112f, ch - 2.0f * th };
    DrawRetroThumb(thumb, snes, st->scanlines, SysIsNes(currentSystem) || SysIsSnes(currentSystem));

    static const StrId labels[3] = { S_SET_PIXEL, S_SET_SCANLINES, S_SET_CRTGEOM };
    /* Raised to sit under the small thumb without a large gap. */
    static const float rowY[3] = { 0.36f, 0.48f, 0.60f };
    bool on[3] = { st->pixel, st->scanlines, st->crtgeom };
    float bh = sh * 0.069f;
    for (int k = 0; k < 3; k++) {
        float y = sh * rowY[k];
        bool cur = (k == sidebarSetRow);
        Rectangle box = { bx, y - bh * 0.5f, bw * 0.99f, bh };
        if (cur) DrawRectangleRec(box, curFill);
        else DrawRectangleLinesEx(box, th * 0.6f, WHITE);
        const char *lab = T(labels[k]);
        DrawFitText(font, lab, (Vector2){ sw * 0.504f, y }, osize, bw - sw * 0.03f, cur ? pink : WHITE);
        Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
        if (on[k]) {
            DrawRectangleRec(cb, red);
            DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f }, th * 1.3f, WHITE);
            DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f }, th * 1.3f, WHITE);
        } else {
            DrawRectangleLinesEx(cb, th * 0.7f, WHITE);
        }
    }

    /* Control Display: one checkbox row (same box as the N64 panel). */
    float y = sh * 0.844f;
    bool cur = (sidebarSetRow == SB_SET_CONTROLS);
    Rectangle box = { bx, y - bh * 0.5f, bw * 0.99f, bh };
    if (cur) DrawRectangleRec(box, curFill);
    else DrawRectangleLinesEx(box, th * 0.6f, WHITE);
    DrawFitText(font, T(S_SET_CONTROLS), (Vector2){ sw * 0.504f, y }, osize, bw - sw * 0.03f, cur ? pink : WHITE);
    Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
    if (st->showControls) {
        DrawRectangleRec(cb, red);
        DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f }, th * 1.3f, WHITE);
        DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f }, th * 1.3f, WHITE);
    } else {
        DrawRectangleLinesEx(cb, th * 0.7f, WHITE);
    }

    if (SysHasPad(currentSystem)) {
        float phy = sh * 0.900f, py = sh * 0.958f;
        bool pcur = (sidebarSetRow == SB_SET_PAD);
        Rectangle pbox = { bx, py - bh * 0.5f, bw * 0.99f, bh };
        DrawFitText(font, T(S_PC_HEAD), (Vector2){ hx, phy }, hsize, sw - hx, WHITE);
        if (pcur) DrawRectangleRec(pbox, curFill);
        else DrawRectangleLinesEx(pbox, th * 0.6f, WHITE);
        DrawFitText(font, T(PadEntryLabel(currentSystem)), (Vector2){ sw * 0.504f, py }, osize,
                    bw - sw * 0.03f, pcur ? pink : WHITE);
    }
}

/* Settings panel (right of the open menu, over the blurred grid). */
static void SidebarPanel_Draw(Font font, Color red) {
    if (SysIsRetro(currentSystem)) { SidebarPanelRetro_Draw(font, red); return; }
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const SysSettings *st = &sysSettings[currentSystem];
    float hx = sw * 0.449f, cx = sw * 0.46f, bx = sw * 0.485f, bw = sw * 0.387f, bh = sh * 0.066f;
    float th = fmaxf(2.0f, sh * 0.0028f);
    float hsize = (float)font.baseSize * 0.85f, osize = (float)font.baseSize * 1.2f;   /* video sizes */
    struct { StrId head; float hy; } heads[] = {
        { S_SET_VERSIONS, 0.212f }, { S_SET_RUMBLE, 0.500f }, { S_SET_CONTROLS, 0.696f } };
    struct { StrId label; float y; bool radio; bool on; } rows[SB_SET_CONTROLS + 1] = {
        { S_SET_VER_NA, 0.280f, true, st->versions == 0 },
        { S_SET_VER_NA_EU, 0.373f, true, st->versions == 1 },
        { S_SET_ENABLED, 0.569f, false, st->rumble },
        { S_SET_SHOW, 0.766f, false, st->showControls } };

    for (int k = 0; k < 3; k++) {
        DrawFitText(font, T(heads[k].head), (Vector2){ hx, sh * heads[k].hy }, hsize, sw - hx, WHITE);
    }
    for (int k = 0; k <= SB_SET_CONTROLS; k++) {
        float y = sh * rows[k].y;
        bool cur = (k == sidebarSetRow);
        Rectangle box = { bx, y - bh * 0.5f, bw, bh };
        if (cur) DrawRectangleRec(box, WHITE);
        else DrawRectangleLinesEx(box, th, WHITE);
        DrawFitText(font, T(rows[k].label), (Vector2){ bx + sw * 0.0225f, y }, osize,
                    bw - sw * 0.03f, cur ? red : WHITE);

        float r = sh * 0.016f;
        if (rows[k].radio) {
            if (rows[k].on) {
                DrawCircleV((Vector2){ cx, y }, r, WHITE);
                DrawCircleV((Vector2){ cx, y }, r * 0.62f, red);
            } else {
                IconArc((Vector2){ cx, y }, r, r, 0.0f, 360.0f, th, WHITE);
            }
        } else {
            Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
            if (rows[k].on) {
                DrawRectangleRec(cb, red);
                DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f },
                           th * 1.3f, WHITE);
                DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f },
                           th * 1.3f, WHITE);
            } else {
                DrawRectangleLinesEx(cb, th, WHITE);
            }
        }
    }
    {   /* Game Screen: CRT Geometry (N64 / GameCube games drawn by NSO; the others keep their window) */
        float hy = 0.828f, y = sh * 0.880f, r = sh * 0.016f;
        bool cur = (sidebarSetRow == SB_SET_CRTGEOM);
        DrawFitText(font, T(S_SET_SCREEN), (Vector2){ hx, sh * hy }, hsize, sw - hx, WHITE);
        Rectangle box = { bx, y - bh * 0.5f, bw, bh };
        Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
        if (cur) DrawRectangleRec(box, WHITE);
        else DrawRectangleLinesEx(box, th, WHITE);
        DrawFitText(font, T(S_SET_CRTGEOM), (Vector2){ bx + sw * 0.0225f, y }, osize, bw - sw * 0.03f, cur ? red : WHITE);
        if (st->crtgeom) {
            DrawRectangleRec(cb, red);
            DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f }, th * 1.3f, WHITE);
            DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f }, th * 1.3f, WHITE);
        } else {
            DrawRectangleLinesEx(cb, th, WHITE);
        }
    }
    if (SysHasPad(currentSystem)) {
        float hy = 0.928f, y = sh * 0.978f, r = sh * 0.016f;
        bool cur = (sidebarSetRow == SB_SET_PAD);
        DrawFitText(font, T(S_PC_HEAD), (Vector2){ hx, sh * hy }, hsize, sw - hx, WHITE);
        Rectangle box = { bx, y - bh * 0.5f, bw, bh };
        if (cur) DrawRectangleRec(box, WHITE);
        else DrawRectangleLinesEx(box, th, WHITE);
        DrawFitText(font, T(PadEntryLabel(currentSystem)), (Vector2){ bx + sw * 0.0225f, y }, osize,
                    bw - sw * 0.03f, cur ? red : WHITE);
        (void)r;
    }
}

/* Settings panel vertical shift: the controller mapping page (padui). */
static float sbPanelShift = 0.0f;

#define SNESLIST_IMPLEMENTATION
#include "sneslist.h"
#include "gamesel_ui.h"
#include "padui.h"
#include "ctl_ui.h"
#include "upd_ui.h"

/* The map of a system (padmap.h) is the games' buttons; NSO's own menus do not read it (one input on
 * every screen: the nav pad, ctl_ui.h). */
static const PadSys *MenuPad_System(int sys, const PadSysMap **map)
{
    const PadSys *ps = NULL;
    const PadSysMap *m = NULL;
    if (SysIsNes(sys)) { ps = &PADSYS_NES; m = &nesPad; }
    else if (SysIsSnes(sys)) { ps = &PADSYS_SNES; m = &snesPad; }
    else if (SysIsN64(sys)) { ps = &PADSYS_N64; m = &n64Pad; }
    else if (SysIsGamecube(sys)) { ps = &PADSYS_GC; m = &gcPad; }
    if (map) *map = m;
    return ps;
}

/* The games NSO runs itself read this map (embed.h); their menus do not. */
static void Embed_UseMenuPadMap(void)
{
    const PadSysMap *own;
    const PadSys *ps = MenuPad_System(currentSystem, &own);
    int kind = SysIsGamecube(currentSystem) ? 3 : SysIsN64(currentSystem) ? 2 : SysIsSnes(currentSystem) ? 1 : 0;
    Embed_SetPadMap(ps && own ? Ctl_GameMap(ps, own) : NULL, kind);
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
    if (sidebarWidth < 1.0f) return;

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
        bool panelOn = settled && sidebarItem == SB_ITEM_SETTINGS;
        float dt = GetFrameTime() > 0.05f ? 0.05f : GetFrameTime();
        if (!panelOn) sbPanelA = 0.0f;
        else if (sidebarPanelFocus) sbPanelA = fminf(1.0f, sbPanelA + dt / SB_PANEL_IN_SEC);
        else sbPanelA = fmaxf(0.0f, sbPanelA - dt / SB_PANEL_OUT_SEC);
    }

    /* Icon textures first: render-texture passes cannot run inside the scissor. */
    Texture2D iconTex[SB_ITEM_COUNT];
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        Color fg = (i == sidebarItem) ? systemBg : WHITE;
        iconTex[i] = SidebarIcon_Render(i, iconBox, iconS, fg, SidebarAnim_Progress(i), sbAnimDir[i]);
    }

    /* Blurred mosaic is drawn behind when expanded; dim it like the video. */
    if (t > 0.0f) DrawRectangle((int)sidebarWidth, 0, (int)(sw - sidebarWidth) + 1, (int)sh, Fade(BLACK, 0.35f * t));

    /* Move mode: the whole rail slides off to the left (after the icon
     * render-texture passes, which reset the matrix). */
    float slide = 0.5f - 0.5f * cosf(PI * railSlideT);
    bool slid = slide > 0.0f;
    if (slid) { rlPushMatrix(); rlTranslatef(-(sidebarWidth + 1.0f) * slide, 0.0f, 0.0f); }
    /* Half-strength cover/legend shadow on the exposed edge; follows width and the move-mode slide. */
    DrawSoftShadow((Rectangle){ 0.0f, 0.0f, sidebarWidth, sh }, 0.0f, 8, 0.5f);
    DrawRectangle(0, 0, (int)sidebarWidth, (int)sh, systemBg);

    BeginScissorMode(0, 0, (int)sidebarWidth, (int)sh);
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        float y = SidebarRowY(i);
        bool sel = (i == sidebarItem);
        Color fg = WHITE;
        if (sel) {
            /* Morph like the old gear strip: rail = padded rounded square,
             * open = full-width sharp bar (pink while the panel has focus). */
            float pad = (railW - boxS) * 0.5f * (1.0f - t);
            float roundness = SIDEBAR_HIGHLIGHT_ROUNDNESS * (1.0f - t);
            Rectangle bar = { pad, y - boxS * 0.5f, boxS + (sidebarWidth - boxS) * t, boxS };
            if (t <= 0.0f) bar.width = boxS;
            Color bc = ColorLerp(WHITE, pink, sbPanelA);
            if (roundness < 0.001f) DrawRectangleRec(bar, bc);
            else DrawRectangleRounded(bar, roundness, 8, bc);
            fg = systemBg;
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

static void DrawSlotImages(const GridLayout *layout, Texture2D *images, int numImgs) {
    if (numImgs <= 0 || !layout) return;

    int origin_x = layout->originX;
    int content_w = layout->contentW;
    int screen_h = layout->screenH;
    float v_offset = viewportY;

    if (layout->rowCount < 1) return;

    float mv = liftT;
    if (mv > 0.0f) DrawRectangle(0, 0, GetScreenWidth(), screen_h, Fade(MOVE_BG, mv));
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
            if (Repo_Offer(Game_Repo(&ActiveGames()[i])))
                Repo_BadgeDraw(slotFont, (Rectangle){ox, oy, draw_w, draw_h});
        }
    }

    if (GameIdx >= 0 && GameIdx < numImgs) {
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
        if (!hideFlipGone) {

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
            if (grow < 0.0f) grow = 0.0f;
            if (grow > 1.0f) grow = 1.0f;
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
        if (Repo_Offer(Game_Repo(&ActiveGames()[GameIdx])))
            Repo_BadgeDraw(slotFont, (Rectangle){draw_x, draw_y_scaled, scaled_w, scaled_h});

        float pulse = sinf((float)GetTime() * 5.6f) * 0.5f + 0.5f;
        unsigned char r = (unsigned char)(255 * (1.0f - pulse));
        unsigned char g = (unsigned char)(255 * (1.0f - pulse));
        unsigned char b = (unsigned char)(255 * (1.0f - pulse));
        unsigned char a = (unsigned char)(255 * (1.0f - pulse * 0.95f));
        Color line_color = {r, g, b, a};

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
    }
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
    if (sidebarClosing || sbWidthPhase != SB_WIDTH_IDLE) return;
    if (!sidebarOpen) return;

    sidebarExpandPending = false;
    sidebarClosing = true;
    sidebarOpen = true; /* stay open until rail settle */
    sidebarPanelFocus = false;
    if (sidebarItem != SB_ITEM_SINGLE) {   /* rail highlight rests on Single player (video); a reset, not a move */
        sidebarItem = SB_ITEM_SINGLE;
        SidebarAnim_Play(SB_ITEM_SINGLE, +1);
    }

    sbWidthRest = SidebarOpenWidth();
    sbWidthFrom = SidebarRailWidth();
    sbWidthT = 0.0f;
    sbWidthPhase = SB_WIDTH_TO_RAIL;
    targetSidebarWidth = sbWidthFrom;

    /* Close sidebar bar fully, then open mosaic (no overlap). */
    if (currentState == MOSAIC || currentState == LAUNCHING) {
        InfoBar_Request(INFO_BAR_MOSAIC);
    } else {
        InfoBar_Request(INFO_BAR_NONE);
    }
}

/* Actually expand width + info bars (call after selected tile has shrunk). */
static void ExpandSidebarMenu(void) {
    sidebarExpandPending = false;
    sidebarPanelFocus = false;
    SidebarAnim_Play(sidebarItem, +1);   /* play the selected row as the menu opens */
    sidebarClosing = false;
    sidebarOpen = true;

    sbWidthRest = SidebarOpenWidth();
    sbWidthFrom = sidebarWidth < SidebarRailWidth() ? sidebarWidth : SidebarRailWidth();
    sbWidthT = 0.0f;
    sbWidthPhase = SB_WIDTH_TO_PEAK;
    targetSidebarWidth = sbWidthRest;

    /* Close mosaic bar fully, then open sidebar bar (no overlap). */
    InfoBar_Request(INFO_BAR_SIDEBAR);
}

/* Start open sequence: shrink selection first, then expand. */
static void RequestSidebarExpand(void) {
    if (sidebarOpen || sidebarExpandPending || sidebarClosing || sbWidthPhase != SB_WIDTH_IDLE) {
        return;
    }
    sidebarExpandPending = true;
}

static void UpdateSidebarWidth(void) {
    float rail = SidebarRailWidth();
    float open = SidebarOpenWidth();

    if (sbWidthPhase != SB_WIDTH_IDLE) {
        float dt = GetFrameTime();
        sbWidthT += dt > 0.05f ? 0.05f : dt;
        float end = (float)(SB_KNOT_N - 1) * SB_KNOT_SEC;
        if (sidebarClosing) {
            /* Close: straight to the rail, speeding up (no bounce). */
            sbWidthPhase = SB_WIDTH_TO_RAIL;
            targetSidebarWidth = rail;
            sidebarWidth = rail + (sbWidthRest - rail) * SidebarCurve(SB_CLOSE_KNOTS, sbWidthT);
            if (sbWidthT >= end) {
                sidebarWidth = rail;
                sbWidthPhase = SB_WIDTH_IDLE;
                sidebarClosing = false;
                sidebarOpen = false;
            }
        } else {
            /* Open: out past full width, then settle back. */
            sbWidthPhase = sbWidthT < 4.0f * SB_KNOT_SEC ? SB_WIDTH_TO_PEAK : SB_WIDTH_TO_REST;
            targetSidebarWidth = sbWidthRest;
            sidebarWidth = sbWidthFrom + (sbWidthRest - sbWidthFrom) * SidebarCurve(SB_OPEN_KNOTS, sbWidthT);
            if (sbWidthT >= end) {
                sidebarWidth = sbWidthRest;
                sbWidthPhase = SB_WIDTH_IDLE;
            }
        }
        UpdateGearSpin();
        return;
    }

    if ((currentState == MOSAIC || currentState == LAUNCHING ||
                (screenSliding && slideDirection < 0)) && !sidebarOpen
               && !sidebarClosing) {
        if (screenSliding && slideDirection > 0) {
            /* Leave mosaic: collapse strip to 0 (shrink through 1px). */
            targetSidebarWidth = 0.0f;
        } else {
            /* Idle rail while browsing mosaic. */
            targetSidebarWidth = rail;
        }
    } else if (sidebarOpen && !sidebarClosing) {
        /* Keep settled open width if display resizes. */
        targetSidebarWidth = open;
        sbWidthRest = open;
    }

    sidebarWidth += (targetSidebarWidth - sidebarWidth) * SIDEBAR_WIDTH_LERP;
    if (fabsf(sidebarWidth - targetSidebarWidth) < 1.0f) {
        sidebarWidth = targetSidebarWidth;
    }

    UpdateGearSpin();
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
    if (gsOpen && sidebarPanelFocus) {   /* Select games owns the panel (and its runs) */
        GameSel_Input(up, down, ok, back, IsKeyPressed(KEY_LEFT) || gpLeft);
        return;
    }
    if (padOpen && sidebarPanelFocus) {   /* the controller screen owns the panel */
        PadUi_Input(up, down, ok, back, IsKeyPressed(KEY_LEFT) || gpLeft);
        return;
    }
    if (scrapeBusy) {   /* a scrape owns the menu: B cancels it */
        if (back) ScrapeMenu_Cancel();
        return;
    }
    if (sidebarPanelFocus) {
        if (back || IsKeyPressed(KEY_LEFT) || gpLeft) { sidebarPanelFocus = false; Sfx_Play(SFX_SIDE_BACK); Hide_Resync(true); return; }
        /* the CRT Geometry row of N64/GameCube does not exist for NES/SNES (theirs sits under Scanlines) */
        int skipRow = SysIsRetro(currentSystem) ? SB_SET_CRTGEOM : -1;
        if (up && sidebarSetRow > 0) {
            sidebarSetRow--;
            if (sidebarSetRow == skipRow) sidebarSetRow--;
            Sfx_Play(SB_SFX_MOVE);
        }
        if (down && sidebarSetRow < SetRowLast()) {
            sidebarSetRow++;
            if (sidebarSetRow == skipRow) sidebarSetRow++;
            Sfx_Play(SB_SFX_MOVE);
        }
        if (ok) {
            Sfx_Play(SFX_CLICK);
            SysSettings *st = &sysSettings[currentSystem];
            if (sidebarSetRow == SB_SET_PAD) {
                PadUi_Open(PadUi_KindOf(currentSystem));
                return;
            }
            if (SysIsRetro(currentSystem) && sidebarSetRow == SB_RETRO_PIXEL) st->pixel = !st->pixel;
            else if (SysIsRetro(currentSystem) && sidebarSetRow == SB_RETRO_SCANLINES) st->scanlines = !st->scanlines;
            else if (SysIsRetro(currentSystem) && sidebarSetRow == SB_RETRO_CRTGEOM) {
                st->crtgeom = !st->crtgeom;
            }
            else if (SysIsRetro(currentSystem)) st->showControls = !st->showControls;
            else if (sidebarSetRow == SB_SET_VER_NA) st->versions = 0;
            else if (sidebarSetRow == SB_SET_VER_NA_EU) st->versions = 1;
            else if (sidebarSetRow == SB_SET_RUMBLE) st->rumble = !st->rumble;
            else if (sidebarSetRow == SB_SET_CRTGEOM) {
                st->crtgeom = !st->crtgeom;
            }
            else st->showControls = !st->showControls;
            SysSettings_Save(currentSystem);
        }
        return;
    }
    if (back) { Sfx_Play(SFX_SIDE_LEAVE); CollapseSidebarToRail(); return; }
    if (up && sidebarItem > 0) Sidebar_Select(sidebarItem - 1);
    if (down && sidebarItem < SB_ITEM_COUNT - 1) Sidebar_Select(sidebarItem + 1);
    if (sidebarItem == SB_ITEM_SETTINGS && (ok || IsKeyPressed(KEY_RIGHT) || gpRight)) {
        sidebarPanelFocus = true;
        sidebarSetRow = 0;
        sbPanelShift = 0.0f;
        if (padOpen) PadUi_Close();
        if (!GameSel_Busy()) gsOpen = false;
        Msg_Clear(&scrapeMsg);
        Sfx_Play(SB_SFX_ACCEPT);
    } else if (ok) {
        SidebarAnim_Play(sidebarItem, +1);   /* no function: replay the one-shot */
        Sfx_Play(SFX_CLICK);
        if (sidebarItem == SB_ITEM_TOGETHER || sidebarItem == SB_ITEM_ONLINE)
            LaunchMsg_Show(S_COMING_SOON);
    }
}

static bool SortPanel_Active(void);

static bool OverlayActive(void) {
    return SortPanel_Active() || sidebarOpen || sidebarExpandPending || sidebarClosing
        || sbWidthPhase != SB_WIDTH_IDLE
        || mosaicExitPhase != MOSAIC_EXIT_NONE
        || liveConfirm != 0
        || powerDialogOpen || ctlOpen || updOpen;
}

/* Select-games pipeline (gamesel.h) of a catalog game, -1 = none. */
static int GamePipelineOf(const GameEntry *game) {
    for (int s = 0; s < SYSTEM_COUNT; s++) {
        const GameEntry *g = systems[s].games;
        if (game >= g && game < g + *systems[s].gameCount)
            return Gs_FindPipeline(systems[s].platform->id, game->title);
    }
    return -1;
}

/* Resolve a catalog/scan ROM path after the roms/ move (repos/roms → roms).
 * dst is NSO-relative. */
static bool Rom_ResolveRel(const char *rel, char *dst, size_t n)
{
    if (!dst || n == 0) return false;
    dst[0] = '\0';
    if (!rel || !rel[0]) return false;
    if (FileExists(GetDataPath(rel))) { snprintf(dst, n, "%s", rel); return true; }
    if (strncmp(rel, "repos/roms/", 11) == 0) {
        char alt[1200];
        snprintf(alt, sizeof(alt), "%s/%s", Gs_RomRoot(), rel + 11);
        if (FileExists(GetDataPath(alt))) { snprintf(dst, n, "%s", alt); return true; }
    }
    return false;
}

/* Playable: the binary plus whatever its pipeline says the game also needs
 * (assets, the provisioned ROM). */
static bool GameIsLaunchable(const GameEntry *game) {
    int p;
    char romRel[1200];
    if (!GameBinaryPresent(game)) return false;
    if (game->rom && game->rom[0] && !Rom_ResolveRel(game->rom, romRel, sizeof(romRel)))
        return false;
    p = GamePipelineOf(game);
    return p < 0 || Gs_NeedsMet(&gs_pipelines[p], GsRelExists, NULL);
}

/* Path consumed by the next LaunchGame / StartEmbeddedGame (NSO_STATE_LOAD). */
static char stateLoadPath[1200];

/* ---- Y Move: user game order, config/order-<system id>.txt ---- */
static void Order_Path(int sys, char *dst, size_t n) {
    snprintf(dst, n, "%s/config/order-%s.txt", GetBaseDirectory(), systems[sys].platform->id);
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
        Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL, g ? g->rom : NULL,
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

/* ---- PC ports NSO gets ready in the background (the PC Ports tab's A or "PC port" in the
 * info menu). Binary ports download their checked release and adapter; build ports download checked
 * source and compile locally against the user's verified ROM. NSO_PORTS_URL overrides the release
 * asset prefix. ---- */
typedef enum { PG_IDLE = 0, PG_BUSY, PG_FAIL } PgState;
#define PG_MAX 8
static PgState pgState[PG_MAX];
static NsoProc pgProc[PG_MAX];
#ifndef NSO_VERSION
#define NSO_VERSION "0.2.2"
#endif
static const char *PortGet_Script =
    "set -e\n"
    "url=$1; dest=$2; file=$3; gurl=$4; gsha=$5; gbin=$6\n"
    "mkdir -p \"$dest\"\n"
    "tmp=$(mktemp -d \"$dest/.nso-get.XXXXXX\")\n"
    "trap 'rm -rf \"$tmp\"' EXIT\n"
    "if [ ! -x \"$dest/$gbin\" ]; then\n"
    "  curl -fsSL --max-time 600 --retry 2 -A nso -o \"$tmp/g.tar.gz\" \"$gurl\"\n"
    "  echo \"$gsha  $tmp/g.tar.gz\" | sha256sum -c --status\n"
    "  mkdir \"$tmp/g\"\n"
    "  tar --no-same-owner -xzf \"$tmp/g.tar.gz\" -C \"$tmp/g\"\n"
    "  top=${gbin%%/*}\n"
    "  [ -f \"$tmp/g/$gbin\" ] && [ -x \"$tmp/g/$gbin\" ]\n"
    "  rm -rf \"$dest/$top\"\n"
    "  mv \"$tmp/g/$top\" \"$dest/$top\"\n"
    "fi\n"
    "if [ ! -s \"$dest/$file\" ]; then\n"
    "  curl -fsSL --max-time 600 --retry 2 -A nso -o \"$tmp/p.tar.gz\" \"$url\"\n"
    "  mkdir \"$tmp/x\"\n"
    "  tar --no-same-owner --no-same-permissions -xzf \"$tmp/p.tar.gz\" -C \"$tmp/x\"\n"
    "  f=$(find \"$tmp/x\" -mindepth 1 -maxdepth 2 -type f -name \"$file\" | head -n 1)\n"
    "  [ -n \"$f\" ] && [ -s \"$f\" ]\n"
    "  [ \"$(head -c 4 \"$f\" | tail -c 3)\" = ELF ]\n"
    "  chmod 644 \"$f\"\n"
    "  mv -f \"$f\" \"$dest/$file\"\n"
    "fi\n";

/* A "build" port (SM64, Star Fox 64, Mario Kart 64, SMBR): its recipe (systems/<system>/<id>/nso-build.sh in stage, written from
 * portsrc.h) names the tools it needs first (missing ones -> missing.txt, exit 21); then the official
 * source at its pin (sha256 checked) is built with NSO's module sources against the user's ROM (a
 * symlink, only read). Only the recipe's $outs stay in dest (the module last, so a half install is
 * never "ready"); the source, the build and the stage are deleted. Output -> dest/build.log, kept on
 * failure. */
static const char *PortGet_BuildScript =
    "dest=$1; source=$2; gsha=$3; rom=$4; stage=$5; recipe=$6; raylib=$7\n"
    "log=\"$dest/build.log\"; miss=\"$dest/missing.txt\"\n"
    "mkdir -p \"$dest\" || exit 1\n"
    "rm -f \"$miss\"\n"
    "exec >\"$log\" 2>&1\n"
    "case $dest in *' '*) at=${TMPDIR:-/tmp} ;; *) at=$dest ;; esac\n"   /* make cannot take spaces */
    "tmp=$(mktemp -d \"$at/.nso-build.XXXXXX\") || exit 1\n"
    "trap 'rm -rf \"$tmp\" \"$stage\"' EXIT\n"
    "need=''\n"
    "have() { command -v \"$1\" >/dev/null 2>&1 || need=\"$need $1\"; }\n"
    "chk() {\n"
    "  printf '#include <%s>\\nint main(void) { return 0; }\\n' \"$1\" >\"$tmp/t.c\"\n"
    "  cc $2 -o \"$tmp/t\" \"$tmp/t.c\" $3 >/dev/null 2>&1 || need=\"$need $4\"\n"
    "}\n"
    "fetch() {\n"
    "  echo \"source: $1\"\n"
    "  curl -fsSL --max-time 900 --retry 2 -A nso -o \"$tmp/a.tar.gz\" \"$1\"\n"
    "  echo \"$2  $tmp/a.tar.gz\" | sha256sum -c\n"
    "  mkdir -p \"$3\"\n"
    "  tar --no-same-owner -xzf \"$tmp/a.tar.gz\" -C \"$3\" --strip-components=1\n"
    "  rm -f \"$tmp/a.tar.gz\"\n"
    "}\n"
    "if [ -d \"$source\" ]; then :; else for c in curl tar sha256sum; do have \"$c\"; done; fi\n"
    ". \"$stage/$recipe\" || exit 1\n"
    "nso_need\n"
    "if [ -n \"$need\" ]; then\n"
    "  echo \"missing:$need\"\n"
    "  echo \"${need# }\" >\"$miss\"\n"
    "  exit 21\n"
    "fi\n"
    "set -e\n"
    "mkdir \"$tmp/nso\" \"$tmp/out\"\n"
    "if command -v nso_source >/dev/null 2>&1; then nso_source; else fetch \"$source\" \"$gsha\" \"$tmp/src\"; fi\n"
    "/bin/cp -R \"$stage/.\" \"$tmp/nso/\"\n"
    "jobs=${NSO_BUILD_JOBS:-$(nproc 2>/dev/null || echo 2)}\n"
    "nso_build\n"
    "for f in $outs; do\n"
    "  [ -s \"$tmp/out/$f\" ]\n"
    "  case $f in *.so) [ \"$(head -c 4 \"$tmp/out/$f\" | tail -c 3)\" = ELF ] ;; esac\n"
    "  /bin/cp -f \"$tmp/out/$f\" \"$dest/.$f.new\"\n"
    "done\n"
    "for f in $outs; do mv -f \"$dest/.$f.new\" \"$dest/$f\"; done\n"
    "rm -f \"$log\"\n";

static int PortGet_Index(const PortAsset *a) { return a ? (int)(a - port_assets) : -1; }

static bool PortGet_Ready(const PortAsset *a)
{
    char rel[512], bin[512];
    if (!a) return false;
    snprintf(rel, sizeof(rel), "%s/%s", a->dir, a->file);
    snprintf(bin, sizeof(bin), "%s/%s", a->dir, a->gameBin);
    return FileExists(GetDataPath(rel)) && FileExists(GetDataPath(bin));
}

static PgState PortGet_State(const PortAsset *a)
{
    int i = PortGet_Index(a);
    return (i >= 0 && i < PG_MAX) ? pgState[i] : PG_IDLE;
}

static bool PortGet_RomSeen(const PortAsset *a, char *dst, size_t n);

/* Writes NSO's module sources of a build port (portsrc.h) under stage for the build script. */
static bool PortGet_WriteStage(const PortSrc *src, const char *stage)
{
    for (int k = 0; src && k < src->count; k++) {
        char path[2400], dir[2400];
        snprintf(path, sizeof(path), "%s/%s", stage, src->files[k].path);
        snprintf(dir, sizeof(dir), "%s", path);
        char *slash = strrchr(dir, '/');
        if (slash) { *slash = '\0'; EnsureDirectoryTree(dir); }
        FILE *f = fopen(path, "wb");
        if (!f) return false;
        bool ok = fwrite(src->files[k].data, 1, src->files[k].size, f) == src->files[k].size;
        if (fclose(f) != 0) ok = false;
        if (!ok) return false;
    }
    return src != NULL;
}

static void PortGet_Start(const PortAsset *a)
{
#ifndef _WIN32
    int i = PortGet_Index(a);
    char url[4096], dest[2112], prefix[700];
    const char *env = getenv("NSO_PORTS_URL");
    char *argv[11];
    if (i < 0 || i >= PG_MAX || pgState[i] == PG_BUSY || PortGet_Ready(a)) return;
    if (a->build) {
        char rom[2048], stage[2200], localSource[2200], sourceFile[2400];
        char *bargv[12];
        const PortSrc *src = PortSrc_For(a->id);
        const char *source = a->gameUrl;
        if (!src || !PortGet_RomSeen(a, rom, sizeof(rom))) return;
        if (a->sourceDir && a->sourceDir[0]) {
            snprintf(localSource, sizeof(localSource), "%s/%s", GetBaseDirectory(), a->sourceDir);
            snprintf(sourceFile, sizeof(sourceFile), "%s/nobuild.c", localSource);
            if (DirectoryExists(localSource) && FileExists(sourceFile)) source = localSource;
        }
        if (source && !strstr(source, "://") && source[0] != '/') {
            snprintf(prefix, sizeof(prefix), "%s", env && env[0] ? env : UPDATE_URL_PREFIX "releases/download/");
            snprintf(url, sizeof(url), "%sv%s/%s", prefix, NSO_VERSION, source);
            source = url;
        }
        snprintf(dest, sizeof(dest), "%s", GetDataPath(a->dir));
        snprintf(stage, sizeof(stage), "%s/.nso-compat", dest);
        EnsureDirectoryTree(dest);
        if (!PortGet_WriteStage(src, stage)) { pgState[i] = PG_FAIL; return; }
        bargv[0] = "sh"; bargv[1] = "-c"; bargv[2] = (char *)PortGet_BuildScript; bargv[3] = "nso-port-build";
        bargv[4] = dest; bargv[5] = (char *)source; bargv[6] = (char *)a->gameSha256; bargv[7] = rom;
        bargv[8] = stage; bargv[9] = (char *)src->recipe; bargv[10] = (char *)RAYLIB_VERSION; bargv[11] = NULL;
        pgProc[i] = NsoSpawnArgv(NULL, bargv);
        pgState[i] = NsoProcOk(pgProc[i]) ? PG_BUSY : PG_FAIL;
        return;
    }
    snprintf(prefix, sizeof(prefix), "%s", env && env[0] ? env : UPDATE_URL_PREFIX "releases/download/");
    if (!PortGet_Url(prefix, NSO_VERSION, a, url, sizeof(url))) return;
    snprintf(dest, sizeof(dest), "%s", GetDataPath(a->dir));
    argv[0] = "sh"; argv[1] = "-c"; argv[2] = (char *)PortGet_Script; argv[3] = "nso-port-get";
    argv[4] = url; argv[5] = dest; argv[6] = (char *)a->file;
    argv[7] = (char *)a->gameUrl; argv[8] = (char *)a->gameSha256; argv[9] = (char *)a->gameBin; argv[10] = NULL;
    pgProc[i] = NsoSpawnArgv(NULL, argv);
    pgState[i] = NsoProcOk(pgProc[i]) ? PG_BUSY : PG_FAIL;
#else
    (void)a;
#endif
}

/* Older installs used ports/<System>/<id> or ports/<id>. Installed game files now live in
 * systems/<system>/<id>, next to that game's files (portget.h). At startup, entries from an older
 * ports folder move into that folder. A name already there is left alone. */
static void PortGet_MoveEntries(const char *from, const char *to)
{
    if (!from || !to || strcmp(from, to) == 0 || !DirectoryExists(from)) return;
    EnsureDirectoryTree(to);
    FilePathList list = LoadDirectoryFiles(from);
    for (unsigned int i = 0; i < list.count; i++) {
        const char *name = GetFileName(list.paths[i]);
        char dst[2400];
        if (!name || !name[0] || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        if (snprintf(dst, sizeof(dst), "%s/%s", to, name) >= (int)sizeof(dst)) continue;
        if (FileExists(dst) || DirectoryExists(dst)) continue;
        if (rename(list.paths[i], dst) != 0)
            fprintf(stderr, "NSO: could not move %s to %s\n", list.paths[i], dst);
    }
    UnloadDirectoryFiles(list);
    remove(from);
}

static void PortGet_MoveOld(void)
{
    for (int i = 0; i < port_asset_count; i++) {
        const char *dir = port_assets[i].dir;
        const char *sys;
        const char *slash;
        char systemUpper[32];
        char oldSys[512], oldId[512], from[2112], to[2112];
        size_t n;
        if (!dir || strncmp(dir, "systems/", 8) != 0) continue;
        sys = dir + 8;
        slash = strchr(sys, '/');
        if (!slash || slash == sys || !slash[1] || strchr(slash + 1, '/')) continue;
        n = (size_t)(slash - sys);
        if (n >= sizeof(systemUpper)) continue;
        for (size_t k = 0; k < n; k++) {
            char c = sys[k];
            systemUpper[k] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        systemUpper[n] = '\0';
        snprintf(oldSys, sizeof(oldSys), "ports/%s/%s", systemUpper, slash + 1);
        snprintf(oldId, sizeof(oldId), "ports/%s", slash + 1);
        snprintf(to, sizeof(to), "%s", GetDataPath(dir));
        snprintf(from, sizeof(from), "%s", GetDataPath(oldSys));
        PortGet_MoveEntries(from, to);
        snprintf(from, sizeof(from), "%s", GetDataPath(oldId));
        PortGet_MoveEntries(from, to);
    }
}

/* Copy the folder tree from -> to (made here); top-level files for which skip() is true stay out. */
static bool CopyTree(const char *from, const char *to, bool top, bool (*skip)(const char *name))
{
    if (MakeDirectory(to) != 0 && !DirectoryExists(to)) return false;
    FilePathList list = LoadDirectoryFiles(from);
    bool ok = true;
    for (unsigned int i = 0; ok && i < list.count; i++) {
        const char *name = GetFileName(list.paths[i]);
        char dst[2400];
        if (top && skip && skip(name)) continue;
        if (snprintf(dst, sizeof(dst), "%s/%s", to, name) >= (int)sizeof(dst)) { ok = false; break; }
        if (DirectoryExists(list.paths[i])) ok = CopyTree(list.paths[i], dst, false, skip);
        else ok = Ss_CopyFile(list.paths[i], dst) == 0;
    }
    UnloadDirectoryFiles(list);
    return ok;
}

/* Left out of the Mario Kart 64 copy: the dev binary's own asset archive (the port builds its own,
 * and SpaghettiKart would pick a copy in its save folder first), logs and its menu-pipe files. */
static bool Mk64SkipCopy(const char *name)
{
    return strcmp(GetFileExtension(name) ? GetFileExtension(name) : "", ".o2r") == 0
        || strcmp(name, "logs") == 0 || strncmp(name, "nso-menu-", 9) == 0;
}

/* Mario Kart 64 was the SpaghettiKart binary built from repos/n64/spaghettikart, saving in
 * saves/n64/mk64; the port (portget.h) saves in saves/n64/spaghettikart. At startup a copy of the
 * old saves and settings goes there once (the old folder stays), through a temp folder so a
 * failed copy leaves no half-done save folder (the next start copies over the temp folder again). */
static void Mk64_CopyOldSaves(void)
{
    char from[2112], to[2112], tmp[2200];
    snprintf(from, sizeof(from), "%s", GetDataPath("saves/n64/mk64"));
    snprintf(to, sizeof(to), "%s", GetDataPath("saves/n64/spaghettikart"));
    if (!DirectoryExists(from) || DirectoryExists(to) || FileExists(to)) return;
    snprintf(tmp, sizeof(tmp), "%s.copying", to);
    if (!CopyTree(from, tmp, true, Mk64SkipCopy) || rename(tmp, to) != 0)
        fprintf(stderr, "NSO: could not copy %s to %s\n", from, to);
}

/* A port just got ready: its card was left out of the shown grid by "Hide unplayable" (on by
 * default) when the grid was listed, so list the shown system again, like Select games does. */
static void PortGet_Relist(const PortAsset *a)
{
    if (!a || currentState != MOSAIC) return;   /* other screens list it again on the way back */
    for (int r = 0; r < nso_repo_count; r++) {
        if (strcmp(nso_repos[r].dir, a->repoDir) != 0) continue;
        if (strcmp(nso_repos[r].system, ActiveSystem()->platform->id) == 0) {
            CoverLoader_Stop();
            Hide_Resync(true);
            CoverLoader_Start();
        }
        return;
    }
}

static void PortGet_Poll(void)
{
#ifndef _WIN32
    for (int i = 0; i < port_asset_count && i < PG_MAX; i++) {
        int code = 0;
        if (pgState[i] != PG_BUSY || !NsoSpawnExited(&pgProc[i], &code)) continue;
        pgProc[i] = NsoProcNone();
        pgState[i] = (code == 0 && PortGet_Ready(&port_assets[i])) ? PG_IDLE : PG_FAIL;
        if (pgState[i] == PG_FAIL) fprintf(stderr, "NSO: could not get %s ready (exit %d)\n", port_assets[i].id, code);
        else PortGet_Relist(&port_assets[i]);
    }
#endif
}

/* The game's own ROM: roms/<System>/ first (by SHA-1), else the config key's file if it is that ROM. */
static bool PortGet_Rom(const PortAsset *a, const char *cfgValue, char *dst, size_t n)
{
    if (!a) return false;
    if (PortGet_FindRom(a, GetDataPath(a->romDir), dst, n)) return true;
    if (cfgValue && cfgValue[0]) {
        snprintf(dst, n, "%s", cfgValue[0] == '/' ? cfgValue : GetDataPath(cfgValue));
        if (PortGet_RomOk(a, dst)) return true;
    }
    dst[0] = '\0';
    return false;
}

/* PortGet_Rom (no config key) for UI checks every frame: an N64 ROM is 8 MiB, so the answer is
 * looked up again at most every 2 s per port. */
static bool PortGet_RomSeen(const PortAsset *a, char *dst, size_t n)
{
    static double at[PG_MAX];
    static bool ok[PG_MAX], seen[PG_MAX];
    static char path[PG_MAX][1024];
    int i = PortGet_Index(a);
    if (i < 0 || i >= PG_MAX) return PortGet_Rom(a, NULL, dst, n);
    double now = GetTime();
    if (!seen[i] || now - at[i] > 2.0 || now < at[i]) {
        ok[i] = PortGet_Rom(a, NULL, path[i], sizeof(path[i]));
        if (!ok[i] && a->sourceDir && a->sourceDir[0]) {
            char root[2112];
            snprintf(root, sizeof(root), "%s/%s", GetBaseDirectory(), a->sourceDir);
            ok[i] = PortGet_FindRom(a, root, path[i], sizeof(path[i]));
        }
        at[i] = now;
        seen[i] = true;
    }
    snprintf(dst, n, "%s", ok[i] ? path[i] : "");
    return ok[i];
}

/* Why a build port failed: the tools it is missing (its missing.txt), if that was it. */
static bool PortGet_Missing(const PortAsset *a, char *dst, size_t n)
{
    char rel[512];
    if (!a || !a->build || n == 0) return false;
    snprintf(rel, sizeof(rel), "%s/missing.txt", a->dir);
    FILE *f = fopen(GetDataPath(rel), "r");
    dst[0] = '\0';
    if (!f) return false;
    if (!fgets(dst, (int)n, f)) dst[0] = '\0';
    fclose(f);
    dst[strcspn(dst, "\r\n")] = '\0';
    return dst[0] != '\0';
}

/* At startup, before any cover is loaded: apply each system's saved order. */
#include "catpick.h"
#include "version_ui.h"

static const char *ScrapeMenu_CatalogTitle(const GameEntry *g)
{
    int s = currentSystem, i;
    if (scrapeId[0]) {
        for (i = 0; i < SYSTEM_COUNT; i++)
            if (systems[i].platform && systems[i].platform->id
                && strcmp(systems[i].platform->id, scrapeId) == 0) {
                s = i;
                break;
            }
    }
    return Version_CatalogTitle(s, g);
}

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
    char dir[2048], path[2112];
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
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    MakeDirectory(dir);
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

/* ---- X Details panel ---- */
static int detailsRow = 0;   /* 0 = version (when shown), 1 = install */

static void Details_Open(void) {
    detailsOpen = true;
    detailsRow = 0;
    Repo_RefreshLocal();
    InfoBar_Request(INFO_BAR_NONE);
}

static void Details_Close(void) {
    detailsOpen = false;
    InfoBar_Request(INFO_BAR_MOSAIC);
}

static bool SortY_IsDown(void) {
    return IsKeyDown(KEY_Y)
        || padCDownHeld
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonDown(nsoNavPad, NSO_BTN_Y));
}

static bool SortY_IsPressed(void) {
    return IsKeyPressed(KEY_Y)
        || padCDown
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y));
}

static void Grid_BeginMove(void) {
    gridLifted = true;
    gridLiftMoved = false;
    gridLiftFrom = GameIdx;
}

/* Keyboard Y, gamepad Y, and C-Down on the games grid: hold SORT_HOLD_SEC
 * to open the sort panel; a shorter tap starts Move.
 * The info menu's Y (favorite) is handled separately while Details is open. */
static void SortY_Update(bool canHold, bool canMove) {
    if (sortYConsumed) {
        if (!SortY_IsDown()) sortYConsumed = false;
        sortYHeld = false;
        return;
    }
    if (SortY_IsDown()) {
        if (!sortYHeld) {
            if (canHold && SortY_IsPressed()) {
                sortYHeld = true;
                sortYT0 = GetTime();
            }
            return;
        }
        if (!canHold) {
            sortYHeld = false;
            sortYConsumed = true;
            return;
        }
        if (GetTime() - sortYT0 >= (double)SORT_HOLD_SEC) {
            sortYHeld = false;
            sortYConsumed = true;
            SortPanel_Open();
        }
        return;
    }
    if (sortYHeld) {
        sortYHeld = false;
        if (canMove) Grid_BeginMove();
    }
}

static void Details_Update(float dt) {
    float target = detailsOpen ? 1.0f : 0.0f;
    float step = dt * 1000.0f / DETAILS_FADE_DELTA_MS
               * (detailsOpen ? DETAILS_FADE_IN_STEP : DETAILS_FADE_OUT_STEP);
    if (detailsT < target) detailsT = fminf(detailsT + step, target);
    else if (detailsT > target) detailsT = fmaxf(detailsT - step, target);
}

static int Details_Repo(const GameEntry *g) { return Game_Repo(g); }

static void Details_HandleInput(bool gpConfirm, bool gpBack,
                                bool gpLeft, bool gpRight, bool gpUp, bool gpDown) {
    bool gp = IsGamepadAvailable(nsoNavPad);
    if (!detailsOpen) return;   /* sliding out */
    if (IsKeyPressed(KEY_B) || gpBack) {
        Details_Close();
        return;
    }
    if (GameIdx >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[GameIdx];
    bool confirm = IsKeyPressed(KEY_A) || gpConfirm;
    int repo = Details_Repo(g);
    bool hasVer = Version_CountAt(currentSystem, g->title) > 1;
    bool hasInst = Repo_Offer(repo);
    if (hasVer && hasInst) {
        if (IsKeyPressed(KEY_UP) || gpUp) detailsRow = 0;
        if (IsKeyPressed(KEY_DOWN) || gpDown) detailsRow = 1;
    } else if (hasVer) detailsRow = 0;
    else detailsRow = 1;
    if (hasVer && detailsRow == 0) {
        int dir = 0;
        if (IsKeyPressed(KEY_RIGHT) || gpRight) dir = 1;
        if (IsKeyPressed(KEY_LEFT) || gpLeft) dir = -1;
        if (dir && Version_Cycle(currentSystem, GameIdx, dir)) {
            Sfx_Play(SFX_CLICK);
            /* "PC port" chosen: NSO gets it ready in the background */
            const GameEntry *now = &ActiveGames()[GameIdx];
            const PortAsset *pa = PortGet_ForModule(now->dir, now->binary);
            if (pa && !PortGet_Ready(pa)) PortGet_Start(pa);
        }
    }
    if (hasInst && detailsRow == 1) {   /* Install is the highlighted row while offered */
        if (confirm) Repo_Enqueue(repo, true);
    }
    if (IsKeyPressed(KEY_Y) || padCDown || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y))) {
        Sfx_Play(SFX_CLICK);
        Fav_ToggleCurrent();
        if (favOn[currentSystem]) {
            SortPanel_Apply(currentSystem, sortMode[currentSystem], true);
            CoverLoader_Start();
            if (GameIdx >= ActiveGameCount()) Details_Close();
        }
    }
    /* Info menu only: keyboard X and gamepad X hide/unhide. Grid tap/hold X is unchanged.
     * The cover flips out on the grid after Details fades, then the remaining
     * tiles close the gap. No sound. The title is saved now; the list is rebuilt
     * when the cover vanishes so the flip can still draw it. */
    if (IsKeyPressed(KEY_X) || padCUp || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X))) {
        int keep = GameIdx;
        const char *title = g->title;
        Hidden_ToggleCurrent();
        bool hidden = Hidden_IsTitle(currentSystem, title);
        bool leaves = showHidden[currentSystem] ? !hidden : hidden;
        if (leaves) {
            Details_Close();
            HideFlip_Begin(keep);
        }
    }
}

/* Draw `text` at most maxW wide (shrinks down to 60% of size). */
static float Details_Text(Font font, const char *text, Vector2 pos, float size, float maxW, Color c) {
    float s = size;
    while (s > size * 0.6f && MeasureTextEx(font, text, s, 2.0f).x > maxW) s -= 1.0f;
    DrawTextEx(font, text, pos, s, 2.0f, c);
    return s;
}

/* Video-style gradient glow around the highlighted row: pink top, cyan right,
 * blue corners; traced along the rounded outline so it follows the corners. */
static void Details_GlowRect(Rectangle r, float rad, float th, float alpha) {
    const Color cTL = { 110, 150, 245, 255 }, cTR = { 245, 185, 232, 255 };
    const Color cBR = { 90, 125, 245, 255 },  cBL = { 190, 235, 250, 255 };
    const int steps = 10;
    Vector2 ctr[4] = { { r.x + r.width - rad, r.y + rad }, { r.x + r.width - rad, r.y + r.height - rad },
                       { r.x + rad, r.y + r.height - rad }, { r.x + rad, r.y + rad } };
    Vector2 prev = { 0 };
    for (int k = 0; k <= 4 * (steps + 1); k++) {
        int q = (k / (steps + 1)) % 4, j = k % (steps + 1);
        float a = (-90.0f + 90.0f * (float)q + 90.0f * (float)j / (float)steps) * DEG2RAD;
        Vector2 p = { ctr[q].x + rad * cosf(a), ctr[q].y + rad * sinf(a) };
        float u = (p.x - r.x) / r.width, v = (p.y - r.y) / r.height;
        Color col = ColorLerp(ColorLerp(cTL, cTR, u), ColorLerp(cBL, cBR, u), v);
        col = Fade(col, alpha);
        if (k > 0) DrawLineEx(prev, p, th, col);
        DrawCircleV(p, th * 0.5f, col);
        prev = p;
    }
}

/* The card frame shared by Details and Status: dimmed grid, one rounded panel
 * (lighter left column). Returns the card, its left column width and radius. */
static void Details_DrawFrameH(float a, Rectangle *cardOut, float *lwOut, float *radOut, float height) {
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    const Color colL = { 240, 245, 244, 255 }, colR = { 229, 235, 237, 255 };

    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.40f * a));

    /* Integer bounds; the same rounded panel is drawn twice, each clipped to
     * its own column, so every pixel is blended exactly once (no seam, no
     * shade change mid-fade, corners intact). */
    Rectangle card = { roundf(sw * 0.042f), roundf(sh * 0.047f), roundf(sw * 0.916f), height };
    float rad = sh * 0.012f, lw = roundf(sw * 0.259f);
    float rnd = 2.0f * rad / fminf(card.width, card.height);
    int cx0 = (int)card.x, cy0 = (int)card.y, split = cx0 + (int)lw;
    int cx1 = cx0 + (int)card.width, ch = (int)card.height;
    BeginScissorMode(cx0, cy0, split - cx0, ch);
    DrawRectangleRounded(card, rnd, 12, Fade(colL, a));
    EndScissorMode();
    BeginScissorMode(split, cy0, cx1 - split, ch);
    DrawRectangleRounded(card, rnd, 12, Fade(colR, a));
    EndScissorMode();
    *cardOut = card;
    *lwOut = lw;
    *radOut = rad;
}

static void Details_DrawFrame(float a, Rectangle *cardOut, float *lwOut, float *radOut) {
    Details_DrawFrameH(a, cardOut, lwOut, radOut, roundf((float)GetScreenHeight() * 0.905f));
}

/* Details card as in the video: frosted, dimmed grid behind; one light card
 * (one rounded panel; lighter cover column left, text column right). */
static void Details_Draw(Font font) {
    if (detailsT <= 0.0f || GameIdx >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[GameIdx];
    float a = detailsT;   /* linear opacity; the card never moves or resizes */
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    const Color ink = { 44, 49, 50, 255 }, meta = { 92, 97, 98, 255 };
    Rectangle card;
    float lw, rad;
    Details_DrawFrame(a, &card, &lw, &rad);

    Texture2D tex = gameBoxarts[GameIdx];
    float cvW, cvH;
    FitAspectInCell(sw * 0.208f, sh * 0.30f, GridItemAspect(GameIdx), &cvW, &cvH);
    Rectangle cr = { card.x + (lw - cvW) * 0.5f, sh * 0.139f, cvW, cvH };
    if (tex.id) {
        DrawTexturePro(tex, (Rectangle){ 0, 0, (float)tex.width, (float)tex.height }, cr,
                       (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    } else {
        DrawRectangleRec(cr, Fade(DARKGRAY, a));
        DrawMissingCover(tex, cr, Fade(WHITE, a), g);
    }

    float tx = sw * 0.334f, tw = card.x + card.width - sw * 0.05f - tx;
    float titleSize = sh * 0.040f, heartSize = sh * 0.048f, iconGap = sw * 0.012f;
    const Color heartCol = { 230, 36, 40, 255 };
    int heartCp = Fav_IsTitle(currentSystem, g->title) ? FAV_HEART : FAV_HEART_O;
    bool blocked = Hidden_IsTitle(currentSystem, g->title);
    float heartW = favNerdLoaded ? Hint_GlyphAdvance(favNerdFont, heartCp, heartSize) : 0.0f;
    float blockW = hideNerdLoaded ? Hint_GlyphAdvance(favNerdFont, HIDE_BLOCK, heartSize) : 0.0f;
    float iconsW = 0.0f;
    if (favNerdLoaded) iconsW += heartW;
    if (hideNerdLoaded) iconsW += (iconsW > 0.0f ? iconGap : 0.0f) + blockW;
    float titleMax = tw - (iconsW > 0.0f ? iconsW + iconGap : 0.0f);
    titleSize = Details_Text(font, g->title ? g->title : "", (Vector2){ tx, sh * 0.140f },
                             titleSize, titleMax, Fade(ink, a));
    float hy = sh * 0.140f;
    if (favNerdLoaded) {
        float hh = Hint_GlyphHeight(favNerdFont, heartCp, heartSize);
        hy = sh * 0.140f + (titleSize - hh) * 0.5f;
    } else if (hideNerdLoaded) {
        float hh = Hint_GlyphHeight(favNerdFont, HIDE_BLOCK, heartSize);
        hy = sh * 0.140f + (titleSize - hh) * 0.5f;
    }
    if (favNerdLoaded) {
        float hx = tx + tw - iconsW;
        DrawTextCodepoint(favNerdFont, heartCp, (Vector2){ hx, hy },
                          heartSize, Fade(heartCol, a));
    }
    if (hideNerdLoaded) {
        float bx = tx + tw - blockW;
        Color blockCol = blocked ? heartCol : (Color){ 150, 150, 150, 255 };
        DrawTextCodepoint(favNerdFont, HIDE_BLOCK, (Vector2){ bx, hy },
                          heartSize, Fade(blockCol, blocked ? a : a * 0.55f));
    }

    int repo = Details_Repo(g);
    char source[2304], status[192] = "";
    if (repo >= 0) {
        const char *u = nso_repos[repo].url;
        if (strncmp(u, "https://", 8) == 0) u += 8;
        snprintf(source, sizeof(source), "%s", u);
        Msg_Format(&repoMsg[repo], status, sizeof(status));
        if (repo == repoRunning) strncat(status, "...", sizeof(status) - strlen(status) - 1);
    } else {
        snprintf(source, sizeof(source), "%s", g->dir ? g->dir : "-");
    }
    if (!g->dir || !g->binary) snprintf(status, sizeof(status), "%s", T(S_DET_UNAVAILABLE));
    else if (!status[0]) snprintf(status, sizeof(status), "%s",
                                  T(GameBinaryPresent(g) ? S_DET_INSTALLED : S_DET_NOT_INSTALLED));

    /* Video's two grey meta lines: "Label: value   Label: value". */
    float ms = sh * 0.026f;
    Details_Text(font, TextFormat("%s: %s      %s: %s", T(S_DET_SYSTEM), ActiveSystem()->platform->name,
                                  T(S_DET_STATUS), status),
                 (Vector2){ tx, sh * 0.220f - ms * 0.5f }, ms, tw, Fade(meta, a));
    Details_Text(font, TextFormat("%s: %s", T(S_DET_SOURCE), source),
                 (Vector2){ tx, sh * 0.253f - ms * 0.5f }, ms, tw, Fade(meta, a));

    /* Version selector (left/right) when a group has more than one release. */
    int verN = 1, verI = 0;
    char verLab[VERSION_NAME];
    verLab[0] = '\0';
    Version_LabelAt(currentSystem, g->title, verLab, sizeof(verLab), &verI, &verN);
    float rowY = sh * 0.32f, rowH = sh * 0.085f, rowGap = sh * 0.018f;
    if (verN > 1) {
        float rs = sh * 0.033f, rh = rowH, ry = rowY;
        float rx = tx - sw * 0.012f, rw = sw * 0.56f;
        Rectangle rr = { rx, ry, rw, rh };
        bool focus = detailsRow == 0 || !Repo_Offer(repo);
        DrawRectangleRounded(rr, 2.0f * rad / rh, 12, Fade((Color){ 250, 252, 252, 255 }, a));
        if (focus) Details_GlowRect(rr, rad, fmaxf(2.0f, sh * 0.0045f), a);
        char line[256];
        char playAs[VERSION_NAME];
        if (Version_PlayAs(currentSystem, g->title, playAs, sizeof(playAs)))   /* a PC port and its ROM(s) */
            snprintf(line, sizeof(line), "%s:  ‹  %s  ›", T(S_DET_PLAYAS), playAs);
        else
            snprintf(line, sizeof(line), "%s:  ‹  %s  ›", T(S_DET_VERSION), verLab[0] ? verLab : "");
        Details_Text(font, line, (Vector2){ tx, ry + (rh - rs) * 0.5f }, rs, rw - sw * 0.03f,
                     Fade(ink, a));
        rowY = ry + rh + rowGap;
    }

    /* Install is highlighted while offered (and focused when both rows exist). */
    if (Repo_Offer(repo)) {
        float rs = sh * 0.033f, rh = rowH, ry = rowY;
        float rx = tx - sw * 0.012f, rw = sw * 0.56f;
        Rectangle rr = { rx, ry, rw, rh };
        bool focus = detailsRow == 1 || verN <= 1;
        DrawRectangleRounded(rr, 2.0f * rad / rh, 12, Fade((Color){ 250, 252, 252, 255 }, a));
        if (focus) Details_GlowRect(rr, rad, fmaxf(2.0f, sh * 0.0045f), a);
        Details_Text(font, T(S_DET_INSTALL), (Vector2){ tx, ry + (rh - rs) * 0.5f }, rs, rw - sw * 0.03f,
                     Fade(ink, a));
    }

    DrawInfoBarEx(font, T(showHidden[currentSystem] ? S_DET_INFO_HIDDEN : S_DET_INFO), a, 0.0f);
}


/* Preview the focused box-art candidate (a short curl into assets/cache). */
static Texture2D scrapeChoicePrev;
static int scrapeChoicePrevAt = -1;
static char scrapeChoicePrevPart[4200];
static NsoProc scrapeChoicePrevProc;
static int scrapeChoicePrevBusy;

static void ScrapeMenu_ChoicePrevUnload(void)
{
    if (scrapeChoicePrev.id != 0) UnloadTexture(scrapeChoicePrev);
    scrapeChoicePrev = (Texture2D){ 0 };
}

static void ScrapeMenu_ChoicePrevStop(void)
{
    if (scrapeChoicePrevBusy && NsoProcOk(scrapeChoicePrevProc))
        NsoSpawnKill(scrapeChoicePrevProc);
    scrapeChoicePrevProc = NsoProcNone();
    scrapeChoicePrevBusy = 0;
    if (scrapeChoicePrevPart[0]) {
        FileRemove(scrapeChoicePrevPart);
        scrapeChoicePrevPart[0] = '\0';
    }
    ScrapeMenu_ChoicePrevUnload();
    scrapeChoicePrevAt = -1;
}

static void ScrapeMenu_ChoicePrevPoll(void)
{
    const char *file, *playlist;
    char url[2048], cache[2400];
    int code = 0;
    if (!(scrapeBusy && scrapePhase == SCRAPE_CHOOSE)) {
        if (scrapeChoicePrevBusy || scrapeChoicePrev.id || scrapeChoicePrevAt >= 0)
            ScrapeMenu_ChoicePrevStop();
        return;
    }
    if (scrapeChoicePrevBusy && NsoSpawnExited(&scrapeChoicePrevProc, &code)) {
        scrapeChoicePrevBusy = 0;
        scrapeChoicePrevProc = NsoProcNone();
        if (code == 0 && scrapeChoicePrevPart[0] && Scrape_LooksLikeImage(scrapeChoicePrevPart)) {
            Image img = LoadBoxartImage(scrapeChoicePrevPart);
            ScrapeMenu_ChoicePrevUnload();
            if (img.data) {
                scrapeChoicePrev = LoadTextureFromImage(img);
                UnloadImage(img);
            }
        }
        if (scrapeChoicePrevPart[0]) FileRemove(scrapeChoicePrevPart);
        scrapeChoicePrevPart[0] = '\0';
    }
    /* One attempt per focused candidate: a failed download or decode leaves
     * the pane empty instead of respawning curl every frame. */
    if (scrapeChoicePrevAt == scrapeChoiceCur)
        return;
    if (scrapeChoicePrevBusy) {
        NsoSpawnKill(scrapeChoicePrevProc);
        scrapeChoicePrevProc = NsoProcNone();
        scrapeChoicePrevBusy = 0;
        if (scrapeChoicePrevPart[0]) FileRemove(scrapeChoicePrevPart);
        scrapeChoicePrevPart[0] = '\0';
    }
    ScrapeMenu_ChoicePrevUnload();
    scrapeChoicePrevAt = scrapeChoiceCur;
    file = (scrapeChoiceCur >= 0 && scrapeChoiceCur < scrapeChoiceN)
        ? scrapeChoices[scrapeChoiceCur] : NULL;
    playlist = Scrape_Playlist(scrapeId[0] ? scrapeId : ActiveSystem()->platform->id);
    if (!file || !file[0] || !playlist
        || Scrape_ImageUrl(url, sizeof(url), playlist, file) != 0)
        return;
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(GetDataPath("assets"));
    MakeDirectory(cache);
    {
        /* Unique per download, so a killed or slow curl can never write into
         * the file the next one (or the decoder) is using. */
        static unsigned prevSeq = 0;
        snprintf(scrapeChoicePrevPart, sizeof(scrapeChoicePrevPart),
                 "%s/scrape-choice-preview-%ld-%u.part", cache, (long)getpid(), ++prevSeq);
    }
    {
        char *argv[13];
        argv[0] = "curl";
        argv[1] = "-fsSL";
        argv[2] = "--max-time";
        argv[3] = "30";
        argv[4] = "--retry";
        argv[5] = "1";
        argv[6] = "--retry-delay";
        argv[7] = "1";
        argv[8] = "--create-dirs";
        argv[9] = "-o";
        argv[10] = scrapeChoicePrevPart;
        argv[11] = url;
        argv[12] = NULL;
        scrapeChoicePrevProc = NsoSpawnArgv(NULL, argv);
        if (!NsoProcOk(scrapeChoicePrevProc)) {
            scrapeChoicePrevPart[0] = '\0';
            return;
        }
        scrapeChoicePrevBusy = 1;
    }
}

static Texture2D ScrapeMenu_ChoicePreview(void)
{
    ScrapeMenu_ChoicePrevPoll();
    return scrapeChoicePrev;
}

#include "statuspanel.h"

static bool GameHasExternalMenu(const GameEntry *game)
{
#ifndef _WIN32
    /* Module games already use embed.h directly; every child game can use the
     * generic X11 bridge unless it has its own external-menu implementation. */
    return game && (game->externalMenu || !game->embeddedModule);
#else
    (void)game;
    return false;
#endif
}

static bool GameUsesMenuLauncher(const GameEntry *game)
{
#ifndef _WIN32
    return game && !game->externalMenu && !game->embeddedModule;
#else
    (void)game;
    return false;
#endif
}

static bool GameMenuDirectory(char *out, size_t cap, const GameEntry *game)
{
    char relative[256];
    int n;
    if (!game || !out || cap == 0) return false;
    if (game->stateDir && game->stateDir[0]) {
        snprintf(relative, sizeof(relative), "%s", game->stateDir);
    } else {
        const char *system = ActiveSystem() && ActiveSystem()->platform
            ? ActiveSystem()->platform->id : "games";
        snprintf(relative, sizeof(relative), "saves/menu/%s/%d", system, launchingGameIdx);
    }
    n = snprintf(out, cap, "%s", GetDataPath(relative));
    return n > 0 && (size_t)n < cap;
}

static void EnsureDirectoryTree(const char *path)
{
    char current[1200];
    size_t len = strlen(path);
    if (!len || len >= sizeof(current)) return;
    memcpy(current, path, len + 1);
    for (char *p = current + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (!DirectoryExists(current)) MakeDirectory(current);
            *p = '/';
        }
    }
    if (!DirectoryExists(current)) MakeDirectory(current);
}

/* CRT Geometry fine settings (crtparams.h): a game that runs with the CRT Geometry toggle on gets a session
 * with its own steps (config/crtgeom/<system>/<title slug>.cfg) over the system defaults
 * (config/crtgeom/<system>/_default.cfg). runPath: Mednafen's params file, NULL for in-process games. */
static void CrtSessionEnd(void) {
    float stock[CRTP_COUNT];
    for (int i = 0; i < CRTP_COUNT; i++) stock[i] = crtParamInfo[i].def;
    CrtSession_End();
    CrtGeom_SetParams(stock, false);
    CrtGeom_SetVirtualHeight(0.0f);
}

/* rawFrames: the hosted port draws the frame NSO captures unfiltered, so NSO applies the look to its frozen frame */
static void CrtSessionBegin(const GameEntry *game, const char *runPath, bool rawFrames) {
    char slug[128], gamePath[2048], defPath[2048];
    const char *sys = systems[currentSystem].platform->id;
    size_t n = 0;
    for (const char *t = game->title; *t && n + 1 < sizeof(slug); t++) {
        unsigned char c = (unsigned char)*t;
        if (isalnum(c)) slug[n++] = (char)tolower(c);
        else if (n && slug[n - 1] != '-') slug[n++] = '-';
    }
    while (n && slug[n - 1] == '-') n--;
    slug[n] = '\0';
    snprintf(gamePath, sizeof(gamePath), "%s", GetDataPath(TextFormat("config/crtgeom/%s/%s.cfg", sys, n ? slug : "game")));
    snprintf(defPath, sizeof(defPath), "%s", GetDataPath(TextFormat("config/crtgeom/%s/_default.cfg", sys)));
    CrtSession_Begin(gamePath, defPath, runPath);
    crtSession.rawFrames = rawFrames;
    CrtGeom_SetParams(crtSession.val, crtSession.angleSet);
    CrtGeom_SetVirtualHeight(rawFrames ? 480.0f : 0.0f);
}

/* Is the port's binary built with tools/soh-nsocrt.patch? It carries a marker string. */
static bool CrtHookBuilt(const char *binary) {
    static const char marker[] = "nso-crtgeom-hook-v1";
    const size_t mlen = sizeof(marker) - 1;
    FILE *f = fopen(binary, "rb");
    if (!f) return false;
    static unsigned char buf[1 << 16];
    size_t keep = 0;
    bool found = false;
    for (;;) {
        size_t n = fread(buf + keep, 1, sizeof(buf) - keep, f);
        if (n == 0) break;
        size_t total = keep + n;
        for (size_t i = 0; i + mlen <= total && !found; i++) {
            const unsigned char *at = memchr(buf + i, marker[0], total - mlen - i + 1);
            if (!at) break;
            i = (size_t)(at - buf);
            found = memcmp(at, marker, mlen) == 0;
        }
        if (found) break;
        keep = total >= mlen ? mlen - 1 : total;
        memmove(buf, buf + total - keep, keep);
    }
    fclose(f);
    return found;
}

/* GameEntry.env: set each NAME=VALUE for the next spawn ('@' = NSO-relative
 * path), then put NSO's own values back once the child has its copy. */
#define GAME_ENV_MAX 8
static char gameEnvSpec[512];
static char *gameEnvWords[GAME_ENV_MAX];
static char *gameEnvSaved[GAME_ENV_MAX];
static int gameEnvCount = 0;

/* The env word N64PAD_SDL (a game's env): with a pad the player typed N64 and taught C buttons
 * connected, an SDL port gets HIDAPI off (all of it: SDL's own drivers would read the pad their
 * way) and NSO's mapping of that pad instead (ctrl.h Ctrl_SdlN64Mapping). */
static const char *const n64SdlVars[5] = { "SDL_JOYSTICK_HIDAPI", "SDL_JOYSTICK_HIDAPI_SWITCH", "SDL_JOYSTICK_HIDAPI_JOY_CONS", "SDL_GAMECONTROLLERCONFIG", "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS" };
static char *n64SdlSaved[5];
static bool n64SdlSet = false;

static void N64SdlEnvSet(void)
{
    static char config[4096];
    char merged[5120];
    const char *old;
    n64SdlSet = false;
    if (Ctl_SdlN64Config(config, sizeof(config)) <= 0) return;
    for (int i = 0; i < 5; i++) {
        old = getenv(n64SdlVars[i]);
        n64SdlSaved[i] = old ? strdup(old) : NULL;
    }
    old = n64SdlSaved[3];
    snprintf(merged, sizeof(merged), "%s%s%s", old ? old : "", old && old[0] ? "\n" : "", config);
    NsoSetEnv(n64SdlVars[0], "0");
    NsoSetEnv(n64SdlVars[1], "0");
    NsoSetEnv(n64SdlVars[2], "0");
    NsoSetEnv(n64SdlVars[3], merged);
    NsoSetEnv(n64SdlVars[4], "1");
    n64SdlSet = true;
}

static void N64SdlEnvRestore(void)
{
    if (!n64SdlSet) return;
    for (int i = 0; i < 5; i++) {
        NsoSetEnv(n64SdlVars[i], n64SdlSaved[i]);
        free(n64SdlSaved[i]);
        n64SdlSaved[i] = NULL;
    }
    n64SdlSet = false;
}

static void GameEnvSet(const GameEntry *game)
{
    gameEnvCount = 0;
    if (!game->env || !game->env[0]) return;
    if (strstr(game->env, "N64PAD_SDL")) N64SdlEnvSet();
    snprintf(gameEnvSpec, sizeof(gameEnvSpec), "%s", game->env);
    gameEnvCount = NsoSplitWords(gameEnvSpec, gameEnvWords, GAME_ENV_MAX);
    for (int i = 0; i < gameEnvCount; i++) {
        char *eq = strchr(gameEnvWords[i], '=');
        const char *old;
        if (!eq) { gameEnvSaved[i] = NULL; continue; }
        *eq = '\0';
        old = getenv(gameEnvWords[i]);
        gameEnvSaved[i] = old ? strdup(old) : NULL;
        if (eq[1] == '@') {
            char path[1200];
            snprintf(path, sizeof(path), "%s", GetDataPath(eq + 2));
            if (!DirectoryExists(path)) MakeDirectory(path);
            NsoSetEnv(gameEnvWords[i], path);
        } else {
            NsoSetEnv(gameEnvWords[i], eq + 1);
        }
    }
}

static void GameEnvRestore(void)
{
    N64SdlEnvRestore();
    for (int i = 0; i < gameEnvCount; i++) {
        NsoSetEnv(gameEnvWords[i], gameEnvSaved[i]);
        free(gameEnvSaved[i]);
        gameEnvSaved[i] = NULL;
    }
    gameEnvCount = 0;
}

/* Ports that read their controls from a file beside their executable get the custom controller
 * mapping (padmap.h) written into it before they start; the rest of the file is the port's own.
 *  - the NESRecomp ports (the -recomp folders of repos/nes): config.ini, player 1's
 *    [Keyboard.Player1] and [Gamepad.Player1] sections (SDL names);
 *  - the snesrecomp ports (the -recomp folders of repos/snes): keybinds.ini [player1], keyboard
 *    only (these ports have no pad mapping of their own);
 *  - zelda3 and sm: zelda3.ini / sm.ini, the Controls lines of [KeyMap] and [GamepadMap].
 * OpenMadoola and OpenDana keep their bindings in their own formats and are not touched. */
static void PadPort_Apply(const GameEntry *game, const char *gameDir) {
    static char oldText[65536], newText[70000];
    char path[2400], binDir[512], base[64], iniName[96];
    const char *slash, *name = NULL;
    int mode = 0;   /* 1 NES config.ini, 2 snesrecomp keybinds.ini, 3 zelda3 / sm ini */
    size_t n = 0;
    if (game->mednafen || game->embeddedModule || !game->dir || !game->binary) return;
    slash = strrchr(game->binary, '/');
    snprintf(base, sizeof(base), "%s", slash ? slash + 1 : game->binary);
    if (nesPad.custom && strstr(game->dir, "repos/nes/") && strstr(game->dir, "-recomp")) { mode = 1; name = "config.ini"; }
    else if (snesPad.custom && strstr(game->dir, "repos/snes/") && strstr(game->dir, "-recomp")) { mode = 2; name = "keybinds.ini"; }
    else if (snesPad.custom && strstr(game->dir, "repos/snes/") && (!strcmp(base, "zelda3") || !strcmp(base, "sm"))) {
        snprintf(iniName, sizeof(iniName), "%s.ini", base);
        mode = 3;
        name = iniName;
    }
    if (!mode) return;
    snprintf(binDir, sizeof(binDir), "%.*s", slash ? (int)(slash - game->binary) : 0, game->binary);
    snprintf(path, sizeof(path), "%s/%s%s%s", gameDir, binDir, binDir[0] ? "/" : "", name);
    {
        char dir[2400];
        snprintf(dir, sizeof(dir), "%s/%s", gameDir, binDir);
        if (!DirectoryExists(dir)) return;
    }
    FILE *f = fopen(path, "r");
    if (f) { n = fread(oldText, 1, sizeof(oldText) - 1, f); fclose(f); }
    oldText[n] = '\0';
    if (mode == 3 && !f) return;   /* the port's own ini ships with it: never make a bare one */
    if (!(mode == 1 ? PadMap_IniMerge(oldText, &nesPad, newText, sizeof(newText))
          : mode == 2 ? PadMap_SnesKeybinds(oldText, &snesPad, newText, sizeof(newText))
                      : PadMap_ZeldaMerge(oldText, &snesPad, newText, sizeof(newText)))) return;
    if (f && strcmp(oldText, newText) == 0) return;
    f = fopen(path, "w");
    if (!f) { fprintf(stderr, "NSO: cannot write %s\n", path); return; }
    if (fputs(newText, f) < 0 || fclose(f) != 0) fprintf(stderr, "NSO: cannot write %s\n", path);
}

NsoProc LaunchGame(const GameEntry *game) {
    if (game && game->mednafen && game->mednafen[0])
        NsoMednafenRecheck();
    if (!GameIsLaunchable(game)) {
        fprintf(stderr, "LaunchGame: game is display-only or invalid\n");
        return NsoProcNone();
    }
    if (game->mednafen && game->mednafen[0] && !NsoBundledMednafen()) {
        fprintf(stderr, "LaunchGame: bundled Mednafen is missing\n");
        return NsoProcNone();
    }

    /* Games with save states get NSO_STATE_DIR (where to write states) and,
     * when resuming, NSO_STATE_LOAD (state to load at start). */
    bool withStates = game->stateDir && game->stateDir[0] != '\0';
    bool withMenu = GameHasExternalMenu(game);
    char menuDir[1200] = { 0 };
    if (withMenu && GameMenuDirectory(menuDir, sizeof(menuDir), game)) {
        EnsureDirectoryTree(menuDir);
#if !defined(_WIN32)
        char windowPath[1240], actionPath[1240];
        snprintf(windowPath, sizeof(windowPath), "%s/nso-menu-window", menuDir);
        snprintf(actionPath, sizeof(actionPath), "%s/nso-menu-action", menuDir);
        remove(windowPath);
        remove(actionPath);
#endif
        NsoSetEnv("NSO_MENU_DIR", menuDir);
    }
    if (withStates) {
        char stateDir[1100];
        snprintf(stateDir, sizeof(stateDir), "%s", GetDataPath(game->stateDir));
        if (!DirectoryExists(stateDir) && MakeDirectory(stateDir) != 0) {
            fprintf(stderr, "LaunchGame: cannot create %s\n", stateDir);
        }
        NsoSetEnv("NSO_STATE_DIR", stateDir);
        NsoSetEnv("NSO_STATE_LOAD", stateLoadPath[0] ? stateLoadPath : NULL);
    }
#if !defined(_WIN32)
    if (withMenu) {
        char parentPid[32];
        snprintf(parentPid, sizeof(parentPid), "%ld", (long)getpid());
        NsoSetEnv("NSO_MENU_PARENT_PID", parentPid);
        void *nativeWindow = GetWindowHandle();
        if (nativeWindow) {
            char parentWindow[32];
            snprintf(parentWindow, sizeof(parentWindow), "%lu", *(unsigned long *)nativeWindow);
            NsoSetEnv("NSO_PARENT_WINDOW_ID", parentWindow);
        }
    }
#endif
    stateLoadPath[0] = '\0';

    /* Copy out of GetDataPath's static buffer before any further use. */
    char gameDir[2048];
    snprintf(gameDir, sizeof(gameDir), "%s", GetDataPath(game->dir));
    if (game->romImport) {
        NsoPrepareRomImport(gameDir, game->binary, game->romImport);
    }
    PadPort_Apply(game, gameDir);
    if (game->appDir) {
        char appDir[1200];
        snprintf(appDir, sizeof(appDir), "%s", GetDataPath(game->appDir));
        if (!DirectoryExists(appDir)) MakeDirectory(appDir);
        NsoSetEnv("APP_FOLDER_PATH", appDir);
    }
    CrtSessionEnd();   /* only a Mednafen game or a hooked port below can have one */
    NsoSetEnv("NSO_CRTGEOM_SHADER", NULL);
    NsoSetEnv("NSO_CRTGEOM_PARAMS", NULL);
    NsoSetEnv("NSO_CRTGEOM_SCAN", NULL);
    NsoSetEnv("NSO_CRTGEOM_PLAIN", NULL);
    char mednafenHome[1200] = { 0 }, mednafenStates[1240];
    static char mednafenArgs[16384], padArgs[12288];   /* up to 4 players' maps */
    char mednafenRom[1200];
    char *mednafenArgv[256];
    char *padWords[8 * PAD_MAX_BTN + 16];
    int padCount = 0;
    int mednafenArgc = 0;
    if (game->mednafen && game->rom) {   /* the ROM (a patched copy for a patch version) */
        char romRel[1200];
        const char *use = game->rom;
        if (Rom_ResolveRel(game->rom, romRel, sizeof(romRel))) use = romRel;
        use = Version_LaunchRom(currentSystem, game, use, romRel, sizeof(romRel));
        snprintf(mednafenRom, sizeof(mednafenRom), "%s", GetDataPath(use));
    }
    if (game->mednafen && game->rom) {
        /* Mednafen keeps its config and saves under saves/<module>/mednafen. */
        snprintf(mednafenHome, sizeof(mednafenHome), "%s", GetDataPath(TextFormat("saves/%s/mednafen", game->mednafen)));
        snprintf(mednafenStates, sizeof(mednafenStates), "%s/mcs", mednafenHome);
        EnsureDirectoryTree(mednafenStates);
        /* "Show controls in game": the caption bar is drawn over the game (rewind.h): at its start and
         * while rewinding. The window is always full size. */
        bool showBar = sysSettings[currentSystem].showControls;
        /* NES / SNES: the controller mapping of Settings > Controller (padmap.h), when the player made one */
        if (strcmp(game->mednafen, "nes") == 0 || strcmp(game->mednafen, "snes") == 0) {
            /* Bound to each player's pad connected now (ctl_ui.h). The saved joydev is only the layout
             * the map was recorded in: bus (USB vs Bluetooth) and axis count differ. */
            bool nes = strcmp(game->mednafen, "nes") == 0;
            padCount = Ctl_MednafenWords(nes ? &PADSYS_NES : &PADSYS_SNES, nes ? &nesPad : &snesPad,
                                         padArgs, sizeof(padArgs), padWords, (int)(sizeof(padWords) / sizeof(padWords[0])));
        }
        /* CRT Geometry: Mednafen's own OpenGL path runs shaders/crtgeom.glsl ("nsocrt" shader of the patched
         * Mednafen). Its beam scanlines follow the Scanlines toggle (NSO_CRTGEOM_SCAN). */
        char crtShader[1200];
        bool crt = sysSettings[currentSystem].crtgeom;
        snprintf(crtShader, sizeof(crtShader), "%s", GetDataPath("shaders/crtgeom.glsl"));
        if (crt && !FileExists(crtShader)) crt = false;
        NsoSetEnv("NSO_CRTGEOM_SHADER", crt ? crtShader : NULL);
        /* the fine settings: a file the patched Mednafen re-reads whenever it changes (the End menu's
         * CRT Geometry screen rewrites it while the game is paused) */
        char crtRun[1260];
        snprintf(crtRun, sizeof(crtRun), "%s/nso-crtgeom.params", mednafenHome);
        if (crt) CrtSessionBegin(game, crtRun, false);
        else CrtSessionEnd();
        NsoSetEnv("NSO_CRTGEOM_PARAMS", crt ? crtRun : NULL);
        NsoSetEnv("NSO_CRTGEOM_SCAN", sysSettings[currentSystem].scanlines ? "1" : "0");
        mednafenArgc = NsoMednafenArgvEx(game->mednafen, sysSettings[currentSystem].pixel,
                                         sysSettings[currentSystem].scanlines, crt, mednafenRom,
                                         GetScreenWidth(), GetScreenHeight(), mednafenArgs, sizeof(mednafenArgs), mednafenArgv,
                                         (int)(sizeof(mednafenArgv) / sizeof(mednafenArgv[0])), padWords, padCount);
        if (!mednafenArgc) {
            fprintf(stderr, "LaunchGame: Mednafen command line too long\n");
            return NsoProcNone();
        }
        NsoSetEnv("MEDNAFEN_HOME", mednafenHome);
        NsoSetEnv("NSO_EMU_STATE_DIR", mednafenStates);
        char rewindShm[1260];
        snprintf(rewindShm, sizeof(rewindShm), "%s/nso-rewind.shm", mednafenHome);
#if !defined(_WIN32)
        remove(rewindShm);   /* a new file, so nothing maps the last run's */
        Rewind_Begin(rewindShm, menuDir, sysSettings[currentSystem].pixel,
                     sysSettings[currentSystem].scanlines, crt, showBar);
#endif
        NsoSetEnv("NSO_REWIND_SHM", rewindShm);
    }
    if (game->crtHook && !game->mednafen && sysSettings[currentSystem].crtgeom) {
        /* A port built with tools/soh-nsocrt.patch runs the shader in its own renderer; its frame for the
         * End menu is plain and NSO filters that one (CrtSession.rawFrames). */
        char hookShader[1200], hookBin[2400], hookRun[1260];
        snprintf(hookShader, sizeof(hookShader), "%s", GetDataPath("shaders/crtgeom.glsl"));
        snprintf(hookBin, sizeof(hookBin), "%s/%s", gameDir, game->binary);
        snprintf(hookRun, sizeof(hookRun), "%s/nso-crtgeom.params", menuDir);
        if (menuDir[0] && FileExists(hookShader) && CrtHookBuilt(hookBin)) {
            if (GameUsesMenuLauncher(game)) {
                /* no bridge of its own: NSO's menu launcher asks the game for plain frames before stopping it */
                char plainFlag[1260], plainAck[1270];
                snprintf(plainFlag, sizeof(plainFlag), "%s/nso-crt-plain", menuDir);
                snprintf(plainAck, sizeof(plainAck), "%s.ack", plainFlag);
                remove(plainFlag);
                remove(plainAck);
                NsoSetEnv("NSO_CRTGEOM_PLAIN", plainFlag);
            }
            NsoSetEnv("NSO_CRTGEOM_SHADER", hookShader);
            NsoSetEnv("NSO_CRTGEOM_SCAN", "1");   /* N64: always with its beam lines (no Scanlines toggle) */
            NsoSetEnv("NSO_CRTGEOM_PARAMS", hookRun);
            CrtSessionBegin(game, hookRun, true);
        }
    }
    GameEnvSet(game);
#if !defined(_WIN32)
    /* Rumble off: the game's SDL rumble calls do nothing (src/norumble.c). */
    char *preloadSaved = getenv("LD_PRELOAD") ? strdup(getenv("LD_PRELOAD")) : NULL;
    if (!sysSettings[currentSystem].rumble) {
        char shim[2400], preload[3800];
        snprintf(shim, sizeof(shim), "%s", GetDataPath("nso-norumble.so"));
        if (!FileExists(shim))
            snprintf(shim, sizeof(shim), "%s/nso-norumble.so", NsoExeDir());
        if (FileExists(shim)) {
            snprintf(preload, sizeof(preload), "%s%s%s", shim, preloadSaved ? ":" : "", preloadSaved ? preloadSaved : "");
            NsoSetEnv("LD_PRELOAD", preload);
        }
    }
#endif
    /* argv: [nso --menu-launcher] binary [GameEntry.args...] */
    char argsBuf[512];
    char *argv[320];
    int argc = 0;
    snprintf(argsBuf, sizeof(argsBuf), "%s", game->args ? game->args : "");
    NsoProc proc;
#if !defined(_WIN32)
    char self[4096];
    ssize_t selfLen = 0;
    if (GameUsesMenuLauncher(game)) {
        selfLen = readlink("/proc/self/exe", self, sizeof(self) - 1);
        if (selfLen > 0) {
            self[selfLen] = '\0';
            /* A rebuilt/updated nso replaces the file under a running one: the kernel then
             * reports "<path> (deleted)", which cannot be exec'd, so no external game
             * (every Mednafen NES/SNES game, every port) would open until a restart. The
             * path itself is the new binary. */
            static const char deleted[] = " (deleted)";
            if ((size_t)selfLen > sizeof(deleted) - 1
                && strcmp(self + selfLen - (sizeof(deleted) - 1), deleted) == 0)
                self[selfLen - (sizeof(deleted) - 1)] = '\0';
            argv[argc++] = self;
            argv[argc++] = (char *)"--menu-launcher";
            NsoSetEnv("NSO_START_KEYS", game->startKeys);
        } else {
            perror("readlink /proc/self/exe failed");
        }
    }
#endif
    if (game->mednafen && game->mednafen[0] && NsoBundledMednafen())
        argv[argc++] = (char *)NsoBundledMednafen();
    else
        argv[argc++] = (char *)game->binary;
    argc += NsoSplitWords(argsBuf, argv + argc, (int)(sizeof(argv) / sizeof(argv[0])) - argc - 1);
    for (int i = 0; i < mednafenArgc && argc < (int)(sizeof(argv) / sizeof(argv[0])) - 1; i++)
        argv[argc++] = mednafenArgv[i];
    argv[argc] = NULL;
    {
        char spawnDir[2400];
        snprintf(spawnDir, sizeof(spawnDir), "%s", gameDir);
        if (game->mednafen && game->mednafen[0])
            NsoMednafenDir(spawnDir, sizeof(spawnDir));
        proc = NsoSpawnArgv(spawnDir, argv);
    }
#if !defined(_WIN32)
    if (selfLen > 0) NsoSetEnv("NSO_START_KEYS", NULL);
#endif
    GameEnvRestore();
#if !defined(_WIN32)
    NsoSetEnv("LD_PRELOAD", preloadSaved);
    free(preloadSaved);
#endif

    if (game->appDir) NsoSetEnv("APP_FOLDER_PATH", NULL);
    if (mednafenHome[0]) {
        NsoSetEnv("MEDNAFEN_HOME", NULL);
        NsoSetEnv("NSO_EMU_STATE_DIR", NULL);
        NsoSetEnv("NSO_REWIND_SHM", NULL);
    }
    if (withStates) {
        NsoSetEnv("NSO_STATE_DIR", NULL);
        NsoSetEnv("NSO_STATE_LOAD", NULL);
    }
#if !defined(_WIN32)
    if (withMenu) {
        NsoSetEnv("NSO_MENU_PARENT_PID", NULL);
        NsoSetEnv("NSO_PARENT_WINDOW_ID", NULL);
        NsoSetEnv("NSO_MENU_DIR", NULL);
    }
#endif
    return proc;
}

/* Embedded card: module = dir/binary. If embedRomKey is set, module data
 * comes from that config path, else from embedDataDefault (cards whose key names a folder).
 * Self-contained modules use stateDir as data_path. */
static bool StartEmbeddedGame(const GameEntry *game) {
    char module[2304], dataPath[2048];
    if (game->embedRomKey && game->embedRomKey[0]) {
        char cfg[2112], rom[1024];
        Lang_ConfigPath(cfg, sizeof(cfg));
        char *text = Cfg_ReadAll(cfg);
        const PortAsset *pa = PortGet_ForModule(game->dir, game->binary);
        if (!text || !Cfg_Get(text, game->embedRomKey, rom, sizeof(rom))) rom[0] = '\0';
        free(text);
        if (pa && pa->build) {   /* built here: the game (and its assets) is in the library; data = its save folder */
            if (rom[0]) snprintf(dataPath, sizeof(dataPath), "%s", rom[0] == '/' ? rom : GetDataPath(rom));
            else snprintf(dataPath, sizeof(dataPath), "%s", GetDataPath(pa->dataDir));
            EnsureDirectoryTree(dataPath);
        } else if (pa) {   /* found by its SHA-1, only read */
            if (!PortGet_Rom(pa, rom, dataPath, sizeof(dataPath))) { stateLoadPath[0] = '\0'; return false; }
        } else {
            const char *src = Embed_DataSource(rom, game->embedDataDefault);
            if (!src) { stateLoadPath[0] = '\0'; return false; }
            snprintf(dataPath, sizeof(dataPath), "%s", src[0] == '/' ? src : GetDataPath(src));
            if (!rom[0]) EnsureDirectoryTree(dataPath);   /* the default folder is NSO's own: made on first start */
        }
    } else {
        if (!game->embeddedModule) { stateLoadPath[0] = '\0'; return false; }
        snprintf(dataPath, sizeof(dataPath), "%s",
                 GetDataPath(game->stateDir ? game->stateDir : game->dir));
        EnsureDirectoryTree(dataPath);
    }
    snprintf(module, sizeof(module), "%s/%s", GetDataPath(game->dir), game->binary);
    Embed_Stop();   /* relaunched before the back transition ended */
    {   /* players 1-4 on the pads Change Grip/Order gave them (ctl_ui.h) */
        int pads[4];
        Ctl_EmbedPads(pads);
        Embed_SetPlayerPads(pads);
    }
    if (GameExitActive()) GameExit_Reset();
    if (sysSettings[currentSystem].crtgeom && CrtGeom_Ready()) CrtSessionBegin(game, NULL, false);
    else CrtSessionEnd();
    Embed_UseMenuPadMap();
    /* Rumble: NSO plays the module's motor (n64pad.h); AeroGauge drives its own pad. */
    N64Pad_SetEnabled(sysSettings[currentSystem].rumble);
    NsoSetEnv("AERO_RUMBLE", sysSettings[currentSystem].rumble ? "1" : "0");
    Embed_SetRewindTap(true);   /* every in-process game: a snapshot a second, the rewind screen jumps to one */
    bool ok = Embed_Start(module, dataPath, game->stateDir ? GetDataPath(game->stateDir) : NULL, stateLoadPath);
    stateLoadPath[0] = '\0';
#ifndef _WIN32
    /* Rewind / fast forward (rewind.h local mode): the screen Mednafen games have */
    if (ok && Embed_CanRewind()) {
        float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        int fw, fh;
        Embed_FrameSize(&fw, &fh);
        Rewind_BeginLocal(sysSettings[currentSystem].pixel, sysSettings[currentSystem].scanlines,
                          sysSettings[currentSystem].crtgeom && CrtGeom_Ready(), sysSettings[currentSystem].showControls,
                          Embed_Dest(ActiveEmbedScreen(), sw, sh, fw, fh), fw, fh);
        Rewind_SetLocalFps(Embed_Fps());   /* one thumbnail per second of the game (SM64: 30 frames) */
        rewindN64 = SysIsN64(currentSystem);
        Rewind_SetN64(rewindN64);
        Rewind_SetTap(true);   /* a snapshot a second (embed.h): the chosen thumbnail is one jump */
    }
#endif
    return ok;
}

static void SelectSystem(int direction) {
    int next = currentSystem + direction;
    if (next >= 0 && next < SYSTEM_COUNT) currentSystem = next;
}

/* Unload large frontend images once a game is running, keeping the current
 * cover so the return-card animation still has art. Reload starts the moment
 * the user presses the button to leave, during the exit animation: the
 * visible screen first, then the first and last screens, then the middle. */
static bool frontendArtsParked = false;
static int frontendKeepCover = -1;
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
    frontendKeepCover = keepIdx;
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
    frontendKeepCover = -1;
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

static void GameExit_Reset(void)
{
    gameExitPhase = GAME_EXIT_NONE;
    gameExitT = 0.0f;
    gameExitCloseStarted = false;
    gameExitHandoff = false;
    Embed_ExitOverlayDestroy();
}

static void GameExit_Begin(void)
{
    gameExitPhase = GAME_EXIT_FADE;
    gameExitT = 0.0f;
    gameExitCloseStarted = false;
    gameExitHandoff = false;
    /* Start the visible-screen reload during the fade so the grid is ready
     * before the black rectangle shrinks away. */
    FrontendArts_Reload();
    Embed_ExitOverlaySet(0.0f);
}

static bool GameExit_GameGone(void)
{
    if (liveParking && !live.parked && !gameExitCloseStarted) return false;
    if (Embed_IsExternal()) return Embed_ExternalChildGone();
    if (Embed_IsActive()) return Embed_IsParked();
    return true;
}

static void GameExit_Step(float dt)
{
    if (gameExitPhase == GAME_EXIT_FADE) {
        gameExitT += dt / GAME_FADE_SEC;
        if (gameExitT >= 1.0f) {
            gameExitT = 1.0f;
            gameExitPhase = GAME_EXIT_CLOSE;
        }
        Embed_ExitOverlaySet(gameExitT);
    }
    if (gameExitPhase == GAME_EXIT_CLOSE) {
        Embed_ExitOverlaySet(1.0f);
        if (!gameExitCloseStarted) {
            gameExitCloseStarted = true;
            /* Only now, with the screen fully covered, hide the child and park. */
            if (Embed_IsExternal()) {
                Embed_ExternalSetChildVisible(false);
            } else if (live.external && NsoProcOk(live.pid)) {
#ifndef _WIN32
                /* Pause via the launcher (SIGUSR1). Skip if the End menu already did. */
                kill(live.pid, SIGUSR1);
#endif
            }
            if (live.window) Embed_UnmapWindow(live.window);
            if (liveParking) Live_FinishPark();
            else Embed_Stop();
            if (liveClosing) Live_Close();
            currentState = MOSAIC;
        }
        if (GameExit_GameGone() && CoverLoader_VisibleReady())
            gameExitHandoff = true;
    } else if (gameExitPhase == GAME_EXIT_REVEAL) {
        gameExitT += dt / GAME_COVER_SEC;
        if (gameExitT >= 1.0f) GameExit_Reset();
    }
}

static void GameEnter_Reset(void)
{
    gameEnterPhase = GAME_ENTER_NONE;
    gameEnterT = 0.0f;
    gameEnterStarted = false;
    gameEnterHadFrame = false;
    gameEnterHandoff = false;
    gameEnterFailed = false;
    Embed_ExitOverlayDestroy();
}

static void GameEnter_Begin(void)
{
    Sfx_Play(SFX_GAME_OPEN);
    gameEnterPhase = GAME_ENTER_GROW;
    gameEnterT = 0.0f;
    gameEnterStarted = false;
    gameEnterHadFrame = false;
    gameEnterHandoff = false;
    gameEnterFailed = false;
}

static unsigned long GameEnter_PollChildWindow(void)
{
    char menuDir[1200], windowPath[1240];
    unsigned long w = 0;
    const GameEntry *g;
    if (live.window) return live.window;
    if (launchingGameIdx < 0 || launchingGameIdx >= ActiveGameCount()) return 0;
    g = &ActiveGames()[launchingGameIdx];
    if (!GameMenuDirectory(menuDir, sizeof(menuDir), g)) return 0;
    snprintf(windowPath, sizeof(windowPath), "%s/nso-menu-window", menuDir);
    FILE *f = fopen(windowPath, "rb");
    if (!f) return 0;
    if (fscanf(f, "%lu", &w) != 1) w = 0;
    fclose(f);
    return w;
}

static bool GameEnter_FirstFrameReady(void)
{
    unsigned long w;
    if (currentState == EMBED && Embed_IsActive() && !Embed_IsParked())
        return gameEnterHadFrame;
    w = GameEnter_PollChildWindow();
    return w != 0 && Embed_WindowIsViewable(w);
}

static void GameEnter_StartGame(void)
{
    const GameEntry *launched;
    if (launchingGameIdx < 0 || launchingGameIdx >= ActiveGameCount()) {
        gameEnterFailed = true;
        currentState = MOSAIC;
        return;
    }
    launched = &ActiveGames()[launchingGameIdx];
    if (Live_IsSame(currentSystem, launchingGameIdx)) {
        Live_Resume();
        liveShowAfterFrame = false;
        FrontendArts_Unload(launchingGameIdx);
        if (live.window) {
            Embed_ExitOverlaySet(1.0f);
            Embed_MapExternalWindow(live.window);
            Embed_ExitOverlaySet(1.0f);
        }
        return;
    }
    /* Cover first, then kill the parked game while it stays unmapped/stopped. */
    Embed_ExitOverlaySet(1.0f);
    if (live.window) Embed_UnmapWindow(live.window);
    if (live.parked) Live_CloseHidden();
    if (launched->embeddedModule) {
        if (StartEmbeddedGame(launched)) {
            currentState = EMBED;
            FrontendArts_Unload(launchingGameIdx);
        } else {
            gameEnterFailed = true;
            currentState = MOSAIC;
        }
        return;
    }
    /* Child windows map on top of NSO: raise the overlay first. */
    Embed_ExitOverlaySet(1.0f);
    if (NsoProcOk(gamePid = LaunchGame(launched))) {
        waitingForGame = true;
        externalQuitting = false;
        FrontendArts_Unload(launchingGameIdx);
    } else {
        gameEnterFailed = true;
        currentState = MOSAIC;
        Embed_ExitOverlayDestroy();
        if (launched->mednafen && launched->mednafen[0] && !NsoBundledMednafen())
            LaunchMsg_Show(S_NO_MEDNAFEN);
    }
}

static void GameEnter_Step(float dt)
{
    if (gameEnterPhase == GAME_ENTER_GROW) {
        gameEnterT += dt / GAME_COVER_SEC;
        if (gameEnterT >= 1.0f) {
            gameEnterT = 1.0f;
            gameEnterPhase = GAME_ENTER_START;
        }
    }
    if (gameEnterPhase == GAME_ENTER_START) {
        if (!gameEnterStarted) {
            gameEnterStarted = true;
            GameEnter_StartGame();
            if (gameEnterFailed) {
                gameEnterPhase = GAME_ENTER_FADE;
                gameEnterT = 0.0f;
            }
        }
        if (currentState == EMBED && Embed_IsActive()) {
            if (Embed_Update(dt)) gameEnterHadFrame = true;
        }
        if (!gameEnterFailed) {
            if (GameEnter_FirstFrameReady()) gameEnterHandoff = true;
            Embed_ExitOverlaySet(1.0f);
        }
    } else if (gameEnterPhase == GAME_ENTER_FADE) {
        gameEnterT += dt / GAME_FADE_SEC;
        if (gameEnterT > 1.0f) gameEnterT = 1.0f;
        Embed_ExitOverlaySet(1.0f - gameEnterT);
        if (gameEnterT >= 1.0f) {
            unsigned long w = gameEnterFailed ? 0 : GameEnter_PollChildWindow();
            bool failed = gameEnterFailed;
            GameEnter_Reset();
            isLaunching = false;
            if (failed) {
                currentState = MOSAIC;
                BeginMosaicEnterIntro();
            } else {
                if (currentState != EMBED) currentState = MOSAIC;
                if (w) Embed_FocusWindow(w);
            }
        }
    }
}

static void BeginMosaicEnterIntro(void) {
    /* Leave-game / process-exit / park all come through here: start the
     * visible-screen reload during the exit animation, so the menu is
     * usable at once. No-op if arts were never parked (splash path). */
    FrontendArts_Reload();
    MenuArts_Unload();
    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }
    mosaicIntroPhase = MOSAIC_INTRO_DELAY;
    mosaicIntroTimer = MOSAIC_GROW_DELAY_SEC;
    InfoBar_Reset(); /* mosaic bar opens after grow */
}

/* Everything a system's grid needs, built once, the first time the system is opened (A on its tile, or a
 * return into its grid): wiki covers, ROM versions, custom order, cover sizes, sort and filters. A system
 * nobody opens costs nothing at boot. */
static bool sysPrepared[sizeof(systems) / sizeof(systems[0])];

static void System_Prepare(int s)
{
    if (s < 0 || s >= SYSTEM_COUNT || sysPrepared[s]) return;
    sysPrepared[s] = true;
    WikiLive_LoadScrapedCovers(WikiLive_ById(systems[s].platform->id));
    Version_Install(s);
    Order_Load(s);
    CoverSize_Probe(s);
    SortPanel_Prepare(s);
}

static void EnterFonts_Load(void);

static void StartEnterMosaic(void) {
    if (screenSliding || scrapeBusy) { homeEnterGame = -1; return; }

    System_Prepare(currentSystem);

    Hide_Resync(false);   /* games installed since the last visit */
    if (ActiveGameTotal() <= 0) { homeEnterGame = -1; return; }   /* nothing playable still opens the (empty) grid */

    if (homeEnterGame >= 0 && homeEnterGame < ActiveGameCount()) {
        GameIdx = homeEnterGame;
        GridLayout enterGrid = GetGridLayout();
        viewportY = GridClampViewportY(&enterGrid, homeEnterViewY, ActiveGameCount());
        homeEnterGame = -1;
    } else {
        GameIdx = 0;
        viewportY = 0.0f;
        homeEnterGame = -1;
    }
    targetViewportY = viewportY;
    viewportSlideFromY = viewportY;
    viewportSlideT = 1.0f;

    /* Covers load during the splash (UpdateSplash); start from a clean set. */
    UnloadAllBoxarts();
    MosaicBlur_HoldEnd();
    mosaicRevealWait = true;
    CoverReload_Stamp("reveal-wait");
    CoverLoader_Start();

    /* Rail visible under system art as the mosaic is revealed. */
    sidebarOpen = false;
    sidebarWidth = SidebarRailWidth();
    targetSidebarWidth = sidebarWidth;
    gearSpinAngle = 0.0f;

    /* Hide info bars under the slide; intro starts when slide completes. */
    InfoBar_Reset();
    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }
    mosaicIntroPhase = MOSAIC_INTRO_NONE;

    menuBarFocus = -1;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    /* Splash first: the enter transition over the menu, then the system's own art. */
    EnterFonts_Load();
    currentState = SPLASH;
    splashTimer = 0.0f;
    enterT = 0.0f;   /* the A press: enteranim.h runs from here */
    enterJinglePending = true;
    splashJingle = -1;
}

/* Full-screen system art (letterboxed to fit, like the original menu). */
static void DrawSystemArtTint(float offsetX, Color tint) {
    Texture2D tex = ActiveSystem()->platform->texture;
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    if (tex.id == 0) {
        /* No system art (user-supplied, not in the repo): console name only. */
        const char *name = ActiveSystem()->platform->name;
        if (!name || slotFont.texture.id == 0) return;
        float fs = sh * 0.08f;
        Vector2 m = MeasureTextEx(slotFont, name, fs, 2.0f);
        DrawTextEx(slotFont, name, (Vector2){ offsetX + (sw - m.x) * 0.5f, (sh - m.y) * 0.5f },
                   fs, 2.0f, LIGHTGRAY);
        return;
    }
    float scale = fminf(sw / (float)tex.width, sh / (float)tex.height);
    float w = (float)tex.width * scale;
    float h = (float)tex.height * scale;
    DrawTexturePro(tex, (Rectangle){ 0, 0, (float)tex.width, (float)tex.height },
                   (Rectangle){ offsetX + (sw - w) * 0.5f, (sh - h) * 0.5f, w, h },
                   (Vector2){ 0 }, 0.0f, tint);
}

static void DrawSystemArt(float offsetX) { DrawSystemArtTint(offsetX, WHITE); }

/* White logo of the enter transition: a Nerd Font glyph's bitmap (the Nintendo wordmark) drawn
 * with its centre at (cx, cy), width w, rotated by deg. */
static void DrawEnterLogoGlyph(float cx, float cy, float w, float deg, float alpha) {
    if (!enterLogoOk) return;
    int gi = GetGlyphIndex(enterLogoFont, ENTER_LOGO_CP);
    Rectangle src = enterLogoFont.recs[gi];
    float h = w * src.height / src.width;
    DrawTexturePro(enterLogoFont.texture, src, (Rectangle){ cx, cy, w, h }, (Vector2){ w * 0.5f, h * 0.5f },
                   deg, Fade(WHITE, alpha));
}

/* System name, right-aligned (right edge x, vertical centre cy). Every letter flips like a card
 * about its own horizontal axis, each a little out of phase (EnterAnim_LetterAngle): height
 * scales by cos(angle), with a little perspective (the half turning towards the viewer grows
 * slightly wider). All letters are face-on while the word holds. */
static void DrawEnterPortsText(float x, float cy, float size, float t, float alpha) {
    if (!enterTextOk) return;
    const char *text = ActiveSystem()->platform && ActiveSystem()->platform->name
        ? ActiveSystem()->platform->name : "NSO";
    const int n = (int)strlen(text);
    const float spacing = size * 0.02f;
    Vector2 whole = MeasureTextEx(enterTextFont, text, size, spacing);
    Color c = Fade(WHITE, alpha);
    for (int i = 0; i < n; i++) {
        if (text[i] == ' ') continue;
        char prefix[48] = { 0 }, one[2] = { text[i], 0 };
        memcpy(prefix, text, (size_t)i);
        float ox = i ? MeasureTextEx(enterTextFont, prefix, size, spacing).x : 0.0f;
        float lw = MeasureTextEx(enterTextFont, one, size, 0.0f).x;
        float rad = EnterAnim_LetterAngle(t, i, n) * (float)PI / 180.0f;
        float sy = cosf(rad), sx = 1.0f + 0.10f * fabsf(sinf(rad));
        if (fabsf(sy) < 0.01f) continue;   /* edge-on */
        rlPushMatrix();
        rlTranslatef(x - whole.x + ox + lw * 0.5f, cy, 0.0f);
        rlScalef(sx, sy, 1.0f);
        for (int pass = 0; pass < 2; pass++)   /* a second pass a hair to the right: bolder strokes */
            DrawTextEx(enterTextFont, one, (Vector2){ -lw * 0.5f + (float)pass * size * 0.02f, -whole.y * 0.5f },
                       size, 0.0f, c);
        rlPopMatrix();
    }
}

/* Enter-a-system glow and ghost. The bloom and the ghost feather are
 * evaluated per fragment in float (SDF gaussian / smoothstep) with a
 * 1/255 dither so the 8-bit back buffer does not show banding; nothing
 * is stacked as discrete rectangles. */
static const float ENTER_GLOW_RADIUS = 40.0f;   /* visibly farther than the 25px of ec8160c */
static const float ENTER_GLOW_PEAK   = 0.75f;
static const float ENTER_GHOST_FEATHER_IN  = 12.0f;
static const float ENTER_GHOST_FEATHER_OUT =  8.0f;
static const float ENTER_GHOST_BAKE        =  1.25f;

static Shader enterFalloffSh;
static int enterFoModeLoc = -1;
static int enterFoDestLoc = -1;
static int enterFoHalfLoc = -1;
static int enterFoRadLoc  = -1;
static int enterFoGlowRLoc = -1;
static int enterFoPeakLoc = -1;
static int enterFoColLoc  = -1;
static int enterFoFinLoc  = -1;
static int enterFoFoutLoc = -1;
static bool enterFalloffOk = false;
static bool enterFalloffTried = false;
static Texture2D enterWhiteTex;

static RenderTexture2D enterGhostRT;
static float enterGhostCard, enterGhostRad;
static int enterGhostTexId = -1;
static Color enterGhostBg;

static void EnterFalloff_Unload(void)
{
    if (enterFalloffSh.id) UnloadShader(enterFalloffSh);
    enterFalloffSh = (Shader){ 0 };
    enterFalloffOk = false;
    enterFalloffTried = false;
    if (enterWhiteTex.id) UnloadTexture(enterWhiteTex);
    enterWhiteTex = (Texture2D){ 0 };
}

static void EnterGhost_Unload(void)
{
    if (enterGhostRT.id) UnloadRenderTexture(enterGhostRT);
    enterGhostRT = (RenderTexture2D){ 0 };
    enterGhostTexId = -1;
}

static bool EnterFalloff_Ensure(void)
{
    if (enterFalloffTried) return enterFalloffOk;
    enterFalloffTried = true;
    const char *fs =
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "in vec4 fragColor;\n"
        "out vec4 finalColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform int mode;\n"
        "uniform vec2 destSize;\n"
        "uniform vec2 halfExt;\n"
        "uniform float cornerRad;\n"
        "uniform float glowR;\n"
        "uniform float peak;\n"
        "uniform vec4 glowCol;\n"
        "uniform float featherIn;\n"
        "uniform float featherOut;\n"
        "float sdRoundBox(vec2 p, vec2 b, float r) {\n"
        "    vec2 q = abs(p) - (b - vec2(r));\n"
        "    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
        "}\n"
        "float ign(vec2 p) {\n"
        "    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));\n"
        "}\n"
        "void main() {\n"
        "    vec2 p = (fragTexCoord - 0.5) * destSize;\n"
        "    float r = cornerRad;\n"
        "    float hm = min(halfExt.x, halfExt.y);\n"
        "    if (r > hm) r = hm;\n"
        "    if (r < 0.5) r = 0.5;\n"
        "    float d = sdRoundBox(p, halfExt, r);\n"
        "    if (mode == 0) {\n"
        "        float sigma = glowR / 2.2;\n"
        "        float aEdge = exp(-(glowR / sigma) * (glowR / sigma));\n"
        "        float a = 0.0;\n"
        "        if (d <= 0.0) a = peak;\n"
        "        else if (d < glowR) {\n"
        "            float fall = exp(-(d / sigma) * (d / sigma));\n"
        "            a = peak * (fall - aEdge) / (1.0 - aEdge);\n"
        "        }\n"
        "        a *= fragColor.a;\n"
        "        a = clamp(a + (ign(gl_FragCoord.xy) - 0.5) / 255.0, 0.0, 1.0);\n"
        "        finalColor = vec4(glowCol.rgb, a);\n"
        "    } else {\n"
        "        vec4 tex = texture(texture0, fragTexCoord) * fragColor;\n"
        "        float span = featherIn + featherOut;\n"
        "        if (span < 0.5) span = 0.5;\n"
        "        float t = (featherOut - d) / span;\n"
        "        t = clamp(t, 0.0, 1.0);\n"
        "        t = t * t * (3.0 - 2.0 * t);\n"
        "        t = clamp(t + (ign(gl_FragCoord.xy) - 0.5) / 255.0, 0.0, 1.0);\n"
        "        finalColor = tex * t;\n"
        "    }\n"
        "}\n";
    enterFalloffSh = LoadShaderFromMemory(NULL, fs);
    enterFalloffOk = (enterFalloffSh.id > 0);
    if (enterFalloffOk) {
        enterFoModeLoc  = GetShaderLocation(enterFalloffSh, "mode");
        enterFoDestLoc  = GetShaderLocation(enterFalloffSh, "destSize");
        enterFoHalfLoc  = GetShaderLocation(enterFalloffSh, "halfExt");
        enterFoRadLoc   = GetShaderLocation(enterFalloffSh, "cornerRad");
        enterFoGlowRLoc = GetShaderLocation(enterFalloffSh, "glowR");
        enterFoPeakLoc  = GetShaderLocation(enterFalloffSh, "peak");
        enterFoColLoc   = GetShaderLocation(enterFalloffSh, "glowCol");
        enterFoFinLoc   = GetShaderLocation(enterFalloffSh, "featherIn");
        enterFoFoutLoc  = GetShaderLocation(enterFalloffSh, "featherOut");
    }
    if (!enterWhiteTex.id) {
        Image img = GenImageColor(1, 1, WHITE);
        enterWhiteTex = LoadTextureFromImage(img);
        UnloadImage(img);
    }
    return enterFalloffOk && enterWhiteTex.id != 0;
}

static void DrawSystemTileBody(const PlatformEntry *p, Rectangle dst, float r)
{
    Color bg = (p && p->texture.id != 0) ? p->bg : GetColor(0x3A3A3AFF);
    DrawRectangleRounded(dst, MENU_CARD_ROUNDNESS, 16, bg);
    if (p && p->texture.id == 0 && slotFont.texture.id != 0 && p->name) {
        float fs = dst.width * 0.16f;
        Vector2 m = MeasureTextEx(slotFont, p->name, fs, 1.0f);
        if (m.x > dst.width * 0.9f) {
            fs *= dst.width * 0.9f / m.x;
            m = MeasureTextEx(slotFont, p->name, fs, 1.0f);
        }
        DrawTextEx(slotFont, p->name,
                   (Vector2){ dst.x + (dst.width - m.x) * 0.5f,
                              dst.y + (dst.height - m.y) * 0.5f },
                   fs, 1.0f, LIGHTGRAY);
    }
    if (p && p->texture.id != 0)
        DrawSystemCardArt(p, dst, r, WHITE);
}

static bool EnterGhost_Ensure(const PlatformEntry *p, float card, float rad)
{
    Color bg = (p && p->texture.id != 0) ? p->bg : GetColor(0x3A3A3AFF);
    int texId = (p && p->texture.id) ? p->texture.id : 0;
    float pad = ENTER_GHOST_FEATHER_OUT + 2.0f;
    float rec = card * ENTER_GHOST_BAKE;
    float recRad = rad * ENTER_GHOST_BAKE;
    int size = (int)ceilf(rec + 2.0f * pad);
    Rectangle dst;
    if (size < 2) size = 2;
    if (enterGhostRT.id && fabsf(enterGhostCard - card) < 0.01f
        && fabsf(enterGhostRad - rad) < 0.01f
        && enterGhostTexId == texId
        && enterGhostBg.r == bg.r && enterGhostBg.g == bg.g && enterGhostBg.b == bg.b)
        return true;

    EnterGhost_Unload();
    enterGhostRT = LoadRenderTexture(size, size);
    if (!enterGhostRT.id) return false;
    SetTextureFilter(enterGhostRT.texture, TEXTURE_FILTER_BILINEAR);
    dst = (Rectangle){ ((float)size - rec) * 0.5f, ((float)size - rec) * 0.5f, rec, rec };
    BeginTextureMode(enterGhostRT);
    ClearBackground((Color){ 0, 0, 0, 0 });
    DrawSystemTileBody(p, dst, recRad);
    EndTextureMode();
    enterGhostCard = card;
    enterGhostRad = rad;
    enterGhostTexId = texId;
    enterGhostBg = bg;
    return true;
}

static void DrawEnterGlow(Rectangle tile, float rad, Color col, float alpha)
{
    float pad, dw, dh, glowR, peak;
    int mode = 0;
    float dest[2], half[2], gcol[4];
    if (alpha <= 0.0f) return;
    if (!EnterFalloff_Ensure()) return;
    pad = ENTER_GLOW_RADIUS + 2.0f;
    dw = tile.width + 2.0f * pad;
    dh = tile.height + 2.0f * pad;
    dest[0] = dw; dest[1] = dh;
    half[0] = tile.width * 0.5f; half[1] = tile.height * 0.5f;
    gcol[0] = (float)col.r / 255.0f;
    gcol[1] = (float)col.g / 255.0f;
    gcol[2] = (float)col.b / 255.0f;
    gcol[3] = 1.0f;
    BeginShaderMode(enterFalloffSh);
    SetShaderValue(enterFalloffSh, enterFoModeLoc, &mode, SHADER_UNIFORM_INT);
    SetShaderValue(enterFalloffSh, enterFoDestLoc, dest, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoHalfLoc, half, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoRadLoc, &rad, SHADER_UNIFORM_FLOAT);
    glowR = ENTER_GLOW_RADIUS;
    peak = ENTER_GLOW_PEAK;
    SetShaderValue(enterFalloffSh, enterFoGlowRLoc, &glowR, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoPeakLoc, &peak, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoColLoc, gcol, SHADER_UNIFORM_VEC4);
    DrawTexturePro(enterWhiteTex,
                   (Rectangle){ 0, 0, 1, 1 },
                   (Rectangle){ tile.x - pad, tile.y - pad, dw, dh },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
    EndShaderMode();
}

static void DrawEnterGhost(const PlatformEntry *p, Rectangle tile, float rad,
                           float k, float alpha)
{
    float s, dw, dh, cx, cy, fin, fout, crad;
    int mode = 1;
    float dest[2], half[2];
    if (alpha <= 0.0f) return;
    if (!EnterGhost_Ensure(p, tile.width, rad)) return;
    if (!EnterFalloff_Ensure()) {
        /* Shader unavailable: blit the hard-edged bake rather than skip the ghost. */
        s = k / ENTER_GHOST_BAKE;
        dw = (float)enterGhostRT.texture.width * s;
        dh = (float)enterGhostRT.texture.height * s;
        cx = tile.x + tile.width * 0.5f;
        cy = tile.y + tile.height * 0.5f;
        DrawRT(enterGhostRT.texture,
               (Rectangle){ cx - dw * 0.5f, cy - dh * 0.5f, dw, dh },
               Fade(WHITE, alpha));
        return;
    }
    s = k / ENTER_GHOST_BAKE;
    dw = (float)enterGhostRT.texture.width * s;
    dh = (float)enterGhostRT.texture.height * s;
    cx = tile.x + tile.width * 0.5f;
    cy = tile.y + tile.height * 0.5f;
    dest[0] = dw; dest[1] = dh;
    half[0] = tile.width * k * 0.5f;
    half[1] = tile.height * k * 0.5f;
    crad = rad * k;
    fin = ENTER_GHOST_FEATHER_IN * s;
    fout = ENTER_GHOST_FEATHER_OUT * s;
    BeginShaderMode(enterFalloffSh);
    SetShaderValue(enterFalloffSh, enterFoModeLoc, &mode, SHADER_UNIFORM_INT);
    SetShaderValue(enterFalloffSh, enterFoDestLoc, dest, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoHalfLoc, half, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoRadLoc, &crad, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoFinLoc, &fin, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoFoutLoc, &fout, SHADER_UNIFORM_FLOAT);
    DrawRT(enterGhostRT.texture,
           (Rectangle){ cx - dw * 0.5f, cy - dh * 0.5f, dw, dh },
           Fade(WHITE, alpha));
    EndShaderMode();
}

/* Pressing A on a system tile (enteranim.h): the tile's art lifts off as a fading ghost while a
 * (17,17,17) layer rises over the menu; the layer holds with the white logos (Nintendo wordmark
 * top-left, the system name bottom-right, flipping in); then the system's own screen crossfades in. */
static void DrawEnterTransition(void) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float cover = EnterAnim_Cover(enterT), cross = EnterAnim_Cross(enterT);
    Color layer = { ENTER_COVER_R, ENTER_COVER_G, ENTER_COVER_B, 255 };
    if (cover < 1.0f) {
        DrawSystemMenu(0.0f);
        float r = 0.0f;
        Rectangle tile = SystemTileRect(currentSystem, &r);
        const PlatformEntry *p = ActiveSystem()->platform;
        float gp = EnterAnim_GhostProgress(enterT);
        float ga = EnterAnim_GhostAlpha(enterT), k = 1.0f + 0.25f * gp;
        if (ga > 0.0f) {
            Color bg = p->texture.id != 0 ? p->bg : GetColor(0x3A3A3AFF);
            /* Soft colour bloom around the still tile, then a fading 1.0-1.25x
             * copy of the art; both use a smooth SDF falloff, no hard edges. */
            DrawEnterGlow(tile, r, bg, ga);
            DrawSystemTileBody(p, tile, r);
            DrawEnterGhost(p, tile, r, k, ga);
        }
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, cover));
    } else {
        ClearBackground(BLACK);
        DrawSystemArt(0.0f);                                   /* the destination, as it always is */
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, 1.0f - cross));
    }
    float la = EnterAnim_LogoAlpha(enterT);
    if (la > 0.0f) {   /* positions and sizes as in the reference, relative to the screen */
        float lw = sw * 0.120f;
        DrawEnterLogoGlyph(sw * 0.0229f + lw * 0.5f, sh * 0.0495f + lw * 0.25f * 0.5f, lw, 0.0f, la);   /* never rotates */
        DrawEnterPortsText(sw * 0.967f, sh * 0.920f, sh * 0.072f, enterT, la);
    }
}

/* After the fade + hold, slide the art away to reveal the game grid. */
static void UpdateSplash(float dt) {
    if (currentState != SPLASH) return;

    CoverLoader_Poll();
    bool loaded = CoverLoader_VisibleReady();

    float step = dt > 0.1f ? 0.1f : dt;   /* a hitch must not skip the sequence */
    const char *fixed = getenv("NSO_ENTER_STEP");   /* debug: fixed step in seconds per frame (frame capture) */
    if (fixed && atof(fixed) > 0.0) step = (float)atof(fixed);
    /* Hold the gray logo layer (the loading screen) until visible covers are
     * ready; do not sit on the full-screen system art waiting for artboxes. */
    {
        float crossAt = EnterAnim_TimeOfFrame(176.0f);
        if (!loaded && enterT < crossAt && enterT + step >= crossAt)
            step = crossAt - enterT;
        if (!loaded && enterT >= crossAt - 0.0001f && enterT < EnterAnim_Total())
            return;
    }
    if (enterT < EnterAnim_Total()) {   /* transition still running */
        enterT += step;
        if (enterT >= EnterAnim_Total() && enterJinglePending) {   /* destination at 100%, no overlay */
            enterJinglePending = false;
            int jingle = SystemSelectJingle(ActiveSystem()->platform);
            if (jingle >= 0 && Sfx_Has((SfxId)jingle)) { Sfx_Play((SfxId)jingle); splashJingle = jingle; }
        }
        return;
    }
    splashTimer += dt;
    if (EnterAnim_SlideReady(loaded, splashTimer, splashJingle >= 0,
                             splashJingle >= 0 && Sfx_Playing((SfxId)splashJingle))) {
        screenSliding = true;
        slideDirection = -1;
        slideOffset = 0.0f;
    }
}

/* Selected cover at scale, as DrawSlotImages places it. */
static Rectangle SelectedCardRect(float scale) {
    GridLayout g = GetGridLayout();
    if (g.rowCount < 1 || GameIdx < 0 || GameIdx >= ActiveGameCount()) return (Rectangle){ 0 };
    Rectangle item = g.items[GameIdx];
    Texture2D tex = (GameIdx < MAX_GAMES) ? gameBoxarts[GameIdx] : (Texture2D){ 0 };
    float x, y, w, h;
    CoverDestInSlot(item, tex, scale, viewportY, &x, &y, &w, &h);
    ClampTileToContent(&x, &y, w, h, g.originX, g.contentW, g.screenH, MOSAIC_CURSOR_PAD);
    return (Rectangle){ x, y, w, h };
}

static void DrawMosaicSlots(Color background, Font font) {
    ClearBackground(background);

    int count = ActiveGameCount();
    if (count > 0) {
        GridLayout drawGrid = GetGridLayout();
        Texture2D boxarts[MAX_GAMES];

        for (int i = 0; i < count; i++) {
            boxarts[i] = gameBoxarts[i];
        }
        if (hideFlipPhase == HIDEFLIP_CLOSE) {
            float u = HideAnim_CloseEase(hideFlipT);
            int n = hideCloseN < count ? hideCloseN : count;
            for (int i = 0; i < n; i++) {
                Rectangle r = {
                    HideAnim_Lerp(hideFrom[i].x, hideTo[i].x, u),
                    HideAnim_Lerp(hideFrom[i].y, hideTo[i].y, u),
                    HideAnim_Lerp(hideFrom[i].width, hideTo[i].width, u),
                    HideAnim_Lerp(hideFrom[i].height, hideTo[i].height, u)
                };
                drawGrid.items[i] = r;
                drawGrid.slots[i] = r;
            }
        }

        DrawSlotImages(&drawGrid, boxarts, count);
    } else if (ActiveGameTotal() > 0) {   /* a filter is on and nothing is visible */
        const char *msg = T(showHidden[currentSystem] ? S_NO_HIDDEN
                            : favOn[currentSystem] ? S_NO_FAVORITES : S_NO_PLAYABLE);
        float x0 = SidebarRailWidth(), w = (float)GetScreenWidth() - x0, size = (float)font.baseSize * 1.2f;
        float tw = fminf(MeasureTextEx(font, msg, size, 1.0f).x, w * 0.8f);
        DrawFitText(font, msg, (Vector2){ x0 + (w - tw) * 0.5f, (float)GetScreenHeight() * 0.5f }, size, w * 0.8f, WHITE);
    }
}

/* Snapshot the current (still-old) grid and hold a blur of it until the
 * rebuilt list's visible covers are ready. A second toggle keeps this frame
 * rather than recapturing a half-built list. */
static void MosaicBlur_HoldBegin(void)
{
    int sw, sh;
    if (mosaicBlurHeld && mosaicRT.id) return;
    sw = GetScreenWidth();
    sh = GetScreenHeight();
    if (sw < 1 || sh < 1) { mosaicBlurHeld = true; return; }
    EnsureBlurResources(sw, sh);
    if (mosaicRT.id) {
        BeginTextureMode(mosaicRT);
        /* Same grey as the mosaic (Mosaicbg in main). Font is only used when
         * a filter has emptied the grid; the pre-toggle list usually has tiles. */
        DrawMosaicSlots(GetColor(0x303030FF), slotFont);
        EndTextureMode();
    }
    mosaicBlurHeld = true;
}

static void DrawMosaic(Color background, Font font) {
    Color SystemBG = GetColor(0xEE0010FF);

    Live_ConfirmStep();
    float overlayT = fmaxf(fmaxf(detailsT, statusT), liveConfirmT);
    if (SidebarWantsBlur() || overlayT > 0.0f || mosaicBlurHeld) {
        int sw = GetScreenWidth();
        int sh = GetScreenHeight();
        EnsureBlurResources(sw, sh);

        if (mosaicRT.id) {
            if (!mosaicBlurHeld) {
                BeginTextureMode(mosaicRT);
                DrawMosaicSlots(background, font);
                EndTextureMode();
            }
            /* Side menu (every item): twice the blur radius, same passes and taps.
             * Details / status keep the standard blur. A hide/filter re-list
             * keeps that same heavy blur on the frozen pre-toggle snapshot. */
            DrawBlurredMosaicBackdrop(background, (SidebarWantsBlur() || mosaicBlurHeld) ? 2.0f : 1.0f);
            /* Details: the sharp grid dissolves into the blur in step with the card. */
            if (!SidebarWantsBlur() && !mosaicBlurHeld && overlayT < 1.0f)
                DrawRT(mosaicRT.texture, (Rectangle){ 0, 0, (float)sw, (float)sh },
                       Fade(WHITE, 1.0f - overlayT));
        } else {
            DrawMosaicSlots(background, font);
        }
        DrawSidebar(SystemBG, font);
    } else {
        DrawMosaicSlots(background, font);
        DrawSidebar(SystemBG, font);
    }

    SortPanel_Draw(font);

    if (liveConfirmT > 0.0f) {
        /* Close-the-running-game question: over the blur, with its own A / B hint. */
        Live_ConfirmDraw(font);
        DrawInfoBarEx(font, T(S_SIDEBAR_INFO), liveConfirmT, (1.0f - liveConfirmT) * INFO_BAR_SLIDE_PX);
        return;
    }
    /* Above blur / panel so accept/back help stays readable.
     * While the status card is up, Status_Draw draws the bars after its dim. */
    if (statusT <= 0.0f) InfoBar_Draw(font);
    LaunchMsg_Draw(font);
}

static void SlideEffect(Color mosaicBg, Font font)
{
    if (slideDirection > 0) {
        /* Leaving: a (17,17,17) layer fades over the games grid (faster than
         * the enter dim), holds fully opaque until every main-menu system card
         * is loaded, then fades out over ENTER_FADE_SEC along the same curve. */
        float step = GetFrameTime() > 0.1f ? 0.1f : GetFrameTime();
        const char *fixed = getenv("NSO_ENTER_STEP");   /* debug: fixed step per frame (frame capture) */
        if (fixed && atof(fixed) > 0.0) step = (float)atof(fixed);
        Color layer = { ENTER_COVER_R, ENTER_COVER_G, ENTER_COVER_B, 255 };
        float cover;
        leaveT += step;
        if (leaveFadeInT < 0.0f) {
            float u = leaveT / LEAVE_FADE_OUT_SEC;
            if (u < 1.0f) {
                if (u < 0.0f) u = 0.0f;
                /* Same dim curve as the original exit, compressed into the shorter fade-out. */
                cover = EnterAnim_ExitCover(u * ENTER_FADE_SEC);
            } else {
                cover = 1.0f;
                if (!leaveSwitched) {
                    leaveSwitched = true;
                    currentState = SYSTEMS;
                    menuBarFocus = -1;
                    powerDialogOpen = false;
                    if (ctlOpen) Ctl_Close();
                    if (updOpen) Upd_Close();
                    sidebarExpandPending = false;
                    sidebarOpen = false;
                    sidebarClosing = false;
                    sbWidthPhase = SB_WIDTH_IDLE;
                    sidebarWidth = 0.0f;
                    targetSidebarWidth = 0.0f;
                    gearSpinAngle = 0.0f;
                    mosaicIntroPhase = MOSAIC_INTRO_NONE;
                    mosaicExitPhase = MOSAIC_EXIT_NONE;
                    InfoBar_Reset();
                    UnloadAllBoxarts();
                } else {
                    /* One full-black frame first, then load so a hitch stays hidden. */
                    MenuArts_Reload();
                    if (MenuArts_Ready()) leaveFadeInT = 0.0f;
                }
            }
        }
        if (leaveFadeInT >= 0.0f) {
            cover = EnterAnim_ExitCover(ENTER_FADE_SEC + leaveFadeInT);
            leaveFadeInT += step;
        }
        if (leaveSwitched && MenuArts_Ready()) DrawSystemMenu(0.0f);
        else if (!leaveSwitched) DrawMosaic(mosaicBg, font);
        else ClearBackground(layer);
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, cover));
        if (leaveFadeInT >= ENTER_FADE_SEC) {
            screenSliding = false;
            slideOffset = 0.0f;
        }
        return;
    }

    /* Mosaic underneath: entering slides the splash art away. */
    DrawMosaic(mosaicBg, font);
    DrawSystemArt(slideOffset);

    slideOffset += SLIDE_SPEED * (float)slideDirection;

    if (slideOffset <= -(float)GetScreenWidth()) {
        slideOffset = -(float)GetScreenWidth();
        screenSliding = false;
        currentState = MOSAIC;
        BeginMosaicEnterIntro();
    }
}

/* Start the leave fade-through only (after info out + shrink). */
static void BeginLeaveMosaicSlide(void) {
    sidebarExpandPending = false;
    sidebarOpen = false;
    sidebarClosing = false;
    sbWidthPhase = SB_WIDTH_IDLE;
    sbWidthRest = 0.0f;
    targetSidebarWidth = 0.0f;
    gearSpinAngle = 0.0f;
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_NONE;

    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }

    screenSliding = true;
    slideDirection = 1;
    slideOffset = -(float)GetScreenWidth();
    leaveT = 0.0f;
    leaveSwitched = false;
    leaveFadeInT = -1.0f;
}

/* Reverse of enter post-slide: info fade out → shrink → slide (no delay). */
static void RequestLeaveMosaic(void) {
    HideFlip_Finish();
    if (screenSliding || mosaicExitPhase != MOSAIC_EXIT_NONE) {
        return;
    }
    if (sidebarOpen || sidebarExpandPending || sidebarClosing
        || sbWidthPhase != SB_WIDTH_IDLE) {
        return;
    }

    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_INFO;
    InfoBar_Request(INFO_BAR_NONE);
}

static bool Home_InGame(void)
{
    if (live.parked) return false;
    if (currentState == EMBED && Embed_IsActive() && !Embed_IsParked()) return true;
    return Live_Busy();
}

static bool Home_KeyPressed(void)
{
    /* KEY_END is the pause/End menu only (pre-0f2efa5). Never treat it as Home,
     * even if this frame also reports KEY_HOME or a leftover USR2. */
    if (IsKeyPressed(KEY_END)) {
#ifndef _WIN32
        externalHomeSignal = 0;
#endif
        return false;
    }
#ifndef _WIN32
    if (externalMenuSignal)
        return false;
    if (externalHomeSignal) {
        externalHomeSignal = 0;
        return true;
    }
#endif
    return IsKeyPressed(KEY_HOME);
}

/* Top-level system select (NSO's main menu), not a system's game grid. */
static bool Home_AtMainMenu(void)
{
    if (currentState != SYSTEMS) return false;
    if (Home_InGame() || GameExitActive() || GameEnterActive() || isLaunching) return false;
    if (screenSliding || homeResumePending) return false;
    return true;
}

static void Home_DismissOverlays(void)
{
    if (liveConfirm) {
        liveConfirm = 0;
        liveConfirmT = 0.0f;
    }
    if (gridLifted) {
        if (gridLiftMoved && gridLiftFrom >= 0 && gridLiftFrom < ActiveGameCount())
            Grid_MoveLifted(gridLiftFrom);
        gridLifted = false;
        gridLiftMoved = false;
    }
    if (padOpen) PadUi_Close();
    if (GameSel_Busy()) GameSel_Cancel();
    gsOpen = false;
    if (scrapeBusy) ScrapeMenu_Cancel();
    if (detailsOpen) Details_Close();
    HideFlip_Finish();
    if (statusOpen) Status_Close();
    if (SortPanel_Active()) SortPanel_Close();
    sidebarExpandPending = false;
    sidebarClosing = false;
    sidebarOpen = false;
    sidebarPanelFocus = false;
    sbWidthPhase = SB_WIDTH_IDLE;
    {
        float rail = SidebarRailWidth();
        sidebarWidth = rail;
        targetSidebarWidth = rail;
    }
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    if (currentState == MOSAIC) InfoBar_Request(INFO_BAR_MOSAIC);
}

static void Home_RememberGrid(void)
{
    if (currentState == MOSAIC || currentState == LAUNCHING || currentState == EMBED || Home_InGame()) {
        homeRetSys = currentSystem;
        homeRetGame = (Home_InGame() && launchingGameIdx >= 0) ? launchingGameIdx : GameIdx;
        homeRetViewY = viewportY;
    }
}

static void Home_SaveReturn(void)
{
    if (homeReturn != HOME_RET_NONE) return;
    Home_RememberGrid();
    if (Home_InGame()) {
        homeReturn = HOME_RET_GAME;
        return;
    }
    if (currentState == SYSTEMS) { homeReturn = HOME_RET_SYSTEMS; return; }
    if (detailsOpen) { homeReturn = HOME_RET_DETAILS; return; }
    if (statusOpen) { homeReturn = HOME_RET_STATUS; return; }
    if (SortPanel_Active()) { homeReturn = HOME_RET_SORT; return; }
    if (gridLifted) { homeReturn = HOME_RET_LIFT; return; }
    if (sidebarOpen || sidebarExpandPending || sidebarClosing || sidebarPanelFocus
        || padOpen || gsOpen || GameSel_Busy() || scrapeBusy) {
        homeReturn = HOME_RET_SIDEBAR;
        homeRetSidebarItem = sidebarItem;
        homeRetSetRow = sidebarSetRow;
        homeRetPanelFocus = sidebarPanelFocus;
        homeRetPad = padOpen;
        homeRetGameSel = gsOpen || GameSel_Busy();
        return;
    }
    if (currentState == MOSAIC)
        homeReturn = HOME_RET_MOSAIC;
}

static void Home_PrepareGrid(int sys, int game, float viewY)
{
    if (sys >= 0 && sys < SYSTEM_COUNT) currentSystem = sys;
    System_Prepare(currentSystem);
    Hide_Resync(false);
    int n = ActiveGameCount();
    GameIdx = (game >= 0 && game < n) ? game : 0;
    launchingGameIdx = GameIdx;
    GridLayout g = GetGridLayout();
    viewportY = GridClampViewportY(&g, viewY, n);
    targetViewportY = viewportY;
    viewportSlideFromY = viewportY;
    viewportSlideT = 1.0f;
}

static void Home_UnloadGfx(void)
{
    if (homeUnderlay.id) { UnloadTexture(homeUnderlay); homeUnderlay = (Texture2D){ 0 }; }
    if (homeMenuRt.id) { UnloadRenderTexture(homeMenuRt); homeMenuRt = (RenderTexture2D){ 0 }; }
}

static void Home_CaptureUnderlay(void)
{
    Image img = { 0 };
#ifndef _WIN32
    unsigned long child = 0;
    if (Home_InGame()) {
        if (live.window) child = live.window;
        else if (Embed_IsExternal()) child = Embed_ExternalWindow();
    }
    if (child) {
        Display *dpy = XOpenDisplay(NULL);
        void *hostHandle = GetWindowHandle();
        Window host = hostHandle ? *(Window *)hostHandle : None;
        if (dpy && host != None) {
            XWindowAttributes ha;
            Window root = DefaultRootWindow(dpy), unused;
            int rx = 0, ry = 0;
            XErrorHandler prev = XSetErrorHandler(Embed_XErrorTrap);
            embedXErrorCode = 0;
            if (XGetWindowAttributes(dpy, host, &ha)
                && ha.width > 0 && ha.height > 0
                && XTranslateCoordinates(dpy, host, root, 0, 0, &rx, &ry, &unused)) {
                XImage *shot = XGetImage(dpy, root, rx, ry, (unsigned)ha.width, (unsigned)ha.height,
                                         AllPlanes, ZPixmap);
                XSync(dpy, False);
                if (shot && embedXErrorCode == 0) {
                    img = GenImageColor(ha.width, ha.height, BLACK);
                    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                    if (img.data) {
                        unsigned char *px = (unsigned char *)img.data;
                        for (int y = 0; y < ha.height; y++) {
                            for (int x = 0; x < ha.width; x++) {
                                unsigned long p = XGetPixel(shot, x, y);
                                size_t i = ((size_t)y * (size_t)ha.width + (size_t)x) * 4;
                                px[i + 0] = Embed_XChannel(p, shot->red_mask);
                                px[i + 1] = Embed_XChannel(p, shot->green_mask);
                                px[i + 2] = Embed_XChannel(p, shot->blue_mask);
                                px[i + 3] = 255;
                            }
                        }
                    }
                    XDestroyImage(shot);
                } else if (shot) {
                    XDestroyImage(shot);
                }
            }
            XSetErrorHandler(prev);
            XCloseDisplay(dpy);
        }
    }
#endif
    if (!img.data) img = LoadImageFromScreen();
    Home_UnloadGfx();
    if (img.data) {
        homeUnderlay = LoadTextureFromImage(img);
        if (homeUnderlay.id)
            SetTextureFilter(homeUnderlay, TEXTURE_FILTER_BILINEAR);
        UnloadImage(img);
    }
}

static void Home_EnsureMenuRt(void)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    /* twice the screen (supersampled: MSAA does not reach a texture), or the screen size when that fails */
    if (homeMenuRt.id && !(homeMenuRt.texture.width == sw * 2 && homeMenuRt.texture.height == sh * 2) &&
        !(homeMenuRt.texture.width == sw && homeMenuRt.texture.height == sh)) {
        UnloadRenderTexture(homeMenuRt);
        homeMenuRt = (RenderTexture2D){ 0 };
    }
    if (!homeMenuRt.id) homeMenuRt = LoadRenderTexture(sw * 2, sh * 2);
    if (!homeMenuRt.id) homeMenuRt = LoadRenderTexture(sw, sh);
    if (homeMenuRt.id) SetTextureFilter(homeMenuRt.texture, TEXTURE_FILTER_BILINEAR);
}

static void Home_DrawXFade(float menuAlpha)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    if (homeUnderlay.id) {
        DrawTexturePro(homeUnderlay,
                       (Rectangle){ 0, 0, (float)homeUnderlay.width, (float)homeUnderlay.height },
                       (Rectangle){ 0, 0, (float)sw, (float)sh },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    } else {
        ClearBackground(MENU_BG);
    }
    if (menuAlpha <= 0.0f) return;
    Home_EnsureMenuRt();
    if (!homeMenuRt.id) {
        DrawSystemMenu(0.0f);
        return;
    }
    BeginTextureMode(homeMenuRt);
    rlPushMatrix();
    rlScalef((float)homeMenuRt.texture.width / (float)sw, (float)homeMenuRt.texture.height / (float)sh, 1.0f);
    uiInRt = true;
    DrawSystemMenu(0.0f);
    uiInRt = false;
    rlPopMatrix();
    EndTextureMode();
    DrawTexturePro(homeMenuRt.texture,
                   (Rectangle){ 0, 0, (float)homeMenuRt.texture.width, -(float)homeMenuRt.texture.height },
                   (Rectangle){ 0, 0, (float)sw, (float)sh },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, menuAlpha));
}

static bool Home_XFadeActive(void) { return homeXFade != HOME_XFADE_NONE; }

static float Home_MenuAlpha(void)
{
    if (homeXFade == HOME_XFADE_IN) return homeXFadeT;
    if (homeXFade == HOME_XFADE_OUT) return 1.0f - homeXFadeT;
    return 1.0f;
}

static void Home_ParkAfterFrame(void)
{
    if (!homeUnmapAfterFrame) return;
    homeUnmapAfterFrame = false;
#ifndef _WIN32
    /* SIGUSR2 tells the launcher to stop the game only. SIGUSR1 is the
     * End key: pause and signal NSO to open the End menu. */
    if (live.external && NsoProcOk(live.pid)) kill(live.pid, SIGUSR2);
#endif
    if (live.window) Embed_UnmapWindow(live.window);
    if (Embed_IsExternal()) Embed_ExternalSetChildVisible(false);
    if (liveParking) Live_FinishPark();
}

static void Home_GoToMainMenu(void)
{
    Home_SaveReturn();
    if (currentState == SYSTEMS && !Home_InGame() && !Home_XFadeActive())
        return;
    Home_DismissOverlays();
    /* Snapshot the current screen (the live game, or mosaic/manage/End)
     * before anything is unmapped or redrawn. */
    Home_CaptureUnderlay();
    /* System tiles need their art; the games-grid covers do not — they are
     * loaded again when a system is entered (StartEnterMosaic). */
    MenuArts_Reload();
    if (frontendArtsParked) {
        frontendArtsParked = false;
        frontendKeepCover = -1;
    }
    CoverLoader_Stop();
    UnloadAllBoxarts();
    mosaicRevealWait = false;
    MosaicBlur_HoldEnd();
    if (Home_InGame()) {
        Live_BeginPark();
        homeUnmapAfterFrame = true; /* unmap only after the snapshot is on screen */
    }
    currentState = SYSTEMS;
    menuBarFocus = -1;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    introOpacity = 0.0f;
    introFrames = INTRO_FRAMES;
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    homeXFade = HOME_XFADE_IN;
    homeXFadeT = 0.0f;
}

static void Home_ApplyReturn(void)
{
    HomeReturn dest = homeReturn;
    homeReturn = HOME_RET_NONE;
    switch (dest) {
    case HOME_RET_SYSTEMS:
        break;
    case HOME_RET_MOSAIC:
    case HOME_RET_DETAILS:
    case HOME_RET_STATUS:
    case HOME_RET_SORT:
    case HOME_RET_LIFT:
    case HOME_RET_SIDEBAR:
        Home_PrepareGrid(homeRetSys, homeRetGame, homeRetViewY);
        if (frontendArtsParked) FrontendArts_Reload();
        MenuArts_Unload();
        mosaicIntroPhase = MOSAIC_INTRO_NONE;
        mosaicRevealWait = false;
        MosaicBlur_HoldEnd();
        currentState = MOSAIC;
        if (dest != HOME_RET_MOSAIC) homeReturn = dest;
        break;
    case HOME_RET_GAME:
        if (!live.parked) break;
        Home_PrepareGrid(live.sys, live.game, homeRetViewY);
        /* Resume behind the still-visible snapshot; no enter veil. */
        Live_Resume();
        homeResumeAfterFrame = true;
        break;
    default:
        break;
    }
}

static void Home_XFadeBeginOut(void)
{
    homeXFade = HOME_XFADE_OUT;
    homeXFadeT = 0.0f;
}

static void Home_XFadeStep(float dt)
{
    if (homeXFade == HOME_XFADE_IN) {
        homeXFadeT += dt / HOME_XFADE_SEC;
        if (homeXFadeT >= 1.0f) {
            homeXFadeT = 1.0f;
            homeXFade = HOME_XFADE_NONE;
            /* Keep the underlay: a later Home fades back to it. */
            if (homeMenuRt.id) {
                UnloadRenderTexture(homeMenuRt);
                homeMenuRt = (RenderTexture2D){ 0 };
            }
        }
    } else if (homeXFade == HOME_XFADE_OUT) {
        homeXFadeT += dt / HOME_XFADE_SEC;
        if (homeXFadeT >= 1.0f) {
            homeXFadeT = 1.0f;
            homeXFade = HOME_XFADE_NONE;
            /* Apply after this frame's snapshot has been swapped, so the
             * grid or the enter veil cannot flash over it. */
            homeApplyAfterFrame = true;
        }
    }
}

static void Home_ApplyDeferredOverlay(void)
{
    HomeReturn dest = homeReturn;
    if (dest != HOME_RET_DETAILS && dest != HOME_RET_STATUS && dest != HOME_RET_SORT
        && dest != HOME_RET_LIFT && dest != HOME_RET_SIDEBAR) return;
    if (currentState != MOSAIC || screenSliding || mosaicRevealWait) return;
    if (mosaicIntroPhase != MOSAIC_INTRO_NONE) return;
    if (Home_XFadeActive()) return;
    homeReturn = HOME_RET_NONE;
    switch (dest) {
    case HOME_RET_DETAILS: Details_Open(); break;
    case HOME_RET_STATUS: Status_Open(); break;
    case HOME_RET_SORT: SortPanel_Open(); break;
    case HOME_RET_LIFT:
        gridLifted = true;
        gridLiftFrom = GameIdx;
        gridLiftMoved = false;
        break;
    case HOME_RET_SIDEBAR:
        ExpandSidebarMenu();
        sidebarItem = homeRetSidebarItem;
        sidebarSetRow = homeRetSetRow;
        sidebarPanelFocus = homeRetPanelFocus;
        if (homeRetPad)
            PadUi_Open(PadUi_KindOf(currentSystem));
        if (homeRetGameSel) GameSel_Open();
        break;
    default: break;
    }
}

static void Home_Poll(void)
{
    if (Home_XFadeActive() || homeUnmapAfterFrame || homeResumeAfterFrame
        || homeApplyAfterFrame) return;
    if (!Home_KeyPressed()) return;
    if (GameExitActive() || GameEnterActive() || isLaunching || screenSliding) return;
    if (currentState == SPLASH) return;
    if (currentState != SYSTEMS && mosaicExitPhase != MOSAIC_EXIT_NONE) return;
    /* Home only with a game: in-game → systems menu; on the systems menu
     * with a game parked by Home → toggle back. Otherwise do nothing. */
    if (homeReturn == HOME_RET_GAME && Home_AtMainMenu() && live.parked) {
        Sfx_Play(SFX_CLICK);
        Home_XFadeBeginOut();
    } else if (Home_InGame()) {
        Sfx_Play(SFX_CLICK);
        Home_GoToMainMenu();
    }
}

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

/* The Suspend Menu -> Rewind half of the handoff: ZL / Backspace / the N64 Star button, pressed on the top
 * level of the open menu (never from CRT Geometry, port settings or the save slots), closes the menu like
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

/* A font file read from disk once; every glyph set of it is cut from this buffer (LoadFontFromMemory). */
#define FONT_NOTO "assets/fonts/NotoSansCJKkr-Regular.otf"
#define FONT_NERD "assets/fonts/SymbolsNerdFont-Regular.ttf"
typedef struct { unsigned char *data; int size; const char *ext; } FontFile;

static FontFile FontFile_Open(const char *rel)
{
    FontFile f = { 0 };
    f.data = LoadFileData(GetDataPath(rel), &f.size);
    f.ext = strrchr(rel, '.');
    return f;
}

static Font FontFile_Load(const FontFile *f, int size, const int *codepoints, int count)
{
    return f->data ? LoadFontFromMemory(f->ext, f->data, f->size, size, codepoints, count) : (Font){ 0 };
}

static void FontFile_Close(FontFile *f)
{
    UnloadFileData(f->data);
    f->data = NULL;
}

/* The Nerd Font glyph sets of the hints, favorites, rewind star, status bar and dock; font = the main text font. */
static void Fonts_LoadNerd(Font font)
{
    FontFile nerd = FontFile_Open(FONT_NERD);
    hintNerdLoaded = false;
    hintYNerdLoaded = false;
    hintXNerdLoaded = false;
    hintCNerdLoaded = false;
    hintNerdFont = (Font){ 0 };
    hintLetterFont = (Font){ 0 };
    if (nerd.data) {
        int nerdCps[2] = { HINT_NERD_CUP, HINT_NERD_CDOWN };
        hintNerdFont = FontFile_Load(&nerd, 36, nerdCps, 2);
        hintNerdLoaded = (hintNerdFont.texture.id != 0 && hintNerdFont.glyphCount >= 2);
        if (hintNerdLoaded) {
            SetTextureFilter(hintNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (hintNerdFont.texture.id) {
            UnloadFont(hintNerdFont);
            hintNerdFont = (Font){ 0 };
        }
        /* 🅐/🅑 are baked at 36 and drawn at baseSize (1:1). X/Y ink is
         * taller at the same font size, so load them at the size that
         * matches 🅐's ink height and draw 1:1 with the same filter. */
        {
            int letterCps[4] = { HINT_NERD_Y_CIRCLE, HINT_NERD_X_CIRCLE, HINT_NERD_CUP, HINT_NERD_CDOWN };
            int letterSize = 36;
            int aGi = GetGlyphIndex(font, 0x1F150);
            Font probe = FontFile_Load(&nerd, 36, letterCps, 2);
            if (probe.texture.id && probe.glyphCount >= 2 && aGi >= 0
                && font.recs != NULL && probe.recs != NULL
                && font.recs[aGi].height > 1.0f && probe.recs[0].height > 1.0f) {
                letterSize = (int)lroundf((float)font.baseSize
                    * font.recs[aGi].height / probe.recs[0].height);
                if (letterSize < 8) letterSize = 36;
            }
            if (probe.texture.id) UnloadFont(probe);
            hintLetterFont = FontFile_Load(&nerd, letterSize, letterCps, 4);
            if (hintLetterFont.texture.id != 0 && hintLetterFont.glyphCount >= 2) {
                int gi = GetGlyphIndex(hintLetterFont, HINT_NERD_Y_CIRCLE);
                hintYNerdLoaded = (gi >= 0 && hintLetterFont.glyphs[gi].value == HINT_NERD_Y_CIRCLE
                                   && hintLetterFont.recs[gi].width > 1.0f);
                gi = GetGlyphIndex(hintLetterFont, HINT_NERD_X_CIRCLE);
                hintXNerdLoaded = (gi >= 0 && hintLetterFont.glyphs[gi].value == HINT_NERD_X_CIRCLE
                                   && hintLetterFont.recs[gi].width > 1.0f);
                int cu = GetGlyphIndex(hintLetterFont, HINT_NERD_CUP), cd = GetGlyphIndex(hintLetterFont, HINT_NERD_CDOWN);
                hintCNerdLoaded = cu >= 0 && cd >= 0 && hintLetterFont.glyphs[cu].value == HINT_NERD_CUP
                                  && hintLetterFont.glyphs[cd].value == HINT_NERD_CDOWN
                                  && hintLetterFont.recs[cu].width > 1.0f && hintLetterFont.recs[cd].width > 1.0f;
                SetTextureFilter(hintLetterFont.texture, TEXTURE_FILTER_BILINEAR);
            } else if (hintLetterFont.texture.id) {
                UnloadFont(hintLetterFont);
                hintLetterFont = (Font){ 0 };
            }
        }
    }
    favNerdLoaded = false;
    favNerdFont = (Font){ 0 };
    if (nerd.data) {
        int favCps[3] = { FAV_HEART, FAV_HEART_O, HIDE_BLOCK };
        favNerdFont = FontFile_Load(&nerd, 64, favCps, 3);
        int starCp = 0xF005;   /* nf-fa-star: the N64 rewind captions' Star button */
        if (rwStarGlyphFont.texture.id) UnloadFont(rwStarGlyphFont);
        rwStarGlyphFont = FontFile_Load(&nerd, 48, &starCp, 1);
        if (rwStarGlyphFont.texture.id) SetTextureFilter(rwStarGlyphFont.texture, TEXTURE_FILTER_BILINEAR);
        Rewind_SetStarFont(rwStarGlyphFont);
        favNerdLoaded = (favNerdFont.texture.id != 0 && favNerdFont.glyphCount >= 2
                         && favNerdFont.recs[0].width > 1.0f && favNerdFont.recs[1].width > 1.0f);
        hideNerdLoaded = false;
        if (favNerdLoaded) {
            int gi = GetGlyphIndex(favNerdFont, HIDE_BLOCK);
            hideNerdLoaded = (gi >= 0 && favNerdFont.glyphs[gi].value == HIDE_BLOCK
                              && favNerdFont.recs[gi].width > 1.0f);
            SetTextureFilter(favNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (favNerdFont.texture.id) {
            UnloadFont(favNerdFont);
            favNerdFont = (Font){ 0 };
        }
    }
    statusNerdLoaded = false;
    statusNerdFont = (Font){ 0 };
    if (nerd.data) {
        int statusCps[] = {
            STATUS_NERD_WIFI, STATUS_NERD_WIFI_OFF, STATUS_NERD_WIFI_DISC,
            STATUS_NERD_BAT_FULL, STATUS_NERD_BAT_75, STATUS_NERD_BAT_50,
            STATUS_NERD_BAT_25, STATUS_NERD_BAT_0, STATUS_NERD_BOLT,
            STATUS_NERD_CIRCLE_PLUS
        };
        statusNerdFont = FontFile_Load(&nerd, 48, statusCps,
                                    (int)(sizeof(statusCps) / sizeof(statusCps[0])));
        statusNerdLoaded = (statusNerdFont.texture.id != 0
                            && statusNerdFont.glyphCount >= 1);
        if (statusNerdLoaded) {
            SetTextureFilter(statusNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (statusNerdFont.texture.id) {
            UnloadFont(statusNerdFont);
            statusNerdFont = (Font){ 0 };
        }
    }
    menuBarFontLoaded = false;
    menuBarFont = (Font){ 0 };
    if (nerd.data) {
        int barCps[MENU_BAR_ICON_COUNT] = { MENU_BAR_DOWNLOAD, MENU_BAR_CONTROLLERS, MENU_BAR_POWER };
        menuBarFont = FontFile_Load(&nerd, 128, barCps, MENU_BAR_ICON_COUNT);
        menuBarFontLoaded = (menuBarFont.texture.id != 0 && menuBarFont.glyphCount >= MENU_BAR_ICON_COUNT);
        for (int g = 0; menuBarFontLoaded && g < MENU_BAR_ICON_COUNT; g++)   /* a glyph the font lacks is blank */
            if (menuBarFont.recs[g].width < 1.0f) {
                TraceLog(LOG_WARNING, "NSO: %s has no glyph U+%X", FONT_NERD, barCps[g]);
                menuBarFontLoaded = false;
            }
        if (menuBarFontLoaded) {
            SetTextureFilter(menuBarFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (menuBarFont.texture.id) {
            UnloadFont(menuBarFont);
            menuBarFont = (Font){ 0 };
        }
    }
    FontFile_Close(&nerd);
}

/* Enter transition: the wordmark glyph (256 px) and the letters of "PC Ports" (160 px), large for a clean
 * downscale. Loaded the first time a system is opened, not at boot. */
static void EnterFonts_Load(void)
{
    static bool done;
    if (done) return;
    done = true;
    FontFile nerd = FontFile_Open(FONT_NERD), noto = FontFile_Open(FONT_NOTO);
    enterLogoOk = false;
    if (nerd.data) {
        int cps[1] = { ENTER_LOGO_CP };
        enterLogoFont = FontFile_Load(&nerd, 256, cps, 1);
        enterLogoOk = enterLogoFont.texture.id != 0 && enterLogoFont.glyphCount >= 1
                      && enterLogoFont.recs[0].width > 1.0f;
        if (enterLogoOk) SetTextureFilter(enterLogoFont.texture, TEXTURE_FILTER_BILINEAR);
    }
    int tcps[64], ntc = 0, cp;
    for (cp = 'A'; cp <= 'Z'; cp++) tcps[ntc++] = cp;
    for (cp = 'a'; cp <= 'z'; cp++) tcps[ntc++] = cp;
    for (cp = '0'; cp <= '9'; cp++) tcps[ntc++] = cp;
    tcps[ntc++] = ' ';
    enterTextFont = FontFile_Load(&noto, 160, tcps, ntc);
    enterTextOk = enterTextFont.texture.id != 0;
    if (enterTextOk) SetTextureFilter(enterTextFont.texture, TEXTURE_FILTER_BILINEAR);
    FontFile_Close(&nerd);
    FontFile_Close(&noto);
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
#endif
#ifdef NSO_RELEASE
    AssetPack_Install();
#endif
    if (!getenv("NSO_PERF_NOMSAA")) SetConfigFlags(FLAG_MSAA_4X_HINT);   /* tools/perfgate off-screen: software GL */
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "NSO");
    Window_EnsureOnScreen();
    N64Pad_CButtonsHook = Ctl_PadUsesCButtons;   /* pads get their mappings from ctl_ui.h (Ctl_Tick) */
    SetWindowTitle("NSO");
    SetTargetFPS(FPS);

    const char *base = GetBaseDirectory();
    if (NsoChdir(base) != 0) {
        perror("Failed to chdir to base directory");
    }
    NsoEnsureConfigDir();
    NsoEnsureShaderFile();
    PortGet_MoveOld();   /* ports/<System>/<id> or ports/<id> -> systems/<system>/<id> */
    Mk64_CopyOldSaves();   /* saves/n64/mk64 -> saves/n64/spaghettikart (a copy) */
    InitSystems();
    {
        char cfg[2112];
        Lang_ConfigPath(cfg, sizeof(cfg));
        Lang_Set(Lang_Load(cfg));
    }
    SysSettings_LoadAll();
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
            && !screenSliding && !gridHold && !GameExitActive() && !GameEnterActive();

        if (introFrames < INTRO_FRAMES) {
            introOpacity = 1.0f - ((float)introFrames / (float)INTRO_FRAMES);
            introFrames++;
        } else {
            introOpacity = 0.0f;
        }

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
                    if (n >= 0 && n < SYSTEM_COUNT) { menuBarFocus = -1; currentSystem = n; }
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

        {   /* Debug: NSO_OPEN_UPDATES=bar focuses the dock's download icon after the intro; 1 opens the Updates screen */
            static bool updAuto = false;
            const char *ou = getenv("NSO_OPEN_UPDATES");
            if (ou && ou[0] && !updAuto && currentState == SYSTEMS && introFrames >= INTRO_FRAMES) {
                updAuto = true;
                menuBarFocus = MENU_BAR_DL;
                if (strcmp(ou, "bar") != 0) Upd_Open();
            }
            /* NSO_OPEN_UPDATES=install: Update and Restart as soon as the update is found (the install test) */
            static bool updAutoInstall = false;
            if (ou && !strcmp(ou, "install") && updOpen && !updAutoInstall && updState == UPD_AVAILABLE) {
                updAutoInstall = true;
                Update_Install();
            }
        }

        /* Debug: NSO_AUTOSELECT=<system index> enters that system after 1.5s
         * (lets the splash be captured without a keyboard). */
        static bool autoSelected = false;
        const char *autoSel = getenv("NSO_AUTOSELECT");
        if (autoSel && !autoSelected && currentState == SYSTEMS && GetTime() > 1.5) {
            autoSelected = true;
            int idx = atoi(autoSel);
            if (idx >= 0 && idx < SYSTEM_COUNT) currentSystem = idx;
            Sfx_Play(SFX_CLICK);
            StartEnterMosaic();
        }

        /* Debug: NSO_AUTOLAUNCH=<seconds> (with NSO_AUTOSELECT) opens the grid's first game that long
         * after start, as A does (tools/perfgate: no key presses on the user's display). */
        static bool autoLaunched = false;
        const char *autoLaunch = getenv("NSO_AUTOLAUNCH");
        if (autoLaunch && !autoLaunched && currentState == MOSAIC && GetTime() > atof(autoLaunch)
            && ActiveGameCount() > 0 && GameIsLaunchable(&ActiveGames()[0])) {
            autoLaunched = true;
            GameIdx = 0;
            isLaunching = true;
            launchingGameIdx = GameIdx;
            currentState = LAUNCHING;
            GameEnter_Begin();
        }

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
                    char windowPath[1240];
                    unsigned long childWindow = 0;
                    if (GameMenuDirectory(menuDir, sizeof(menuDir), runningGame)) {
                        snprintf(windowPath, sizeof(windowPath), "%s/nso-menu-window", menuDir);
                        FILE *windowFile = fopen(windowPath, "rb");
                        if (windowFile) {
                            if (fscanf(windowFile, "%lu", &childWindow) != 1) childWindow = 0;
                            fclose(windowFile);
                        }
                        Rewind_Reset();   /* the window must be showing when its frame is captured */
                        Embed_UseMenuPadMap();   /* the hosted game's controller map drives this menu too */
                        if (Embed_StartExternal(menuDir, childWindow, runningGame->externalSlots)) {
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
        if (currentState != EMBED) PortGet_Poll();   /* a finished port install relists its folder: not on a game's frames */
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

        bool layoutLocked = screenSliding;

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
                if (UpdateMosaicItemScales(gameCount, dt, !sidebarOpen && !sidebarExpandPending)) {
                    mosaicIntroPhase = MOSAIC_INTRO_NONE;
                    if (!sidebarOpen && !sidebarExpandPending) {
                        InfoBar_Request(INFO_BAR_MOSAIC);
                    }
                }
            } else if (sidebarExpandPending) {
                /* Shrink selected first; only then open the full sidebar. */
                if (UpdateMosaicItemScales(gameCount, dt, false)) {
                    Sfx_Play(SFX_SIDE_ENTER);
                    ExpandSidebarMenu();
                }
            } else {
                /* Grow when rail-only; shrink while full sidebar is open / animating. */
                bool grow = !sidebarOpen && !sidebarExpandPending && !sidebarClosing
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
        if (GameEnterActive()) {
            GameEnter_Step(dt);
        } else if (GameExitActive()) {
            GameExit_Step(dt);
        } else if (currentState == EMBED && !Embed_Update(dt)) {
            const int externalResult = Embed_ExternalResult();
            if (externalResult != EMBED_EXTERNAL_NONE) {
                if (externalResult == EMBED_EXTERNAL_QUIT) {
                    /* To Game Selection (or Close Game): fade to black first; park only when covered. */
                    liveClosing = Embed_IsClosing();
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
                /* In-process module: fade to black, then park (or close) behind the grid. */
                liveClosing = Embed_IsClosing();
                Live_BeginPark();
                GameExit_Begin();
                overlayConsumedConfirm = true;   /* the Quit press must not relaunch */
            }
        } else if (currentState == EMBED && Embed_IsLeaving() && !GameExitActive()) {
            /* Start the black fade on the Quit/Close press, over the still-open menu. */
            liveClosing = Embed_IsClosing();
            Live_BeginPark();
            GameExit_Begin();
            overlayConsumedConfirm = true;
        }

        if (currentState == MOSAIC && SidebarMenuSettled()) {
            Sidebar_HandleInput(gpUp, gpDown, gpLeft, gpRight, gpConfirm, gpBack);
        }

        ScrapeMenu_Poll();
        Update_Poll();
        GameSel_Poll();
        Repo_Poll();
        if (!Live_Busy() && currentState != EMBED) Repo_Watch();   /* disk scan of every repo: not while a game plays */
        Details_Update(dt);
        Status_Update(dt);
        {   /* move-mode look: linear, picom default rates (see Details) */
            float st = dt * 1000.0f / DETAILS_FADE_DELTA_MS;
            if (gridLifted) liftT = fminf(1.0f, liftT + st * DETAILS_FADE_IN_STEP);
            else liftT = fmaxf(0.0f, liftT - st * DETAILS_FADE_OUT_STEP);
            float rs = dt / MOVE_RAIL_SLIDE_SEC;
            railSlideT = gridLifted ? fminf(1.0f, railSlideT + rs) : fmaxf(0.0f, railSlideT - rs);
        }

        /* A on an install notice builds that game (one press). Not while a
         * game, Details, a scrape or a slide owns input. */
        bool noticeTookInput = false;
        if (Repo_NoticeActionable() && !screenSliding && !isLaunching && !Live_Busy()
            && !detailsOpen && detailsT <= 0.0f && !scrapeBusy && !OverlayActive()
            && currentState != LAUNCHING && currentState != SPLASH && currentState != EMBED
            && (IsKeyPressed(KEY_A) || gpConfirm)) {
            Repo_Enqueue(repoNotice.repo, true);
            repoNotice.repo = -1;
            noticeTookInput = true;
        }

        if (!screenSliding && !noticeTookInput) {
            switch (currentState) {
                case SYSTEMS:
                    /* KEY_END leaves NSO only from this menu (not in-game). */
                    if (canNavigate && !Home_XFadeActive() && !Home_InGame()
                        && IsKeyPressed(KEY_END)) {
                        nsoQuit = true;
                        break;
                    }
                    if (updOpen) {
                        Upd_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                                  IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
                        break;
                    }
                    if (ctlOpen) {
                        Ctl_Input(IsKeyPressed(KEY_UP) || gpUp, IsKeyPressed(KEY_DOWN) || gpDown,
                                  IsKeyPressed(KEY_LEFT) || gpLeft, IsKeyPressed(KEY_RIGHT) || gpRight,
                                  IsKeyPressed(KEY_A) || gpConfirm, IsKeyPressed(KEY_B) || gpBack);
                        break;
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
                        break;
                    }
                    if (canNavigate && menuBarFocus < 0 && SYSTEM_COUNT > 1) {
                        if (IsKeyPressed(KEY_LEFT) || gpLeft) {
                            SelectSystem(-1);
                        }
                        if (IsKeyPressed(KEY_RIGHT) || gpRight) {
                            SelectSystem(1);
                        }
                    }
                    if (canNavigate && menuBarFocus >= 0) {
                        if ((IsKeyPressed(KEY_LEFT) || gpLeft) && menuBarFocus > 0) {
                            menuBarFocus--;
                            Sfx_Play(SFX_NAVIGATE);
                        }
                        if ((IsKeyPressed(KEY_RIGHT) || gpRight) && menuBarFocus < MENU_BAR_ICON_COUNT - 1) {
                            menuBarFocus++;
                            Sfx_Play(SFX_NAVIGATE);
                        }
                    }
                    if (canNavigate && (IsKeyPressed(KEY_DOWN) || gpDown) && menuBarFocus < 0) {
                        menuBarFocus = 0;
                        Sfx_Play(SFX_NAVIGATE);
                    }
                    if (canNavigate && (IsKeyPressed(KEY_UP) || gpUp) && menuBarFocus >= 0) {
                        menuBarFocus = -1;
                        Sfx_Play(SFX_NAVIGATE);
                    }

                    if (canNavigate && !overlayConsumedConfirm) {
                        bool ok = IsKeyPressed(KEY_A) || gpConfirm;
                        bool okBar = ok;
                        if (menuBarFocus == MENU_BAR_DL && okBar) {
                            Upd_Open();   /* the Updates screen (upd_ui.h) */
                            Sfx_Play(SFX_CLICK);
                        } else if (menuBarFocus == MENU_BAR_CTL && okBar) {
                            Ctl_Open();
                            Sfx_Play(SFX_CLICK);
                        } else if (menuBarFocus == MENU_BAR_PWR && okBar) {
                            powerDialogOpen = true;
                            powerDialogRow = 2;   /* Cancel */
                            Sfx_Play(SFX_CLICK);
                        } else if (menuBarFocus < 0 && ok) {
                            HomeAnim_Press();
                            Sfx_Play(SFX_CLICK);   /* the selection; the system's jingle follows the transition */
                            StartEnterMosaic();
                        }
                    }
                    break;

                case MOSAIC: {
                    /* Enter-games-menu animation (tile delay+grow after the
                     * slide): no games-menu input until it has finished. */
                    if (mosaicIntroPhase != MOSAIC_INTRO_NONE) break;
                    bool mosaicIdle = liveConfirm == 0 && !Live_Busy()
                        && !GameExitActive() && !GameEnterActive()
                        && !SortPanel_Active()
                        && !sidebarOpen && !sidebarExpandPending && !sidebarClosing
                        && sbWidthPhase == SB_WIDTH_IDLE && !gridLifted
                        && !statusOpen && statusT <= 0.0f
                        && !detailsOpen && detailsT <= 0.0f
                        && !HideFlip_Active();
                    SortY_Update(canNavigate && mosaicIdle,
                                 canNavigate && mosaicIdle && gameCount > 0 && GameIdx < gameCount);
                    if (liveConfirm != 0) {
                        Live_ConfirmInput(gpUp, gpDown, gpConfirm, gpBack);
                        break;
                    }
                    if (Live_Busy()) break;
                    if (GameExitActive() || GameEnterActive()) break;

                    if (SortPanel_Active()) {
                        SortPanel_Input(gpUp, gpDown, gpConfirm, gpBack);
                        break;
                    }

                    /* KEY_O only: shrink selection, then expand full menu (no Select). */
                    if (canNavigate && mosaicIdle && (IsKeyPressed(KEY_O) || padCLeft)) {
                        RequestSidebarExpand();
                        break;
                    }

                    if (sidebarOpen || sidebarExpandPending || sidebarClosing
                        || sbWidthPhase != SB_WIDTH_IDLE) {
                        break;
                    }

                    if (statusOpen || statusT > 0.0f) {
                        Status_HandleInput(gpUp, gpDown, gpBack, gpConfirm, gpLeft, gpRight);
                        break;
                    }

                    if (detailsOpen || detailsT > 0.0f) {
                        Details_HandleInput(gpConfirm, gpBack, gpLeft, gpRight, gpUp, gpDown);
                        break;
                    }

                    /* Move mode (Y tap): arrows move the lifted game; A confirms
                     * and saves, B puts it back where it was (no save); Y ignored. */
                    if (gridLifted) {
                        if (GameIdx >= gameCount) {
                            gridLifted = false;
                            gridLiftMoved = false;
                            break;
                        }
                        if (IsKeyPressed(KEY_A) || gpConfirm) {
                            gridLifted = false;
                            if (gridLiftMoved) { Order_SaveActive(); SortPanel_SetCustom(); }
                            gridLiftMoved = false;
                            break;
                        }
                        if (IsKeyPressed(KEY_B) || gpBack) {
                            /* Only the lifted game moved, so moving it back restores
                             * the order exactly. */
                            if (gridLiftFrom >= 0 && gridLiftFrom < gameCount) Grid_MoveLifted(gridLiftFrom);
                            gridLifted = false;
                            gridLiftMoved = false;
                            break;
                        }
                        int dir = GridNavPressed(gpLeft, gpRight, gpUp, gpDown);
                        if (dir >= 0) {
                            int next = GridNavigate(&grid, GameIdx, gameCount, (OrderNav)dir);
                            if (next != GameIdx) Sfx_Play(SFX_NAVIGATE);
                            Grid_MoveLifted(next);
                        }
                        break;
                    }

                    /* Keyboard Y / gamepad Y / C-Down: hold (SortY_Update)
                     * opens the sort panel; C-Right does not. */

                    /* S: port status overlay. */
                    if (canNavigate && !gridLifted && IsKeyPressed(KEY_S)) {
                        Status_Open();
                        break;
                    }

                    bool onGame = canNavigate && gameCount > 0 && GameIdx < gameCount;
                    /* Keyboard Y is SortY_Update (hold = sort, tap = Move). */

                    /* Keyboard X / gamepad X / C-Up: details panel. */
                    if (onGame && (IsKeyPressed(KEY_X) || padCUp || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X)))) {
                        Details_Open();
                        break;
                    }

                    if (gameCount > 0) {
                        int dir = GridNavPressed(gpLeft, gpRight, gpUp, gpDown);
                        if (dir >= 0) {
                            int next = GridNavigate(&grid, GameIdx, gameCount, (OrderNav)dir);
                            if (next != GameIdx) Sfx_Play(SFX_NAVIGATE);
                            GameIdx = next;
                        }
                    }

                    if (!overlayConsumedConfirm && liveConfirm == 0
                        && (IsKeyPressed(KEY_A) || gpConfirm)) {
                        if (gameCount > 0 && GameIdx < gameCount
                            && CoverReveal_OnConfirm(GameIdx)) {
                            /* First A on a scraped-but-unrevealed NEW tile
                             * only plays the flip; the next A opens the game. */
                        } else if (gameCount > 0 && GameIdx < gameCount) {
                            if (GameIsLaunchable(&ActiveGames()[GameIdx])) {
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
                            } else if (ActiveGames()[GameIdx].mednafen
                                       && ActiveGames()[GameIdx].mednafen[0]) {
                                NsoMednafenRecheck();
                                if (!NsoBundledMednafen()) {
                                    Sfx_Play(SFX_CLICK);
                                    LaunchMsg_Show(S_NO_MEDNAFEN);
                                }
                            }
                        }
                    }

                    if (canNavigate && (IsKeyPressed(KEY_B) || gpBack)) {
                        RequestLeaveMosaic();
                    }
                    break;
                }

                case LAUNCHING:
                case SPLASH:
                case EMBED:   /* embed.h reads its own input */
                    break;
            }
        }

        SortPanel_Play(Live_Busy() || currentState == EMBED);

        if (!screenSliding) UpdateSplash(dt);

        /* While a child (Mednafen / reparented port) owns the screen, do not keep
         * redrawing the 4x-MSAA 1920x1080 grid under it. Poll End / exit only. */
        static bool frontendIdleBlanked = false;
        /* A Home trip sets SYSTEMS / xfade / unmap-after-frame while the
         * child is still Live_Busy(); those frames must keep drawing and
         * reach Home_ParkAfterFrame. Skipping them latched the Home action
         * until End (or another wakeup) left this idle path. */
        bool gameOwnsScreen = Live_Busy() && currentState != EMBED
            && !GameExitActive() && !GameEnterActive() && !externalResumeAfterFrame && !externalQuitting
            && !isLaunching
            && !Home_XFadeActive() && !homeUnmapAfterFrame && !homeResumeAfterFrame
            && !homeApplyAfterFrame;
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
            continue;
        }
        frontendIdleBlanked = false;
#endif

        BeginDrawing();

        if (screenSliding) {
            SlideEffect(Mosaicbg, font);
        } else if (currentState == SYSTEMS) {
            if (Home_XFadeActive() || homeApplyAfterFrame || homeResumeAfterFrame) {
                Home_DrawXFade(Home_XFadeActive() ? Home_MenuAlpha() : 0.0f);
            } else {
                DrawSystemMenu(0.0f);
                if (introOpacity > 0.0f) {
                    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(),
                                  Fade(BLACK, introOpacity));
                }
            }
        } else if (currentState == SPLASH) {
            DrawEnterTransition();
        } else if (currentState == EMBED) {
            const char *const text[EMBED_TXT_COUNT] = { T(S_EMB_CONTINUE), T(S_EMB_LOAD), T(S_EMB_SAVE),
                T(S_EMB_RESTART), T(S_EMB_CRT), T(Embed_PortsetTitle()), T(S_EMB_QUIT), T(S_EMB_CLOSE), T(S_EMB_SLOT), T(S_EMB_NODATA), T(S_EMB_DATE),
                T(S_EMB_LOADING),
                T(S_CRT_GAMMA), T(S_CRT_MGAMMA), T(S_CRT_OVERSCAN), T(S_CRT_SAT), T(S_CRT_CURV), T(S_CRT_DIST),
                T(S_CRT_ANGLE), T(S_CRT_ASPECT), T(S_CRT_CORNER), T(S_CRT_CSMOOTH), T(S_CRT_HALATION),
                T(S_CRT_FILMIC), T(S_CRT_RESET) };
            if (Embed_MenuOpacity() > 0.0f) EnsureBlurResources(GetScreenWidth(), GetScreenHeight());
            if (Rewind_IsLocal() && Rewind_HidesGame()) ClearBackground(BLACK);   /* the rewind screen draws it */
            else Embed_Draw(font, ActiveEmbedScreen(), text, blurShaderOk ? blurShader : (Shader){ 0 }, blurDirLoc);
            if (Rewind_IsLocal() && Embed_MenuOpacity() <= 0.0f)
                Rewind_Draw(font, T(S_RW_SUSPEND), T(S_RW_REWIND), T(S_RW_SELECT), T(S_RW_APPLY), T(S_RW_BACK));
            DrawInfoBarEx(font, (Embed_CrtOpen() || Embed_PortSetOpen()) ? T(S_EMB_CRT_INFO) : T(S_SIDEBAR_INFO), Embed_MenuOpacity(), 0.0f);
            if (gameExitPhase == GAME_EXIT_FADE || gameExitPhase == GAME_EXIT_CLOSE)
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, gameExitT));
            if (gameEnterPhase == GAME_ENTER_START || gameEnterPhase == GAME_ENTER_FADE) {
                float a = (gameEnterPhase == GAME_ENTER_START) ? 1.0f : (1.0f - gameEnterT);
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, a));
            }
        } else if (currentState == MOSAIC || currentState == LAUNCHING) {
            if (homeResumeAfterFrame && homeUnderlay.id) {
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

        if (Live_Busy() && currentState != EMBED && !GameExitActive() && !externalResumeAfterFrame && !externalQuitting) {
            DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), BLACK);
            if (Rewind_Session())
                Rewind_Draw(font, T(S_RW_SUSPEND), T(S_RW_REWIND), T(S_RW_SELECT), T(S_RW_APPLY), T(S_RW_BACK));
        } else if (!isLaunching && currentState != EMBED) {
            Repo_NoticeDraw(font);
            PadNotice_Draw(font);
        }

        {
            const char *shot = getenv("NSO_SCREENSHOT");
            if (shot && shot[0] && currentState == SYSTEMS && introFrames >= INTRO_FRAMES
                && (menuBarFocus == 0 || getenv("NSO_HOME_FOCUS")
                    || (getenv("NSO_OPEN_CONTROLLERS") && menuBarFocus == MENU_BAR_CTL))) {
                static int shotFrames = 0;
                shotFrames++;
                if (ctlOpen && ctlView == CTL_VIEW_BT) Ctl_BtPoll();
                /* NSO_SCREENSHOT_FRAMES=<n>: after n frames instead (n=4: a screen mid-way through opening) */
                const char *sfr = getenv("NSO_SCREENSHOT_FRAMES");
                int shotAt = sfr && atoi(sfr) > 0 ? atoi(sfr)
                           : ctlOpen && ctlView == CTL_VIEW_BT ? 8 * FPS
                           : (ctlOpen || getenv("NSO_OPEN_UPDATES") || getenv("NSO_HOME_FOCUS")) ? 2 * FPS : 2;
                if (shotFrames >= shotAt) {   /* a full frame is in the back buffer */
                    rlDrawRenderBatchActive();   /* what is still batched (after an offscreen pass) */
                    TakeScreenshot(shot);
                    nsoQuit = true;
                }
            }
        }

        EndDrawing();

        if (!lateInitDone) {
            lateInitDone = true;
            /* CRT Geometry for the games NSO draws itself (embedded, rewind): built once, before any game */
            if (!CrtGeom_Load(GetDataPath("shaders/crtgeom.glsl"))) fprintf(stderr, "NSO: CRT Geometry shader unavailable\n");
            Sfx_Init();   /* silent until now: Sfx_Play ignores sounds that are not loaded */
        }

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
        if (homeApplyAfterFrame) {
            homeApplyAfterFrame = false;
            Home_ApplyReturn();
            if (liveShowAfterFrame) {
                Embed_ShowExternalWindow(live.window);
                liveShowAfterFrame = false;
            }
            if (!homeResumeAfterFrame) Home_UnloadGfx();
        }
        if (homeResumeAfterFrame) {
            homeResumeAfterFrame = false;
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
        if (externalResumeAfterFrame) {
            Embed_ExternalSetChildVisible(true);
            Embed_Stop();
            externalResumeAfterFrame = false;
        }
    }

    GameEnter_Reset();
    GameExit_Reset();
    if (live.parked || Embed_IsActive() || NsoProcOk(gamePid)) Live_Close();
    else Embed_Stop();
    CoverLoader_Stop();
    CoverSize_Stop();
    if (NsoProcOk(repoProc)) NsoSpawnKill(repoProc);
    if (GameSel_Busy()) GameSel_Cancel();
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
    UnloadSystems();
    Sfx_Shutdown();
    CloseWindow();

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
