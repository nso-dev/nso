/* version_scan_test.c - ROM file helpers and the read-only folder scan the cover scraper uses. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdint.h>

#define VERSION_IMPLEMENTATION
#include "version.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int write_bytes(const char *path, const char *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    if (n && fwrite(data, 1, n, f) != n) { fclose(f); return -1; }
    return fclose(f) == 0 ? 0 : -1;
}

int main(void)
{
    {   /* helpers */
        char d[256];
        CHECK(Version_IsRomExt("Foo.sfc") && Version_IsRomExt("x.NES"));
        CHECK(Version_IsPatchExt("h.ips") && Version_IsPatchExt("h.BPS"));
        CHECK(!Version_IsRomExt("notes.txt") && !Version_IsPatchExt("Foo.sfc"));
        Version_PrettifyFolder("FinalFight3", d, sizeof(d));
        CHECK(strcmp(d, "Final Fight 3") == 0);
        Version_PrettifyFolder("final-fight-3", d, sizeof(d));
        CHECK(strcmp(d, "final fight 3") == 0);
        Version_FileStem("roms/SNES/Foo (USA).sfc", d, sizeof(d));
        CHECK(strcmp(d, "Foo (USA)") == 0);
        CHECK(strcmp(VERSION_ROM_ROOT, "roms") == 0);
    }

    {   /* folder layout fixture, never the user's ROM tree */
        char dir[256], game[300], loose[300], a[340], b[340], pth[340];
        VersionScanItem items[16];
        int n, folders = 0, looseN = 0, patches = 0, roms = 0;
        snprintf(dir, sizeof(dir), "/tmp/nso-verscan-%d", (int)getpid());
        snprintf(game, sizeof(game), "%s/FinalFight3", dir);
        snprintf(loose, sizeof(loose), "%s/Loose (USA).sfc", dir);
        if (mkdir(dir, 0755) != 0 || mkdir(game, 0755) != 0) {
            fprintf(stderr, "cannot create fixture %s: %s\n", dir, strerror(errno));
            fails++;
        } else {
            snprintf(a, sizeof(a), "%s/Final Fight 3 (USA).sfc", game);
            snprintf(b, sizeof(b), "%s/Final Fight 3 (USA) (FastRom).sfc", game);
            snprintf(pth, sizeof(pth), "%s/Final Fight 3 (USA) (patched).ips", game);
            CHECK(write_bytes(a, "rom-a", 5) == 0);
            CHECK(write_bytes(b, "rom-b", 5) == 0);
            CHECK(write_bytes(pth, "PATCH", 5) == 0);
            CHECK(write_bytes(loose, "rom-a", 5) == 0);
            n = Version_ScanDir(dir, "SNES", items, 16);
            CHECK(n == 4);
            for (int i = 0; i < n; i++) {
                if (items[i].folder[0]) folders++;
                else looseN++;
                if (items[i].isPatch) patches++;
                else roms++;
                CHECK(strncmp(items[i].rel, "roms/SNES/", 10) == 0);
            }
            CHECK(folders == 3 && looseN == 1 && patches == 1 && roms == 3);
            {   /* labels come from filename tags */
                VersionInfo v;
                Version_Parse(NULL, "roms/SNES/FinalFight3/Final Fight 3 (USA) (FastRom).sfc", "snes", NULL, NULL, &v);
                CHECK(strstr(v.label, "USA") && strstr(v.label, "FastRom"));
            }
            unlink(a); unlink(b); unlink(pth); unlink(loose);
            rmdir(game); rmdir(dir);
        }
    }

    if (fails) { fprintf(stderr, "version_scan_test: %d failed\n", fails); return 1; }
    printf("version_scan_test: ok\n");
    return 0;
}
