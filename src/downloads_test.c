/* downloads_test.c - make check: the Downloads screen's pure parts (downloads.h). */
#define _DEFAULT_SOURCE
#define PORTGET_IMPLEMENTATION
#define DOWNLOADS_IMPLEMENTATION
#include "downloads.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "downloads_test:%d: %s\n", __LINE__, #c); fails++; } } while (0)

static void Put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fputs(text, f);
    fclose(f);
}

static bool Has(const char *path, const char *text)
{
    char buf[64] = { 0 };
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return strcmp(buf, text) == 0;
}

static void Rm(const char *root)
{
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
    if (system(cmd) != 0) fprintf(stderr, "downloads_test: could not remove %s\n", root);
}

int main(void)
{
    char root[] = "/tmp/nso-dltest-XXXXXX", p[600], q[600];
    int idx[8], copied = 0;
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }

    /* every downloadable system has an id, a title, a maker and a repository */
    CHECK(dl_system_count >= 1);
    for (int i = 0; i < dl_system_count; i++)
        CHECK(dl_systems[i].id[0] && dl_systems[i].title[0] && dl_systems[i].maker[0]
              && strncmp(dl_systems[i].url, "https://", 8) == 0);

    /* the games a system sets up: its ports under systems/<sys>/games/, in list order */
    int n = Dl_Ports("nes", idx, 8);
    CHECK(n == 2 && !strcmp(port_assets[idx[0]].id, "smbr") && !strcmp(port_assets[idx[1]].id, "contra"));
    CHECK(Dl_Ports("nes", idx, 1) == 1);
    CHECK(Dl_Ports("snes", idx, 8) == 0 && Dl_Ports(NULL, idx, 8) == 0 && Dl_Ports("", idx, 8) == 0);

    /* missing ROM: nothing installed, no ROM -> NO_ROM; a wrong file in roms/ is no ROM either */
    const PortAsset *smb = &port_assets[idx[0]];
    CHECK(Dl_GameState(smb, root) == DL_GAME_NO_ROM);
    snprintf(p, sizeof(p), "%s/systems", root); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/systems/nes", root); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/systems/nes/roms", root); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/systems/nes/roms/Super Mario Bros.nes", root); Put(p, "not the ROM");
    CHECK(Dl_GameState(smb, root) == DL_GAME_NO_ROM);
    CHECK(Dl_GameState(NULL, root) == DL_GAME_NO_ROM && Dl_GameState(smb, NULL) == DL_GAME_NO_ROM);
    /* the module installed -> READY, whatever the ROM */
    snprintf(p, sizeof(p), "%s/systems/nes/games", root); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/systems/nes/games/smbr", root); mkdir(p, 0755);
    snprintf(p, sizeof(p), "%s/systems/nes/games/smbr/libsmbrmod.so", root); Put(p, "x");
    CHECK(Dl_GameState(smb, root) == DL_GAME_READY);

    /* the system copy: new files land, files already there stay, .git and build are skipped */
    snprintf(p, sizeof(p), "%s/src", root); mkdir(p, 0755);
    CHECK(!Dl_HasFiles(p));
    snprintf(q, sizeof(q), "%s/src/.git", root); mkdir(q, 0755);
    CHECK(!Dl_HasFiles(p));   /* a clone of an empty repository */
    snprintf(q, sizeof(q), "%s/src/.git/HEAD", root); Put(q, "ref");
    snprintf(q, sizeof(q), "%s/src/build", root); mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/src/nes.h", root); Put(q, "new");
    snprintf(q, sizeof(q), "%s/src/assets", root); mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/src/assets/nes.png", root); Put(q, "png");
    CHECK(Dl_HasFiles(p));
    snprintf(q, sizeof(q), "%s/dst", root); mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/dst/nes.h", root); Put(q, "mine");
    snprintf(q, sizeof(q), "%s/dst", root);
    CHECK(Dl_CopyTree(p, q, true, &copied) && copied == 1);
    snprintf(q, sizeof(q), "%s/dst/nes.h", root); CHECK(Has(q, "mine"));
    snprintf(q, sizeof(q), "%s/dst/assets/nes.png", root); CHECK(Has(q, "png"));
    snprintf(q, sizeof(q), "%s/dst/.git", root); CHECK(access(q, F_OK) != 0);
    snprintf(q, sizeof(q), "%s/dst/build", root); CHECK(access(q, F_OK) != 0);
    /* without keep it overwrites (the port build's source copy) */
    snprintf(q, sizeof(q), "%s/dst", root);
    copied = 0;
    CHECK(Dl_CopyTree(p, q, false, &copied) && copied == 2);
    snprintf(q, sizeof(q), "%s/dst/nes.h", root); CHECK(Has(q, "new"));
    snprintf(q, sizeof(q), "%s/missing", root);
    CHECK(!Dl_CopyTree(q, p, true, NULL) && !Dl_CopyTree(NULL, p, true, NULL));

    Rm(root);
    if (fails) return 1;
    puts("downloads_test: ok");
    return 0;
}
