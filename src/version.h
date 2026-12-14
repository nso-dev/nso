#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* version.h - group catalog / ROM / wiki titles into one game with versions.
 * Pure C, no raylib. Unit-tested in version_test.c.
 *
 * Grouping key: a normalized base title after stripping No-Intro region,
 * revision, dump, and generic hack/patch tags, plus per-system patch tags.
 * SNES tags (FastRom, SA-1, FastRom + SA-1, …) live in that system's table;
 * other systems have their own tables (empty unless a tag is well known)
 * and otherwise fall back to generic region / revision / named-hack override.
 *
 * A catalog row may set GameEntry.group and GameEntry.version to force the
 * group and the version label (named hacks or odd titles). */
#ifndef NSO_VERSION_H
#define NSO_VERSION_H

#include <stdbool.h>
#include <stddef.h>

#ifndef VERSION_NAME
#define VERSION_NAME 160
#endif

typedef struct {
    char base[VERSION_NAME];   /* display base title (punctuation kept) */
    char key[VERSION_NAME];    /* lowercase grouping key */
    char label[VERSION_NAME];  /* "USA", "USA · FastRom + SA-1", hack name */
    char region[VERSION_NAME];           /* canonical region, or empty */
    char patch[80];            /* canonical patch string, or empty */
    bool hack;                 /* (Hack) / [h] / named hack */
    bool patched;              /* generic patch / system patch / hack */
} VersionInfo;

/* Patch-tag table for `sysId` ("snes", "nes", …). Count 0 if none / unknown. */
const char *const *Version_Tags(const char *sysId, int *count);

/* Parse a catalog title and optional ROM path. Overrides force group / label
 * when non-empty. `sysId` selects the per-system tag table. */
void Version_Parse(const char *title, const char *rom, const char *sysId,
                   const char *groupOverride, const char *labelOverride,
                   VersionInfo *out);

/* True when the version is a USA (or USA, …) release. */
bool Version_IsUsa(const VersionInfo *v);
/* True when there is no patch, hack, or generic "patched" tag. */
bool Version_IsUnpatched(const VersionInfo *v);

/* Index of the preferred version: a saved label only if that member is
 * playable, else playable, then stock dumps before hacks/mods, then
 * USA > World > Europe > Japan, then unpatched, then stable order. */
int Version_Prefer(const VersionInfo *v, const bool *playable, int n,
                   const char *savedLabel);

/* "Title (USA)", "Title (Japan) [Hack]" — title plus tags from the file. */
void Version_FormatDisplay(const char *title, const VersionInfo *v,
                           char *dst, size_t n);

/* config/versions-<id>.txt helpers: each line is "groupTitle<TAB>file"
 * (the exact ROM file name). Older files stored a version label instead. */
const char *Version_SelGet(const char *text, const char *groupTitle, const char *groupKey);
int Version_SelSet(const char *text, const char *groupTitle, const char *label,
                   char *out, size_t n);
/* Copy a label returned by Version_SelGet (stops at the end of the field). */
void Version_SelLabelCopy(const char *p, char *dst, size_t n);


/* User ROM tree is <NSO>/roms/<System>/ (loose files or one folder per game). */
#ifndef VERSION_ROM_ROOT
#define VERSION_ROM_ROOT "roms"
#endif

bool Version_IsRomExt(const char *name);
bool Version_IsPatchExt(const char *name);
void Version_FileName(const char *path, char *dst, size_t n);
void Version_FileStem(const char *path, char *dst, size_t n);
void Version_PrettifyFolder(const char *folder, char *dst, size_t n);

typedef struct {
    char folder[256]; /* empty = loose file in the system dir */
    char name[256];
    char rel[768];             /* roms/<System>/[folder/]file */
    int isPatch;
} VersionScanItem;

/* Read-only listing of loose files and one level of per-game folders.
 * sysFolder is "SNES", "NES", ...  Returns the number of items written. */
int Version_ScanDir(const char *absSysDir, const char *sysFolder,
                    VersionScanItem *out, int cap);


#endif /* NSO_VERSION_H */

#ifdef VERSION_IMPLEMENTATION
#ifndef VERSION_IMPLEMENTATION_ONCE
#define VERSION_IMPLEMENTATION_ONCE

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "order.h"

/* ---- per-system patch-tag tables (longer forms first) ---- */

static const char *const VersionTags_snes[] = {
    "FastRom + SA-1",
    "FastROM + SA-1",
    "FastRom+SA-1",
    "FastROM+SA-1",
    "FastRom",
    "FastROM",
    "SA-1",
    "SA1",
    "MSU-1",
    "MSU1",
};

const char *const *Version_Tags(const char *sysId, int *count)
{
    static const char *const empty[] = { NULL };
    if (sysId && strcmp(sysId, "snes") == 0) {
        if (count) *count = (int)(sizeof(VersionTags_snes) / sizeof(VersionTags_snes[0]));
        return VersionTags_snes;
    }
    (void)empty;
    if (count) *count = 0;
    return empty;
}

/* Collapse spaces and trim in place. */
static void Version_CleanSpaces(char *s)
{
    char *d, *src;
    int sp;
    if (!s) return;
    src = s;
    while (*src && isspace((unsigned char)*src)) src++;
    d = s;
    sp = 0;
    for (; *src; src++) {
        if (isspace((unsigned char)*src)) { sp = 1; continue; }
        if (sp && d > s) *d++ = ' ';
        *d++ = *src;
        sp = 0;
    }
    *d = '\0';
}

static void Version_MakeKey(const char *base, char *dst, size_t n)
{
    size_t u = 0;
    int sp = 1;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!base) return;
    for (const char *p = base; *p && u + 1 < n; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c)) {
            if (sp && u > 0) dst[u++] = ' ';
            if (u + 1 >= n) break;
            dst[u++] = (char)tolower(c);
            sp = 0;
        } else {
            sp = 1;
        }
    }
    dst[u] = '\0';
}

static void Version_Copy(char *dst, size_t n, const char *s)
{
    size_t len;
    if (!dst || n == 0) return;
    if (!s) { dst[0] = '\0'; return; }
    len = strlen(s);
    if (len >= n) len = n - 1;
    memcpy(dst, s, len);
    dst[len] = '\0';
}

