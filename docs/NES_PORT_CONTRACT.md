# NSO NES port contract

What an NES PC port must be to ship in NSO, and how to build one. This file is self-contained; it talks to the host
through `sdk/nsomod.h` (the C ABI), `src/embed.h` (loading and running the module), `src/portget.h` and
`src/portsrc.h` (building it) and `src/gamelaunch.h` (launching it). "Must" is a requirement. Audience: an agent
porting an NES game to raylib + C23 as an in-process NSO module.

The policy in one sentence: **the game's logic is C23 in the port's repository; the only bytes that come from the
user's ROM are extracted at build time into ignored build output; the built binaries contain that asset pack, never
the ROM; at runtime the module never opens the ROM.**

## 1. Hard constraints

| # | Rule |
|---|---|
| 1 | Language: C23 only (`-std=c23`). No C++, no Python, no CMake, no Makefile, no shell in the port's own repo. |
| 2 | Dependencies: libc, libm, POSIX/Linux and raylib. Nothing else (no SDL, GLFW, raw OpenGL calls). |
| 3 | Build system: `nobuild.c` with the vendored `nobuild.h` (`cc -o nobuild nobuild.c && ./nobuild`). |
| 4 | Flags: `-std=c23 -O3 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -D_FORTIFY_SOURCE=2`. Zero warnings. Linux x86_64. No network at build time. |
| 5 | Never commit a ROM, an extracted-bytes dump, a generated asset pack, or a save/state file. Verify the user's ROM at build time. The build extracts exactly the assets the engine references into ignored build output; compact source-level gameplay tables are fine, a full PRG/CHR image — embedded, linked or generated — is not. |
| 6 | Input only from NSO (`NsomodInput`). The module never reads keyboard, mouse or gamepad and never hardcodes a controller. |
| 7 | The module never opens a window or audio device, never calls `InitWindow`/`CloseWindow`, never draws a menu, legend, pause screen or letterbox bars. NSO draws all UI. |
| 8 | Writes only under the `data_path` NSO passes (`systems/nes/<id>/saves/`). Never `~` or the working directory. |
| 9 | The standalone game and the NSO module share one engine (`core/`); `main.c` opens the game directly. |

## 2. Repository layout (copy this)

```
nobuild.c, nobuild.h     build recipe (nobuild.h is the vendored nobuild library)
core/                    engine, no raylib: CPU helpers, game logic, PPU, APU, asset-pack loader, SHA-1, suspend
  <game>.h                 engine API + structs (one pointer-free state struct lives here)
module/nsomod.c          the NSO ABI; the only file with raylib calls besides main.c
module/export.map        linker version script: global nsomod_*; local *
module/raylib.h          minimal raylib declarations (only the calls the module uses)
include/nsomod.h         copy of the ABI header, used when NSO_DIR is unset
main.c                   standalone game (real raylib window + audio)
tests/ tools/            unit tests, fuzz, leakcheck; tools/romsha.c (ROM verifier) and tools/assetsgen.c with
                         tools/assets.manifest (the build-time asset extractor)
LICENSE README.md PLAN.md
```

Name the port `<id>` (lowercase). Module file: `lib<id>mod.so`. Keep the split core / module / game entry point;
prefix engine symbols with the game's short name if you like, but keep the layout above. The build recipe **is** this
repo's `nobuild.c`: NSO spawns it directly from C (section 10); there is no separate recipe script.

## 3. The porting method

The port is **not** an NES emulator: it runs no 6502 code and generates no C from the ROM.

- **Logic**: the game's 6502 code as C23 — a translated decompilation (instruction by instruction, same flag effects)
  or a native C implementation of the game. Two entry modes: reset, then one NMI frame per call. Memory goes through
  read/write helpers (RAM mirror, PPU registers, OAM DMA, pads, APU registers, PRG bank).
