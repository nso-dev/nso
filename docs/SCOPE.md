# NSO — Architecture & Scope

Single source of truth for what NSO is, how it is layered, where each part
lives, and how to add or change something. This replaces the older scattered
docs (`NESCORE.md`, `SYSTEM_DEF.md`, `ADDING_GAMES.md`, `PORT_DEF.md`,
`SCOPE.md`).

---

## What NSO is

NSO is a Nintendo Switch Online-style frontend to launch PC-ported games.
It is written in pure C23 with raylib 6.0+, built with `nobuild.c`, and runs
as a single-translation-unit host (`src/main.c`) plus STB-style module headers
under `src/`.

NSO ships **no ROMs and no copyrighted art** — users supply their own legally
obtained ROMs, placed under `systems/<id>/roms/`.

NSO is designed for **many systems**, not just NES. NES and SNES are the two
compiled-in systems today; the layers below are written so further systems
(N64, GameCube, …) can be added by extending the systems layer, not by
editing NES assumptions.

---

## Architecture — two layers

```
┌─────────────────────────────────────────────────────────────────────┐
│ Layer 1 — NSO host (src/)                                           │
│   menus, input maps, rewind, save states, CRT, downloads, updates   │
│   sdk/nsomod.h        module ABI every game module exports          │
│   sdk/nsomod_glue.h   cross-system module glue (any system)         │
│   System-agnostic: knows nothing about NES specifically.            │
└─────────────────────────────────────────────────────────────────────┘
┌─────────────────────────────────────────────────────────────────────┐
│ Layer 2 — Systems layer (systems/<id>/runtime/)                     │
│   One shared framework PER SYSTEM that games run on.                │
│   NES:  systems/nes/runtime/nescore_*   (PPU, APU, mappers, …)      │
│   SNES: systems/snes/runtime/snescore_* (initial scaffold)          │
│   N64:  systems/n64/runtime/n64core_*  (downloaded from Downloads) │
│   Future: GameCube frameworks live here next to them.             │
│   Games depend on their system's framework, full stop.              │
└─────────────────────────────────────────────────────────────────────┘
```

**Golden rules:**
- Layer 1 knows nothing about any specific system.
- Layer 2 is per-system: each system owns one shared framework that all its games run on. If a second game of the same system can reuse it, it belongs in that system's framework.
- Games run on their system's framework. Period.

---

## NESRecomp — a tool, not a layer

**NESRecomp is a build-time translation tool.** It takes an original NES ROM
and translates it into C code that a PC can run. Once it finishes its job, the
result is compiled into a module that runs on **nescore** (Layer 2).

NESRecomp is **not** part of the runtime architecture and **not** a game
dependency. Games do not depend on NESRecomp — they run over their system's
framework (nescore for NES games). NESRecomp output is just input that gets
built into a nescore-loaded module.

---

## Layer 1 — NSO host — `src/main.c` + `src/*_ui.h`

Owns everything the player sees and every on-screen transition. System-agnostic.
Pure logic (without raylib) lives in lower layers, never in a `*_ui.h`.

| File | Responsibility |
|------|----------------|
| `src/main.c` | Startup, top-level render loop, state machine, grid layout, cover sizing, sidebar, home/system menu, enter/exit animations, boot-time config migrations. Registers the compiled-in `systems[]` (NES and SNES today; add entries here for new systems). |
| `src/home_ui.h` | Home overlay: return-to menu level, cross-fade over previous screen. |
| `src/details_ui.h` | X-key details card over the frosted grid. |
| `src/sidebar_ui.h` | In-system sidebar: rail/open width, settings focus, blur backdrop. |
| `src/sysmenu_ui.h` | Systems menu: cards, cursors, self-update job, hints. |
| `src/downloads_ui.h` | Downloads screen: system grid, detail page, notifications, "update everything". |
| `src/portget_ui.h` | Background port build pipeline: fetch source, compile module, verify ELF, atomic rename. |
| `src/padui.h` / `src/padgame_ui.h` | Pad UI: ring progress, bar text, back-swallow, per-game controller map. |
| `src/version_ui.h` | Version grouping UI for the catalog. |
| `src/sortpanel.h` | Sort panel: sort modes and ordering. |
| `src/statuspanel.h` | S-key statistics card (game-run tallies). |
| `src/covers.h` | Cover reload order (visible, top, bottom, middle) and new-cover reveal. |