static void Version_AppendText(char *dst, size_t n, const char *s)
{
    size_t used = 0, len;
    if (!dst || n == 0 || !s) return;
    while (used < n && dst[used]) used++;
    if (used == n) {
        dst[n - 1] = '\0';
        used = n - 1;
    }
    len = strlen(s);
    if (len > n - used - 1) len = n - used - 1;
    memcpy(dst + used, s, len);
    dst[used + len] = '\0';
}

static int Version_EqFold(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) return 0;
    }
    return *a == '\0' && *b == '\0';
}

/* Lowercase, drop spaces, '+', and '-'. Used only to match known tags. */
static void Version_TagFold(const char *s, char *dst, size_t n)
{
    size_t u = 0;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!s) return;
    for (; *s && u + 1 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == ' ' || c == '+' || c == '-' || c == '_' || c == '.') continue;
        if (!isalnum(c)) continue;
        dst[u++] = (char)tolower(c);
    }
    dst[u] = '\0';
}

static bool Version_IsLangCode(const char *s, size_t n)
{
    static const char *const codes[] = {
        "en", "fr", "de", "es", "it", "ja", "jp", "nl", "pt", "sv", "no", "da",
        "fi", "zh", "ko", "pl", "ru", "enfr", /* not used as 4 */
    };
    char buf[8];
    if (n == 0 || n > 3) return false;
    for (size_t i = 0; i < n; i++) buf[i] = (char)tolower((unsigned char)s[i]);
    buf[n] = '\0';
    /* "jp" as a lone language-ish code is treated as Japan in region; not here. */
    if (strcmp(buf, "jp") == 0 || strcmp(buf, "ja") == 0) {
        /* "Ja" is language; "JP" as a 2-letter all-caps region is handled elsewhere.
         * Both Ja and JP appear as language and region. Prefer language only in
         * a comma list; a lone "JP" / "J" is a region. */
        return n == 2 && (buf[0] == 'j' && buf[1] == 'a');
    }
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++)
        if (strcmp(buf, codes[i]) == 0) return true;
    return false;
}

static bool Version_IsLangTag(const char *s)
{
    const char *p = s;
    int parts = 0;
    if (!s || !s[0]) return false;
    while (*p) {
        const char *a;
        size_t n;
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        a = p;
        while (*p && *p != ',') p++;
        n = (size_t)(p - a);
        while (n && a[n - 1] == ' ') n--;
        if (!Version_IsLangCode(a, n)) return false;
        parts++;
    }
    return parts > 0;
}

static const struct { const char *in; const char *out; } VersionRegions[] = {
    { "usa", "USA" }, { "us", "USA" }, { "u", "USA" },
    { "america", "USA" }, { "na", "USA" },
    { "japan", "Japan" }, { "jpn", "Japan" }, { "jp", "Japan" }, { "j", "Japan" },
    { "europe", "Europe" }, { "eur", "Europe" }, { "eu", "Europe" }, { "e", "Europe" },
    { "world", "World" }, { "w", "World" },
    { "germany", "Germany" }, { "ger", "Germany" }, { "de", "Germany" },
    { "france", "France" }, { "fra", "France" },
    { "spain", "Spain" }, { "spa", "Spain" },
    { "italy", "Italy" }, { "ita", "Italy" },
    { "uk", "UK" }, { "gb", "UK" }, { "england", "UK" }, { "britain", "UK" },
    { "australia", "Australia" }, { "aus", "Australia" }, { "au", "Australia" },
    { "korea", "Korea" }, { "kor", "Korea" }, { "kr", "Korea" },
    { "china", "China" }, { "chn", "China" }, { "cn", "China" },
    { "brazil", "Brazil" }, { "bra", "Brazil" }, { "br", "Brazil" },
    { "canada", "Canada" }, { "can", "Canada" }, { "ca", "Canada" },
    { "taiwan", "Taiwan" }, { "tw", "Taiwan" },
    { "asia", "Asia" }, { "as", "Asia" },
    { "netherlands", "Netherlands" }, { "holland", "Netherlands" },
    { "sweden", "Sweden" },
    { "ue", "USA, Europe" }, { "ju", "Japan, USA" }, { "je", "Japan, Europe" },
};

static bool Version_OneRegion(const char *s, size_t n, char *dst, size_t cap)
{
    char buf[64];
    if (n == 0 || n >= sizeof(buf)) return false;
    for (size_t i = 0; i < n; i++) buf[i] = (char)tolower((unsigned char)s[i]);
    buf[n] = '\0';
    Version_CleanSpaces(buf);
    for (size_t i = 0; i < sizeof(VersionRegions) / sizeof(VersionRegions[0]); i++) {
        if (strcmp(buf, VersionRegions[i].in) == 0) {
            Version_Copy(dst, cap, VersionRegions[i].out);
            return true;
        }
    }
    return false;
}

/* A region tag, or a comma list of regions (optionally mixed with langs). */
static bool Version_IsRegionTag(const char *s, char *dst, size_t cap)
{
    const char *p;
    char acc[64];
    int got = 0;
    if (!s || !s[0]) return false;
    if (Version_IsLangTag(s)) return false;
    acc[0] = '\0';
    p = s;
    while (*p) {
        const char *a;
        size_t n;
        char one[32];
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        a = p;
        while (*p && *p != ',') p++;
        n = (size_t)(p - a);
        while (n && a[n - 1] == ' ') n--;
        if (Version_IsLangCode(a, n)) continue;
        if (!Version_OneRegion(a, n, one, sizeof(one))) return false;
        if (got) {
            size_t used = strlen(acc);
            snprintf(acc + used, sizeof(acc) - used, ", %s", one);
        } else {
            Version_Copy(acc, sizeof(acc), one);
        }
        got++;
    }
    if (!got) return false;
    Version_Copy(dst, cap, acc);
    return true;
}