- **Shared hardware**: the console's hardware is `systems/nes/runtime/nes.h` (`nes.c`), shared by every NES port
  and never copied into one: the cycle-exact CPU bus clock with OAM/DMC DMA, the PPU, the APU, the pads and UxROM
  bank switching. It holds no game code and no ROM; the DMC sample bytes it fetches come from the port's own asset
  pack through the cartridge read given to `nes_attach`. Game logic, data tables and cycle counts stay in the
  port's repository.
- **Cycle counting**: each routine spends the cycles the original game's routine takes on the path it took:
  `nes_cycles` for internal, RAM and ROM cycles, `nes_read` / `nes_write` for each hardware register access on its
  own cycle, `nes_interrupt` when `nes_irq_pending` says the NMI is due. NMI and vblank timing, idle-loop counters
  (random numbers), sound writes and DMA stalls then match the console. The game's disassembly is the reference.
- **Data**: the engine never reads the user's ROM image. Everything it needs from the dump — tilesets, sprite
  graphics, music sequences, level tables — is listed as byte spans in `tools/assets.manifest` and packed at build
  time by `tools/assetsgen.c` into `build/assets.c` (ignored), in the port's own layout; the engine loads that pack
  once at init and addresses it through its own symbols. Plain gameplay constants (enemy speeds, stage order, hit
  boxes…) may live compactly in source as tables; a full ROM image or a generated dump of it may not.
- **Determinism**: no wall clock, no `rand()`, no threads in the core; the same inputs give the same frames. One call
  = one game frame. No frame interpolation inside the port.
- **Picture**: a software PPU renders the native 256x240 frame into a `uint32_t` framebuffer (`0xAARRGGBB`); the
  module uploads it to one 256x240 `Texture2D` (RGBA8 from `GenImageColor`, `TEXTURE_FILTER_POINT`). The port never
  scales, letterboxes or shades it — NSO places and filters the texture.
- **Audio**: model the console's APU in `core/`; mono signed 16-bit at the sample rate NSO passes (48000). Each frame
  queues a fixed sample count derived from the console's frame rate, never from wall clock or from how much NSO has
  pulled; `audio_pull` hands those out.
- **State**: everything that defines the game lives in one pointer-free struct. The asset pack, the framebuffer, the
  audio queue and resampler tables stay outside it. That struct is the rewind snapshot and the suspend payload.
- **Mappers / battery**: the mapper lives in `core/`. A game with battery RAM keeps its save under `data_path`
  (section 7); a game without one has no such file.
- **Credits**: whatever upstream source the logic came from is credited in `README.md` and the file headers, per its
  license; an unlicensed translation is stated as such there.

## 4. ROM provisioning and build-time extraction

- NSO never ships or downloads a ROM. The user's dump lives in `systems/nes/roms/` (any file name, up to 3 folder
  levels); NSO finds it by **size, then SHA-1** (`PortGet_FindRom`, `PortGet_RomOk` in `src/portget.h`); in a developer
  checkout it also searches `systems/nes/repos/<id>/` (`PortAsset.sourceDir`). Name and extension do not matter.
- The port pins the exact dumps it supports: byte size, SHA-1 (comma-separated list for several dumps), iNES header,
  mapper, mirroring. `tools/romsha.c` (built by `nobuild` as `build/romsha`) refuses anything else before the
  extractor runs; the extractor verifies again; the module refuses at init if the pack it was built from does not
  match what the engine expects.
- **Extraction, the mandated method**: `tools/assets.manifest` lists every byte span the engine needs, one line per
  span (`<path in the original asset tree> <offset> <size>`). `tools/assetsgen.c` reads the verified ROM and writes
  `build/assets.c` (ignored) holding exactly those spans, packed in the port's own layout. `nobuild module <rom>` is
  verify (`build/romsha <rom>`) then extract (`build/assetsgen <rom> tools/assets.manifest build/assets.c`) then
  compile. The engine loads the pack's arrays once at init; **the module never opens the ROM at runtime** and NSO
  passes no ROM path (`NsomodConfig.data_path` is the save dir).
