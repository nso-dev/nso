# NSO NES PC port contract

What an NES PC port must be to ship in NSO. The reference is **smbr**
(`github.com/nso-dev/smbr`, Super Mario Bros.), pinned in NSO at commit
`43e94e855a909dc0445b5442d049b5da1f6f5d67` (`src/portget.h`). Every path, symbol and value below was read from that
commit and from this NSO tree. "Must" is a requirement; "smbr does" describes the reference. This file is the NES
layer on top of `docs/PORT_CONTRACT.md` (general PC-port rules) and `systems/nsomod.h` (the C ABI). Where the two
disagree about a NES port, this file wins.

Audience: an agent porting an NES decompilation to raylib + C23 that must behave the way smbr does.

## 1. Hard constraints

| # | Rule | smbr |
|---|---|---|
| 1 | Language: C23 only (`-std=c23`). No C++, no Python, no CMake, no Makefile, no shell in the port's own repo. | `nobuild.c` + `nobuild.h`, all `.c`/`.h` |
| 2 | Dependencies: libc, libm, POSIX/Linux and raylib. Nothing else (no SDL, GLFW, OpenGL calls, libultraship). | module imports exactly six raylib functions |
| 3 | Build system: `nobuild.c` (`cc -o nobuild nobuild.c && ./nobuild`). | yes |
| 4 | Flags: `-std=c23 -O3 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -D_FORTIFY_SOURCE=2`. Zero warnings. Linux x86_64. No network at build time. | `cflags[]` in `nobuild.c` |
| 5 | No Nintendo bytes in git: no ROM, no extracted CHR/PRG, no data tables, no `.nes/.sav/.state/.chr/.prg` files. Data comes from the user's ROM at build time. | `.gitignore`, `core/smb_const.h` holds addresses only, `tools/leakcheck.c` |
| 6 | Input only from NSO (`NsomodInput`). The module never reads keyboard, mouse or gamepad and never hardcodes a controller. | `module/nsomod.c` |
| 7 | The module never opens a window or audio device, never calls `InitWindow`/`CloseWindow`, never draws a menu, legend, pause screen or letterbox bars. NSO draws all UI. | yes |
| 8 | Writes only under the `data_path` NSO passes (`saves/nes/<id>/`). Never `~`, the working directory or `systems/`. | `path_under()` in `core/state.c` |
| 9 | Standalone player and module share one engine (`core/`); the player is a local test tool only. | `frontend/main.c` |

## 2. Repository layout (copy this)

```
nobuild.c, nobuild.h     build recipe (nobuild.h is the vendored nobuild library)
core/                    engine, no raylib: CPU-flag helpers, ported game logic, PPU, APU, ROM load, SHA-1, suspend
  smb.h smb_const.h        engine API + structs; addresses/zero-page names only (no table bytes)
  smb.c smb_code.c         ROM load/validate, pads, 6502 helpers; the ported game code
  ppu.c apu.c state.c sha1.c
module/nsomod.c          the NSO ABI; the only file with raylib calls besides frontend/
module/export.map        linker version script: global nsomod_*; local *
module/raylib.h          minimal raylib declarations (only the calls the module uses)
include/nsomod.h         copy of the ABI header, used when NSO_DIR is unset
frontend/main.c          standalone player (real raylib window + audio)
tests/ tools/            unit tests, fuzz, leakcheck, romsha (ROM verifier used by nobuild)
LICENSE README.md PLAN.md
```

Name the port `<id>` (lowercase, e.g. `smbr`). Module file: `lib<id>mod.so`. smbr names its core `smb*` after the game;
a new port may prefix its engine with the game's short name, but keep the split core / module / frontend.

## 3. How smbr ports an NES game

smbr is **not** an NES emulator and not a cycle-stepped CPU. It is the game's 6502 code translated to C, run against a
small engine that provides RAM, a PPU register/VRAM model and an APU model.

