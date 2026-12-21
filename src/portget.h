/* portget.h - PC ports NSO gets ready.
 *
 * A port listed here is played inside NSO's window (embed.h). Nothing is downloaded and nothing is
 * compressed: a build port's source is its checkout in systems/<system>/repos/<id> (uncompacted,
 * dev and release alike), compiled locally against the user's verified ROM with the port's own
 * nobuild.c; the temporary build tree is deleted once the module is installed under dir. The ROM
 * is never copied into the NSO release. Pure C (file reads only); unit-tested in portget_test.c. */
#ifndef NSO_PORTGET_H
#define NSO_PORTGET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *repoDir;   /* nso_repos[].dir of the port (the Ports tab row) */
    const char *id;        /* asset name part */
    const char *dir;       /* NSO-relative install dir: systems/<system>/<id> */
    const char *file;      /* NSO's compatibility module in dir (= GameEntry dir/binary), the build output */
    const char *romDir;    /* NSO-relative folder searched for the ROM */
    long romSize;          /* bytes */
    const char *romSha1;   /* lowercase hex of the whole file; several dumps: comma-separated */
    int build;             /* 1: built here from the port's checkout */
    const char *dataDir;   /* the game's own save folder (NSO-relative), the module's data */
    const char *sourceDir; /* the port's source checkout (required for a build port) */
} PortAsset;

extern const PortAsset port_assets[];
extern const int port_asset_count;

/* The asset of the port whose checkout dir is repoDir, or NULL. */
const PortAsset *PortGet_ForRepoDir(const char *repoDir);
/* The asset whose module is dir/file (a GameEntry), or NULL. */
const PortAsset *PortGet_ForModule(const char *dir, const char *file);
void PortGet_Sha1(const void *data, size_t len, uint8_t out[20]);
void PortGet_Hex(const uint8_t sha[20], char hex[41]);
/* The file at path is the ROM the port wants (size, then SHA-1). */
bool PortGet_RomOk(const PortAsset *a, const char *path);
/* First matching ROM under root (3 folder levels, sorted names); false if none. */
bool PortGet_FindRom(const PortAsset *a, const char *root, char *dst, size_t n);
/* Where a build port's source is cloned for the build: PORTGET_TMP_REPOS/<system>/<id>.
 * Disposable: removed again once the module is installed. */
