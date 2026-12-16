/* lang.h - UI strings (English default, Portuguese pt-BR) + language config.
 * No raylib: unit-tested in lang_test.c. T(id) returns the active language's
 * string; NsoMsg keeps a status as (id, args) so it re-renders when the
 * language changes at runtime. */
#ifndef NSO_LANG_H
#define NSO_LANG_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

typedef enum { LANG_EN = 0, LANG_PT, LANG_COUNT } NsoLang;

typedef enum {
    S_RAW = 0,                 /* NsoMsg only: show arg verbatim */
    S_MOSAIC_INFO, S_SIDEBAR_INFO, S_INFO_CANCEL, S_MANAGE_INFO, S_MOVE_INFO,
    /* scraping */
    S_SCRAPE_DONE, S_SCRAPE_DONE_MISSED, S_SCRAPE_NO_SOURCE, S_SCRAPE_DOWNLOAD_FAILED,
    S_SCRAPE_INDEX, S_SCRAPE_NO_CURL, S_SCRAPE_CANCELLED, S_SCRAPE_INDEX_TOO_LARGE,
    S_SCRAPE_NO_INDEX,
    /* gear screen */
    S_MANAGE_COVERS, S_MANAGE_MISSING, S_MANAGE_REPLACE, S_MANAGE_REPOS, S_MANAGE_NO_REPOS,
    S_MANAGE_ALL_SYSTEM, S_MANAGE_ALL, S_MANAGE_QUEUED_N, S_MANAGE_SETTINGS, S_MANAGE_LANGUAGE,
    S_LANG_NAME,
    /* repositories */
    S_REPO_NOT_CLONED, S_REPO_LOCAL_COPY, S_REPO_LOCAL_READY, S_REPO_LOCAL_UNBUILT,
    S_REPO_NOT_BUILT, S_REPO_ROM_NEEDED, S_REPO_READY, S_REPO_UP_TO_DATE, S_REPO_MISSING_DEPS,
    S_REPO_CLONING, S_REPO_CLONE_FAILED, S_REPO_CHECKING, S_REPO_FETCH_FAILED,
    S_REPO_BAD_CHECKOUT, S_REPO_NO_UPSTREAM, S_REPO_UPDATING, S_REPO_UPDATE_FAILED,
    S_REPO_SUBMODULE_FAILED, S_REPO_BUILDING, S_REPO_BUILD_FAILED, S_REPO_BUILD_NO_BINARY,
    S_REPO_DOWNLOAD_FAILED, S_REPO_NO_SH, S_REPO_FAILED, S_REPO_QUEUED, S_REPO_START_FAILED,
    /* install watch (notice, gear row, Details button) */
    S_REPO_INSTALLABLE, S_NOTE_INSTALL, S_NOTE_ROM, S_NOTE_INSTALLED, S_DET_INSTALL,
    /* details panel (grid X) */
    S_DET_SYSTEM, S_DET_SOURCE, S_DET_STATUS,
    S_DET_INSTALLED, S_DET_NOT_INSTALLED, S_DET_UNAVAILABLE, S_DET_INFO, S_DET_INFO_HIDDEN,
    S_DET_VERSION,
    /* in-system sidebar (grid B/O menu) and its Settings panel */
    S_SB_SINGLE, S_SB_TOGETHER, S_SB_ONLINE, S_SB_SETTINGS, S_COMING_SOON,
    S_SET_VERSIONS, S_SET_VER_NA, S_SET_VER_NA_EU, S_SET_RUMBLE, S_SET_ENABLED,
    S_SET_CONTROLS, S_SET_SHOW, S_SET_SCREEN, S_SET_43, S_SET_PIXEL, S_SET_CRT, S_SET_SCANLINES, S_SET_CRTGEOM, S_SET_SCALE, S_SET_SCALE_OFF, S_SET_SCALE_ORIG, S_SET_CTRL_DISPLAY,
    /* sort panel (grid T) */ S_SORT_HEAD, S_SORT_CUSTOM, S_SORT_TITLE, S_SORT_RELEASE, S_SORT_PLAYED, S_SORT_TIME,
    S_SORT_FILTER, S_SORT_FAVORITES, S_SORT_HIDDEN,
    /* "Select games" (Settings > Image scraping, gamesel_ui.h) */
    S_GS_SELECT, S_GS_START, S_GS_NO_ROMS, S_GS_HINT, S_GS_HINT_RUN, S_GS_INSTALLER, S_GS_INSTALLED,
    S_GS_QUEUED, S_GS_DOWNLOADING, S_GS_WAIT_BUILD, S_GS_BUILDING, S_GS_COVER, S_GS_READY,
    S_GS_NO_INSTALLER, S_GS_FAILED, S_GS_CANCELLED, S_GS_DONE,
    S_GS_FILTER_ALL, S_GS_FILTER_USA, S_GS_FILTER_JP,
    /* Sort menu > Hide unplayable, and the grid when nothing is playable */
    S_SET_HIDE, S_NO_PLAYABLE, S_NO_FAVORITES, S_NO_HIDDEN,
    /* Settings > Controller (padmap.h, padui.h); S_PC_UP.. are the button names; padui.h orders them per system */
    S_PC_HEAD, S_PC_ENTRY, S_PC_UP, S_PC_DOWN, S_PC_LEFT, S_PC_RIGHT, S_PC_SELECT, S_PC_START, S_PC_B, S_PC_A,
    S_PC_ENTRY_SNES, S_PC_X, S_PC_Y, S_PC_L, S_PC_R, S_PC_ZL, S_PC_ZR,
    S_PC_ENTRY_N64, S_PC_DP_UP, S_PC_DP_DOWN, S_PC_DP_LEFT, S_PC_DP_RIGHT, S_PC_ST_UP, S_PC_ST_DOWN, S_PC_ST_LEFT, S_PC_ST_RIGHT,
    S_PC_Z, S_PC_C_UP, S_PC_C_DOWN, S_PC_C_LEFT, S_PC_C_RIGHT,
    S_PC_ENTRY_GC, S_PC_L_ANALOG, S_PC_R_ANALOG, S_PC_CS_UP, S_PC_CS_DOWN, S_PC_CS_LEFT, S_PC_CS_RIGHT,
    S_PC_PRESS, S_PC_SKIP, S_PC_BAR, S_PC_BAR_MAP,
    /* Suspend Menu > Controller (padgame_ui.h) */ S_PG_TITLE, S_PG_SELECT, S_PG_PRESS, S_PG_BAR, S_PG_BAR_TURBO, S_PG_TURBO,
    /* embedded game pause menu (embed.h) */
    S_EMB_CONTINUE, S_EMB_LOAD, S_EMB_SAVE, S_EMB_RESTART, S_EMB_QUIT, S_EMB_CLOSE,
    S_EMB_SLOT, S_EMB_NODATA, S_EMB_DATE, S_EMB_LOADING,
    /* CRT Effect fine settings: the pause menu's item and its sub-screen (embed.h); the twelve labels
     * follow crtparams.h's CRTP_* order */
    S_EMB_CRT,
    S_CRT_GAMMA, S_CRT_MGAMMA, S_CRT_OVERSCAN, S_CRT_SAT, S_CRT_CURV, S_CRT_DIST, S_CRT_ANGLE, S_CRT_ASPECT,
    S_CRT_CORNER, S_CRT_CSMOOTH, S_CRT_HALATION, S_CRT_FILMIC,
    S_CRT_RESET, S_EMB_CRT_INFO, S_EMB_CRT_NEXT,
    S_EMB_PORTSET,
    /* per-port settings page (portset.h), currently Starship only */
    S_PORTSET_ON, S_PORTSET_OFF,
    S_PORTSET_GFX, S_PORTSET_GAMEPLAY, S_PORTSET_FIXES, S_PORTSET_RESTO, S_PORTSET_HUD,
    S_PORTSET_CHEATS, S_PORTSET_DEV,
    S_PORTSET_FPS, S_PORTSET_FPS_ORIG, S_PORTSET_FPS_30, S_PORTSET_FPS_60, S_PORTSET_FPS_120,
    S_PORTSET_FPS_144, S_PORTSET_FPS_165, S_PORTSET_FPS_240, S_PORTSET_FPS_360,
    S_PORTSET_MSAA, S_PORTSET_IRES, S_PORTSET_ADV, S_PORTSET_FORCE_AR,
    S_PORTSET_ASP_OFF, S_PORTSET_ASP_CUSTOM, S_PORTSET_ASP_43, S_PORTSET_ASP_169,
    S_PORTSET_ASP_53, S_PORTSET_ASP_1610, S_PORTSET_ASP_219,
    S_PORTSET_AR_X, S_PORTSET_AR_Y, S_PORTSET_VRES, S_PORTSET_VPIX, S_PORTSET_PP,
    S_PORTSET_ISCALE, S_PORTSET_IFIT, S_PORTSET_IBOUND,
    S_PORTSET_FILTER, S_PORTSET_FILT_3P, S_PORTSET_FILT_LIN, S_PORTSET_FILT_NONE,
    S_PORTSET_HUDPOINT, S_PORTSET_ALTASSETS, S_PORTSET_NOSTAR, S_PORTSET_NOGAMMA,
    S_PORTSET_NOLOD, S_PORTSET_FACES, S_PORTSET_REDRADIO, S_PORTSET_COCKPIT,
    S_PORTSET_MACBETH, S_PORTSET_SZACTOR,
    S_PORTSET_SZMISSILE, S_PORTSET_BETABOMB, S_PORTSET_BETACOIN, S_PORTSET_BETAGAUGE,
    S_PORTSET_RADIO, S_PORTSET_RADIO_ORIG, S_PORTSET_RADIO_EXPAND,
    S_PORTSET_HUDAR, S_PORTSET_HUD_EXPAND, S_PORTSET_HUDX, S_PORTSET_HUDY,
    S_PORTSET_ILIVES, S_PORTSET_INVINC, S_PORTSET_UWINGS, S_PORTSET_IBOMBS, S_PORTSET_IBOOST,
    S_PORTSET_HYPER, S_PORTSET_LASER, S_PORTSET_RAPID, S_PORTSET_LCHARGE, S_PORTSET_SELFDE,
    S_PORTSET_FALCO, S_PORTSET_SLIPPY, S_PORTSET_PEPPY, S_PORTSET_SCOREED, S_PORTSET_SCORE,
    S_PORTSET_LEVSEL, S_PORTSET_SKIPBR, S_PORTSET_EXPERT, S_PORTSET_JUKEBOX,
    /* SpaghettiKart settings page */
    S_EMB_PORTSET_SK, S_PORTSET_NOCULL, S_PORTSET_FARFRUST, S_PORTSET_STARTUP,
    S_PORTSET_START_BOTH, S_PORTSET_START_AUTH, S_PORTSET_START_MENU, S_PORTSET_START_MAIN,
    S_PORTSET_PAKSCREEN, S_PORTSET_HARDCPU, S_PORTSET_NORUBBER, S_PORTSET_CUSTOMCC,
    S_PORTSET_CCVAL, S_PORTSET_LOOKBACK, S_PORTSET_MPNOCUTS, S_PORTSET_UNIQUECHAR,
    S_PORTSET_NOITEMBOX, S_PORTSET_MARTY, S_PORTSET_BOMBCHASE, S_PORTSET_GOFISH, S_PORTSET_TRAINS,
    S_PORTSET_CARRIAGES, S_PORTSET_TENDER, S_PORTSET_TRUCKS, S_PORTSET_BUSES, S_PORTSET_TANKERS,
    S_PORTSET_CARS, S_PORTSET_SHELLS, S_PORTSET_FIXVIS, S_PORTSET_SPEEDO, S_PORTSET_SKVER,
    S_PORTSET_PORTRAITS, S_PORTSET_MOONJUMP, S_PORTSET_NOWALL, S_PORTSET_MINH, S_PORTSET_DEBUG,
    S_PORTSET_GAMEFPS,
    /* sm64ex settings page */
    S_EMB_PORTSET_SM64, S_PORTSET_AUDIO, S_PORTSET_VOL_MASTER, S_PORTSET_VOL_MUSIC,
    S_PORTSET_VOL_SFX, S_PORTSET_VOL_ENV, S_PORTSET_SKIPINTRO,
    /* 2 Ship 2 Harkinian settings page */
    S_EMB_PORTSET_MM, S_PORTSET_MM_FILESEL, S_PORTSET_MM_INTROSEQ, S_PORTSET_MM_FASTTEXT, S_PORTSET_MM_PUTAWAY, S_PORTSET_MM_DPAD, S_PORTSET_MM_AUTOSAVE, S_PORTSET_MM_AUTOSAVEMIN, S_PORTSET_MM_KAFEI, S_PORTSET_MM_MASKS, S_PORTSET_MM_FDANY, S_PORTSET_MM_BUNNY, S_PORTSET_MM_SWIM, S_PORTSET_MM_IHEALTH, S_PORTSET_MM_IMAGIC, S_PORTSET_MM_IRUPEES, S_PORTSET_MM_ICONSUM, S_PORTSET_MM_ELEGY,
    /* game rewind caption bar (rewind.h) */
    S_RW_REWIND, S_RW_FF, S_RW_SUSPEND, S_RW_APPLY, S_RW_BACK, S_RW_SELECT,
    /* N64 controller connect pop-up */
    S_PAD_CONTROLLER, S_PAD_CONNECTED, S_PAD_CONNECTED_PLAYER,
    S_PAD_DISCONNECTED, S_PAD_DISCONNECTED_PLAYER,
    /* keep-alive: a game left running; confirm before closing it for another */
    S_LIVE_CLOSE,   /* "Close %s?" / "Fechar %s?" */
    S_LIVE_YES,
    S_LIVE_NO,
    /* main-menu power dialog */
    S_PWR_SHUTDOWN, S_PWR_CLOSE, S_PWR_CANCEL,
    /* main-menu dock labels (focused bar icon) */
    S_BAR_DOWNLOADS, S_BAR_SHUTDOWN, S_BAR_CONTROLLERS,
    /* Downloads screen (downloads_ui.h) */
    S_DL_DOWNLOAD, S_DL_ST_SYSTEM, S_DL_ST_GAME, S_DL_DONE, S_DL_FAILED, S_DL_GAME_DONE, S_DL_EMPTY,
    S_DL_G_WAIT, S_DL_G_BUILDING, S_DL_G_READY, S_DL_G_INSTALLED, S_DL_G_NO_ROM, S_DL_G_FAILED,
    /* Controllers screen (ctrl.h) */
    S_CTL_TITLE, S_CTL_KEYBOARD, S_CTL_GRIP, S_CTL_SEARCH, S_CTL_MAPPING,
    S_CTL_GRIP_PROMPT, S_CTL_GRIP_DONE, S_CTL_BT_SCANNING, S_CTL_BT_NONE, S_CTL_BT_MISSING,
    S_CTL_BT_PAIRING, S_CTL_BT_TRUSTING, S_CTL_BT_CONNECTING, S_CTL_BT_OK, S_CTL_BT_FAIL,
    S_CTL_BT_PAIRED, S_CTL_BT_SAVED, S_CTL_BT_CONNECTED, S_CTL_MAP_CONTROLLER,
    S_CTL_BT_REMOVE, S_CTL_BT_REMOVE_ASK, S_CTL_BT_REMOVING, S_CTL_BT_REMOVED, S_CTL_BT_REMOVE_FAIL,
    S_CTL_SEC_CONSOLE, S_CTL_SEC_PADS,
    S_CTL_TEACH, S_CTL_TEACH_PRESS, S_CTL_TEACH_HINT, S_CTL_TEACH_DONE,
    S_CTL_TEACH_SET, S_CTL_TEACH_DEFAULT, S_CTL_BACK, S_CTL_OK,
    /* status + scraper menu (grid S): tabs, legend, emulated-tab extras */
    S_TAB_PORTS, S_TAB_DECOMPS, S_TAB_EMU, S_TAB_STATS,
    S_TAB_PLACEHOLDER, S_STATUS_LEGEND, S_STATUS_LEGEND_SCRAPER, S_EMU_NO_ROMS, S_EMU_CHOOSE,
    S_STATUS_LEGEND_PORTS, S_PORTS_NONE,
    S_STATUS_LEGEND_PORTS_GET, S_PORT_NOT_READY, S_PORT_GETTING, S_PORT_READY, S_PORT_FAILED, S_PORT_NEEDS_ROM,
    S_PORT_BUILD_NEEDS_ROM, S_PORT_MISSING, S_PORT_BUILD_FAILED,

    S_EMU_DOWNLOAD_ALL, S_EMU_START_COVERS, S_SCRAPE_NO_ART,
    S_UPD_AVAILABLE, S_UPD_INSTALLING, S_UPD_FAILED,
    /* the Updates screen (Downloads button) */
    S_UPD_BADGE, S_UPD_TITLE, S_UPD_SEC_VERSION, S_UPD_SEC_NEWS, S_UPD_INSTALLED, S_UPD_LATEST,
    S_UPD_ST_CHECKING, S_UPD_ST_LATEST, S_UPD_ST_OFFLINE, S_UPD_ST_OFFLINE_HINT, S_UPD_ST_AVAILABLE,
    S_UPD_ST_DOWNLOADING, S_UPD_ST_VERIFYING, S_UPD_ST_APPLYING, S_UPD_ST_RESTARTING, S_UPD_ST_FAILED,
    S_UPD_RESTART, S_UPD_RESTART_NOW, S_UPD_ROW_UPDATE, S_UPD_ROW_CHECK, S_UPD_MORE, S_UPD_NO_NOTES,
    S_UPD_NOTES_LATER, S_UPD_DEV, S_UPD_KEEP, S_UPD_NEW, S_UPD_CURRENT,
    S_SCRAPE_STEP_DATES, S_SCRAPE_STEP_INDEX,
    S_COUNT
} StrId;