static bool Version_IsRevTag(const char *s, char *dst, size_t cap)
{
    const char *p = s;
    char body[32];
    if (!s || !s[0]) return false;
    if (Version_EqFold(s, "rev") ) return false;
    if ((p[0] == 'v' || p[0] == 'V') && isdigit((unsigned char)p[1])) {
        snprintf(dst, cap, "Rev %s", p + 1);
        return true;
    }
    if (strncmp(s, "Rev", 3) == 0 || strncmp(s, "REV", 3) == 0 || strncmp(s, "rev", 3) == 0) {
        p = s + 3;
        if (*p == '.' || *p == '-' || *p == ' ') p++;
        if (!*p) return false;
        Version_Copy(body, sizeof(body), p);
        Version_CleanSpaces(body);
        if (!body[0]) return false;
        snprintf(dst, cap, "Rev %s", body);
        return true;
    }
    if (strncmp(s, "Ver", 3) == 0 || strncmp(s, "VER", 3) == 0 || strncmp(s, "ver", 3) == 0) {
        p = s + 3;
        if (*p == 's' || *p == 'S') { /* Version */
            if (p[1] == 'i' || p[1] == 'I') p += 4;
            else p++;
        }
        if (*p == '.' || *p == '-' || *p == ' ') p++;
        if (!*p || !isdigit((unsigned char)*p)) return false;
        snprintf(dst, cap, "Rev %s", p);
        return true;
    }
    return false;
}

static bool Version_IsDumpTag(const char *s)
{
    char c;
    const char *p;
    if (!s || !s[0]) return false;
    if (strcmp(s, "!") == 0) return true;
    c = (char)tolower((unsigned char)s[0]);
    p = s + 1;
    if (c == 'b' || c == 'f' || c == 'o' || c == 'a' || c == 'p' || c == 't') {
        if (*p == '\0') return true;
        if (c == 't' && (*p == '+' || *p == '-')) return true; /* T+Eng */
        while (isdigit((unsigned char)*p)) p++;
        return *p == '\0';
    }
    return false;
}

static bool Version_StartsFold(const char *s, const char *pref)
{
    if (!s || !pref) return false;
    while (*s && *pref) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*pref)) return false;
        s++;
        pref++;
    }
    return *pref == '\0';
}

static bool Version_IsDiscTag(const char *s)
{
    const char *p = s;
    if (!s) return false;
    if (Version_StartsFold(s, "disc")) p = s + 4;
    else if (Version_StartsFold(s, "disk")) p = s + 4;
    else return false;
    if (*p == ' ' || *p == '-' || *p == '.') p++;
    return *p != '\0'; /* Disc 1, Disk 2 of 2, … */
}

static bool Version_IsGenericPatch(const char *s, char *dst, size_t cap)
{
    if (!s || !s[0]) return false;
    if (Version_EqFold(s, "patched") || Version_EqFold(s, "patch")
        || Version_EqFold(s, "fix") || Version_EqFold(s, "fixed")) {
        Version_Copy(dst, cap, "patched");
        return true;
    }
    if (Version_EqFold(s, "hack") || (s[0] == 'h' || s[0] == 'H') ) {
        const char *p = s + 1;
        if (Version_EqFold(s, "hack")) {
            Version_Copy(dst, cap, "Hack");
            return true;
        }
        /* [h], [h1], [h2] */
        if ((s[0] == 'h' || s[0] == 'H') && (s[1] == '\0' || isdigit((unsigned char)s[1]))) {
            while (isdigit((unsigned char)*p)) p++;
            if (*p == '\0') {
                Version_Copy(dst, cap, "Hack");
                return true;
            }
        }
    }
    return false;
}

static bool Version_IsRerelease(const char *s, char *dst, size_t cap)
{
    char f[80];
    if (!s) return false;
    Version_TagFold(s, f, sizeof(f));
    if (strcmp(f, "vc") == 0 || strcmp(f, "virtualconsole") == 0
        || strcmp(f, "wiivirtualconsole") == 0
        || strcmp(f, "wiiuvirtualconsole") == 0) {
        Version_Copy(dst, cap, "Virtual Console");
        return true;
    }
    if (strcmp(f, "switchonline") == 0 || strcmp(f, "nintendoswitchonline") == 0
        || strcmp(f, "nso") == 0) {
        Version_Copy(dst, cap, "Switch Online");
        return true;
    }
    if (strstr(f, "classicmini") || strcmp(f, "snesclassic") == 0
        || strcmp(f, "classic") == 0) {
        Version_Copy(dst, cap, "Classic Mini");
        return true;
    }
    return false;
}

static bool Version_IsBeta(const char *s, char *dst, size_t cap)
{
    if (!s) return false;
    if (Version_EqFold(s, "beta") || Version_EqFold(s, "alpha")
        || Version_EqFold(s, "proto") || Version_EqFold(s, "prototype")
        || Version_EqFold(s, "sample") || Version_EqFold(s, "demo")
        || Version_EqFold(s, "promo") || Version_EqFold(s, "prerelease")
        || Version_EqFold(s, "pre-release") || Version_EqFold(s, "unl")
        || Version_EqFold(s, "unlicensed") || Version_EqFold(s, "pirate")) {
        /* Canonical: first letter upper, rest as given for short tokens. */
        if (Version_EqFold(s, "unl") || Version_EqFold(s, "unlicensed"))
            Version_Copy(dst, cap, "Unl");
        else if (Version_EqFold(s, "proto") || Version_EqFold(s, "prototype"))
            Version_Copy(dst, cap, "Proto");
        else if (Version_EqFold(s, "pre-release") || Version_EqFold(s, "prerelease"))
            Version_Copy(dst, cap, "Pre-Release");
        else {
            char buf[40];
            Version_Copy(buf, sizeof(buf), s);
            buf[0] = (char)toupper((unsigned char)buf[0]);
            Version_Copy(dst, cap, buf);
        }
        return true;
    }
    return false;
}

