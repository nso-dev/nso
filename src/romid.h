/* Identify a ROM by its content (CRC32 or disc ID) against a libretro-database
 * No-Intro / Redump DAT. The DAT game name is the libretro-thumbnails
 * Named_Boxarts filename, so an identified ROM needs no title matching. */
#ifndef NSO_ROMID_H
#define NSO_ROMID_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char kind;          /* 'C' = CRC32, 'S' = game code (GameCube disc, N64 header) */
    uint32_t crc;
    char serial[8];
    const char *name;   /* points into RomIdDb.blob */
} RomIdEntry;

typedef struct {
    RomIdEntry *e;
    int n;
    char *blob;
} RomIdDb;

typedef struct {
    uint32_t crc[3];
    int ncrc;
    char serial[8];
} RomIdKeys;

uint32_t RomId_Crc32(uint32_t crc, const void *data, size_t n);
/* libretro-database DAT for a system id ("nes", "gamecube", ...). */
int RomId_DatUrl(char *dst, size_t n, const char *sysId);
/* Parse a clrmamepro DAT; 0 on success (db may be empty). */
int RomId_ParseDat(const char *text, const char *sysId, RomIdDb *db);
/* Compact cache: one "C<crc>\t<name>" or "S<code>\t<name>" line per key. */
int RomId_SaveCache(const RomIdDb *db, const char *path);
int RomId_LoadCache(const char *path, RomIdDb *db);
void RomId_Free(RomIdDb *db);
/* Content keys of a ROM file with the system's header rules. 0 if none. */
int RomId_Keys(const char *sysId, const char *path, RomIdKeys *k);
const char *RomId_Lookup(const RomIdDb *db, const RomIdKeys *k);
const char *RomId_Identify(const RomIdDb *db, const char *sysId, const char *path);
/* Named_Boxarts file for a game: its DAT name (RomId_Identify) first; the
 * title / catalog name rules only when the ROM is not in the DAT. *byId is
 * 1 when the file came from the DAT name. */
const char *RomId_PickCover(const char *idName, const char *title, const char *catalog,
                            const char **names, int count, int *byId);
/* Cover path for a game with none: assets/images/systems/<id>/<slug>.png
 * (the slug the startup cover guess looks for). */
void RomId_DestPath(const char *sysId, const char *title, char *dst, size_t n);

#endif /* NSO_ROMID_H */

#ifdef ROMID_IMPLEMENTATION
#ifndef ROMID_IMPLEMENTATION_ONCE
#define ROMID_IMPLEMENTATION_ONCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scrape.h"
#include "syslist.h"

uint32_t RomId_Crc32(uint32_t crc, const void *data, size_t n)
{
    static uint32_t table[256];
    static int ready = 0;
    const unsigned char *p = (const unsigned char *)data;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    crc = ~crc;
    while (n--) crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

int RomId_DatUrl(char *dst, size_t n, const char *sysId)
{
    const char *playlist = Scrape_Playlist(sysId);
    const char *dir = (sysId && strcmp(sysId, "gamecube") == 0) ? "redump" : "no-intro";
    char enc[256];
    size_t o = 0;
    if (!dst || n == 0 || !playlist) return -1;
    for (const char *s = playlist; *s && o + 4 < sizeof(enc); s++) {
        if (*s == ' ') { memcpy(enc + o, "%20", 3); o += 3; }
        else enc[o++] = *s;
    }
    enc[o] = '\0';
    return snprintf(dst, n,
        "https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/%s/%s.dat",
        dir, enc) < (int)n ? 0 : -1;
}

/* Value of `key "..."` or `key TOKEN` in [s, end); copies into dst. */
static int RomId_Field(const char *s, const char *end, const char *key, char *dst, size_t n)
{
    size_t kl = strlen(key);
    for (const char *p = s; p + kl < end; p++) {
        const char *v;
        size_t o = 0;
        if (memcmp(p, key, kl) != 0 || (p > s && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n'
                                        && p[-1] != '(')
            || (p[kl] != ' ' && p[kl] != '\t'))
            continue;
        v = p + kl;
        while (v < end && (*v == ' ' || *v == '\t')) v++;
        if (v < end && *v == '"') {
            v++;
            while (v < end && *v != '"' && o + 1 < n) dst[o++] = *v++;
        } else {
            while (v < end && *v != ' ' && *v != '\t' && *v != '\n' && *v != ')' && o + 1 < n)
                dst[o++] = *v++;
        }
        dst[o] = '\0';
        return o > 0;
    }
    return 0;
}

/* Redump "DL-DOL-GW7E-USA" / "GW7E69" / N64 "NGEE" -> 4-char game code. */
static int RomId_GcCode(const char *serial, char *dst)
{
    const char *p = strstr(serial, "DOL-");
    int i;
    p = p ? p + 4 : serial;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        dst[i] = c;
    }
    dst[4] = '\0';
    return 1;
}