- **Game logic**: `core/smb_code.c` is the C23 form of the translated disassembly (`smb_code(Smb *e, int mode)`:
  mode 0 = reset vector, mode 1 = one NMI frame; labels are `goto` targets and subroutine returns go through
  `smb_push_ret`/`smb_pop_ret`, a return-index stack of 100 ints). Each 6502 operation is an explicit call with the
  same flag effects (`smb_set`, `smb_add`, `smb_sub`, `smb_and`, `smb_or`, `smb_xor`, `smb_shl`, `smb_shr`, `smb_inc`,
  `smb_dec`, `smb_rol`, `smb_ror`, `smb_compare`, `smb_bit`, `smb_pha`, `smb_pla`) on registers `a x y s` and flags
  `c z n` stored in the engine struct. Memory goes through `smb_read`/`smb_write` (RAM mirror `& 0x7ff`, PPU
  `$2000-$3fff`, `$4014` OAM DMA, pads `$4016/$4017`, APU `$4000-$4017`, PRG at `$8000+`).
  Origin: Mitchell Sternke's SuperMarioBros-C (no upstream license; ported at the owner's request, credited in
  `README.md` and the file headers). A new port credits its source the same way (`docs/PORT_CONTRACT.md` section 11).
- **Data**: tables, tiles and level bytes are never in source. Symbols in `smb_const.h` are the real PRG addresses
  (`VRAM_AddrTable_Low 0x805a`); the game reads them from the PRG copy loaded from the user's ROM (`e->prg`, `e->chr`).
  `nobuild check` fails if `core/smb_code.c` or `core/smb_const.h` contains the text `_data[`.
- **Frame**: `smb_update()` = `smb_code(e, 1)` then `apu_step(e)`; `smb_render()` = `ppu_render()` draws the 256x240
  frame into `e->fb` (`uint32_t`, `0xAARRGGBB`); `smb_rgba()`/`smb_rgb24()` convert it. One call = one game frame.
  No frame interpolation, no wall clock, no `rand()`, no threads in the core: the same inputs give the same frames.
- **Picture**: software PPU (background, scroll, sprites, sprite-0 hit via the alternating `$2002` read) with a fixed
  64-entry RGB palette in `ppu.c`; the module uploads it with `UpdateTexture` to one 256x240 `Texture2D`
  (RGBA8 from `GenImageColor`, `TEXTURE_FILTER_POINT`). It is never scaled, letterboxed or shaded by the port.
- **Audio**: `core/apu.c` models pulse 1/2, triangle, noise, with a 352-tap Kaiser-sinc resampler to 48 kHz.
  Mono signed 16-bit. Each frame queues 798 samples, plus 1 when the remainder accumulator carries (60.0988 Hz at
  48 kHz: `SMB_AUDIO_PERIOD 798`, `SMB_FPS_NUM 600988`, `SMB_FPS_DEN 10000`). `audio_pull` hands those out.
  A port without DMC may omit it; a port that needs DMC or other channels must implement them in `apu.c`.
- **State**: everything that defines the game lives in one pointer-free struct (`SmbState`: registers, flags, 2 KiB
  RAM, return stack, `Ppu`, `Apu`, 2 `Pad`s). The ROM image, framebuffer, audio queue and FIR tables stay outside it
  (`Smb` holds those). Same struct = rewind snapshot = suspend file payload.
- **Mappers / battery**: smbr is mapper 0 (NROM) with no battery RAM, so there is no smbr reference for mappers or
  SRAM. A port that needs them must put the mapper in `core/` and its battery RAM under `data_path` (see section 8).

## 4. ROM provisioning

- NSO never ships or downloads a ROM. The user's dump goes in `roms/NES/` (any file name, up to 3 folder levels).
  NSO finds it by **size, then SHA-1** (`PortGet_FindRom`, `PortGet_RomOk` in `src/portget.h`); in a developer checkout
  it also searches `repos/nes/<id>/` (`PortAsset.sourceDir`). Name and extension do not matter.