/* Longest matching system tag; writes canonical spelling. */
static bool Version_MatchSysTag(const char *s, const char *sysId, char *dst, size_t cap)
{
    int n = 0;
    const char *const *tags = Version_Tags(sysId, &n);
    char want[80], have[80];
    int best = -1;
    size_t bestLen = 0;
    if (!s || !tags || n <= 0) return false;
    Version_TagFold(s, want, sizeof(want));
    if (!want[0]) return false;
    for (int i = 0; i < n; i++) {
        Version_TagFold(tags[i], have, sizeof(have));
        if (strcmp(want, have) == 0 && strlen(have) > bestLen) {
            best = i;
            bestLen = strlen(have);
        }
    }
    if (best < 0) return false;
    /* Canonical spellings for SNES. */
    Version_TagFold(tags[best], have, sizeof(have));
    if (strcmp(have, "fastromsa1") == 0) Version_Copy(dst, cap, "FastRom + SA-1");
    else if (strcmp(have, "fastrom") == 0) Version_Copy(dst, cap, "FastRom");
    else if (strcmp(have, "sa1") == 0) Version_Copy(dst, cap, "SA-1");
    else if (strcmp(have, "msu1") == 0) Version_Copy(dst, cap, "MSU-1");
    else Version_Copy(dst, cap, tags[best]);
    return true;
}

static void Version_Join(char *dst, size_t n, const char *a, const char *sep, const char *b)
{
    size_t used = 0, la, ls, lb;
    if (!dst || n == 0) return;
    if (!a || !a[0]) { Version_Copy(dst, n, b ? b : ""); return; }
    if (!b || !b[0]) { Version_Copy(dst, n, a); return; }
    la = strlen(a); ls = sep ? strlen(sep) : 0; lb = strlen(b);
    if (la >= n) { Version_Copy(dst, n, a); return; }
    memcpy(dst, a, la); used = la;
    if (used + ls >= n) { dst[used] = '\0'; return; }
    if (ls) { memcpy(dst + used, sep, ls); used += ls; }
    if (used + lb >= n) lb = n - used - 1;
    memcpy(dst + used, b, lb); used += lb;
    dst[used] = '\0';
}

static void Version_AddPart(char *dst, size_t n, const char *part)
{
    char tmp[VERSION_NAME];
    if (!part || !part[0]) return;
    if (dst[0] && strstr(dst, part)) return;
    Version_Join(tmp, sizeof(tmp), dst, " · ", part);
    Version_Copy(dst, n, tmp);
}

static void Version_AddRegion(char *dst, size_t n, const char *part)
{
    char tmp[VERSION_NAME];
    if (!part || !part[0]) return;
    if (dst[0] && strstr(dst, part)) return;
    Version_Join(tmp, sizeof(tmp), dst, ", ", part);
    Version_Copy(dst, n, tmp);
}

static void Version_StripExt(char *s)
{
    static const char *const ext[] = {
        ".sfc", ".smc", ".fig", ".swc", ".snes", ".nes", ".unf", ".fds",
        ".n64", ".z64", ".v64", ".rom", ".iso", ".gcm", ".gcz", ".ciso",
        ".rvz", ".wbfs", ".wad", ".md", ".gen", ".smd", ".bin", ".32x",
        ".cue", ".chd", ".zip", ".7z", ".gz", ".rar", ".gba", ".gb", ".gbc"
    };
    size_t n = s ? strlen(s) : 0;
    if (!s || n < 3) return;
    for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
        size_t e = strlen(ext[i]);
        if (n > e && Version_EqFold(s + n - e, ext[i])) {
            s[n - e] = '\0';
            return;
        }
    }
}

static const char *Version_Basename(const char *path, char *dst, size_t n)
{
    const char *s = path, *slash;
    if (!path || !dst || n == 0) return NULL;
    slash = strrchr(path, '/');
    if (!slash) slash = strrchr(path, '\\');
    s = slash ? slash + 1 : path;
    Version_Copy(dst, n, s);
    Version_StripExt(dst);
    return dst;
}

typedef struct {
    char region[VERSION_NAME];
    char rev[80];
    char patch[80];
    char extra[80];
    char rere[40];
    char beta[32];
    char hackName[VERSION_NAME];
    bool hack;
    bool patched;
} VersionBits;

static void Version_FoldPatches(char *patch, size_t n)
{
    /* If both FastRom and SA-1 were collected, show the combo. */
    char f[80];
    int hasF = 0, hasS = 0, hasC = 0;
    if (!patch || !patch[0]) return;
    Version_TagFold(patch, f, sizeof(f));
    if (strstr(f, "fastromsa1")) hasC = 1;
    if (strstr(f, "fastrom")) hasF = 1;
    if (strstr(f, "sa1")) hasS = 1;
    if (hasC || (hasF && hasS)) Version_Copy(patch, n, "FastRom + SA-1");
}

static bool Version_Classify(const char *tag, const char *sysId, VersionBits *b)
{
    char canon[80];
    if (!tag || !tag[0] || !b) return false;
    if (Version_IsDiscTag(tag)) return false;          /* keep in base */
    if (Version_IsDumpTag(tag)) return true;           /* drop */
    if (Version_IsLangTag(tag)) return true;           /* drop */
    if (Version_IsRegionTag(tag, canon, sizeof(canon))) {
        Version_AddRegion(b->region, sizeof(b->region), canon);
        return true;
    }
    if (Version_IsRevTag(tag, canon, sizeof(canon))) {
        if (!b->rev[0]) Version_Copy(b->rev, sizeof(b->rev), canon);
        return true;
    }
    if (Version_MatchSysTag(tag, sysId, canon, sizeof(canon))) {
        Version_AddPart(b->patch, sizeof(b->patch), canon);
        Version_FoldPatches(b->patch, sizeof(b->patch));
        b->patched = true;
        return true;
    }
    if (Version_IsGenericPatch(tag, canon, sizeof(canon))) {
        if (strcmp(canon, "Hack") == 0) b->hack = true;
        else {
            b->patched = true;
            if (!b->extra[0]) Version_Copy(b->extra, sizeof(b->extra), canon);
        }
        return true;
    }
    if (Version_IsRerelease(tag, canon, sizeof(canon))) {
        if (!b->rere[0]) Version_Copy(b->rere, sizeof(b->rere), canon);
        return true;
    }
    if (Version_IsBeta(tag, canon, sizeof(canon))) {
        if (!b->beta[0]) Version_Copy(b->beta, sizeof(b->beta), canon);
        return true;
    }
    return false;
}