typedef struct { int id; int n; char arg[160]; } NsoMsg;   /* id < 0 = empty */

extern const char *const nso_strings[LANG_COUNT][S_COUNT];

void Lang_Set(NsoLang lang);
NsoLang Lang_Get(void);
const char *T(StrId id);
int Repo_LocalState(bool cloned, bool rom, bool built, bool ready, bool exitready);
int Repo_ListForSystem(const char *system, int *idx, int max);
bool Repo_ExitReady(int code);
const char *Repo_ExitStr(int code);
int Repo_StatusKey(const char *key);
int Repo_Transition(bool is_new, StrId from, StrId to);
bool Repo_CanInstall(StrId status, int code);
NsoLang Lang_Parse(const char *text);
NsoLang Lang_Load(const char *path);
bool Lang_Save(const char *path, NsoLang lang);   /* keeps the file's other keys */

/* The config is "key=value" lines (the root nso.cfg; with a layout, the per-system and
 * per-game files). Cfg_Get copies key's value (false if
 * absent); Cfg_Put writes text with key set (replaced in place or appended),
 * keeping every other line (false if out is too small). Cfg_SaveKey does a
 * read-modify-write of the file. */
bool Cfg_Get(const char *text, const char *key, char *dst, size_t n);
bool Cfg_Put(const char *text, const char *key, const char *value, char *out, size_t n);
bool Cfg_Remove(const char *text, const char *key, char *out, size_t n);
bool Cfg_SaveKey(const char *path, const char *key, const char *value);
/* An on / off switch's config value: "1" / "0"; parse treats anything but "1" as off. */
static inline const char *Cfg_FlagValue(bool on) { return on ? "1" : "0"; }
static inline bool Cfg_FlagParse(const char *value) { return value && strcmp(value, "1") == 0; }
/* Whole-file helpers (no size limit). Cfg_ReadAll: malloc'd text, "" if the file is missing
 * (NULL only when out of memory). Cfg_SetKey: *text with key set, or removed when value is
 * NULL (reallocated). */
char *Cfg_ReadAll(const char *path);
bool Cfg_WriteAll(const char *path, const char *text);
bool Cfg_SetKey(char **text, const char *key, const char *value);

/* The config layout, registered by main.c with the catalog (Cfg_SetLayout): without it the
 * whole config is one file, the root nso.cfg. With it a key's owner is the game's folder
 * ("<sys>.game.<slug>.*", "crteffect.<sys>.<slug>") or systems/<sys>/config/ ("<sys>.*");
 * everything else (ctrl.*, language, keys of gone systems) stays in the global file.
 * Reads of the global path merge every owner file into one text; writes route each line to
 * its owner. Owner and file-list paths are absolute. Callers that pass another path (the
 * tests) always see that file untouched. */
typedef void (*Cfg_FileEach)(const char *path, void *u);
void Cfg_SetLayout(const char *globalPath,
                   const char *(*ownerOf)(const char *key, char *out, size_t n),
                   void (*eachFile)(Cfg_FileEach each, void *u));
/* The owner file of a key (absolute); false = the global file. */
bool Cfg_OwnerPath(const char *key, char *out, size_t n);

/* NES/SNES Game Screen: "<id>.pixel" and "<id>.scanlines" (0/1), default both
 * on. "<id>.screen_ver" = "2" means the one-time reset has been applied
 * (both toggles forced on, leftover "<id>.screen" dropped) and later user
 * choices are kept. Cfg_RetroScreenLoad returns true when that stamp is
 * still needed (*pixel and *scanlines are then both true, ignoring old
 * values). Cfg_RetroScreenStamp writes ON+ON, the marker, and drops
 * "<id>.screen". */
#define NSO_RETRO_SCREEN_VER "2"
bool Cfg_RetroScreenLoad(const char *text, const char *id, bool *pixel, bool *scanlines);
bool Cfg_RetroScreenStamp(const char *text, const char *id, char *out, size_t n);

void Msg_Clear(NsoMsg *m);
void Msg_Set(NsoMsg *m, int id, int n, const char *arg);
/* "%d" uses n, "%s" uses arg; otherwise a non-empty arg is appended as ": arg". */
void Msg_Format(const NsoMsg *m, char *dst, size_t size);

#endif /* NSO_LANG_H */

