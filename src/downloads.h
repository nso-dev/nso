/* downloads.h - the Downloads screen's pure parts: the systems NSO can download, the games a system
 * sets up (its PC ports in portget.h), whether each one can be built (module installed, ROM found or
 * missing) and the tree copy that puts a downloaded system in place without touching what is there.
 * Pure C (POSIX file calls only); unit-tested in downloads_test.c. */
#ifndef NSO_DOWNLOADS_H
#define NSO_DOWNLOADS_H

#include <stdbool.h>
#include <stddef.h>
#include "portget.h"

#define DL_SYS_ID 32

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

/* A system's own description, read from the systems/<id>/<id>.h its download ships: the PlatformEntry
 * and GameEntry initializers of that STB-style header. Strings are malloc'd (NULL when absent). */
typedef struct {
    char *title, *boxartPath, *dir, *binary, *stateDir, *embedRomKey, *embedDataDefault;
    char *appDir, *args, *env, *startKeys, *group, *version;
    int orient;
    bool externalMenu, externalSlots, crtHook, embeddedModule;
} DlGameDef;

typedef struct {
    char *id, *name, *imagePath, *openSoundPath;
    int orient;
    DlGameDef *games;
    int gameCount;
} DlSysDef;

/* Reads systems/<id>/<id>.h under root. False when it is missing or has no platform entry. */
bool Dl_LoadSystemDef(const char *root, const char *id, DlSysDef *out);
void Dl_FreeSystemDef(DlSysDef *d);

/* The folder holds something besides .git (a clone of an empty repository holds only .git). */
bool Dl_HasFiles(const char *dir);
/* The system is installed under root (NSO's base dir): its own files are in systems/<id>/, i.e.
 * systems/<id>/assets/<id>.png or systems/<id>/runtime/. systems/<id>/ itself, its roms/, games/,
 * repos/ or config/ do not count: the user's ROMs or a run's settings can make those. */
bool Dl_IsInstalled(const char *root, const char *id);
/* The installed systems under root: every systems/<id>/ that Dl_IsInstalled says is installed (a
 * systems/<id>/ holding only roms/, e.g. systems/n64/roms/, is not), in the Downloads catalog's order
 * (dl_systems), then any other id alphabetically. ids get the folder names; returns how many (<= cap). */
int Dl_InstalledSystems(const char *root, char ids[][DL_SYS_ID], int cap);
/* Text of systems/<id>/<id>.h under root (the system's own module header, shipped by its download),
 * malloc'd and NUL-terminated, or NULL when there is none. */
char *Dl_ReadSystemHeader(const char *root, const char *id);
/* An update of an installed system: copies src into dst like Dl_CopyTree (keep false, files
 * replaced), but leaves the user's own folders alone: roms/, config/ and saves/ at any depth
 * (ROMs, settings, suspend points). */
bool Dl_CopyUpdate(const char *src, const char *dst);

#endif /* NSO_DOWNLOADS_H */

#ifdef DOWNLOADS_IMPLEMENTATION
#ifndef DOWNLOADS_IMPLEMENTATION_ONCE
#define DOWNLOADS_IMPLEMENTATION_ONCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