System model / runtime headers (`nso.h`, `sysdata.h` dormant, `gamelaunch.h`,
`embed.h`, `padmap.h`, `lang.h`, `order/fav/hide/savestate/rewind/crtparams`,
`screenanim/transitions/enteranim/hideanim`) sit between the UI and the
acquisition/build layer (`downloads.h`, `repos.h`, `portget.h`,
`selfupdate.h/updcore.h`, `nobuild.*`).

---

## Layer 2 — Systems layer — `systems/<id>/runtime/`

Each system owns one shared framework that all its games run on. A game depends
on its system's framework, never on NESRecomp.

**NES today — `systems/nes/runtime/nescore_*`:**

| File | Responsibility |
|------|----------------|
| `nescore_ppu.c/.h` + `nescore_ppu_state.h` | NES PPU backing store + one-scroll-per-frame renderer. |
| `nescore_video.c/.h` | Scanline renderer for raster splits (MMC3 IRQ, mid-frame PPU writes). Owns the "No Hardware Limitations" sprite switch. |
| `nescore_apu.c/.h` | NES APU (2 pulse, triangle, noise, DMC, frame sequencer). |
| `nescore_mmc3.c/.h` | MMC3 (mapper 4) cartridge model + iNES image checks + body CRCs. |
| `nescore_pad.h` | Header-only. `NsomodInput` → NES controller byte. |
| `nescore_audio.h` | Header-only. Per-frame APU rendering into a 4096-sample ring (`NescoreAudio`). |
| `nescore_pixels.h` | Header-only. RGBA8888 → RGB24 `NsomodFrame` conversion. |
| `nescore_ctx.c/.h` | Raw x86-64 context save/restore for blocking call-stack ports. |
| `nescore_runner.h` | Header-only synchronous dedicated-stack frame runner. No worker thread between host calls. |
| `nescore_snap.c/.h` | Relocatable snapshots for rewind, reset, cross-session save states (module-range relocation, CRC32, atomic write). |
| `nescore_cyc/` + `nescore_cyc_nobuild.h` | Shared cycle compiler cycle machine (CPU, PPU, APU, mappers, runner, state save/load, render). Vendored `cyc_*`/`hw_*`/`cpu6502*` names are implementation details behind `nescore_*` headers. |
| `nescore_cyc.h` | Header-only NSO adapter shared by cycle-machine ports: cartridge load, power-on, frame step, pad bytes, audio ring, snapshots, RGB conversion, `sdk/nsomod_glue.h` exports, shared no-limits redraw. |
| `nescore_nobuild.h` | Header-only build helpers for ports' `nobuild.c`: common flags, NSO dir/compiler lookup, rebuild checks, export map, `nescore_nb_embed_rom` (bakes only the needed PRG+CHR slice, never the whole ROM). |
| `nes_limits.h` | NES hardware limits lifted by "No Hardware Limitations": 8 sprites/line, lag frames, DMC pops. |

**SNES — `systems/snes/` (second system, wired in):** `systems/snes/snes.h`
holds `snes_platform` and an empty catalog (`snes_games[]`, `snes_game_count = 0`)
until the first SNES port lands. `systems/snes/runtime/` starts snescore with
`snescore_pad.h` (`NsomodInput` → 16-bit SNES auto-read joypad word),
`snescore_pixels.h` (RGBA8888 → RGB24), `snescore_audio.h` (sample ring for
`audio_pull`) and `snescore_nobuild.h` (build helpers + `snescore_nb_embed_rom`).
SNES is also in `dl_systems[]` (`src/downloads.h`), and the SNES entries of
`src/padmap.h`, `src/gridlayout.h`, `src/sidebar_ui.h` (Game Screen settings and
the SNES controller screen) are live. User ROMs are in `systems/snes/roms/<Game>/`;
cover art waits in `systems/snes/assets/covers/` (plus `covers/backup/`, different
copies of some covers) until games are registered. The home row lists SNES
because `systems/snes/assets/` exists; its grid opens empty.

