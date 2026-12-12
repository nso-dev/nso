# NSO Coding Standard

## 1. Language & Dependencies
- **Pure C23 only**, compiled with `-std=c23 -Wall -Wextra -Werror` via `nobuild.c`.
- **No external programs, shell scripts, or extra build-time libraries.** Rely only on raylib (6.0+), libc, and POSIX/Linux APIs.
- **Nothing hardcoded.** Resolve paths through `GetDataPath()` / `GetBaseDirectory()` so `./nso` works from any working directory and in single-binary release builds.

## 2. Raylib First
- **Prefer raylib's built-in APIs** over hand-rolling code raylib already provides (e.g. `Clamp`, `Lerp`, `Vector2Lerp` via `raymath.h`, `Fade`, `FileExists`, `LoadFileText`, `LoadFileData`, `LoadFontFromMemory`).
- Use `#define RAYMATH_STATIC_INLINE` before `#include <raymath.h>` so headers remain usable in translation units that do not link `-lraylib`.
- Keep pure-logic headers (`order.h`, `lang.h`, `version.h`, `screenanim.h`, `rewindanim.h`, `crtparams.h`, etc.) free of `-lraylib` link dependencies so their standalone unit tests stay fast and headless.
- Watch out for raylib functions that return internal static buffers (`TextFormat`, `GetFileName`, `GetDirectoryPath`)—never alias them across calls or use them on worker threads.

## 3. Refactoring & Simplicity (`ponytail`)
- **Skip work nobody needs yet.** Load per-system data lazily when a system is opened (`System_Prepare`), and defer non-menu work past the first frame.
- **Reuse what exists.** Unify duplicated helpers into one canonical home instead of copying them across headers.
- **Make the smallest clean change** that solves the problem. Avoid speculative abstractions and churn.
- **Delete dead code.** Remove unused functions, obsolete tools, and `#if 0` blocks instead of keeping them around.
- **Keep real validation and error handling.** Never silence errors or drop bounds checks to shorten code.

## 4. Structure & State
- **Keep `src/main.c` focused** on startup, top-level loop dispatch, and documented include order. Extract cohesive features into focused headers under `src/` (`*_ui.h`, `gamelaunch.h`, `transitions.h`, `fonts.h`, etc.).
- **Group related module state into `static struct`s** (e.g. `home`, `trans`, `scrape`, `sidebar`) rather than scattering loose file-scope globals.
- **Keep functions short and flat.** Split large functions into single-purpose helpers and use early returns to avoid deep nesting.
- **Centralize config access** through `lang.h` (`Cfg_Get`, `Cfg_Put`, `Cfg_SaveKey`, `Cfg_FlagParse`, `Cfg_FlagValue`).

## 5. Assets & Audio
- **Use only real Nintendo Switch sounds** (never synthesized audio). Do not replace existing sounds in NSO without explicit approval.
- Decode heavy startup assets in parallel where safe (`PlatformArts_Load`), and read each font file once into memory (`LoadFontFromMemory`).

## 6. Verification
- Every change must compile cleanly with `./nobuild` (`-Wall -Wextra -Werror`) with zero warnings.
- Run `./nobuild check` and ensure all unit tests in `tests/*_test` pass before considering work done.
- Add or update standalone unit tests in `src/*_test.c` for pure logic changes.
