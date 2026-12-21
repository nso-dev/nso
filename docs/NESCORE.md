# NESCORE: NSO's shared NES framework

NESCORE (`nescore`) is the common ground for every NES port that runs on NSO
(`docs/PORT_DEF.md`). Ports are existing decomps/recomps adapted to NSO, not
rewritten games: the lifted game logic stays as it is, and everything that
belongs to the NES hardware or to the NSO host lives once in
`systems/nes/runtime/`, with the `nescore_` prefix. A port only carries code
that no other game has.

## 1. Console vs. Cartridge

| Where | What belongs there |
|---|---|
| Framework: `systems/nes/runtime/nescore_*` | Anything that belongs to the NES hardware or the NSO host. If a second NES game can reuse it without knowing which game is running, it belongs in nescore: PPU, video/no-limits, APU, standard mappers, pads, frame runner, snapshots/rewind/reset, pixel copy, shared `nobuild` helpers. |
| Game repo: `systems/nes/repos/<game>` | Anything specific to that cartridge: lifted game logic, game-specific structs and memory maps, custom game quirks, build-time ROM asset baking, and the thin `module/nsomod.c` adapter. |

**ROMs are used only at build time.** The port's `nobuild.c` bakes the ROM (or
the assets taken from it) into the compiled module as a C array
(`build/embedded_rom.c`). A module never opens a ROM at runtime.

## 2. Layers

```
NSO host (src/)                    menus, input maps, rewind, save states, CRT
  sdk/nsomod.h                     the NsomodApi ABI every module exports
  sdk/nsomod_glue.h                cross-system module glue: frame texture, pad copy,
                                   NsomodFrame fill, the nsomod_* exports
  systems/nes/runtime/nescore_*    NES hardware + NES module helpers (this document)
  systems/nes/repos/<game>/        the cartridge: lifted game + module/nsomod.c adapter
```

`sdk/nsomod_glue.h` keeps its name: it is NSO's cross-system module SDK glue,
used by ports of any system. `nescore` is the NES framework.

A port's `module/nsomod.c` includes `nsomod.h`, `raylib.h`, the nescore headers
it needs, defines the `GLUE_*` hooks that `sdk/nsomod_glue.h` calls
(`glue_init`, `glue_step`, `glue_draw`, `glue_audio`, `glue_save`, `glue_load`,
`glue_shutdown`, `glue_snap_save`, `glue_snap_load`, `glue_no_limits`), and
includes `nsomod_glue.h` last. Those hook names are the SDK's contract.

## 3. Files

Every nescore file is found through `-I$NSO_DIR/systems/nes/runtime`, which the
ports' `nobuild.c` already passes.

### `sdk/nsomod.h`
The module ABI (`NsomodApi`, `NsomodInput`, `NsomodFrame`, `NsomodSnapshot`).
Optional exports used by NES ports: `nsomod_input_pads`, `nsomod_snapshot`
(rewind), `nsomod_no_limits`, `nsomod_frame_texture`.

### `sdk/nsomod_glue.h`
Header-only. Owns the players 1-2 pad copy, the frame `Texture2D` in NSO's
raylib, and exports `nsomod_get_api`, `nsomod_raylib_version`,
`nsomod_frame_texture`, `nsomod_input_pads`, `nsomod_no_limits`,
`nsomod_snapshot` (and `nsomod_probe` when `GLUE_PROBE` is defined).

### `systems/nes/runtime/nes_limits.h`
The NES hardware limits that "No Hardware Limitations" lifts: 8 sprites per
line, lag frames, DMC pops. `nes_sprites_per_line(bool no_limits)` returns 8 or
64. Used by `smbr` and `contra`.

### `systems/nes/runtime/nescore_ppu.c/.h`
The NES PPU backing store and one-scroll-per-frame renderer, lifted from Hippo
Man (`mm2_ppu`). Names kept from the lift.
- `MM2PPUState`: 16 KB PPU space, `$2006` latch, address increment, mirroring.
- `mm2_ppu_init`, `mm2_ppu_addr_write`, `mm2_ppu_data_write`, `mm2_ppu_data_read`
- `mm2_ppu_cb_addr_write`, `mm2_ppu_cb_data_write`, `mm2_ppu_cb_data_read`, `mm2_ppu_attach_io`
- `mm2_ppu_sys_rgb(nes_color)`
- `mm2_ppu_render(...)`, `mm2_ppu_render_ex(..., oam_extra, extra_sprites, ...)`
- `MM2_PPU_VRAM_SIZE`, `MM2_PPU_SCREEN_W` (256), `MM2_PPU_SCREEN_H` (240)

