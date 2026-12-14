/* sharedrl_test.c - "Shared raylib" (systems/nsomod.h): a host linked as nso is (raylib whole, its API
 * exported with nobuild.c (write_dynlist)) loads a module built without raylib; the module's raylib
 * and rlgl calls must land in the host's copy. Also checks Embed_RaylibVersionOk on the module. */
#include "embed.h"
#include "rlgl.h"

#include <dlfcn.h>
#include <stdio.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "./tests/sharedrl_testmod.so";
    void *so = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    CHECK(so != NULL);
    if (!so) { fprintf(stderr, "sharedrl_test: %s\n", dlerror()); return 1; }
    void *(*initwin)(void) = (void *(*)(void))dlsym(so, "fake_rl_initwindow");
    void *(*batch)(void) = (void *(*)(void))dlsym(so, "fake_rl_batch");
    int (*probe)(void) = (int (*)(void))dlsym(so, "fake_rl_probe");
    nsomod_raylib_version_fn ver = (nsomod_raylib_version_fn)dlsym(so, NSOMOD_RAYLIB_VERSION_ENTRY);
    CHECK(initwin && batch && probe && ver);
    if (initwin) CHECK(initwin() == (void *)InitWindow);            /* the host's raylib, not a copy */
    if (batch) CHECK(batch() == (void *)rlDrawRenderBatchActive);   /* rlgl too */
    if (probe) CHECK(probe() == 300 + rlGetVersion());
    CHECK(Embed_RaylibVersionOk(ver));
    dlclose(so);
    if (fails) { fprintf(stderr, "sharedrl_test: %d failure(s)\n", fails); return 1; }
    puts("sharedrl_test: ok");
    return 0;
}
