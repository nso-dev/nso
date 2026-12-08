/* portget_test.c - make check */
#define _DEFAULT_SOURCE
#define PORTGET_IMPLEMENTATION
#include "portget.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "portget_test:%d: %s\n", __LINE__, #c); fails++; } } while (0)

static void Hex(const char *s, size_t n, char hex[41]) { uint8_t h[20]; PortGet_Sha1(s, n, h); PortGet_Hex(h, hex); }

int main(void)
{
    char hex[41], url[256], big[1000];
    Hex("", 0, hex);
    CHECK(strcmp(hex, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0);
    Hex("abc", 3, hex);
    CHECK(strcmp(hex, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0);
    Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);   /* two final blocks */
    CHECK(strcmp(hex, "84983e441c3bd26ebaae4aa1f95129e5e54670f1") == 0);
    memset(big, 'a', sizeof(big));
    Hex(big, sizeof(big), hex);
    CHECK(strcmp(hex, "291e9a6c66994949b57ba5e650361e98fc36b1ba") == 0);

    const PortAsset *a = PortGet_ForRepoDir("systems/nes/smbr");
    CHECK(a && strcmp(a->id, "smbr") == 0);
    CHECK(PortGet_ForRepoDir("repos/nes/openmadoola") == NULL);
    CHECK(PortGet_ForModule("systems/nes/smbr", "libsmbrmod.so") == a);
    CHECK(PortGet_ForModule("systems/nes/smbr", "build/libsmbrmod.so") == NULL);
    CHECK(a && strcmp(a->gameUrl,
        "https://github.com/nso-dev/smbr/archive/43e94e855a909dc0445b5442d049b5da1f6f5d67.tar.gz") == 0);
    CHECK(a && strlen(a->gameSha256) == 64);
    CHECK(a && a->build == 1 && a->sourceDir && strcmp(a->sourceDir, "repos/nes/smbr") == 0);
    CHECK(PortGet_ForModule("systems/nes/mm3", "build/libmm3mod.so") == NULL);
    CHECK(PortGet_Url("https://github.com/nso-dev/nso/releases/download/", "0.2.2", a, url, sizeof(url)));
    CHECK(strcmp(url, "https://github.com/nso-dev/nso/releases/download/v0.2.2/nso-compat-smbr-linux-x86_64.tar.gz") == 0);
    CHECK(a && a->build);


    /* ROM search: size, then SHA-1; a test asset over a temp tree */
    char root[] = "/tmp/portget_testXXXXXX", sub[256], f1[300], f2[300], found[600];
    CHECK(mkdtemp(root) != NULL);
    snprintf(sub, sizeof(sub), "%s/Game", root);
    mkdir(sub, 0700);
    snprintf(f1, sizeof(f1), "%s/wrong.nes", root);
    snprintf(f2, sizeof(f2), "%s/right.nes", sub);
    FILE *f = fopen(f1, "wb"); fwrite("abd", 1, 3, f); fclose(f);
    f = fopen(f2, "wb"); fwrite("abc", 1, 3, f); fclose(f);
    PortAsset t = { "x", "t", "d", "m", "u", "s", "b", root, 3, "a9993e364706816aba3e25717850c26c9cd0d89d", 0, NULL, NULL };
    CHECK(PortGet_RomOk(&t, f2));
    CHECK(!PortGet_RomOk(&t, f1));
    CHECK(PortGet_FindRom(&t, root, found, sizeof(found)) && strcmp(found, f2) == 0);
    t.romSha1 = "0000000000000000000000000000000000000000,a9993e364706816aba3e25717850c26c9cd0d89d";   /* any listed dump */
    CHECK(PortGet_RomOk(&t, f2));
    t.romSha1 = "a9993e364706816aba3e25717850c26c9cd0d89,0000000000000000000000000000000000000000";   /* whole hashes only */
    CHECK(!PortGet_RomOk(&t, f2));
    t.romSha1 = "a9993e364706816aba3e25717850c26c9cd0d89d";
    t.romSize = 4;
    CHECK(!PortGet_FindRom(&t, root, found, sizeof(found)));
    remove(f1); remove(f2); rmdir(sub); rmdir(root);

    if (fails) return 1;
    printf("portget_test: ok\n");
    return 0;
}
