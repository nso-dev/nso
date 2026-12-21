# NSO Systems: definition, integration and architecture

This document describes what a **system** is in NSO (Nintendo Switch Online-style
launcher), what it does, how it reaches the user's machine, how it is programmed,
and how it fits into the host. It is written from the source in this directory,
not from a design document: every claim below is tied to a file and symbol so it
can be verified. Where the code and the documented intent disagree, the
disagreement is called out explicitly.

---

## Contents

1. [Executive summary](#1-executive-summary)
2. [What a "system" is](#2-what-a-system-is)
3. [Two representations: compiled-in vs. data-driven](#3-two-representations-compiled-in-vs-data-driven)
4. [Directory layout and ownership](#4-directory-layout-and-ownership)
5. [How NSO builds its in-memory system list](#5-how-nso-builds-its-in-memory-system-list)
6. [The download pipeline](#6-the-download-pipeline)
7. [Configuration, saves, covers and controller maps](#7-configuration-saves-covers-and-controller-maps)
8. [Game programming model: the `NsomodApi` ABI](#8-game-programming-model-the-nsomodapi-abi)
9. [The port build pipeline](#9-the-port-build-pipeline)
10. [Runtime integration: launch, embedding and the suspend menu](#10-runtime-integration-launch-embedding-and-the-suspend-menu)
11. [Software architecture (layer map)](#11-software-architecture-layer-map)
12. [Current state of this checkout](#12-current-state-of-this-checkout)
13. [Adding or extending a system](#13-adding-or-extending-a-system)
14. [Tests and verification](#14-tests-and-verification)
15. [Caveats and known gaps](#15-caveats-and-known-gaps)
16. [File index](#16-file-index)

---

## 1. Executive summary

A **system** is a *console/platform package*: a self-contained directory under
`systems/<id>/` that contributes one card to NSO's top-level system grid and a
catalog of games to NSO's game grid. A system owns

- an identity and presentation (`id`, `name`, card art, open sound, orientation),
- a catalog of games (titles, covers, install directories, module binaries),
- user-owned state (`roms/`, `config/`, `saves/`), and
- optionally, the source/build recipes for the PC ports that become playable
  games.

NSO itself ships with **no systems**. A system arrives as a download:
NSO clones a system repository into a temporary folder and copies its contents
into `systems/<id>/`. The games are not downloaded as binaries. Instead, each
game is *built locally* from a port's own source checkout against a ROM supplied
by the user, which is verified by exact size and SHA-1 and then embedded into an
in-process module (`lib<game>mod.so`). NSO loads that module with `dlopen()` and
runs it inside NSO's own window and event loop through a small C ABI
(`NsomodApi`, currently version 3).

Conceptually there are **two ways a system's metadata reaches the host**:

1. **Compiled-in (static registration)** — a `PlatformEntry` plus a `GameEntry[]`
   in a `systems/<id>/<id>.h` header, referenced from `src/main.c`. This is what
   the current release actually uses.
2. **Data-driven (downloaded definitions)** — plain `system.cfg` and
   `catalog.cfg` key/value files parsed by `src/sysdata.h`. This machinery exists
   and is unit-tested but is **not wired into `main.c` in this checkout** (see
   [§12](#12-current-state-of-this-checkout) and
   [§15](#15-caveats-and-known-gaps)).

The word "system" also appears in a few generic host helpers (`sysstatus.h`,
per-system settings arrays, `SYSLIST_*`). Those are mechanisms that operate *on*
systems, not systems themselves; they are covered where relevant.

---

## 2. What a "system" is

### 2.1 The host-side data model

`src/nso.h` defines the two structs a compiled-in system is made of:

```c
typedef struct {
    const char *id;             /* "nes", ... */
    const char *name;           /* "NES" */
    const char *imagePath;      /* main-menu card art */
    Texture2D texture;          /* filled at runtime by Nso_PlatformInit */
    Color bg;                   /* card fill sampled from the art's edge */
    SlotOrientation orient;     /* SLOT_ORIENT_USA (landscape 4:3) or
                                   SLOT_ORIENT_JAPAN (portrait 3:4) */
    const char *openSoundPath;  /* optional system-open sound */
} PlatformEntry;

typedef struct {
    const char *title;
    const char *boxartPath;
    const char *dir;            /* NULL = display-only */
    const char *binary;         /* NULL = display-only */
    const char *stateDir;       /* NULL = no save states */
    int orient;                 /* INHERIT (-1), USA (0), JAPAN (1) */
    /* ... ROM import, embedRomKey, appDir, args, env, startKeys,
           externalMenu/Slots, crtHook, group, version ... */
    bool embeddedModule;        /* true = in-process module */
} GameEntry;
```

`src/main.c` bundles them:

```c
typedef struct {
    PlatformEntry *platform;
    GameEntry     *games;
    const int     *gameCount;
} System;
```

`Nso_ResolveOrient()` and `Nso_CoverAspect()` (`src/nso.h`) apply the rule that a
game's orientation overrides the platform's unless it is `SLOT_ORIENT_INHERIT`.
The orientation constant drives both grid art placement and the
resolution/orientation the game is placed at (`4:3` vs `3:4`).
`Nes_PlayOpenSound()` plays `SFX_NES` when a system is opened.

### 2.2 The download-side data model

`src/sysdata.h` defines the on-disk equivalent. `SysdefSystem` holds the header
(`id`, `name`, `image`, `orient`) and up to `SYSDEF_MAX_GAMES` (512)
`SysdefGame` entries. `SysdefGame` carries all the fields needed to display and
launch a game: `slug`, `title`, `boxart`, `dir`, `binary`, `stateDir`, `romSha1`,
`sourceDir`, `dataDir`, `romSize`, `orient`, `embedded`, and `build`. A game with
an empty `dir`/`binary` is display-only; `build = 1` means "compile it here from
`sourceDir` against the user's ROM"; `embedded = 1` means an in-process module.

### 2.3 The download catalog entry

`src/downloads.h` describes a system that can be fetched:

```c
typedef struct {
    const char *id;      /* systems/<id>/, the PlatformEntry id */
    const char *title;
    const char *maker;
    const char *url;     /* the system's repository */
} DlSystem;
```

In this checkout `dl_systems[]` has exactly one entry:

```c
{ "nes", "Nintendo Entertainment System", "Nintendo",
  "https://github.com/nso-dev/nso-nes" }
```

### 2.4 What a system does for the user

Once present, a system:

- contributes a selectable card to the home/system grid;
- defines a game grid with covers, sorting, favorites, hiding, and per-game
  version grouping;
- supplies the ROM identity (size + SHA-1) used to verify the user's ROM before a
  port is built;
- defines where the built module, saves, and per-game settings live;
- supplies a default controller map (`systems/<id>/config/nso.cfg`) used as the
  games' buttons (see [§7.4](#74-controller-maps) for the menu/game distinction);
- if it is NES, opts games into per-game pad overrides, the CRT Effect switch,
  and the "No Hardware Limits" option.

---

## 3. Two representations: compiled-in vs. data-driven

### 3.1 Compiled-in systems (the live path)

`systems/nes/nes.h` is an STB-style header. Defining `NES_IMPLEMENTATION` before
including it instantiates:

```c
PlatformEntry nes_platform = {
    .id = "nes",
    .name = "NES",
    .imagePath = "systems/nes/assets/nes.png",
    .orient = SLOT_ORIENT_JAPAN,
    .openSoundPath = "systems/nes/assets/nes_open.ogg",
};

GameEntry nes_games[] = { /* 6 titles, see below */ };
const int nes_game_count = ...;
```

`src/main.c` includes it with `#define NES_IMPLEMENTATION` and registers it in
`systems[]`. `MAX_SYSTEMS` and `SYSTEM_COUNT` are both `1`, and the array has a
single element `{ &nes_platform, nes_games, &nes_game_count }`. Adding a second
system therefore requires editing `main.c` (count, array, include) as well as
adding the header.

The six catalog games in `nes_games[]` are all `embeddedModule = true`:

| Slug / dir | Title | Module | Cover |
|---|---|---|---|
| `systems/nes/games/smbr` | Super Mario Bros | `libsmbrmod.so` | `smb.png` |
| `systems/nes/games/contra` | Contra | `libcontramod.so` | `contra.png` |
| `systems/nes/games/megaman` | Mega Man | `libmegamanmod.so` | `mm1.png` |
| `systems/nes/games/megaman2` | Mega Man 2 | `libmegaman2mod.so` | `mm2.png` |
| `systems/nes/games/megaman3` | Mega Man 3 | `libmegaman3mod.so` | `mm3.png` |
| `systems/nes/games/megaman4` | Mega Man 4 | `libmegaman4mod.so` | `mm4.png` |

`GameIsNesModule()` in `src/nso.h` recognises these by `embeddedModule` plus a
`dir` starting with `systems/nes/`; it gates per-game pad maps, the CRT switch,
and NES-specific options.

### 3.2 Data-driven systems (`sysdata.h`)

`src/sysdata.h` implements a plain-text schema, with no compression and no
dependencies beyond libc:

- `systems/<id>/system.cfg` — header lines:
  `id=`, `name=`, `image=`, `orient=` (`usa`/`japan`). If `image` is absent, a
  default `assets/images/systems/<id>/<id>.png` is synthesized.
- `systems/<id>/catalog.cfg` — game lines of the form
  `game.<slug>.<field>=<value>`, where `<field>` is one of `title`, `boxart`,
  `dir`, `binary`, `stateDir`, `romSha1`, `sourceDir`, `dataDir`, `romSize`,
  `orient`, `embedded`, `build`. Lines are read in file order; a slug is created
  on first appearance and subsequent fields fill it in.
- An index file of `id=`/`name=` lines is parsed by `Sysdata_ParseIndex()` for
  the Systems screen.

API:

```c
bool Sysdata_ParseSystem(const char *text, SysdefSystem *out);
bool Sysdata_ParseCatalog(const char *text, SysdefSystem *sys);
int  Sysdata_Downloaded(const char *root, char ids[][SYSDEF_MAX_ID], int cap);
bool Sysdata_Load(const char *root, const char *id, SysdefSystem *out);
int  Sysdata_ParseIndex(const char *text, ...);
```

`Sysdata_Load()` reads `system.cfg`, verifies its `id` matches the directory,
then reads `catalog.cfg`. `Sysdata_Downloaded()` scans for directories under
`systems/` that contain a `system.cfg` and returns their ids sorted.

**Important:** `sysdata.h` is not included by `src/main.c` and the current
`systems/nes/` directory has no `system.cfg`/`catalog.cfg`. The data-driven path
is a designed-and-tested facility that is dormant in this build. Do not assume a
new `system.cfg` alone will make a system appear today.

---

## 4. Directory layout and ownership

A fully installed system has this shape (paths are NSO-relative; `GetDataPath()`
resolves them against the binary's base directory):

```
systems/<id>/
  system.cfg            # data-driven header (dormant in this build)
  catalog.cfg           # data-driven game catalog (dormant in this build)
  <id>.h                # compiled-in platform + games (the live path)
  assets/
    <id>.png            # main-menu card art
    <id>_open.ogg       # optional open sound
  roms/                 # USER-OWNED: user's legally obtained ROMs
  config/               # USER-OWNED: settings, order, dates, favorites, etc.
  saves/                # USER-OWNED: legacy/global save states
  games/<slug>/
    <cover>.png         # cover art, shipped with the downloaded system
    lib<slug>mod.so     # locally built in-process module (build output)
    saves/              # USER-OWNED: this game's suspend points
    config/             # USER-OWNED: per-game settings (nso.cfg, crtgeom.cfg)
    screenshots/        # runtime output
  repos/<slug>/         # optional port source checkout for local builds
  runtime/              # optional shared headers used by ports
                        # (e.g. systems/nes/runtime/nes_limits.h)
```

In this checkout `systems/nes/repos/` holds seven source trees (`smbr`,
`contra`, `HippoMan`, `megaman`, `megaman2`, `megaman3`, `ninjagaiden`;
`HippoMan`, `megaman3` and `ninjagaiden` are not registered build ports), and
`systems/nes/roms/` holds 50 ROM folders. Historical release artifacts also sit
under `dist/` (for example `dist/systems/nes/smb/libnsosmb.so`,
`dist/ports/nso-compat-smb-linux-x86_64.tar.gz`, and old `dist/nso-0.2.*/`
trees containing `mednafen`/`mupen64plus`); those are not part of the current
`systems[]` registry.

User-owned directories are protected during updates. `Dl_CopyUpdate()` skips
`roms/`, `config/` and `saves/` at any depth, while replacing other files from
the fresh clone. The initial install uses `Dl_CopyTree(..., keep = true)`, so any
file already present is left untouched.

NSO itself ships **no ROMs and no copyrighted art** (README). Missing covers are
shown as a `?` placeholder.

---

## 5. How NSO builds its in-memory system list

Boot sequence relevant to systems (`src/main.c`, `main()`):

1. `InitWindow`, chdir to the base directory, ensure shader file, migrate old
   saves.
2. `InitSystems()` — at present only `PlatformArts_Load()`, which decodes the
   card art for the registered platforms (`Nso_PlatformInit` /
   `Nso_PlatformUpload`). It does **not** load every game's catalog.
3. The main loop runs; the home grid calls `Home_CountSystems()`.

`Home_CountSystems()` determines how many system cards are actually shown. It
walks `systems[]` but only counts an entry whose
`systems/<id>/assets/` directory exists on disk. A `config/` directory alone is
not enough: on a truly fresh install the home row is empty until a system is
downloaded. This is the "NSO ships with no systems" rule in code.

Per-system work is deliberately lazy. `System_Prepare(currentSystem)` (tracked
by `sysPrepared[]` in `src/transitions.h` and `src/main.c`) performs the
expensive per-system setup only when the user enters that system: loading its
games, covers, version groups and order. This keeps startup cheap when more
systems are compiled in.

`MAX_GAMES` is sized as `NSO_COUNT(nes_games) + SYSLIST_MAX`, where
`SYSLIST_MAX` is 4096 (`src/syslist.h`). `SYSLIST_*` is a mechanism for a system
to add wiki-like display rows to its list; it is not a system definition.

---

## 6. The download pipeline

The Downloads screen (`src/downloads_ui.h`, dock's cloud icon) has a card grid
and a system detail page. The worker flow is `Dl_Start()` → `Dl_SysWorker()` →
per-game build steps → notifications.

### 6.1 System step

`Dl_SysWorker()` runs off the UI thread:

1. `EnsureDirectoryTree("/tmp/nso")`.
2. `Pg_Mkdtemp("/tmp/nso", "system.", ...)` creates a unique temp directory.
3. Requires `git` (`Pg_Have("git")`).
4. `git clone --quiet --depth 1 <url> <tmp>/src` — a shallow clone.
5. `Dl_HasFiles(src)` reports whether the repository held anything besides
   `.git` (an empty clone is not an error, just "nothing to copy").
6. `Dl_CopyTree(src, dl.dest, true, &copied)` copies into
   `GetDataPath("systems/<id>/")` with `keep = true`:
   - `.git` and `build` are skipped at every level;
   - existing destination files are left alone;
   - file modes are preserved (an executable stays executable).
7. The temp tree is removed, `Home_CountSystems()` is re-run, and completion is
   signalled through `dl.finished`.

A downloadable system's id must match a compiled-in `PlatformEntry.id`;
`Dl_SysIndex()` returns `-1` when it does not, and the detail page simply has no
local catalog to draw. This is another reason a new system needs a `main.c`
registration today.

### 6.2 Game step

`Dl_Ports(id)` selects the `port_assets[]` entries whose `dir` starts with
`systems/<id>/games/`. For each, `Dl_GameState()` returns:

- `DL_GAME_READY` if the module already exists at `dir/file`;
- `DL_GAME_BUILD` if a matching ROM was found in `romDir`;
- `DL_GAME_NO_ROM` otherwise.

`Dl_GameStep()` skips installed games and those without a ROM, and starts the
port build (`portget_ui.h`) for the rest, one at a time. Each completed game and
the whole download raise a floating notification (`notify.h`).

### 6.3 Self-update

`UpdateAll_Start()` (`src/downloads_ui.h`, used by `src/selfupdate.h`) performs a
"update everything": it re-clones and `Dl_CopyUpdate()`s each **installed**
system (preserving `roms/`, `config/`, `saves/`), then rebuilds its ports using
the same `portget_ui.h` jobs, and only then updates the NSO binary itself. The
system step runs on a worker thread; the game builds are the normal port jobs
run sequentially.

---

## 7. Configuration, saves, covers and controller maps

### 7.1 Config layout

`src/lang.h` implements a small `key=value` config store with an optional
layout. `Cfg_SetLayout()` is installed in `main.c` with `Cfg_LayoutOwner()` and
`Cfg_LayoutFiles()`:

- `<sys>.game.<slug>.*` and `crteffect.<sys>.<slug>` →
  `systems/<sys>/games/<slug>/config/nso.cfg`;
- `<sys>.*` → `systems/<sys>/config/nso.cfg`;
- everything else (`ctrl.*`, `language`, keys of removed systems) has no
  layout owner and stays in the **global config at the NSO root**,
  `<base>/nso.cfg` (`Lang_ConfigPath()` in `main.c`).

The global file moved from `config/nso.cfg` to the root: `NsoConfig_ToRoot()`
moves it once and removes the now-empty `config/` folder. (The older comment at
`main.c:848` still says "global config/nso.cfg"; the code at `main.c:929-939` and
`Lang_ConfigPath()` are authoritative.) `Cfg_SaveKey()` is a read-modify-write
that keeps every other line. A one-time startup split (`NsoSplitConfig()`) moves
keys of the legacy flat file into their per-system/per-game owners.
`systems/nes/config/` currently holds `dates.txt`, `favorites.txt`, `nso.cfg`,
`order.txt`, `played.txt`, `versions.txt` (and `hidden.txt` is migrated when
present); per-game folders hold their own `nso.cfg` and, where used,
`crtgeom.cfg`.

Two more one-time startup migrations establish the per-system layout:
`SysCfg_MovePerSystem()` moves `config/<kind>-<id>.txt` to
`systems/<id>/config/<kind>.txt` for `dates`, `favorites`, `hidden`, `order`,
`played` and `versions`; `Roms_MovePerSystem()` moves `roms/<FOLDER>` into
`systems/<id>/roms/` using the pairs `nes/NES`, `snes/SNES`, `n64/N64`,
`gamecube/GameCube` — only the NES pair affects the active system list.

### 7.2 Saves / suspend points

For embedded games, save states are files under the game's `stateDir`
(`systems/<id>/games/<slug>/saves/`), named `Suspend point N.sav` with a `.bmp`
thumbnail (four slots, `EMBED_SLOTS`). `Saves_CopyOldPerGame()` migrates the old
`systems/<id>/saves/<slug>` layout. `stateDir = NULL` means no save states.

### 7.3 Covers

Covers are **not scraped or downloaded by NSO**. They ship with the downloaded
system in each game's own folder (`systems/<system>/games/<id>/<cover>.png`) and
are referenced by `GameEntry.boxartPath` / `SysdefGame.boxart`. A missing cover is
shown as a `?` placeholder. `src/covers.h` controls the order in which covers are
reloaded after returning from a game (visible screen, top, bottom, then middle)
so the grid is immediately usable.

### 7.4 Controller maps

`src/padmap.h` defines one `PadSys` per controller family — `PADSYS_NES`,
`PADSYS_SNES`, `PADSYS_N64`, `PADSYS_GC` — with the button list, defaults, and
save/load helpers. Config keys are `<id>.map.<button>.key/.pad/.js` plus
`<id>.map.joydev`; NSO stores the active system map under
`systems/<id>/config/nso.cfg`. NES games may additionally override it per game
with `nes.game.<slug>.map.*` (and `.turbo_a`/`.turbo_b`), edited from the suspend
menu's Controller screen (`padgame_ui.h`); `PadMap_IniMergeSys()` merges a system
map and a game map, and `Pad_GameMap()` selects the game's map over the system's.

The system map is primarily **the game's buttons**: `main.c`'s
`MenuPad_System()` selects `PADSYS_NES` for the active system and
`Embed_UseMenuPadMap()` hands it (with `Ctl_GameMap()`) to embedded games. Note
the source is not fully consistent here: `padmap.h` also defines
`PadMap_MenuIndex()` so menus can label Details/Sort/Sidebar actions on those
buttons, while `main.c:1949` states NSO's own menus use the fixed nav pad from
`ctl_ui.h` and do not read the system map. For the current NES-only build only
`PADSYS_NES` is selected; SNES/N64/GameCube descriptors are compiled and tested
but unreachable. N64 also exists as an *input-device profile* (`NsoPadProfile`,
`NSO_PAD_PROFILE_N64`, `src/n64pad.c`) for pad style/hints — this is not an N64
system.

---

## 8. Game programming model: the `NsomodApi` ABI

`sdk/nsomod.h` is the single ABI every in-process game module exports. The host
`dlopen()`s `systems/<id>/games/<slug>/lib<slug>mod.so` and looks up the entry
point `nsomod_get_api` (`NSOMOD_ENTRY`). The module owns the game; NSO owns the
window, menus, input, audio output, placement, rewind and save states.

Current version is `NSOMOD_API_VERSION 3`; NSO still loads version 2 modules
(`NSOMOD_API_VERSION_MIN 2`), reading their older `NsomodFrameV2` (no display
aspect). The core interface:

```c
typedef struct NsomodApi {
    int version;
    int fb_w, fb_h;          /* native frame size; NSO scales by whole numbers */
    double fps;              /* console frame rate */
    int channels;            /* 1 mono, 2 interleaved stereo */
    bool (*init)(const NsomodConfig *cfg);
    NsomodFrame (*frame)(const NsomodInput *p1);
    size_t (*audio_pull)(int16_t *out, size_t max);
    bool (*state_save)(const char *path);
    bool (*state_load)(const char *path);
    void (*shutdown)(void);
    bool keep_loaded;
} NsomodApi;
```

`init()` receives a `NsomodConfig` with `data_path` (runtime game data or the
module's own save directory) and `sample_rate` (0 = no audio). `frame()` returns
an `NsomodFrame`: a packed RGB24 buffer plus width/height and a display aspect
(`aspect_x:aspect_y`; `0:0` means `width:height`). NSO places and scales the
picture; the module never draws letterbox bars. `audio_pull()` copies the samples
produced since the last call. `state_save()`/`state_load()` are optional
port-owned save state files. `shutdown()` must stop and join any worker threads
that touch the module; `keep_loaded` lets a live session survive a return to
game selection (NSO skips `shutdown()` and calls `init()` again on re-entry).

Optional exports are discovered with `dlsym`, so adding them never breaks the
ABI. The notable ones:

| Export | Purpose |
|---|---|
| `nsomod_rumble`, `nsomod_rumble_pad` | motor level (per player) played on the pad |
| `nsomod_snapshot` | in-memory state blob for NSO's rewind |
| `nsomod_cvar` | per-port settings page (int/float get/set/save/apply) |
| `nsomod_present_fps`, `nsomod_did_logic`, `nsomod_will_logic`, `nsomod_skip_interp` | interpolation / presentation control |
| `nsomod_game_fps` | port's measured logic-frame rate |
| `nsomod_host_size`, `nsomod_set_target` | host window size and refresh cap |
| `nsomod_input_pads`, `nsomod_frame_dt` | per-tick 4-player input and real-time step |
| `nsomod_no_limits` | NES "No Hardware Limits" toggle |
| `nsomod_raylib_version`, `nsomod_frame_texture` | shared-raylib / zero-copy GPU texture path (v3) |
| `nsomod_probe` (test only) | console state for `tools/oracle.c` frame-by-frame comparison |

`src/embed.h` documents the rules for the shared-raylib path: the module does not
link raylib, never calls `InitWindow`/`CloseWindow` or raw GL, runs inside NSO's
GL context during `init()`/`frame()`, flushes its batch, and restores the
framebuffer/viewport/matrices before returning. With `nsomod_frame_texture` the
picture is an OpenGL texture in the host context that NSO copies once on the
GPU — no hidden window, no context switch, no CPU frame copy.

`systems/nes/runtime/nes_limits.h` is the shared header for the NES "No Hardware
Limits" option: off (default) the port is the console exactly (8 sprites/line,
lag frames, DMC pops); on, every sprite on a line is drawn, lag frames are
removed, and DMC pops are suppressed.

---

## 9. The port build pipeline

`src/repos.h` holds the PC Ports rows (`nso_repos[]`) shown in the Ports tab and
`src/portget.h` holds the corresponding build assets (`port_assets[]`, five
entries: SMBR, Contra, Mega Man, Mega Man 2, Mega Man 4). A `PortAsset` records:

- `repoDir` — the `nso_repos[].dir` shown in the UI,
- `dir`/`file` — the install dir and module filename (= `GameEntry.dir`/`binary`),
- `romDir`, `romSize`, `romSha1` — ROM verification data,
- `build` — 1 if compiled locally,
- `dataDir`, `sourceDir` — the game's save folder and the port's source checkout.

ROM verification: `PortGet_RomOk()` checks **exact file size then SHA-1**;
several accepted dumps are comma-separated in `romSha1`. `PortGet_FindRom()`
walks up to three folder levels under `romDir` using sorted names
(`systems/nes/roms/` by default). `PORTGET_TMP_REPOS` is `/tmp/nso/repos`, where
a port's disposable source clone lives at `PORTGET_TMP_REPOS/<system>/<id>`.

`Pg_Build()` in `src/portget_ui.h` implements the build, from C, off the UI
thread:

1. Create `dest = GetDataPath(a->dir)` and a `.nso-build.*` temp dir inside it;
   open `build.log` (removed on success, kept on failure).
2. `Pg_FetchSource()` obtains the port source into `<tmp>/src` (copying the
   checkout minus `.git`/`build`). A missing checkout is reported in `build.log`
   and `missing.txt` ("Clone it there ... and start again.").
3. Require `cc` (`missing.txt` when absent).
4. Stage NSO's adapter files where the port's `nobuild.c` can find them through
   `NSO_DIR=<tmp>/nso`:
   - `sdk/nsomod.h` (from `portsrc.h`),
   - `sdk/nsomod_glue.h` (from the base dir),
   - `nobuild.h` (from the base dir).
5. Compile the port's build tool and run it:
   ```
   cc -std=c23 -Wall -Wextra -Werror -I<tmp>/nso -o nobuild nobuild.c
   ./nobuild module <rom>
   ```
   with `<idUp>_RAYLIB_VERSION=<RAYLIB_VERSION>` and `NSO_DIR` in the
   environment.
6. Copy `<tmp>/src/build/<file>` to `dest/.<file>.new`, verify it is an ELF
   when the name ends in `.so`, then `rename()` it atomically to
   `dest/<file>`.
7. Remove the temp tree and the `/tmp` source clone.

The result is a module with the user's ROM embedded: after the build the ROM
path is no longer needed. NSO never ships the ROM or the game source archive.

---

## 10. Runtime integration: launch, embedding and the suspend menu

### 10.1 Two launch modes

`src/gamelaunch.h` handles **child-process games** (the historical external-port
path). It sets up environment variables for the child:

- `NSO_STATE_DIR` — where to write save states; `NSO_STATE_LOAD` — state to load
  at start;
- `NSO_MENU_PARENT_PID`, `NSO_PARENT_WINDOW_ID`, `NSO_MENU_DIR` — the external
  menu bridge protocol;
- `APP_FOLDER_PATH` for games with `appDir` (N64Recomp ports keep config/saves
  and the stored ROM there);
- CRT hook variables `NSO_CRTGEOM_SHADER`, `NSO_CRTGEOM_PARAMS`,
  `NSO_CRTGEOM_SCAN`, `NSO_CRTGEOM_PLAIN` for ports built with the CRT patch;
- plus per-game `args`, `env` (`@`-prefixed values are resolved to NSO-relative
  paths) and `startKeys` (X11 keysyms typed once for launchers that cannot start
  the game themselves).

`LaunchGame()` builds argv as `[nso --menu-launcher] <binary> [args...]` and
spawns it through `src/launch.h`; the `--menu-launcher` form re-enters NSO's
`menu_launcher.c` bridge (`NsoMenuLauncherMain()` in `main()`).

`src/embed.h` handles **in-process games** (`embeddedModule = true`), which is
what all current NES games use. `StartEmbeddedGame()` (`gamelaunch.h:439-501`)
resolves `dir/binary`, an optional config-supplied ROM/data path, and a data
path from `stateDir` or `dir`, then calls `Embed_Start(module, dataPath,
stateDir, stateLoad)` and enables the rewind tap. `Embed_Start()` `dlopen()`s the
module, calls `nsomod_get_api()`, then drives one game frame per console frame
from NSO's loop: the RGB24 framebuffer is uploaded to a texture and placed by
`Embed_DestRect*` (Pixel Perfect integer scaling, 4:3 fill, or CRT geometry);
audio samples feed a raylib `AudioStream`.

### 10.2 The suspend menu

Pressing End / Guide (or ZR) over an embedded game opens a Switch-Online-style
suspend menu over the blurred, dimmed, frozen frame. Items: Continue, Load /
Create Suspend Point, Restart, CRT Effect, Port Settings, Controller, (NES)
No Hardware Limits, Quit/Close. Save states are four slots under `stateDir`.
`Embed_StartExternal()` bridges to a child that supplies its own menu.

### 10.3 State transitions

`src/main.c` tracks the active game and system, `GameIsLaunchable()` (a game is
launchable when its module/binary is present and valid), and the enter/exit
animations (`src/enteranim.h`, `src/hideanim.h`, `src/transitions.h`). The Home
button (`src/home_ui.h`) returns from a game or overlay to the correct menu
level; `KEY_END` is reserved for the suspend menu and is never treated as Home.

---

## 11. Software architecture (layer map)

```
┌─────────────────────────────────────────────────────────────────────────┐
│ UI (main.c single translation unit, Raylib)                             │
│  home_ui  details_ui  sidebar_ui  sysmenu_ui  downloads_ui  portget_ui  │
│  padui/padgame_ui  version_ui  sortpanel  statuspanel  covers          │
├─────────────────────────────────────────────────────────────────────────┤
│ System model / runtime                                                  │
│  nso.h (PlatformEntry, GameEntry)   main.c systems[]/System_Prepare     │
│  sysdata.h (dormant cfg loader)     gamelaunch.h (child)  embed.h (dlopen)│
│  padmap.h  lang.h/Cfg layout  order/fav/hide/savestate/rewind/crtparams │
├─────────────────────────────────────────────────────────────────────────┤
│ Acquisition / build                                                     │
│  downloads.h (dl_systems, tree copy)  repos.h  portget.h (ROM/SHA-1)    │
│  portsrc.h (staging)  selfupdate.h/updcore.h  nobuild.h (shared build)  │
├─────────────────────────────────────────────────────────────────────────┤
│ Module ABI boundary                                                      │
│  sdk/nsomod.h  (NsomodApi v2/v3 + optional dlsym exports)               │
│  sdk/nsomod_glue.h  systems/<id>/runtime/*.h                            │
├─────────────────────────────────────────────────────────────────────────┤
│ On disk: systems/<id>/{assets,roms,config,saves,games/<slug>,repos,...}  │
└─────────────────────────────────────────────────────────────────────────┘
```

Architectural properties worth stating:

- **Single translation unit host.** Nearly every `src/*.h` is an STB-style
  header with an `_IMPLEMENTATION` guard; `main.c` defines the implementation
  macros and includes them in dependency order. Most logic is pure C and
  unit-tested in isolation without Raylib. `nobuild.c` compiles `src/main.c`,
  `src/menu_launcher.c`, `src/n64pad.c`, `src/jspad.c`, and (release builds only)
  `src/assetpack.c`; the packed asset blob includes
  `systems/nes/assets/nes.png` and `systems/nes/assets/nes_open.ogg` plus generic
  pad art (`pad-nes.png`, `pad-snes.png`, `pad-n64.png`, `pad-gamecube.png`,
  `gamecube-lines.png`, and the unreferenced `megadrive-lines.png`).
- **Data over code where possible, code where wired.** The downloaded-system
  schema (`sysdata.h`) and the download catalog (`downloads.h`) are data-driven,
  but the live system registry in `main.c` is compiled-in. The two must be kept
  consistent: a downloaded id must have a matching `PlatformEntry`.
- **No network/code execution surprises at runtime.** The only external program
  the download path requires is `git`; the game build requires a C23 compiler
  (`cc`). ROMs are verified before use and never copied into the release.
- **Host owns everything the player sees except the game picture.** Modules
  supply frames and audio; NSO supplies placement, menus, input, rewind and
  save-state UI. This is the central contract in `sdk/nsomod.h` and
  `src/embed.h`.

---

## 12. Current state of this checkout

The working tree has been trimmed to a single system and is mid-refactor. Facts
that affect how this document should be read:

- `MAX_SYSTEMS 1` / `SYSTEM_COUNT 1`; `systems[]` contains only NES.
- `src/systems/{nes,snes,n64,gamecube}.h` are deleted; the live header is
  `systems/nes/nes.h` (untracked in this tree).
- `systems/nes/nes.h` plus its `assets/`, `games/*` covers and `.so` modules are
  untracked local files; `systems/nes/runtime/nes_limits.h` is the only tracked
  file under `systems/nes/` at `HEAD`.
- SNES/N64/GameCube references survive in generic tables (`status.h`,
  `padmap.h`, `syslist.h`, `gridlayout.h`, deleted docs) but have no compiled-in
  `System` entry and no `systems/<id>/` directory; they are vestigial.
  Concrete examples: `SysIdIsRetro()` reduces to `id == "nes" || false`,
  `MenuPad_System()` selects only `PADSYS_NES`, `SysIsSnes/N64/Gamecube()` are
  never true, `Roms_MovePerSystem()`'s non-NES pairs are inert, and
  `SystemSelectJingle()` (`main.c:1706-1710`) always returns `-1`. N64 survives
  meaningfully only as a controller/hint profile, not a platform.
- `sysdata.h` exists but has no implementation define, no includer, no
  `sysdata_test.c` source (despite its header comment), and no `system.cfg`/
  `catalog.cfg` on disk. The data-driven loader is dormant.
- `port_assets[]`/`nso_repos[]` list five buildable NES games; Mega Man 3 is in
  `nes_games[]` but not in those build lists, so it has a catalog entry and
  cover but no local build recipe in this checkout.
- `docs/` currently contains only `CODING_STANDARD.md` (this document is new);
  several older docs (`NES_PORT_CONTRACT.md`, `PORT_CONTRACT.md`,
  `PORT_BUILD_RECIPES.txt`, `EMBED.md`, screenshots) are deleted from the tree.

---

## 13. Adding or extending a system

### 13.1 Add a game to the existing NES system

1. Put a catalog entry in `systems/nes/nes.h` (`GameEntry`): `title`,
   `boxartPath`, `dir`, `binary`, `stateDir`, `embeddedModule = true`.
2. Add a matching `port_assets[]` entry in `src/portget.h` with the verified
   `romSize` + `romSha1`, `romDir`, `sourceDir`, `dataDir`, and the `build` flag.
3. Add a matching `RepoEntry` in `src/repos.h` for the Ports tab.
4. Place the cover in `systems/nes/games/<slug>/` and a port checkout with a
   `nobuild.c` in `systems/nes/repos/<slug>/` (or clone it there when prompted).
5. If the game has a distinctive controller, extend `src/padmap.h` and the per-game
   map keys under `systems/nes/config/nso.cfg`.
6. If the port uses a new `NsomodApi` export, keep it optional via `dlsym` and
   test that a v2 module still loads unchanged.

### 13.2 Add a whole new system (compiled-in)

1. Create `systems/<id>/<id>.h` with `PlatformEntry` and `GameEntry[]` following
   `nes.h`; add `assets/<id>.png` and the optional open sound.
2. In `src/main.c`, add the implementation include, raise `MAX_SYSTEMS`/
   `SYSTEM_COUNT`, and add the `{ &<id>_platform, <id>_games, &<id>_game_count }`
   entry. All `MAX_SYSTEMS`-sized arrays (settings, sort modes, focus, versions,
   prepared flags) then grow automatically.
3. Add a `DlSystem` to `dl_systems[]` (`src/downloads.h`) with the system's
   repository URL, so the Downloads screen can fetch it, and make sure the
   repository ships `system.cfg`, `catalog.cfg`, `assets/`, covers and any
   `repos/` checkouts.
4. Add a `PadSys` in `src/padmap.h` and any orientation-specific UI hooks; extend
   `status.h`'s `status_dirs[]` if new port directories need a classification.
5. Verify `Home_CountSystems()` finds `systems/<id>/assets/` and that
   `System_Prepare()` loads the catalog without regressing startup time.

### 13.3 Making the data-driven path live (future work)

Wire `sysdata.h` into `main.c`: call `Sysdata_Downloaded()`/`Sysdata_Load()` for
installed systems and produce `System` entries from `SysdefSystem` (converting
`SysdefGame` fields to `GameEntry`), then gate the static `systems[]` fallback.
This would remove the requirement to edit C to add a system and would make
`system.cfg`/`catalog.cfg` authoritative. It is **not** done in this checkout.

---

## 14. Tests and verification

Relevant standalone test sources live in `src/*_test.c` (built by `nobuild.c`,
which lists 35 test programs; 37 `.passed` markers exist under `objs/tests/`).
They are pure C with no Raylib link:

| Test | Area |
|---|---|
| `downloads_test` | `Dl_*` tree copy, game state, port selection |
| `portget_test` | ROM SHA-1 verification and ROM search |
| `repos_test` | `Repo_ListForSystem` |
| `status_test` | game-run classification and tallies |
| `syslist_test` | title list handling |
| `padmap_test` | controller map parse/merge/save |
| `embed_test` | pure embed placement helpers |
| `covers_test`, `coverreveal_test` | cover reload order and new-cover reveal |
| `update_test`, `updcore_test` | update/copy mechanics |
| `lang_test` | config key/value and layout |
| `launch_test` | launch preparation |
| `catalog_test` | checks only `nes_games` (non-empty/duplicate titles and covers) |
| `gridlayout_test` | grid tile geometry for the catalog |

`downloads_test` exercises the registry generically and then specifically
`Dl_Ports("nes", ...)` (non-empty), `Dl_Ports("snes", ...) == 0`, and NES
tree-copy/save preservation; `status_test` covers classified dirs including
future SNES/N64/GameCube paths; `padmap_test` covers all pad descriptors though
only NES is reachable from the frontend. `sysdata_test` is referenced by
`src/sysdata.h` comments but has no source or passed marker in this checkout.
Any change to `NsomodApi` must also preserve v2 compatibility
(`NsomodFrameV2`) as guaranteed by `NSOMOD_API_VERSION_MIN 2`.

---

## 15. Caveats and known gaps

- **Static vs. data-driven split:** the most important caveat. `system.cfg`/
  `catalog.cfg` are parsed by `sysdata.h` but never read by `main.c`. A
  downloaded system only works because it also contains a `PlatformEntry` that
  was compiled into NSO. Keep ids and game directories in sync across
  `systems/<id>/<id>.h`, `src/main.c`, `src/portget.h` and `src/repos.h`.
- **Single-system build:** all `MAX_SYSTEMS`-sized arrays were sized for one
  system; multi-system support is structurally present but not exercised here.
- **Mega Man 3:** catalogued but absent from `port_assets[]`/`nso_repos[]`, so
  there is no local build recipe for it.
- **ROM ownership:** NSO verifies and temporarily reads the user's ROM but ships
  no ROMs or copyrighted art; users must supply their own legally obtained ROMs.
- **Tooling requirements:** a download needs `git`; a game build needs a C23
  compiler (`cc`); some N64-era ports additionally needed `make`, `python3`,
  `hexdump`, `curl`, `tar`, `sha256sum`, `sdl2-config` and SDL2/OpenGL/X11/zlib
  headers. Missing tools are listed in `missing.txt` on the game's folder.
- **Vestigial multi-platform tables:** `status.h` and `padmap.h` still mention
  SNES/N64/GameCube; they are inert without compiled-in systems.
- **Deleted docs/screenshots:** the older port-contract documents and screenshots
  referenced in comments are gone from this tree; `sdk/nsomod.h` and
  `src/embed.h` are the authoritative ABI/runtime descriptions.

---

## 16. File index

| Path | Role |
|---|---|
| `README.md` | User-facing install, ROMs, covers, builds, update behavior |
| `src/main.c` | `System` struct, `systems[]`, `Home_CountSystems()`, `System_Prepare()`, boot, loop |
| `src/nso.h` | `PlatformEntry`, `GameEntry`, orientation helpers, `GameIsNesModule()` |
| `systems/nes/nes.h` | Live NES platform + six-game catalog |
| `src/sysdata.h` | Downloaded `system.cfg`/`catalog.cfg` schema and parser (dormant) |
| `src/downloads.h` | `dl_systems[]`, `Dl_CopyTree()`, `Dl_CopyUpdate()`, game states |
| `src/downloads_ui.h` | Downloads UI, `Dl_Start()`, `Dl_SysWorker()`, `UpdateAll_*()` |
| `src/repos.h` | `RepoEntry`, `nso_repos[]` (PC Ports rows) |
| `src/portget.h` | `PortAsset`, `port_assets[]`, ROM SHA-1 verification/search |
| `src/portget_ui.h` | Background build pipeline and exact compiler/module commands |
| `src/portsrc.h` | Staging of `nsomod.h` into the build's `NSO_DIR` |
| `src/embed.h` | In-process module hosting, textures, audio, suspend menu, CRT |
| `sdk/nsomod.h` | `NsomodApi` ABI and optional exports |
| `sdk/nsomod_glue.h`, `nobuild.h`, `nobuild.c` | Shared module glue and build tool |
| `src/gamelaunch.h` | Child-process launch, environment, state and menu bridge |
| `src/padmap.h` | Per-system/per-game controller maps |
| `src/lang.h` | Config store and per-system/per-game layout |
| `src/status.h` | How each catalog game runs (native/recomp/unavailable) |
| `src/covers.h`, `src/hide.h`, `src/fav.h`, `src/order.h`, `src/version_ui.h` | Grid presentation and per-system list state |
| `src/savestate.h`, `src/rewind.h`, `src/crtparams.h` | Suspend points, rewind, CRT configuration |
| `src/sysmenu_ui.h`, `src/home_ui.h`, `src/transitions.h` | System menu, overlay/home transitions, lazy `System_Prepare()` |
| `src/gridlayout.h`, `src/catpick.h`, `src/statuspanel.h` | Per-system grid geometry, catalog row selection, S-key statistics |
| `src/n64pad.c`, `src/hint_ui.h` | N64 pad *profile* (input device), not an installable system |
| `src/portset.h` | Per-port settings page (tables for non-NES ports are compiled but unused) |
| `systems/nes/runtime/nes_limits.h` | NES "No Hardware Limits" shared constants |