/* After (Hack), an unknown parenthetical is the hack's name. */
static bool Version_TakeHackName(const char *tag, VersionBits *b)
{
    if (!tag || !tag[0] || !b || !b->hack) return false;
    if (b->hackName[0]) return false;
    if (Version_IsDiscTag(tag) || Version_IsDumpTag(tag) || Version_IsLangTag(tag))
        return false;
    Version_Copy(b->hackName, sizeof(b->hackName), tag);
    Version_CleanSpaces(b->hackName);
    return b->hackName[0] != '\0';
}

static bool Version_TakeTrailingBracket(char *s, char *tag, size_t n)
{
    size_t len;
    char close, open;
    int depth;
    size_t i, start;
    Version_CleanSpaces(s);
    len = strlen(s);
    if (len < 3) return false;
    close = s[len - 1];
    if (close == ')') open = '(';
    else if (close == ']') open = '[';
    else return false;
    depth = 1;
    i = len - 1;
    while (i-- > 0) {
        if (s[i] == close) depth++;
        else if (s[i] == open) {
            depth--;
            if (depth == 0) break;
        }
    }
    if (s[i] != open || depth != 0) return false;
    start = i;
    /* copy inner */
    if (len - start - 2 >= n) return false;
    memcpy(tag, s + start + 1, len - start - 2);
    tag[len - start - 2] = '\0';
    Version_CleanSpaces(tag);
    s[start] = '\0';
    Version_CleanSpaces(s);
    return tag[0] != '\0';
}

static bool Version_TakeTrailingSys(char *s, const char *sysId, char *tag, size_t n)
{
    int nTags = 0;
    const char *const *tags = Version_Tags(sysId, &nTags);
    size_t len;
    int best = -1;
    size_t bestLen = 0;
    if (!s || !tags || nTags <= 0) return false;
    Version_CleanSpaces(s);
    len = strlen(s);
    if (!len) return false;
    for (int i = 0; i < nTags; i++) {
        char foldT[80], suf[160];
        size_t tl, k, start;
        Version_TagFold(tags[i], foldT, sizeof(foldT));
        tl = strlen(tags[i]);
        if (tl == 0 || tl > len) continue;
        /* Compare a suffix of s, allowing loose punctuation in the tag. */
        /* Walk back from end, folding as we go, until fold matches or fails. */
        k = len;
        {
            char acc[160];
            size_t u = 0;
            int found = 0;
            while (k > 0) {
                unsigned char c = (unsigned char)s[k - 1];
                k--;
                if (c == ' ' || c == '+' || c == '-' || c == '_' || c == '.') continue;
                if (!isalnum(c)) break;
                if (u + 1 >= sizeof(acc)) break;
                memmove(acc + 1, acc, u);
                acc[0] = (char)tolower(c);
                u++;
                acc[u] = '\0';
                if (strcmp(acc, foldT) == 0) { found = 1; break; }
                if (u > strlen(foldT)) break;
            }
            if (!found) continue;
            start = k; /* first char of the matched tag (after walking into it) */
            /* must be at start or preceded by space / dash */
            while (start > 0 && (s[start] == ' ' || s[start] == '+' || s[start] == '-'
                                 || s[start] == '_' || s[start] == '.'))
                start++; /* this is wrong; k already points at last unconsumed */
            /* k is the index of the first character consumed of the tag. */
            start = k;
            if (start > 0 && !isspace((unsigned char)s[start - 1])
                && s[start - 1] != '-' && s[start - 1] != '(' && s[start - 1] != '[')
                continue;
            if (strlen(foldT) > bestLen) {
                best = i;
                bestLen = strlen(foldT);
                (void)suf;
            }
        }
    }
    if (best < 0) return false;
    /* Recompute start for the winner and cut. */
    {
        char foldT[80], acc[160];
        size_t u = 0, k = len, start;
        int found = 0;
        Version_TagFold(tags[best], foldT, sizeof(foldT));
        while (k > 0) {
            unsigned char c = (unsigned char)s[k - 1];
            k--;
            if (c == ' ' || c == '+' || c == '-' || c == '_' || c == '.') continue;
            if (!isalnum(c)) break;
            if (u + 1 >= sizeof(acc)) break;
            memmove(acc + 1, acc, u);
            acc[0] = (char)tolower(c);
            u++;
            acc[u] = '\0';
            if (strcmp(acc, foldT) == 0) { found = 1; break; }
        }
        if (!found) return false;
        start = k;
        /* drop a separating space/dash before the tag */
        while (start > 0 && (s[start - 1] == ' ' || s[start - 1] == '-')) start--;
        if (tag && n) Version_Copy(tag, n, tags[best]);
        s[start] = '\0';
        Version_CleanSpaces(s);
        return true;
    }
}

