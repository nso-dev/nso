/* sysdata.h - downloaded system definitions: systems/<id>/system.cfg and
 * systems/<id>/catalog.cfg. NSO ships with no systems; a system arrives as a
 * download (the Systems screen) and is a directory under systems/ with those two
 * plain key=value files, nothing compressed. Pure C; unit-tested in sysdata_test.c. */
#ifndef NSO_SYS_DATA_H
#define NSO_SYS_DATA_H

#include <stdbool.h>
#include <stddef.h>

#define SYSDEF_MAX_ID    32
#define SYSDEF_MAX_NAME  64
#define SYSDEF_MAX_GAMES 512

typedef struct {
    char slug[128];      /* the catalog key this entry was created under */
    char title[128];
    char boxart[256];    /* NSO-relative cover path */
    char dir[256];       /* NSO-relative install dir; empty = display-only */
    char binary[256];    /* module/binary under dir; empty = display-only */
    char stateDir[256];  /* save folder; empty = none */
    char romSha1[160];   /* lowercase hex, comma-separated for several dumps */
    char sourceDir[256]; /* the port's checkout (build ports) */
    char dataDir[256];   /* the port's save folder (build ports) */
    long romSize;        /* bytes, 0 = unknown */
    int orient;          /* -1 inherit, 0 USA, 1 Japan */
    int embedded;        /* 1: an NSO in-process module */
    int build;           /* 1: built here from sourceDir against the user's ROM */
} SysdefGame;

typedef struct {
    char id[SYSDEF_MAX_ID];
    char name[SYSDEF_MAX_NAME];
    char image[256];     /* main-menu art, NSO-relative */
    int orient;          /* 0 USA, 1 Japan */
    SysdefGame games[SYSDEF_MAX_GAMES];
    int gameCount;
} SysdefSystem;

/* One file's text into a system header (id/name/image/orient). */
bool Sysdata_ParseSystem(const char *text, SysdefSystem *out);
/* One file's text into the same system's catalog, keeping file order. */
bool Sysdata_ParseCatalog(const char *text, SysdefSystem *sys);

/* The ids under <root>/systems that carry a system.cfg, sorted; returns how many. */
int Sysdata_Downloaded(const char *root, char ids[][SYSDEF_MAX_ID], int cap);
/* Load systems/<id>/ from disk; false when the system.cfg or catalog.cfg is missing
 * or malformed. */
bool Sysdata_Load(const char *root, const char *id, SysdefSystem *out);

/* The Systems screen's index file (id=/name= lines, in order): how many entries,
 * -1 on a malformed line, 0 when the file is empty. */
int Sysdata_ParseIndex(const char *text, char ids[][SYSDEF_MAX_ID],
                       char names[][SYSDEF_MAX_NAME], int cap);

#endif /* NSO_SYS_DATA_H */

#ifdef SYS_DATA_IMPLEMENTATION
#ifndef SYS_DATA_IMPLEMENTATION_ONCE
#define SYS_DATA_IMPLEMENTATION_ONCE

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#define SYSDEF_LINE 4096

static void Sysdef_Trim(char *s)
{
    char *end;
    while (*s && isspace((unsigned char)*s)) s++;
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) end--;
    *end = '\0';
    memmove(s, s, strlen(s) + 1);
}

/* The value of key in text (the first "key=" line), false when absent. */
static bool Sysdef_Get(const char *text, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *p = text;
    while ((p = strstr(p, key)) != NULL) {
        const char *after = p + kl;
        if ((p == text || p[-1] == '\n') && after[0] == '=') {
            const char *eol = strchr(after, '\n');
            size_t len = eol ? (size_t)(eol - after) : strlen(after);
            if (len >= n) len = n - 1;
            memcpy(out, after, len);
            out[len] = '\0';
            Sysdef_Trim(out);
            return out[0] != '\0';
        }
        p += kl;
    }
    return false;
}

static int Sysdef_Orient(const char *v, int inherit)
{
    if (v && strcmp(v, "japan") == 0) return 1;
    if (inherit && v && strcmp(v, "usa") == 0) return 0;
    return inherit ? -1 : 0;
}

bool Sysdata_ParseSystem(const char *text, SysdefSystem *out)
{
    if (!text || !out) return false;
    memset(out, 0, sizeof(*out));
    if (!Sysdef_Get(text, "id", out->id, sizeof(out->id))) return false;
    if (!Sysdef_Get(text, "name", out->name, sizeof(out->name))) return false;
    if (!Sysdef_Get(text, "image", out->image, sizeof(out->image))) {
        snprintf(out->image, sizeof(out->image), "assets/images/systems/%s/%s.png",
                 out->id, out->id);
    }
    {
        char v[64];
        out->orient = Sysdef_Get(text, "orient", v, sizeof(v)) ? Sysdef_Orient(v, 0) : 0;
    }
    return out->id[0] != '\0';
}

