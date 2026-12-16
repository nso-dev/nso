/* downloads.h - the Downloads screen's pure parts: the systems NSO can download, the games a system
 * sets up (its PC ports in portget.h), whether each one can be built (module installed, ROM found or
 * missing) and the tree copy that puts a downloaded system in place without touching what is there.
 * Pure C (POSIX file calls only); unit-tested in downloads_test.c. */
#ifndef NSO_DOWNLOADS_H
#define NSO_DOWNLOADS_H

#include <stdbool.h>
#include <stddef.h>
#include "portget.h"

typedef struct {
    const char *id;      /* systems/<id>/, the PlatformEntry id */
    const char *title;   /* the card's and the detail screen's title */
    const char *maker;
    const char *url;     /* the system's repository (its files go to systems/<id>/) */
} DlSystem;

extern const DlSystem dl_systems[];
extern const int dl_system_count;

typedef enum { DL_GAME_READY = 0, DL_GAME_BUILD, DL_GAME_NO_ROM } DlGameState;

/* The port_assets indices installed under systems/<sys>/games/, in list order; at most cap. */
int Dl_Ports(const char *sys, int idx[], int cap);
/* A port under root (NSO's base dir): READY when its module is installed, BUILD when its ROM is in
 * its romDir, else NO_ROM. */
DlGameState Dl_GameState(const PortAsset *a, const char *root);
/* Copies src into dst (made if missing), minus .git and build. keep: a file already in dst is left
 * as it is. copied (may be NULL) counts the files written. False on an I/O error. */
bool Dl_CopyTree(const char *src, const char *dst, bool keep, int *copied);
/* The folder holds something besides .git (a clone of an empty repository holds only .git). */
bool Dl_HasFiles(const char *dir);
/* An update of an installed system: copies src into dst like Dl_CopyTree (keep false, files
 * replaced), but leaves the user's own folders alone: roms/, config/ and saves/ at any depth
 * (ROMs, settings, suspend points). */
bool Dl_CopyUpdate(const char *src, const char *dst);

#endif /* NSO_DOWNLOADS_H */

#ifdef DOWNLOADS_IMPLEMENTATION
#ifndef DOWNLOADS_IMPLEMENTATION_ONCE
#define DOWNLOADS_IMPLEMENTATION_ONCE

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

const DlSystem dl_systems[] = {
    { "nes", "Nintendo Entertainment System", "Nintendo", "https://github.com/nso-dev/nso-nes" },
};
const int dl_system_count = (int)(sizeof(dl_systems) / sizeof(dl_systems[0]));

int Dl_Ports(const char *sys, int idx[], int cap)
{
    char want[64];
    int n = 0;
    if (!sys || !sys[0] || !idx || cap <= 0) return 0;
    if (snprintf(want, sizeof(want), "systems/%s/games/", sys) >= (int)sizeof(want)) return 0;
    for (int i = 0; i < port_asset_count && n < cap; i++)
        if (port_assets[i].dir && strncmp(port_assets[i].dir, want, strlen(want)) == 0) idx[n++] = i;
    return n;
}

DlGameState Dl_GameState(const PortAsset *a, const char *root)
{
    char path[2048], rom[2048];
    struct stat st;
    if (!a || !root) return DL_GAME_NO_ROM;
    if (snprintf(path, sizeof(path), "%s/%s/%s", root, a->dir, a->file) < (int)sizeof(path)
        && stat(path, &st) == 0 && S_ISREG(st.st_mode)) return DL_GAME_READY;
    if (snprintf(path, sizeof(path), "%s/%s", root, a->romDir) >= (int)sizeof(path)) return DL_GAME_NO_ROM;
    return PortGet_FindRom(a, path, rom, sizeof(rom)) ? DL_GAME_BUILD : DL_GAME_NO_ROM;
}

static bool Dl_CopyFile(const char *s, const char *t, mode_t mode)
{
    FILE *in = fopen(s, "rb"), *out = in ? fopen(t, "wb") : NULL;
    uint8_t buf[65536];
    size_t n;
    bool ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) ok = false;
    if (in && ferror(in)) ok = false;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = false;
    if (ok && chmod(t, mode & 0777) != 0) ok = false;   /* an executable stays executable */
    return ok;
}

static bool Dl_CopyTreeMode(const char *src, const char *dst, bool keep, int *copied, bool update)
{
    DIR *d;
    struct dirent *de;
    bool ok = true;
    if (!src || !dst) return false;
    if (mkdir(dst, 0755) != 0 && errno != EEXIST) return false;
    if (!(d = opendir(src))) return false;
    while (ok && (de = readdir(d)) != NULL) {
        char s[2200], t[2200];
        struct stat st, ts;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (!strcmp(de->d_name, ".git") || !strcmp(de->d_name, "build")) continue;
        if (update && (!strcmp(de->d_name, "roms") || !strcmp(de->d_name, "config")
                       || !strcmp(de->d_name, "saves"))) continue;   /* the user's own files */
        if (snprintf(s, sizeof(s), "%s/%s", src, de->d_name) >= (int)sizeof(s)
            || snprintf(t, sizeof(t), "%s/%s", dst, de->d_name) >= (int)sizeof(t)) { ok = false; break; }
        if (stat(s, &st) != 0) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) ok = Dl_CopyTreeMode(s, t, keep, copied, update);
        else if (S_ISREG(st.st_mode)) {
            if (keep && lstat(t, &ts) == 0) continue;   /* already there: left alone */
            ok = Dl_CopyFile(s, t, st.st_mode);
            if (ok && copied) (*copied)++;
        }
    }
    closedir(d);
    return ok;
}

bool Dl_CopyTree(const char *src, const char *dst, bool keep, int *copied)
{
    return Dl_CopyTreeMode(src, dst, keep, copied, false);
}

bool Dl_CopyUpdate(const char *src, const char *dst)
{
    return Dl_CopyTreeMode(src, dst, false, NULL, true);
}

bool Dl_HasFiles(const char *dir)
{
    DIR *d = dir ? opendir(dir) : NULL;
    struct dirent *de;
    bool any = false;
    if (!d) return false;
    while (!any && (de = readdir(d)) != NULL)
        any = strcmp(de->d_name, ".") && strcmp(de->d_name, "..") && strcmp(de->d_name, ".git");
    closedir(d);
    return any;
}

#endif
#endif
