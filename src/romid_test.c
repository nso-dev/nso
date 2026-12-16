/* romid_test.c - the scrape path for a ROM with no cover, as ScrapeMenu_Advance
 * runs it: folder title -> catalog row (CatPick_Best) or derived cover path ->
 * ROM content -> DAT name (RomId_Identify on the cached DAT) -> Named_Boxarts
 * file (RomId_PickCover). No catalog / DAT title is handed in. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define SCRAPE_IMPLEMENTATION
#include "scrape.h"
#define GAMESEL_IMPLEMENTATION
#include "gamesel.h"
#define SYSLIST_IMPLEMENTATION
#include "syslist.h"
#define ROMID_IMPLEMENTATION
#include "romid.h"
#include "nso.h"
#define NES_IMPLEMENTATION
#include "../systems/nes/nes.h"

void Sfx_Play(SfxId id) { (void)id; }   /* nes.h's open sound, not played by the test */
#include "catpick.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECK_STR(got, want) do { const char *g_ = (got), *w_ = (want); \
    if (!g_ || !w_ || strcmp(g_, w_) != 0) { \
        fprintf(stderr, "FAIL %s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__, g_ ? g_ : "(null)", w_ ? w_ : "(null)"); \
        fails++; } } while (0)

static char dir[256];

static void body(unsigned char *b, int seed, size_t n)
{
    for (size_t i = 0; i < n; i++) b[i] = (unsigned char)(i * 7 + (size_t)seed * 13 + (i >> 8));
}

static void put(const char *name, const unsigned char *b, size_t n)
{
    char path[512];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "wb");
    if (!f || fwrite(b, 1, n, f) != n) { fprintf(stderr, "cannot write %s\n", path); exit(1); }
    fclose(f);
}

/* iNES file: 16-byte header (not in the DAT CRC) + 8 KB body. */
static void put_nes(const char *name, int seed)
{
    unsigned char b[16 + 8192];
    memset(b, 0, 16);
    memcpy(b, "NES\x1a\x01\x01", 6);
    body(b + 16, seed, 8192);
    put(name, b, sizeof(b));
}

static const char *nes_dat =
    "clrmamepro (\n\tname \"Nintendo - Nintendo Entertainment System\"\n)\n\n"
    "game (\n\tname \"Battletoads (USA)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Battletoads (USA).nes\" size 8208 crc 11111111 )\n"
    "\trom ( name \"Battletoads (USA).unh\" size 8192 crc CB5F60C2 )\n)\n"
    "game (\n\tname \"Battletoads-Double Dragon (USA)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Battletoads-Double Dragon (USA).unh\" size 8192 crc 1F2401F6 )\n)\n"
    "game (\n\tname \"Garry Kitchen's Battletank (USA)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Garry Kitchen's Battletank (USA).unh\" size 8192 crc A624BC87 md5 00 )\n)\n"
    "game (\n\tname \"Magic Carpet 1001 (USA)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Magic Carpet 1001 (USA) (Unl).unh\" size 8192 crc FB68566B )\n)\n"
    "game (\n\tname \"Super Mario Bros. 2 (USA) (Rev 1)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Super Mario Bros. 2 (USA) (Rev 1).unh\" size 8192 crc 807E2C9C )\n)\n"
    "game (\n\tname \"Super Mario Bros. 3 (USA) (Rev 1)\"\n\tregion \"USA\"\n"
    "\trom ( name \"Super Mario Bros. 3 (USA) (Rev 1).unh\" size 8192 crc 67AE2679 )\n)\n";

/* Named_Boxarts index excerpt, dated TOSEC names and the SMB1 art included. */
static const char *nes_names[] = {
    "Battletoads & Double Dragon - The Ultimate Team (1993-06)(Tradewest)(US).png",
    "Battletoads (1991-06)(Tradewest)(US).png",
    "Battletoads (USA).png",
    "Battletoads-Double Dragon (USA).png",
    "Garry Kitchen's Battle Tank (1990-09)(Absolute Entertainment)(US).png",
    "Garry Kitchen's Battletank (USA).png",
    "Magic Carpet 1001 (1992)(Caltron)(AS)[p].png",
    "Magic Carpet 1001 (USA) (Unl).png",
    "Magic Carpet 1001 (USA).png",
    "Super Mario Bros. (World).png",
    "Super Mario Bros. 2 (USA).png",
    "Super Mario Bros. 2 (USA) (Rev 1).png",
    "Super Mario Bros. 3 (USA).png",
    "Super Mario Bros. 3 (USA) (Rev 1).png",
};
enum { NES_NAMES = (int)(sizeof(nes_names) / sizeof(nes_names[0])) };

/* One game through the scrape path; returns the box-art file, fills dest. */
static const char *scrape_one(const RomIdDb *db, const char *folderTitle, const char *romFile,
                              char *dest, size_t destN)
{
    const GameEntry *row = CatPick_Best(nes_games, nes_game_count, folderTitle);
    const char *title = row ? row->title : folderTitle;
    char rom[512];
    const char *id;
    int byId = 0;
    if (row && row->boxartPath && row->boxartPath[0]) snprintf(dest, destN, "%s", row->boxartPath);
    else RomId_DestPath("nes", title, dest, destN);
    snprintf(rom, sizeof(rom), "%s/%s", dir, romFile);
    id = RomId_Identify(db, "nes", rom);
    return RomId_PickCover(id, title, NULL, nes_names, NES_NAMES, &byId);
}

static void test_nes(void)
{
    RomIdDb parsed, db;
    char cache[512], d1[256], d2[256], d3[256], d4[256], d5[256], d6[256];
    put_nes("Battle Tank (U).nes", 1);
    put_nes("Magic Carpet 1001 (Unl).nes", 2);
    put_nes("Super Mario Bros. 2 (USA) (Rev 1).nes", 3);
    put_nes("Super Mario Bros. 3 (USA) (Rev 1).nes", 4);
    put_nes("Battletoads (U).nes", 5);
    put_nes("Battletoads Double Dragon (U).nes", 6);
    put_nes("Battletoads hack.nes", 7);   /* not in the DAT */

    /* downloaded DAT -> compact cache -> what a later scrape loads */
    CHECK(RomId_ParseDat(nes_dat, "nes", &parsed) == 0);
    CHECK(parsed.n == 7);
    snprintf(cache, sizeof(cache), "%s/romid-nes.txt", dir);
    CHECK(RomId_SaveCache(&parsed, cache) == 0);
    RomId_Free(&parsed);
    CHECK(RomId_LoadCache(cache, &db) == 0);
    CHECK(db.n == 7);

    CHECK_STR(scrape_one(&db, "Battle Tank", "Battle Tank (U).nes", d1, sizeof(d1)),
              "Garry Kitchen's Battletank (USA).png");
    CHECK_STR(d1, "assets/images/systems/nes/battle-tank.png");
    CHECK_STR(scrape_one(&db, "Magic Carpet 1001", "Magic Carpet 1001 (Unl).nes", d2, sizeof(d2)),
              "Magic Carpet 1001 (USA).png");
    CHECK_STR(d2, "assets/images/systems/nes/magic-carpet-1001.png");
    /* SMB2 / SMB3 have no catalog row of their own any more: the closest row is the SMB1 port */
    CHECK_STR(scrape_one(&db, "Super Mario Bros. 2", "Super Mario Bros. 2 (USA) (Rev 1).nes", d3, sizeof(d3)),
              "Super Mario Bros. 2 (USA) (Rev 1).png");
    CHECK_STR(d3, "systems/nes/games/smbr/smb.png");
    CHECK_STR(scrape_one(&db, "Super Mario Bros. 3", "Super Mario Bros. 3 (USA) (Rev 1).nes", d4, sizeof(d4)),
              "Super Mario Bros. 3 (USA) (Rev 1).png");
    CHECK_STR(d4, "systems/nes/games/smbr/smb.png");
    CHECK_STR(CatPick_Best(nes_games, nes_game_count, "Super Mario Bros")->title, "Super Mario Bros");
    /* Battletoads and Battletoads & Double Dragon stay two covers */
    CHECK_STR(scrape_one(&db, "Battletoads", "Battletoads (U).nes", d5, sizeof(d5)),
              "Battletoads (USA).png");
    CHECK_STR(d5, "assets/images/systems/nes/battletoads.png");
    CHECK_STR(scrape_one(&db, "Battletoads Double Dragon", "Battletoads Double Dragon (U).nes", d6, sizeof(d6)),
              "Battletoads-Double Dragon (USA).png");
    CHECK_STR(d6, "assets/images/systems/nes/battletoads-double-dragon.png");
    /* not in the DAT: title rules, still never the Double Dragon art */
    {
        char rom[512];
        int byId = 1;
        snprintf(rom, sizeof(rom), "%s/Battletoads hack.nes", dir);
        CHECK(RomId_Identify(&db, "nes", rom) == NULL);
        CHECK_STR(RomId_PickCover(NULL, "Battletoads", NULL, nes_names, NES_NAMES, &byId),
                  "Battletoads (USA).png");
        CHECK(byId == 0);
    }
    RomId_Free(&db);
}

static void test_other_systems(void)
{
    RomIdDb db;
    char path[512];
    unsigned char *b = calloc(1, 0x10000);
    if (!b) exit(1);

    /* SNES: a 512-byte copier header is not in the CRC */
    CHECK(RomId_ParseDat("game (\n\tname \"S (USA)\"\n\trom ( name \"S (USA).sfc\" size 4096 crc BF94D144 )\n)\n",
                         "snes", &db) == 0);
    memset(b, 0, 512);
    body(b + 512, 8, 4096);
    put("s.smc", b, 512 + 4096);
    snprintf(path, sizeof(path), "%s/s.smc", dir);
    CHECK_STR(RomId_Identify(&db, "snes", path), "S (USA)");
    RomId_Free(&db);

    /* N64: .v64 / .n64 byte orders hash as .z64; the header game code
     * names another dump of the same game */
    CHECK(RomId_ParseDat("game (\n\tname \"G (USA)\"\n\tserial \"NGEE\"\n"
                         "\trom ( name \"G (USA).z64\" size 4096 crc 123B5D78 serial \"NGEE\" )\n)\n",
                         "n64", &db) == 0);
    body(b, 9, 4096);
    memcpy(b, "\x80\x37\x12\x40", 4);
    memcpy(b + 0x3B, "NGEE", 4);
    for (int i = 0; i < 4096; i += 2) { unsigned char t = b[i]; b[i] = b[i + 1]; b[i + 1] = t; }
    put("g.v64", b, 4096);
    snprintf(path, sizeof(path), "%s/g.v64", dir);
    CHECK_STR(RomId_Identify(&db, "n64", path), "G (USA)");
    for (int i = 0; i < 4096; i += 2) { unsigned char t = b[i]; b[i] = b[i + 1]; b[i + 1] = t; }
    for (int i = 0; i < 4096; i += 4) {
        unsigned char t0 = b[i], t1 = b[i + 1];
        b[i] = b[i + 3]; b[i + 1] = b[i + 2]; b[i + 2] = t1; b[i + 3] = t0;
    }
    put("g.n64", b, 4096);
    snprintf(path, sizeof(path), "%s/g.n64", dir);
    CHECK_STR(RomId_Identify(&db, "n64", path), "G (USA)");
    body(b, 11, 8192);
    memcpy(b, "\x80\x37\x12\x40", 4);
    memcpy(b + 0x3B, "NGEE", 4);
    put("hack.z64", b, 8192);
    snprintf(path, sizeof(path), "%s/hack.z64", dir);
    CHECK_STR(RomId_Identify(&db, "n64", path), "G (USA)");
    RomId_Free(&db);

    /* GameCube: Redump serial vs the disc ID of ISO, CISO and RVZ files */
    CHECK(RomId_ParseDat("game (\n\tname \"007 - Agent Under Fire (USA)\"\n\tserial \"DL-DOL-GW7E-USA\"\n"
                         "\trom ( name \"007 - Agent Under Fire (USA).iso\" size 1 crc 04486E6C )\n)\n",
                         "gamecube", &db) == 0);
    memset(b, 0, 0x10000);
    memcpy(b, "GW7E69", 6);
    memcpy(b + 0x1C, "\xC2\x33\x9F\x3D", 4);
    put("a.iso", b, 0x100);
    snprintf(path, sizeof(path), "%s/a.iso", dir);
    CHECK_STR(RomId_Identify(&db, "gamecube", path), "007 - Agent Under Fire (USA)");
    memset(b, 0, 0x10000);
    memcpy(b, "CISO", 4);
    memcpy(b + 0x8000, "GW7E69", 6);
    put("a.ciso", b, 0x8100);
    snprintf(path, sizeof(path), "%s/a.ciso", dir);
    CHECK_STR(RomId_Identify(&db, "gamecube", path), "007 - Agent Under Fire (USA)");
    memset(b, 0, 0x10000);
    memcpy(b, "RVZ\x01", 4);
    memcpy(b + 0x58, "GW7E69", 6);
    put("a.rvz", b, 0x100);
    snprintf(path, sizeof(path), "%s/a.rvz", dir);
    CHECK_STR(RomId_Identify(&db, "gamecube", path), "007 - Agent Under Fire (USA)");
    RomId_Free(&db);
    free(b);

    /* DAT URLs: No-Intro for cartridges, Redump for GameCube */
    {
        char url[512];
        CHECK(RomId_DatUrl(url, sizeof(url), "nes") == 0);
        CHECK(strstr(url, "/metadat/no-intro/Nintendo%20-%20Nintendo%20Entertainment%20System.dat") != NULL);
        CHECK(RomId_DatUrl(url, sizeof(url), "gamecube") == 0);
        CHECK(strstr(url, "/metadat/redump/Nintendo%20-%20GameCube.dat") != NULL);
    }
    CHECK(RomId_Crc32(0, "123456789", 9) == 0xCBF43926u);
}

int main(void)
{
    (void)Nes_PlayOpenSound;   /* defined by nes.h for main.c */
    snprintf(dir, sizeof(dir), "/tmp/nso-romid-XXXXXX");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    test_nes();
    test_other_systems();
    {
        char cmd[300];
        snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
        if (system(cmd) != 0) fprintf(stderr, "cannot remove %s\n", dir);
    }
    if (fails) {
        fprintf(stderr, "romid_test: %d failure(s)\n", fails);
        return 1;
    }
    puts("romid_test: ok");
    return 0;
}