typedef struct { RomIdEntry *e; int n, cap; char *blob; size_t used, bcap; } RomIdBuild;

static int RomId_Add(RomIdBuild *b, char kind, uint32_t crc, const char *serial, const char *name)
{
    size_t len = strlen(name) + 1;
    RomIdEntry *e;
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 1024;
        RomIdEntry *ne = (RomIdEntry *)realloc(b->e, (size_t)cap * sizeof(*ne));
        if (!ne) return -1;
        b->e = ne;
        b->cap = cap;
    }
    if (b->used + len > b->bcap) {
        size_t cap = b->bcap ? b->bcap * 2 : 65536;
        char *nb;
        while (cap < b->used + len) cap *= 2;
        nb = (char *)realloc(b->blob, cap);
        if (!nb) return -1;
        b->blob = nb;
        b->bcap = cap;
    }
    memcpy(b->blob + b->used, name, len);
    e = &b->e[b->n++];
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    e->crc = crc;
    if (serial) snprintf(e->serial, sizeof(e->serial), "%s", serial);
    e->name = (const char *)(uintptr_t)b->used;   /* offset until the blob settles */
    b->used += len;
    return 0;
}

static int RomId_Cmp(const void *a, const void *b)
{
    const RomIdEntry *x = (const RomIdEntry *)a, *y = (const RomIdEntry *)b;
    int c;
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    if (x->kind == 'C' && x->crc != y->crc) return x->crc < y->crc ? -1 : 1;
    if (x->kind == 'S' && (c = strcmp(x->serial, y->serial)) != 0) return c;
    /* first DAT row wins (offsets grow in DAT order) */
    return (uintptr_t)x->name < (uintptr_t)y->name ? -1 : (uintptr_t)x->name > (uintptr_t)y->name;
}

static void RomId_Finish(RomIdBuild *b, RomIdDb *db)
{
    qsort(b->e, (size_t)b->n, sizeof(*b->e), RomId_Cmp);
    for (int i = 0; i < b->n; i++) b->e[i].name = b->blob + (uintptr_t)b->e[i].name;
    db->e = b->e;
    db->n = b->n;
    db->blob = b->blob;
}

int RomId_ParseDat(const char *text, const char *sysId, RomIdDb *db)
{
    RomIdBuild b = { 0 };
    int gc = sysId && strcmp(sysId, "gamecube") == 0;
    int n64 = sysId && strcmp(sysId, "n64") == 0;
    const char *p = text;
    if (!db) return -1;
    memset(db, 0, sizeof(*db));
    if (!text) return -1;
    while ((p = strstr(p, "game (")) != NULL) {
        const char *end = strstr(p + 6, "\ngame (");
        const char *r;
        char name[512], val[128], code[8];
        if (!end) end = p + strlen(p);
        /* game name: the first name field before any rom ( ... ) */
        r = strstr(p, "rom (");
        if (!RomId_Field(p, (r && r < end) ? r : end, "name", name, sizeof(name))) { p = end; continue; }
        if ((gc || n64) && RomId_Field(p, end, "serial", val, sizeof(val))
            && (gc ? RomId_GcCode(val, code) : (strlen(val) == 4 && RomId_GcCode(val, code)))
            && RomId_Add(&b, 'S', 0, code, name) != 0)
            goto fail;
        for (r = p; (r = strstr(r, "rom (")) != NULL && r < end; r += 5) {
            const char *re = strchr(r, '\n');   /* names hold ')' too */
            if (!re || re > end) re = end;
            if (RomId_Field(r, re, "crc", val, sizeof(val))) {
                char *q;
                unsigned long c = strtoul(val, &q, 16);
                if (*q == '\0' && RomId_Add(&b, 'C', (uint32_t)c, NULL, name) != 0) goto fail;
            }
        }
        p = end;
    }
    RomId_Finish(&b, db);
    return 0;
fail:
    free(b.e);
    free(b.blob);
    return -1;
}