static void Version_ParseOne(const char *src, const char *sysId, char *base, size_t baseN,
                             VersionBits *bits)
{
    char work[512];
    char keep[256];
    char tag[VERSION_NAME];
    int guard = 0;
    keep[0] = '\0';
    Version_Copy(work, sizeof(work), src ? src : "");
    Version_StripExt(work);
    Version_CleanSpaces(work);
    while (guard++ < 24) {
        size_t len = strlen(work);
        if (len >= 2 && (work[0] == '(' || work[0] == '[')) {
            char open = work[0], close = (open == '(') ? ')' : ']';
            char *end = strchr(work + 1, close);
            if (end && (end[1] == '\0' || end[1] == ' ' || end[1] == '(' || end[1] == '[')) {
                size_t inner = (size_t)(end - (work + 1));
                if (inner >= sizeof(tag)) break;
                memcpy(tag, work + 1, inner);
                tag[inner] = '\0';
                Version_CleanSpaces(tag);
                memmove(work, end + 1, strlen(end + 1) + 1);
                Version_CleanSpaces(work);
                if (Version_IsDiscTag(tag)) {
                    char tmp[512];
                    snprintf(tmp, sizeof(tmp), "(%s)", tag);
                    if (keep[0]) {
                        Version_AppendText(tmp, sizeof(tmp), " ");
                        Version_AppendText(tmp, sizeof(tmp), keep);
                    }
                    Version_Copy(keep, sizeof(keep), tmp);
                } else if (!Version_Classify(tag, sysId, bits) && !Version_TakeHackName(tag, bits)) {
                    if (tag[0] && !bits->hackName[0]) {
                        if (!bits->extra[0]) Version_Copy(bits->extra, sizeof(bits->extra), tag);
                        else Version_AddPart(bits->extra, sizeof(bits->extra), tag);
                    }
                }
                continue;
            }
        }
        if (Version_TakeTrailingBracket(work, tag, sizeof(tag))) {
            if (Version_IsDiscTag(tag)) {
                char tmp[256];
                snprintf(tmp, sizeof(tmp), "(%s)", tag);
                if (keep[0]) {
                    Version_AppendText(tmp, sizeof(tmp), " ");
                    Version_AppendText(tmp, sizeof(tmp), keep);
                }
                Version_Copy(keep, sizeof(keep), tmp);
            } else if (!Version_Classify(tag, sysId, bits) && !Version_TakeHackName(tag, bits)) {
                if (tag[0] && !bits->hackName[0]) {
                    if (!bits->extra[0]) Version_Copy(bits->extra, sizeof(bits->extra), tag);
                    else Version_AddPart(bits->extra, sizeof(bits->extra), tag);
                }
            }
            continue;
        }
        if (Version_TakeTrailingSys(work, sysId, tag, sizeof(tag))) {
            Version_Classify(tag, sysId, bits);
            continue;
        }
        break;
    }
    Version_CleanSpaces(work);
    {
        size_t n = strlen(work);
        while (n && (work[n - 1] == '-' || work[n - 1] == ':' || work[n - 1] == ','
                     || work[n - 1] == '/')) {
            work[--n] = '\0';
            Version_CleanSpaces(work);
            n = strlen(work);
        }
    }
    if (keep[0]) {
        char tmp[512];
        Version_Copy(tmp, sizeof(tmp), work);
        if (work[0]) Version_AppendText(tmp, sizeof(tmp), " ");
        Version_AppendText(tmp, sizeof(tmp), keep);
        Version_Copy(work, sizeof(work), tmp);
        Version_CleanSpaces(work);
    }
    /* (Hack) + leftover unclassified extra → hack name. */
    if (bits->hack && !bits->hackName[0] && bits->extra[0]) {
        Version_Copy(bits->hackName, sizeof(bits->hackName), bits->extra);
        bits->extra[0] = '\0';
    }
    Version_Copy(base, baseN, work);
    Version_CleanSpaces(base);
}

static void Version_BuildLabel(const VersionBits *b, const char *labelOverride,
                               char *dst, size_t n)
{
    if (labelOverride && labelOverride[0]) {
        Version_Copy(dst, n, labelOverride);
        return;
    }
    dst[0] = '\0';
    if (b->hackName[0]) {
        Version_Copy(dst, n, b->hackName);
        return;
    }
    Version_AddPart(dst, n, b->region);
    Version_AddPart(dst, n, b->rev);
    Version_AddPart(dst, n, b->rere);
    Version_AddPart(dst, n, b->beta);
    Version_AddPart(dst, n, b->patch);
    Version_AddPart(dst, n, b->extra);
    if (b->hack && !b->hackName[0]) Version_AddPart(dst, n, "Hack");
    if (!dst[0]) Version_Copy(dst, n, "Original");
}

void Version_Parse(const char *title, const char *rom, const char *sysId,
                   const char *groupOverride, const char *labelOverride,
                   VersionInfo *out)
{
    VersionBits bits;
    char baseT[VERSION_NAME], baseR[VERSION_NAME], romBase[256];
    VersionBits bitsR;
    if (!out) return;
    memset(out, 0, sizeof(*out));
    memset(&bits, 0, sizeof(bits));
    Version_ParseOne(title, sysId, baseT, sizeof(baseT), &bits);
    if (rom && rom[0] && Version_Basename(rom, romBase, sizeof(romBase)) && romBase[0]) {
        memset(&bitsR, 0, sizeof(bitsR));
        Version_ParseOne(romBase, sysId, baseR, sizeof(baseR), &bitsR);
        /* Merge tags from the ROM name; keep the title's base when present. */
        Version_AddRegion(bits.region, sizeof(bits.region), bitsR.region);
        if (!bits.rev[0]) Version_Copy(bits.rev, sizeof(bits.rev), bitsR.rev);
        Version_AddPart(bits.patch, sizeof(bits.patch), bitsR.patch);
        Version_FoldPatches(bits.patch, sizeof(bits.patch));
        Version_AddPart(bits.extra, sizeof(bits.extra), bitsR.extra);
        if (!bits.rere[0]) Version_Copy(bits.rere, sizeof(bits.rere), bitsR.rere);
        if (!bits.beta[0]) Version_Copy(bits.beta, sizeof(bits.beta), bitsR.beta);
        if (bitsR.hack) bits.hack = true;
        if (bitsR.patched) bits.patched = true;
        if (!bits.hackName[0]) Version_Copy(bits.hackName, sizeof(bits.hackName), bitsR.hackName);
        if (!baseT[0]) Version_Copy(baseT, sizeof(baseT), baseR);
    }
    if (groupOverride && groupOverride[0]) Version_Copy(out->base, sizeof(out->base), groupOverride);
    else Version_Copy(out->base, sizeof(out->base), baseT[0] ? baseT : (title ? title : ""));
    Version_MakeKey(out->base, out->key, sizeof(out->key));
    Version_BuildLabel(&bits, labelOverride, out->label, sizeof(out->label));
    Version_Copy(out->region, sizeof(out->region), bits.region);
    Version_Copy(out->patch, sizeof(out->patch), bits.patch);
    out->hack = bits.hack || bits.hackName[0];
    out->patched = bits.patched || bits.hack || (bits.patch[0] != '\0') || (bits.extra[0] != '\0');
}

bool Version_IsUsa(const VersionInfo *v)
{
    return v && v->region[0] && strstr(v->region, "USA") != NULL;
}