It includes the port's `core/mm2_types.h` and `core/mm2_reset_nmi.h`, which the
Hippo Man lifts share.

### `systems/nes/runtime/nescore_video.c/.h`
The scanline renderer for raster splits (MMC3 IRQ, mid-frame PPU writes), from
Hippo Man (`mm3_video`). It owns the "No Hardware Limitations" sprite switch.
- `mm3_video_write`, `mm3_video_frame`, `mm3_video_render`, `mm3_video_render_ex`
- `extern int mm3_video_nolimit`: 0 = hardware (8 sprites per line, full OAM
  drops sprites); 1 = every sprite in range is drawn, plus the game's spill.
  A port's `glue_no_limits(on)` sets it.
- Sprite spill: `Mm3Spill`, `mm3_spill_reset`, `mm3_spill_add`, `mm3_spill_latch`, `MM3_SPILL_MAX`
- Wide view: `mm3_video_wide`, `mm3_video_wide_check`, `Mm3WideBg`

### `systems/nes/runtime/nescore_apu.c/.h`
The NES APU (2 pulse, triangle, noise, DMC, frame sequencer), from Hippo Man
(`mm2_apu`).
- `MM2Apu`; `mm2_apu_init(apu, sample_rate)`, `mm2_apu_reset`,
  `mm2_apu_write(apu, addr, value)`, `mm2_apu_render(apu, out, max, cycles)`,
  `mm2_apu_samples_per_frame`
- `MM2_APU_CPU_HZ`, `MM2_APU_CYCLES_FRAME`

### `systems/nes/runtime/nescore_mmc3.c/.h`
The MMC3 (mapper 4) cartridge model, from Hippo Man (`mm3_mmc3`).
- `Mm3Rom`, `Mm3Mmc3`
- `mm3_mmc3_init`, `mm3_mmc3_init_rom`, `mm3_mmc3_write`, `mm3_mmc3_prg_bank`,
  `mm3_mmc3_read`, `mm3_mmc3_chr_bank`, `mm3_mmc3_chr_view`,
  `mm3_mmc3_nt_mirror`, `mm3_mmc3_clock`
- Checks of an iNES image: `mm3_rom_bind`, `mm3_rom_bind_game`,
  `mm3_rom_which_game`, `mm3_rom_accept`
- Body CRCs: `MM3_BODY_CRC32`, `MM4_BODY_CRC32`, `MM5_BODY_CRC32`,
  `MM6_BODY_CRC32`, and `MM4_BODY_CRC32_ALT` for the Mega Man 4 (U) dump under
  `systems/nes/roms/MegaMan4/`, which the shared check also accepts as Mega Man 4.

### `systems/nes/runtime/nescore_pad.h`
Header-only. `NsomodInput` to NES controller byte. Include after `nsomod.h`.
- `nescore_pad_bits(in)`: A in bit 0 ... Right in bit 7 (the order the NES
  shift register leaves in RAM; Mega Man 1/3/4).
- `nescore_pad_bits_rev(in)`: Right in bit 0 ... A in bit 7 (Contra).

The host applies the global and per-game controller maps before calling the
module, so a port that reads `NsomodInput` through these helpers follows both.

### `systems/nes/runtime/nescore_audio.h`
Header-only. Per-frame APU rendering into a ring. Include after `nescore_apu.h`.
- `NescoreAudio`: ring of `NESCORE_AUDIO_RING_SIZE` (4096) samples, indices, carry.
- `nescore_audio_clear`, `nescore_audio_drain(apu, addrs, vals, n)`,
  `nescore_audio_push`, `nescore_audio_frame(a, apu)` (renders 29780 or 29781
  CPU cycles, alternating, `NESCORE_AUDIO_CYCLES_BASE`), `nescore_audio_pull(a, out, max)`.

### `systems/nes/runtime/nescore_pixels.h`
Header-only. `nescore_rgba_to_rgb24(rgb, rgba, pixels)`: the renderers' RGBA8888
picture to the RGB24 `NsomodFrame`.