**N64 — `systems/n64/` (third system, downloaded from Downloads):** the N64
system lives in its own repository, `nso-dev/nso-n64`: `n64.h` (the
`n64_platform` descriptor and an empty catalog, `n64_game_count = 0`, until the
first N64 port lands), `runtime/` with the n64core scaffold —
`n64core_pad.h` (`NsomodInput` → N64 controller: button word, analog stick from
`lx`/`ly`, C buttons from `rx`/`ry`, Z from `z`), `n64core_pixels.h`
(RGBA8888 → RGB24), `n64core_audio.h` (sample ring for `audio_pull`) and
`n64core_nobuild.h` (build helpers + `n64core_nb_embed_rom`) — plus
`assets/n64.png` and `assets/covers/`, and a `.gitignore` that keeps `roms/`,
`games/`, build outputs and `*.so` out of the repository. The host does not
include `systems/n64/n64.h`; `src/main.c` keeps the N64 platform entry and an
empty catalog itself, so NSO builds whether or not N64 is downloaded. Locally
`systems/n64/` holds only the user's `roms/` until N64 is downloaded.

**N64Recomp — a tool, not a layer:** `tools/n64recomp/`
(github.com/N64Recomp/N64Recomp) is the build-time recompiler for N64, the same
role NESRecomp and SNESRecomp have for their systems: it translates N64 code to
C that is built into a module running on n64core.

**Adding a new system:** create `systems/<id>/runtime/<id>core_*`
following the nescore pattern — one shared framework for that system's games,
one file per hardware concern. Register the system's `PlatformEntry` and
`GameEntry[]` in `src/main.c` `systems[]`, add a `DlSystem` to `dl_systems[]`
in `src/downloads.h`, and add any system-specific `PadSys` to `src/padmap.h`.

**Repositories:** each part has its own GitHub repository: `nso-dev/nso` is the
system-agnostic host (no systems inside), `nso-dev/nso-nes` the NES system,
`nso-dev/nso-snes` the SNES system and `nso-dev/nso-n64` the N64 system (later
systems follow the same `nso-dev/nso-<id>` pattern). A system's repository holds
`<id>.h`, `runtime/`, `assets/`, `games/` covers and `repos/`; never ROMs.

**Downloads and the home row:** `dl_systems[]` (`src/downloads.h`) lists NES,
SNES and N64 with their repositories. The Downloads screen clones the system's
repository and copies it into `systems/<id>/` without replacing files already
there. A system is installed when `Dl_IsInstalled()` finds its own files:
`systems/<id>/assets/<id>.png` or `systems/<id>/runtime/`. The home row shows
only installed systems (`homeSys[]` in `src/main.c`); after a download finishes,
the home row is recounted and the system art reloaded, so the new system
appears right away.

---

## Layer 3 — NESRecomp — `systems/nes/repos/<game>/`

NESRecomp translates a NES game to PC/Linux C code. It is a **build-time
translation tool**, not a game dependency. Games do **not** depend on
NESRecomp — they run over nescore (Layer 2). NESRecomp output is simply
compiled into a module that loads on nescore.

**All games are equal.** Every port uses the shared
`systems/nes/runtime/nescore_cyc_port.h` build driver — its `nobuild.c` is
just a cartridge config plus a `main()` call (see `megaman4/nobuild.c`).
NESRecomp keeps **only** cartridge-specific code:

- lifted game logic (cycle-accurate generated code, vendored `core/generated`),
- game-specific structs / memory maps / quirks,
- build-time ROM asset baking (`nobuild.c` extracts PRG+CHR only into
  `build/embedded_rom.c` via shared helpers; the raw ROM container is never
  embedded),
- the thin `module/nsomod.c` adapter — cartridge identity only, includes the
  shared nescore adapter (`nescore_cyc.h`).

