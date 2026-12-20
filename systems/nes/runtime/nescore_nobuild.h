/* nescore_nobuild.h - NSO NES framework (nescore): shared nobuild helpers
 * for the NES ports' build recipes (systems/nes/repos/<game>/nobuild.c).
 *
 * Include after nobuild.h (with NOBUILD_IMPLEMENTATION). Header-only; the
 * ports' nobuild.c files are compiled with -I$NSO_DIR, so they include it as
 * "systems/nes/runtime/nescore_nobuild.h".
 *
 *   NESCORE_CFLAGS              the common C23 module flags:
 *                               -std=c23 -O3 -Wall -Wextra -Werror -fPIC
 *                               -fvisibility=hidden, plus the feature macros
 *   nescore_nb_nso_dir(game)    $NSO_DIR, or stop with "<game>: set NSO_DIR ..."
 *   nescore_nb_runtime_include()  "-I$NSO_DIR/systems/nes/runtime"
 *   nescore_nb_raylib_include()   "-I$RAYLIB_INC" (default /usr/local/include)
 *   nescore_nb_cc()             $CC, default cc
 *   nescore_nb_newer(path, obj) path exists and is newer than obj
 *   nescore_nb_nescore_changed(obj)  a systems/nes/runtime/nescore_* file is newer than obj
 *   nescore_nb_host_changed(game, obj)  sdk/nsomod.h or sdk/nsomod_glue.h is newer than obj
 *   nescore_nb_embed_rom(rom, symbol, skip, limit)
 *                               bake ROM bytes into build/embedded_rom.c as
 *                               "const unsigned char <symbol>[]" and
 *                               "const unsigned int <symbol>_len"; skip bytes
 *                               are dropped first (the iNES header), at most
 *                               limit bytes are baked (0: all). Returns 1 when
 *                               the file changed.
 *   NESCORE_NB_EXPORT_MAP, NESCORE_NB_VERSION_SCRIPT   module/export.map and
 *                               the matching linker flag
 */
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

#define NESCORE_NB_EXPORT_MAP "module/export.map"
#define NESCORE_NB_VERSION_SCRIPT "-Wl,--version-script=" NESCORE_NB_EXPORT_MAP

static inline const char *nescore_nb_nso_dir(const char *game)
{
    const char *d = getenv("NSO_DIR");
    if (!d || !d[0]) {
        fprintf(stderr, "%s: set NSO_DIR to the NSO tree (it holds sdk/nsomod.h and nobuild.h)\n", game);
        exit(1);
    }
    return d;
}

static inline const char *nescore_nb_cc(void)
{
    const char *c = getenv("CC");
    return c && c[0] ? c : "cc";
}

static inline Cstr nescore_nb_runtime_include(void)
{
    return CONCAT("-I", nescore_nb_nso_dir("nescore"), "/systems/nes/runtime");
}

static inline Cstr nescore_nb_raylib_include(void)
{
    const char *d = getenv("RAYLIB_INC");
    return CONCAT("-I", d && d[0] ? d : "/usr/local/include");
}

static inline bool nescore_nb_newer(Cstr path, Cstr obj)
{
    return PATH_EXISTS(path) && (!PATH_EXISTS(obj) || is_path1_modified_after_path2(path, obj));
}

/* Any change in the shared NES framework rebuilds the object. */
static inline bool nescore_nb_nescore_changed(Cstr obj)
{
    static const Cstr files[] = {
        "nes_limits.h",
        "nescore_ppu.c", "nescore_ppu.h", "nescore_video.c", "nescore_video.h",
        "nescore_apu.c", "nescore_apu.h", "nescore_mmc3.c", "nescore_mmc3.h",
        "nescore_pad.h", "nescore_audio.h", "nescore_pixels.h",
        "nescore_ctx.c", "nescore_ctx.h", "nescore_runner.h",
        "nescore_snap.c", "nescore_snap.h", "nescore_nobuild.h",
    };
    const char *rt = PATH(nescore_nb_nso_dir("nescore"), "systems", "nes", "runtime");
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        if (nescore_nb_newer(PATH(rt, files[i]), obj)) {
            return true;
        }
    }
    return false;
}

static inline bool nescore_nb_host_changed(const char *game, Cstr obj)
{
    const char *nso = nescore_nb_nso_dir(game);
    Cstr host = PATH(nso, "sdk", "nsomod.h");
    if (!PATH_EXISTS(host)) {
        fprintf(stderr, "%s: %s not found (NSO_DIR must be the NSO tree)\n", game, host);
        exit(1);
    }
    return nescore_nb_newer(host, obj) || nescore_nb_newer(PATH(nso, "sdk", "nsomod_glue.h"), obj);
}

static inline bool nescore_nb_files_equal(Cstr a_path, Cstr b_path)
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

/* Build-time ROM baking: the module carries the ROM as a C array and never
 * opens a ROM file at runtime. rom == NULL bakes a single 0 byte (a build
 * without a ROM, which cannot start a game). */
static inline int nescore_nb_embed_rom(const char *rom, const char *symbol, size_t skip, size_t limit)
{
    const Cstr output_path = "build/embedded_rom.c";
    const Cstr temporary_path = "build/embedded_rom.c.tmp";
    FILE *output = fopen(temporary_path, "w");
    unsigned length = 0;
    int column = 0, byte;

    if (!output) {
        PANIC("cannot write %s: %s", temporary_path, strerror(errno));
    }
    fputs("/* Baked by nobuild from the ROM passed on the first build. */\n", output);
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
    if (PATH_EXISTS(output_path) && nescore_nb_files_equal(output_path, temporary_path)) {
        RM(temporary_path);
        return 0;
    }
    RENAME(temporary_path, output_path);
    return 1;
}

#endif /* NESCORE_NOBUILD_H */
