/* portget.h - PC ports NSO gets ready from the Scraper's PC Ports tab.
 *
 * A port listed here is played inside NSO's window (embed.h). Binary ports download their checked
 * game release and NSO adapter. Build ports download a checked, source-only archive, then compile
 * locally against the user's verified ROM using an embedded recipe. The temporary source and build
 * are deleted after the outputs are installed under dir. The ROM is never copied into the NSO release.
 * The SMBR module embeds the user's ROM, so it no longer needs the original ROM path after building.
 * Pure C (file reads only); unit-tested in portget_test.c. */
#ifndef NSO_PORTGET_H
#define NSO_PORTGET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *repoDir;   /* nso_repos[].dir of the port (the Ports tab row) */
    const char *id;        /* asset name part */
    const char *dir;       /* NSO-relative install dir: systems/<system>/<id> */
    const char *file;      /* NSO's compatibility module in dir (= GameEntry dir/binary) */
    const char *gameUrl;   /* checked game release or pinned source archive URL */
    const char *gameSha256;/* lowercase hex of that tarball */
    const char *gameBin;   /* its program, relative to dir once unpacked */
    const char *romDir;    /* NSO-relative folder searched for the ROM */
    long romSize;          /* bytes */
    const char *romSha1;   /* lowercase hex of the whole file; several dumps: comma-separated */
    int build;             /* 1: built here from the checked source archive; gameBin is an output */
    const char *dataDir;   /* build ports: the game's own save folder (NSO-relative), the module's data */
    const char *sourceDir; /* optional local source checkout used before downloading the release source */
} PortAsset;

extern const PortAsset port_assets[];
extern const int port_asset_count;

/* The asset of the port whose checkout dir is repoDir, or NULL. */
const PortAsset *PortGet_ForRepoDir(const char *repoDir);
/* The asset whose module is dir/file (a GameEntry), or NULL. */
const PortAsset *PortGet_ForModule(const char *dir, const char *file);
/* "<prefix>v<version>/nso-compat-<id>-linux-x86_64.tar.gz"; false if it does not fit. */
bool PortGet_Url(const char *prefix, const char *version, const PortAsset *a, char *dst, size_t n);
void PortGet_Sha1(const void *data, size_t len, uint8_t out[20]);
void PortGet_Hex(const uint8_t sha[20], char hex[41]);
/* The file at path is the ROM the port wants (size, then SHA-1). */
bool PortGet_RomOk(const PortAsset *a, const char *path);
/* First matching ROM under root (3 folder levels, sorted names); false if none. */
bool PortGet_FindRom(const PortAsset *a, const char *root, char *dst, size_t n);

#endif /* NSO_PORTGET_H */