#ifdef LANG_IMPLEMENTATION
#ifndef LANG_IMPLEMENTATION_ONCE
#define LANG_IMPLEMENTATION_ONCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const nso_strings[LANG_COUNT][S_COUNT] = {
    [LANG_EN] = {
        [S_RAW] = "%s",
        [S_MOSAIC_INFO] = "    🅨  Move (Press and hold to sort)      🅧 Details      🅑 Back      🅐 Start   ",
        [S_SIDEBAR_INFO] = "    🅑 Back      🅐 OK   ",
        [S_INFO_CANCEL] = "    🅑 Cancel   ",
        [S_MANAGE_INFO] = "    🅑 Back      🅐 Select   ",
        [S_MOVE_INFO] = "    🅑 Cancel Move      🅐 Confirm   ",
        [S_SCRAPE_DONE] = "Done",
        [S_SCRAPE_DONE_MISSED] = "Done, %d missed",
        [S_SCRAPE_NO_SOURCE] = "No art source",
        [S_SCRAPE_DOWNLOAD_FAILED] = "Download failed",
        [S_SCRAPE_INDEX] = "Index",
        [S_SCRAPE_NO_CURL] = "curl not found",
        [S_SCRAPE_CANCELLED] = "Cancelled",
        [S_SCRAPE_INDEX_TOO_LARGE] = "Index too large",
        [S_SCRAPE_NO_INDEX] = "No index",
        [S_MANAGE_COVERS] = "Image scraping",
        [S_MANAGE_MISSING] = "Missing box art",
        [S_MANAGE_REPLACE] = "Replace box art",
        [S_MANAGE_REPOS] = "Repository download",
        [S_MANAGE_NO_REPOS] = "No repositories for this system yet",
        [S_MANAGE_ALL_SYSTEM] = "Download all from %s",
        [S_MANAGE_ALL] = "Download all (all systems)",
        [S_MANAGE_QUEUED_N] = "%d queued",
        [S_MANAGE_SETTINGS] = "Settings",
        [S_MANAGE_LANGUAGE] = "Language",
        [S_LANG_NAME] = "English",
        [S_REPO_NOT_CLONED] = "Not downloaded",
        [S_REPO_LOCAL_COPY] = "Local copy",
        [S_REPO_LOCAL_READY] = "Local copy, ready",
        [S_REPO_LOCAL_UNBUILT] = "Local copy, not built",
        [S_REPO_NOT_BUILT] = "Not built",
        [S_REPO_ROM_NEEDED] = "ROM needed",
        [S_REPO_READY] = "Ready",
        [S_REPO_UP_TO_DATE] = "Up to date",
        [S_REPO_MISSING_DEPS] = "Missing deps",
        [S_REPO_CLONING] = "Cloning",
        [S_REPO_CLONE_FAILED] = "Clone failed",
        [S_REPO_CHECKING] = "Checking for updates",
        [S_REPO_FETCH_FAILED] = "Fetch failed",
        [S_REPO_BAD_CHECKOUT] = "Bad checkout",
        [S_REPO_NO_UPSTREAM] = "No upstream branch",
        [S_REPO_UPDATING] = "Updating",
        [S_REPO_UPDATE_FAILED] = "Update failed (local changes?)",
        [S_REPO_SUBMODULE_FAILED] = "Submodule update failed",
        [S_REPO_BUILDING] = "Building",
        [S_REPO_BUILD_FAILED] = "Build failed (see log)",
        [S_REPO_BUILD_NO_BINARY] = "Build made no binary",
        [S_REPO_DOWNLOAD_FAILED] = "Download failed",
        [S_REPO_NO_SH] = "sh not found",
        [S_REPO_FAILED] = "Failed",
        [S_REPO_QUEUED] = "Queued",
        [S_REPO_START_FAILED] = "Could not start sh",
        [S_REPO_INSTALLABLE] = "Ready to install",
        [S_NOTE_INSTALL] = "%s is ready - press 🅐 to install",
        [S_NOTE_ROM] = "%s downloaded - put %s in %s",
        [S_NOTE_INSTALLED] = "%s is installed - ready to play",
        [S_DET_INSTALL] = "Install",
        [S_DET_SYSTEM] = "System",
        [S_DET_SOURCE] = "Source",
        [S_DET_STATUS] = "Status",
        [S_DET_INSTALLED] = "Installed",
        [S_DET_NOT_INSTALLED] = "Not installed",
        [S_DET_UNAVAILABLE] = "Not available yet",
        [S_DET_INFO] = "    󰰴 Favorite      󰰱 Hide      🅑 Back      🅐 Open   ",
        [S_DET_INFO_HIDDEN] = "    󰰴 Favorite      󰰱 Unhide      🅑 Back      🅐 Open   ",
        [S_DET_VERSION] = "Version",
        [S_SB_SINGLE] = "One player",
        [S_SB_TOGETHER] = "Two Players",
        [S_SB_ONLINE] = "Play online",
        [S_SB_SETTINGS] = "Settings",
        [S_COMING_SOON] = "Coming soon",
        [S_SET_VERSIONS] = "Playable versions",
        [S_SET_VER_NA] = "North American versions",
        [S_SET_VER_NA_EU] = "North American and European versions",
        [S_SET_RUMBLE] = "Rumble",
        [S_SET_ENABLED] = "Enabled",
        [S_SET_CONTROLS] = "Show controls in game",
        [S_SET_SHOW] = "Show",
        [S_SET_SCREEN] = "Game Screen",
        [S_SET_43] = "4:3",
        [S_SET_PIXEL] = "Pixel Perfect",
        [S_SET_CRT] = "CRT Filter",
        [S_SET_SCANLINES] = "Scanlines",
        [S_SET_CRTGEOM] = "CRT Effect",
        [S_SET_SCALE] = "Integer Scaling",
        [S_SET_SCALE_OFF] = "Off",
        [S_SET_SCALE_ORIG] = "Original",
        [S_SET_CTRL_DISPLAY] = "Control Display",
        [S_SORT_HEAD] = "Change order of titles",
        [S_SORT_CUSTOM] = "By custom order",
        [S_SORT_TITLE] = "By title",
        [S_SORT_RELEASE] = "By release date",
        [S_SORT_PLAYED] = "By time last played",
        [S_SORT_TIME] = "By total play time",
        [S_SORT_FILTER] = "Filter",
        [S_SORT_FAVORITES] = "Favorites",
        [S_SORT_HIDDEN] = "Show hidden",
        [S_GS_SELECT] = "Select games",
        [S_SET_HIDE] = "Hide unplayable",
        [S_NO_PLAYABLE] = "No playable games here. Turn off Hide unplayable in the sort menu.",
        [S_NO_FAVORITES] = "No favorite games here. Favorite a game from its info menu, or turn off the Favorites filter.",
        [S_NO_HIDDEN] = "No hidden games here. Hide a game from its info menu, or turn off Show hidden.",
        [S_PC_HEAD] = "Controller",
        [S_PC_ENTRY] = "NES controller",
        [S_PC_UP] = "Up",
        [S_PC_DOWN] = "Down",
        [S_PC_LEFT] = "Left",
        [S_PC_RIGHT] = "Right",
        [S_PC_SELECT] = "Select",
        [S_PC_START] = "Start",
        [S_PC_B] = "B",
        [S_PC_A] = "A",
        [S_PC_ENTRY_SNES] = "SNES controller",
        [S_PC_X] = "X",
        [S_PC_Y] = "Y",
        [S_PC_L] = "L",
        [S_PC_R] = "R",
        [S_PC_ZL] = "ZL",
        [S_PC_ZR] = "ZR",
        [S_PC_ENTRY_N64] = "N64 controller",
        [S_PC_DP_UP] = "D-Pad Up",
        [S_PC_DP_DOWN] = "D-Pad Down",
        [S_PC_DP_LEFT] = "D-Pad Left",
        [S_PC_DP_RIGHT] = "D-Pad Right",
        [S_PC_ST_UP] = "Stick Up",
        [S_PC_ST_DOWN] = "Stick Down",
        [S_PC_ST_LEFT] = "Stick Left",
        [S_PC_ST_RIGHT] = "Stick Right",
        [S_PC_Z] = "Z",
        [S_PC_C_UP] = "C-Up",
        [S_PC_C_DOWN] = "C-Down",
        [S_PC_C_LEFT] = "C-Left",
        [S_PC_C_RIGHT] = "C-Right",
        [S_PC_ENTRY_GC] = "GameCube controller",
        [S_PC_L_ANALOG] = "L Analog",
        [S_PC_R_ANALOG] = "R Analog",
        [S_PC_CS_UP] = "C-Stick Up",
        [S_PC_CS_DOWN] = "C-Stick Down",
        [S_PC_CS_LEFT] = "C-Stick Left",
        [S_PC_CS_RIGHT] = "C-Stick Right",
        [S_PC_PRESS] = "Press",
        [S_PC_SKIP] = "Hold to skip",
        [S_PC_BAR] = "    Hold 🅑: Back      Hold ZR: Reset to default      Hold 🅐: Remap   ",
        [S_PC_BAR_MAP] = "    Esc: Cancel   ",
        [S_PG_TITLE] = "Button to Change",
        [S_PG_SELECT] = "Select the action to set.",
        [S_PG_PRESS] = "Press the button to assign.",
        [S_PG_TURBO] = "TURBO",
        [S_PG_BAR] = "    Hold ZR: Reset      X: Do Not Set Button      🅑: Back      🅐: OK   ",
        [S_PG_BAR_TURBO] = "    Hold ZR: Reset      X: Do Not Set Button      Y: Turbo      🅑: Back      🅐: OK   ",
        [S_GS_START] = "Download and install (%d)",
        [S_GS_NO_ROMS] = "No ROMs for this system",
        [S_GS_HINT] = "B: back   A: check",
        [S_GS_HINT_RUN] = "B: cancel",
        [S_GS_INSTALLER] = "Installer",
        [S_GS_INSTALLED] = "Installed",
        [S_GS_QUEUED] = "Queued",
        [S_GS_DOWNLOADING] = "Downloading",
        [S_GS_WAIT_BUILD] = "Waiting to build",
        [S_GS_BUILDING] = "Building",
        [S_GS_COVER] = "Cover",
        [S_GS_READY] = "Ready",
        [S_GS_NO_INSTALLER] = "No installer yet",
        [S_GS_FAILED] = "Failed",
        [S_GS_CANCELLED] = "Cancelled",
        [S_GS_DONE] = "Done: %d ready",
        [S_GS_FILTER_ALL] = "All regions",
        [S_GS_FILTER_USA] = "Released in USA",
        [S_GS_FILTER_JP] = "Released in Japan",
        [S_EMB_CONTINUE] = "Continue",
        [S_EMB_LOAD] = "Load Suspend Point",
        [S_EMB_SAVE] = "Create Suspend Point",
        [S_EMB_RESTART] = "Reset Game",
        [S_EMB_QUIT] = "To Game Selection",
        [S_EMB_CLOSE] = "Close Game",
        [S_EMB_SLOT] = "Save slot %d",
        [S_EMB_NODATA] = "No data.",
        [S_EMB_DATE] = "%m/%d/%Y - %H:%M",
        [S_EMB_LOADING] = "Restoring suspend point...",
        [S_EMB_CRT] = "CRT Effect",
        [S_CRT_GAMMA] = "CRT Gamma",
        [S_CRT_MGAMMA] = "Monitor Gamma",
        [S_CRT_OVERSCAN] = "Overscan",
        [S_CRT_SAT] = "Saturation",
        [S_CRT_CURV] = "Curvature",
        [S_CRT_DIST] = "Distance",
        [S_CRT_ANGLE] = "Angle",
        [S_CRT_ASPECT] = "Aspect",
        [S_CRT_CORNER] = "Corner Size",
        [S_CRT_CSMOOTH] = "Corner Smooth",
        [S_CRT_HALATION] = "Halation",
        [S_CRT_FILMIC] = "Filmic",
        [S_CRT_RESET] = "Reset to defaults",
        [S_EMB_CRT_INFO] = "    🅑 Back      Hold 🅐: Reset   ",
        [S_EMB_CRT_NEXT] = "next launch",

        [S_EMB_PORTSET] = "Starship settings",
        [S_PORTSET_ON] = "On",
        [S_PORTSET_OFF] = "Off",
        [S_PORTSET_GFX] = "Graphics",
        [S_PORTSET_GAMEPLAY] = "Gameplay",
        [S_PORTSET_FIXES] = "Fixes",
        [S_PORTSET_RESTO] = "Restoration",
        [S_PORTSET_HUD] = "HUD",
        [S_PORTSET_CHEATS] = "Cheats",
        [S_PORTSET_DEV] = "Developer",
        [S_PORTSET_FPS] = "FPS",
        [S_PORTSET_FPS_ORIG] = "Original",
        [S_PORTSET_FPS_30] = "30",
        [S_PORTSET_FPS_60] = "60",
        [S_PORTSET_FPS_120] = "120",
        [S_PORTSET_FPS_144] = "144",
        [S_PORTSET_FPS_165] = "165",
        [S_PORTSET_FPS_240] = "240",
        [S_PORTSET_FPS_360] = "360",
        [S_PORTSET_MSAA] = "MSAA",
        [S_PORTSET_IRES] = "Internal Resolution",
        [S_PORTSET_ADV] = "Advanced settings",
        [S_PORTSET_FORCE_AR] = "Force aspect ratio",
        [S_PORTSET_ASP_OFF] = "Off",
        [S_PORTSET_ASP_CUSTOM] = "Custom",
        [S_PORTSET_ASP_43] = "Original (4:3)",
        [S_PORTSET_ASP_169] = "Widescreen (16:9)",
        [S_PORTSET_ASP_53] = "Nintendo 3DS (5:3)",
        [S_PORTSET_ASP_1610] = "16:10 (8:5)",
        [S_PORTSET_ASP_219] = "Ultrawide (21:9)",
        [S_PORTSET_AR_X] = "Aspect X",
        [S_PORTSET_AR_Y] = "Aspect Y",
        [S_PORTSET_VRES] = "Fixed vertical resolution",
        [S_PORTSET_VPIX] = "Vertical pixel count",
        [S_PORTSET_PP] = "Pixel-perfect mode",
        [S_PORTSET_ISCALE] = "Integer scale factor",
        [S_PORTSET_IFIT] = "Scale to fit viewport",
        [S_PORTSET_IBOUND] = "Don't exceed screen bounds",
        [S_PORTSET_FILTER] = "Texture Filter (Needs restart)",
        [S_PORTSET_FILT_3P] = "Three-Point",
        [S_PORTSET_FILT_LIN] = "Linear",
        [S_PORTSET_FILT_NONE] = "None",
        [S_PORTSET_HUDPOINT] = "Point filtering on UI",
        [S_PORTSET_ALTASSETS] = "Alternative assets",
        [S_PORTSET_NOSTAR] = "Disable starfield interpolation",
        [S_PORTSET_NOGAMMA] = "Disable Gamma Boost (Needs restart)",
        [S_PORTSET_NOLOD] = "No Level of Detail (LOD)",
        [S_PORTSET_FACES] = "Heads inside Arwings at all times",
        [S_PORTSET_REDRADIO] = "Red radio backgrounds for enemies",
        [S_PORTSET_COCKPIT] = "Cockpit glass opacity",
        [S_PORTSET_MACBETH] = "Macbeth: ending camera fix",
        [S_PORTSET_SZACTOR] = "Sector Z: spawn all actors",
        [S_PORTSET_SZMISSILE] = "Sector Z: missile cutscene bug",
        [S_PORTSET_BETABOMB] = "Beta: bomb explosion",
        [S_PORTSET_BETACOIN] = "Beta: coin",
        [S_PORTSET_BETAGAUGE] = "Beta: boost/brake gauge",
        [S_PORTSET_RADIO] = "Radio communication box",
        [S_PORTSET_RADIO_ORIG] = "Original",
        [S_PORTSET_RADIO_EXPAND] = "Expand",
        [S_PORTSET_HUDAR] = "HUD aspect ratio",
        [S_PORTSET_HUD_EXPAND] = "Expand",
        [S_PORTSET_HUDX] = "Horizontal",
        [S_PORTSET_HUDY] = "Vertical",
        [S_PORTSET_ILIVES] = "Infinite Lives",
        [S_PORTSET_INVINC] = "Invincible",
        [S_PORTSET_UWINGS] = "Unbreakable Wings",
        [S_PORTSET_IBOMBS] = "Infinite Bombs",
        [S_PORTSET_IBOOST] = "Infinite Boost/Brake",
        [S_PORTSET_HYPER] = "Hyper Laser",
        [S_PORTSET_LASER] = "Laser range",
        [S_PORTSET_RAPID] = "Rapid-fire mode",
        [S_PORTSET_LCHARGE] = "Hold L to Charge",
        [S_PORTSET_SELFDE] = "Self destruct button",
        [S_PORTSET_FALCO] = "Start with Falco dead",
        [S_PORTSET_SLIPPY] = "Start with Slippy dead",
        [S_PORTSET_PEPPY] = "Start with Peppy dead",
        [S_PORTSET_SCOREED] = "Score Editor",
        [S_PORTSET_SCORE] = "Score",
        [S_PORTSET_LEVSEL] = "Level Selector",
        [S_PORTSET_SKIPBR] = "Skip Briefing",
        [S_PORTSET_EXPERT] = "Expert Mode",
        [S_PORTSET_JUKEBOX] = "SFX Jukebox",
        [S_EMB_PORTSET_SK] = "SpaghettiKart settings",
        [S_PORTSET_NOCULL] = "Disable culling",
        [S_PORTSET_FARFRUST] = "Draw distance without culling",
        [S_PORTSET_STARTUP] = "Startup behaviour",
        [S_PORTSET_START_BOTH] = "Both intros",
        [S_PORTSET_START_AUTH] = "Authentic",
        [S_PORTSET_START_MENU] = "Start Menu",
        [S_PORTSET_START_MAIN] = "Main Menu",
        [S_PORTSET_PAKSCREEN] = "Controller Pak screen",
        [S_PORTSET_HARDCPU] = "Harder CPU",
        [S_PORTSET_NORUBBER] = "Disable rubberbanding",
        [S_PORTSET_CUSTOMCC] = "Custom CC",
        [S_PORTSET_CCVAL] = "CC value",
        [S_PORTSET_LOOKBACK] = "Look behind camera (C-Left)",
        [S_PORTSET_MPNOCUTS] = "No multiplayer feature cuts",
        [S_PORTSET_UNIQUECHAR] = "Unique character selections",
        [S_PORTSET_NOITEMBOX] = "No item boxes",
        [S_PORTSET_MARTY] = "All Thwomps are Marty",
        [S_PORTSET_BOMBCHASE] = "All Bomb Karts in chase mode",
        [S_PORTSET_GOFISH] = "Get the trophies!",
        [S_PORTSET_TRAINS] = "Trains",
        [S_PORTSET_CARRIAGES] = "Carriages",
        [S_PORTSET_TENDER] = "Train has a tender",
        [S_PORTSET_TRUCKS] = "Trucks",
        [S_PORTSET_BUSES] = "Buses",
        [S_PORTSET_TANKERS] = "Tanker trucks",
        [S_PORTSET_CARS] = "Cars",
        [S_PORTSET_SHELLS] = "Shells shoot straight",
        [S_PORTSET_FIXVIS] = "Fix visuals (Banshee Boardwalk lamp)",
        [S_PORTSET_SPEEDO] = "Digital speedometer",
        [S_PORTSET_SKVER] = "Show SpaghettiKart version",
        [S_EMB_PORTSET_SM64] = "sm64ex settings",
        [S_PORTSET_AUDIO] = "Audio",
        [S_PORTSET_VOL_MASTER] = "Master volume",
        [S_PORTSET_VOL_MUSIC] = "Music volume",
        [S_PORTSET_VOL_SFX] = "Sound effects volume",
        [S_PORTSET_VOL_ENV] = "Environment volume",
        [S_PORTSET_SKIPINTRO] = "Skip intro",
        [S_EMB_PORTSET_MM] = "2 Ship 2 Harkinian settings",
        [S_PORTSET_MM_FILESEL] = "Skip to file select",
        [S_PORTSET_MM_INTROSEQ] = "Skip intro sequence",
        [S_PORTSET_MM_FASTTEXT] = "Fast text",
        [S_PORTSET_MM_PUTAWAY] = "Instant putaway",
        [S_PORTSET_MM_DPAD] = "D-pad equips",
        [S_PORTSET_MM_AUTOSAVE] = "Autosave",
        [S_PORTSET_MM_AUTOSAVEMIN] = "Autosave interval (minutes)",
        [S_PORTSET_MM_KAFEI] = "Play as Kafei",
        [S_PORTSET_MM_MASKS] = "Masks",
        [S_PORTSET_MM_FDANY] = "Fierce Deity's Mask anywhere",
        [S_PORTSET_MM_BUNNY] = "Persistent Bunny Hood",
        [S_PORTSET_MM_SWIM] = "Masks while swimming",
        [S_PORTSET_MM_IHEALTH] = "Infinite health",
        [S_PORTSET_MM_IMAGIC] = "Infinite magic",
        [S_PORTSET_MM_IRUPEES] = "Infinite rupees",
        [S_PORTSET_MM_ICONSUM] = "Infinite consumables",
        [S_PORTSET_MM_ELEGY] = "Elegy of Emptiness anywhere",
        [S_PORTSET_PORTRAITS] = "Widescreen result portraits",
        [S_PORTSET_MOONJUMP] = "Moon Jump",
        [S_PORTSET_NOWALL] = "Disable wall collision",
        [S_PORTSET_MINH] = "Minimum height",
        [S_PORTSET_DEBUG] = "Debug Mode",
        [S_PORTSET_GAMEFPS] = "Show game FPS",
        [S_RW_REWIND] = "Rewind",
        [S_RW_FF] = "Fast forward",
        [S_RW_SUSPEND] = "Suspend Menu",
        [S_RW_APPLY] = "Apply",
        [S_RW_BACK] = "Back",
        [S_RW_SELECT] = "Select",
        [S_PAD_CONTROLLER] = "Controller",
        [S_PAD_CONNECTED] = "%s connected",
        [S_PAD_CONNECTED_PLAYER] = "%s connected (Player %d)",
        [S_PAD_DISCONNECTED] = "%s disconnected",
        [S_PAD_DISCONNECTED_PLAYER] = "%s disconnected (Player %d)",
        [S_LIVE_CLOSE] = "Close %s?",
        [S_LIVE_YES] = "Yes",
        [S_LIVE_NO] = "No",
        [S_PWR_SHUTDOWN] = "Shut down",
        [S_PWR_CLOSE] = "Close NSO",
        [S_PWR_CANCEL] = "Cancel",
        [S_BAR_DOWNLOADS] = "Downloads",
        [S_BAR_SHUTDOWN] = "Shutdown",
        [S_BAR_CONTROLLERS] = "Controllers",
        [S_DL_DOWNLOAD] = "Download",
        [S_DL_ST_SYSTEM] = "Downloading the system...",
        [S_DL_ST_GAME] = "Setting up %s...",
        [S_DL_DONE] = "%s download complete",
        [S_DL_FAILED] = "%s download failed",
        [S_DL_GAME_DONE] = "%s is ready",
        [S_DL_EMPTY] = "The system's repository is empty: nothing new to copy",
        [S_DL_G_WAIT] = "Waiting",
        [S_DL_G_BUILDING] = "Building...",
        [S_DL_G_READY] = "Ready",
        [S_DL_G_INSTALLED] = "Already installed",
        [S_DL_G_NO_ROM] = "ROM missing",
        [S_DL_G_FAILED] = "Failed",
        [S_CTL_TITLE] = "Controllers",
        [S_CTL_KEYBOARD] = "Keyboard",
        [S_CTL_GRIP] = "Change Grip/Order",
        [S_CTL_SEARCH] = "Search for Controllers",
        [S_CTL_MAPPING] = "Button Mapping",
        [S_CTL_GRIP_PROMPT] = "Press a button on the controller for Player %d",
        [S_CTL_GRIP_DONE] = "Press B on the keyboard or a set controller when done",
        [S_CTL_BT_SCANNING] = "Searching...",
        [S_CTL_BT_NONE] = "No Bluetooth devices found yet",
        [S_CTL_BT_MISSING] = "Bluetooth is not available",
        [S_CTL_BT_PAIRING] = "Pairing %s...",
        [S_CTL_BT_TRUSTING] = "Trusting %s...",
        [S_CTL_BT_CONNECTING] = "Connecting %s...",
        [S_CTL_BT_OK] = "%s connected",
        [S_CTL_BT_FAIL] = "Could not connect %s",
        [S_CTL_BT_PAIRED] = "Paired",
        [S_CTL_BT_SAVED] = "Saved",
        [S_CTL_BT_CONNECTED] = "Connected",
        [S_CTL_BT_REMOVE] = "Remove",
        [S_CTL_BT_REMOVE_ASK] = "Remove %s?",
        [S_CTL_BT_REMOVING] = "Removing %s...",
        [S_CTL_BT_REMOVED] = "%s removed",
        [S_CTL_BT_REMOVE_FAIL] = "Could not remove %s",
        [S_CTL_SEC_CONSOLE] = "Console",
        [S_CTL_SEC_PADS] = "Controllers",
        [S_CTL_MAP_CONTROLLER] = "Controller",
        [S_CTL_TEACH] = "Map Controller",
        [S_CTL_TEACH_PRESS] = "Press %s",
        [S_CTL_TEACH_HINT] = "No press in 6 seconds skips it. Esc cancels.",
        [S_CTL_TEACH_DONE] = "Buttons saved for %s",
        [S_CTL_TEACH_SET] = "Mapped",
        [S_CTL_TEACH_DEFAULT] = "Default",
        [S_CTL_BACK] = "Back",
        [S_CTL_OK] = "OK",
        [S_TAB_PORTS] = "PC Ports",
        [S_TAB_DECOMPS] = "Decomps",
        [S_TAB_EMU] = "Scraper",
        [S_TAB_STATS] = "Statistics",
        [S_TAB_PLACEHOLDER] = "Nothing here yet.",
        [S_STATUS_LEGEND] = "    🅑 Back      🅐 Accept   ",
        [S_STATUS_LEGEND_SCRAPER] = "    󰰱 Download all      🅑 Back      🅐 Accept   ",
        [S_EMU_NO_ROMS] = "No ROMs in %s",
        [S_EMU_CHOOSE] = "Choose box art",
        [S_STATUS_LEGEND_PORTS] = "    🅑 Back   ",
        [S_PORTS_NONE] = "No PC ports for %s",
        [S_STATUS_LEGEND_PORTS_GET] = "    🅑 Back      🅐 Get ready   ",
        [S_PORT_NOT_READY] = "Not ready yet",
        [S_PORT_GETTING] = "Getting ready...",
        [S_PORT_READY] = "Ready to play",
        [S_PORT_FAILED] = "Could not get it ready. Check the connection and try again",
        [S_PORT_NEEDS_ROM] = "Ready. Put your own ROM of this game in %s",
        [S_PORT_BUILD_NEEDS_ROM] = "Put your own ROM of this game in %s",
        [S_PORT_MISSING] = "Missing to build it: %s",
        [S_PORT_BUILD_FAILED] = "Build failed. Log: %s/build.log",
        [S_EMU_DOWNLOAD_ALL] = "Download all box arts",
        [S_EMU_START_COVERS] = "Download box art (%d)",
        [S_SCRAPE_NO_ART] = "No box art found",
        [S_UPD_AVAILABLE] = "New version %s available",
        [S_UPD_INSTALLING] = "Updating to %s",
        [S_UPD_FAILED] = "Update failed",
        [S_UPD_BADGE] = "Update Available",
        [S_UPD_TITLE] = "Updates",
        [S_UPD_SEC_VERSION] = "Version",
        [S_UPD_SEC_NEWS] = "What's New",
        [S_UPD_INSTALLED] = "Installed",
        [S_UPD_LATEST] = "Latest",
        [S_UPD_ST_CHECKING] = "Checking for updates...",
        [S_UPD_ST_LATEST] = "NSO is up to date",
        [S_UPD_ST_OFFLINE] = "Couldn't check for updates",
        [S_UPD_ST_OFFLINE_HINT] = "Check your internet connection and try again.",
        [S_UPD_ST_AVAILABLE] = "Update available: %s",
        [S_UPD_ST_DOWNLOADING] = "Downloading %s...",
        [S_UPD_ST_VERIFYING] = "Checking the download...",
        [S_UPD_ST_APPLYING] = "Installing...",
        [S_UPD_ST_RESTARTING] = "Restarting NSO...",
        [S_UPD_ST_FAILED] = "Update failed. Nothing was changed.",
        [S_UPD_RESTART] = "Restart required: NSO restarts by itself to finish.",
        [S_UPD_RESTART_NOW] = "Done. NSO restarts now to apply the update.",
        [S_UPD_ROW_UPDATE] = "Update and Restart",
        [S_UPD_ROW_CHECK] = "Check Again",
        [S_UPD_MORE] = "...and %d more changes",
        [S_UPD_NO_NOTES] = "This release has no notes.",
        [S_UPD_NOTES_LATER] = "The changes show here when a new version is out.",
        [S_UPD_DEV] = "Development build: update it with git.",
        [S_UPD_KEEP] = "You can leave this screen: the update goes on.",
        [S_UPD_NEW] = "New",
        [S_UPD_CURRENT] = "Up to date",
        [S_SCRAPE_STEP_DATES] = "Release dates…",
        [S_SCRAPE_STEP_INDEX] = "Image index…",
    },
    [LANG_PT] = {
        [S_RAW] = "%s",
        [S_MOSAIC_INFO] = "    🅨  Mover (segure para ordenar)      🅧 Detalhes      🅑 Voltar      🅐 Iniciar   ",
        [S_SIDEBAR_INFO] = "    🅑 Voltar      🅐 OK   ",
        [S_INFO_CANCEL] = "    🅑 Cancelar   ",
        [S_MANAGE_INFO] = "    🅑 Voltar      🅐 Selecionar   ",
        [S_MOVE_INFO] = "    🅑 Cancelar movimento      🅐 Confirmar   ",
        [S_SCRAPE_DONE] = "Concluído",
        [S_SCRAPE_DONE_MISSED] = "Concluído, %d sem capa",
        [S_SCRAPE_NO_SOURCE] = "Sem fonte de capas",
        [S_SCRAPE_DOWNLOAD_FAILED] = "Falha no download",
        [S_SCRAPE_INDEX] = "Índice",
        [S_SCRAPE_NO_CURL] = "curl não encontrado",
        [S_SCRAPE_CANCELLED] = "Cancelado",
        [S_SCRAPE_INDEX_TOO_LARGE] = "Índice grande demais",
        [S_SCRAPE_NO_INDEX] = "Sem índice",
        [S_MANAGE_COVERS] = "Capas dos jogos",
        [S_MANAGE_MISSING] = "Baixar capas que faltam",
        [S_MANAGE_REPLACE] = "Substituir todas as capas",
        [S_MANAGE_REPOS] = "Repositórios",
        [S_MANAGE_NO_REPOS] = "Nenhum repositório para este sistema ainda",
        [S_MANAGE_ALL_SYSTEM] = "Baixar todos do %s",
        [S_MANAGE_ALL] = "Baixar todos (todos os sistemas)",
        [S_MANAGE_QUEUED_N] = "%d na fila",
        [S_MANAGE_SETTINGS] = "Configurações",
        [S_MANAGE_LANGUAGE] = "Idioma",
        [S_LANG_NAME] = "Português (Brasil)",
        [S_REPO_NOT_CLONED] = "Não baixado",
        [S_REPO_LOCAL_COPY] = "Cópia local",
        [S_REPO_LOCAL_READY] = "Cópia local, pronta",
        [S_REPO_LOCAL_UNBUILT] = "Cópia local, sem build",
        [S_REPO_NOT_BUILT] = "Sem build",
        [S_REPO_ROM_NEEDED] = "Precisa da ROM",
        [S_REPO_READY] = "Pronto",
        [S_REPO_UP_TO_DATE] = "Atualizado",
        [S_REPO_MISSING_DEPS] = "Faltam dependências",
        [S_REPO_CLONING] = "Clonando",
        [S_REPO_CLONE_FAILED] = "Falha ao clonar",
        [S_REPO_CHECKING] = "Verificando atualizações",
        [S_REPO_FETCH_FAILED] = "Falha ao verificar",
        [S_REPO_BAD_CHECKOUT] = "Checkout inválido",
        [S_REPO_NO_UPSTREAM] = "Sem branch remoto",
        [S_REPO_UPDATING] = "Atualizando",
        [S_REPO_UPDATE_FAILED] = "Falha ao atualizar (mudanças locais?)",
        [S_REPO_SUBMODULE_FAILED] = "Falha nos submódulos",
        [S_REPO_BUILDING] = "Compilando",
        [S_REPO_BUILD_FAILED] = "Falha na compilação (ver log)",
        [S_REPO_BUILD_NO_BINARY] = "Compilação não gerou o binário",
        [S_REPO_DOWNLOAD_FAILED] = "Falha no download",
        [S_REPO_NO_SH] = "sh não encontrado",
        [S_REPO_FAILED] = "Falhou",
        [S_REPO_QUEUED] = "Na fila",
        [S_REPO_START_FAILED] = "Falha ao iniciar sh",
        [S_REPO_INSTALLABLE] = "Pronto para instalar",
        [S_NOTE_INSTALL] = "%s está pronto - aperte 🅐 para instalar",
        [S_NOTE_ROM] = "%s baixado - coloque %s em %s",
        [S_NOTE_INSTALLED] = "%s está instalado - pronto para jogar",
        [S_DET_INSTALL] = "Instalar",
        [S_DET_SYSTEM] = "Sistema",
        [S_DET_SOURCE] = "Origem",
        [S_DET_STATUS] = "Situação",
        [S_DET_INSTALLED] = "Instalado",
        [S_DET_NOT_INSTALLED] = "Não instalado",
        [S_DET_UNAVAILABLE] = "Ainda não disponível",
        [S_DET_INFO] = "    󰰴 Favorito      󰰱 Ocultar      🅑 Voltar      🅐 Abrir   ",
        [S_DET_INFO_HIDDEN] = "    󰰴 Favorito      󰰱 Mostrar      🅑 Voltar      🅐 Abrir   ",
        [S_DET_VERSION] = "Versão",
        [S_SB_SINGLE] = "Um jogador",
        [S_SB_TOGETHER] = "Jogar junto",
        [S_SB_ONLINE] = "Jogar online",
        [S_SB_SETTINGS] = "Configurações",
        [S_COMING_SOON] = "Em breve",
        [S_SET_VERSIONS] = "Versões jogáveis",
        [S_SET_VER_NA] = "Versões norte-americanas",
        [S_SET_VER_NA_EU] = "Versões norte-americanas e europeias",
        [S_SET_RUMBLE] = "Função de vibração",
        [S_SET_ENABLED] = "Ativado",
        [S_SET_CONTROLS] = "Mostrar controles no jogo",
        [S_SET_SHOW] = "Mostrar",
        [S_SET_SCREEN] = "Tela do jogo",
        [S_SET_43] = "4:3",
        [S_SET_PIXEL] = "Pixel Perfect",
        [S_SET_CRT] = "Filtro CRT",
        [S_SET_SCANLINES] = "Scanlines",
        [S_SET_CRTGEOM] = "Efeito CRT",
        [S_SET_SCALE] = "Escala inteira",
        [S_SET_SCALE_OFF] = "Desligada",
        [S_SET_SCALE_ORIG] = "Original",
        [S_SET_CTRL_DISPLAY] = "Exibição de controles",
        [S_SORT_HEAD] = "Alterar ordem dos títulos",
        [S_SORT_CUSTOM] = "Ordem personalizada",
        [S_SORT_TITLE] = "Por título",
        [S_SORT_RELEASE] = "Por data de lançamento",
        [S_SORT_PLAYED] = "Por último jogado",
        [S_SORT_TIME] = "Por tempo total de jogo",
        [S_SORT_FILTER] = "Filtro",
        [S_SORT_FAVORITES] = "Favoritos",
        [S_SORT_HIDDEN] = "Mostrar ocultos",
        [S_GS_SELECT] = "Selecionar jogos",
        [S_SET_HIDE] = "Ocultar não jogáveis",
        [S_NO_PLAYABLE] = "Nenhum jogo jogável aqui. Desative Ocultar não jogáveis no menu de ordem.",
        [S_NO_FAVORITES] = "Nenhum jogo favorito aqui. Marque um favorito no menu de informações do jogo, ou desative o filtro Favoritos.",
        [S_NO_HIDDEN] = "Nenhum jogo oculto aqui. Oculte um jogo no menu de informações, ou desative Mostrar ocultos.",
        [S_PC_HEAD] = "Controle",
        [S_PC_ENTRY] = "Controle do NES",
        [S_PC_UP] = "Cima",
        [S_PC_DOWN] = "Baixo",
        [S_PC_LEFT] = "Esquerda",
        [S_PC_RIGHT] = "Direita",
        [S_PC_SELECT] = "Select",
        [S_PC_START] = "Start",
        [S_PC_B] = "B",
        [S_PC_A] = "A",
        [S_PC_ENTRY_SNES] = "Controle do SNES",
        [S_PC_X] = "X",
        [S_PC_Y] = "Y",
        [S_PC_L] = "L",
        [S_PC_R] = "R",
        [S_PC_ZL] = "ZL",
        [S_PC_ZR] = "ZR",
        [S_PC_ENTRY_N64] = "Controle do N64",
        [S_PC_DP_UP] = "Direcional cima",
        [S_PC_DP_DOWN] = "Direcional baixo",
        [S_PC_DP_LEFT] = "Direcional esquerda",
        [S_PC_DP_RIGHT] = "Direcional direita",
        [S_PC_ST_UP] = "Analógico cima",
        [S_PC_ST_DOWN] = "Analógico baixo",
        [S_PC_ST_LEFT] = "Analógico esquerda",
        [S_PC_ST_RIGHT] = "Analógico direita",
        [S_PC_Z] = "Z",
        [S_PC_C_UP] = "C cima",
        [S_PC_C_DOWN] = "C baixo",
        [S_PC_C_LEFT] = "C esquerda",
        [S_PC_C_RIGHT] = "C direita",
        [S_PC_ENTRY_GC] = "Controle do GameCube",
        [S_PC_L_ANALOG] = "L analógico",
        [S_PC_R_ANALOG] = "R analógico",
        [S_PC_CS_UP] = "C-Stick cima",
        [S_PC_CS_DOWN] = "C-Stick baixo",
        [S_PC_CS_LEFT] = "C-Stick esquerda",
        [S_PC_CS_RIGHT] = "C-Stick direita",
        [S_PC_PRESS] = "Pressione",
        [S_PC_SKIP] = "Segure para pular",
        [S_PC_BAR] = "    Segure 🅑: Voltar      Segure ZR: Restaurar padrão      Segure 🅐: Remapear   ",
        [S_PC_BAR_MAP] = "    Esc: Cancelar   ",
        [S_PG_TITLE] = "Botão a alterar",
        [S_PG_SELECT] = "Selecione a ação a definir.",
        [S_PG_PRESS] = "Pressione o botão a atribuir.",
        [S_PG_TURBO] = "TURBO",
        [S_PG_BAR] = "    Segure ZR: Restaurar      X: Não definir botão      🅑: Voltar      🅐: OK   ",
        [S_PG_BAR_TURBO] = "    Segure ZR: Restaurar      X: Não definir botão      Y: Turbo      🅑: Voltar      🅐: OK   ",
        [S_GS_START] = "Baixar e instalar (%d)",
        [S_GS_NO_ROMS] = "Nenhuma ROM para este sistema",
        [S_GS_HINT] = "B: voltar   A: marcar",
        [S_GS_HINT_RUN] = "B: cancelar",
        [S_GS_INSTALLER] = "Instalador",
        [S_GS_INSTALLED] = "Instalado",
        [S_GS_QUEUED] = "Na fila",
        [S_GS_DOWNLOADING] = "Baixando",
        [S_GS_WAIT_BUILD] = "Aguardando compilação",
        [S_GS_BUILDING] = "Compilando",
        [S_GS_COVER] = "Capa",
        [S_GS_READY] = "Pronto",
        [S_GS_NO_INSTALLER] = "Sem instalador ainda",
        [S_GS_FAILED] = "Falhou",
        [S_GS_CANCELLED] = "Cancelado",
        [S_GS_DONE] = "Concluído: %d prontos",
        [S_GS_FILTER_ALL] = "Todas as regiões",
        [S_GS_FILTER_USA] = "Lançado nos EUA",
        [S_GS_FILTER_JP] = "Lançado no Japão",
        [S_EMB_CONTINUE] = "Continuar",
        [S_EMB_LOAD] = "Carregar ponto de suspensão",
        [S_EMB_SAVE] = "Criar ponto de suspensão",
        [S_EMB_RESTART] = "Reiniciar jogo",
        [S_EMB_QUIT] = "Voltar à seleção de jogos",
        [S_EMB_CLOSE] = "Fechar jogo",
        [S_EMB_SLOT] = "Espaço %d",
        [S_EMB_NODATA] = "Sem dados.",
        [S_EMB_DATE] = "%d/%m/%Y - %H:%M",
        [S_EMB_LOADING] = "Restaurando ponto de suspensão...",
        [S_EMB_CRT] = "Efeito CRT",
        [S_CRT_GAMMA] = "Gama do CRT",
        [S_CRT_MGAMMA] = "Gama do Monitor",
        [S_CRT_OVERSCAN] = "Overscan",
        [S_CRT_SAT] = "Saturação",
        [S_CRT_CURV] = "Curvatura",
        [S_CRT_DIST] = "Distância",
        [S_CRT_ANGLE] = "Ângulo",
        [S_CRT_ASPECT] = "Aspecto",
        [S_CRT_CORNER] = "Tamanho do Canto",
        [S_CRT_CSMOOTH] = "Suavidade do Canto",
        [S_CRT_HALATION] = "Halation",
        [S_CRT_FILMIC] = "Fílmico",
        [S_CRT_RESET] = "Restaurar padrões",
        [S_EMB_CRT_INFO] = "    🅑 Voltar      Segure 🅐: Restaurar   ",
        [S_EMB_CRT_NEXT] = "na próxima abertura",

        [S_EMB_PORTSET] = "Configurações do Starship",
        [S_PORTSET_ON] = "Ligado",
        [S_PORTSET_OFF] = "Desligado",
        [S_PORTSET_GFX] = "Gráficos",
        [S_PORTSET_GAMEPLAY] = "Jogabilidade",
        [S_PORTSET_FIXES] = "Correções",
        [S_PORTSET_RESTO] = "Restauração",
        [S_PORTSET_HUD] = "HUD",
        [S_PORTSET_CHEATS] = "Trapaças",
        [S_PORTSET_DEV] = "Desenvolvedor",
        [S_PORTSET_FPS] = "FPS",
        [S_PORTSET_FPS_ORIG] = "Original",
        [S_PORTSET_FPS_30] = "30",
        [S_PORTSET_FPS_60] = "60",
        [S_PORTSET_FPS_120] = "120",
        [S_PORTSET_FPS_144] = "144",
        [S_PORTSET_FPS_165] = "165",
        [S_PORTSET_FPS_240] = "240",
        [S_PORTSET_FPS_360] = "360",
        [S_PORTSET_MSAA] = "MSAA",
        [S_PORTSET_IRES] = "Resolução interna",
        [S_PORTSET_ADV] = "Ajustes avançados",
        [S_PORTSET_FORCE_AR] = "Forçar proporção",
        [S_PORTSET_ASP_OFF] = "Desligado",
        [S_PORTSET_ASP_CUSTOM] = "Personalizado",
        [S_PORTSET_ASP_43] = "Original (4:3)",
        [S_PORTSET_ASP_169] = "Widescreen (16:9)",
        [S_PORTSET_ASP_53] = "Nintendo 3DS (5:3)",
        [S_PORTSET_ASP_1610] = "16:10 (8:5)",
        [S_PORTSET_ASP_219] = "Ultrawide (21:9)",
        [S_PORTSET_AR_X] = "Aspecto X",
        [S_PORTSET_AR_Y] = "Aspecto Y",
        [S_PORTSET_VRES] = "Resolução vertical fixa",
        [S_PORTSET_VPIX] = "Pixels verticais",
        [S_PORTSET_PP] = "Modo pixel-perfect",
        [S_PORTSET_ISCALE] = "Escala inteira",
        [S_PORTSET_IFIT] = "Ajustar à tela",
        [S_PORTSET_IBOUND] = "Não ultrapassar os limites",
        [S_PORTSET_FILTER] = "Filtro de textura (Precisa reiniciar)",
        [S_PORTSET_FILT_3P] = "Três pontos",
        [S_PORTSET_FILT_LIN] = "Linear",
        [S_PORTSET_FILT_NONE] = "Nenhum",
        [S_PORTSET_HUDPOINT] = "Filtro pontual na interface",
        [S_PORTSET_ALTASSETS] = "Recursos alternativos",
        [S_PORTSET_NOSTAR] = "Sem interpolação do campo de estrelas",
        [S_PORTSET_NOGAMMA] = "Sem aumento de gama (Precisa reiniciar)",
        [S_PORTSET_NOLOD] = "Sem nível de detalhe (LOD)",
        [S_PORTSET_FACES] = "Cabeças nas Arwings o tempo todo",
        [S_PORTSET_REDRADIO] = "Fundo vermelho no rádio dos inimigos",
        [S_PORTSET_COCKPIT] = "Opacidade do cockpit",
        [S_PORTSET_MACBETH] = "Macbeth: correção da câmera no fim",
        [S_PORTSET_SZACTOR] = "Sector Z: gerar todos os atores",
        [S_PORTSET_SZMISSILE] = "Sector Z: bug da cutscene do míssil",
        [S_PORTSET_BETABOMB] = "Beta: explosão da bomba",
        [S_PORTSET_BETACOIN] = "Beta: moeda",
        [S_PORTSET_BETAGAUGE] = "Beta: medidor de boost",
        [S_PORTSET_RADIO] = "Caixa de rádio",
        [S_PORTSET_RADIO_ORIG] = "Original",
        [S_PORTSET_RADIO_EXPAND] = "Expandir",
        [S_PORTSET_HUDAR] = "Proporção do HUD",
        [S_PORTSET_HUD_EXPAND] = "Expandir",
        [S_PORTSET_HUDX] = "Horizontal",
        [S_PORTSET_HUDY] = "Vertical",
        [S_PORTSET_ILIVES] = "Vidas infinitas",
        [S_PORTSET_INVINC] = "Invencível",
        [S_PORTSET_UWINGS] = "Asas inquebráveis",
        [S_PORTSET_IBOMBS] = "Bombas infinitas",
        [S_PORTSET_IBOOST] = "Boost/freio infinitos",
        [S_PORTSET_HYPER] = "Hiper laser",
        [S_PORTSET_LASER] = "Alcance do laser",
        [S_PORTSET_RAPID] = "Tiro rápido",
        [S_PORTSET_LCHARGE] = "Segure L para carregar",
        [S_PORTSET_SELFDE] = "Botão de autodestruição",
        [S_PORTSET_FALCO] = "Começar com Falco morto",
        [S_PORTSET_SLIPPY] = "Começar com Slippy morto",
        [S_PORTSET_PEPPY] = "Começar com Peppy morto",
        [S_PORTSET_SCOREED] = "Editor de pontuação",
        [S_PORTSET_SCORE] = "Pontuação",
        [S_PORTSET_LEVSEL] = "Seletor de fase",
        [S_PORTSET_SKIPBR] = "Pular briefing",
        [S_PORTSET_EXPERT] = "Modo Expert",
        [S_PORTSET_JUKEBOX] = "Jukebox de efeitos",
        [S_EMB_PORTSET_SK] = "Configurações do SpaghettiKart",
        [S_PORTSET_NOCULL] = "Desativar culling",
        [S_PORTSET_FARFRUST] = "Distância de desenho sem culling",
        [S_PORTSET_STARTUP] = "Comportamento ao iniciar",
        [S_PORTSET_START_BOTH] = "As duas introduções",
        [S_PORTSET_START_AUTH] = "Autêntico",
        [S_PORTSET_START_MENU] = "Menu inicial",
        [S_PORTSET_START_MAIN] = "Menu principal",
        [S_PORTSET_PAKSCREEN] = "Tela do Controller Pak",
        [S_PORTSET_HARDCPU] = "CPU mais difícil",
        [S_PORTSET_NORUBBER] = "Desativar rubberbanding",
        [S_PORTSET_CUSTOMCC] = "CC personalizado",
        [S_PORTSET_CCVAL] = "Valor de CC",
        [S_PORTSET_LOOKBACK] = "Câmera para trás (C-Esquerda)",
        [S_PORTSET_MPNOCUTS] = "Sem cortes no multijogador",
        [S_PORTSET_UNIQUECHAR] = "Personagens únicos",
        [S_PORTSET_NOITEMBOX] = "Sem caixas de item",
        [S_PORTSET_MARTY] = "Todos os Thwomps são Marty",
        [S_PORTSET_BOMBCHASE] = "Todos os Bomb Karts perseguem",
        [S_PORTSET_GOFISH] = "Pegue os troféus!",
        [S_PORTSET_TRAINS] = "Trens",
        [S_PORTSET_CARRIAGES] = "Vagões",
        [S_PORTSET_TENDER] = "Trem com tênder",
        [S_PORTSET_TRUCKS] = "Caminhões",
        [S_PORTSET_BUSES] = "Ônibus",
        [S_PORTSET_TANKERS] = "Caminhões-tanque",
        [S_PORTSET_CARS] = "Carros",
        [S_PORTSET_SHELLS] = "Cascos atiram reto",
        [S_PORTSET_FIXVIS] = "Corrigir visual (lâmpada de Banshee Boardwalk)",
        [S_PORTSET_SPEEDO] = "Velocímetro digital",
        [S_PORTSET_SKVER] = "Mostrar versão do SpaghettiKart",
        [S_EMB_PORTSET_SM64] = "Configurações do sm64ex",
        [S_PORTSET_AUDIO] = "Áudio",
        [S_PORTSET_VOL_MASTER] = "Volume geral",
        [S_PORTSET_VOL_MUSIC] = "Volume da música",
        [S_PORTSET_VOL_SFX] = "Volume dos efeitos",
        [S_PORTSET_VOL_ENV] = "Volume do ambiente",
        [S_PORTSET_SKIPINTRO] = "Pular introdução",
        [S_EMB_PORTSET_MM] = "Configurações do 2 Ship 2 Harkinian",
        [S_PORTSET_MM_FILESEL] = "Ir direto à seleção de arquivo",
        [S_PORTSET_MM_INTROSEQ] = "Pular sequência inicial",
        [S_PORTSET_MM_FASTTEXT] = "Texto rápido",
        [S_PORTSET_MM_PUTAWAY] = "Guardar item na hora",
        [S_PORTSET_MM_DPAD] = "Equipar pelo direcional",
        [S_PORTSET_MM_AUTOSAVE] = "Salvamento automático",
        [S_PORTSET_MM_AUTOSAVEMIN] = "Intervalo do salvamento (minutos)",
        [S_PORTSET_MM_KAFEI] = "Jogar como Kafei",
        [S_PORTSET_MM_MASKS] = "Máscaras",
        [S_PORTSET_MM_FDANY] = "Máscara Fierce Deity em qualquer lugar",
        [S_PORTSET_MM_BUNNY] = "Bunny Hood persistente",
        [S_PORTSET_MM_SWIM] = "Máscaras ao nadar",
        [S_PORTSET_MM_IHEALTH] = "Vida infinita",
        [S_PORTSET_MM_IMAGIC] = "Magia infinita",
        [S_PORTSET_MM_IRUPEES] = "Rupees infinitas",
        [S_PORTSET_MM_ICONSUM] = "Consumíveis infinitos",
        [S_PORTSET_MM_ELEGY] = "Elegy of Emptiness em qualquer lugar",
        [S_PORTSET_PORTRAITS] = "Retratos de resultado em widescreen",
        [S_PORTSET_MOONJUMP] = "Pulo lunar",
        [S_PORTSET_NOWALL] = "Desativar colisão com paredes",
        [S_PORTSET_MINH] = "Altura mínima",
        [S_PORTSET_DEBUG] = "Modo de depuração",
        [S_PORTSET_GAMEFPS] = "Mostrar FPS do jogo",
        [S_RW_REWIND] = "Retroceder",
        [S_RW_FF] = "Avançar",
        [S_RW_SUSPEND] = "Menu de suspensão",
        [S_RW_APPLY] = "Aplicar",
        [S_RW_BACK] = "Voltar",
        [S_RW_SELECT] = "Selecionar",
        [S_PAD_CONTROLLER] = "Controle",
        [S_PAD_CONNECTED] = "%s conectado",
        [S_PAD_CONNECTED_PLAYER] = "%s conectado (Jogador %d)",
        [S_PAD_DISCONNECTED] = "%s desconectado",
        [S_PAD_DISCONNECTED_PLAYER] = "%s desconectado (Jogador %d)",
        [S_LIVE_CLOSE] = "Fechar %s?",
        [S_LIVE_YES] = "Sim",
        [S_LIVE_NO] = "Não",
        [S_PWR_SHUTDOWN] = "Desligar",
        [S_PWR_CLOSE] = "Fechar o NSO",
        [S_PWR_CANCEL] = "Cancelar",
        [S_BAR_DOWNLOADS] = "Downloads",
        [S_BAR_SHUTDOWN] = "Desligar",
        [S_BAR_CONTROLLERS] = "Controles",
        [S_DL_DOWNLOAD] = "Baixar",
        [S_DL_ST_SYSTEM] = "Baixando o sistema...",
        [S_DL_ST_GAME] = "Preparando %s...",
        [S_DL_DONE] = "Download de %s concluído",
        [S_DL_FAILED] = "Falha no download de %s",
        [S_DL_GAME_DONE] = "%s está pronto",
        [S_DL_EMPTY] = "O repositório do sistema está vazio: nada novo para copiar",
        [S_DL_G_WAIT] = "Aguardando",
        [S_DL_G_BUILDING] = "Compilando...",
        [S_DL_G_READY] = "Pronto",
        [S_DL_G_INSTALLED] = "Já instalado",
        [S_DL_G_NO_ROM] = "ROM ausente",
        [S_DL_G_FAILED] = "Falhou",
        [S_CTL_TITLE] = "Controles",
        [S_CTL_KEYBOARD] = "Teclado",
        [S_CTL_GRIP] = "Mudar empunhadura/ordem",
        [S_CTL_SEARCH] = "Procurar controles",
        [S_CTL_MAPPING] = "Mapeamento de botões",
        [S_CTL_GRIP_PROMPT] = "Aperte um botão no controle do Jogador %d",
        [S_CTL_GRIP_DONE] = "Aperte B no teclado ou num controle já definido para terminar",
        [S_CTL_BT_SCANNING] = "Procurando...",
        [S_CTL_BT_NONE] = "Nenhum dispositivo Bluetooth encontrado ainda",
        [S_CTL_BT_MISSING] = "Bluetooth indisponível",
        [S_CTL_BT_PAIRING] = "Pareando %s...",
        [S_CTL_BT_TRUSTING] = "Confiando em %s...",
        [S_CTL_BT_CONNECTING] = "Conectando %s...",
        [S_CTL_BT_OK] = "%s conectado",
        [S_CTL_BT_FAIL] = "Não foi possível conectar %s",
        [S_CTL_BT_PAIRED] = "Pareado",
        [S_CTL_BT_SAVED] = "Salvo",
        [S_CTL_BT_CONNECTED] = "Conectado",
        [S_CTL_BT_REMOVE] = "Remover",
        [S_CTL_BT_REMOVE_ASK] = "Remover %s?",
        [S_CTL_BT_REMOVING] = "Removendo %s...",
        [S_CTL_BT_REMOVED] = "%s removido",
        [S_CTL_BT_REMOVE_FAIL] = "Não foi possível remover %s",
        [S_CTL_SEC_CONSOLE] = "Console",
        [S_CTL_SEC_PADS] = "Controles",
        [S_CTL_MAP_CONTROLLER] = "Controle",
        [S_CTL_TEACH] = "Mapear Controle",
        [S_CTL_TEACH_PRESS] = "Aperte %s",
        [S_CTL_TEACH_HINT] = "Sem apertar por 6 segundos, pula. Esc cancela.",
        [S_CTL_TEACH_DONE] = "Botões salvos para %s",
        [S_CTL_TEACH_SET] = "Mapeado",
        [S_CTL_TEACH_DEFAULT] = "Padrão",
        [S_CTL_BACK] = "Voltar",
        [S_CTL_OK] = "OK",
        [S_TAB_PORTS] = "Ports para PC",
        [S_TAB_DECOMPS] = "Decomps",
        [S_TAB_EMU] = "Scraper",
        [S_TAB_STATS] = "Estatísticas",
        [S_TAB_PLACEHOLDER] = "Nada aqui ainda.",
        [S_STATUS_LEGEND] = "    🅑 Voltar      🅐 Confirmar   ",
        [S_STATUS_LEGEND_SCRAPER] = "    󰰱 Baixar todas      🅑 Voltar      🅐 Confirmar   ",
        [S_EMU_NO_ROMS] = "Nenhuma ROM em %s",
        [S_EMU_CHOOSE] = "Escolher capa",
        [S_STATUS_LEGEND_PORTS] = "    🅑 Voltar   ",
        [S_PORTS_NONE] = "Nenhum port de PC para %s",
        [S_STATUS_LEGEND_PORTS_GET] = "    🅑 Voltar      🅐 Preparar   ",
        [S_PORT_NOT_READY] = "Ainda não está pronto",
        [S_PORT_GETTING] = "Preparando...",
        [S_PORT_READY] = "Pronto para jogar",
        [S_PORT_FAILED] = "Não foi possível preparar. Verifique a conexão e tente de novo",
        [S_PORT_NEEDS_ROM] = "Pronto. Coloque a sua própria ROM deste jogo em %s",
        [S_PORT_BUILD_NEEDS_ROM] = "Coloque a sua própria ROM deste jogo em %s",
        [S_PORT_MISSING] = "Falta para compilar: %s",
        [S_PORT_BUILD_FAILED] = "A compilação falhou. Log: %s/build.log",
        [S_EMU_DOWNLOAD_ALL] = "Baixar todas as capas",
        [S_EMU_START_COVERS] = "Baixar capas (%d)",
        [S_SCRAPE_NO_ART] = "Nenhuma capa encontrada",
        [S_UPD_AVAILABLE] = "Nova versão %s disponível",
        [S_UPD_INSTALLING] = "Atualizando para %s",
        [S_UPD_FAILED] = "Falha na atualização",
        [S_UPD_BADGE] = "Atualização disponível",
        [S_UPD_TITLE] = "Atualizações",
        [S_UPD_SEC_VERSION] = "Versão",
        [S_UPD_SEC_NEWS] = "Novidades",
        [S_UPD_INSTALLED] = "Instalada",
        [S_UPD_LATEST] = "Mais recente",
        [S_UPD_ST_CHECKING] = "Procurando atualizações...",
        [S_UPD_ST_LATEST] = "O NSO está atualizado",
        [S_UPD_ST_OFFLINE] = "Não foi possível procurar atualizações",
        [S_UPD_ST_OFFLINE_HINT] = "Verifique sua conexão com a internet e tente de novo.",
        [S_UPD_ST_AVAILABLE] = "Atualização disponível: %s",
        [S_UPD_ST_DOWNLOADING] = "Baixando %s...",
        [S_UPD_ST_VERIFYING] = "Verificando o download...",
        [S_UPD_ST_APPLYING] = "Instalando...",
        [S_UPD_ST_RESTARTING] = "Reiniciando o NSO...",
        [S_UPD_ST_FAILED] = "Falha na atualização. Nada foi alterado.",
        [S_UPD_RESTART] = "Requer reinício: o NSO reinicia sozinho para concluir.",
        [S_UPD_RESTART_NOW] = "Pronto. O NSO reinicia agora para aplicar a atualização.",
        [S_UPD_ROW_UPDATE] = "Atualizar e reiniciar",
        [S_UPD_ROW_CHECK] = "Procurar de novo",
        [S_UPD_MORE] = "...e mais %d mudanças",
        [S_UPD_NO_NOTES] = "Esta versão não tem notas.",
        [S_UPD_NOTES_LATER] = "As mudanças aparecem aqui quando sair uma nova versão.",
        [S_UPD_DEV] = "Versão de desenvolvimento: atualize com git.",
        [S_UPD_KEEP] = "Você pode sair desta tela: a atualização continua.",
        [S_UPD_NEW] = "Nova",
        [S_UPD_CURRENT] = "Atualizado",
        [S_SCRAPE_STEP_DATES] = "Datas de lançamento…",
        [S_SCRAPE_STEP_INDEX] = "Índice de imagens…",
    },
};