- The port validates the same dump again in `core/`: exact size, `NES\x1a` header, mapper/mirroring/size bytes, and
  SHA-1 (`smb_load_bytes`; smbr: 40976 bytes, SHA-1 `ea343f4e445a9050d4b4fbac2c77d0693b1d0922`, mapper 0, vertical
  mirroring, 32 KiB PRG, 8 KiB CHR, no trainer). Anything else is refused with a one-line message on stderr.
  `tools/romsha.c` is the build-time verifier (`build/romsha <rom>`); it is built from `core/sha1.c`.
- **The ROM is baked in at build time, on the user's machine.** `./nobuild module <rom>` generates
  `build/embedded_rom.c` (`const unsigned char smb_embedded_rom[]`, `const unsigned int smb_embedded_rom_len`) and
  links it into `build/lib<id>mod.so`. NSO passes no ROM path at runtime (`NsomodConfig.data_path` is the save dir).
  Consequences, all mandatory: the repo, NSO's release and the pinned source archive contain no ROM bytes;
  a built `lib<id>mod.so` and `./<id>` contain the ROM, so they are never uploaded, committed or shared
  (the README states "no binary releases"); `.gitignore` excludes `*.nes`, `build/`, `*.so`, the player binary and
  `.<id>-rom`.
- `.smbr-rom` (a one-line file, git-ignored) remembers the ROM path given to the first `./nobuild /path/to/game.nes`
  so later `./nobuild` runs need no argument. `./nobuild clean` keeps it. It is local state, never read by NSO.
  `SMBR_ROM=<path>` overrides it and enables the ROM tests.
- No-ROM builds still work: `embed_rom()` writes a one-byte stub and the ROM tests print `skip` and exit 0.
- `tools/leakcheck.c` (run through `./nobuild check`) fails if any 16-byte run of the ROM appears in a file of the
  tree (`.git`, `build`, `third_party` are skipped). Run it on a clean export (`git archive HEAD`), not on a tree that
  holds the ROM or the built `./<id>`: those legitimately match.

## 5. The module ABI (exact)

Header: `systems/nsomod.h` (`NSOMOD_API_VERSION 3`, `NSOMOD_API_VERSION_MIN 2`). smbr's `include/nsomod.h` is the subset
it uses; `nobuild` compiles against `$NSO_DIR/systems/nsomod.h` when `NSO_DIR` is set (that path is placed before the
repo's own `-Iinclude`, so NSO's header wins). The module is a shared object NSO loads with
`dlopen(path, RTLD_NOW | RTLD_LOCAL)` (`Embed_Start`, `src/embed.h`).

### 5.1 Exports

`nm -D --defined-only build/lib<id>mod.so` must list only `nsomod_*` symbols (`module/export.map`:
`global: nsomod_*; local: *;`, with `-fvisibility=hidden` and `__attribute__((visibility("default")))` on each export).
smbr exports exactly these five:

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
Adding any of them is allowed only if `docs/PORT_CONTRACT.md` says what it does; smbr has none.

Undefined symbols: `nm -D --undefined-only` must show only libc/libm and raylib. smbr imports exactly
`GenImageColor`, `LoadTextureFromImage`, `SetTextureFilter`, `UnloadImage`, `UnloadTexture`, `UpdateTexture`.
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

