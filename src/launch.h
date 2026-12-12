/* Process spawn. POSIX fork; Win32 has no fork. */
#ifndef NSO_LAUNCH_H
#define NSO_LAUNCH_H

#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#define NOUSER
#include <windows.h>
#include <direct.h>

typedef HANDLE NsoProc;

static inline NsoProc NsoProcNone(void) { return NULL; }

static inline int NsoChdir(const char *path) { return _chdir(path); }

static inline bool NsoProcOk(NsoProc proc) { return proc != NULL; }

static inline bool AppendArg(char *dst, size_t n, size_t *used, const char *arg)
{
    size_t u = *used;
    if (u > 0) {
        if (u + 1 >= n) return false;
        dst[u++] = ' ';
    }
    if (u + 1 >= n) return false;
    dst[u++] = '"';
    for (const char *s = arg; *s; s++) {
        if (*s == '"') {
            if (u + 2 >= n) return false;
            dst[u++] = '"';
            dst[u++] = '"';
        } else {
            if (u + 1 >= n) return false;
            dst[u++] = *s;
        }
    }
    if (u + 2 >= n) return false;
    dst[u++] = '"';
    dst[u] = '\0';
    *used = u;
    return true;
}

static inline NsoProc NsoSpawnArgv(const char *dir, char *const argv[])
{
    char app[2048];
    char cmd[8192];
    size_t used = 0;
    const char *appName = NULL;
    const char *rel;
    bool pathish;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    if (!argv || !argv[0]) return NULL;

    rel = argv[0];
    pathish = strchr(rel, '/') != NULL || strchr(rel, '\\') != NULL
        || (rel[0] != '\0' && rel[1] == ':');
    if (pathish) {
        /* lpApplicationName is resolved against the caller cwd, not lpCurrentDirectory. */
        if (rel[0] == '.' && (rel[1] == '/' || rel[1] == '\\')) rel += 2;
        if (!dir || dir[0] == '\0' || rel[0] == '/' || rel[0] == '\\'
            || (rel[0] != '\0' && rel[1] == ':')) {
            snprintf(app, sizeof(app), "%s", argv[0]);
        } else {
            snprintf(app, sizeof(app), "%s/%s", dir, rel);
        }
        appName = app;
    }

    cmd[0] = '\0';
    if (appName) {
        if (!AppendArg(cmd, sizeof(cmd), &used, appName)) return NULL;
    }
    for (int i = appName ? 1 : 0; argv[i]; i++) {
        if (!AppendArg(cmd, sizeof(cmd), &used, argv[i])) return NULL;
    }

    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessA((LPSTR)appName, cmd, NULL, NULL, FALSE, 0, NULL,
                        (dir && dir[0]) ? dir : NULL, &si, &pi)) {
        fprintf(stderr, "CreateProcess failed (%lu)\n", GetLastError());
        return NULL;
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static inline NsoProc NsoSpawn(const char *dir, const char *binary)
{
    char *argv[2];
    argv[0] = (char *)binary;
    argv[1] = NULL;
    return NsoSpawnArgv(dir, argv);
}

static inline void NsoSpawnKill(NsoProc proc)
{
    if (proc) TerminateProcess(proc, 1);
}

/* Set (value != NULL) or clear an env var inherited by spawned games. */
static inline int NsoSetEnv(const char *name, const char *value)
{
    return _putenv_s(name, value ? value : "");
}

/* True once the child has exited. Reaps the handle. */
static inline bool NsoSpawnExited(NsoProc *proc, int *exitCode)
{
    DWORD code = 1;
    if (!proc || *proc == NULL) return false;
    if (WaitForSingleObject(*proc, 0) != WAIT_OBJECT_0) return false;
    if (GetExitCodeProcess(*proc, &code) && exitCode) *exitCode = (int)code;
    CloseHandle(*proc);
    *proc = NULL;
    return true;
}


#else
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef pid_t NsoProc;

static inline NsoProc NsoProcNone(void) { return -1; }

static inline int NsoChdir(const char *path) { return chdir(path); }

static inline bool NsoProcOk(NsoProc proc) { return proc > 0; }

static inline NsoProc NsoSpawnArgv(const char *dir, char *const argv[])
{
    pid_t pid;
    if (!argv || !argv[0]) return -1;
    pid = fork();
    if (pid < 0) {
        perror("fork failed");
        return -1;
    }
    if (pid == 0) {
        if (dir && dir[0] != '\0' && chdir(dir) != 0) {
            perror("Failed to chdir to game directory");
        }
        execvp(argv[0], argv);
        perror("execvp failed");
        _exit(127);
    }
    return pid;
}

static inline NsoProc NsoSpawn(const char *dir, const char *binary)
{
    char *argv[2];
    argv[0] = (char *)binary;
    argv[1] = NULL;
    return NsoSpawnArgv(dir, argv);
}

static inline void NsoSpawnKill(NsoProc proc)
{
    if (proc > 0) kill(proc, SIGTERM);
}

/* Set (value != NULL) or clear an env var inherited by spawned games. */
static inline int NsoSetEnv(const char *name, const char *value)
{
    return value ? setenv(name, value, 1) : unsetenv(name);
}

static inline bool NsoSpawnExited(NsoProc *proc, int *exitCode)
{
    int status;
    if (!proc || *proc <= 0) return false;
    if (waitpid(*proc, &status, WNOHANG) != *proc) return false;
    if (exitCode) {
        *exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    *proc = -1;
    return true;
}
#endif


/* Optional one-shot ROM import before a normal launch (see GameEntry.romImport).
 * If importedRel is not yet present under the user data home and a top-level
 * file matching ext exists in the game directory, run
 *   <binary> importArg <that file>
 * and wait. --import-rom style flags exit after importing, so the caller then
 * launches the game with no extra arguments. A failed import still proceeds
 * to a normal launch (the game can show its own importer). */
typedef struct NsoRomImport {
    const char *ext;         /* e.g. ".nes"; matched case-insensitively */
    const char *importArg;   /* e.g. "--import-rom" */
    const char *importedRel; /* e.g. "opendana/content/base/pack.json" */
} NsoRomImport;

enum {
    NSO_ROM_IMPORT_SKIP = 0, /* already imported, or no matching file */
    NSO_ROM_IMPORT_RAN = 1,  /* importer was run (any exit status) */
    NSO_ROM_IMPORT_FAIL = -1 /* could not spawn the importer */
};

static inline int NsoRunArgv(const char *dir, char *const argv[])
{
    NsoProc proc = NsoSpawnArgv(dir, argv);
    if (!NsoProcOk(proc)) return -1;
#ifdef _WIN32
    {
        DWORD code = 1;
        WaitForSingleObject(proc, INFINITE);
        GetExitCodeProcess(proc, &code);
        CloseHandle(proc);
        return (int)code;
    }
#else
    {
        int status;
        if (waitpid(proc, &status, 0) != proc) return -1;
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
#endif
}

static inline bool NsoFileReadable(const char *path)
{
    FILE *f;
    if (!path || !path[0]) return false;
    f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static inline bool NsoUserDataHome(char *out, size_t cap)
{
    const char *p;
    if (!out || cap == 0) return false;
#ifdef _WIN32
    p = getenv("LOCALAPPDATA");
    if (p && p[0]) {
        snprintf(out, cap, "%s", p);
        return true;
    }
    p = getenv("USERPROFILE");
    if (p && p[0]) {
        snprintf(out, cap, "%s/AppData/Local", p);
        return true;
    }
#else
    p = getenv("XDG_DATA_HOME");
    if (p && p[0]) {
        snprintf(out, cap, "%s", p);
        return true;
    }
    p = getenv("HOME");
    if (p && p[0]) {
        snprintf(out, cap, "%s/.local/share", p);
        return true;
    }
#endif
    out[0] = '\0';
    return false;
}

static inline int NsoCiCmp(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        unsigned char ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return (int)ca - (int)cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static inline bool NsoExtMatch(const char *name, const char *ext)
{
    size_t n, e;
    if (!name || !ext || !ext[0]) return false;
    n = strlen(name);
    e = strlen(ext);
    if (e == 0 || n <= e) return false;
    return NsoCiCmp(name + n - e, ext) == 0;
}

/* First (lexicographically) regular file at the top of dir whose name ends
 * with ext. Does not recurse. Writes the joined path into out. */
static inline bool NsoFindTopLevelExt(const char *dir, const char *ext,
                                      char *out, size_t cap)
{
    char best[256] = {0};
    if (!dir || !dir[0] || !ext || !out || cap == 0) return false;
#ifdef _WIN32
    {
        char pattern[2048];
        WIN32_FIND_DATAA f;
        HANDLE h;
        snprintf(pattern, sizeof(pattern), "%s/*", dir);
        h = FindFirstFileA(pattern, &f);
        if (h == INVALID_HANDLE_VALUE) return false;
        do {
            if (f.cFileName[0] == '.') continue;
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!NsoExtMatch(f.cFileName, ext)) continue;
            if (!best[0] || strcmp(f.cFileName, best) < 0) {
                snprintf(best, sizeof(best), "%s", f.cFileName);
            }
        } while (FindNextFileA(h, &f));
        FindClose(h);
    }
#else
    {
        DIR *d;
        struct dirent *ent;
        d = opendir(dir);
        if (!d) return false;
        while ((ent = readdir(d)) != NULL) {
            char full[2048];
            struct stat st;
            if (ent->d_name[0] == '.') continue;
            if (!NsoExtMatch(ent->d_name, ext)) continue;
            if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int)sizeof(full))
                continue;
            if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (!best[0] || strcmp(ent->d_name, best) < 0) {
                snprintf(best, sizeof(best), "%s", ent->d_name);
            }
        }
        closedir(d);
    }
#endif
    if (!best[0]) return false;
    if (snprintf(out, cap, "%s/%s", dir, best) >= (int)cap) {
        if (cap) out[0] = '\0';
        return false;
    }
    return true;
}

static inline bool NsoRomImportDone(const NsoRomImport *spec)
{
    char home[1024], path[2048];
    if (!spec || !spec->importedRel || !spec->importedRel[0]) return false;
    if (!NsoUserDataHome(home, sizeof(home))) return false;
    if (snprintf(path, sizeof(path), "%s/%s", home, spec->importedRel) >= (int)sizeof(path))
        return false;
    return NsoFileReadable(path);
}

/* True when an import should run; romOut receives the top-level ROM path. */
static inline bool NsoRomImportNeeded(const char *gameDir, const NsoRomImport *spec,
                                      char *romOut, size_t cap)
{
    if (!gameDir || !gameDir[0] || !spec || !spec->ext || !spec->importArg
        || !spec->importedRel || !romOut || cap == 0) {
        return false;
    }
    if (NsoRomImportDone(spec)) return false;
    return NsoFindTopLevelExt(gameDir, spec->ext, romOut, cap);
}

/* Run the one-shot importer when needed. Always safe to follow with a normal launch. */
static inline int NsoPrepareRomImport(const char *gameDir, const char *binary,
                                      const NsoRomImport *spec)
{
    char rom[2048];
    char *argv[4];
    int rc;

    if (!NsoRomImportNeeded(gameDir, spec, rom, sizeof(rom)))
        return NSO_ROM_IMPORT_SKIP;
    if (!binary || !binary[0]) return NSO_ROM_IMPORT_FAIL;

    argv[0] = (char *)binary;
    argv[1] = (char *)spec->importArg;
    argv[2] = rom;
    argv[3] = NULL;
    rc = NsoRunArgv(gameDir, argv);
    return (rc < 0) ? NSO_ROM_IMPORT_FAIL : NSO_ROM_IMPORT_RAN;
}

/* Split a space-separated list (GameEntry.args / .env) into words, in place:
 * buf is a writable copy of the list. Fills words[0..max-1] and returns how
 * many it found (extra words are ignored). */
static inline int NsoSplitWords(char *buf, char **words, int max)
{
    int n = 0;
    char *p = buf;
    while (p && *p && n < max) {
        while (*p == ' ') p++;
        if (!*p) break;
        words[n++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = '\0';
    }
    return n;
}

/* Mednafen command line for GameEntry.mednafen (NES, SNES, and Mega Drive md modules).
 * Mednafen's windowed mode is a fixed-size window (scale x native size) that
 * cannot be resized, so NSO's Settings > Game Screen toggles pick the scale
 * for the host window (host_w x host_h) and the menu launcher centres it.
 * Pixel Perfect on: largest integer scale, square pixels, videoip 0. Off: as
 * large as fits (non-integer), same aspect, videoip 1. Scanlines on:
 * -<module>.scanlines 90 (90% opacity; nes/snes/md.scanlines is an integer
 * -100 through 100). Off: scanlines 0, so the setting cannot leak. The two
 * are independent (both on is integer scale plus scanlines). Shader is
 * none, or nsocrt (shaders/crtgeom.glsl, the "CRT Effect" toggle; Mednafen's
 * own scanlines are then 0: the shader draws its beam lines, see NSO_CRTGEOM_SCAN). Rewinding (Backspace; rewind.h) is on with 600 frames of history. One save-state file name lets NSO address slots, then the
 * ROM (NsoMednafenArgvEx puts extra words, e.g. the controller bindings of padmap.h, just before it). argv[0..] point into buf; returns the word count, 0 if it did not fit. */
/* NES Integer Scaling (Settings > Game Screen, nes.scale): 0 = off (Pixel Perfect decides), 1 = Original (native
 * size), 2 = 2x, 4 = 4x. Next value for the row's A press, and the scale used: the chosen one, at most the largest
 * that fits (fit), never below 1x. */
static inline int NsoScaleParse(const char *v)
{
    int s = v ? atoi(v) : 0;
    return s == 1 || s == 2 || s == 4 ? s : 0;
}
static inline int NsoScaleNext(int s) { return s == 0 ? 1 : s == 1 ? 2 : s == 2 ? 4 : 0; }
static inline int NsoScaleFit(int want, int fit)
{
    int s = want < fit ? want : fit;
    return s < 1 ? 1 : s;
}

/* scale: NES Integer Scaling (NsoScaleParse), over Pixel Perfect when not 0: that whole-number scale (square
 * pixels, videoip 0), clamped to the host window. */
static inline int NsoMednafenArgvEx(const char *module, bool pixel, bool scanlines, bool crtgeom, int scale,
                                    const char *rom, int host_w, int host_h,
                                    char *buf, size_t cap, char **argv, int max,
                                    char *const *extra, int extra_count)
{
    const float lines = module && strcmp(module, "snes") == 0 ? 239.0f : 224.0f;
    float xs, ys;
    char opt[6][64], xscale[32], yscale[32];
    int n = 0, i;
    size_t used = 0;
    if (!module || !rom || !buf || !argv || host_w < 256 || host_h < 224) return 0;
    if (scale > 0) {
        int w = host_w / 256, h = (int)((float)host_h / lines);
        xs = ys = (float)NsoScaleFit(scale, w < h ? w : h);
    } else if (pixel) {
        int w = host_w / 256, h = (int)((float)host_h / lines);
        xs = ys = (float)(w < h ? w : h);
        if (xs < 1.0f) xs = ys = 1.0f;
    } else {
        float sx = (float)host_w / 256.0f, sy = (float)host_h / lines;
        xs = ys = sx < sy ? sx : sy;
        if (xs < 1.0f) xs = ys = 1.0f;
    }
    snprintf(opt[0], sizeof(opt[0]), "-%s.xscale", module);
    snprintf(opt[1], sizeof(opt[1]), "-%s.yscale", module);
    snprintf(opt[2], sizeof(opt[2]), "-%s.correct_aspect", module);
    snprintf(opt[3], sizeof(opt[3]), "-%s.shader", module);
    snprintf(opt[4], sizeof(opt[4]), "-%s.videoip", module);
    snprintf(opt[5], sizeof(opt[5]), "-%s.scanlines", module);
    snprintf(xscale, sizeof(xscale), "%.4f", (double)xs);
    snprintf(yscale, sizeof(yscale), "%.4f", (double)ys);
    const char *words[] = { "-video.fs", "0", "-filesys.fname_state", "state.%X",
                            opt[0], xscale, opt[1], yscale, opt[2], "0",
                            opt[3], crtgeom ? "nsocrt" : "none",
                            opt[4], pixel || scale > 0 ? "0" : "1",
                            opt[5], scanlines && !crtgeom ? "90" : "0",
                            "-srwautoenable", "1", "-srwframes", "1800",
                            /* rewind, fast forward and pause on F13 / F14 / F15 (SDL scancodes 104-106), keys no
                             * keyboard sends: NSO reads Backspace / the pad itself and presses these
                             * (rewind.h: the rewind screen opens on a tap and pauses the game) */
                            "-command.state_rewind", "keyboard 0x0 104", "-command.fast_forward", "keyboard 0x0 105",
                            "-command.pause", "keyboard 0x0 106", "-fftoggle", "0",
#if !defined(_WIN32)
                            /* Mednafen's "default" ALSA device is hw:0, which the desktop sound
                             * server (and NSO's own audio) usually owns.  ALSA's "default" goes
                             * through the server, so every module (md included) gets sound. */
                            "-sound.device", "sexyal-literal-default",
#endif
                            rom };
    /* Always pass OSD times 0 on the command line. A first-run Mednafen cfg
     * (the release tree, a fresh install) keeps the defaults 2500/2000 ms, so
     * "-srwautoenable 1" would otherwise show "State rewind functionality
     * enabled." Dev NES/SNES cfgs already have 0; the flags are harmless there
     * and cover existing release configs without editing them. */
    const char *osdOff[] = {
        "-osd.message_display_time", "0",
        "-osd.state_display_time", "0",
    };
    const int osdOffN = 4;
    const int count = (int)(sizeof(words) / sizeof(words[0]));
    for (i = 0; i < count; i++) {
        size_t len;
        if (i == count - 1) {   /* the ROM stays last: extra options go before it */
            for (int e = 0; e < osdOffN; e++) {
                len = strlen(osdOff[e]) + 1;
                if (n >= max - 1 || used + len > cap) return 0;
                memcpy(buf + used, osdOff[e], len);
                argv[n++] = buf + used;
                used += len;
            }
            for (int e = 0; e < extra_count; e++) {
                len = strlen(extra[e]) + 1;
                if (n >= max - 1 || used + len > cap) return 0;
                memcpy(buf + used, extra[e], len);
                argv[n++] = buf + used;
                used += len;
            }
        }
        len = strlen(words[i]) + 1;
        if (n >= max - 1 || used + len > cap) return 0;
        memcpy(buf + used, words[i], len);
        argv[n++] = buf + used;
        used += len;
    }
    return n;
}

static inline int NsoMednafenArgv(const char *module, bool pixel, bool scanlines,
                                  const char *rom, int host_w, int host_h,
                                  char *buf, size_t cap, char **argv, int max)
{
    return NsoMednafenArgvEx(module, pixel, scanlines, false, 0, rom, host_w, host_h, buf, cap, argv, max, NULL, 0);
}

#endif /* NSO_LAUNCH_H */