- Neither the repository, NSO's release nor a port's checkout may contain a ROM or a generated asset pack;
  `.gitignore` covers `build/`, ROMs, `.<id>-rom` and any generated output.
- `.<id>-rom` is a one-line ignored file remembering the ROM path given to `./nobuild /path/to/game.nes`;
  `./nobuild clean` keeps it. It is local build state and is never read by NSO.
- The build **requires** the user's ROM — there is no stub build: an asset-only port cannot compile without it. Run
  leak checks on a clean source export and exclude ignored generated assets and the local ROM.

## 5. The module ABI (exact)

Header: `sdk/nsomod.h` (`NSOMOD_API_VERSION 3`, `NSOMOD_API_VERSION_MIN 2`). The port's `include/nsomod.h` is the
subset it uses; `nobuild` compiles against `$NSO_DIR/sdk/nsomod.h` when `NSO_DIR` is set (that path is placed
before the repo's own `-Iinclude`, so NSO's header wins). NSO loads the module with
`dlopen(path, RTLD_NOW | RTLD_LOCAL)` (`Embed_Start`, `src/embed.h`).

Shared glue: `sdk/nsomod_glue.h` (header-only, staged next to `sdk/nsomod.h`). A port's `module/nsomod.c`
includes it after defining the hooks `GLUE_W`, `GLUE_H`, `GLUE_FPS`, `GLUE_SNAP_SIZE`, the buffers
`glue_rgba`/`glue_rgb`, and `glue_init`, `glue_step`, `glue_draw`, `glue_audio`, `glue_save`, `glue_load`,
`glue_shutdown`, `glue_snap_save`, `glue_snap_load`. The glue owns the players 1-2 pad copy, the frame
texture, the `NsomodFrame` fill and the five `nsomod_*` exports; new ports must not copy those.

### 5.1 Exports

`nm -D --defined-only build/lib<id>mod.so` must list only `nsomod_*` symbols (`module/export.map`:
`global: nsomod_*; local: *;`, with `-fvisibility=hidden` and `__attribute__((visibility("default")))` on each
export). The port exports exactly these five:

| Symbol | Signature | Required | Contract |
|---|---|---|---|
| `nsomod_get_api` | `const NsomodApi *nsomod_get_api(void)` | **yes** | returns a static `NsomodApi` |
| `nsomod_raylib_version` | `const char *nsomod_raylib_version(void)` | yes for NES ports | returns the `RAYLIB_VERSION` the module was compiled against; NSO refuses to start the module if it differs from its own (`Embed_RaylibVersionOk`, exact string match) |
| `nsomod_frame_texture` | `bool nsomod_frame_texture(NsomodTexture *out)` | yes | after each `frame()`: `out->id` = the GL texture id, `width`/`height` = 256x240 (the picture size), `flip_y = false` (a plain `Texture2D` is top-down). Returns false while there is no texture |
| `nsomod_input_pads` | `void nsomod_input_pads(const NsomodInput *pads, int count)` | yes (2 players) | called once per NSO tick, before that tick's `frame()` calls, with `count` = 4 (`pads[0]` is also `frame()`'s argument). Keep players 1-2, ignore 3-4; clamp `count` to `[0, 2]` |
| `nsomod_snapshot` | `const NsomodSnapshot *nsomod_snapshot(void)` | yes | rewind (section 7) |

Optional exports NES ports leave out (NSO treats them as absent): `nsomod_frame_dt` (NES is fixed-step; NSO paces by
`NsomodApi.fps`), `nsomod_present_fps`, `nsomod_will_logic`, `nsomod_did_logic`, `nsomod_skip_interp`,
`nsomod_host_size`, `nsomod_set_target`, `nsomod_rumble`, `nsomod_rumble_pad`, `nsomod_cvar`, `nsomod_game_fps`.
Adding any of them is allowed only if NSO's host code (`src/embed.h`) documents what it does; a plain NES port has
none.

Undefined symbols: `nm -D --undefined-only` must show only libc/libm and the raylib functions you declared.
`ldd build/lib<id>mod.so` shows only `libm`, `libc` and the loader: no raylib, SDL or GL.

