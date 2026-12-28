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
    /* Chip 'n Dale: Rescue Rangers builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/chipndale", "chipndale", "systems/nes/games/chipndale", "libchipndalemod.so",
      "systems/nes/roms", 262160,
      "39a5fdb7efd4425a8769fd3073b00dd85f6cd574", 1, "systems/nes/games/chipndale/saves", "systems/nes/repos/chipndale" },
    /* Darkwing Duck builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/darkwing", "darkwing", "systems/nes/games/darkwing", "libdarkwingmod.so",
      "systems/nes/roms", 262160,
      "7188d8ce3d8d2a0dcd7b10fbc23a6f84fa9c4161", 1, "systems/nes/games/darkwing/saves", "systems/nes/repos/darkwing" },
    /* Double Dragon builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/doubledragon", "doubledragon", "systems/nes/games/doubledragon", "libdoubledragonmod.so",
      "systems/nes/roms", 262160,
      "a242e4d087babcd929e317f2b7c27ce7f75eb68f", 1, "systems/nes/games/doubledragon/saves", "systems/nes/repos/doubledragon" },
    /* Double Dragon II builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/doubledragon2", "doubledragon2", "systems/nes/games/doubledragon2", "libdoubledragon2mod.so",
      "systems/nes/roms", 262160,
      "e4fbbe69b3b539b198ae0e037fdc2558074a283f", 1, "systems/nes/games/doubledragon2/saves", "systems/nes/repos/doubledragon2" },
    /* Double Dragon III builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/doubledragon3", "doubledragon3", "systems/nes/games/doubledragon3", "libdoubledragon3mod.so",
      "systems/nes/roms", 262160,
      "18ecc9cad3b1c36653867ea02a8465f2046aa459", 1, "systems/nes/games/doubledragon3/saves", "systems/nes/repos/doubledragon3" },
    /* Pac-Man builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/pacman", "pacman", "systems/nes/games/pacman", "libpacmanmod.so",
      "systems/nes/roms", 40976,
      "727176933c25de055e7daa92e8b943f67cae4d9b", 1, "systems/nes/games/pacman/saves", "systems/nes/repos/pacman" },
    /* Ms. Pac-Man builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/mspacman", "mspacman", "systems/nes/games/mspacman", "libmspacmanmod.so",
      "systems/nes/roms", 57360,
      "bd16dea7eb7c1bf3fa7e63d977ccc9e29dab3174", 1, "systems/nes/games/mspacman/saves", "systems/nes/repos/mspacman" },
    /* Duck Hunt builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/duckhunt", "duckhunt", "systems/nes/games/duckhunt", "libduckhuntmod.so",
      "systems/nes/roms", 40976,
      "8e18068823635a115e2fc0925ff3bda209ec6a42", 1, "systems/nes/games/duckhunt/saves", "systems/nes/repos/duckhunt" },
    /* Excitebike builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/excitebike", "excitebike", "systems/nes/games/excitebike", "libexcitebikemod.so",
      "systems/nes/roms", 24592,
      "2e9897846e54a4a9865e87de7517c6710bdec255", 1, "systems/nes/games/excitebike/saves", "systems/nes/repos/excitebike" },
    /* Dr. Mario builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/dr_mario", "dr_mario", "systems/nes/games/dr_mario", "libdr_mariomod.so",
      "systems/nes/roms", 65552,
      "cbed8bb73ccc3224f87d787e065b61ecf94e2c0c", 1, "systems/nes/games/dr_mario/saves", "systems/nes/repos/dr_mario" },
    /* Top Gun builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/top_gun", "top_gun", "systems/nes/games/top_gun", "libtop_gunmod.so",
      "systems/nes/roms", 131088,
      "d144a1e16646cc52f0d5ca06dded7ef385cd1ac2", 1, "systems/nes/games/top_gun/saves", "systems/nes/repos/top_gun" },
    /* Ghosts'n Goblins builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ghosts_n_goblins", "ghosts_n_goblins", "systems/nes/games/ghosts_n_goblins", "libghosts_n_goblinsmod.so",
      "systems/nes/roms", 131088,
      "1e7e0147dd9275737ca2143de2047cbc9bb12698", 1, "systems/nes/games/ghosts_n_goblins/saves", "systems/nes/repos/ghosts_n_goblins" },
    /* Mega Man 3 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/megaman3", "megaman3", "systems/nes/games/megaman3", "libmegaman3mod.so",
      "systems/nes/roms", 393232,
      "53197445e137e47a73fd4876b87e288ed0fed5c6", 1, "systems/nes/games/megaman3/saves", "systems/nes/repos/megaman3" },
    /* The Legend of Kage builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/kage", "kage", "systems/nes/games/kage", "libkagemod.so",
      "systems/nes/roms", 65552,
      "111854f03bdee7185a4b2c95749edcaf53b13417", 1, "systems/nes/games/kage/saves", "systems/nes/repos/kage" },
    /* Duck Tales builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ducktales", "ducktales", "systems/nes/games/ducktales", "libducktalesmod.so",
      "systems/nes/roms", 131088,
      "f83191749d019d75eb5ff95d247ef25882c2571a", 1, "systems/nes/games/ducktales/saves", "systems/nes/repos/ducktales" },
    /* Duck Tales 2 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/ducktales2", "ducktales2", "systems/nes/games/ducktales2", "libducktales2mod.so",
      "systems/nes/roms", 131088,
      "e3d1720dd11456633299f08ea85e9e003b600c95", 1, "systems/nes/games/ducktales2/saves", "systems/nes/repos/ducktales2" },
    /* Metroid builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/metroid", "metroid", "systems/nes/games/metroid", "libmetroidmod.so",
      "systems/nes/roms", 131088,
      "ecf39ec5a33e6a6f832f03e8ffc61c5d53f4f90b", 1, "systems/nes/games/metroid/saves", "systems/nes/repos/metroid" },
    /* Teenage Mutant Ninja Turtles 2 builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/tmnt2", "tmnt2", "systems/nes/games/tmnt2", "libtmnt2mod.so",
      "systems/nes/roms", 524304,
      "40ff068d2a7be1202d843c2a9dc1220f087a094a", 1, "systems/nes/games/tmnt2/saves", "systems/nes/repos/tmnt2" },
    /* The Legend of Zelda builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/zelda", "zelda", "systems/nes/games/zelda", "libzeldamod.so",
      "systems/nes/roms", 131088,
      "3701381a82fc7d52b2dd3e8892047b30a114ab43", 1, "systems/nes/games/zelda/saves", "systems/nes/repos/zelda" },
    /* Mr. Gimmick builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/gimmick", "gimmick", "systems/nes/games/gimmick", "libgimmickmod.so",
      "systems/nes/roms", 393232,
      "7371801fd9dd3888cfea99faa0920aa9863998df", 1, "systems/nes/games/gimmick/saves", "systems/nes/repos/gimmick" },
    /* Tetris builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/tetris", "tetris", "systems/nes/games/tetris", "libtetrismod.so",
      "systems/nes/roms", 49168,
      "34113a102ccfff6a859f8ebb66c24260d43ec7ab", 1, "systems/nes/games/tetris/saves", "systems/nes/repos/tetris" },
    /* Donkey Kong Classics builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/dkclassics", "dkclassics", "systems/nes/games/dkclassics", "libdkclassicsmod.so",
      "systems/nes/roms", 65552,
      "c44b17be729ab8dbfa534d92d931503bb42e56d4", 1, "systems/nes/games/dkclassics/saves", "systems/nes/repos/dkclassics" },
    /* Road Fighter builds from its checkout with the user's verified ROM embedded. */
    { "systems/nes/games/roadfighter", "roadfighter", "systems/nes/games/roadfighter", "libroadfightermod.so",
      "systems/nes/roms", 65552,
      "69801efc68fd440667dbc8c94f118811dff5e235", 1, "systems/nes/games/roadfighter/saves", "systems/nes/repos/roadfighter" },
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