# NSO

NSO is a Nintendo Switch Online-style launcher, written in C with Raylib.
This release plays emulated games with the bundled Mednafen: NES, SNES, and
Mega Drive; N64 ROMs with the bundled mupen64plus; and N64 PC ports (Super
Mario 64, built on your machine; its status menu has the PC Ports and Emulated
(box art) tabs, no Statistics). GameCube is hidden in
the release build. Put legally obtained ROMs in each system's folder under `roms/`.
Cover images are not shipped; scrape them from the Emulated tab of the
status menu (S).

This repository does not include ROMs or copyrighted art. You must supply your
own legally obtained ROMs. Cover images are fetched or added locally; a missing
cover is shown as a "?" placeholder.

## Install (end users)

Extract the release tarball (`nso-<version>-linux-x86_64.tar.gz`) into its own
folder. You should have:

- `nso` — the launcher (self-contained; UI fonts, system cards and sounds are embedded)
- `mednafen` — the bundled emulator (must sit next to `nso`; there is no
  system-Mednafen fallback)
- `mupen64plus/` — the bundled N64 emulator: the mupen64plus front end, core,
  audio / input / RSP plugins, the GLideN64 video plugin, `data/` and their
  licenses (must sit next to `nso`; no system fallback)
- `nso-norumble.so` — used automatically when Rumble is turned off
- `README.md`
- `CHANGELOG.md`

Put legally obtained ROMs next to the binary, in a per-system folder:

```
roms/NES/
roms/SNES/
roms/N64/
roms/MegaDrive/
```