#define PORTGET_TMP_REPOS "/tmp/nso/repos"
bool PortGet_SourcePath(const PortAsset *a, char *dst, size_t n);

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
    /* SMBR builds from its checkout in systems/nes/repos/smbr: its module is compiled locally from
     * the user's verified ROM and contains that ROM. */
    { "systems/nes/games/smbr", "smbr", "systems/nes/games/smbr", "libsmbrmod.so",
      "systems/nes/roms", 40976, "ea343f4e445a9050d4b4fbac2c77d0693b1d0922",
      1, "systems/nes/games/smbr/saves", "systems/nes/repos/smbr" },
    /* Contra builds from its checkout with only selected ROM assets embedded. */
    { "systems/nes/games/contra", "contra", "systems/nes/games/contra", "libcontramod.so",
      "systems/nes/roms", 131088,
      "c9ea66bb7cb30ad5343f1721b1d4d3219859319b", 1, "systems/nes/games/contra/saves", "systems/nes/repos/contra" },
    /* Mega Man builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman", "megaman", "systems/nes/games/megaman", "libmegamanmod.so",
      "systems/nes/roms", 131088,
      "f0cc04fbebb2552687309da9af94750f7161d722", 1, "systems/nes/games/megaman/saves", "systems/nes/repos/megaman" },
    /* Mega Man 2 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman2", "megaman2", "systems/nes/games/megaman2", "libmegaman2mod.so",
      "systems/nes/roms", 262160,
      "6b5b9235c3f630486ed8f07a133b044eaa2e22b2", 1, "systems/nes/games/megaman2/saves", "systems/nes/repos/megaman2" },
    /* Mega Man 4 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman4", "megaman4", "systems/nes/games/megaman4", "libmegaman4mod.so",
      "systems/nes/roms", 524304,
      "2ae9a049dafc8c7577584b4b9256f7ef8932b29c", 1, "systems/nes/games/megaman4/saves", "systems/nes/repos/megaman4" },
    /* Mega Man 5 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman5", "megaman5", "systems/nes/games/megaman5", "libmegaman5mod.so",
      "systems/nes/roms", 524304,
      "1748e9b6ecff0c01dd14ecc7a48575e74f88b778", 1, "systems/nes/games/megaman5/saves", "systems/nes/repos/megaman5" },
    /* Mega Man 6 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman6", "megaman6", "systems/nes/games/megaman6", "libmegaman6mod.so",
      "systems/nes/roms", 524304,
      "32774f6a0982534272679ac424c4191f1be5f689", 1, "systems/nes/games/megaman6/saves", "systems/nes/repos/megaman6" },
    /* Ninja Gaiden builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ninjagaiden", "ninjagaiden", "systems/nes/games/ninjagaiden", "libninjagaidenmod.so",
      "systems/nes/roms", 262160,
      "ca513f841d75efeb33bb8099fb02beeb39f6bb9c", 1, "systems/nes/games/ninjagaiden/saves", "systems/nes/repos/ninjagaiden" },
    /* Ninja Gaiden 2 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ninjagaiden2", "ninjagaiden2", "systems/nes/games/ninjagaiden2", "libninjagaiden2mod.so",
      "systems/nes/roms", 262160,
      "b1796660e4a4cefc72181d4bf4f97999bc048a77", 1, "systems/nes/games/ninjagaiden2/saves", "systems/nes/repos/ninjagaiden2" },
    /* Ninja Gaiden 3 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ninjagaiden3", "ninjagaiden3", "systems/nes/games/ninjagaiden3", "libninjagaiden3mod.so",
      "systems/nes/roms", 262160,
      "129c1cde2874d0615ea1ed77098bdfcd5adcc0a7", 1, "systems/nes/games/ninjagaiden3/saves", "systems/nes/repos/ninjagaiden3" },
    /* Super C builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/superc", "superc", "systems/nes/games/superc", "libsupercmod.so",
      "systems/nes/roms", 262160,
      "38c4288f31cdacfc5e563a3809cd235127adae7e", 1, "systems/nes/games/superc/saves", "systems/nes/repos/superc" },
    /* Abadox builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/abadox", "abadox", "systems/nes/games/abadox", "libabadoxmod.so",
      "systems/nes/roms", 262160,
      "e20d3f4fefa0ad7de198f957563f70b11410af52", 1, "systems/nes/games/abadox/saves", "systems/nes/repos/abadox" },
    /* 1942 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/1942", "1942", "systems/nes/games/1942", "lib1942mod.so",
      "systems/nes/roms", 40976,
      "dfb068f72e9eb44e8dbdb181c235da6ccf6fb4bc", 1, "systems/nes/games/1942/saves", "systems/nes/repos/1942" },
    /* Galaga builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/galaga", "galaga", "systems/nes/games/galaga", "libgalagamod.so",
      "systems/nes/roms", 40976,
      "da54c223d79fa59eb95437854b677cf69b5cac8a", 1, "systems/nes/games/galaga/saves", "systems/nes/repos/galaga" },
    /* Magic Carpet builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/magiccarpet", "magiccarpet", "systems/nes/games/magiccarpet", "libmagiccarpetmod.so",
      "systems/nes/roms", 65552,
      "feaa6f40d0fa0468cf7a34a16b0247165a6731a7", 1, "systems/nes/games/magiccarpet/saves", "systems/nes/repos/magiccarpet" },
    /* Gradius builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/gradius", "gradius", "systems/nes/games/gradius", "libgradiusmod.so",
      "systems/nes/roms", 65552,
      "17d740e1e79350e1f0a6565908767e8585606a98", 1, "systems/nes/games/gradius/saves", "systems/nes/repos/gradius" },
    /* Super Mario Bros. 3 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/smb3", "smb3", "systems/nes/games/smb3", "libsmb3mod.so",
      "systems/nes/roms", 393232,
      "6bd518e85eb46a4252af07910f61036e84b020d1", 1, "systems/nes/games/smb3/saves", "systems/nes/repos/smb3" },
    /* Super Mario Bros. 2 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/smb2", "smb2", "systems/nes/games/smb2", "libsmb2mod.so",
      "systems/nes/roms", 262160,
      "67f68cabc5237a5892aff746f5b784c62fccdfac", 1, "systems/nes/games/smb2/saves", "systems/nes/repos/smb2" },
    /* Batman: Return of the Joker builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/batmanjoker", "batmanjoker", "systems/nes/games/batmanjoker", "libbatmanjokermod.so",
      "systems/nes/roms", 393232,
      "668a395cf7215f677b6df6c4c8c93e1bb439dc25", 1, "systems/nes/games/batmanjoker/saves", "systems/nes/repos/batmanjoker" },
    /* Alpha Mission builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/alpha", "alpha", "systems/nes/games/alpha", "libalphamod.so",
      "systems/nes/roms", 65552,
      "placeholder_sha1_for_alpha_mission_rom", 1, "systems/nes/games/alpha/saves", "systems/nes/repos/alpha" },
    /* Tiger-Heli builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/tigerheli", "tigerheli", "systems/nes/games/tigerheli", "libtigerhelimod.so",
      "systems/nes/roms", 65552,
      "e0bc183e7823ae96a60c1ef682fa9f238bad9f10", 1, "systems/nes/games/tigerheli/saves", "systems/nes/repos/tigerheli" },
    /* Gun Smoke builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/gunsmoke", "gunsmoke", "systems/nes/games/gunsmoke", "libgunsmokemod.so",
      "systems/nes/roms", 131088,
      "612f2aa339bf1ae54b466f1574752cd753097503", 1, "systems/nes/games/gunsmoke/saves", "systems/nes/repos/gunsmoke" },
    /* Battletoads builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/battletoads", "battletoads", "systems/nes/games/battletoads", "libbattletoadsmod.so",
      "systems/nes/roms", 262160,
      "5c3a497a82be60704dedf45248b6ad9b32c855ab", 1, "systems/nes/games/battletoads/saves", "systems/nes/repos/battletoads" },
    /* Battletoads Double Dragon builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/btdd", "btdd", "systems/nes/games/btdd", "libbtddmod.so",
      "systems/nes/roms", 262160,
      "61832d0f955cff169ff059bd557be4f522b15b7c", 1, "systems/nes/games/btdd/saves", "systems/nes/repos/btdd" },
    /* Castlevania builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/castlevania", "castlevania", "systems/nes/games/castlevania", "libcastlevaniamod.so",
      "systems/nes/roms", 132112,
      "a31b8bd5b370a9103343c866f3c2b2998e889341", 1, "systems/nes/games/castlevania/saves", "systems/nes/repos/castlevania" },
    /* Castlevania II: Simon's Quest builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/castlevania2", "castlevania2", "systems/nes/games/castlevania2", "libcv2mod.so",
      "systems/nes/roms", 262160,
      "d6b96fd98ae480c694a103fe9a5d7d84eeafb6f7", 1, "systems/nes/games/castlevania2/saves", "systems/nes/repos/castlevania2" },
    /* Castlevania III: Dracula's Curse builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/castlevania3", "castlevania3", "systems/nes/games/castlevania3", "libcv3mod.so",
      "systems/nes/roms", 393232,
      "f91281d5d9cc26bcf6fb4de2f5be086bc633d49b", 1, "systems/nes/games/castlevania3/saves", "systems/nes/repos/castlevania3" },
};
const int port_asset_count = (int)(sizeof(port_assets) / sizeof(port_assets[0]));

bool PortGet_SourcePath(const PortAsset *a, char *dst, size_t n)
{
    /* the system is the second part of the install dir: systems/<system>/games/<id> */
    const char *sys = a && a->dir && !strncmp(a->dir, "systems/", 8) ? a->dir + 8 : NULL;
    size_t len = sys ? strcspn(sys, "/") : 0;
    if (!sys || !len || !sys[len] || !a->id || !a->id[0] || !dst || n == 0) return false;
    return snprintf(dst, n, "%s/%.*s/%s", PORTGET_TMP_REPOS, (int)len, sys, a->id) < (int)n;
}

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