static NsoLang lang_current = LANG_EN;

void Lang_Set(NsoLang lang) { lang_current = (lang >= 0 && lang < LANG_COUNT) ? lang : LANG_EN; }
NsoLang Lang_Get(void) { return lang_current; }

const char *T(StrId id)
{
    const char *s;
    if (id < 0 || id >= S_COUNT) return "";
    s = nso_strings[lang_current][id];
    if (!s || !s[0]) s = nso_strings[LANG_EN][id];
    return s ? s : "";
}

NsoLang Lang_Parse(const char *text)
{
    const char *p = text;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
        if (len >= 9 && strncmp(p, "language=", 9) == 0) {
            const char *v = p + 9;
            size_t vl = len - 9;
            if ((vl == 2 && strncmp(v, "pt", 2) == 0) || (vl == 5 && strncmp(v, "pt-BR", 5) == 0)) return LANG_PT;
            return LANG_EN;
        }
        p = e ? e + 1 : NULL;
    }
    return LANG_EN;
}

NsoLang Lang_Load(const char *path)
{
    char *text = path ? Cfg_ReadAll(path) : NULL;   /* the whole file: the key can be past the first lines */
    NsoLang lang = text ? Lang_Parse(text) : LANG_EN;
    free(text);
    return lang;
}

bool Lang_Save(const char *path, NsoLang lang)
{
    return Cfg_SaveKey(path, "language", lang == LANG_PT ? "pt-BR" : "en");
}