### `systems/nes/runtime/nescore_ctx.c/.h`
Raw x86-64 context save/restore for ports whose lifted game is a blocking C
call stack, lifted from Mega Man 1 (`core/mm1l_context.c`). Plain register
records instead of glibc's `jmp_buf`, which is pointer-mangled per process and
so cannot be snapshotted.
- `NescoreContext`: rsp, rbp, rbx, r12-r15, rip (64 bytes, part of snapshots).
- `nescore_setjmp`, `nescore_longjmp`: snapshot-safe replacements for the
  game's own setjmp/longjmp (Mega Man 1's flow jumps).
- `nescore_ctx_switch(from, to, ret)`: saves the current continuation in
  `from`, resumes `to`, which returns `ret`.
- The asm ends with `.section .note.GNU-stack,"",@progbits`, so modules keep a
  non-executable stack. The assembler prints a harmless "ignoring incorrect
  section type" warning for it; the compiler does not fail.

### `systems/nes/runtime/nescore_runner.h`
Header-only synchronous dedicated-stack frame runner, lifted from
`systems/nes/repos/megaman/module/nsomod.c`. The port sets `stack`,
`stack_size` and `entry` of a `NescoreRunner`.
- `nescore_runner_start(r)`: fresh game context, run to the first yield.
- `nescore_runner_resume(r)`: resume a yielded game until its next yield.
- `nescore_runner_yield(r)`: called by the game's frame hook at a completed
  frame boundary; returns when the host resumes it.
- `nescore_runner_park(r, code)`: switch back to the host with `code` != 1
  forever (host stop, or the game returned).
- `nescore_runner_stop(r)`, `nescore_runner_prepare(r)`.
- `NescoreRunner` holds `host_ctx`, `game_ctx`, `running`, `started`, `yielded`.

No worker thread touches the game between host calls, so rewind and suspend
snapshots always see an idle, complete frame boundary.

### `systems/nes/runtime/nescore_snap.c/.h`
Relocatable snapshots for rewind, reset and cross-session save states of ports
that run on `nescore_runner`, lifted from
`systems/nes/repos/megaman/module/nsomod.c`. A snapshot records the module
range it was taken in; on load every pointer or return address inside that
range is moved to the module's current load address.
- `nescore_module_range(anchor, &base, &end)`: load range of the module that
  contains `anchor` (`dl_iterate_phdr`).
- `nescore_reloc_u64`, `nescore_reloc_ptr`, `nescore_reloc_context`,
  `nescore_reloc_words` (every 8-byte word in a saved stack or a machine struct).
- `nescore_stack_used`, `nescore_stack_pack`, `nescore_stack_unpack`,
  `nescore_stack_contains`: the active game-stack bytes, measured from the top.
- `nescore_crc32`, `nescore_write_u32le`, `nescore_read_u32le`.
- Save-state files: `nescore_state_path_allowed` (absolute path whose parent is
  the module's `data_path`), `nescore_state_write` (16-byte header magic,
  version, size, CRC32; written to `target.tmp`, fsynced and renamed),
  `nescore_state_read` (checks size, magic, version and CRC).

A port's snapshot payload holds its machine state, APU, runner flags and
contexts, the old module range and the used stack bytes.

### `systems/nes/runtime/nescore_nobuild.h`

Header-only build helpers for the ports' `nobuild.c` (include it after
`nobuild.h`, with `-I$NSO_DIR`). `NESCORE_CFLAGS` is the common C23 flag set
(`-std=c23 -O3 -Wall -Wextra -Werror -fPIC -fvisibility=hidden` plus feature
macros). `nescore_nb_nso_dir`, `nescore_nb_cc`, `nescore_nb_runtime_include`
and `nescore_nb_raylib_include` resolve the NSO tree and compiler;
`nescore_nb_nescore_changed` and `nescore_nb_host_changed` decide rebuilds;
`NESCORE_NB_EXPORT_MAP` / `NESCORE_NB_VERSION_SCRIPT` handle `export.map`.
`nescore_nb_embed_rom(rom, symbol, skip, limit)` bakes a ROM into
`build/embedded_rom.c` as `const unsigned char <symbol>[]` plus
`<symbol>_len`, so a port never looks for a ROM at runtime.

## 4. Who uses what (Phase 3)