| Callback | Signature | smbr does | Must |
|---|---|---|---|
| `init` | `bool (*)(const NsomodConfig *cfg)` | fail if `cfg->data_path` is NULL/empty; load the embedded ROM once (`smb_load_bytes`) and `smb_reset`; (re)create the 256x240 RGBA texture (`GenImageColor` -> `LoadTextureFromImage` -> `UnloadImage`, point filter); return `tex.id != 0` | Called with NSO's GL context current. `cfg->sample_rate` is 48000 (`EMBED_SAMPLE_RATE`). Must be callable again after `keep_loaded` re-entry without losing the game (smbr: `started` flag, refreshes `data_path`, unloads the old texture first) |
| `frame` | `NsomodFrame (*)(const NsomodInput *p1)` | apply pads (P1 from `p1`, else the last `nsomod_input_pads` copy; P2 from that copy), `smb_update`, `smb_render`, `UpdateTexture`, also fill an RGB24 buffer; return `{rgb24, 256, 240, 4, 3}` | exactly one game frame per call; `p1` may be a zero pad (frame shown after a suspend load or a rewind step) |
| `audio_pull` | `size_t (*)(int16_t *out, size_t max)` | copy up to `max` queued mono samples, return the count | never blocks; returns 0 when empty; samples come only from frames that ran |
| `state_save` / `state_load` | `bool (*)(const char *path)` | `smb_state_save` / `smb_state_load` | section 6 |
| `shutdown` | `void (*)(void)` | `UnloadTexture`, zero `tex.id`, `started = 0`, zero the engine | frees every raylib resource and resets so the next `init` starts a fresh game |

`NsomodFrame` fields for NES: `width 256, height 240, aspect_x 4, aspect_y 3`. `rgb24` must still point at a valid
256x240x3 buffer even though NSO uses the texture (older host paths and the rewind fallback read it).
NSO's inputs map to NES buttons as: `up down left right a b select start` (`x y l r z` and the stick floats are
ignored for NES). NSO fills them from the user's controller mapping (`PADMAP_NES_DEF`, `src/padmap.h`); the port
does no mapping.

### 5.4 Raylib in a module