/* Length of line p (without '\n') with trailing CR / spaces trimmed. */
static size_t cfg_line_len(const char *p, const char **next)
{
    const char *e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    *next = e ? e + 1 : NULL;
    while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
    return len;
}

static bool cfg_line_is(const char *p, size_t len, const char *key, size_t kl)
{
    return len > kl && strncmp(p, key, kl) == 0 && p[kl] == '=';
}

bool Cfg_Get(const char *text, const char *key, char *dst, size_t n)
{
    size_t kl = key ? strlen(key) : 0;
    const char *p = text;
    if (!kl || !dst || !n) return false;
    while (p && *p) {
        const char *next;
        size_t len = cfg_line_len(p, &next);
        if (cfg_line_is(p, len, key, kl)) {
            size_t vl = len - kl - 1;
            if (vl >= n) vl = n - 1;
            memcpy(dst, p + kl + 1, vl);
            dst[vl] = '\0';
            return true;
        }
        p = next;
    }
    return false;
}

bool Cfg_Put(const char *text, const char *key, const char *value, char *out, size_t n)
{
    size_t kl = key ? strlen(key) : 0, used = 0;
    bool done = false;
    const char *p = text ? text : "";
    if (!kl || !out || !n) return false;
    out[0] = '\0';
    while (*p) {
        const char *next;
        size_t len = cfg_line_len(p, &next);
        int w;
        if (cfg_line_is(p, len, key, kl)) {
            if (done) { p = next ? next : ""; continue; }   /* drop duplicates */
            w = snprintf(out + used, n - used, "%s=%s\n", key, value ? value : "");
            done = true;
        } else {
            w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
        }
        if (w < 0 || (size_t)w >= n - used) return false;
        used += (size_t)w;
        p = next ? next : "";
    }
    if (!done) {
        int w = snprintf(out + used, n - used, "%s=%s\n", key, value ? value : "");
        if (w < 0 || (size_t)w >= n - used) return false;
    }
    return true;
}

