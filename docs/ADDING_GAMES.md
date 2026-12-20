# Adding a game to NSO

Step-by-step guide for bringing an existing NES decomp/recomp into NSO. It
follows the stages in `docs/PORT_DEF.md` and the rules in
`docs/CODING_STANDARD.md` (C23, `-Wall -Wextra -Werror`, smallest clean change,
no duplicated code). The shared NES framework is described in `docs/NESCORE.md`.

We do not reimplement games. The challenge is to separate the game-specific
logic from the general NES routines and reuse nescore for everything in common.

## 1. Where things live

| Path | What |
|---|---|
| `systems/<id>/repos/victims/<game>` | the original upstream repo (the "victim"), untouched after Stage 0 |
| `systems/<id>/roms/<game>/` | the user's ROM, used **only at build time** |
| `systems/<id>/repos/<game>` | our working port (copy of the victim, adapted) |
| `systems/<id>/games/<game>/lib<game>mod.so` | the installed module |
| `systems/<id>/games/<game>/<cover>.png` | the boxart |
| `systems/<id>/games/<game>/saves/` | this game's suspend points |
| `systems/nes/nes.h` | the NES catalog (`nes_games[]`) |
| `systems/nes/runtime/` | nescore, the shared NES framework |
| `sdk/nsomod.h`, `sdk/nsomod_glue.h` | the module ABI and the cross-system module glue |

`<id>` is `nes` for NES games.

## 2. Stages

### Stage 0: build the victim
1. Put the upstream sources in `systems/nes/repos/victims/<game>`.
2. Build them with the ROM from `systems/nes/roms/<game>/` and check the game runs.
3. Fix any compilation issues.
4. Copy all the code from `victims/<game>` to `systems/nes/repos/<game>`.

### Stage 1: clean our copy
1. Work only in `systems/nes/repos/<game>`; leave the victim alone.
2. Remove dependencies and every language other than C23.
3. Replace the `Makefile` with a `nobuild.c` (model it on
   `systems/nes/repos/megaman4/nobuild.c`): C23, `-Wall -Wextra -Werror`,
   `-I$NSO_DIR/systems/nes/runtime`, `-I$NSO_DIR/sdk` for `module/nsomod.c`.
   Use the shared helpers in `systems/nes/runtime/nescore_nobuild.h`
   (`NESCORE_CFLAGS`, NSO dir/compiler lookup, rebuild checks, `export.map`,
   ROM embedding) instead of copying that logic.
4. Bake the ROM at build time: `nescore_nb_embed_rom()` turns the ROM into
   `build/embedded_rom.c` and links it into the module. Nothing loads a ROM at runtime.
5. Delete the port's own copies of code that nescore already has (PPU, video,
   APU, MMC3, pad packing, audio ring, pixel copy) and use the nescore files.
   Keep a one-line shim under the old name if game sources include it.

### Stage 2: wire it to NSO
1. Write the thin adapter `module/nsomod.c`: it drives the lifted core directly
   (no SDL, no window), steps one frame per host call, and implements the
   `glue_*` hooks of `sdk/nsomod_glue.h`. Include `nsomod_glue.h` last.
   If the lifted game is a blocking call stack, run it synchronously on
   `nescore_runner.h` (a dedicated stack, no worker thread/pthread), as
   Mega Man 1 and 3-6 do.
2. Input: convert `NsomodInput` with `nescore_pad_bits()` (or
   `nescore_pad_bits_rev()`), never through the port's own key bindings or
   config files, so the global keyboard and controller mapping works.
3. Picture: render RGBA, convert with `nescore_rgba_to_rgb24()`.
4. Audio: `nescore_audio_*` with the shared APU.
5. Add `module/export.map` exporting only `nsomod_*`.
6. The game must be playable as it was in the victim, and launching it triggers
   the reveal flip animation (host side, no port code needed).

### Stage 3: suspend menu
All suspend menu features must work:
- Reset, Close Game, To Game Selection
- rewind and save states (`nsomod_snapshot`, `state_save`/`state_load`;
  save states must load after a restart). Use `nescore_snap.c` for
  relocatable snapshots and the save-state file helpers; snapshots are raw
  and uncompressed.
- crt geometry, scanlines (host side)
- specific (per-game) controller mapping
- no hardware limitations: `glue_no_limits(on)` must reach the renderer, e.g.
  `mm3_video_nolimit = on` (`nescore_video.h`)

## 3. Build and install

```sh
cd systems/nes/repos/<game>
NSO_DIR=/home/vulto/C/nso ./nobuild "/path/to/rom.nes"   # first build bakes the ROM
NSO_DIR=/home/vulto/C/nso ./nobuild check
/bin/cp -f build/lib<game>mod.so ../../games/<game>/lib<game>mod.so
```

`cp` may be aliased to an interactive copy; use `/bin/cp -f`.

## 4. Make the game appear in NSO

1. **Catalog:** add a `GameEntry` to `nes_games[]` in `systems/nes/nes.h`:
   ```c
   {
       .title = "Mega Man 3",
       .boxartPath = "systems/nes/games/megaman3/mm3.png",
       .dir = "systems/nes/games/megaman3",
       .binary = "libmegaman3mod.so",
       .orient = SLOT_ORIENT_INHERIT,
       .stateDir = "systems/nes/games/megaman3/saves",
       .embeddedModule = true,
   },
   ```
   `boxartPath` gives the cover, `embeddedModule = true` loads the `.so` in
   process (which also gives the NES per-game pad maps and CRT switch), and
   `stateDir` enables save states.
2. **Boxart:** put the cover PNG in `systems/nes/games/<game>/`; a new cover
   gets the reveal flip animation.
3. **Build recipe:** add a `port_assets[]` entry in `src/portget.h` (game dir,
   slug, module name, ROM dir, ROM size and SHA-1, saves dir, source dir).
4. **Ports tab:** add a `RepoEntry` in `src/repos.h`.
5. **Status:** add the game's install dir to `status_dirs[]` in `src/status.h`
   (`ST_NATIVE`), and raise the NES counts in `src/status_test.c`, the NES port
   count in `src/repos_test.c` and the `Dl_Ports` list in `src/downloads_test.c`
   if those tests pin the old numbers.
6. Rebuild NSO: `./nobuild`, `./nobuild check`, `./nobuild release`.

## 5. Checklist

- [ ] Stage 0: victim builds and runs with our ROM.
- [ ] Stage 1: C23 only, `nobuild.c`, ROM baked at build time, no nescore duplicates left in the repo.
- [ ] Stage 2: loads in NSO, reveal flip, playable as the victim, global keyboard and controller mapping.
- [ ] Stage 3: Reset, Close Game, To Game Selection, rewind, save states (also across restarts), CRT geometry, scanlines, per-game controller mapping, No Hardware Limitations.
- [ ] Builds with zero warnings; `nm -D --defined-only lib<game>mod.so` shows only `nsomod_*`.
- [ ] Catalog entry, boxart, `portget.h`, `repos.h` and `status.h` entries added; pinned test counts updated.
