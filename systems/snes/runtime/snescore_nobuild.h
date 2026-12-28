/* snescore_nobuild.h - NSO SNES framework (snescore): shared nobuild helpers
 * for systems/snes/build.c, the single SNES build recipe.
 *
 * Include after nobuild.h (with NOBUILD_IMPLEMENTATION). Header-only.
 *
 *   SNESCORE_CFLAGS              the common C23 module flags:
 *                               -std=c23 -O3 -Wall -Wextra -Werror -fPIC
 *                               -fvisibility=hidden, plus the feature macros
 *   snescore_nb_nso_dir(game)    $NSO_DIR, or stop with "<game>: set NSO_DIR ..."
 *   snescore_nb_runtime_include()  "-I$NSO_DIR/systems/snes/runtime"
 *   snescore_nb_raylib_include()   "-I$RAYLIB_INC" (default /usr/local/include)
 *   snescore_nb_cc()             $CC, default clang
 *   snescore_nb_newer(path, obj) path exists and is newer than obj
 *   snescore_nb_snescore_changed(obj)  a systems/snes/runtime/snescore_* file is newer than obj
 *   snescore_nb_host_changed(game, obj)  sdk/nsomod.h or sdk/nsomod_glue.h is newer than obj
 *   snescore_nb_embed_rom(rom, symbol, skip, limit)
 *                               extract an asset slice from the ROM and bake
 *                               only that slice into build/embedded_rom.c as
 *                               "const unsigned char <symbol>[]" and
 *                               "const unsigned int <symbol>_len"; skip bytes
 *                               are dropped first (e.g. a copier header), at
 *                               most limit bytes are baked (0: to EOF). Never
 *                               pass 0, 0 to embed the whole ROM container.
 *                               Returns 1 when the file changed.
 *   snescore_nb_export_map(), snescore_nb_version_script()  shared runtime/export.map
 *                               and the matching linker flag
 */
#ifndef SNESCORE_NOBUILD_H
#define SNESCORE_NOBUILD_H

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SNESCORE_CFLAGS \
    "-std=c23", "-O3", "-Wall", "-Wextra", "-Werror", "-fPIC", "-fvisibility=hidden", \
    "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2"


static inline const char *snescore_nb_nso_dir(const char *game)
{
    const char *d = getenv("NSO_DIR");
    if (!d || !d[0]) {
        fprintf(stderr, "%s: set NSO_DIR to the NSO tree (it holds sdk/nsomod.h and nobuild.h)\n", game);
        exit(1);
    }
    return d;
}

static inline Cstr snescore_nb_export_map(void)
{
    return PATH(snescore_nb_nso_dir("snescore"), "systems", "snes", "runtime", "export.map");
}

static inline Cstr snescore_nb_version_script(void)
{
    return CONCAT("-Wl,--version-script=", snescore_nb_export_map());
}

static inline const char *snescore_nb_cc(void)
{
    const char *c = getenv("CC");
    return c && c[0] ? c : "clang";
}

static inline Cstr snescore_nb_runtime_include(void)
{
    return CONCAT("-I", snescore_nb_nso_dir("snescore"), "/systems/snes/runtime");
}

static inline Cstr snescore_nb_raylib_include(void)
{
    const char *d = getenv("RAYLIB_INC");
    return CONCAT("-I", d && d[0] ? d : "/usr/local/include");
}

static inline bool snescore_nb_newer(Cstr path, Cstr obj)
{
    return PATH_EXISTS(path) && (!PATH_EXISTS(obj) || is_path1_modified_after_path2(path, obj));
}

/* Any change in the shared SNES framework rebuilds the object. Add new
 * snescore_* files here as the framework grows. */
static inline bool snescore_nb_snescore_changed(Cstr obj)
{
    static const Cstr files[] = {
        "snescore_pad.h", "snescore_audio.h", "snescore_pixels.h", "snescore_nobuild.h",
        "snescore_cyc.h", "snescore_cyc_port.h", "snescore_hw/snescore_rtl.h", "snescore_hw/snescore_rtl.c",
    };
    const char *rt = PATH(snescore_nb_nso_dir("snescore"), "systems", "snes", "runtime");
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        if (snescore_nb_newer(PATH(rt, files[i]), obj)) {
            return true;
        }
    }
    return false;
}

static inline bool snescore_nb_host_changed(const char *game, Cstr obj)
{
    const char *nso = snescore_nb_nso_dir(game);
    Cstr host = PATH(nso, "sdk", "nsomod.h");
    if (!PATH_EXISTS(host)) {
        fprintf(stderr, "%s: %s not found (NSO_DIR must be the NSO tree)\n", game, host);
        exit(1);
    }
    return snescore_nb_newer(host, obj) || snescore_nb_newer(PATH(nso, "sdk", "nsomod_glue.h"), obj);
}

static inline bool snescore_nb_files_equal(Cstr a_path, Cstr b_path)
{
    FILE *a = fopen(a_path, "rb");
    FILE *b = fopen(b_path, "rb");
    int x, y;
    bool equal = true;
    if (!a || !b) {
        equal = false;
    } else {
        do {
            x = fgetc(a);
            y = fgetc(b);
            if (x != y) {
                equal = false;
                break;
            }
        } while (x != EOF);
    }
    if (a) fclose(a);
    if (b) fclose(b);
    return equal;
}

/* Build-time asset baking: extract only the bytes the module needs into a C
 * array and never open the ROM file at runtime. Do not embed the whole ROM
 * container (copier header, unused regions); pass the asset slice via
 * skip/limit. rom == NULL bakes a single 0 byte (a build without a ROM, which
 * cannot start a game). */
static inline int snescore_nb_embed_rom(const char *rom, const char *symbol, size_t skip, size_t limit)
{
    const Cstr output_path = "build/embedded_rom.c";
    const Cstr temporary_path = "build/embedded_rom.c.tmp";
    FILE *output = fopen(temporary_path, "w");
    unsigned length = 0;
    int column = 0, byte;

    if (!output) {
        PANIC("cannot write %s: %s", temporary_path, strerror(errno));
    }
    fputs("/* Baked by nobuild from assets extracted from the ROM at build time. */\n", output);
    fprintf(output, "const unsigned char %s[] = {\n", symbol);
    if (rom) {
        FILE *input = fopen(rom, "rb");
        if (!input) {
            PANIC("cannot read ROM %s: %s", rom, strerror(errno));
        }
        if (skip && fseek(input, (long)skip, SEEK_SET) != 0) {
            PANIC("cannot seek in ROM %s", rom);
        }
        while ((!limit || length < limit) && (byte = fgetc(input)) != EOF) {
            fprintf(output, "0x%02x,", byte);
            ++length;
            if (++column == 16) {
                fputc('\n', output);
                column = 0;
            }
        }
        fclose(input);
    } else {
        fputs("0,\n", output);
    }
    if (column) {
        fputc('\n', output);
    }
    fprintf(output, "};\nconst unsigned int %s_len = %u;\n", symbol, length);
    if (fclose(output) != 0) {
        PANIC("could not finish writing %s: %s", temporary_path, strerror(errno));
    }
    if (PATH_EXISTS(output_path) && snescore_nb_files_equal(output_path, temporary_path)) {
        RM(temporary_path);
        return 0;
    }
    RENAME(temporary_path, output_path);
    return 1;
}

#endif /* SNESCORE_NOBUILD_H */
