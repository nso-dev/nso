/* rom-folders-key.c - print Version_Parse base/key and a FinalFight3-style
 * folder name for each filename. Used by tools/rom-folders.sh.
 * Usage: rom-folders-key SYSID
 *   Reads one filename (or path) per line on stdin.
 *   Prints: name<TAB>kind<TAB>base<TAB>key<TAB>folder
 *   kind is rom, patch, or skip. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#define VERSION_IMPLEMENTATION
#include "version.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static int ends_fold(const char *name, const char *ext)
{
    size_t n, e, i;
    if (!name || !ext) return 0;
    n = strlen(name);
    e = strlen(ext);
    if (e > n) return 0;
    for (i = 0; i < e; i++) {
        unsigned char a = (unsigned char)name[n - e + i];
        unsigned char b = (unsigned char)ext[i];
        if (tolower(a) != tolower(b)) return 0;
    }
    return 1;
}

static const char *sys_canon(const char *s)
{
    if (!s || !s[0]) return "";
    if (strcmp(s, "snes") == 0 || strcasecmp(s, "SNES") == 0) return "snes";
    if (strcmp(s, "nes") == 0 || strcasecmp(s, "NES") == 0) return "nes";
    if (strcmp(s, "megadrive") == 0 || strcasecmp(s, "MegaDrive") == 0
        || strcasecmp(s, "Genesis") == 0 || strcasecmp(s, "MD") == 0)
        return "megadrive";
    if (strcmp(s, "n64") == 0 || strcasecmp(s, "N64") == 0
        || strcasecmp(s, "Nintendo 64") == 0)
        return "n64";
    if (strcmp(s, "gamecube") == 0 || strcasecmp(s, "GameCube") == 0
        || strcasecmp(s, "GC") == 0)
        return "gamecube";
    if (strcmp(s, "dreamcast") == 0 || strcasecmp(s, "Dreamcast") == 0
        || strcasecmp(s, "DC") == 0)
        return "dreamcast";
    if (strcmp(s, "neogeo") == 0 || strcasecmp(s, "NEOGEO") == 0
        || strcasecmp(s, "Neo Geo") == 0)
        return "neogeo";
    if (strcmp(s, "psx") == 0 || strcasecmp(s, "PSX") == 0
        || strcasecmp(s, "PS1") == 0 || strcasecmp(s, "PlayStation") == 0)
        return "psx";
    return s;
}

/* Extra extensions used in this tree but not in Version_IsRomExt. */
static int is_sys_rom_ext(const char *sysId, const char *name)
{
    if (Version_IsRomExt(name)) return 1;
    if (strcmp(sysId, "neogeo") == 0)
        return ends_fold(name, ".neo") || ends_fold(name, ".zip");
    if (strcmp(sysId, "dreamcast") == 0)
        return ends_fold(name, ".cdi") || ends_fold(name, ".gdi");
    if (strcmp(sysId, "psx") == 0)
        return ends_fold(name, ".m3u") || ends_fold(name, ".pbp")
            || ends_fold(name, ".img");
    return 0;
}

static int is_save_or_meta(const char *name)
{
    static const char *const ext[] = {
        ".srm", ".sav", ".eep", ".fla", ".mpk", ".sra", ".rtc",
        ".state", ".st0", ".st1", ".st2", ".ss0", ".ss1",
        ".cfg", ".txt", ".ini", ".dat", ".log", ".lo",
        NULL
    };
    int i;
    for (i = 0; ext[i]; i++) if (ends_fold(name, ext[i])) return 1;
    return 0;
}

/* BIOS / emulator files that sit loose in a system dir and are not games. */
static int is_bios_name(const char *base)
{
    static const char *const names[] = {
        "dc_boot.bin", "dc_flash.bin", "emu.cfg",
        "boot.rom", "boot1.rom", "boot2.rom", "boot.bin",
        "bios.bin", "bios.rom", "ip.bin",
        "000-lo.lo", "sbi.zip",
        NULL
    };
    int i;
    for (i = 0; names[i]; i++) if (strcasecmp(base, names[i]) == 0) return 1;
    if (strncasecmp(base, "scph", 4) == 0 && ends_fold(base, ".bin")) return 1;
    if (strncasecmp(base, "bios", 4) == 0) return 1;
    return 0;
}

static void folder_from_base(const char *base, const char *fallback,
                             char *dst, size_t n)
{
    size_t o = 0;
    const char *s = (base && base[0]) ? base : fallback;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!s) return;
    for (; *s && o + 1 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (isalnum(c)) dst[o++] = (char)c;
    }
    dst[o] = '\0';
    if (!dst[0] && fallback && fallback[0] && fallback != base)
        folder_from_base(NULL, fallback, dst, n);
    if (!dst[0] && n > 7) snprintf(dst, n, "Unknown");
}

int main(int argc, char **argv)
{
    const char *sysId;
    char line[1024];
    if (argc < 2) {
        fprintf(stderr, "usage: rom-folders-key SYSID\n");
        return 2;
    }
    sysId = sys_canon(argv[1]);
    while (fgets(line, sizeof(line), stdin)) {
        char *nl, *name, file[256], stem[256];
        const char *kind;
        VersionInfo v;
        char folder[VERSION_NAME];
        nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        if (line[0] == '\0') continue;
        name = strrchr(line, '/');
        name = name ? name + 1 : line;
        Version_FileName(name, file, sizeof(file));
        Version_FileStem(name, stem, sizeof(stem));
        if (is_save_or_meta(file) || is_bios_name(file)) kind = "skip";
        else if (Version_IsPatchExt(file)) kind = "patch";
        else if (is_sys_rom_ext(sysId, file)) kind = "rom";
        else kind = "skip";
        memset(&v, 0, sizeof(v));
        /* Title is the stem so unknown extensions (.neo, .cdi, …) are not kept in the base. */
        Version_Parse(stem, file, sysId, NULL, NULL, &v);
        folder_from_base(v.base[0] ? v.base : stem, stem, folder, sizeof(folder));
        printf("%s\t%s\t%s\t%s\t%s\n",
               file,
               kind,
               v.base[0] ? v.base : stem,
               v.key[0] ? v.key : folder,
               folder);
    }
    return 0;
}