Loose files and per-game subfolders are both fine (see [ROM folders and versions](#rom-folders-and-versions) for how to name them). Then run `./nso` from that
folder (or double-click it). Paths are resolved next to the executable, not
from the current working directory (`NSO_BASE_DIR` can override that).

On the first run NSO creates `config/` (settings, dates, custom order) next to
the binary. Covers you scrape are saved under `assets/images/systems/<system>/`.
You need `curl` only to scrape box art. OpenGL and X11 are required.

If `mednafen` is missing from that folder, starting a game shows
"Bundled Mednafen is missing" instead of doing nothing (an N64 ROM without
`mupen64plus/` shows "Bundled mupen64plus is missing").


## ROM folders and versions

Each game is a folder under `roms/<system>/`. The folder name is the game
title: NSO matches it to the built-in list for the display name and cover.
Files inside that folder are the versions of that game. Name each file with
tags in parentheses or brackets so NSO can label it and pick a default:

```
roms/NES/Abadox/Abadox (USA).nes
roms/NES/Abadox/Abadox (Japan) [Hack].nes
```

Typical tags: region (`USA`, `U`, `World`, `Europe`, `Japan`, …), revision
(`Rev 1`), and `Hack` or a translation tag. Loose files directly in
`roms/<system>/` still work, as a single-version game.

The default version is USA, then World, then Europe, then Japan; hacks and
mods come last. If a saved choice points at a file that is no longer there,
NSO uses that default at runtime and does not rewrite your config.

## What's new (Novidades)

Version 0.2.2 adds the SMBR NES PC port alongside emulated NES, SNES, and Mega Drive games. The full feature list is in
[CHANGELOG.md](CHANGELOG.md). The screenshots below are NSO's own interface
on a clean install, without ROMs or covers (missing covers show a "?").

**Main menu:** the system cards are twice as big.

![Main menu with bigger system cards](docs/screenshots/main-menu.png)

**Game grid:** sidebar with rail icons and a hint bar that follows the connected
controller (N64 labels on the 8BitDo N64 pad).

![Game grid with the sidebar rail](docs/screenshots/system-grid.png)

**Sort panel (T, hold Y, or C-Right on the N64 pad):** custom order, title,
release date, last played, play time, plus the Favorites and Hide unplayable
filters.

![Sort panel](docs/screenshots/sort-panel.png)

**Statistics (S):** playable share and a per-game list for the current system.
The Emulated tab scrapes box art. The **PC Ports** tab lists the system's PC
ports (decompilations) NSO can build, with each one's state and box art
(up/down to browse); it is hidden on systems with none (Mega Drive). Tabs: PC
Ports, Emulated, Statistics (Y cycles them).

**Super Mario Bros (SMBR, NES):** in the PC Ports tab, A on SMBR builds the
in-process game module on the user's machine from a verified Super Mario Bros
(World/USA) ROM in roms/NES/ (40976 bytes, SHA-1 checked). The NSO release
does not contain the game or a game source archive. When selected, NSO downloads
the pinned SMBR source commit from its repository, compiles
systems/nes/smbr/libsmbrmod.so locally, and embeds the user's ROM in that file;
the game no longer needs the ROM path after the build. The game build needs a
C23 compiler. NSO runs the module in its window with the Suspend Menu (End / Guide
or ZL+ZR), suspend points, CRT Geometry, captions, and the rewind / fast-forward
screen (600 frames of history). SMB1 only.

**Super Mario 64 PC port (N64):** put your own Super Mario 64 (USA) `.z64` in
`roms/N64/` (found by SHA-1, only read), then in the N64 PC Ports tab A on
sm64ex builds it on your machine: NSO first checks the tools the build needs
(`cc`, `c++`, `make`, `python3`, `hexdump`, `curl`, `tar`, `sha256sum`,
`sdl2-config`, and the SDL2, OpenGL/GLX, X11 and zlib development headers) and
names any that are missing; then it downloads sm64ex's source at the pinned
nso-dev tag (github.com/nso-dev/sm64ex, sha256 checked),
builds it together with NSO's own module (its source is inside `nso`) and the
assets from your ROM, keeps only `libsm64mod.so` and `libsm64game.so` in
`systems/n64/sm64/`, and deletes the source and the build. A few minutes; the state
line reads "Getting ready..." meanwhile. If the build fails, the line says so
and `systems/n64/sm64/build.log` is kept. Saves go to `saves/n64/sm64ex/`. In game:
the Suspend Menu (Home), suspend points, and the rewind / fast-forward screen
(tap ZR; Star rewinds, ZR fast-forwards, B closes).

**Star Fox 64 PC port (N64, Starship):** put your own Star Fox 64 (USA) `.z64`,
version 1.0 or 1.1 (the ones Starship supports), in `roms/N64/` (any
subfolder; found by SHA-1, only read), then in the N64 PC Ports tab A on
Starship builds it on your machine. NSO first checks the tools the build needs
(`cc`, `c++`, `make`, `cmake`, `ninja`, `git`, `pkg-config`, `curl`,
`tar`, `sha256sum`, and the SDL2, libzip, nlohmann_json, tinyxml2, spdlog, Ogg,
Vorbis, OpenGL/GLX, X11 and zlib development files) and names any that are
missing; then it downloads Starship's source at the pinned nso-dev tag
(github.com/nso-dev/Starship, with libultraship from nso-dev at its pin and
Torch at the upstream commit Starship pins, sha256 checked; Starship's CMake
build fetches its other libraries itself with git),
builds it with NSO's own module (its source is inside `nso`), makes the game's
asset archive `sf64.o2r` from your ROM with Starship's own extractor (no
dialog), keeps only `libstarshipmod.so`, `libsf64game.so`, `sf64.o2r` and
`starship.o2r` in `systems/n64/starship/`, and deletes the source and the build.
Longer than SM64 (a big C++ build); the state line reads "Getting ready..."
meanwhile, and a failed build keeps `systems/n64/starship/build.log`. Saves and
Starship's settings go to `saves/n64/starship/`. In game: the Suspend Menu
(Home), suspend points, CRT Geometry, and the rewind / fast-forward screen
(tap ZR; Star rewinds, ZR fast-forwards, B closes).

**Mario Kart 64 PC port (N64, SpaghettiKart):** put your own Mario Kart 64
(USA) `.z64` in `roms/N64/` (any subfolder; found by SHA-1, only read), then
in the N64 PC Ports tab A on SpaghettiKart builds it on your machine the same
way as Starship: the same tool check (plus `python3`), SpaghettiKart's
source at the pinned nso-dev tag (github.com/nso-dev/SpaghettiKart, with
libultraship from nso-dev at its pin and Torch at the upstream commit it
pins, sha256 checked), and NSO's own module (source inside `nso`,
`systems/n64/spaghettikart`),
the asset archives `mk64.o2r` and `spaghetti.o2r` made from your ROM with
SpaghettiKart's own extractor; only `libspaghettikartmod.so`, `libmk64game.so`,
`mk64.o2r` and `spaghetti.o2r` stay in `systems/n64/spaghettikart/`, the source
and the build are deleted, and a failed build keeps
`systems/n64/spaghettikart/build.log`. Saves and SpaghettiKart's settings go to
`saves/n64/spaghettikart/` (on the first start, a copy of an older
`saves/n64/mk64/` goes there; the old folder stays). In game: the Suspend
Menu (Home), CRT Geometry and SpaghettiKart settings (Graphics with an FPS
choice, Gameplay, Fixes, HUD, Cheats, Developer), rewind and fast forward as in
Star Fox 64 (fast forward 4x at every FPS setting; the game's C++ objects live
in a heap region NSO keeps with the game's memory, `systems/n64/spaghettikart/nsoheap.cpp`).
No suspend points yet: the race points into libultraship's loaded resources
(sound banks, samples, models), which sit elsewhere in every run, so Load and
Save are hidden for this game.

![Port status overlay](docs/screenshots/port-status.png)

**Image scraping and Hide unplayable:** per-system settings.

![Image scraping and Hide unplayable](docs/screenshots/settings-scraping.png)

**Rewind and fast forward (NES, SNES):** tap ZL or ZR on the pad (Backspace or Insert on the
keyboard) to pause the game and open the rewind screen; it stays open. Inside it, each tap of ZL
moves the chosen point exactly one second back from where it is (as far as the game's history
reaches) and each tap of ZR one second forward, up to 3 seconds ahead of the game's current frame
(there is no picture there yet: a dim placeholder); the game does not move while you browse. A
(keyboard B) applies the chosen frame: the game rewinds (or fast-forwards) to it, the screen closes
and the game resumes. The pad's B closes the screen without applying, and the game resumes where it
was paused. Holding a trigger does not repeat. A tap of ZL + ZR opens the Suspend Menu (Home on the
keyboard). The game shrinks and a panel rises with the chosen frame in the middle and, on each side,
3 slots one second apart (each the thumbnail nearest to its second; the farther ones faded); they
slide one slot on a tap. N64 ports keep one snapshot a second, so A lands on the nearest snapshot.
A caption bar (with "Show controls in game", on by default) shows at
game start and while the screen
is open. Shots of it show game frames, so they are not included here.

## Build

The top-level build driver is `nobuild.c`, written in C23 using the shared
`nobuild.h` API. GNU Make is still used inside third-party projects that
provide their own Makefiles.

You need:

- GCC 14+ or Clang 18+ with C23 support.
- [Raylib](https://www.raylib.com/) **6.0 or newer**. NSO uses `FileMove` and
  `FileRemove`, which Raylib 5.5 and older do not have. Install its headers and
  static library in the default paths, or set `RAYLIB_INC` for nonstandard headers.
- GNU Make and CMake for the bundled emulators and game builds started from
  NSO's PC Ports interface. Release builds also use Python 3 and `tar`.
- At run time: `curl` (cover scraping and source downloads), `git` (repository
  downloads), and `sha256sum` (verify source archives for PC ports).

Distro packages (compiler, make, curl, git, and what Raylib needs to build):

| Distro | Command |
| --- | --- |
| Gentoo | `emerge --ask sys-devel/gcc dev-build/make net-misc/curl dev-vcs/git dev-build/cmake x11-libs/libX11 x11-libs/libXrandr x11-libs/libXinerama x11-libs/libXcursor x11-libs/libXi media-libs/mesa` |
| Debian / Ubuntu | `sudo apt install build-essential curl git cmake libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev` |
| Arch | `sudo pacman -S --needed base-devel curl git cmake libx11 libxrandr libxinerama libxcursor libxi mesa` (or `raylib` if the repo package is 6.0+) |
| Fedora | `sudo dnf install gcc make curl git cmake libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel` |

Most distros still ship Raylib 5.5, so build Raylib from source:

```
git clone --depth 1 https://github.com/raysan5/raylib.git
cmake -S raylib -B raylib/build -DBUILD_SHARED_LIBS=OFF -DBUILD_EXAMPLES=OFF
cmake --build raylib/build -j"$(nproc)"
sudo cmake --install raylib/build     # installs to /usr/local
sudo ldconfig                         # if /usr/local/lib64 is new to the loader
```

Build and run the developer version:

```
git clone https://github.com/Vulto/nso.git
cd nso
cc -std=c23 -O2 -Wall -Wextra -Werror -o nobuild nobuild.c
./nobuild
./nso
```

The developer executable and `nso-norumble.so` use `-O0` for easier
debugging. Release binaries use `-O3`.

`./nobuild check` builds and runs the headless checks. `./nobuild test` runs
those checks and opens NSO on `DISPLAY=:1`. The driver rebuilds itself when
`nobuild.c` or `nobuild.h` changes. It stores compiler objects and dependency
files under `build/dev` and `build/release`, so a later build recompiles only
the translation units whose source or included headers changed.

Build a Linux release with:

```
./nobuild release
```

This writes `dist/nso-<version>-linux-x86_64.tar.gz`. Pass a version as
`./nobuild release 0.2.3` or set `VERSION=0.2.3`. Release builds use the local
Mednafen and Mupen64Plus source checkouts; `./nobuild` invokes their own build
tools. Mednafen is configured with only its NES, SNES and Mega Drive cores.
The release contains no ROM, game, SMBR source archive, or prebuilt SMBR module.
When the user selects SMBR in PC Ports, NSO downloads its pinned source commit
and builds `systems/nes/smbr/libsmbrmod.so` from the user's ROM in `roms/NES/`.
NSO's fonts,
main-menu system cards, UI art, UI sounds and CRT Geometry shader are embedded
in `nso`, and Raylib is linked statically. Scrapable game box art is not
embedded; users scrape covers themselves. glibc, OpenGL and X11 remain dynamic
(Mednafen also keeps SDL2, ALSA, libFLAC and zlib dynamic). The developer build
still loads UI assets from the source tree.
`./nso` works from any directory: data paths are resolved next to the binary
(override with `NSO_BASE_DIR=/path/to/nso`). NSO creates `config/` on the first
run, and `assets/cache`, `assets/images/...`, `repos/`, `logs/` and `saves/` as
needed.

## Usage

| Action | Keyboard | Gamepad (Nintendo layout) |
| --- | --- | --- |
| Move | Arrow keys | D-pad / stick |
| Confirm / start game | A | A (right face) or Start |
| Back | B (or Backspace) | B (bottom face) |
| Move a game (hold to sort, arrows move it) | Y (hold) | Y |
| Game details panel | X | X |
| Status menu (tabs, including Emulated scraping) | S | (also from the in-game Home menu) |
| Status-menu tabs: previous / next (stops at the ends, skips hidden tabs) | Left / Right | D-pad / stick Left / Right |
| Organization sidebar | O | |
| Sort panel | T (or hold Y) | C-Right on the N64 pad |

On the main menu, Down moves to the dock: **Downloads** (the self-updater),
**Controllers** and **Power**. Power opens a dialog with **Shut down**, **Close NSO**, and
**Cancel** (Cancel is the default).

**Controllers** lists the keyboard and only the pads connected now (name, player LEDs,
a battery gauge under each pad when BlueZ or sysfs reports a level). **Change Grip/Order**: each pad's first press takes the next
player slot; B ends it. The slot is saved per pad (`ctrl.<id>.player` in `config/nso.cfg`; the id
is the Bluetooth address, else the USB port plus vendor/product) and feeds Mednafen ports 1-4,
mupen64plus `Control1-4` and the embedded games. With no slot saved, player N is pad N as before.
**Search for Controllers** talks to BlueZ itself over the system D-Bus (no external tools): it
scans, lists only game pads, and A pairs, trusts and connects the selected one. Y on a paired or
connected pad asks to confirm, then disconnects and removes (forgets) it. **Button Mapping**
picks a pad and runs **Map Controller** (press each button when asked, no press in 6 seconds skips one;
saved as `ctrl.<id>.map`; running it again starts over, skipping every prompt goes back to the defaults).
That one mapping drives NSO's menus on every system and the games' buttons of every system. A pad's
type (its icon: NES, SNES, N64, GameCube, else the dock's controller glyph) is found from the name
the pad reports, as whole words against the names of NSO's own systems; nothing is saved for it. NSO knows no pad models: every pad gets a gamepad mapping built from its sysfs buttons
and axes plus what was taught, so raylib reads it and the pad drives every menu. A pad raylib still
can't read is read from `/dev/input/js*`. The bottom left of the Controllers screen shows the main
pad (P1, else the last one used). `NSO_PAD_LOG=1` prints menu input, `NSO_PAD_NOMAP=1` skips the
mappings.

**Updates.** The release build checks the latest Vulto/nso GitHub release in the
background at startup (silent when offline, never blocks the UI). If its tag is
newer than the running version, the Downloads icon glows, and while the cursor
is on it a short note says which version is available. Pressing it downloads the
release's linux tarball, verifies it (SHA-256 when GitHub publishes one, plus
structure and ELF checks), swaps `nso`, the bundled `mednafen` and
`nso-norumble.so` in with atomic renames (rolled back on failure) and restarts
NSO. With no update the button does nothing. Source/dev builds never self-update.
`NSO_UPDATE_API` overrides the API URL (a `file://` JSON works) for testing.

In the status menu's **Emulated** tab, **Download all box arts** scrapes a
cover for every detected ROM, and **Select games** lets you pick a subset
(with a preview of the focused candidate). Covers come from the per-system
[libretro-thumbnails](https://github.com/libretro-thumbnails) repos. A ROM is
identified by its content (CRC32 for cartridges, the disc ID for GameCube
ISO / CISO / RVZ) against the libretro-database No-Intro / Redump list, whose
names are the thumbnail filenames; the title is matched only for ROMs the list
does not know. That list is downloaded once per system and kept in
`assets/cache/romid-<system>.txt`.

In supported ports (the patched SNES games) F5 saves a state without leaving
and F12 (or Home) saves and returns to NSO.

On Linux/X11, child-process games also share NSO's in-game menu: press End or
the controller Guide button to Continue, Reset Game, or return To Game
Selection. Embedded games keep their module menu and suspend-point support.

To Game Selection leaves the game paused in the background (one game at a
time). Starting it again resumes it where it was.
Starting a different game first asks "Close <game>?": Yes (A) closes
the paused game and starts the new one, No (B / Backspace) goes back to the
grid. Quitting NSO closes the paused game too.

While a Mednafen game or a reparented port owns the screen, NSO stops
redrawing the 1920×1080 4×-MSAA grid and waits on input (End still opens
the menu, and the enter/leave animations still play). Embedded modules
keep the game loop and only skip that extra frontend drawing. While a
game is running, interface images (covers, platform art, and other large
frontend textures) are unloaded to free RAM; the current cover is kept
for the launch and return animations. On the way back, the visible
screen around the cursor is loaded first (during the exit animation),
then the first and last screens of the list, then the middle, without
blocking the menu. The grid is shown only once that visible screen is
complete (the previous frame is held; there is no loading screen). The
same happens at startup, after the existing enter animation.

### Settings

Open a system, press O for the sidebar and pick **Settings** (per-system
options such as Pixel Perfect, Scanlines, CRT Geometry, Show controls and the
controller map). The language is set with `language=pt-BR` (or `en`) in
`config/nso.cfg`. The N64 / GameCube / source-port / recompilation sections
below describe the source tree; the release build hides GameCube (N64 shows its PC Ports and Emulated tabs) and
the Recompilation / Native source port statistics (build with
`-DNSO_SHOW_ALL_SYSTEMS` to show them).

- **Image scraping:** in the game grid press S and open the **Emulated** tab.
  "Download all box arts" fetches missing covers; "Select games" scrapes a
  chosen subset (with a preview). Covers come from
  [libretro-thumbnails](https://github.com/libretro-thumbnails) (per-system
  GitHub raw files, No-Intro names); no account or API key is needed. They are
  saved to `assets/images/systems/<system>/`. A short message is shown when a
  title has no matching art.
- **Repository download:** pick a port (or "Download all") to clone it into
  `repos/<system>/...` and build it with `tools/repo_sync.sh`. The status column
  shows progress; full logs are in `logs/repos/<name>.log`. Missing build tools
  are listed as "Missing deps: ...". N64 and GameCube ports are large and can take a
  long time to build.
- **Language:** English / Português.
- **CRT Geometry (below Scanlines on NES / SNES; "Game Screen" on N64 / GameCube):** a
  CRT-monitor look (screen curvature, rounded corners, beam scanlines, glow, dot mask)
  from the shader in `shaders/crtgeom.glsl`. It draws inside the picture area picked by
  Pixel Perfect / 4:3, so those keep their sizes. Saved per system as `<system>.crtgeom`
  in `config/nso.cfg` (off by default). A toggles it On or Off. When it is on,
  the shader always uses the faster path (no 3-tap scanline filter, cheaper
  glow, no filmic tone map).
  The shader runs at an internal size of about 960×720 (4:3) into a
  non-MSAA target, then the picture is scaled to the output so the 2-pixel
  phosphor mask stays sharp. Where it applies:
  - **Games NSO draws itself** (the embedded modules: Super Mario Bros, Mega Man 3,
    Super Mario World, Star Fox, Super Mario 64, Majora's Mask, Star Fox 64, Mario Kart 64,
    AeroGauge),
    including the pause menu's frozen frame, the return-to-grid zoom and the rewind
    overlay: raylib shader, built once at start. NES/SNES: the shader draws the scanlines
    (they follow the Scanlines toggle) instead of the plain dark bands. N64: always with its
    beam scanlines (no Scanlines toggle there).
  - **NES / SNES games run by Mednafen** (all `roms` games): a Mednafen with a small
    patch, `tools/mednafen-nsocrt.patch` (apply to the `mednafen/` tree; an unpatched
    Mednafen fails to start with the toggle on). The rewind overlay uses the same shader,
    so holding rewind does not change the look.
  - **Zelda: Ocarina of Time (Ship of Harkinian):** `tools/soh-nsocrt.patch` (apply with
    `patch -p1` in `repos/n64/soh-src`, then rebuild `soh.elf`) draws the game picture through
    the same shader: ImGui draw-list callbacks around the game image switch to the
    `NSO_RAYLIB` variant of `shaders/crtgeom.glsl`, the game is always rendered into its own
    framebuffer for that, and the picture is sampled as a 480-line source (like the N64
    consoles), so the beam lines look the same at any window size. NSO sets
    `NSO_CRTGEOM_SHADER`, `NSO_CRTGEOM_SCAN` and `NSO_CRTGEOM_PARAMS` for it and the patched
    port re-reads the params file when it changes. The frame NSO captures for its End menu is
    drawn plain by the port, and NSO filters that frozen frame and the preview itself with the
    same 480-line source, so nothing is filtered twice. `nso` looks for the marker
    `nso-crtgeom-hook-v1` in `soh.elf`: an unpatched build keeps the CRT Geometry items hidden
    for Ocarina of Time (the game runs as before).
  - **Banjo-Kazooie (Lighthouse), and the older Mario Kart 64 SpaghettiKart binary:** the
    same libultraship hook as Ocarina of Time, as `tools/lighthouse-nsocrt.patch` and
    `tools/spaghettikart-nsocrt.patch` (`patch -p1` in `repos/n64/Lighthouse` /
    `repos/n64/spaghettikart-src`, rebuild). Mario Kart 64 itself is now the in-process port
    above, which NSO draws itself. These ports use NSO's generic End-menu launcher
    (`nso --menu-launcher`), which stops the game right after End, so the last frame would
    already be filtered. For `crtHook` games the launcher therefore creates the flag file
    `<state dir>/nso-crt-plain` (`NSO_CRTGEOM_PLAIN`), waits up to 2 s for the hook's
    `<flag>.ack` (written after two plain frames), and only then stops the game; "resume"
    removes both files before continuing. Any other libultraship port with the same
    `Fast3dGui.cpp` / `interpreter.cpp` can reuse these patches.
  - **Perfect Dark:** `tools/perfect_dark-nsocrt.patch` (on top of the NSO End-menu bridge
    in `port/src/nso_bridge.cpp`; `patch -p1` in `repos/n64/perfect_dark-src`, rebuild).
    The port has no ImGui, so the hook is a post pass at the buffer swap
    (`port/fast3d/nso_crtgeom.cpp`): the back buffer is copied and redrawn through the
    `NSO_RAYLIB` shader. The bridge asks for two plain frames before it signals NSO.
  - **Not covered** (separate programs with their own window and renderer, NSO cannot
    filter them): NES OpenMadoola, OpenDana (Fire 'n Ice), Dr. Mario, Faxanadu, Zelda,
    Metroid; SNES zelda3, Super Metroid, F-Zero, Go Go Ackman, Kirby Super Star, Super
    Mario All-Stars, Super Mario RPG, Mega Man X2/X3; the N64 ports that are not built
    here or use RT64 / Aurora / Vulkan renderers (recomps, GameCube ports), and Super Smash
    Bros (older libultraship without `Fast3dGui.cpp`). The toggle shows for them but has no
    effect (the item stays hidden in their menus) until the port gets the hook.
  - **Fine settings (End menu > "CRT Geometry"):** with the toggle on, the pause menu of every
    covered game has a "CRT Geometry" item that opens a screen with sliders only (Back returns
    to the list; the toggle on the games screen stays the master on/off): CRT Gamma, Monitor
    Gamma, Overscan, Saturation, Curvature, Distance, Angle, Aspect, Corner Size, Corner
    Smooth, Halation, Filmic (the MAME-PSGS.vsh parameters). Left / Right move a slider (held:
    auto-repeat), the middle of each bar is the stock value (CRT Gamma 2.4, Monitor Gamma 2.2,
    ...). Overscan is one scale for both axes; Aspect scales the y of the shader's aspect
    (middle = the picture's own shape); Angle is the y tilt only and the upstream `const vec2
    angle` stays untouched until you move it; Curvature runs backwards (right = rounder, a
    smaller R). Hold A 0.9 s: this slider returns to the default; on the last row, all of them.
    A live preview of the paused picture sits on the right; Back / End saves and the game
    uses the values when it resumes. Per game in `config/crtgeom/<system>/<title>.cfg`
    (`key=step`, steps 0-40, 20 = stock; an unset key inherits `config/crtgeom/<system>/_default.cfg`,
    a hand-edited file of the same format, then the stock value). Mednafen is a separate
    process: NSO writes the resolved values to `saves/<system>/mednafen/nso-crtgeom.params`
    (`NSO_CRTGEOM_PARAMS`) and the patched Mednafen re-reads it whenever it changes. The
    preview of a Mednafen game uses its raw frame from the rewind shared memory (the End
    menu's screenshot already carries Mednafen's shader).
- **NES / SNES / N64 controller (below the scrape/Hide rows of each):** shows the pad and
  lights each button you press in white. Holding A for 0.9 s starts the mapping (a ring
  fills on the hint bar's A glyph; the holds' controls light only the button they are bound to): it asks for one button at a time (Up, Down, Left,
  Right, Select, Start, B, A; the asked button blinks on the pad): press the key or pad
  button for it (inputs are edge-triggered: release everything between buttons). Esc
  (or 10 s idle) cancels and keeps the old map. Holding ZR (Left Shift on the keyboard) for 0.9 s deletes
  the custom map. Leaving the screen takes holding B for 0.9 s (a ring fills on the B
  glyph); during the mapping, holding a button for 0.9 s skips that prompt and keeps its
  mapping. Saved as `nes.map.*` in `config/nso.cfg` after the last button; it
  applies to Mednafen (via `nes.input.port1.gamepad.*`), the embedded NES games
  and the NESRecomp ports (written to their `config.ini` on launch). OpenMadoola
  and OpenDana keep their own input settings. The SNES screen is the same (Up, Down, Left,
  Right, Select, Start, Y, B, X, A, L, R, ZL, ZR; saved as `snes.map.*`) and it applies to
  Mednafen (`snes.input.port1.gamepad.*`), the embedded SNES games (Super Mario World, Star Fox),
  zelda3 and sm (the `Controls` lines of `zelda3.ini` / `sm.ini`, keys and pad) and the snesrecomp
  ports (`keybinds.ini` `[player1]`: those ports only take keyboard keys, so a mapped pad button
  does not reach them). ZL / ZR are drawn and mappable like the Switch Online pad's; no SNES game
  reads them, so they are not handed to the game, but NSO's rewind uses them (tap ZL / ZR to browse
  the rewind strip, A applies, tap both for the Suspend Menu).
  The N64 screen is the same too (D-pad Up/Down/Left/Right, Stick Up/Down/Left/Right, Start, A, B,
  Z, L, R, C-Up/Down/Left/Right; saved as `n64.map.*`). Z is drawn apart from the body, with a leader
  line to the trigger behind the middle prong. The stick directions are digital (full tilt; the
  analog stick keeps working when none of them is held) and the stick's rings shift with the tilt.
  It applies to the N64 games NSO runs inside its window (the embedded ones: Super Mario 64, Star Fox
  64, ...). The external N64 ports (SoH, Perfect Dark, Ship ports, the recomps ...) read their own
  controller setup through SDL and are not touched, and there is no Mednafen N64 module: set their
  controls in their own menus. A Switch-mode N64 pad (057e:2009 / 2019) keeps its C buttons as the
  right stick everywhere; they light the C directions on this screen too.
  A system's map also drives NSO's menus while that system is selected: its D-pad and A / B / Start
  navigate and confirm / go back, X (or C-Up on the N64 pad) opens Details, Y (or C-Down) opens the
  sort panel and C-Left opens the sidebar. The keyboard and the pad's standard buttons keep working.

### ROMs

NSO never downloads ROMs. When a port needs one the status shows
"ROM needed: <file>"; copy your own dump to the path shown (for example
`roms/NES/`, `repos/snes/smw/smw.sfc`, or `repos/n64/sm64ex/baserom.us.z64`).
SMBR reads its verified ROM from `roms/NES/`; in a developer checkout it also
finds a ROM in `repos/nes/smbr/`. Fire 'n Ice (OpenDana) takes the European
*Solomon's Key 2* ROM dropped directly in `repos/nes/opendana/`; it is imported
on first launch.

### System images

System art is not included. Without it the main menu and the system splash
show the console name as text. To use your own art, save a 1920x1080 PNG at:

- `assets/images/systems/nes/nes.png`
- `assets/images/systems/snes/snes.png`
- `assets/images/systems/n64/n64.png`
- `assets/images/systems/gamecube/gamecube.png`

The menu card shows a square centre crop of the image. The gear icon
(`assets/images/ui/gear.png`, optional) falls back to a drawn gear.

## Supported projects

The launcher can clone, build, and launch the following source ports (see
`src/repos.h`):

**SNES:** smw, zelda3, sm

**NES:** SMBR, OpenMadoola, OpenDana

**N64:** sm64ex, Ship of Harkinian, 2 Ship 2 Harkinian, Perfect Dark, SpaghettiKart

**GameCube:** Dusklight, melee-pc, Metroid Prime, Paper Cut

**Zelda Ocarina of Time (Ship of Harkinian):** download and build it from the
N64 PC Ports tab. In game, F5 saves to an NSO suspend point, F6 changes the slot,
and F7 loads it. Press End or the controller Guide button to open the same NSO
pause menu used by the embedded games, with Continue, Load/Create Suspend Point,
Restart, and To Game Selection.
Open the NSO Save States panel to resume a point on the next launch.
SoH's snapshots keep SoH's own limitation: they can fail across scene and
load-zone transitions.

**Perfect Dark:** on Linux/X11, End or the controller Guide button opens NSO's
shared pause menu. Continue resumes; Restart relaunches the game; To Game
Selection exits to NSO. In-game suspend points are unavailable because the
port does not provide a safe live-session snapshot.

**Star Fox (SNES):** runs as an in-process module and uses NSO's pause menu
and suspend-point slots. Start its download and build from the SNES PC Ports
tab; the game repository supplies its own build recipe.

### Static recompilations

Also built from source (never prebuilt releases), from the static
recompilations listed on
[retroreversing.com](https://www.retroreversing.com/source-code/decompiled-retail-console-games)
that document a Linux build. Each needs your own ROM dump: put it in the
game's `repos/<system>/<game>-recomp/` folder under the name the gear screen
shows (NES ones need no ROM to build and ask for it when the game starts).

**SNES:** F-Zero, Go Go Ackman, Kirby Super Star, Super Mario All-Stars,
Super Mario RPG, Mega Man X2, Mega Man X3

**NES:** Dr. Mario, Faxanadu, The Legend of Zelda, Mega Man 3, Metroid

**N64:** Bomberman 64, Bomberman Hero, Chameleon Twist, Donkey Kong 64,
Dr. Mario 64, Duke Nukem: Zero Hour, Extreme-G, Harvest Moon 64, Mystical
Ninja Starring Goemon, Quest 64, Snowboard Kids, Snowboard Kids 2, Space
Station Silicon Valley, Mega Man 64, Sin and Punishment, BattleTanx: Global
Assault, Battlezone: Rise of the Black Dogs, Turok: Rage Wars, Yoshi's Story,
Pilotwings 64, Body Harvest, Hybrid Heaven, Wave Race 64, GoldenEye 007, Jet
Force Gemini, Conker's Bad Fur Day, Banjo-Tooie

Most N64 ones need `clang`, `lld` (`ld.lld`), `cmake`, `ninja`, SDL2 and
GTK 3; GoldenEye 007 also needs `xdelta3`. A missing tool is reported in the
gear screen before anything is built.

## Third-party emulators

NES, SNES and Mega Drive ROMs run in [Mednafen](https://mednafen.github.io/) (GPL-2.0-or-later).
N64 ROMs run in [mupen64plus](https://github.com/mupen64plus) (mupen64plus-core, -ui-console,
-audio-sdl, -input-sdl, -rsp-hle; GPL-2.0-or-later) with the
[GLideN64](https://github.com/gonetz/GLideN64) video plugin (GPL-2.0-or-later). Each runs as its
own process; their licenses are in their trees and in the release's `mupen64plus/LICENSES/`.

## Third-party font

`assets/fonts/NotoSansCJKkr-Regular.otf` is Noto Sans CJK by Google/Adobe, licensed under the SIL Open Font License 1.1 (see `assets/fonts/LICENSE-NotoSansCJK.txt`).

## Third-party shader

`shaders/crtgeom.glsl` is derived from [MAME-PSGS](https://github.com/TheCodeTherapy/MAME-PSGS)
by Marco Gomez (@TheCodeTherapy), licensed under the Apache License 2.0, itself
based on the CRT-geom shader family. Changes (single-file port, uniforms, beam
scanline control, no palette emulation) are listed in the file header.