Everything nescore already does (self-rebuild, build dir, object paths,
compiler flags, ROM path resolution/embedding, module link, command dispatch)
lives **once** in `nescore_cyc_port.h` / `nescore_cyc_nobuild.h` /
`nescore_nobuild.h` and is **removed from** every game's `nobuild.c`.

A port never opens a ROM at runtime. ROMs are used only at build time, and
ports bake assets, not the ROM file. `module/nsomod.c` must export only
`nsomod_*` symbols (`nm -D --defined-only` shows only `nsomod_*`).

---

## Migration status — all games must be equal

8 games already use the shared driver (the model all others must match):

`contra, megaman, megaman2, megaman3, megaman4, megaman5, megaman6, smbr`

The remaining 42 games still duplicate ~200 lines of build logic in their own
`nobuild.c` (self-rebuild, object paths, compiler flags, ROM embedding, link,
command dispatch) that `nescore_cyc_port.h` already provides:

`1942, abadox, alpha, batmanjoker, battletoads, btdd, castlevania,
castlevania2, castlevania3, chipndale, darkwing, dkclassics, doubledragon,
doubledragon2, doubledragon3, dr_mario, duckhunt, ducktales, ducktales2,
excitebike, galaga, ghosts_n_goblins, gimmick, gradius, gunsmoke, kage,
magiccarpet, metroid, mspacman, ninjagaiden, ninjagaiden2, ninjagaiden3,
pacman, roadfighter, smb2, smb3, superc, tetris, tigerheli, tmnt2, top_gun,
zelda`

**Action:** migrate each of those 42 `nobuild.c` files to the shared-driver
pattern (config + `main()` call), deleting the duplicated build logic. No
game's `module/nsomod.c` or `core/generated/` changes — only `nobuild.c`.

---

## How a NES game gets to the PC (NESRecomp → nescore)

1. **NESRecomp** translates the original NES ROM into C code (build-time tool).
2. The resulting C is compiled into a module (`lib<game>mod.so`) that links
   against nescore.
3. At runtime, **nescore** (Layer 2) runs the module — PPU, APU, mappers,
   pads, frame runner, snapshots — exactly like any other NES game.

---

## The 50 games (all NES today)

All share nescore (Layer 2). `systems/nes/games/` has exactly 50 titles, each
mapping one-to-one to a repo under `systems/nes/repos/<slug>/`:

`1942, abadox, alpha, batmanjoker, battletoads, btdd, castlevania,
castlevania2, castlevania3, chipndale, contra, darkwing, dkclassics,
doubledragon, doubledragon2, doubledragon3, dr_mario, duckhunt, ducktales,
ducktales2, excitebike, galaga, ghosts_n_goblins, gimmick, gradius,
gunsmoke, kage, magiccarpet, megaman, megaman2, megaman3, megaman4,
megaman5, megaman6, metroid, mspacman, ninjagaiden, ninjagaiden2,
ninjagaiden3, pacman, roadfighter, smb, smb2, smb3, superc, tetris,
tigerheli, tmnt2, top_gun, zelda`

Catalog registration: `GameEntry` in `nes_games[]` (`systems/nes/nes.h`) and
the `System` entries in `src/main.c` (`MAX_SYSTEMS 2`: NES, then SNES).

---

## Mesen2 — behavior oracle (truth source)

Mesen2 is the **oracle of truth** for how a game should behave. It is used for
behavior analysis only and is **not** part of the normal build or runtime path.

**When to consult Mesen2:** only when NESRecomp produced bad code and
execution on nescore fails or produces bad gameplay.

**How a cycle port is compared** (tools/oracle.c):

1. `./nobuild probe` in the port builds the oracle module — the same sources with
   `-DGLUE_PROBE` (the `nsomod_probe` export) under its own names, never touching the
   shipped `lib<game>mod.so`. The probe build is deliberately hardware-exact (8-sprite
   limit, stock frame timing): Mesen2 lags a frame when a game's own `$2000`
   NMI-disable window straddles vblank, and the shipping build's extra scanlines
   shift the main loop so the port never lags — uncomparable by design. The shipped
   module keeps the No Hardware Limitations profile.