bool Version_IsUnpatched(const VersionInfo *v)
{
    return v && !v->patched && !v->hack && !v->patch[0];
}

static bool Version_IsHackOrMod(const VersionInfo *v)
{
    return v && v->hack;
}

/* USA > World > Europe > Japan > other. "USA, Europe" counts as USA. */
static int Version_RegionRank(const VersionInfo *v)
{
    if (!v || !v->region[0]) return 0;
    if (strstr(v->region, "USA")) return 4;
    if (strstr(v->region, "World")) return 3;
    if (strstr(v->region, "Europe")) return 2;
    if (strstr(v->region, "Japan")) return 1;
    return 0;
}

static void Version_AppendTag(char *dst, size_t n, char open, const char *s)
{
    size_t used, cap, i;
    if (!dst || n == 0 || !s || !s[0]) return;
    used = strlen(dst);
    if (used + 4 >= n) return;
    dst[used++] = ' ';
    dst[used++] = open;
    cap = n - 2; /* room for closer and NUL */
    for (i = 0; s[i] && used < cap; i++) dst[used++] = s[i];
    if (used < n - 1) dst[used++] = (open == '[' ? ']' : ')');
    dst[used] = '\0';
}

void Version_FormatDisplay(const char *title, const VersionInfo *v,
                           char *dst, size_t n)
{
    const char *t = (title && title[0]) ? title : (v && v->base[0] ? v->base : "");
    const char *p;
    Version_Copy(dst, n, t);
    if (!v || !v->label[0] || strcmp(v->label, "Original") == 0) return;
    /* Named hacks use the hack name as the whole label. */
    if (v->hack && strcmp(v->label, "Hack") != 0 && strstr(v->label, " · ") == NULL) {
        if (v->region[0]) Version_AppendTag(dst, n, '(', v->region);
        Version_AppendTag(dst, n, '[', v->label);
        return;
    }
    p = v->label;
    while (*p) {
        const char *sep = strstr(p, " · ");
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        char part[VERSION_NAME];
        int bracket;
        if (len >= sizeof(part)) len = sizeof(part) - 1;
        memcpy(part, p, len);
        part[len] = '\0';
        bracket = (strcmp(part, "Hack") == 0)
            || (part[0] == 'T' && (part[1] == '+' || part[1] == '-'));
        Version_AppendTag(dst, n, bracket ? '[' : '(', part);
        p = sep ? sep + 3 : p + len;
    }
}

int Version_Prefer(const VersionInfo *v, const bool *playable, int n,
                   const char *savedLabel)
{
    int best = 0;
    if (!v || n <= 0) return 0;
    if (savedLabel && savedLabel[0]) {
        for (int i = 0; i < n; i++) {
            if (strcmp(v[i].label, savedLabel) != 0) continue;
            if (playable && !playable[i]) break;
            return i;
        }
    }
    for (int i = 1; i < n; i++) {
        bool pI = playable ? playable[i] : false;
        bool pB = playable ? playable[best] : false;
        int rI, rB;
        if (pI != pB) { if (pI) best = i; continue; }
        if (Version_IsHackOrMod(&v[i]) != Version_IsHackOrMod(&v[best])) {
            if (!Version_IsHackOrMod(&v[i])) best = i;
            continue;
        }
        rI = Version_RegionRank(&v[i]);
        rB = Version_RegionRank(&v[best]);
        if (rI != rB) { if (rI > rB) best = i; continue; }
        if (Version_IsUnpatched(&v[i]) != Version_IsUnpatched(&v[best])) {
            if (Version_IsUnpatched(&v[i])) best = i;
            continue;
        }
    }
    return best;
}

const char *Version_SelGet(const char *text, const char *groupTitle, const char *groupKey)
{
    if (!text) return NULL;
    for (const char *p = text; p && *p; ) {
        const char *next, *tab;
        size_t len = Order_LineLen(p, &next);
        tab = NULL;
        for (size_t i = 0; i < len; i++) if (p[i] == '\t') { tab = p + i; break; }
        if (tab) {
            size_t gl = (size_t)(tab - p);
            const char *lab = tab + 1;
            if (groupTitle && strlen(groupTitle) == gl && strncmp(p, groupTitle, gl) == 0)
                return lab; /* until EOL; caller should copy — see below */
            if (groupKey && strlen(groupKey) == gl && strncmp(p, groupKey, gl) == 0)
                return lab;
            (void)lab;
        }
        p = next;
    }
    return NULL;
}

/* Version_SelGet returns a pointer into `text` that may run past the label
 * (it includes up to the next newline). Copy helpers use a bounded extract. */
static void Version_SelCopyLabel(const char *p, char *dst, size_t n)
{
    size_t len = 0;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!p) return;
    while (p[len] && p[len] != '\n' && p[len] != '\r' && p[len] != '\t') len++;
    if (len >= n) len = n - 1;
    memcpy(dst, p, len);
    dst[len] = '\0';
}

int Version_SelSet(const char *text, const char *groupTitle, const char *label,
                   char *out, size_t n)
{
    size_t used = 0;
    bool written = false;
    char *owned = NULL;
    const char *p;
    if (!out || n == 0) return -1;
    if (text && text >= out && text < out + n) {
        owned = (char *)malloc(strlen(text) + 1);
        if (!owned) { out[0] = '\0'; free(owned); return -1; }
        memcpy(owned, text, strlen(text) + 1);
        text = owned;
    }
    p = text ? text : "";
    out[0] = '\0';
    if (!groupTitle || !groupTitle[0] || !label || !label[0]) { free(owned); return 0; }
    while (p && *p) {
        const char *next, *tab;
        size_t len = Order_LineLen(p, &next);
        tab = NULL;
        for (size_t i = 0; i < len; i++) if (p[i] == '\t') { tab = p + i; break; }
        if (tab && (size_t)(tab - p) == strlen(groupTitle)
            && strncmp(p, groupTitle, (size_t)(tab - p)) == 0) {
            if (!written) {
                int w = snprintf(out + used, n - used, "%s\t%s\n", groupTitle, label);
                if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; free(owned); return -1; }
                used += (size_t)w;
                written = true;
            }
        } else if (len) {
            int w = snprintf(out + used, n - used, "%.*s\n", (int)len, p);
            if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; free(owned); return -1; }
            used += (size_t)w;
        }
        p = next;
    }
    if (!written) {
        int w = snprintf(out + used, n - used, "%s\t%s\n", groupTitle, label);
        if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; free(owned); return -1; }
    }
    free(owned);
    return 0;
}

