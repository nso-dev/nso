/* swaplog.c - the performance gate's (perfgate.sh) frame log for a port run on its own: an LD_PRELOAD
 * library that writes one line per SDL_GL_SwapWindow ("F <seconds> 0 1", the format of NSO's
 * NSO_PERF_LOG) to the file in PERF_LOG. Any SDL2 + OpenGL port (libultraship's gfx_sdl2) works.
 * Build: cc -std=c23 -O2 -fPIC -shared -o swaplog.so swaplog.c -ldl */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef void (*SwapFn)(void *window);

void SDL_GL_SwapWindow(void *window)
{
    static SwapFn real;
    static FILE *log;
    static bool checked;
    static long lines;
    if (!real) real = (SwapFn)dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
    if (!checked) {
        checked = true;
        const char *path = getenv("PERF_LOG");
        if (path && path[0]) log = fopen(path, "w");
    }
    real(window);
    if (log) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        fprintf(log, "F %.6f 0 1\n", (double)ts.tv_sec + ts.tv_nsec / 1e9);
        if (++lines % 64 == 0) fflush(log);
    }
}