bool Sysdata_ParseCatalog(const char *text, SysdefSystem *sys)
{
    const char *p;
    if (!text || !sys) return false;
    sys->gameCount = 0;
    for (p = text; *p; ) {
        const char *eol = strchr(p, '\n');
        const char *cur = p;
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char line[SYSDEF_LINE], key[192], slug[128], field[64], value[512];
        SysdefGame *g = NULL;
        const char *eq;
        size_t klen, spl, flen;
        p = eol ? eol + 1 : p + len + 1;
        if (len == 0 || len >= sizeof line) continue;
        memcpy(line, cur, len);
        line[len] = '\0';
        eq = strchr(line, '=');
        if (!eq || eq == line) continue;
        klen = (size_t)(eq - line);
        if (klen >= sizeof key) continue;
        memcpy(key, line, klen);
        key[klen] = '\0';
        Sysdef_Trim(key);
        if (strncmp(key, "game.", 5) != 0) continue;
        {
            const char *dot = strchr(key + 5, '.');
            if (!dot) continue;
            spl = (size_t)(dot - (key + 5));
            flen = klen - 5 - spl - 1;
            if (spl == 0 || spl >= sizeof slug || flen == 0 || flen >= sizeof field) continue;
            memcpy(slug, key + 5, spl);
            slug[spl] = '\0';
            memcpy(field, dot + 1, flen);
            field[flen] = '\0';
            Sysdef_Trim(field);
        }
        Sysdef_Trim(eq + 1);
        if (strlen(eq + 1) >= sizeof value) continue;
        snprintf(value, sizeof(value), "%s", eq + 1);
        for (int i = 0; i < sys->gameCount; i++)
            if (!strcmp(sys->games[i].slug, slug)) g = &sys->games[i];
        if (!g) {
            if (sys->gameCount >= SYSDEF_MAX_GAMES) continue;
            g = &sys->games[sys->gameCount++];
            memset(g, 0, sizeof(*g));
            snprintf(g->slug, sizeof(g->slug), "%s", slug);
        }
        if (!strcmp(field, "title")) snprintf(g->title, sizeof(g->title), "%s", value);
        else if (!strcmp(field, "boxart")) snprintf(g->boxart, sizeof(g->boxart), "%s", value);
        else if (!strcmp(field, "dir")) snprintf(g->dir, sizeof(g->dir), "%s", value);
        else if (!strcmp(field, "binary")) snprintf(g->binary, sizeof(g->binary), "%s", value);
        else if (!strcmp(field, "stateDir")) snprintf(g->stateDir, sizeof(g->stateDir), "%s", value);
        else if (!strcmp(field, "romSha1")) snprintf(g->romSha1, sizeof(g->romSha1), "%s", value);
        else if (!strcmp(field, "sourceDir")) snprintf(g->sourceDir, sizeof(g->sourceDir), "%s", value);
        else if (!strcmp(field, "dataDir")) snprintf(g->dataDir, sizeof(g->dataDir), "%s", value);
        else if (!strcmp(field, "romSize")) g->romSize = strtol(value, NULL, 10);
        else if (!strcmp(field, "orient")) g->orient = Sysdef_Orient(value, 1);
        else if (!strcmp(field, "embedded")) g->embedded = atoi(value) != 0;
        else if (!strcmp(field, "build")) g->build = atoi(value) != 0;
    }
    return true;
}

static bool Sysdef_ReadFile(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) return false;
    n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return true;
}

bool Sysdata_Load(const char *root, const char *id, SysdefSystem *out)
{
    char path[2112], buf[65536];
    if (!root || !id || !out) return false;
    snprintf(path, sizeof(path), "%s/systems/%s/system.cfg", root, id);
    if (!Sysdef_ReadFile(path, buf, sizeof(buf))) return false;
    if (!Sysdata_ParseSystem(buf, out)) return false;
    if (strcmp(out->id, id) != 0) return false;
    snprintf(path, sizeof(path), "%s/systems/%s/catalog.cfg", root, id);
    if (!Sysdef_ReadFile(path, buf, sizeof(buf))) return false;
    return Sysdata_ParseCatalog(buf, out);
}

int Sysdata_Downloaded(const char *root, char ids[][SYSDEF_MAX_ID], int cap)
{
    DIR *d = opendir(root);
    struct dirent *de;
    char path[2112];
    int n = 0;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL && n < cap) {
        struct stat st;
        char probe[2112];
        if (de->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/systems/%s", root, de->d_name);
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(probe, sizeof(probe), "%s/system.cfg", path);
        if (!Sysdef_ReadFile(probe, (char[16]){0}, 16)) continue;
        snprintf(ids[n], SYSDEF_MAX_ID, "%s", de->d_name);
        n++;
    }
    closedir(d);
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcmp(ids[j - 1], ids[j]) > 0; j--) {
            char t[SYSDEF_MAX_ID];
            memcpy(t, ids[j - 1], sizeof t);
            memcpy(ids[j - 1], ids[j], sizeof t);
            memcpy(ids[j], t, sizeof t);
        }
    return n;
}

int Sysdata_ParseIndex(const char *text, char ids[][SYSDEF_MAX_ID],
                       char names[][SYSDEF_MAX_NAME], int cap)
{
    const char *p;
    int n = 0;
    if (!text || !ids || !names) return -1;
    for (p = text; *p; ) {
        const char *eol = strchr(p, '\n');
        const char *cur = p;
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char line[512], value[256];
        const char *eq;
        p = eol ? eol + 1 : p + len + 1;
        if (len == 0 || len >= sizeof line) continue;
        memcpy(line, cur, len);
        line[len] = '\0';
        Sysdef_Trim(line);
        if (line[0] == '#' || line[0] == '\0') continue;
        eq = strchr(line, '=');
        if (!eq) return -1;
        if (strlen(eq + 1) >= sizeof value) return -1;
        snprintf(value, sizeof(value), "%s", eq + 1);
        Sysdef_Trim(value);
        if (!strncmp(line, "id=", 3)) {
            if (n >= cap) return -1;
            snprintf(ids[n], SYSDEF_MAX_ID, "%s", value);
            names[n][0] = '\0';
            n++;
        } else if (!strncmp(line, "name=", 5)) {
            if (n == 0) return -1;
            snprintf(names[n - 1], SYSDEF_MAX_NAME, "%s", value);
        } else {
            return -1;
        }
    }
    return n;
}

#endif /* SYS_DATA_IMPLEMENTATION_ONCE */
#endif /* SYS_DATA_IMPLEMENTATION */