const DlSystem dl_systems[] = {
    { "nes", "Nintendo Entertainment System", "Nintendo", "https://github.com/nso-dev/nso-nes" },
    { "snes", "Super Nintendo Entertainment System", "Nintendo", "https://github.com/nso-dev/nso-snes" },
    { "n64", "Nintendo 64", "Nintendo", "https://github.com/nso-dev/nso-n64" },
    { "gamecube", "GameCube", "Nintendo", "https://github.com/nso-dev/nso-gamecube" },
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

bool Dl_IsInstalled(const char *root, const char *id)
{
    char path[2112];
    struct stat st;
    if (!root || !id || !id[0]) return false;
    if (snprintf(path, sizeof(path), "%s/systems/%s/assets/%s.png", root, id, id) < (int)sizeof(path)
        && stat(path, &st) == 0 && S_ISREG(st.st_mode)) return true;
    if (snprintf(path, sizeof(path), "%s/systems/%s/runtime", root, id) < (int)sizeof(path)
        && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) return true;
    return false;
}

static int Dl_CatalogIndex(const char *id)
{
    for (int d = 0; d < dl_system_count; d++)
        if (!strcmp(dl_systems[d].id, id)) return d;
    return dl_system_count;
}

static int Dl_IdCompare(const void *a, const void *b)
{
    int ia = Dl_CatalogIndex(a), ib = Dl_CatalogIndex(b);
    return ia != ib ? ia - ib : strcmp(a, b);
}

int Dl_InstalledSystems(const char *root, char ids[][DL_SYS_ID], int cap)
{
    char path[2112];
    DIR *d;
    struct dirent *de;
    int n = 0;
    if (!root || !ids || cap <= 0) return 0;
    if (snprintf(path, sizeof(path), "%s/systems", root) >= (int)sizeof(path)) return 0;
    d = opendir(path);
    if (!d) return 0;
    while (n < cap && (de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.' || strlen(de->d_name) >= DL_SYS_ID) continue;
        if (!Dl_IsInstalled(root, de->d_name)) continue;
        memcpy(ids[n++], de->d_name, strlen(de->d_name) + 1);
    }
    closedir(d);
    qsort(ids, (size_t)n, DL_SYS_ID, Dl_IdCompare);
    return n;
}

char *Dl_ReadSystemHeader(const char *root, const char *id)
{
    char path[2112];
    FILE *f;
    long len;
    char *buf;
    if (!root || !id || !id[0]) return NULL;
    if (snprintf(path, sizeof(path), "%s/systems/%s/%s.h", root, id, id) >= (int)sizeof(path)) return NULL;
    f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    buf = malloc((size_t)len + 1);
    if (buf) {
        size_t n = fread(buf, 1, (size_t)len, f);
        buf[n] = '\0';
    }
    fclose(f);
    return buf;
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


/* ---- the system's own header (systems/<id>/<id>.h) ---- */

typedef struct { const char *p; } DlLex;

static void Dl_LexSkip(DlLex *l)
{
    for (;;) {
        while (*l->p && isspace((unsigned char)*l->p)) l->p++;
        if (l->p[0] == '/' && l->p[1] == '*') {
            const char *e = strstr(l->p + 2, "*/");
            l->p = e ? e + 2 : l->p + strlen(l->p);
        } else if (l->p[0] == '/' && l->p[1] == '/') {
            const char *e = strchr(l->p, '\n');
            l->p = e ? e + 1 : l->p + strlen(l->p);
        } else return;
    }
}

static bool Dl_LexWord(DlLex *l, char *out, size_t n)
{
    size_t k = 0;
    Dl_LexSkip(l);
    while (isalnum((unsigned char)*l->p) || *l->p == '_') {
        if (k + 1 < n) out[k++] = *l->p;
        l->p++;
    }
    out[k] = '\0';
    return k > 0;
}

static bool Dl_LexTake(DlLex *l, char c)
{
    Dl_LexSkip(l);
    if (*l->p != c) return false;
    l->p++;
    return true;
}

/* A "..." literal (adjacent literals joined), with the usual escapes; malloc'd. */
static char *Dl_LexString(DlLex *l)
{
    size_t cap = 64, n = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    for (;;) {
        Dl_LexSkip(l);
        if (*l->p != '"') break;
        l->p++;
        while (*l->p && *l->p != '"') {
            char c = *l->p++;
            if (c == '\\' && *l->p) {
                c = *l->p++;
                c = c == 'n' ? '\n' : c == 't' ? '\t' : c;
            }
            if (n + 2 > cap) {
                char *nb = realloc(out, cap *= 2);
                if (!nb) { free(out); return NULL; }
                out = nb;
            }
            out[n++] = c;
        }
        if (*l->p == '"') l->p++;
    }
    out[n] = '\0';
    return out;
}

static int Dl_OrientValue(const char *w, int inherit)
{
    if (!strcmp(w, "SLOT_ORIENT_JAPAN")) return 1;
    if (!strcmp(w, "SLOT_ORIENT_USA")) return 0;
    return inherit;
}

static void Dl_SetStr(char **dst, char *v)
{
    free(*dst);
    *dst = v;
}

/* One "{ .field = value, ... }" initializer starting at '{'. kind 0: platform, 1: game. */
static void Dl_ParseInit(DlLex *l, int kind, DlSysDef *sys, DlGameDef *g)
{
    if (!Dl_LexTake(l, '{')) return;
    for (;;) {
        char field[64], word[64];
        Dl_LexSkip(l);
        if (!*l->p || Dl_LexTake(l, '}')) return;
        if (Dl_LexTake(l, ',')) continue;
        if (!Dl_LexTake(l, '.') || !Dl_LexWord(l, field, sizeof field) || !Dl_LexTake(l, '=')) {
            /* not a designated initializer: skip to the next comma or the end */
            while (*l->p && *l->p != ',' && *l->p != '}') l->p++;
            continue;
        }
        Dl_LexSkip(l);
        if (*l->p == '"') {
            char *v = Dl_LexString(l);
            if (kind == 0) {
                if (!strcmp(field, "id")) Dl_SetStr(&sys->id, v);
                else if (!strcmp(field, "name")) Dl_SetStr(&sys->name, v);
                else if (!strcmp(field, "imagePath")) Dl_SetStr(&sys->imagePath, v);
                else if (!strcmp(field, "openSoundPath")) Dl_SetStr(&sys->openSoundPath, v);
                else free(v);
            } else {
                char **dst = NULL;
                if (!strcmp(field, "title")) dst = &g->title;
                else if (!strcmp(field, "boxartPath")) dst = &g->boxartPath;
                else if (!strcmp(field, "dir")) dst = &g->dir;
                else if (!strcmp(field, "binary")) dst = &g->binary;
                else if (!strcmp(field, "stateDir")) dst = &g->stateDir;
                else if (!strcmp(field, "embedRomKey")) dst = &g->embedRomKey;
                else if (!strcmp(field, "embedDataDefault")) dst = &g->embedDataDefault;
                else if (!strcmp(field, "appDir")) dst = &g->appDir;
                else if (!strcmp(field, "args")) dst = &g->args;
                else if (!strcmp(field, "env")) dst = &g->env;
                else if (!strcmp(field, "startKeys")) dst = &g->startKeys;
                else if (!strcmp(field, "group")) dst = &g->group;
                else if (!strcmp(field, "version")) dst = &g->version;
                if (dst) Dl_SetStr(dst, v); else free(v);
            }
            continue;
        }
        if (*l->p == '{') {   /* nested initializer: skip it */
            int depth = 0;
            do {
                if (*l->p == '{') depth++;
                else if (*l->p == '}') depth--;
                l->p++;
            } while (*l->p && depth > 0);
            continue;
        }
        if (!Dl_LexWord(l, word, sizeof word)) { l->p++; continue; }
        if (!strcmp(field, "orient")) {
            if (kind == 0) sys->orient = Dl_OrientValue(word, 0);
            else g->orient = Dl_OrientValue(word, -1);
        } else if (kind == 1) {
            bool on = !strcmp(word, "true") || !strcmp(word, "1");
            if (!strcmp(field, "externalMenu")) g->externalMenu = on;
            else if (!strcmp(field, "externalSlots")) g->externalSlots = on;
            else if (!strcmp(field, "crtHook")) g->crtHook = on;
            else if (!strcmp(field, "embeddedModule")) g->embeddedModule = on;
        }
    }
}

/* The initializer after "<type> <name>[] = " or "<type> <name> = ". */
static const char *Dl_FindInit(const char *text, const char *type)
{
    const char *p = text;
    size_t tl = strlen(type);
    while ((p = strstr(p, type)) != NULL) {
        const char *q = p + tl;
        bool boundary = (p == text || !(isalnum((unsigned char)p[-1]) || p[-1] == '_'));
        p = q;
        if (!boundary || !(isspace((unsigned char)*q))) continue;
        while (*q && *q != '=' && *q != ';' && *q != '{') q++;
        if (*q != '=') continue;
        q++;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == '{') return q;
    }
    return NULL;
}

bool Dl_LoadSystemDef(const char *root, const char *id, DlSysDef *out)
{
    char *text;
    const char *init;
    DlLex l;
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    text = Dl_ReadSystemHeader(root, id);
    if (!text) return false;
    init = Dl_FindInit(text, "PlatformEntry");
    if (!init) { free(text); return false; }
    l.p = init;
    out->orient = 0;
    Dl_ParseInit(&l, 0, out, NULL);
    init = Dl_FindInit(text, "GameEntry");
    if (init) {
        l.p = init;
        l.p++;   /* past '{' */
        for (;;) {
            DlGameDef g;
            Dl_LexSkip(&l);
            while (*l.p == ',') { l.p++; Dl_LexSkip(&l); }
            if (!*l.p || *l.p == '}') break;
            if (*l.p != '{') { l.p++; continue; }
            memset(&g, 0, sizeof g);
            g.orient = -1;
            Dl_ParseInit(&l, 1, out, &g);
            if (!g.title) {   /* a placeholder entry ({ .title = NULL }) */
                free(g.boxartPath); free(g.dir); free(g.binary); free(g.stateDir);
                continue;
            }
            {
                DlGameDef *ng = realloc(out->games, (size_t)(out->gameCount + 1) * sizeof *ng);
                if (!ng) break;
                out->games = ng;
                out->games[out->gameCount++] = g;
            }
        }
    }
    free(text);
    return true;
}

void Dl_FreeSystemDef(DlSysDef *d)
{
    if (!d) return;
    free(d->id); free(d->name); free(d->imagePath); free(d->openSoundPath);
    for (int i = 0; i < d->gameCount; i++) {
        DlGameDef *g = &d->games[i];
        free(g->title); free(g->boxartPath); free(g->dir); free(g->binary); free(g->stateDir);
        free(g->embedRomKey); free(g->embedDataDefault); free(g->appDir); free(g->args);
        free(g->env); free(g->startKeys); free(g->group); free(g->version);
    }
    free(d->games);
    memset(d, 0, sizeof(*d));
}

#endif
#endif