### 5.2 `NsomodApi` values for an NES port

```c
static const NsomodApi api = {
    .version = NSOMOD_API_VERSION,          /* 3 */
    .fb_w = 256, .fb_h = 240,               /* native size, fixed */
    .fps = 60.0988,                         /* NTSC: 600988.0 / 10000.0; PAL ports 50.0070 */
    .channels = 1,                          /* mono */
    .init = mod_init, .frame = mod_frame, .audio_pull = mod_audio,
    .state_save = mod_save, .state_load = mod_load, .shutdown = mod_shutdown,
    .keep_loaded = true,
};
```

NSO rejects the module (before `init`) if `version` is outside 2..3, `fb_w/fb_h <= 0`, `channels` is not 1 or 2, or
`init` returns false. NSO calls API functions serialised (never concurrently), except `state_load` (see 5.4).

### 5.3 Callbacks

| Callback | Signature | Must |
|---|---|---|
| `init` | `bool (*)(const NsomodConfig *cfg)` | fail if `cfg->data_path` is NULL/empty; load the asset pack once and reset the engine; (re)create the 256x240 RGBA texture (`GenImageColor` -> `LoadTextureFromImage` -> `UnloadImage`, point filter); return `tex.id != 0`. Called with NSO's GL context current; `cfg->sample_rate` is 48000. Must be callable again after `keep_loaded` re-entry without losing the game (a `started` flag; refresh `data_path`; unload the old texture first) |
| `frame` | `NsomodFrame (*)(const NsomodInput *p1)` | apply pads (P1 from `p1`, else the last `nsomod_input_pads` copy; P2 from that copy), run one game frame, render, `UpdateTexture`, also fill an RGB24 buffer; return `{rgb24, 256, 240, 4, 3}`. Exactly one game frame per call; `p1` may be a zero pad (frame shown after a suspend load or a rewind step) |
| `audio_pull` | `size_t (*)(int16_t *out, size_t max)` | copy up to `max` queued mono samples, return the count. Never blocks; returns 0 when empty; samples come only from frames that ran |
| `state_save` / `state_load` | `bool (*)(const char *path)` | section 6 |
| `shutdown` | `void (*)(void)` | `UnloadTexture`, zero `tex.id`, `started = 0`, zero the engine. Frees every raylib resource and resets so the next `init` starts a fresh game |

`NsomodFrame` fields for NES: `width 256, height 240, aspect_x 4, aspect_y 3`. `rgb24` must still point at a valid
256x240x3 buffer even though NSO uses the texture (older host paths and the rewind fallback read it). NSO's inputs map
to NES buttons as: `up down left right a b select start` (`x y l r z` and the stick floats are ignored for NES). NSO
fills them from the user's controller mapping (`PADMAP_NES_DEF`, `src/padmap.h`); the port does no mapping.

### 5.4 Raylib in a module