#ifdef PORTGET_IMPLEMENTATION
#ifndef PORTGET_IMPLEMENTATION_ONCE
#define PORTGET_IMPLEMENTATION_ONCE

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const PortAsset port_assets[] = {
    /* SMBR source is downloaded from its pinned repository commit only when requested in PC Ports.
     * Its module is built locally from the user's verified ROM and contains that ROM. */
    { "systems/nes/smbr", "smbr", "systems/nes/smbr", "libsmbrmod.so",
      "https://github.com/nso-dev/smbr/archive/9ac56cee207d6af56292c9d26e35bb10b1301a11.tar.gz",
      "fad9f461b0d6b2ae365aaf36cd248f4e2218bb3ba4d59c3aaff3a639da73c618",
      "libsmbrmod.so", "roms/NES", 40976, "ea343f4e445a9050d4b4fbac2c77d0693b1d0922",
      1, "saves/nes/smbr", "repos/nes/smbr" },
    /* Super Mario 64: sm64ex (nso-dev tag nso-20261201, same tree as sm64pc d7ca2c0), built here
     * with systems/n64/sm64 (libsm64mod.so, NSO's module, and libsm64game.so, the game with its assets
     * from the user's ROM); the US cart, .z64 */
    { "repos/n64/sm64ex", "sm64", "systems/n64/sm64", "libsm64mod.so",
      "https://github.com/nso-dev/sm64ex/archive/refs/tags/nso-20261201.tar.gz",
      "aa96b3bcd5a4fffddeb053859f78f26b93bca7bef4fb9afeaef83029f4baefb8",
      "libsm64game.so",
      "roms/N64", 8388608, "9bef1128717f958171a4afac3ed78ee2bb4e86ce", 1, "saves/n64/sm64ex", NULL },
    /* Star Fox 64: Starship (nso-dev tag nso-20261201) with libultraship at tag nso-20261201c (nso-starship)
     * and Torch at the upstream pin, built here with systems/n64/starship (libstarshipmod.so, NSO's
     * module, and libsf64game.so, the game) plus sf64.o2r made from the user's ROM and starship.o2r;
     * the US cart, 1.0 or 1.1 (what Starship supports), .z64 */
    { "repos/n64/starship-src", "starship", "systems/n64/starship", "libstarshipmod.so",
      "https://github.com/nso-dev/Starship/archive/refs/tags/nso-20261201.tar.gz",
      "5d8f940605fc3749173d67d04ab90c46760c694c8442ff67d423e8cb1c8eed8f",
      "libsf64game.so",
      "roms/N64", 12582912,
      "d8b1088520f7c5f81433292a9258c1184afa1457,09f0d105f476b00efa5303a3ebc42e60a7753b7a", 1, "saves/n64/starship", NULL },
    /* Mario Kart 64: SpaghettiKart (nso-dev tag nso-mk64-m2c, 67a9da26) with libultraship at tag nso-mk64-m2c (4a4aac50)
     * and Torch at the upstream pin, built here with systems/n64/spaghettikart (libspaghettikartmod.so,
     * NSO's module, and libmk64game.so, the game) plus mk64.o2r made from the user's ROM and
     * spaghetti.o2r; the US cart, .z64 */
    { "repos/n64/spaghettikart-src", "spaghettikart", "systems/n64/spaghettikart", "libspaghettikartmod.so",
      "https://github.com/nso-dev/SpaghettiKart/archive/refs/tags/nso-mk64-m2c.tar.gz",
      "40b9a33014ba969dd656073593cf5fd82e2fed49bb1f341c2bce3c8d718dc8ab",
      "libmk64game.so",
      "roms/N64", 12582912, "579c48e211ae952530ffc8738709f078d5dd215e", 1, "saves/n64/spaghettikart", NULL },
    /* Majora's Mask: 2 Ship 2 Harkinian (nso-dev tag nso-mm-2) with libultraship at tag nso-2s2h-2 (nso-2s2h)
     * and OTRExporter / ZAPDTR at the upstream pins, built here with systems/n64/2s2h (lib2shipmod.so, NSO's
     * module, the game in-process) plus mm.o2r made from the user's ROM and 2ship.o2r; the US cart, .z64 */
    { "repos/n64/2s2h-src", "2s2h", "systems/n64/2s2h", "lib2shipmod.so",
      "https://github.com/nso-dev/2s2h/archive/refs/tags/nso-mm-2.tar.gz",
      "15a02d7ebb0777e70cc1f91fa3d5239c17cdd998370dd7277436f9fcd3f46b6f",
      "2ship.o2r",
      "roms/N64", 33554432, "d6133ace5afaa0882cf214cf88daba39e266c078", 1, "saves/n64/mm", NULL },
};
const int port_asset_count = (int)(sizeof(port_assets) / sizeof(port_assets[0]));

const PortAsset *PortGet_ForRepoDir(const char *repoDir)
{
    for (int i = 0; repoDir && i < port_asset_count; i++)
        if (strcmp(port_assets[i].repoDir, repoDir) == 0) return &port_assets[i];
    return NULL;
}

const PortAsset *PortGet_ForModule(const char *dir, const char *file)
{
    char want[512];
    for (int i = 0; dir && file && i < port_asset_count; i++) {
        snprintf(want, sizeof(want), "%s/%s", port_assets[i].dir, port_assets[i].file);
        char have[512];
        snprintf(have, sizeof(have), "%s/%s", dir, file);
        if (strcmp(want, have) == 0) return &port_assets[i];
    }
    return NULL;
}