/* Export label copy for callers that use Version_SelGet. */
void Version_SelLabelCopy(const char *p, char *dst, size_t n);
void Version_SelLabelCopy(const char *p, char *dst, size_t n)
{
    Version_SelCopyLabel(p, dst, n);
}


#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *Version_DotExt(const char *name)
{
    const char *base, *dot;
    if (!name || !name[0]) return NULL;
    base = strrchr(name, '/');
    base = base ? base + 1 : name;
    dot = strrchr(base, '.');
    return (dot && dot != base) ? dot : NULL;
}

bool Version_IsRomExt(const char *name)
{
    const char *e = Version_DotExt(name);
    static const char *const ext[] = {
        ".sfc", ".smc", ".swc", ".fig", ".nes", ".fds", ".unf", ".unif",
        ".gen", ".md", ".smd", ".32x", ".bin", ".z64", ".n64", ".v64",
        ".cue", ".chd", ".iso", ".gcm", NULL
    };
    if (!e) return false;
    for (int i = 0; ext[i]; i++) if (Version_StartsFold(e, ext[i]) && e[strlen(ext[i])] == '\0') return true;
    return false;
}

bool Version_IsPatchExt(const char *name)
{
    const char *e = Version_DotExt(name);
    if (!e) return false;
    return (Version_StartsFold(e, ".ips") && e[4] == '\0')
        || (Version_StartsFold(e, ".bps") && e[4] == '\0')
        || (Version_StartsFold(e, ".ups") && e[4] == '\0');
}

void Version_FileName(const char *path, char *dst, size_t n)
{
    const char *base;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!path || !path[0]) return;
    base = strrchr(path, '/');
    if (!base) base = strrchr(path, '\\');
    snprintf(dst, n, "%s", base ? base + 1 : path);
}

void Version_FileStem(const char *path, char *dst, size_t n)
{
    char *dot;
    Version_FileName(path, dst, n);
    if (!dst[0]) return;
    dot = strrchr(dst, '.');
    if (dot && dot != dst) *dot = '\0';
}

void Version_PrettifyFolder(const char *folder, char *dst, size_t n)
{
    char tmp[VERSION_NAME];
    size_t o = 0;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!folder) return;
    for (size_t i = 0; folder[i] && o + 2 < sizeof tmp; i++) {
        unsigned char c = (unsigned char)folder[i];
        unsigned char p = o ? (unsigned char)tmp[o - 1] : 0;
        if (c == '_' || c == '-') c = ' ';
        if (o && tmp[o - 1] != ' ') {
            if ((islower(p) && isupper(c))
                || (isalpha(p) && isdigit(c))
                || (isdigit(p) && isalpha(c)))
                tmp[o++] = ' ';
        }
        if (c == ' ' && (o == 0 || tmp[o - 1] == ' ')) continue;
        tmp[o++] = (char)c;
    }
    while (o && tmp[o - 1] == ' ') o--;
    tmp[o] = '\0';
    snprintf(dst, n, "%s", tmp);
}

static int Version_ScanPush(VersionScanItem *out, int cap, int n,
                            const char *folder, const char *name, const char *rel, int isPatch)
{
    if (!out || n < 0 || n >= cap) return n;
    memset(&out[n], 0, sizeof(out[n]));
    if (folder) snprintf(out[n].folder, sizeof(out[n].folder), "%s", folder);
    snprintf(out[n].name, sizeof(out[n].name), "%s", name ? name : "");
    snprintf(out[n].rel, sizeof(out[n].rel), "%s", rel ? rel : "");
    out[n].isPatch = isPatch;
    return n + 1;
}

int Version_ScanDir(const char *absSysDir, const char *sysFolder,
                    VersionScanItem *out, int cap)
{
    DIR *d;
    struct dirent *de;
    int n = 0;
    if (!absSysDir || !out || cap <= 0) return 0;
    if (!sysFolder) sysFolder = "";
    d = opendir(absSysDir);
    if (!d) return 0;
    while ((de = readdir(d)) != NULL && n < cap) {
        char child[4096];
        struct stat st;
        const char *name = de->d_name;
        if (!name[0] || name[0] == '.') continue;
        snprintf(child, sizeof(child), "%s/%s", absSysDir, name);
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            DIR *sub = opendir(child);
            struct dirent *se;
            if (!sub) continue;
            while ((se = readdir(sub)) != NULL && n < cap) {
                char rel[768], leaf[4352];
                struct stat st2;
                const char *fn = se->d_name;
                int patch, rom;
                if (!fn[0] || fn[0] == '.') continue;
                snprintf(leaf, sizeof(leaf), "%s/%s", child, fn);
                if (stat(leaf, &st2) != 0 || !S_ISREG(st2.st_mode)) continue;
                patch = Version_IsPatchExt(fn);
                rom = Version_IsRomExt(fn);
                if (!patch && !rom) continue;
                snprintf(rel, sizeof(rel), "%s/%s/%s/%s", VERSION_ROM_ROOT, sysFolder, name, fn);
                n = Version_ScanPush(out, cap, n, name, fn, rel, patch);
            }
            closedir(sub);
        } else if (S_ISREG(st.st_mode)) {
            char rel[768];
            int patch = Version_IsPatchExt(name);
            int rom = Version_IsRomExt(name);
            if (!patch && !rom) continue;
            snprintf(rel, sizeof(rel), "%s/%s/%s", VERSION_ROM_ROOT, sysFolder, name);
            n = Version_ScanPush(out, cap, n, "", name, rel, patch);
        }
    }
    closedir(d);
    return n;
}

#endif /* VERSION_IMPLEMENTATION_ONCE */
#endif /* VERSION_IMPLEMENTATION */