int RomId_SaveCache(const RomIdDb *db, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    for (int i = 0; db && i < db->n; i++) {
        if (db->e[i].kind == 'C') fprintf(f, "C%08X\t%s\n", (unsigned)db->e[i].crc, db->e[i].name);
        else fprintf(f, "S%s\t%s\n", db->e[i].serial, db->e[i].name);
    }
    return fclose(f) == 0 ? 0 : -1;
}

int RomId_LoadCache(const char *path, RomIdDb *db)
{
    RomIdBuild b = { 0 };
    char line[640];
    FILE *f;
    if (!db) return -1;
    memset(db, 0, sizeof(*db));
    f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        tab[1 + strcspn(tab + 1, "\r\n")] = '\0';
        if (!tab[1]) continue;
        if (line[0] == 'C') {
            char *q;
            unsigned long c = strtoul(line + 1, &q, 16);
            if (*q == '\0' && RomId_Add(&b, 'C', (uint32_t)c, NULL, tab + 1) != 0) break;
        } else if (line[0] == 'S' && strlen(line + 1) < 8) {
            if (RomId_Add(&b, 'S', 0, line + 1, tab + 1) != 0) break;
        }
    }
    fclose(f);
    RomId_Finish(&b, db);
    return db->n > 0 ? 0 : -1;
}

void RomId_Free(RomIdDb *db)
{
    if (!db) return;
    free(db->e);
    free(db->blob);
    memset(db, 0, sizeof(*db));
}

/* GameCube disc ID: plain ISO/GCM, CISO (data at 0x8000), WIA/RVZ (disc
 * header copy at 0x58). GCZ / other containers are not read. */
static int RomId_GcSerial(FILE *f, char *dst)
{
    unsigned char h[0x60];
    long off = -1;
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) return 0;
    if (memcmp(h, "CISO", 4) == 0) off = 0x8000;
    else if ((memcmp(h, "RVZ", 3) == 0 || memcmp(h, "WIA", 3) == 0) && h[3] == 1) off = 0x58;
    else if (h[0x1C] == 0xC2 && h[0x1D] == 0x33 && h[0x1E] == 0x9F && h[0x1F] == 0x3D) off = 0;
    if (off < 0) return 0;
    if (off > 0) {
        if (fseek(f, off, SEEK_SET) != 0 || fread(h, 1, 6, f) != 6) return 0;
    }
    for (int i = 0; i < 4; i++) {
        char c = (char)h[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
        dst[i] = c;
    }
    dst[4] = '\0';
    return 1;
}

int RomId_Keys(const char *sysId, const char *path, RomIdKeys *k)
{
    enum { CHUNK = 1 << 20 };
    FILE *f;
    long size;
    unsigned char head[16];
    unsigned char *buf;
    size_t skip = 0, got, pos = 0;
    int swap = 0;   /* N64: 1 = .v64 (16-bit swapped), 2 = .n64 (32-bit swapped) */
    uint32_t whole = 0, rest = 0, norm = 0;
    if (!k) return 0;
    memset(k, 0, sizeof(*k));
    if (!sysId || !path || !(f = fopen(path, "rb"))) return 0;
    if (strcmp(sysId, "gamecube") == 0) {
        int ok = RomId_GcSerial(f, k->serial);
        fclose(f);
        return ok;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) <= 0 || size > (128L << 20)
        || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    got = fread(head, 1, sizeof(head), f);
    rewind(f);
    if (strcmp(sysId, "nes") == 0 && got == 16 && size > 16
        && (memcmp(head, "NES\x1a", 4) == 0 || memcmp(head, "FDS\x1a", 4) == 0))
        skip = 16;
    else if (strcmp(sysId, "snes") == 0 && size % 1024 == 512)
        skip = 512;
    else if (strcmp(sysId, "n64") == 0 && got >= 4) {
        if (head[0] == 0x37 && head[1] == 0x80) swap = 1;
        else if (head[0] == 0x40 && head[1] == 0x12) swap = 2;
    }
    buf = (unsigned char *)malloc(CHUNK);
    if (!buf) { fclose(f); return k->ncrc; }
    while ((got = fread(buf, 1, CHUNK, f)) > 0) {
        whole = RomId_Crc32(whole, buf, got);
        if (skip && pos + got > skip) {
            size_t from = pos >= skip ? 0 : skip - pos;
            rest = RomId_Crc32(rest, buf + from, got - from);
        }
        if (swap) {
            for (size_t i = 0; i + 3 < got; i += 4) {
                unsigned char a = buf[i], b = buf[i + 1], c = buf[i + 2], d = buf[i + 3];
                if (swap == 1) { buf[i] = b; buf[i + 1] = a; buf[i + 2] = d; buf[i + 3] = c; }
                else { buf[i] = d; buf[i + 1] = c; buf[i + 2] = b; buf[i + 3] = a; }
            }
            norm = RomId_Crc32(norm, buf, got);
        }
        if (pos == 0 && got >= 0x40 && strcmp(sysId, "n64") == 0 && buf[0] == 0x80) {
            char code[5];
            memcpy(code, buf + 0x3B, 4);
            code[4] = '\0';
            if (!RomId_GcCode(code, k->serial)) k->serial[0] = '\0';
        }
        pos += got;
    }
    free(buf);
    fclose(f);
    if (skip) k->crc[k->ncrc++] = rest;
    if (swap) k->crc[k->ncrc++] = norm;
    if (k->ncrc < 3) k->crc[k->ncrc++] = whole;
    return k->ncrc + (k->serial[0] != '\0');
}