bool PortGet_Url(const char *prefix, const char *version, const PortAsset *a, char *dst, size_t n)
{
    if (!prefix || !version || !a || !dst || n == 0) return false;
    int w = snprintf(dst, n, "%sv%s/nso-compat-%s-linux-x86_64.tar.gz", prefix, version, a->id);
    return w > 0 && (size_t)w < n;
}

static uint32_t PortGet_Rol(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }

static void PortGet_Block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = PortGet_Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        uint32_t t = PortGet_Rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = PortGet_Rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void PortGet_Sha1(const void *data, size_t len, uint8_t out[20])
{
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    const uint8_t *p = data;
    uint8_t tail[128];
    size_t full = len / 64 * 64, rest = len - full;
    for (size_t i = 0; i < full; i += 64) PortGet_Block(h, p + i);
    memset(tail, 0, sizeof(tail));
    if (rest) memcpy(tail, p + full, rest);
    tail[rest] = 0x80;
    size_t tl = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8u;
    for (int i = 0; i < 8; i++) tail[tl - 1 - i] = (uint8_t)(bits >> (8 * i));
    PortGet_Block(h, tail);
    if (tl == 128) PortGet_Block(h, tail + 64);
    for (int i = 0; i < 5; i++) {
        out[4 * i] = (uint8_t)(h[i] >> 24); out[4 * i + 1] = (uint8_t)(h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h[i] >> 8); out[4 * i + 3] = (uint8_t)h[i];
    }
}

void PortGet_Hex(const uint8_t sha[20], char hex[41])
{
    static const char d[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) { hex[2 * i] = d[sha[i] >> 4]; hex[2 * i + 1] = d[sha[i] & 15]; }
    hex[40] = '\0';
}

bool PortGet_RomOk(const PortAsset *a, const char *path)
{
    struct stat st;
    if (!a || !path || stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != a->romSize) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t *buf = malloc((size_t)a->romSize);
    bool ok = buf && fread(buf, 1, (size_t)a->romSize, f) == (size_t)a->romSize;
    fclose(f);
    if (ok) {
        uint8_t sha[20];
        char hex[41];
        PortGet_Sha1(buf, (size_t)a->romSize, sha);
        PortGet_Hex(sha, hex);
        ok = false;
        for (const char *p = a->romSha1; p && *p && !ok; p += strcspn(p, ",")) {
            if (*p == ',') p++;
            ok = strncmp(p, hex, 40) == 0 && (p[40] == '\0' || p[40] == ',');
        }
    }
    free(buf);
    return ok;
}

static int PortGet_NameCmp(const void *x, const void *y)
{
    return strcmp(*(char *const *)x, *(char *const *)y);
}

static bool PortGet_Walk(const PortAsset *a, const char *dir, int depth, char *dst, size_t n)
{
    DIR *d = opendir(dir);
    char *names[512];
    int cnt = 0;
    bool found = false;
    if (!d) return false;
    for (struct dirent *e; (e = readdir(d)) && cnt < 512;)
        if (e->d_name[0] != '.') names[cnt++] = strdup(e->d_name);
    closedir(d);
    qsort(names, (size_t)cnt, sizeof(names[0]), PortGet_NameCmp);
    for (int i = 0; i < cnt && !found; i++) {
        char path[2048];
        struct stat st;
        if (!names[i]) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth > 0) found = PortGet_Walk(a, path, depth - 1, dst, n);
        } else if (st.st_size == a->romSize && PortGet_RomOk(a, path)) {
            snprintf(dst, n, "%s", path);
            found = true;
        }
    }
    for (int i = 0; i < cnt; i++) free(names[i]);
    return found;
}

bool PortGet_FindRom(const PortAsset *a, const char *root, char *dst, size_t n)
{
    if (!a || !root || !dst || n == 0) return false;
    dst[0] = '\0';
    return PortGet_Walk(a, root, 2, dst, n);
}

#endif /* PORTGET_IMPLEMENTATION_ONCE */
#endif /* PORTGET_IMPLEMENTATION */