- The module does not link raylib. Its calls resolve to NSO's copy, in NSO's GL context, which is current during
  `init()` and `frame()` (outside NSO's `BeginDrawing`). The release `nso` links raylib whole and exports exactly the
  `RLAPI` functions of `raylib.h` and `rlgl.h` plus `tools/host-exports.txt` (`tools/raylib-dynlist.sh`); the dev
  `nso` links `-lraylib` dynamically.
- smbr compiles the module against its own **minimal `module/raylib.h`** (declares only `Color`, `Image`, `Texture`,
  `Texture2D`, `TEXTURE_FILTER_POINT` and the six functions above; it is found through `-Imodule`, which beats the
  system header). Every declaration there must match the installed `raylib.h` exactly. The real version string is
  injected at build time: `-DRAYLIB_VERSION="<NSO's>"` from the environment variable `SMBR_RAYLIB_VERSION`
  (`<ID>_RAYLIB_VERSION` for a new port); the header's fallback `"5.5"` is only for hand builds.
- Only raylib texture calls are allowed: no `BeginDrawing`, no render textures left bound, no shaders, no raw GL.
  If a port needs a `RenderTexture2D`, it restores framebuffer, viewport and matrices before returning and sets
  `flip_y = true` (`docs/PORT_CONTRACT.md` section 1).
- `state_load` runs on a worker thread while the game is paused (`Embed_LoadWorker`); it must not call raylib or GL.
  NSO then calls `frame()` once with a zero pad on the main thread.

## 6. Suspend points (save states)

- NSO lists 4 slots per game in `GameEntry.stateDir` (`saves/nes/<id>`): `Suspend point N.sav` plus a `.bmp`
  thumbnail it writes itself (read back from your texture). A port that implements `state_save` and `state_load` gets
  the Load/Create Suspend Point menu; leave both NULL and the menu hides them.
- NSO calls `state_save("<stateDir>/Suspend point N.sav.tmp")` and renames the result to `.sav` itself. The port must
  therefore write **only inside `data_path`** and reject any other path. smbr: `path_under()` resolves both with
  `realpath` and refuses anything outside; it writes `<path>.tmp`, `fflush` + `fsync`, `rename`, and deletes the `.tmp`
  on any failure.
- File format (smbr, all little-endian): 16-byte header = `"SMBR"` magic, `u32` version (`SMB_STATE_VERSION 2`),
  `u32` payload size (`sizeof(SmbState)`), `u32` CRC-32 (poly `0xedb88320`) of the payload; then the raw `SmbState`.
  A new port uses its own 4-byte magic, bumps the version whenever the struct changes, and rejects on: short file,
  wrong magic, wrong version, wrong size, trailing bytes, bad CRC.
- A failed `state_load` must leave the live game untouched (smbr parses into a local `SmbState` and only then
  `smb_state_import`). A successful load clears the audio queue (`e->audio_len = 0`).
- `stateDir` and `data_path` are the same folder for a self-contained module (`StartEmbeddedGame`,
  `GetDataPath(game->stateDir)`), so the check above passes.

## 7. Rewind, fast forward, pause, restart, exit

All UI is NSO's. The port supplies mechanisms only.

- **Rewind**: `nsomod_snapshot()` returns a static `NsomodSnapshot { size, save, load }`. `size` must be `1..1 MiB`
  (`1u << 20`), else NSO disables rewind. smbr: `size = sizeof(SmbState)`, `save` = `smb_state_export(&game, buf)`,
  `load` = `smb_state_import(&game, buf)`. NSO keeps `EMBED_RW_FRAMES` = 600 snapshots, one per game frame for NES,
  calls `save` after every logic frame while recording, and `load` before the next `frame()`, followed by one `frame()`
  with a zero pad. The snapshot must contain every bit of state that affects later frames (no pointers, no
  ROM, no framebuffer, no audio queue) so replays are identical.
- **Fast forward** is NSO calling `frame()` `EMBED_FF_SPEED` = 4 times per paced step; NSO discards the audio it pulls
  while fast-forwarding or rewinding. The port needs nothing, but must not assume wall-clock pacing.
- **Pause / Suspend Menu**: NSO simply stops calling `frame()` and `audio_pull()`. Nothing runs in the module while paused.
- **Restart** (menu "Restart"): with `keep_loaded = true` NSO calls `shutdown()` then `init()` on the same loaded
  object (`Embed_Reload`); `shutdown` must have reset every static (smbr zeroes `game`, `held`, and `started`) so
  `init` loads a fresh game. NSO keeps the last picture on screen during the swap.
- **To Game Selection** keeps the session: `keep_loaded = true`, `shutdown()` is not called, and `init()` is called
  again when the player re-enters (`Embed_Stop`/`Embed_Start`). `shutdown()` is called when NSO unloads the retained
  module (`Embed_DiscardRetainedModule`).
- **Close Game / quit NSO**: `shutdown()` runs; no thread, audio or window may outlive it (smbr has none).
- **SRAM (battery) ports** (smbr has no battery, so this rule has no reference code; it follows
  `docs/PORT_CONTRACT.md` section 9): keep the battery file at `<data_path>/<game>.sav`, written atomically (`.tmp` +
  `rename`), flushed on `shutdown()` and at least every few seconds of play after a change. Battery RAM is part of
  the snapshot and the suspend payload only if the game reads it back immediately; otherwise keep it outside, so
  rewind does not rewrite a user's save.

## 8. Display and sound handoff

- NSO places the picture. smbr reports `fb 256x240` and `aspect 4:3`. `Embed_DestRectWindow` treats the aspect as
  4:3 and fills the window height (1440x1080 in 1920x1080), centred; the port never letterboxes. The CRT Geometry,
  Pixel Perfect and Scanlines options of the system apply to the texture NSO shows: the port must not run its own
  shader or scanline pass.
- The texture is `TEXTURE_FILTER_POINT`; NSO re-filters it for its own passes.
- Audio: mono 16-bit at `cfg->sample_rate` (48000). NSO pulls in 1024-sample chunks (`EMBED_AUDIO_CHUNK`) into a
  raylib `AudioStream` it owns. The port opens no audio device. Per-frame sample counts must not depend on wall
  clock or on how much NSO has pulled.

## 9. Build: `nobuild.c`

Commands smbr's `nobuild` accepts (a new port keeps the same grammar; replace `smbr`):

| Command | Result |
|---|---|
| `cc -o nobuild nobuild.c` | once; `./nobuild` rebuilds itself when `nobuild.c` or `nobuild.h` is newer |
| `./nobuild /path/to/game.nes` | verify the ROM (`build/romsha`), remember it in `.smbr-rom`, build `build/libsmbrmod.so` and `./smbr` |
| `./nobuild` | rebuild both with the remembered ROM |
| `./nobuild module <rom>` | build only `build/libsmbrmod.so` (what NSO's recipe runs; no `.smbr-rom` written) |
| `./nobuild check` | build, then compile and run every test, the export check and the `ldd` check; exit 1 on any failure but keep the binaries |
| `./nobuild clean` | remove `build/` (keeps `.smbr-rom`) |

Environment: `CC` (default `cc`), `NSO_DIR` (an NSO tree; the module is compiled with `-I$NSO_DIR/systems`),
`SMBR_RAYLIB_VERSION`, `SMBR_ROM`, `SMBR_FUZZ` (fuzz iterations, default 2000).

Module link line (`build_module`):
`cc -shared -fPIC -fvisibility=hidden -o build/libsmbrmod.so build/nsomod.o build/embedded_rom.o <core objects> -lm -Wl,--version-script,module/export.map`.
The module object is compiled with the shared flags plus `-Imodule` (and `-DRAYLIB_VERSION=...`).
Standalone player (`build_player`): `cc -o smbr build/main.o build/embedded_rom.o <core objects> -lraylib -lm -ldl -lpthread`.
Both use `-O3`; smbr has no separate `-O0 -g` mode (use `CC="cc -g"` style overrides locally if needed).
Object files rebuild incrementally from timestamps (`smb.h`, `smb_const.h`, `tests/test.h`, the NSO header).

`./nobuild check` runs (binaries in `build/`): `test_sha` (SHA-1 vectors), `test_rom` (header/size/SHA rejection
via `smb_load_bytes`), `test_cpu` (flag/ALU helpers), `test_ppu`, `test_apu`, `test_state` (suspend round trip,
rejects a path outside `data_path`, rejects junk, no leftover `.tmp`), `test_run` (reset plus 650 scripted frames and
known APU register values; needs `SMBR_ROM`), `test_picture` (frame 90 has rendering on, a loaded palette and is not
one flat colour; needs `SMBR_ROM`), `fuzz` (random headers and suspend files must not crash), `leakcheck`; then
`nm -D --defined-only build/libsmbrmod.so` -> every export starts with `nsomod_` and at least 4 exist, then
`ldd build/libsmbrmod.so | grep -E 'raylib|SDL|GL'` must find nothing (smbr runs that one step through `sh -c`; a
new port should keep the check and may do it in C).

## 10. How NSO builds and starts the port

1. The user opens PC Ports and presses A on the game (or picks "PC port" in the info menu). NSO needs the ROM first
   (`PortGet_RomSeen`); without it nothing starts and the status shows "ROM needed".
2. `PortGet_Start` stages NSO's files into `systems/nes/<id>/.nso-compat/` (from `src/portsrc.h`: the recipe
   `systems/nes/<id>/nso-build.sh` and `systems/nsomod.h`, both `#embed`ded into `nso`), then runs the embedded build
   script with: dest, source, source sha256, ROM path, stage, recipe, raylib version (`RAYLIB_VERSION`).
   Source = the local checkout `repos/nes/<id>` if it has a `nobuild.c`, else the pinned GitHub archive
   (`PortAsset.gameUrl`, checked against `gameSha256`).
3. The recipe (`systems/nes/smbr/nso-build.sh`, POSIX sh, owned by NSO) defines `nso_need` (tools; smbr: `cc`),
   optionally `nso_source` (copies the **explicit file list** it needs from a local checkout: `LICENSE core/apu.c
   core/ppu.c core/sha1.c core/smb.c core/smb.h core/smb_code.c core/smb_const.h core/state.c include/nsomod.h
   module/export.map module/nsomod.c module/raylib.h nobuild.c nobuild.h tools/romsha.c`), `outs="libsmbrmod.so"`
   and `nso_build`, which does exactly:
   `cc -std=c23 -Wall -Wextra -Werror -o nobuild nobuild.c` then
   `SMBR_RAYLIB_VERSION="$raylib" NSO_DIR="$tmp/nso" ./nobuild module "$rom"` and copies `build/libsmbrmod.so` to
   `$tmp/out/`. A new port's file list must include every file its `nobuild module` path reads (tests, `frontend/`
   and `tools/leakcheck.c` are not needed for the module).