static const char *RomId_Find(const RomIdDb *db, char kind, uint32_t crc, const char *serial)
{
    int lo = 0, hi = db->n;
    while (lo < hi) {   /* lower bound: the first DAT row with that key */
        int mid = (lo + hi) / 2;
        const RomIdEntry *e = &db->e[mid];
        int c = e->kind != kind ? (e->kind < kind ? -1 : 1)
            : kind == 'C' ? (e->crc < crc ? -1 : e->crc > crc)
            : strcmp(e->serial, serial);
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo < db->n && db->e[lo].kind == kind
        && (kind == 'C' ? db->e[lo].crc == crc : strcmp(db->e[lo].serial, serial) == 0))
        return db->e[lo].name;
    return NULL;
}

/* Exact dump (CRC) first; the header game code also names hacks and
 * over-dumps of the same game. */
const char *RomId_Lookup(const RomIdDb *db, const RomIdKeys *k)
{
    const char *hit;
    if (!db || !k || db->n <= 0) return NULL;
    for (int i = 0; i < k->ncrc; i++)
        if ((hit = RomId_Find(db, 'C', k->crc[i], NULL)) != NULL) return hit;
    return k->serial[0] ? RomId_Find(db, 'S', 0, k->serial) : NULL;
}

const char *RomId_Identify(const RomIdDb *db, const char *sysId, const char *path)
{
    RomIdKeys k;
    if (!db || db->n <= 0 || !RomId_Keys(sysId, path, &k)) return NULL;
    return RomId_Lookup(db, &k);
}

const char *RomId_PickCover(const char *id, const char *title, const char *catalog,
                            const char **names, int count, int *byId)
{
    if (byId) *byId = 0;
    if (id && id[0]) {
        char want[600], base[512];
        const char *hit = NULL;
        size_t o = 0;
        /* libretro-thumbnails writes &*\/:`<>?\|" as _ */
        for (const char *s = id; *s && o + 5 < sizeof(want); s++)
            want[o++] = strchr("&*/:`<>?\\|\"", *s) ? '_' : *s;
        memcpy(want + o, ".png", 5);
        for (int i = 0; i < count && !hit; i++)
            if (names[i] && strcmp(names[i], want) == 0) hit = names[i];
        if (!hit) {
            /* no art for that exact dump: same game, another region / revision */
            snprintf(base, sizeof(base), "%.*s", (int)strcspn(id, "("), id);
            o = strlen(base);
            while (o > 0 && base[o - 1] == ' ') base[--o] = '\0';
            if (base[0]) hit = Scrape_MatchLoose(base, names, count);
        }
        if (hit) {
            if (byId) *byId = 1;
            return hit;
        }
    }
    return Scrape_MatchLooseCatalog(title ? title : "", catalog, names, count);
}

void RomId_DestPath(const char *sysId, const char *title, char *dst, size_t n)
{
    char slug[196];
    if (!dst || n == 0) return;
    dst[0] = '\0';
    SysList_Slug(title, slug, sizeof(slug));
    if (!slug[0] || !sysId) return;
    snprintf(dst, n, "assets/images/systems/%s/%s.png", sysId, slug);
}

#endif /* ROMID_IMPLEMENTATION_ONCE */
#endif /* ROMID_IMPLEMENTATION */