| Port | nescore files used | Local duplicates |
|---|---|---|
| Mega Man 1, 3, 4 | ppu, video, apu, mmc3, pad, audio, pixels, ctx, runner, snap | removed; `core/mm2_ppu.h`, `core/mm2_apu.h`, `core/mm3_video.h`, `core/mm3_mmc3.h` are one-line shims that include the nescore header, so game sources keep their `#include "core/..."` lines. Mega Man 1's `core/mm1l_context.h` is a shim for `nescore_ctx.h` (`Mm1lContext`, `mm1l_setjmp`, ...) and `core/mm1l_context.c` is gone. Mega Man 3 and 4 run synchronously on the runner (no pthread, no `-lpthread`) with full relocatable snapshots instead of struct-only ones |
| Mega Man 2 | runner, snap, pixels, pad, audio, nobuild | Mega Man 2 game logic kept; the multi-game SDL frontend is reduced to a Mega Man 2-only frontend (`src/platform/mm2_frontend.c`) without SDL. `nobuild.c` (C23) replaces the `Makefile` module build and bakes `systems/nes/roms/MegaMan2/Mega Man 2 (U).nes`. Snapshots are raw and uncompressed: the module's `.data` + `.bss`, the runner contexts and the active game-stack bytes, relocated to the current load address. Links only `-lm`, built with `-fno-stack-protector` |
| Mega Man 5, 6 | ppu, video, apu, mmc3, pad, audio, pixels, ctx, runner, snap, nobuild | removed; same one-line `core/...` shims as Mega Man 3 and 4. Both run synchronously on the runner with raw relocatable snapshots and cross-session save states; links only `-lm` |
| smbr | pixels, snap (state files, CRC32, path check), nobuild | pad stays `smb_set_button`; audio lives in the game core |
| contra | pad (`nescore_pad_bits_rev`), snap (state files, CRC32, path check), nobuild | own atomic audio ring and packed framebuffer kept |
| Ninja Gaiden | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: the game is NESRecomp's cycle-accurate recompilation (`systems/nes/repos/victims/NinjaGaiden1Recomp`), whose generated code runs on NESRecomp's cycle machine (CPU, MMC1, PPU, APU) shared in `systems/nes/runtime/nesrecomp`, so nescore's PPU/APU/MMC3 do not apply (MMC1). The generated C (`core/generated`) is vendored, so the build needs no Python. `cyc_run_frame()` steps one whole frame, so no runner or context switch is needed. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` (about 517 KB) in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the game's own no-sprite-flicker redraw. SDL, the launcher, netplay, replay and diagnostics are removed; links only `-lm` |
| Ninja Gaiden 2 | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: the game is NESRecomp's cycle-accurate recompilation (`systems/nes/repos/victims/NG2Recomp`), whose generated code runs on the same NESRecomp cycle machine as Ninja Gaiden (same `nesrecomp` commit `df3b114`; the cycle runtime files are identical apart from Ninja Gaiden's two local edits: no `atexit` measurement report in `hw_machine.c`, an unused parameter named in `emu2413.c`). That machine (CPU, mappers including MMC1 and MMC3, PPU, APU) now lives once in `systems/nes/runtime/nesrecomp`, and both `systems/nes/repos/ninjagaiden/nobuild.c` and `systems/nes/repos/ninjagaiden2/nobuild.c` compile it from there, so each port keeps only its generated C (`core/generated`, vendored, no Python at build time) and `module/nsomod.c`. Ninja Gaiden 2 is MMC3, but its generated code is tied to NESRecomp's cycle scheduler, so nescore's PPU/APU/MMC3 do not apply. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the game's own no-sprite-flicker redraw (`src/ng2_extras.c`: background plus every sprite in OAM, skipped in cinema scenes). SDL, the launcher, netplay, replay and diagnostics are removed; links only `-lm` |
| Ninja Gaiden 3 | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Ninja Gaiden 2. The victim (`systems/nes/repos/victims/Ninja-Gaiden-III-The-Ancient-Ship-of-Doom`) ships only the NESRecomp project shell, so the generated C (`core/generated`) was produced once from `systems/nes/roms/NinjaGaiden3TheAncientShipofDoom/Ninja Gaiden 3 - The Ancient Ship of Doom (U).nes` by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from headless runs of the victim's cycle host (`--miss-log`), since the victim has no seeds. The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/ninjagaiden3/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as Ninja Gaiden 1 and 2 (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Super C | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Ninja Gaiden 3. There is no victim repo, so the generated C (`systems/nes/repos/superc/core/generated`) was produced once from `systems/nes/roms/SuperC/Super C (U).nes` (MMC3) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/superc/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Abadox | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Super C. There is no victim repo, so the generated C (`systems/nes/repos/abadox/core/generated`) was produced once from `systems/nes/roms/Abadox/Abadox (U).nes` (MMC1) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/abadox/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| 1942 | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Abadox. There is no victim repo, so the generated C (`systems/nes/repos/1942/core/generated`) was produced once from `systems/nes/roms/1942/1942 (Japan, USA).nes` (NROM) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/1942/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Galaga | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as 1942. There is no victim repo, so the generated C (`systems/nes/repos/galaga/core/generated`) was produced once from `systems/nes/roms/Galaga/Galaga (U).nes` (NROM) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/galaga/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Magic Carpet | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Galaga. There is no victim repo, so the generated C (`systems/nes/repos/magiccarpet/core/generated`) was produced once from `systems/nes/roms/Magic Carpet 1001 (Unl)/Magic Carpet 1001 (Unl).nes` (CNROM, mapper 3) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/magiccarpet/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Gradius | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Magic Carpet. There is no victim repo, so the generated C (`systems/nes/repos/gradius/core/generated`) was produced once from `systems/nes/roms/Gradius/Gradius (U).nes` (CNROM, mapper 3) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/gradius/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Super Mario Bros. 3 | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Gradius. There is no victim repo, so the generated C (`systems/nes/repos/smb3/core/generated`) was produced once from `systems/nes/roms/Super Mario Bros. 3/Super Mario Bros. 3 (USA) (Rev 1).nes` (MMC3, mapper 4) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/smb3/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Super Mario Bros. 2 | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Super Mario Bros. 3. There is no victim repo, so the generated C (`systems/nes/repos/smb2/core/generated`) was produced once from `systems/nes/roms/Super Mario Bros. 2/Super Mario Bros. 2 (USA) (Rev 1).nes` (MMC3, mapper 4) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/smb2/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Batman: Return of the Joker | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Super Mario Bros. 2. There is no victim repo, so the generated C (`systems/nes/repos/batmanjoker/core/generated`) was produced once from `systems/nes/roms/BatmanReturnoftheJoker/Batman - Return of the Joker (U).nes` (Sunsoft FME-7, mapper 69) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/batmanjoker/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |
| Tiger-Heli | pad (`nescore_pad_bits_rev`), audio (ring push/pull), pixels, snap (state files, CRC32, path check), nobuild | none of nescore's own: same setup as Batman: Return of the Joker. There is no victim repo, so the generated C (`systems/nes/repos/tigerheli/core/generated`) was produced once from `systems/nes/roms/TigerHeli/Tiger-Heli (U).nes` (CNROM, mapper 3) by the NESRecomp recompiler (same `nesrecomp` commit `df3b114`), using a seed file profiled from quick headless runs of NESRecomp's cycle host (`--miss-log`). The generated code runs on the shared NESRecomp cycle machine in `systems/nes/runtime/nesrecomp`, compiled by `systems/nes/repos/tigerheli/nobuild.c`; no Python at build time. Snapshots are the machine's raw, uncompressed state from `cyc_state_save` in a fixed 512 KiB buffer, with no pointers, so save states load across sessions. No Hardware Limitations uses the same no-sprite-flicker redraw as the Ninja Gaiden ports (background plus every sprite in OAM, skipped in cinema scenes). Links only `-lm` |

All twenty-two ports use `nescore_nobuild.h`.

## 5. Planned

- **Phase 2 (done):** `nescore_ctx`, `nescore_runner` and `nescore_snap`
  (including the save-state file/CRC helpers). Mega Man 1, 3 and 4 use them;
  Mega Man 3 and 4 no longer use worker threads.
- **Phase 3 (done):** `nescore_nobuild.h` (build-time ROM baking, flags,
  `export.map`). Mega Man 2 is on nescore with a baked ROM and a C23
  `nobuild.c`; `smbr` and `contra` share nescore's pixel, pad and save-state
  helpers where they fit.