bool Cfg_Remove(const char *text, const char *key, char *out, size_t n)
{
    size_t kl = key ? strlen(key) : 0, used = 0;
    const char *p = text ? text : "";
    if (!kl || !out || !n) return false;
    out[0] = '\0';
    while (*p) {
        const char *next;
        size_t len = cfg_line_len(p, &next);
        if (!cfg_line_is(p, len, key, kl)) {
            int w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
            if (w < 0 || (size_t)w >= n - used) return false;
            used += (size_t)w;
        }
        p = next ? next : "";
    }
    return true;
}

bool Cfg_RetroScreenLoad(const char *text, const char *id, bool *pixel, bool *scanlines)
{
    char key[64], v[32];
    if (pixel) *pixel = true;
    if (scanlines) *scanlines = true;
    if (!id || !id[0]) return true;
    snprintf(key, sizeof(key), "%s.screen_ver", id);
    if (!Cfg_Get(text, key, v, sizeof(v)) || strcmp(v, NSO_RETRO_SCREEN_VER) != 0)
        return true;
    snprintf(key, sizeof(key), "%s.pixel", id);
    if (pixel && Cfg_Get(text, key, v, sizeof(v))) *pixel = strcmp(v, "0") != 0;
    snprintf(key, sizeof(key), "%s.scanlines", id);
    if (scanlines && Cfg_Get(text, key, v, sizeof(v))) *scanlines = strcmp(v, "0") != 0;
    return false;
}