4. The module lands at `systems/nes/<id>/lib<id>mod.so` (`PortGet_Ready`: file exists). Source and build dirs are
   deleted; failure leaves `build.log` (and `missing.txt` for absent tools, exit 21).
5. Launch: `StartEmbeddedGame` -> `GameEntry` has `embeddedModule = true` and no `embedRomKey`, so
   `data_path = <NSO root>/saves/nes/<id>` (`GetDataPath(stateDir)`, created if missing). Module path =
   `<NSO root>/<dir>/<binary>`. All paths are relative to the NSO root (`NSO_BASE_DIR` or the binary's folder); the
   port knows only the `data_path` string it is given and never builds a path from `$HOME`, `argv[0]` or the cwd.

## 11. Registering a new NES port in NSO

Edit these, mirroring smbr:

| File | Entry |
|---|---|
| `src/systems/nes.h` (`nes_games[]`) | `{ .title, .boxartPath = "assets/images/systems/nes/<name>.png", .dir = "systems/nes/<id>", .binary = "lib<id>mod.so", .orient = SLOT_ORIENT_INHERIT, .stateDir = "saves/nes/<id>", .embeddedModule = true }` |
| `src/portget.h` (`port_assets[]`, `PortAsset`) | `{ "systems/nes/<id>", "<id>", "systems/nes/<id>", "lib<id>mod.so", <pinned archive URL>, <sha256 of that archive>, "lib<id>mod.so", "roms/NES", <rom bytes>, "<rom sha1>", 1, "saves/nes/<id>", "repos/nes/<id>" }`. `build = 1`. Several dumps: SHA-1s comma-separated. NSO tracks at most `PG_MAX` = 8 ports (`src/main.c`) |
| `src/portsrc.h` | `#embed "../systems/nes/<id>/nso-build.sh"`, a `PortSrcFile` list (recipe + `systems/nsomod.h`), a `portsrcs[]` row with `id` |
| `systems/nes/<id>/nso-build.sh` | recipe as in section 10 |
| `src/repos.h` (`nso_repos[]`) | row `{ "nes", "<name>", "https://github.com/nso-dev/<id>.git", "systems/nes/<id>", "lib<id>mod.so", NULL, "cc", "" }` (PC Ports tab) |
| `src/status.h` (`status_dirs[]`) | `{ "systems/nes/<id>", ST_NATIVE }`; an unlisted dir fails `Status_Known` in `status_test` |
| `assets/images/systems/nes/<name>.png` | box art |
| `src/portget_test.c` | assertions like smbr's: `PortGet_ForRepoDir`, `PortGet_ForModule`, URL, sha length, `build == 1`, `sourceDir` |
| `README.md` | the PC-port paragraph and the "ROM needed" list |

The port's repo lives under `github.com/nso-dev/<id>` and is a normal git checkout in `repos/nes/<id>` (`repos/` is
git-ignored in NSO). Pin by commit; bump `gameUrl`, `gameSha256` and `portget_test.c` together.