2. `tools/oracle run <probe.so> <ROM> <input.inp> --mesen <Mesen> --frames N` runs
   the module headless and Mesen2 `--testrunner` on the same ROM and the same button
   presses, then compares every frame: RAM byte-for-byte, picture (Mesen's colour
   index through the port's own palette vs the port's rgb24), sound register writes
   and channel parameters, PPU write sequences, controller reads, palette/CIRAM/OAM,
   and the CPU registers as a diagnostic.
3. The Mesen2 settings the oracle writes beside its binary must name the controllers
   (`Port1`/`Port2` = `NesController`): Mesen's default type is None, and with no
   control device `emu.setInput` silently does nothing, so the reference side never
   sees input.

**CPU diagnostics, not pass/fail:** Mesen records mid-instruction at the frame
boundary while a port yields at instruction boundaries (cyc_run.h), so PC and the
cycle count differ by the yield phase and any register can be one in-flight update
apart (observed on identical machines: +1..+4 cycles, PC within a few bytes). The
`ccpu=` per-frame deltas must stay tiny and non-accumulating; a growing delta means
real execution divergence.

**Known benign transients** (Ninja Gaiden 3, measured over 2900+ frames; every
frame's writes, persistent RAM, PPU memory, APU registers and audio match; the
deltas are transient and non-accumulating — zero gameplay impact):

| Class | Rate | Cause |
|-------|------|-------|
| ~1 stack/scratch byte (e.g. `$01F2` 08/09) | ~36% of frames | the port's MMC3 IRQ counter samples PPU A12 once per dot, Mesen notifies at bus-drive points: the IRQ is taken up to ~4 cycles (1 instruction) apart; pushed PC/registers differ until the RTI re-executes them |
| 1-2 bytes of PPU memory / a write or read sequence | ~4 frames / 2000 | the same IRQ offset lands mid-`$2007`/`$4016` at scene transitions |
| 1-8 pixels | ~26 frames / 2000 | a background tile fetch reads one fetch point apart around mid-frame PPU state changes |

Fixing any of them means replicating Mesen's exact A12/notification points inside
the port's renderer — cycle-accuracy work NSO does not pursue, buying nothing in
gameplay. What proves a port instead: persistent state, write sequences, audio and
the non-accumulating `ccpu=` deltas across a long input-driven run.

**Current problem cases (3):**

| Game | Problem |
|------|---------|
| Donkey Kong Classic (`dkclassics`) | Not playable |
| Road Fighter (`roadfighter`) | Crack in the sound |
| Mr Gimmick (`gimmick`) | Audio plays faster; graphical errors at the bottom |

For these three, compare against Mesen2 to determine correct behavior, then fix
the NESRecomp output or nescore integration so the game plays correctly on PC.

**Ninja Gaiden 3 (`ninjagaiden3`)** — validated 2026-12-26: 500 frames no-input plus
2400 frames of input-driven gameplay (title, Start, stage 1 intro, running,
fighting, jumping) match Mesen2 on every persistent surface; only the three
transient classes above remain. See CHANGELOG [Unreleased].

---

## No hardware limitations — default

**All games run by default without any original NES hardware limitations:**
no sprite flickering, no simultaneous-audio-output limit, no slow downs.

There is no option or toggle for it: the no-hardware-limits redraw is always on.

---

## On-disk layout — `systems/<id>/`

```
systems/nes/
  nes.h                 compiled-in platform + 50-game catalog (live path)
  assets/
    nes.png             main-menu card art
    nes_open.ogg        optional open sound
  roms/                 USER-OWNED: user's legally obtained ROMs (build-time only)
  config/               USER-OWNED: settings, order, dates, favorites, hidden, played, versions
  saves/                USER-OWNED: legacy/global save states
  games/<slug>/         one per catalog title (50 total)
    <cover>.png         cover art (ships with downloaded system)
    lib<slug>mod.so     locally built in-process module (build output)
    saves/              USER-OWNED: this game's suspend points
    config/             USER-OWNED: per-game nso.cfg, crtgeom.cfg
    screenshots/        runtime output
  repos/<slug>/         NESRecomp port source (lifted game + module/nsomod.c + nobuild.c)
  runtime/
    nescore_*           NES shared framework (Layer 2 for the NES system)
    nes_limits.h        NES hardware limits lifted by "No Hardware Limitations"
```