- The module does not link raylib. Its calls resolve to NSO's copy, in NSO's GL context, which is current during
  `init()` and `frame()` (outside NSO's `BeginDrawing`). The release `nso` links raylib whole and exports exactly the
  `RLAPI` functions of `raylib.h` and `rlgl.h` plus `tools/host-exports.txt`; the dev `nso` links `-lraylib`
  dynamically.
- The module compiles against its own **minimal `module/raylib.h`** (declares only the types and the functions the
  module uses; it is found through `-Imodule`, which beats the system header). Every declaration there must match the
  installed `raylib.h` exactly — tie it to the installed header with a test or a build step, because nothing else
  does. The real version string is injected at build time: `-DRAYLIB_VERSION="<NSO's>"` from the environment variable
  `<ID>_RAYLIB_VERSION`; the header's fallback is only for hand builds.
- Only raylib texture calls are allowed: no `BeginDrawing`, no render textures left bound, no shaders, no raw GL. If
  a port needs a `RenderTexture2D`, it restores framebuffer, viewport and matrices before returning and sets
  `flip_y = true`.
- `state_load` runs on a worker thread while the game is paused (`Embed_LoadWorker`); it must not call raylib or GL.
  NSO then calls `frame()` once with a zero pad on the main thread.

## 6. Suspend points (save states)

- NSO lists 4 slots per game in `GameEntry.stateDir` (`systems/nes/<id>/saves`): `Suspend point N.sav` plus a `.bmp`
  thumbnail it writes itself (read back from your texture). A port that implements `state_save` and `state_load` gets
  the Load/Create Suspend Point menu; leave both NULL and the menu hides them.
- NSO calls `state_save("<stateDir>/Suspend point N.sav.tmp")` and renames the result to `.sav` itself. The port must
  therefore write **only inside `data_path`** and reject any other path: resolve both with `realpath` and refuse
  anything outside; write `<path>.tmp`, `fflush` + `fsync`, `rename`, and delete the `.tmp` on any failure.
- File format (all little-endian): 16-byte header = a 4-byte magic chosen by the port, `u32` version, `u32` payload
  size (`sizeof` the state struct), `u32` CRC-32 (poly `0xedb88320`) of the payload; then the raw state struct. Bump
  the version whenever the struct changes, and reject on: short file, wrong magic, wrong version, wrong size, trailing
  bytes, bad CRC.
- A failed `state_load` must leave the live game untouched (parse into a local struct and only then import). A
  successful load clears the audio queue.
- `stateDir` and `data_path` are the same folder for a self-contained module (`StartEmbeddedGame`,
  `GetDataPath(game->stateDir)`), so the check above passes.

## 7. Rewind, fast forward, pause, restart, exit

All UI is NSO's. The port supplies mechanisms only.

- **Rewind**: `nsomod_snapshot()` returns a static `NsomodSnapshot { size, save, load }`. `size` must be `1..1 MiB`
  (`1u << 20`), else NSO disables rewind. `size` = `sizeof` the state struct; `save` = export it to a buffer; `load` =
  import from it. NSO keeps 600 snapshots, one per game frame for NES, calls `save` after every logic frame while
  recording, and `load` before the next `frame()`, followed by one `frame()` with a zero pad. The snapshot must
  contain every bit of state that affects later frames (no pointers, no ROM, no framebuffer, no audio queue) so
  replays are identical.
- **Fast forward** is NSO calling `frame()` 4 times per paced step; NSO discards the audio it pulls while
  fast-forwarding or rewinding. The port needs nothing, but must not assume wall-clock pacing.
- **Pause / Suspend Menu**: NSO simply stops calling `frame()` and `audio_pull()`. Nothing runs in the module while
  paused.
- **Restart** (menu "Restart"): with `keep_loaded = true` NSO calls `shutdown()` then `init()` on the same loaded
  object (`Embed_Reload`); `shutdown` must have reset every static so `init` loads a fresh game. NSO keeps the last
  picture on screen during the swap.
- **To Game Selection** keeps the session: `keep_loaded = true`, `shutdown()` is not called, and `init()` is called
  again when the player re-enters (`Embed_Stop`/`Embed_Start`). `shutdown()` is called when NSO unloads the retained
  module (`Embed_DiscardRetainedModule`).
- **Close Game / quit NSO**: `shutdown()` runs; no thread, audio or window may outlive it.
- **SRAM (battery) ports**: keep the battery file at `<data_path>/<game>.sav`, written atomically (`.tmp` +
  `rename`), flushed on `shutdown()` and at least every few seconds of play after a change. Battery RAM is part of the
  snapshot and the suspend payload only if the game reads it back immediately; otherwise keep it outside, so rewind
  does not rewrite a user's save.

## 8. Display and sound handoff

- NSO places the picture. The port reports `fb 256x240` and `aspect 4:3`; `Embed_DestRectWindow` treats the aspect as
  4:3 and fills the window height, centred; the port never letterboxes. The CRT Effect, Pixel Perfect and Scanlines
  options of the system apply to the texture NSO shows: the port must not run its own shader or scanline pass.
- The texture is `TEXTURE_FILTER_POINT`; NSO re-filters it for its own passes.
- Audio: mono 16-bit at `cfg->sample_rate` (48000). NSO pulls in 1024-sample chunks (`EMBED_AUDIO_CHUNK`) into a
  raylib `AudioStream` it owns. The port opens no audio device. Per-frame sample counts must not depend on wall clock
  or on how much NSO has pulled.

## 9. Build: `nobuild.c`

Commands the recipe accepts (keep this grammar):

| Command | Result |
|---|---|
| `cc -o nobuild nobuild.c` | once; `./nobuild` rebuilds itself when `nobuild.c` or `nobuild.h` is newer |
| `./nobuild /path/to/game.nes` | verify the ROM (`build/romsha`), remember it in `.<id>-rom`, extract the pack, build `build/lib<id>mod.so` and `./<id>` |
| `./nobuild` | rebuild both with the remembered ROM |
| `./nobuild module <rom>` | build only `build/lib<id>mod.so` (what NSO's recipe runs; no `.<id>-rom` written) |
| `./nobuild check` | build, then compile and run every test, the export check and the `ldd` check; exit 1 on any failure but keep the binaries |
| `./nobuild clean` | remove `build/` (keeps `.<id>-rom`) |

Environment: `CC` (default `cc`), `NSO_DIR` (an NSO tree; the module is compiled with `-I$NSO_DIR/systems`),
`<ID>_RAYLIB_VERSION`, `<ID>_ROM`, `<ID>_FUZZ` (fuzz iterations).

Module link line: `cc -shared -fPIC -fvisibility=hidden -o build/lib<id>mod.so build/nsomod.o build/assets.o
<core objects> -lm -Wl,--version-script,module/export.map`, where `build/assets.o` comes from the generated
`build/assets.c`. The module object is compiled with the shared flags plus `-Imodule` and `-DRAYLIB_VERSION=...`.
Standalone player: `cc -o <id> build/main.o build/assets.o <core objects> -lraylib -lm -ldl -lpthread`. Both use
`-O3`. Object files rebuild incrementally from timestamps (the engine headers, the test headers, the NSO header and
`build/assets.c`).

`./nobuild check` runs (binaries in `build/`): unit tests for the SHA-1 vectors, for ROM header/size/SHA rejection
through the loader, for the CPU/PPU/APU helpers, for the suspend round trip (including refusing a path outside
`data_path`, refusing junk and leaving no `.tmp`), a scripted run plus a picture-sanity check (these two need the
built pack), a fuzz pass (random headers and suspend files must not crash) and a leak check; then
`nm -D --defined-only build/lib<id>mod.so` must show every export starting with `nsomod_` (at least 4 exist), and
`ldd build/lib<id>mod.so` must find no raylib, SDL or GL.

## 10. How NSO builds and starts the port

1. The user opens PC Ports and presses A on the game (or picks "PC port" in the info menu). NSO needs the ROM first
   (`PortGet_RomSeen`); without it nothing starts and the status shows "ROM needed".
2. `PortGet_Start` hands the port to a C worker thread (`src/portget_ui.h`): no shell anywhere and nothing
   downloaded or decompressed — the compiler and nobuild are spawned with fork/execvp, and the only programs run
   are the port's own build toolchain.
3. The worker takes the port's checkout `systems/nes/repos/<id>` (copied, minus `.git` and `build`) as the
   source tree; it must hold a `nobuild.c`, and without one the job fails and `build.log` says to clone it.
   Nothing is downloaded and nothing is compressed. It stages only NSO's module adapter (`sdk/nsomod.h`, plus `sdk/nsomod_glue.h`,
   `#embed`ded from `src/portsrc.h`) under a temp `NSO_DIR`, checks `cc` on the PATH (missing -> `missing.txt`),
   then runs the port's own recipe - its `nobuild.c` - exactly:
   `cc -std=c23 -Wall -Wextra -Werror -o nobuild nobuild.c` then
   `<ID>_RAYLIB_VERSION=<raylib> NSO_DIR=<stage> ./nobuild module <rom>`,
   with the child's stderr kept in `systems/nes/<id>/build.log`.
4. The module out of `build/` lands at `systems/nes/<id>/lib<id>mod.so` (`PortGet_Ready`: file exists); the temp
   tree is deleted and `build.log` removed on success. Failure keeps `build.log` (and `missing.txt` for an absent
   `cc`).
5. Launch: `StartEmbeddedGame` -> `GameEntry` has `embeddedModule = true` and no `embedRomKey`, so
   `data_path = <NSO root>/systems/nes/<id>/saves` (`GetDataPath(stateDir)`, created if missing). Module path =
   `<NSO root>/<dir>/<binary>`. All paths are relative to the NSO root (`NSO_BASE_DIR` or the binary's folder); the
   port knows only the `data_path` string it is given and never builds a path from `$HOME`, `argv[0]` or the cwd.

## 11. Registering a new NES port in NSO

Edit these:

| File | Entry |
|---|---|
| `src/systems/nes.h` (`nes_games[]`) | `{ .title, .boxartPath = "assets/images/systems/nes/<name>.png", .dir = "systems/nes/<id>", .binary = "lib<id>mod.so", .orient = SLOT_ORIENT_INHERIT, .stateDir = "systems/nes/<id>/saves", .embeddedModule = true }` |
| `src/portget.h` (`port_assets[]`, `PortAsset`) | `{ "systems/nes/<id>", "<id>", "systems/nes/<id>", "lib<id>mod.so", "systems/nes/roms", <rom bytes>, "<rom sha1>[,<rom sha1>]", 1, "systems/nes/<id>/saves", "systems/nes/repos/<id>" }`. `build = 1`. Several dumps: SHA-1s comma-separated. NSO tracks at most `PG_MAX` = 8 ports (`src/main.c`) |
| `src/portsrc.h` | nothing per port: the single `sdk/nsomod.h` embed every build port stages (the recipe is the port's own `nobuild.c`, sections 9-10) |
| `src/repos.h` (`nso_repos[]`) | row `{ "nes", "<label>", "<git URL, empty for a local-only checkout>", "systems/nes/repos/<id>", "lib<id>mod.so" }` (PC Ports tab) |
| `src/status.h` (`status_dirs[]`) | `{ "systems/nes/<id>", ST_NATIVE }`; an unlisted dir fails `Status_Known` in `status_test` |
| `assets/images/systems/nes/<name>.png` | box art |
| `src/portget_test.c` | assertions: `PortGet_ForRepoDir`, `PortGet_ForModule`, URL, sha length, `build == 1`, `sourceDir` |
| `README.md` | the PC-port paragraph and the "ROM needed" list |

The port's repo lives under `github.com/<owner>/<id>` and is a normal git checkout in `systems/nes/repos/<id>`
(git-ignored in NSO). Pin the checkout's commit in the port's own repository; `portget_test.c` asserts the registration.

## 12. Verification checklist for agents

Run in this order; everything scratch goes under a temp dir (e.g. `/tmp/<id>-verify/`), never `~`.

1. Clean export: copy the checkout (`cp -R systems/nes/repos/<id> /tmp/<id>-verify`, then delete its `build/` and `.git/`); copy the ROM there.
2. `cc -std=c23 -Wall -Wextra -Werror -o nobuild nobuild.c && <ID>_ROM=<rom> NSO_DIR=<nso root> <ID>_RAYLIB_VERSION=<nso's> ./nobuild check`: zero warnings, every test passes. NSO's version is the `RAYLIB_VERSION` in the `raylib.h` NSO builds against.
3. ABI: `nm -D --defined-only build/lib<id>mod.so` shows only `nsomod_*` (section 5.1 list); `nm -D --undefined-only`
   shows only libc, libm and the raylib functions you declared; `ldd` lists no raylib, SDL or GL.
4. Leak: `build/leakcheck` on the clean export without the ROM and built binaries reports nothing; `git ls-files`
   has no `.nes`, `.sav`, `.so`, `.o` and no generated asset pack.
5. Standalone smoke test: `./<id>` opens, shows the title, plays sound, accepts keys, resets on the reset key, Esc
   exits.
6. NSO integration: build NSO (`./nobuild` in the NSO root), start it under Xvfb with a throw-away root:
   `Xvfb :78 -screen 0 1920x1080x24 &`, `DISPLAY=:78 NSO_BASE_DIR=/tmp/<id>-nso-run ./nso`, with
   `systems/nes/roms/` holding the ROM there (a symlink is fine). Select NES -> the port, press A in PC Ports; the
   module builds into `/tmp/<id>-nso-run/systems/nes/<id>/lib<id>mod.so`, then launch the game. Check: picture is 4:3
   full height and sharp, sound plays, P1 and P2 (`nsomod_input_pads`) respond, End/Guide opens the Suspend Menu,
   create then load a suspend point (file `systems/nes/<id>/saves/Suspend point 1.sav` appears and loads, a corrupted
   copy is refused without changing the game), rewind and fast forward work, Restart gives a fresh game, To Game
   Selection then back resumes, Close Game returns to the menu and the process has no extra threads.
   `NSO_SCREENSHOT`, `NSO_AUTOSELECT` and `NSO_AUTOLAUNCH` exist in `src/main.c` for scripted runs.
7. Tests in NSO: `./nobuild check` (includes `portget_test`, `status_test`, `catalog_test`).
8. Clean: `git status` shows only intended files; nothing under `/home/<user>`; delete the scratch dirs you made.

## 13. Pitfalls

- The hand-copied `module/raylib.h` is a manual copy of raylib's structs with no compile-time tie to the installed
  header: add a test (or a build step) that fails when a declaration differs from the installed `raylib.h`.
- Resampler/FIR tables: size the window for `taps * phases` coefficients, not `taps / 2`, or only part of the
  allocation is written and the refinement loop can run forever on dirty heap.
- `state_load` runs on a worker thread while the game is paused: no raylib, no GL in it.
- Never let a ROM path, a generated pack or a scratch file leak into tracked source; run leak checks on a clean
  export and keep scratch under a temp dir.
- The state struct is the snapshot and the suspend payload: adding a pointer, a file handle or a cached texture to it
  breaks rewind and save states silently.
## 14. Accuracy, picture, CRT and hardware limits

Every NES port must also meet these.

- **Oracle**: the port must match Mesen2 exactly on the oracle input logs, checked with
  `./tools/oracle run <so> <rom> <inp>` (`tools/oracle.c`, built by `./nobuild oracle`). Every frame must be equal in:
  RAM, with the stack page `$0100-$01FF` left out by `--ignore-ram 0x100-0x1FF` (C ports do not model the 6502 stack);
  pixels; the `$4000-$4017` register writes; the channel parameters derived from them; and the APU counters. Verify
  with the numbers the oracle prints, never with video, screenshots or raw audio samples.
- **Picture**: the port hands NSO its native 256x240 frame. NSO scales it by whole numbers with no filtering and draws
  Mednafen-style scanlines over it (`src/embed.h`). The port never scales or filters the picture itself.
- **CRT**: every NES port gets the per-game CRT geometry switch in the Suspend Menu automatically
  (`GameHasCrtSwitch`, `src/nso.h`). The port needs nothing for it beyond this contract's normal frame output.
- **Hardware limits**: the port exports the optional `nsomod_no_limits` (`sdk/nsomod.h`; `sdk/nsomod_glue.h` exports it
  and calls the hook `glue_no_limits`). When it is on, the port lifts the 8-sprites-per-line cap with
  `nes_sprites_per_line` from `systems/nes/runtime/nes_limits.h`, removes lag and slowdown frames, and removes sound
  quirks such as the `$4011` DMC pops. Off is the default and is the console exactly; the oracle must pass with the
  option off.
