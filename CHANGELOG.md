# Changelog

All notable changes to NSO. Newest first. Versions follow the Git tags.

## [Unreleased] - 2026-12-26

- **Ninja Gaiden 3: debugged and validated against Mesen2, start to gameplay.** The port now runs the
  whole flow (title, Start, stage 1 intro, running/fighting/jumping) with its persistent state, write
  sequences and audio byte-identical to Mesen2; the oracle comparison over 2900+ frames shows only the
  documented benign transients below. No crashes, no hangs, no slowdowns, no accumulating drift.
- **nescore: `./nobuild probe` — the oracle build mode.** Every cycle port can now build the module
  tools/oracle.c runs: the same sources with `-DGLUE_PROBE` (the `nsomod_probe` export) under its own
  object and `.so` names (`build/lib<game>mod_probe.so`), so the shipped module never carries the
  probe's trace path. nescore_cyc.h makes the probe build hardware-exact on purpose (8-sprite-per-line
  limit, stock frame timing): Mesen2 lags a frame when a game's own `$2000` NMI-disable window straddles
  vblank (Ninja Gaiden 3's scene loads do), and with the shipping build's extra scanlines the main loop
  re-enables NMI before the port's later vblank, so the port never lags and every frame after the first
  one diverges from the oracle. The shipped module keeps the No Hardware Limitations profile.
- **tools/oracle: Mesen2 settings now name the controllers.** Mesen's `NesControllerConfig.Type`
  defaults to None: with the old minimal settings.json no control device existed, `emu.setInput`
  silently targeted nothing and the reference side read an open-bus `$4016` forever — every input frame
  diverged. write_settings now sets `Port1`/`Port2` to `NesController`; input runs compare correctly.
- **tools/oracle: CPU execution state is reported and compared as a diagnostic.** nsomod_probe now
  carries A, X, Y, P, PC, SP and the cycle count (sdk/nsomod.h; filled by nescore_cyc_probe.c), and the
  oracle logs the per-frame deltas (`ccpu=`). Mesen records mid-instruction at the frame boundary while
  a port yields at instruction boundaries, so the deltas stay tiny and non-accumulating on identical
  machines (observed: +1..+4 cycles, PC within a few bytes, registers one in-flight update apart at
  most) — they are logged, never pass/fail. They proved the two machines execute identically and
  located the transients below.
- **tools/oracle: audio rate model fixed and boundary pops told apart from note-ons.** The cycle APU
  resamples at the exact float ratio (hw_apu.c `cycles_per_sample = cpu_rate / sample_rate`), not a
  rational approximation: the old model expected ~0.03 more samples per frame and flagged a phantom
  -3-sample drift. Boundary steps steeper than any inside step are now classified by shape: a pop is a
  spike that returns toward the pre-jump level; a note-on lands on a new level and continues (its filter
  recovery decays away from the origin). Both modules now pass: 0 off-rate frames, 0 spikes.
- **tools/oracle: the audio command works on shipped modules** (the probe export is required only by
  `run`), and `--detail`/per-frame logging carry the new fields.
- **Known benign transients (Ninja Gaiden 3, measured over 2900+ frames; zero persistent impact).**
  Three classes, all cycle-model approximations with no gameplay effect — every frame's writes, RAM,
  PPU memory, APU registers and audio match; the deltas are transient and non-accumulating:
  1. ~1 stack/scratch byte in ~36% of frames (e.g. `$01F2` 08/09): the port's MMC3 IRQ counter samples
     PPU A12 once per dot while Mesen notifies at bus-drive points, so the APU/MMC3 IRQ is taken up to
     ~4 cycles (1 instruction) apart; the pushed PC/registers differ until the RTI re-executes them.
  2. 1-2 bytes of PPU memory / a PPU-write or controller-read sequence in ~4 frames per 2000: the same
     IRQ offset lands mid-`$2007`/`$4016` sequence at scene transitions (OAM/CIRAM writes interleave
     with the handler's differently for one frame).
  3. 1-8 pixels in ~26 frames per 2000 (0.04% of the affected frames' pixels): a background tile fetch
     reads one fetch point apart around mid-frame PPU state changes.
  Fixing any of them means replicating Mesen's exact A12/notification points inside the port's renderer
  — cycle-accuracy work NSO does not pursue (docs/SCOPE.md), and it would buy nothing in gameplay.
- **Debug hooks in the cycle probe (environment-gated, off by default):** `NSO_PROBE_RAMLOG=<file>`
  logs every CPU RAM write with its cycle; `NSO_PROBE_TRACE=<file>` enables the machine's full
  per-cycle trace. Both were used to locate the transients above (write-cycle correlation against
  Mesen's own logs).

## [0.2.3] - 2026-12-13

- **Left opens the sidebar.** Left on the leftmost tile of any grid row, or on an empty grid, opens the
  sidebar.
- **Code structure.** main.c is split into module headers and its long functions into per-step helpers,
  raylib's own helpers replace hand-rolled ones, dead code and old files are gone, and docs/CODING_STANDARD.md
  records the rules.
- **NES: Integer Scaling.** Settings > Game Screen has an "Integer Scaling" row under Scanlines (Off,
  Original, 2x, 4x; nso.cfg nes.scale). Off keeps Pixel Perfect as before; Original / 2x / 4x draw that
  whole-number scale centred (clamped to the largest that fits), for NES games and SMBR.
- **NES: Controller in the Suspend Menu, per game.** Settings keeps the NES controller (the system's map);
  the Suspend Menu of NES games and SMBR has the game's own map (nso.cfg nes.game.<title>.map.*)
  on a Switch Online style remap screen: the NES controller centred, leader lines to action rows with the
  game's legends (Super Mario Bros: Jump, Run / Fireball, ...; other games the button names). A remaps one
  button, X unbinds it (Do Not Set Button: stays unbound, never the NES map's), holding ZR drops the game's
  map, B goes back. SMBR plays with it at once; other games on the next launch.
- **CRT Effect, per game.** "CRT Geometry" is now "CRT Effect". Every game that can run it has a "CRT Effect"
  item in the Suspend Menu, whatever the system toggle says, and its screen starts with an On / Off switch
  for that game (inherits the system's until you flip it; Reset goes back). In-process games change at
  once; hooked PC ports apply it on the next launch.
- **Faster start.** The systems menu is drawn about 0.45 s after launch instead of about 3.6 s (dev
  build, software GL). A system's wiki covers, ROM versions, custom order, cover sizes and sort / filters
  are built the first time you open it, not at boot; the five system-card PNGs decode in parallel; each
  font file is read once and the large enter-transition fonts load on the first system you open; the CRT
  shader and the sound effects load right after the first frame. The black fade at launch is half a
  second (was one).
- **Updates and Controllers screens: more room around the row separators.** The gap between rows grew
  from 22 to 48 px (at 1080p), so the horizontal lines no longer crowd the rows or the focus ring.
- **Updates screen: no more '?' in What's New.** The numbered items of the release notes ("#1", "#2")
  showed as "?1" because the menu font had no '#'; it now loads '#', '=', ';', '<', '>', '|'. Release
  names and notes are rewritten so any other character the font lacks becomes plain text ("-" for a
  minus or bullet, "..." for an ellipsis, straight quotes, "->") or is dropped.
- **Updater in plain C.** Checking and installing updates no longer runs sh, curl, tar or sha256sum:
  a worker thread downloads (http:// over its own socket client; https:// through the system libcurl,
  loaded at run time, so NSO neither links nor needs it to build), checks the SHA-256 on the way,
  unpacks gzip + tar itself (streamed, no size cap, unsafe paths refused, permissions kept), checks
  that nso is a real program, swaps them in by rename with rollback, and restarts NSO with
  execv. The Updates screen shows the download live. A failed check is retried after a minute, not in
  a loop.
- **Updates and Controllers screens: smooth but quick.** They open and close in 0.14 s (fade, a slight
  grow and rise, cubic ease-out) without holding input, and a change of view or state fades in.
  "Checking for updates..." stays up at least 0.8 s when a check starts on the screen, so it doesn't
  flicker. Update and Restart is always listed but dimmed and unpressable when there's nothing to
  install (up to date, checking, offline, development build); focus stays on Check Again.
- **Updates screen (the Downloads button).** The dock's download icon now opens an Updates screen in
  the Controllers screen's style: the installed and the latest version, "What's New" (a short list made
  from the release notes: one line per change, markdown removed, "...and N more changes"), the state
  (checking, up to date, offline, available, downloading with a progress bar and MB, checking the
  download, installing, restarting), Update and Restart / Check Again, and the restart notice ("Restart
  required: NSO restarts by itself to finish"). Keyboard and any pad: Up / Down, A, B / Esc. NSO checks
  for a new release on its own at startup, every 6 hours, and when the screen opens (after 10 minutes);
  when one is out the download icon glows softly and "Update Available" (PT "Atualização disponível")
  shows above it without selecting it. Checks and the update now use github.com/nso-dev/nso (the
  release URLs under Vulto/nso no longer matched after the move, so no update was ever found). A dev
  build checks too but only installs into `NSO_UPDATE_DIR` (tests); `NSO_OPEN_UPDATES=bar|1|install`
  opens it for screenshots and the install test. `tests/update_test` covers the release info (name,
  escaped notes, package size, restart) and the summary.

- **Mupen64Plus removed.** NSO no longer builds, ships or launches Mupen64Plus (or its GLideN64
  plugin). N64 games are the PC ports; N64 ROMs in `roms/N64/` are no longer listed as emulated games
  and are still used by the ports that need them. The N64 system, its art and the N64 controller
  mapping stay.

- **Home / guide from the raw joystick.** The pad's Home button (the guide button, `guide` in Map
  Controller) only reached NSO through raylib's guide button, which depends on the mapping raylib was
  given and on the pad raylib reads. NSO now also reads the taught `guide` element (else the kernel's
  BTN_MODE) from the raw js device, as it does for Star, on any connected pad, and opens the Suspend
  Menu with it in an in-process game and in a game launched through NSO.

- **N64 pads: C buttons on a stick, ZR in Map Controller, one press per prompt.** A pad that reports
  the C buttons as the two halves of an axis now gets the other half of each pair when only one was
  taught (C-Up `+a3` gives C-Down `-a3`), so all four work and NSO rebuilds the right stick from
  them. Map Controller for an N64 pad now also asks for ZR, Home (the guide slot) and Stick Click
  (all skippable; Stick Click is recorded only). A press needs a clear push away from the axis's
  rest, and after one is taken the pad is ignored until every button and axis is back at rest, so
  the release of a stick (to centre, or a trigger to its minimum) and the second half of a
  button+axis press no longer fill the next prompt. A pad opened before its first report (every axis
  at its minimum) takes a stick's first centred report as its rest, so its negative directions are
  captured instead of lost.
- **Any pad drives the menus at once.** When another connected pad took the menus, its first press
  or stick push was swallowed (the 0.3 s connect settle and the stick re-arm ran on every menu-pad
  change), so with two pads the second often seemed dead. Now a pad that takes the menus with its own
  input moves them on that same input; the settle stays for a pad that just appeared.
- **Bluetooth pad whose HID driver setup failed is left connected and reported.** When a connected
  pad's HID device exists with no driver bound (the kernel driver's setup timed out talking to the
  pad), NSO no longer disconnects / reconnects it (the pad has already stopped answering, so that
  only dropped it); after 8 s the Controllers screen says to turn it off and on, or remove and pair
  it again. A pad with no HID device at all is still reconnected once.
- **Fix: Bluetooth pads disconnected right after connecting.** The "connected but no input node"
  check read only 12 characters of each input device's uniq (a Bluetooth address is 17), so it never
  found any pad's input node and disconnected / reconnected every connected pad 6 seconds after it
  connected. It now reads the whole address, waits 15 seconds, reconnects at most once per connection,
  never touches a pad that has an input node, and starts its wait again at each connection.
  `tests/bluez_test` covers the address match.
- **One controller list, from raylib.** The js-based pad presence (24c55c0) is gone: raylib (GLFW)
  already drops a pad on unplug and on an abrupt close, so the bottom bar, Controllers screen, tips,
  menus and game input all use raylib's slots again. A real controller is a raylib slot matched to a
  kernel joystick device (jsN), so a touchpad, mouse or other abs-axis input never takes a player or
  drives menus. NSO now expects raylib built with `MAX_GAMEPADS=16` (GLFW's 16 joysticks; `CTL_PADS`
  16) and warns on stderr when raylib has fewer slots. Players are given among controllers only
  (saved order, else slot order); an in-process game (N64, ports) refreshes its player pads every
  frame, so a pad that comes or goes mid-game takes or frees its player. A system map made on another
  pad model now hands the live pad its own default positions (the map's keys kept) instead of the
  other model's joystick id, so any controller works without Map Controller.
- **Search for Controllers: saved devices.** Y Remove now works on every row BlueZ has, paired or not
  (RemoveDevice on the device's own adapter, same confirmation). Devices BlueZ only has saved (no RSSI,
  not connected) are labelled "Saved" (PT "Salvo") and listed after the ones in range. A on a paired or
  bonded device goes straight to Connect. A failed Pair / Connect / Remove shows BlueZ's reason in the
  message and logs it to stderr. New `tests/bluez_test` runs the worker against a fake BlueZ on a
  private bus socket (`bluez_test --serve <socket>` serves a demo list for the GUI).
- **Disconnected tip.** When any controller disconnects, a tip "<pad> disconnected (Player N)" with
  its mini picture shows in the bottom legend bar, in the same style and queue as the connected tip,
  4 seconds each. It comes from the same per-frame diff of the live pad list (EN / PT).
- **Faster `./nobuild check` and dev builds.** Each test program (and `sharedrl_test` /
  `sharedrl_testmod.so`) is now built incrementally like the NSO objects, with its own depfile and
  flags signature under `build/tests/`. A test runs only when it was just rebuilt or did not pass
  last time (`build/tests/<test>.passed`); when nothing needs to run, `check` prints
  "all checks up to date". `-O3` is now only used by `release`; `build`, `check`, `test` and the
  test programs use `-O0 -g`. The `mupen64plus` step skips its `make` / `cmake` calls when every
  output in `mupen_bins` is newer than the sources of its project and of mupen64plus-core.

- **Connected tip for every controller.** The legend-bar tip "<pad> connected (Player N)" now shows
  for any newly connected pad, not only an N64-typed one, with that pad's own mini picture. It uses
  the same live pad list as the bottom bar; pads already connected at startup show nothing. Pads
  that connect together are shown one after another, a few seconds each.
- **Player bar on every screen.** The bottom-left bar of the home / system menu showed only the
  N64 pad, so when that pad left it went empty even with other pads connected. It now shows one
  mini pad with its player lights per connected pad, in player order, the same list as the
  Controllers screen's bar (one shared drawing), and follows connects and disconnects at once.
- **Controller-connected tip.** The panel that dropped from the top when an N64 pad connected is
  replaced by a tip in the bottom legend bar's style (same font, size and ink): a small picture of
  the pad and "<pad> connected (Player N)", in the middle of the legend bar for a few seconds
  (EN / PT).
- **Controllers: pad pictures at one scale.** The pad pictures come from one sheet at one scale,
  but each was fitted into its box on its own, so the wide, flat SNES pad grew until it filled the
  box and looked bigger than the N64 one. All pad pictures now share one scale, the one that fits
  the largest picture of the set, everywhere they are drawn (tiles, bottom bar, Change Grip/Order).
- **Controllers: bottom-left bar shows every connected pad.** One mini pad with its player lights
  per connected pad, left to right in player order; it follows Change Grip/Order as slots are
  taken and updates when a pad connects or disconnects. No fixed number of slots.
- **Controllers: remove a pad, built-in Bluetooth.** Search for Controllers now talks to BlueZ
  over the system D-Bus from C (a small client: auth, marshalling, discovery, Pair / Trust /
  Connect, a NoInputNoOutput agent, on a worker thread so the UI never waits);
  `tools/bt_scan.sh` and `tools/bt_pair.sh` (bluetoothctl) are gone. Y on a paired or connected
  pad asks "Remove …?" (Remove / Cancel, Cancel first) and then disconnects and removes it; the
  "Y Remove" hint shows only then (EN / PT).
- **Controllers: battery gauge.** A light-grey battery outline with a nub, filled to the level,
  under each pad tile: BlueZ Battery1, else the pad's sysfs power_supply (capacity, else
  capacity_level). Nothing is drawn when the level is unknown.
- **Controllers: layout.** Section titles (Console, Controllers) centred over their tiles, a thin
  line between the sections, slightly smaller pad icons, thin separators under the option rows
  and a thin divider between the tiles and the options. The screen is drawn supersampled (2x)
  so its edges are smooth even without MSAA (Xvfb), and the home cross-fade's offscreen menu is
  supersampled too.
- **Status panel: tabs with Left / Right.** Left / Right (keyboard arrows, pad d-pad or stick on
  the nav pad) go to the previous / next tab shown (hidden tabs skipped), stopping at the ends
  like the system row. Y no longer changes tabs, and the "Y Change tabs" item is gone from the
  panel's legend (EN / PT). The box-art picker and Select games keep their own Left / Right.
- **Hold rings centred on their button.** The progress ring drawn while a hint button is held
  (Y sort hold, the controller screen's A / B / ZR) is centred on the ink of the glyph actually
  drawn (letter-circle or nerd glyph) and sized from it, in the mixed and plain hint paths and
  for keyboard, pad and N64 hint styles.

- **Controllers screen.** A controller icon between Downloads and Power opens it: the
  keyboard and only the connected pads (player LEDs, battery when reported), Change
  Grip/Order (saved per pad, used by the game ports 1-4 and the
  embedded games), Search for Controllers (pair / trust / connect) and
  Button Mapping (Controller, Map Controller).
  A pad's type is detected from the name it reports, matched as whole words against
  NSO's own system names (SNES is not NES); undetected pads show the dock's controller
  glyph. The player squares sit above the icon. Lists in the screen stop at their ends
  and scroll to keep the selection visible. Nothing about pad models is built in any more (ids, GUIDs, names, MACs,
  N64 layouts): each pad gets a mapping made from its sysfs buttons and axes plus the
  taught buttons, so any pad drives the menus (raw `/dev/input/js*` when raylib can't
  read it). Tiles and the main pad indicator (bottom left) show the type's icon.
  `config/nso.cfg` is no longer cut at 4 KB when a setting is saved.
- **Search for Controllers lists only gamepads.** Bluetooth devices that BlueZ does not
  report as a gamepad or joystick (its Icon `input-gaming`, a Peripheral Class of Device with
  the joystick / gamepad minor, or the joystick / gamepad GAP Appearance) are left out.
- **One NSO at a time.** A second NSO sees the lock file in `$XDG_RUNTIME_DIR` and exits.
  `./nobuild test` closes a running NSO first (SIGTERM, so it ends through its own cleanup and
  closes a running game; SIGKILL after 5 s). SIGTERM, SIGHUP and SIGINT end NSO the same way.

- **Rewind: browse by seconds with ZL / ZR, apply with A.** A tap of ZL / ZR (Backspace / Insert)
  pauses the game and opens the rewind screen, which stays open. Each tap of ZL moves the chosen
  point exactly one second back from where it is (clamped to the oldest frame the history
  allows: three taps from frame 1147 give 1087, 1027, 967) and each tap of ZR one second
  forward, up to 3 seconds ahead of the game's current frame; the game does not seek while you
  browse. The strip shows 3 slots on each side of the chosen point, one second apart, each the
  thumbnail nearest to its second; slots ahead of the game, where there is no picture yet, are
  dim placeholders. A (keyboard B) applies the chosen frame (rewind, or fast-forward to it),
  closes the screen and resumes the game; the pad's B closes it without applying. Holding a
  trigger does not repeat. N64 ports keep one snapshot a second, so A lands on the nearest one.

## [0.2.2] - 2026-12-05

- **Super Mario Bros (SMBR) builds from the user's ROM.** The NES PC Ports
  entry compiles the ROM-baked module locally and installs it at
  systems/nes/smbr/libsmbrmod.so. make release creates a separate,
  SHA-256-pinned source-only asset for the vVERSION release; the ROM and
  prebuilt ROM-containing module are not shipped.

- **Suspend Menu: Close Game.** A Close Game item sits under To Game
  Selection in the in-game Suspend Menu (emulated systems and PC
  ports). It quits the running game back to NSO, using the same close
  path as closing a parked game, so SRAM and battery saves still flush.
  To Game Selection still leaves the game suspended in the background.
  Close Game now clears the host's game watch after the child is reaped
  (a missed pid match used to leave a black screen with the grid never
  shown) and still tears down in-process ports through Embed_Unload.

- **PC Ports: the game picture can fill the NSO window.** Super Mario 64, Star Fox 64 and Mario Kart 64 still default to the port's native N64 picture (4:3, centered). The hidden port window is no longer fixed at 640x480: it follows the NSO window (the size is read when a port starts or the window is resized). Widescreen and other larger enhancements can expand up to that limit with no extra black bars, and internal resolution is capped at the window. Rebuild Star Fox 64 and Mario Kart 64 from the PC Ports tab. Super Mario 64 only needs its module rebuilt.
- **PC Ports build sources from nso-dev forks.** Getting Super Mario 64,
  Star Fox 64 and Mario Kart 64 ready now downloads the pinned source
  from the nso-dev forks (sm64ex tag nso-20261201, Starship tag
  nso-20261201, SpaghettiKart tag
  nso-20261201b; Torch stays at
  HarbourMasters). The NSO hooks those tags already include are no
  longer applied from in-tree patches.

- **Mario Kart 64: SpaghettiKart as an in-process port.** Like Star Fox
  64: put your Mario Kart 64 (USA) ROM in `roms/N64/`, then A on
  SpaghettiKart in the N64 PC Ports tab builds SpaghettiKart's pinned
  nso-dev source on your machine with NSO's module
  (`embed/spaghettikart`), keeping only `libspaghettikartmod.so`,
  `libmk64game.so`, `mk64.o2r` and `spaghetti.o2r` in
  `ports/N64/spaghettikart/`. The Mario Kart 64 card now runs that port
  inside NSO (CRT Geometry, the Suspend Menu, Statistics counts it). A
  SpaghettiKart settings entry below CRT Geometry opens Graphics (FPS:
  Original 30, then 60, 120, 144, 165, 240, 360), Gameplay, Fixes, HUD,
  Cheats and Developer extras. Saves and settings are in
  `saves/n64/spaghettikart/`; on the first start a copy of
  `saves/n64/mk64/` goes there (the old folder stays). Rewind and fast
  forward work as in Star Fox 64 (the same controls and legends; fast
  forward is 4x at every FPS setting): the game's C++ objects (world,
  karts, actors, tracks) live in a heap region NSO keeps with the game's
  memory (`embed/spaghettikart/nsoheap.cpp`), and a rewind the game cannot
  take back safely is refused rather than applied. No suspend points for
  this game yet: its race points into the port's loaded resources (sound
  banks, samples, models), which sit elsewhere in every run; the Suspend
  Menu hides Load and Save for any in-process game without suspend points.

- **Star Fox 64: fast forward at 4x with interpolation on.** At 60 fps
  and above, fast forward drew every game update two or more times and
  showed the extra pictures as frames, so it ran at about 2x. During fast
  forward and rewind the module now draws each update once ("Original" for
  that frame only, the setting is not changed), so fast forward is 4x at
  every FPS setting. The pictures per second NSO shows now follow what
  Starship really draws (its setting, capped at the display's refresh rate
  while its vsync setting is on), so a setting above the refresh rate no
  longer speeds the game up. Rebuild Star Fox 64 from the PC Ports tab.

- **Star Fox 64: Starship settings.** The suspend menu gains a Starship
  settings entry directly below CRT Geometry, only while that port is
  running. It opens a page with the same layout as CRT Geometry (list,
  cursor, hold A to reset, the same Back/Reset legend). Graphics (including
  an FPS choice: Original, which stays 20 internally, then 30, 60, 120,
  144, 165, 240 and 360), Gameplay, Fixes, Restoration, HUD, Cheats and
  Developer extras are there; Texture Filter and Disable Gamma Boost say
  they need a restart. Values are Starship's CVars in
  `ports/N64/starship/starship.cfg.json`. Fast forward at a non-Original
  FPS no longer starts interpolation recording mid-frame (the earlier
  crash). NSO shows interpolated pictures when you pick 60 or above, and
  keeps rewind history on game frames. Rebuild Star Fox 64 from the PC
  Ports tab.

- **Star Fox 64: fast-forward crash, rewind cost.** With frame
  interpolation off ("Original"), Starship turned its interpolation
  recording on in the middle of a frame (the starfield), and the next
  closed child emptied its matrix stack: a crash in
  `FrameInterpolation_RecordMatrixPop`, sooner with fast forward (more
  frames). NSO's Starship patch keeps recording off then. Rewind recording
  now asks the kernel which pages of the game's .bss were written
  (userfaultfd write-protect + PAGEMAP_SCAN, Linux 6.7+) instead of
  comparing all ~10 MB each frame: 2.7 ms → 0.45 ms per game frame here.
  Rebuild Star Fox 64 from the PC Ports tab.

- **Statistics: PC Ports.** The Statistics tab counts installed PC ports
  as their own category, PC Ports (cyan); one not installed yet counts as
  Not available. Systems without emulation (N64) no longer list Emulated,
  so N64 shows PC Ports and Not available; NES lists Super Mario Bros
  under PC Ports next to Emulated.

- **Ports by system.** PC ports live in `ports/<System>/<port>/`, with the
  same system folder names as `roms/` (`ports/NES/smb`, `ports/N64/sm64`,
  `ports/N64/starship`). At startup NSO moves an install from the old
  `ports/<port>/` to its new folder (nothing is built or downloaded
  again). Dev trees: the embed/ `make install` targets use the new
  folders. NSO's runtime writes nothing under `embed/` (the SMB port's
  work folder is `ports/NES/smb/run`); an empty `embed/smb/build` in a
  user folder was left by an older build, from before SMB moved to
  `ports/`.

- **Star Fox 64 lag.** The module drew every game frame twice (Starship's
  60 fps frame interpolation, each with a GPU readback) while NSO shows
  the game's 30 fps; it now asks Starship for one picture per frame
  ("Original"). Its rewind history no longer resets the kernel's
  soft-dirty bits every frame (/proc/self/clear_refs walked and
  write-protected the whole process, GPU driver included); it compares
  the game's ~10 MB state with its copy instead. Measured headless (same
  machine, software GL): 20 ms to 8.4 ms per game frame. Rebuild Star
  Fox 64 from the PC Ports tab to get it.

- **Star Fox 64 in the release build, built on the user's machine
  (Starship).** The N64 PC Ports tab has a Starship row; A checks the build
  tools first (missing ones are named on the state line), then downloads
  Starship's official source at 3322643 plus its libraries and
  Torch (cd92cc0) at the commits it pins (sha256 checked), applies NSO's
  patches (embed/starship/patches: the NSO_BUILD switch, sf64.o2r looked
  up beside the module too and never a ROM dialog, the port's frame /
  audio / pad hooks), builds embed/starship against them, makes `sf64.o2r`
  from the user's US 1.0 or 1.1 ROM found in `roms/N64/` (SHA-1, read only)
  with Starship's ExtractAssets and `starship.o2r` with GeneratePortO2R,
  keeps those and the two libraries in `ports/starship/` and deletes the
  rest; a failed build keeps `ports/starship/build.log`. The build ports
  are now built by each port's own nobuild.c; the
  module sources and recipes are built into `nso` (src/portsrc.h, which
  replaces src/sm64src.h). A port's ROM may be any of several dumps
  (PortAsset.romSha1 takes a comma list). Star Fox 64 also gets rewind /
  fast forward (the module keeps the history like SM64's, nsomod_snapshot).
  Dev trees: `make -C embed/starship install` puts the libraries in
  `ports/starship/` (the card now runs from there); `n64.starship_dir`
  still picks the save folder, whose `sf64.o2r` / `starship.o2r` win.

- **N64 release fixes.** The status menu (S) has the Emulated tab again (box
  art scraping, as on the other systems) next to PC Ports. A port that gets
  ready lists its system's grid again, so its card appears without a
  restart. SM64 rewind: a tap stepped back or forward only after up to 2 s
  (a step that finished within one NSO frame was never seen as started, so
  it waited for the 2 s "stuck" limit) and every rewound frame restored the
  game's memory and drew a frame of its own; now a step ends as soon as its
  frame is reached, a rewind tick restores once and draws once (embed.h),
  and in-process games get one thumbnail per second of the game (SM64: 30
  frames). N64 legend: Details / Move are
  nf-md-arrow_up/down_drop_circle at the size of 🅐/🅑, and the Move
  charge ring is centred on the glyph drawn.

- **N64 in the release build, with Super Mario 64 built on the user's
  machine.** N64 is no longer hidden (GameCube still is); its status menu
  shows only the PC Ports tab. A on sm64ex checks the build tools first
  (missing ones are named on the state line), then downloads sm64ex's
  official source at d7ca2c0 (sha256 checked), builds it with NSO's own
  module sources, which are built into `nso` (src/sm64src.h, C23 `#embed`
  of embed/sm64 and embed/nsomod.h), against the user's ROM from
  `roms/N64/` (SHA-1, read only), keeps only `ports/sm64/libsm64mod.so` and
  `libsm64game.so` and deletes the source and the build; a failed build
  keeps `ports/sm64/build.log`. No release asset: NSO ships none of sm64ex.
  Dev trees: `make -C embed/sm64 install` puts the two libraries in
  `ports/sm64/` (the SM64 card now runs from there); `n64.sm64_dir` still
  picks the save folder when set.

- **Rewind and fast forward in Super Mario 64 (N64, sm64ex in NSO's
  window).** The same screen, captions and controls as the emulated games: a
  tap of ZL / ZR or Backspace / Insert opens it, hold to rewind / fast-forward,
  a tap steps one thumbnail, B closes it. The module keeps the history itself
  (embed/sm64/sm64mod.c): NSO's ring holds a 16-byte ticket per frame, the
  module a copy of the newest state and, per frame, only the bytes that frame
  changed (pages found through the kernel's soft-dirty bits). The rewind
  screen now takes an in-process game's own frame size (640x480 here) instead
  of the NES's 256x240.
- **N64 rewind controls for the 8BitDo N64 mod kit (S mode).** Z (it
  arrives as ZL) is only the game's: a Z tap no longer opens the rewind
  screen, Z+ZR is no Suspend Menu (the Home button opens it), and ZR no
  longer doubles as Z. A tap of ZR opens the rewind screen; inside it Star
  (read from the raw joystick, button 5 = Capture) rewinds, ZR
  fast-forwards, B closes. The N64 captions show Star (nf-fa-star) / ZR / B.
  Other systems are unchanged.
- **Super Mario Bros as a PC port (NES, SMB Vanilla).** The PC Ports tab's A
  gets it ready: in the background NSO downloads the official SMB Vanilla
  0.1.0 Linux release from its own project (Codeberg; sha256 checked, unpacked
  unchanged) and NSO's compatibility module `libnsosmb.so`
  (`nso-compat-smb-linux-x86_64.tar.gz`, an asset of the NSO release,
  `make port-assets`), into `ports/smb/`. NSO ships none of the port's code:
  the module (embed/smb/smbcompat.c, NSO's own) runs the official binary with
  itself preloaded over the binary's SDL3 calls and hands frames, sound, input
  and the game's state to NSO one frame at a time. The release needs SDL3 on
  the system. The info menu's Version row
  reads **Play as: PC port / Emulated** for SMB and switches between them
  (saved in `config/versions-nes.txt`; choosing PC port also gets it ready).
  The user's ROM is found in `roms/NES/` by SHA-1, read only. The port runs in
  NSO's window with the emulated games' Suspend Menu, suspend points, CRT
  Geometry, captions and the rewind / fast-forward screen: the same screen,
  animations and legends, fed from NSO's own 600-frame snapshot history
  (rewind.h local mode; the module exports `nsomod_snapshot`). Ports tab
  legend shows A only while a port can be got ready. SMB1 only. The former
  in-process module built from SMB Vanilla's source (embed/smb/smbmod.*) is
  gone.
- The status menu's **PC Ports** tab lists every PC port NSO can build for the
  system (all of its decompilation repos), with the Emulated tab's layout: the
  list on the right (box art + title), the focused port's state, box art and
  title on the left; up/down browse it, Y changes tabs, B goes back (list only:
  no download yet). Hidden on systems with no ports (Mega Drive). The Decomps
  tab is turned off (its ports are under PC Ports); tabs are now PC Ports,
  Emulated, Statistics.
- Rewind and fast forward (NES and SNES) share one screen, as on
  Switch Online: a tap of ZL or ZR (Backspace or Insert on the keyboard) opens
  it with the game paused; inside, hold ZL / Backspace to rewind and ZR /
  Insert to fast forward (releasing pauses again), tap them to step one
  thumbnail back or forward (the strip slides one slot in 0.25 s, eased like the
  system row), and B (pad or keyboard) closes it and resumes the game. Holding
  them during play does nothing. The strip shows the current frame and the 3
  thumbnails before it on its left, the farther ones faded; they slide right
  while rewinding and left while fast-forwarding. The live picture is copied
  only when the game is not writing it (no torn frames). A ZL + ZR tap still opens the
  Suspend Menu (Home on the keyboard). Captions: "ZL+ZR Suspend Menu  ZL
  Rewind  ZR Fast forward" in play, "Hold ZL Rewind  Hold ZR Fast forward
  B Back" inside. The rewind history no
  longer skips the frame shown last when the game goes forward after a rewind.
  Run-ahead previews of the next frames are kept in the code but off
  (NSO_RUNAHEAD).
- "Show controls in game" is on by default (a saved choice is kept).

### ROM catalog and grid updates


"Download all box arts" scrapes only titles that have a ROM in `roms/`
(ports and recomps such as Dr. Mario, Faxanadu, Fire 'n Ice, Madoola no
Tsubasa, Metroid, and The Legend of Zelda are included only when a matching
ROM is present). Name matching prefers a retail dump over a beta, and treats
combined tags like "(Japan, USA)" as USA. The NES catalog includes the
complete name list from the Nintendo Wiki (merged with the existing
entries, no duplicates); Statistics lists those titles with no ROM under
Not available. Hide unplayable is on by default for a fresh config
(an existing saved off is kept). Choosing a filter in the hold-Y menu keeps the menu open and updates the list; B still closes it. Games on the grid come from ROM folders on disk (and catalog native/recomp ports), not from the built-in name list: versions are only the files inside a game folder, labels are taken from the file tags (for example `Abadox (USA)`), and a saved choice is the exact file name. If that file is missing, NSO falls back to USA, then World, Europe, Japan, with hacks last, without editing the config. The name list is still used for display names, cover lookup, and Statistics “Not available”. Opening the status / scraper menu no longer freezes on a large catalog (the “Not available” match no longer re-scans the whole list for every title). The grid’s selected-cover grow/shrink is 2× faster. The selected cover has a very subtle soft shadow around it that follows the grow animation. The same shadow is drawn under every bottom button-legend bar. Hiding a game from the info menu flips its cover out sideways (about 0.35s) with the pluck sound at the start of the flip; the remaining covers then close the gap. For NES, the auto-pick and the
Select games picker default prefer a 512x731 portrait among the same-game
candidates (closest size if none match exactly; a single image is used as-is),
looking past dated or hack names so an official 512x731 is not missed.
The release binary now also embeds the UI sound effects (the same files
under `assets/sounds/` that the dev build loads from disk), so a tarball
install plays them without a sounds directory. The Emulated tab no longer
has a "Select games" action or an "Image scraping" heading; Up/Down move
only the game list on the right, and A starts "Download all box arts". S only opens the status menu; B closes it. The Emulated tab is labeled Scraper. On the Scraper tab, X (keyboard or gamepad) starts Download all box arts, and that tab's legend includes the action with the official Nerd Font nf-md-alpha_x_circle glyph (U+F0C31). Other tabs keep the previous legend. The X and Y legend glyphs are rasterized at the same on-screen size as A/B and drawn 1:1 (bilinear), so they are no longer scaled from the 36px atlas.

## [0.2.1] - 2026-11-28

Fixes for the first end-user test of 0.2.0. This is still an emulated-games
release. The package is now a tarball: `nso`
and `nso-norumble.so`. `config/` is created on the first run. Box-art scraping prefers
No-Intro names, downloads from the same per-system libretro-thumbnails repo
as the index, auto-picks a valid name for "Download all", previews the focused
candidate in the picker, and reports failures. The CRT Geometry shader is
embedded. The idle `stat()`
storm is cached until a launch. The enter transition
shows the current system name, Details version chevrons render, and the Mega
Drive card logo is no longer cropped. README install and key docs are updated
(S opens the status menu; Power offers Shut down / Close NSO / Cancel).

The Downloads button in the dock is now a self-updater. At startup NSO checks
the latest Vulto/nso release in the background (silent offline, never blocks).
When a newer tag exists the icon glows and, while selected, a note names the
new version. Pressing it downloads the linux asset, verifies it, replaces
`nso` and `nso-norumble.so` atomically (with rollback) and restarts.

Retest fixes. Box-art scraping now decodes downloads by content (raylib chose
the codec from the `.part` extension, so valid PNGs failed with "Data format
not supported"), uses a unique temp file per preview download instead of one
shared `scrape-choice-preview.part`, validates a cover before replacing it, and
no longer respawns a failed preview every frame. The box-art picker now gets
the keys while Select games is open. Missing covers are cached instead of
stat()ed every frame, and the grid caches launchability for a second, which
cuts the idle stat() rate by about 15x. The window is moved onto a real monitor
if the toolkit places it off-screen. T opens the sort panel again (hold Y still
works). The release build hides the N64 and GameCube systems (no
core) and the Recompilation / Native source port statistics; the code stays
(`-DNSO_SHOW_ALL_SYSTEMS`). README: version, Downloads, Settings and supported
systems corrected.

The release tarball now includes CHANGELOG.md (the README links to it). Pad
hot-plug reads /proc/bus/input/devices at most about once a second (sooner if
inotify sees a change under /dev/input), instead of every frame.
Selecting Two Players or Play online in the sidebar shows a short
"Coming soon" toast (the same style as the missing-file notice).

## [0.2.0] - 2026-11-27

This release supports **emulated games only**. NSO is a Nintendo Switch
Online-style frontend for playing your legally obtained ROMs on the desktop.
Put each system's ROMs in that system's folder under `roms/` (for example
`roms/NES`, `roms/SNES`, `roms/N64`, `roms/GameCube`, `roms/MegaDrive`). Folder
names on disk must match exactly. ROMs may sit loose in the system folder or
inside one level of per-game subfolders. Box art and covers are **not**
shipped: scrape them yourself from the Emulated tab. This package is a single
self-contained Linux binary (`make release`) so end users do not install
libraries or unpack a data directory of UI art.

### Systems and ROMs

- Five systems on the main menu: NES, SNES, Nintendo 64, GameCube, and Mega
  Drive (Genesis). Each has its own card, games grid, settings, and ROM folder.
- ROM detection is the same as the games menu: it scans `roms/<System>/` for
  loose ROM files and for one level of per-game folders, and it matches those
  files to the catalog. GameCube uses the `GameCube` folder name.
- Version grouping: several ROM revisions or region dumps of the same title can
  appear as versions of one grid tile. Same-stem `.ips` / `.bps` / `.ups`
  patches travel with their ROM and can be applied at launch without modifying
  the original file.
- Hide unplayable (per system) lists only games that can actually launch, and
  does not load covers for hidden titles. Toggling it remaps cover slot sizes
  so art still fits when the grid blur clears.
- Favorites: in the Details card (X), Y toggles a heart on the current game.
  Favorites are saved per system in `config/favorites-<id>.txt`. The sort menu
  (T) can filter the grid to favorites only, together with any sort mode and
  Hide unplayable. That filter is stored as `<id>.favorites` in `config/nso.cfg`.
- The games grid capacity is computed from catalog sizes at compile time, so
  adding titles no longer overflows the list and hides a system's games.

### Playing a game

- NES, SNES and Mega Drive games run with a
  direct start, the NSO in-game menu, suspend points, and the Game Screen
  options (Pixel Perfect, Scanlines, and CRT Geometry).
- NSO opens ALSA's `default` device (not `hw:0`), so emulated games have
  sound when launched from NSO.
- Launch zoom: a dark panel grows out of the selected cover into the game.
  Leaving a game fades to black, parks or stops the process, and shrinks back
  into the cover. Open and exit transitions match each other.
- The End key (and the existing in-game path) opens the NSO suspend menu:
  Load / Create Suspend Point, Game Screen / CRT options where they apply, and
  Quit. The left analog stick navigates that menu like the d-pad (deadzone,
  edge, armed after centering).
- Creating a suspend point no longer flashes the live game over the End menu.
  The game is mapped off-screen just long enough to accept the save keys; the
  slot thumbnail is the already-frozen frame.
- Home (keyboard Home only) toggles the main systems menu over a running or
  parked game, with a short fade, and unloads games-grid covers until you enter
  a system again. On the systems menu, End quits NSO (and any parked game)
  through the normal shutdown path. Home is grabbed on the game window the same
  way End already was, including Caps/NumLock combinations.
- Rewind (NES and SNES): hold ZL + ZR on the pad or Backspace on the
  keyboard to rewind up to about 10 seconds. A short ZL + ZR tap still opens
  the suspend menu. The rewind screen shrinks the game, raises a gray panel,
  and shows a strip of one real thumbnail per second of history. The caption
  bar follows "Show controls in game": it appears for the first five seconds of
  a game and while rewinding. The game window stays full size when the bar is
  hidden.
- CRT Geometry (shader ported from MAME-PSGS, Apache-2.0) is available for
  games NSO draws itself. An End-menu sub-screen offers 12
  sliders, per game, with a live preview. Rendering uses a ~960×720 4:3 pass
  and a 2-pixel phosphor mask at the output. The Fast path is used; On/Off
  remains a toggle.
- While a game owns the screen, NSO does not keep redrawing the grid at 60 fps
  (it waits on input). End, Home, the close prompt and park/resume still work;
  enter/leave animations still play.
- When a game is running, NSO unloads interface images (covers, platform art,
  menu textures, mosaic and blur targets) to free RAM, keeping the current
  game's cover for the return animation. Fonts and CRT targets stay loaded. On
  return, covers reload in the background (visible screen first, no loading
  screen). The same visible-first reveal applies at startup after the enter
  animation.

### Main menu

- The system row uses large cards (about twice the earlier size), re-centered
  and capped to fit the screen.
- A dock bar on the main menu holds Downloads and Power. Power opens a
  shutdown dialog with (A) OK / (B) cancel. The bar is content-sized, with a
  5 px end pad and a 20 px gap between circles at 1920×1080 (circle 110 px,
  vertical margin 4.5 px).
- The dock cursor and the system-card select ring use the same pastel rainbow
  rotating gradient (CPU SDF, not a backbuffer shader). Only one selection
  indicator is on screen at a time (the card ring hides while the bar is
  focused).
- Entering a system (A on a card) plays a time-based transition: a tile ghost,
  a dark gray layer, the Nintendo wordmark, and a crossfade to the games
  screen. The enter animation is faster than before (covers still begin
  loading on the A press). Leaving a system fades through the same gray to the
  main menu. Games-menu input is ignored until the enter animation (tile delay
  and grow) has finished, so S cannot be pressed mid-transition.
- A click plays on A for every system; a per-system select jingle plays once
  the system image is fully shown. The splash slides to the covers only after
  that sound ends (or after 1 s if sound is off) and the covers are ready.
- Menu sound effects (CC0 Kenney UI Audio) can be turned off in Settings.
  English and Portuguese strings are included. A sound is treated as finished
  only after its real length plus output latency.

### Games grid and menus

- A mosaic/grid of box arts, with a "?" placeholder when a cover is missing.
  Page slides are linear and slightly faster than earlier builds.
- Move mode (Y): tap or hold Y to lift a cover, move it between slots, A
  confirms, B cancels. The cover glides; drop-slot markers show the target.
- Sort panel (T, or C-Right on an N64 pad): custom order, title, release date,
  last played, and play time, plus the Favorites filter and Hide unplayable
  (Hide unplayable lives here, not in Settings). Release dates are scraped
  together with covers.
- Details (X): a two-column game info card with fade-in. Favorites toggle with
  Y as described above.
- Status and scraper menu (S) is a tabbed card on the current system, with the
  same colors and frame as Details, slightly shorter. Y cycles tabs; the
  legend is B Back, A Accept, Y Change tabs (Y uses the Nerd Font
  `alpha_y_circle` glyph, matched in size and alignment to A and B). The
  default tab is Statistics, so S still feels like the familiar status view.
  Tabs sit inside the right panel. The status legend uses the same show/hide
  animation as the other subtitle bars; only one legend bar is drawn at a
  time.
  - **Statistics:** playable percentage, type breakdown and the per-game list
    for the current system (as in the previous status overlay).
  - **Emulated:** lists the ROMs detected in `roms/<System>/`. The left side
    shows the "Image scraping" title, **Download all box arts**, **Select
    games**, live progress, and a large preview of the focused game's box art.
    The right side lists the detected games (with thumbs when a cover already
    exists). Download all scrapes missing box arts for every detected ROM.
    Select games lets you check just some titles, with the same live preview,
    then download box art for the selection. If a game has several candidate
    images, a picker lets you choose one (A accept, B skip). The old "Replace
    artbox" action is not in this tab. ROM files are never modified; only
    cover images are written where the scraper already wrote them. If no ROMs
    are found, the message names the real folder (for example `roms/NES`).
  - **PC Ports** and **Decomps** tabs are present in the menu but this release
    is for emulated games only.
- The sidebar is a video-style rail with labelled items and a per-system
  Settings panel (Game Screen, Controller, sound, and related rows). Image
  scraping lives in the Emulated tab, not in the sidebar. Controller mapping
  stays on Settings.
- English and Portuguese UI throughout.

### Box-art scraping

- Covers are not included in the binary or the release archive. Users scrape
  every image themselves.
- From the Emulated tab you can download all missing box arts for the current
  system's detected ROMs, or select a subset with a preview.
- Live progress is shown for each step (index, dates, per-game title and
  n/d). When two or more candidate images match a title, you choose one.
- Matching understands other releases of the same game, trailing ", The", and
  names that omit spaces. Catalog titles follow the scrape database names.
- Curl retries (two retries, three seconds apart) and a longer timeout cover
  flaky index and dat downloads.
- Scraped covers and dates go to the usual image and config locations, not
  into ROM files.

### Controllers

- Per-system controller screens in Settings for NES, SNES, N64, and GameCube,
  with on-screen pad art (including GameCube lines and the N64 controller
  graphic).
- Map Controls starts a sequential capture: one prompt, a
  blinking button, edge-triggered reading, a wait for all inputs to be
  released before and between assignments, hold-to-skip, and Reset to
  Defaults. Hold times are 0.9 s; leave the screen by holding B (a ring on
  the hint bar's B glyph). Only a button's own bindings light it.
- NES, SNES and N64 mappings are applied to the in-process
  modules that read the same maps. Files are stored as `<system>.map.*`.
- N64: 8BitDo N64 mapping, C buttons as UI actions, N64-style hints. The hint
  bar follows the connected controller and shows USB or Bluetooth. A pop-up
  appears when a pad connects; USB connect glitches are ignored. An 8BitDo
  N64 in S mode over USB (hid-nintendo layout, even when it reports a Pro
  Controller id) is recognized by layout (C buttons, no right stick) and
  treated as an N64 pad. The Rumble setting works (evdev force-feedback).
  With Rumble off, external processes can be started with `nso-norumble.so`
  preloaded so SDL rumble does nothing.
- Nerd Font C-Up / C-Down marks on the N64 hint bar, and the same hint style
  for the status-menu Y button.

### Self-contained Linux binary

- `make` still builds the normal developer `nso`, which loads fonts and UI
  art from the tree next to the binary (or `NSO_BASE_DIR`).
- `make release` builds `dist/nso`: a single binary with NSO's own assets
  embedded (fonts, font licenses, main-menu system cards, UI icons and pad
  art, and the title lists under `assets/data/`). Scrapable game box arts and
  covers are **not** embedded and are **not** shipped.
- Raylib is linked statically. glibc, OpenGL (`libGL` and related) and X11
  (`libX11`, `libXtst`, `libXext` and their usual transitive libraries) stay
  dynamic, as do `libm`, `libdl` and the dynamic linker. End users do not
  need to install Raylib or unpack a UI-art directory.
- At runtime the binary still uses `NSO_BASE_DIR` (or the directory of the
  executable) for config, saves, logs, ROMs and scraped covers. It starts
  even when that directory has no fonts or system art on disk.

### Other changes and fixes since 0.1.0

- Interface images and covers unload while a game runs and reload on return,
  as described above; this also applies when coming back from Home.
- KEY_END only opens the in-game End menu again (same launcher keycode grab
  and SIGUSR1 path). KEY_HOME is the systems-menu toggle described above.
- Games still launch if the running NSO binary was replaced on disk
  (`/proc/self/exe` would otherwise show `(deleted)`).
- The menu launcher marks the child window override-redirect so a tiling
  window manager does not steal it, reparents as soon as it maps, and uses
  the first window that maps.
- Quitting from the NSO menu no longer shows a black cover or a second enter
  intro while the process is still shutting down.
- Background blur on the side menu is stronger; Details and the status card
  are unchanged.
- The games-menu page slide is linear (constant speed) and a little faster.
- `make check` runs the unit tests headless and muted. `make test` is the
  developer helper that then opens NSO on the local display.
- New and updated tests include rewind and enter animations, status, sort,
  hide, favorites, game selection, launch, scrape, catalog, version scan,
  pad map, CRT parameters, language, and sysstatus.
- NSO and the tests compile with `-O3 -Werror`.

## [0.1.0] - 2026-11-10


- First tagged version: a fresh clone is usable with text placeholders, cwd-independent paths, scrape directories and a README.
