/* nescore_nobuild.h - NSO NES framework (nescore): shared nobuild helpers.
 * Include after nobuild.h (with NOBUILD_IMPLEMENTATION). */
#ifndef NESCORE_NOBUILD_H
#define NESCORE_NOBUILD_H

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NESCORE_CFLAGS \
    "-std=c23", "-O3", "-Wall", "-Wextra", "-Werror", "-fPIC", "-fvisibility=hidden", \
    "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2"

static inline const char *nescore_nb_nso_dir(const char *game)
{
    const char *d = getenv("NSO_DIR");
    if (!d || !d[0]) {
        fprintf(stderr, "%s: set NSO_DIR to the NSO tree\n", game);
        exit(1);
    }
    return d;
}

static inline const char *nescore_nb_cc(void)
{
    const char *c = getenv("CC");
    return c && c[0] ? c : "clang";
}

static inline Cstr nescore_nb_runtime_include(void)
{
    return CONCAT("-I", nescore_nb_nso_dir("nescore"), "/systems/nes/runtime");
}

static inline Cstr nescore_nb_raylib_include(void)
{
    const char *inc = getenv("RAYLIB_INC");
    return CONCAT("-I", (inc && inc[0]) ? inc : "/usr/local/include");
}

static inline bool nescore_nb_newer(Cstr path, Cstr obj)
{
    return PATH_EXISTS(path) && is_path1_modified_after_path2(path, obj);
}

static inline bool nescore_nb_dir_newer(Cstr dirpath, Cstr obj)
{
    bool newer = false;
    FOREACH_FILE_IN_DIR(name, dirpath, {
        if (!newer && strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            Cstr path = PATH(dirpath, name);
            if (IS_DIR(path)) {
                newer = name[0] != '.' && strcmp(name, "build") != 0 &&
                        nescore_nb_dir_newer(path, obj);
            } else {
                newer = nescore_nb_newer(path, obj);
            }
        }
    });
    return newer;
}

static inline bool nescore_nb_nescore_changed(Cstr obj)
{
    Cstr dir = PATH(nescore_nb_nso_dir("nescore"), "systems", "nes", "runtime");
    return nescore_nb_dir_newer(dir, obj);
}

static inline bool nescore_nb_host_changed(const char *game, Cstr obj)
{
    const char *nso = nescore_nb_nso_dir(game);
    return nescore_nb_newer(PATH(nso, "sdk", "nsomod.h"), obj) ||
           nescore_nb_newer(PATH(nso, "sdk", "nsomod_glue.h"), obj);
}

static inline bool nescore_nb_files_equal(Cstr a, Cstr b)
{
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    bool same = false;
    if (fa && fb) {
        int ca, cb;
        do { ca = fgetc(fa); cb = fgetc(fb); } while (ca == cb && ca != EOF);
        same = (ca == cb);
    }
    if (fa) fclose(fa);
    if (fb) fclose(fb);
    return same;
}

static inline int nescore_nb_embed_rom(const char *rom, const char *symbol,
                                       size_t skip, size_t limit, Cstr output_path)
{
    const Cstr temporary_path = CONCAT(output_path, ".tmp");
    FILE *output = fopen(temporary_path, "w");
    unsigned length = 0;
    int column = 0, byte;

    if (!output) PANIC("cannot write %s: %s", temporary_path, strerror(errno));
    fputs("/* Baked by systems/nes/build from cartridge assets extracted from the ROM. */\n", output);
    fprintf(output, "const unsigned char %s[] = {\n", symbol);
    if (rom) {
        FILE *input = fopen(rom, "rb");
        if (!input) PANIC("cannot read ROM %s: %s", rom, strerror(errno));
        if (skip && fseek(input, (long)skip, SEEK_SET) != 0)
            PANIC("cannot seek in ROM %s", rom);
        while ((!limit || length < limit) && (byte = fgetc(input)) != EOF) {
            fprintf(output, "0x%02x,", byte);
            ++length;
            if (++column == 16) { fputc('\n', output); column = 0; }
        }
        fclose(input);
    } else {
        fputs("0,\n", output);
    }
    if (column) fputc('\n', output);
    fprintf(output, "};\nconst unsigned int %s_len = %u;\n", symbol, length);
    if (fclose(output) != 0) PANIC("could not finish writing %s: %s", temporary_path, strerror(errno));
    if (PATH_EXISTS(output_path) && nescore_nb_files_equal(output_path, temporary_path)) {
        RM(temporary_path);
        return 0;
    }
    RENAME(temporary_path, output_path);
    return 1;
}

#endif /* NESCORE_NOBUILD_H */
