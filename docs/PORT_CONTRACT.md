# NSO PC port contract

Everything a PC port (Starship, SM64, MK64, and the next ones) must have to ship in NSO.
Rules agreed with Jefferson, 2026-12-02. The in-process module ABI is `systems/nsomod.h`; the host is
`src/embed.h`; the general integration contract is `EMBED.md`. This file is the PC-port layer on top.

Status column: **exists** = in NSO today (the API/function named); **added** = added with this
document (API v3: display aspect, window-based aspect options, shared raylib, zero-copy texture, frame
time, per-player input and rumble); **must add** = not there yet, NSO (or the port) has to get it before
a port can claim it. Every v3 export is optional (looked up with `dlsym`); v2 modules load unchanged. NSO owns the window, menus, input, audio output,
rewind, save states and placement. The port owns the game and its picture.

## 1. Graphics

raylib is the only graphics engine. No OpenGL/GLX calls, no SDL, no libultraship, no other engine
(GLFW, Vulkan, bgfx...) and no window of its own: the port never calls `InitWindow`/`CloseWindow`.

| Item | API / hook | Status |
|---|---|---|
| Picture reaches NSO as RGB24 | `NsomodApi.frame()` -> `NsomodFrame.rgb24` | exists (for NES/SNES and old ports; a port that renders with SDL+GL in a hidden window and reads back is not allowed any more) |
| Port draws with NSO's raylib, one instance, in NSO's GL context | The module does not link raylib; it includes `raylib.h`/`rlgl.h` and its calls resolve to NSO's copy: the dev `nso` links `libraylib.so`, the release `nso` links raylib whole and exports exactly raylib's API (`RLAPI` of `raylib.h` + `rlgl.h`, `tools/raylib-dynlist.sh`, `-Wl,--dynamic-list`). NSO's context is current during `init()` and `frame()` (outside NSO's `BeginDrawing`); the module never calls `InitWindow`/`CloseWindow` or raw GL, flushes its batch and restores framebuffer, viewport and matrices. Optional `const char *nsomod_raylib_version(void)` returns its `RAYLIB_VERSION`; on a mismatch NSO does not start it | added |
| Zero-copy picture: the port renders into its own texture (e.g. `RenderTexture2D`) in NSO's context; NSO copies it once on the GPU into its RenderTexture (same top-left origin as the screen) and presents that through every view (game, zoom, blur, CRT Effect) with a negative source height, as every RenderTexture must be. No `glReadPixels`, no CPU copy; readback only for a rewind thumbnail (one per second, scaled to 256 wide on the GPU) and the suspend point `.bmp` | `bool nsomod_frame_texture(NsomodTexture *out)`, `NsomodTexture{ unsigned id; int width, height; bool flip_y; }`, read after each `frame()`; `frame()`'s `rgb24` is then unused (falls back to it until a texture exists). `flip_y` true = rows are bottom-up (OpenGL's order, a RenderTexture): NSO draws it with a negative source height. false = top-down (a regular Texture2D): positive source height. Placement still from `NsomodFrame.aspect_x:aspect_y` and `fb_w/fb_h`; the texture size is detail only | added |

## 2. Frame rate untied from game logic

The FPS setting is the real game rate. Logic advances by frame time, not by a fixed step per frame.
No frame interpolation: every `frame()` is a real update and draws what it simulated.

| Item | API / hook | Status |
|---|---|---|
| Game rate NSO paces at | `NsomodApi.fps` (console rate), `nsomod_present_fps()` (the FPS setting) | exists |
| Frame time reaches the port; logic scales with it | `void nsomod_frame_dt(double seconds)` before every `frame()`: the time NSO measured since it last ran frames (at most 0.1 s), spread over the frames it runs that tick (`Embed_FrameDt`). Fast forward runs x4 frames with the same step; a rewound frame is replayed with the step it had (kept per history slot); the frame after a suspend point load gets `1 / NsomodApi.fps` | added |
| Rates above 60 FPS | With `nsomod_frame_texture`, NSO's loop runs at the `nsomod_present_fps()` rate, capped at the display's refresh, and returns to 60 in `Embed_Stop`. A game faster than the loop (e.g. 240 on 60 Hz) runs `ceil(fps / loop) + 1` frames per tick (`Embed_PaceMax`), not 2; console rates (60.1) keep the old cap of 2 | added |
| Display refresh and render limit reach the port | `void nsomod_set_target(int width, int height, int refresh_hz)`, sent with `nsomod_host_size` at start and on resize only (refresh read then, never per frame) | added |
| Interpolation hooks not used by a port | `nsomod_did_logic`, `nsomod_will_logic`, `nsomod_skip_interp` stay for old ports; a new port omits them, so NSO treats every frame as logic and snapshots each one | exists |
| Settings row is a plain "Frame rate" (real values), not "Interpolation FPS" | `src/portset.h` table row per port | must add per port |
| On-screen game FPS (rolling 1 s logic rate; 0 before the game runs), off by default, in a corner on top of the picture | `float nsomod_game_fps(void)`; toggle `gNsoShowFps` in the port settings HUD group (shown only if the running module exports the function) | added |

## 3. Display

NSO alone decides placement and scale; the port reports its frame and never letterboxes or
pillarboxes. Reference: N64 native is 320x240 at 4:3.

- **Window size**: `nsomod_host_size(w, h)` (**exists**) at port start (`Embed_Start`) and when
  `IsWindowResized()` is true (`Embed_SyncHostSize`) only, never polled per frame. Also
  `NSO_WINDOW_WIDTH`/`NSO_WINDOW_HEIGHT`. No hardcoded resolution anywhere; NSO will get dynamic resolution.
- **Frame**: `NsomodFrame{ rgb24, width, height, aspect_x, aspect_y }` (**added**, API v3; `0:0` = width:height;
  NSO still loads v2 modules through `NsomodFrameV2`). `NsomodApi.fb_w/fb_h` = the native, unenhanced size
  (**exists**; N64 ports declare 320x240; older modules declare 640x480, which gives the same picture at 1080p).
- **Scaling** (`Embed_DestRectWindow(sw, sh, fw, fh, nw, nh, aspect_x, aspect_y)`, **added**; the old one
  stretched to height):
  1. No config (native 4:3): largest whole-number multiple of the native size that fits, centred, point
     sampled. 1920x1080 -> 4x = 1280x960 at (320, 60). Below 1x it scales down to fit.
  2. Widescreen (aspect = the window's): the port renders at the window's aspect; NSO fills the window edge to edge,
     no bars (exact fit; a whole-number scale when the frame is smaller and divides it). A 16:9 frame in 1920x1080 -> 1920x1080.
  3. Another aspect narrower than the window (e.g. 16:10): full height, bars at the sides.
  4. Internal resolution and enhancements change detail only. The size comes from aspect and window, never
     from the frame's pixel count, so raising them can't shrink the picture. The port must cap its render size
     at the window **keeping its aspect** (never clamp width and height separately).
- **Aspect options** (**added**, `Portset_SetWindow` in `src/portset.h`): a port offers Off, Custom and the known ratios
  at or below the window's aspect, plus the window's own ratio; computed from the window size, rebuilt on start and resize.
  1920x1080 offers 4:3, 16:9, 5:3 and 16:10, not 21:9; 21:9 only shows in a 21:9 window. A Custom ratio
  can't go past the window's. Starship's HUD aspect list follows the same cap.
- **Port's widescreen switch** (**added**, `PortsetTable.wideCvar`, `Portset_SyncWide`): a port whose engine has an
  on/off widescreen CVar instead of a ratio (MK64: `gNsoWidescreen`, render at the window's aspect) gets it set from the
  aspect setting: on while Advanced resolution is on and its aspect is wider than 4:3 and offered by the window. Written
  after a settings step or reset, after `init()`, and on resize. Until the port renders the exact ratio, a narrower
  wide choice (16:10 in a 16:9 window) draws at the window's aspect.

## 4. Menus

NSO draws all UI. The port draws no menu, overlay, legend, selection indicator or splash.

| Item | API / hook | Status |
|---|---|---|
| Pause menu (End / Guide): Continue, Load / Create Suspend Point, Restart, CRT Effect, Port settings, To Game Selection, Close Game | `Embed_SetMenu`, `EMBED_MENU_*` (`src/embed.h`) | exists |
| Close Game really stops the game and returns to the menu: `shutdown()` leaves no thread, audio or window running | `EMBED_MENU_CLOSE`, `Embed_IsClosing`, `NsomodApi.shutdown` | exists (host side fixed in the tree); port must honour it |
| Port settings page | `nsomod_cvar()` (`NsomodCvar` v1: get/set int and float, `save`, `apply`) + a `PortsetTable` in `src/portset.h`, labels in `src/lang.h` (EN and PT) | exists; a new port **must add** its table and strings |
| Setting that needs a restart | `PortsetItem.restart` | exists |
| Legends and selection follow NSO's rules: one legend bar and one selection indicator, exact Nerd Font glyphs, face-button order Y, X, B, A, the same layout as CRT Effect's sub-screen | NSO draws them from `src/embed.h`/`src/main.c`; the port adds none | exists |

## 5. Input

Through NSO only. The port never reads keyboard, mouse, gamepad or joystick itself.

| Item | API / hook | Status |
|---|---|---|
| Pad per frame: d-pad, A/B/X/Y/L/R/Z, start/select, sticks `lx,ly` (-1..1, y down), C buttons on `rx,ry` | `NsomodInput` into `frame()`; mapping in `src/padmap.h`, `src/n64pad.c` | exists |
| Players 1-4 (local multiplayer): player 1 is the keyboard + remapped pad, players 2-4 gamepads 2-4 (default layout) | `void nsomod_input_pads(const NsomodInput *pads, int count)`, once per tick before its `frame()` calls; `pads[0]` = `frame()`'s argument | added |
| Rumble Pak motor, 0..1, after the last `frame()`; NSO plays it when the system's Rumble setting is on | `nsomod_rumble()` | exists (SM64, Starship) |
| Rumble per player | `float nsomod_rumble_pad(int pad)` (0 = player 1); NSO plays player 1 on its rumble pad and players 2-4 on the other FF_RUMBLE pads in evdev order (`N64Pad_RumblePad`, `N64PAD_MAX_RUMBLE` 4); all stopped in `Embed_Stop` | added; MK64 must wire the patch (ReCollect64's Rumble Pak patch with credit in the source; Koopa Beach sand as the minimum) |

## 6. Fast forward and rewind

Same behaviour and UI as the existing NSO screen (`src/rewind.h` local mode): rewind history of 600 frames,
fast forward x4 (`EMBED_FF_SPEED`), thumbnails, sound dropped while either runs.

| Item | API / hook | Status |
|---|---|---|
| Whole game state in memory, `size` <= 1 MiB or NSO turns rewind off | `nsomod_snapshot()` (`NsomodSnapshot{ size, save, load }`) | exists (SM64, Starship, MK64 through NSO's heap region) |
| Deterministic replay: no wall clock, no host timing in the game; its clock and random seeds are inside the snapshot | port side (MK64 wraps `osGetTime`/`osGetCount`) | exists |
| `load` restores before the next `frame()`; the next frame shows that state | `Embed_Update` | exists |
| A GPU-drawn port (`nsomod_frame_texture`) gives a picture only when a thumbnail is due | `Rewind_LocalPixelsDue()` / `Rewind_LocalPublishCount()` (`src/rewind.h`) | added |

## 7. Save states (suspend points)

| Item | API / hook | Status |
|---|---|---|
| 4 slots, `Suspend point N.sav` + `.bmp` thumbnail (last frame) in the port's state folder, shared with the Save States grid | `state_save(path)` / `state_load(path)`, `GameEntry.stateDir` | exists (SM64, Starship); MK64 must add (`nullptr` today) |
| Atomic write; `state_load` rejects corrupt or incompatible files without touching the live game; one `frame()` after a load shows it | `NsomodApi` | exists |

## 8. Audio, pause, shutdown

| Item | API / hook | Status |
|---|---|---|
| Output: 16-bit interleaved PCM, `channels` 1 or 2, bounded queue, host rate `NsomodConfig.sample_rate` (48000). The port opens no audio device (no raylib/SDL audio) | `audio_pull(out, max)` | exists |
| Sound per game update does not depend on wall clock or how much NSO has played (rewind/FF replay the same) | port side | exists (MK64's audio clock in the NSO heap) |
| Pause: NSO stops calling `frame()` and `audio_pull()`; parked ports use no CPU | `Embed_Park`, `Embed_SetMenu` | exists |
| To Game Selection keeps the session: `keep_loaded = true`, no `shutdown()` on exit, `init()` again on re-entry; Restart runs `shutdown()` then `init()` | `NsomodApi.keep_loaded` | exists |
| Clean shutdown back to NSO: `shutdown()` stops and joins every thread, frees its raylib resources, no static destructor that blocks `exit()` (no `Embed_NeedsFastExit` hack) | `NsomodApi.shutdown` | exists (a port with no leftover threads needs no hack) |

## 9. Config paths and data

| Item | Status |
|---|---|
| `NsomodConfig.data_path` = the port's save folder (`saves/n64/<port>`); config (`<port>.cfg.json`) and saves live there, read and written through `nsomod_cvar` `save` | exists |
| Nothing written to `~`, the working directory or `systems/` (the install folder is read-only) | contract |
| ROMs are read in place and never copied, converted or modified; assets extracted from them (`.o2r` etc.) go in the port or save folder | contract |
| NSO sets `NSO_WINDOW_WIDTH`/`NSO_WINDOW_HEIGHT` (updated on resize) and `AERO_RUMBLE`; anything else the engine needs it sets itself from `data_path` | exists |

## 10. Build and packaging into systems/

| Item | Status |
|---|---|
| One folder per port: `systems/<system>/<id>/` with `Makefile`, `nso-build.sh` and the module source; output `lib<id>mod.so` (plus `lib<id>game.so` if the game is a separate library), only `nsomod_*` symbols visible | exists |
| Installs to `systems/<system>/<id>/` (`make install`); the PC Ports tab downloads from the pinned nso-dev fork tag (`src/portget.h`, `src/portsrc.h`), builds on the user's machine and installs there | exists |
| NSO's own file for the port builds with `-O3 -Wall -Werror`; no network at build time beyond the pinned source | exists |
| Linux x86_64; the module does not link raylib and uses NSO's instance (section 1); optional `nsomod_raylib_version` | added (NSO side); each port must drop its own GL/SDL |

## 11. Licensing

NSO may ship third-party code. Each piece keeps its license and gets credit in the source: a comment at
the top of the file or the borrowed block names the origin, author, license and URL (e.g. ReCollect64 for the
rumble patch; SpaghettiKart, Starship, sm64ex and libultraship for the existing ports). Check that the
license is compatible with how NSO is distributed before adding it, and ship the license text when it requires it.
ROMs and Nintendo assets are never shipped.

## 12. Language
Always use C23 for new code. Never use other languages other than C23.