## 12. Verification checklist for agents

Run in this order; everything scratch goes under `/tmp/grokbot/`, never `~`.

1. Clean export: `git -C repos/nes/<id> archive HEAD | tar -x -C /tmp/grokbot/<id>-verify`; copy the ROM there.
2. `cc -std=c23 -Wall -Wextra -Werror -o nobuild nobuild.c && SMBR_ROM=<rom> NSO_DIR=<nso root> <ID>_RAYLIB_VERSION=<nso's> ./nobuild check`: zero warnings, every test passes. NSO's version is the `RAYLIB_VERSION` in the `raylib.h` NSO builds against.
3. ABI: `nm -D --defined-only build/lib<id>mod.so` shows only `nsomod_*` (section 5.1 list); `nm -D --undefined-only`
   shows only libc, libm and the raylib functions you declared; `ldd` lists no raylib, SDL or GL.
4. Leak: `build/leakcheck` on the clean export without the ROM and built binaries reports nothing; `git ls-files`
   has no `.nes`, `.sav`, `.so`, `.o`.
5. Standalone smoke test: `./<id>` opens, shows the title, plays sound, accepts keys, `R` resets, Esc exits.
6. NSO integration: build NSO (`./nobuild` in the NSO root), start it under Xvfb with a throw-away root:
   `Xvfb :78 -screen 0 1920x1080x24 &`, `DISPLAY=:78 NSO_BASE_DIR=/tmp/grokbot/nso-run ./nso`, with `roms/NES/` holding
   the ROM there (a symlink is fine). Select NES -> the port, press A in PC Ports; the module builds into
   `/tmp/grokbot/nso-run/systems/nes/<id>/lib<id>mod.so`, then launch the game. Check: picture is 4:3 full height and
   sharp, sound plays, P1 and P2 (`nsomod_input_pads`) respond, End/Guide opens the Suspend Menu, create then
   load a suspend point (file `saves/nes/<id>/Suspend point 1.sav` appears and loads, a corrupted copy is refused
   without changing the game), rewind and fast forward work, Restart gives a fresh game, To Game Selection then back
   resumes, Close Game returns to the menu and the process has no extra threads.
   `NSO_SCREENSHOT`, `NSO_AUTOSELECT` and `NSO_AUTOLAUNCH` exist in `src/main.c` for scripted runs.
