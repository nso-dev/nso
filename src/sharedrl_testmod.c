/* sharedrl_testmod.c - a fake port module for sharedrl_test: it includes raylib.h / rlgl.h but is
 * built without raylib, so every raylib call must resolve to the host's exported copy
 * (systems/nsomod.h "Shared raylib", nobuild.c (write_dynlist)). */
#include "raylib.h"
#include "rlgl.h"
#include "../systems/nsomod.h"

__attribute__((visibility("default"))) const char *nsomod_raylib_version(void) { return RAYLIB_VERSION; }

/* The addresses the module's raylib calls go to, and two calls that need no window. */
__attribute__((visibility("default"))) void *fake_rl_initwindow(void) { return (void *)InitWindow; }
__attribute__((visibility("default"))) void *fake_rl_batch(void) { return (void *)rlDrawRenderBatchActive; }
__attribute__((visibility("default"))) int fake_rl_probe(void)
{
    return (int)TextLength("nso") * 100 + rlGetVersion();
}