bool Cfg_RetroScreenStamp(const char *text, const char *id, char *out, size_t n)
{
    static char a[65536], b[65536], c[65536];
    char key[64];
    if (!id || !id[0] || !out || !n) return false;
    snprintf(key, sizeof(key), "%s.pixel", id);
    if (!Cfg_Put(text ? text : "", key, "1", a, sizeof(a))) return false;
    snprintf(key, sizeof(key), "%s.scanlines", id);
    if (!Cfg_Put(a, key, "1", b, sizeof(b))) return false;
    snprintf(key, sizeof(key), "%s.screen_ver", id);
    if (!Cfg_Put(b, key, NSO_RETRO_SCREEN_VER, c, sizeof(c))) return false;
    snprintf(key, sizeof(key), "%s.screen", id);
    return Cfg_Remove(c, key, out, n);
}

char *Cfg_ReadAll(const char *path);
bool Cfg_WriteAll(const char *path, const char *text);
bool Cfg_SetKey(char **text, const char *key, const char *value);

/* The layout hooks and the global config file (Cfg_SetLayout, registered by main.c). */
static char Cfg_GlobalPath[2112];
static const char *(*cfg_owner_scan)(const char *key, char *out, size_t n);
static void (*cfg_file_scan)(Cfg_FileEach each, void *u);