When more systems are added, each gets its own `systems/<id>/` with the same
shape, its own runtime framework under `systems/<id>/runtime/`, and its own
`games/<slug>/` and `repos/<slug>/` trees.

User-owned dirs (`roms/`, `config/`, `saves/`, per-game `config/`, `saves/`,
`screenshots/`) are preserved during updates (`Dl_CopyUpdate` skips them;
initial install uses `keep = true`).

---

## How to add a game — four stages

Follow `docs/SCOPE.md` section "How a NES game gets to the PC"; summarized here:

**Stage 0 — build the victim:** put the upstream repo under
`systems/nes/repos/victims/<game>`, build with the ROM from
`systems/nes/roms/<game>/`, confirm it runs, then copy the code to
`systems/nes/repos/<game>`.

**Stage 1 — clean our copy:** work only in `systems/nes/repos/<game>`; leave
the victim alone. Remove non-C23 dependencies/languages. Replace the `Makefile`
with `nobuild.c` (model on `megaman4/nobuild.c`) using
`systems/nes/runtime/nescore_nobuild.h` helpers. Bake only the needed assets
via `nescore_nb_embed_rom` — never embed the whole ROM. Delete the port's own
copies of code that nescore already has (PPU, video, APU, MMC3, pad packing,
audio ring, pixel copy) and use the nescore files.

**Stage 2 — wire to NSO:** write the thin adapter `module/nsomod.c`: drives
the lifted core directly (no SDL, no window), steps one frame per host call,
implements the `glue_*` hooks of `sdk/nsomod_glue.h` (include it last). For
blocking call stacks, run synchronously on `nescore_runner.h` (dedicated
stack, no pthread). Input via `nescore_pad_bits()`/`nescore_pad_bits_rev()`.
Picture via `nescore_rgba_to_rgb24()`. Audio via `nescore_audio_*`. Add
`module/export.map` exporting only `nsomod_*`.

**Stage 3 — suspend menu:** Reset, Close Game, To Game Selection; rewind and
save states (`nsomod_snapshot`, `state_save`/`state_load`, reload after
restart) via `nescore_snap.c`; CRT geometry and scanlines (host side);
per-game controller mapping; No Hardware Limitations always on.

**Catalog + build registration:** add a `GameEntry` to `nes_games[]` in
`systems/nes/nes.h`; put the cover PNG in `systems/nes/games/<game>/`; add a
`port_assets[]` entry in `src/portget.h`; add a `RepoEntry` in `src/repos.h`;
add the install dir to `status_dirs[]` in `src/status.h`; update pinned test
counts if they pin the old numbers. Rebuild: `./nobuild`, `./nobuild check`,
`./nobuild release`.

---

## Build & verify

- `./nobuild` — build NSO dev binary (zero warnings with `-Wall -Wextra -Werror`).
- `./nobuild check` — run all unit tests in `tests/*_test`.
- `./nobuild release VERSION` — build a release binary.
- Every change must compile cleanly and all checks must pass.

---

## Out of scope / vestigial (do not extend)

These survive only as generic tables or dormant machinery:

- `status.h`, `padmap.h`, `syslist.h`, `gridlayout.h` — GameCube entries are inert (NES, SNES and, once downloaded, N64 are reachable).
- `sysdata.h` — data-driven `system.cfg`/`catalog.cfg` loader exists but is not wired into `main.c`; no `.cfg` files on disk.
- `portset.h` — per-port settings tables compiled but unused.
- `port_assets[]`/`nso_repos[]` — Mega Man 3 is catalogued but has no build recipe here.
- `src/tools/oracle` — test-only Mesen2 comparison tool, never part of `nso` or a release.
