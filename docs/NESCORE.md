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

## 4. Who uses what (Phase 1)

| Port | nescore files used | Local duplicates |
|---|---|---|
| Mega Man 1, 3, 4 | ppu, video, apu, mmc3, pad, audio, pixels | removed; `core/mm2_ppu.h`, `core/mm2_apu.h`, `core/mm3_video.h`, `core/mm3_mmc3.h` are one-line shims that include the nescore header, so game sources keep their `#include "core/..."` lines |
| Mega Man 2 | not yet (Phase 3) | still the full Hippo Man tree |
| smbr, contra | `nes_limits.h` | own PPU/APU for now |

## 5. Planned

- **Phase 2:** `nescore_ctx` (synchronous context switch for blocking-loop
  ports), `nescore_runner` (frame runner), `nescore_snap` (deterministic
  snapshots for rewind, reset and save states). Move Mega Man 3 and 4 off their
  worker threads.
- **Phase 3:** `nescore_state` (save-state file/CRC helpers) and
  `nescore_nobuild` (build-time ROM baking, flags, `export.map`). Bring Mega Man
  2 onto nescore with a baked ROM, and share what `smbr` and `contra` have in
  common with it.