void Cfg_SetLayout(const char *globalPath,
                   const char *(*ownerOf)(const char *key, char *out, size_t n),
                   void (*eachFile)(Cfg_FileEach each, void *u))
{
    cfg_owner_scan = ownerOf;
    cfg_file_scan = eachFile;
    snprintf(Cfg_GlobalPath, sizeof(Cfg_GlobalPath), "%s", globalPath ? globalPath : "");
}

/* Make a directory tree (POSIX mkdir; the headless tests link no raylib). */
static void Cfg_MakeTree(const char *path)
{
    char cur[1200];
    size_t len = strlen(path);
    if (!len || len >= sizeof cur) return;
    memcpy(cur, path, len + 1);
    for (char *p = cur + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir(cur, 0755);
        *p = '/';
    }
    mkdir(cur, 0755);
}

static void Cfg_MakeParent(const char *path)
{
    char dir[2200];
    char *slash;
    snprintf(dir, sizeof(dir), "%s", path);
    slash = strrchr(dir, '/');
    if (slash) *slash = '\0';
    Cfg_MakeTree(dir);
}

static bool Cfg_IsGlobalPath(const char *path)
{
    return Cfg_GlobalPath[0] && path && path[0] && strcmp(path, Cfg_GlobalPath) == 0;
}

bool Cfg_OwnerPath(const char *key, char *out, size_t n)
{
    if (out && n) out[0] = '\0';
    if (!key || !key[0] || !cfg_owner_scan) return false;
    if (!cfg_owner_scan(key, out, n)) return false;
    return out[0] != '\0';
}

/* One file read verbatim (no layout merge). */
static char *Cfg_ReadRaw(const char *path)
{
    FILE *f = path ? fopen(path, "r") : NULL;
    size_t len = 0, cap = 4096;
    char *text = malloc(cap);
    if (!text) { if (f) fclose(f); return NULL; }
    while (f) {
        size_t got;
        if (cap - len < 2048) {
            char *t = realloc(text, cap * 2);
            if (!t) { free(text); fclose(f); return NULL; }
            text = t;
            cap *= 2;
        }
        got = fread(text + len, 1, cap - len - 1, f);
        len += got;
        if (got == 0) { fclose(f); f = NULL; }
    }
    text[len] = '\0';
    return text;
}

/* Growable text buffer, for the merge and the split. */
typedef struct { char *text; size_t len, cap; } Cfg_Buf;

static void Cfg_BufAppend(Cfg_Buf *b, const char *s)
{
    size_t add = strlen(s);
    size_t need = b->len + add + (b->len ? 1 : 0) + 1;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < need) cap *= 2;
        char *t = realloc(b->text, cap);
        if (!t) return;
        b->text = t;
        b->cap = cap;
    }
    if (b->len) b->text[b->len++] = '\n';
    memcpy(b->text + b->len, s, add);
    b->len += add;
    b->text[b->len] = '\0';
}

static void Cfg_AppendPath(const char *path, void *u)
{
    char *more = Cfg_ReadRaw(path);
    if (more && more[0]) Cfg_BufAppend((Cfg_Buf *)u, more);
    free(more);
}

/* The whole config: the global file plus, with a layout, every owner file main.c lists. */
char *Cfg_ReadAll(const char *path)
{
    char *text = Cfg_ReadRaw(path);
    if (!text || !cfg_file_scan || !Cfg_IsGlobalPath(path)) return text;
    Cfg_Buf b = { .text = NULL, .len = 0, .cap = 0 };
    Cfg_BufAppend(&b, text);
    free(text);
    cfg_file_scan(Cfg_AppendPath, &b);
    return b.text ? b.text : Cfg_ReadRaw(path);
}

static bool Cfg_WriteRaw(const char *path, const char *text)
{
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f) return false;
    bool ok = fputs(text ? text : "", f) >= 0;
    return (fclose(f) == 0) && ok;
}

/* Splits text: every "key=value" line whose key has an owner (Cfg_SetLayout) goes to that
 * owner's file, merged into whatever is already there; the rest stays in the global file.
 * Used by Cfg_WriteAll on the global path and by the startup split of the old nso.cfg. */
static bool Cfg_SplitWrite(const char *text)
{
    struct { char rel[2112]; char *buf; } owners[64];
    int nOwners = 0;
    bool ok = true;
    Cfg_Buf global = { .text = NULL, .len = 0, .cap = 0 };
    for (const char *p = text ? text : ""; *p; ) {
        const char *eol = strchr(p, '\n');
        size_t lineLen = eol ? (size_t)(eol - p) : strlen(p);
        char line[4096], key[512], owner[2112], value[4096];
        bool routed = false;
        const char *eq;
        if (lineLen >= sizeof line) lineLen = sizeof line - 1;
        memcpy(line, p, lineLen);
        line[lineLen] = '\0';
        eq = strchr(line, '=');
        if (eq && eq != line && line[0] != '#' && line[0] != ' ' && line[0] != '\t'
            && cfg_owner_scan && (size_t)(eq - line) < sizeof key) {
            memcpy(key, line, (size_t)(eq - line));
            key[eq - line] = '\0';
            routed = Cfg_OwnerPath(key, owner, sizeof owner);
        }
        if (!routed) {
            Cfg_BufAppend(&global, line);
        } else if (nOwners < (int)(sizeof owners / sizeof *owners)) {
            int slot = -1;
            size_t vl;
            for (int i = 0; i < nOwners; i++) if (strcmp(owners[i].rel, owner) == 0) slot = i;
            if (slot < 0) {
                slot = nOwners++;
                snprintf(owners[slot].rel, sizeof owners[slot].rel, "%s", owner);
                owners[slot].buf = NULL;   /* new slot: the array is uninitialized */
            }
            if (!owners[slot].buf) owners[slot].buf = Cfg_ReadRaw(owner);
            if (!owners[slot].buf) owners[slot].buf = calloc(1, 1);
            vl = strlen(eq + 1);
            if (vl >= sizeof value) vl = sizeof value - 1;
            memcpy(value, eq + 1, vl);
            value[vl] = '\0';
            if (!Cfg_SetKey(&owners[slot].buf, key, value)) ok = false;
        } else {
            Cfg_BufAppend(&global, line);   /* overflow: keep the key in the global file */
        }
        p = eol ? eol + 1 : p + lineLen;
    }
    if (global.len) Cfg_BufAppend(&global, "");   /* text files end with a newline */
    Cfg_MakeParent(Cfg_GlobalPath);
    ok = Cfg_WriteRaw(Cfg_GlobalPath, global.text ? global.text : "") && ok;
    for (int i = 0; i < nOwners; i++) {
        char abs[2200], dir[2200];
        char *slash;
        memcpy(abs, owners[i].rel, sizeof(owners[i].rel));   /* rel is always terminated */
        memcpy(dir, abs, sizeof(abs));
        slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
        Cfg_MakeTree(dir);
        ok = Cfg_WriteRaw(abs, owners[i].buf ? owners[i].buf : "") && ok;
        free(owners[i].buf);
    }
    free(global.text);
    return ok;
}

bool Cfg_WriteAll(const char *path, const char *text)
{
    if (cfg_owner_scan && Cfg_IsGlobalPath(path)) return Cfg_SplitWrite(text);
    return Cfg_WriteRaw(path, text);
}

bool Cfg_SetKey(char **text, const char *key, const char *value)
{
    size_t n;
    char *out;
    bool ok;
    if (!text || !key || !key[0]) return false;
    n = (*text ? strlen(*text) : 0) + strlen(key) + (value ? strlen(value) : 0) + 4;
    out = malloc(n);
    if (!out) return false;
    ok = value ? Cfg_Put(*text ? *text : "", key, value, out, n) : Cfg_Remove(*text ? *text : "", key, out, n);
    if (!ok) { free(out); return false; }
    free(*text);
    *text = out;
    return true;
}

/* Reads and writes the whole file: an earlier fixed 4 KB buffer cut longer configs.
 * On the global path with a layout, the key's owner file is the one read and written. */
bool Cfg_SaveKey(const char *path, const char *key, const char *value)
{
    const char *target = path;
    char owner[2112];
    char *text;
    bool ok;
    if (cfg_owner_scan && Cfg_IsGlobalPath(path) && Cfg_OwnerPath(key, owner, sizeof owner))
        target = owner;
    Cfg_MakeParent(target);
    text = Cfg_ReadRaw(target);
    ok = text && Cfg_SetKey(&text, key, value ? value : "") && Cfg_WriteRaw(target, text);
    free(text);
    return ok;
}

void Msg_Clear(NsoMsg *m) { m->id = -1; m->n = 0; m->arg[0] = '\0'; }

void Msg_Set(NsoMsg *m, int id, int n, const char *arg)
{
    m->id = id;
    m->n = n;
    snprintf(m->arg, sizeof(m->arg), "%s", arg ? arg : "");
}

void Msg_Format(const NsoMsg *m, char *dst, size_t size)
{
    const char *fmt;
    if (!dst || size == 0) return;
    dst[0] = '\0';
    if (!m || m->id < 0 || m->id >= S_COUNT) return;
    fmt = T((StrId)m->id);
    if (strstr(fmt, "%d")) {
        snprintf(dst, size, fmt, m->n);
    } else if (strstr(fmt, "%s")) {
        snprintf(dst, size, fmt, m->arg);
    } else if (m->arg[0]) {
        snprintf(dst, size, "%s: %s", fmt, m->arg);
    } else {
        snprintf(dst, size, "%s", fmt);
    }
}

#endif /* LANG_IMPLEMENTATION_ONCE */
#endif /* LANG_IMPLEMENTATION */