7. Tests in NSO: `./nobuild test` (includes `portget_test`, `status_test`, `catalog_test`, `repos_test`).
8. Clean: `git status` shows only intended files; nothing under `/home/<user>`; delete `/tmp/grokbot/*` you made.

## 13. Known gaps in the reference (pin `43e94e8`)

Do not copy these into a new port:

- `generate_audio_fir()` in `core/apu.c` at pin `43e94e8` sizes the Kaiser sinc window for `taps` coefficients
  (`half = taps / 2`) although the prototype filter is `taps * phases` long, so only the first `taps` of the
  `taps * phases` allocated doubles are written and the rest is uninitialised heap. Dirty `malloc` memory can make
  the refinement loop run forever (`build/fuzz` hung, and a Restart in NSO re-runs the same code), and even with clean
  memory the coefficients differ from Mednafen's. Fixed locally after the pin: `half = taps * phases / 2` (always even,
  as in Mednafen's `generate_kaiser_sinc_lp()`), which makes the coefficients identical to Mednafen's; the three
  `test_apu` opening-sample expectations recorded from the old output changed from 9552, 9514, 9421 to 9553, 9516, 9423.
  A port built from the pinned archive still has the bug.
- `module/raylib.h` is a hand copy of raylib's structs with no test tying it to the installed `raylib.h`.
- smbr's `PLAN.md` still says the save folder is `saves/nes/smb/`; the real one, in NSO's `GameEntry`, is `saves/nes/smbr/`.
- `mm3` (`systems/nes/mm3`, Megaman3NESRecomp) is an older NES module: C++/CMake/Python build, reads its ROM through
  `nes.mm3_rom`, no zero-copy texture. It is not the standard; smbr is.
