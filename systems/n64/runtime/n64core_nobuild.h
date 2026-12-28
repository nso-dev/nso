/* n64core_nobuild.h - NSO N64 framework (n64core): shared nobuild helpers
 * for the N64 ports' build recipes (systems/n64/repos/<game>/nobuild.c).
 *
 * Include after nobuild.h (with NOBUILD_IMPLEMENTATION). Header-only; the
 * ports' nobuild.c files are compiled with -I$NSO_DIR, so they include it as
 * "systems/n64/runtime/n64core_nobuild.h".
 *
 *   N64CORE_CFLAGS              the common C23 module flags:
 *                               -std=c23 -O3 -Wall -Wextra -Werror -fPIC
 *                               -fvisibility=hidden, plus the feature macros
 *   n64core_nb_nso_dir(game)    $NSO_DIR, or stop with "<game>: set NSO_DIR ..."
 *   n64core_nb_runtime_include()  "-I$NSO_DIR/systems/n64/runtime"
 *   n64core_nb_raylib_include()   "-I$RAYLIB_INC" (default /usr/local/include)
 *   n64core_nb_cc()             $CC, default cc
 *   n64core_nb_newer(path, obj) path exists and is newer than obj
 *   n64core_nb_n64core_changed(obj)  a systems/n64/runtime/n64core_* file is newer than obj
 *   n64core_nb_host_changed(game, obj)  sdk/nsomod.h or sdk/nsomod_glue.h is newer than obj
 *   n64core_nb_embed_rom(rom, symbol, skip, limit)
 *                               extract an asset slice from the ROM and bake
 *                               only that slice into build/embedded_rom.c as
 *                               "const unsigned char <symbol>[]" and
 *                               "const unsigned int <symbol>_len"; skip bytes
 *                               are dropped first (e.g. a copier header), at
 *                               most limit bytes are baked (0: to EOF). Never
 *                               pass 0, 0 to embed the whole ROM container.
 *                               Returns 1 when the file changed.
 *   N64CORE_NB_EXPORT_MAP, N64CORE_NB_VERSION_SCRIPT   module/export.map and
 *                               the matching linker flag
 */
#ifndef N64CORE_NOBUILD_H
#define N64CORE_NOBUILD_H

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N64CORE_CFLAGS \
    "-std=c23", "-O3", "-Wall", "-Wextra", "-Werror", "-fPIC", "-fvisibility=hidden", \
    "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2"

#define N64CORE_NB_EXPORT_MAP "module/export.map"
#define N64CORE_NB_VERSION_SCRIPT "-Wl,--version-script=" N64CORE_NB_EXPORT_MAP

static inline const char *n64core_nb_nso_dir(const char *game)
{
    const char *d = getenv("NSO_DIR");
    if (!d || !d[0]) {
        fprintf(stderr, "%s: set NSO_DIR to the NSO tree (it holds sdk/nsomod.h and nobuild.h)\n", game);
        exit(1);
    }
    return d;
}

static inline const char *n64core_nb_cc(void)
{
    const char *c = getenv("CC");
    return c && c[0] ? c : "cc";
}

static inline Cstr n64core_nb_runtime_include(void)
{
    return CONCAT("-I", n64core_nb_nso_dir("n64core"), "/systems/n64/runtime");
}

static inline Cstr n64core_nb_raylib_include(void)
{
    const char *d = getenv("RAYLIB_INC");
    return CONCAT("-I", d && d[0] ? d : "/usr/local/include");
}

static inline bool n64core_nb_newer(Cstr path, Cstr obj)
{
    return PATH_EXISTS(path) && (!PATH_EXISTS(obj) || is_path1_modified_after_path2(path, obj));
}

/* Any change in the shared N64 framework rebuilds the object. Add new
 * n64core_* files here as the framework grows. */
static inline bool n64core_nb_n64core_changed(Cstr obj)
{
    static const Cstr files[] = {
        "n64core_pad.h", "n64core_audio.h", "n64core_pixels.h", "n64core_recomp.h", "n64core_os.h", "n64core_rsp_rdp.h", "n64core_port.h", "recomp.h", "n64core_nobuild.h",
    };
    const char *rt = PATH(n64core_nb_nso_dir("n64core"), "systems", "n64", "runtime");
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
        if (n64core_nb_newer(PATH(rt, files[i]), obj)) {
            return true;
        }
    }
    return false;
}

static inline bool n64core_nb_host_changed(const char *game, Cstr obj)
{
    const char *nso = n64core_nb_nso_dir(game);
    Cstr host = PATH(nso, "sdk", "nsomod.h");
    if (!PATH_EXISTS(host)) {
        fprintf(stderr, "%s: %s not found (NSO_DIR must be the NSO tree)\n", game, host);
        exit(1);
    }
    return n64core_nb_newer(host, obj) || n64core_nb_newer(PATH(nso, "sdk", "nsomod_glue.h"), obj);
}

static inline bool n64core_nb_files_equal(Cstr a_path, Cstr b_path)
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
static inline int n64core_nb_embed_rom(const char *rom, const char *symbol, size_t skip, size_t limit)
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
    if (PATH_EXISTS(output_path) && n64core_nb_files_equal(output_path, temporary_path)) {
        RM(temporary_path);
        return 0;
    }
    RENAME(temporary_path, output_path);
    return 1;
}


/* Fast C23 #embed build-time asset baking: skips the N64 ROM header/IPL3
 * container, normalizes .v64/.n64 to big-endian, writes build/embedded_assets.bin
 * and a 6-line build/embedded_rom.c using C23 #embed. */
static inline int n64core_nb_embed_rom_bin(const char *rom, const char *symbol, size_t skip, size_t limit)
{
    const Cstr bin_path = "build/embedded_assets.bin";
    const Cstr c_path   = "build/embedded_rom.c";
    FILE *in = fopen(rom, "rb");
    if (!in) PANIC("cannot read ROM %s: %s", rom, strerror(errno));
    unsigned char magic[4] = {0};
    if (fread(magic, 1u, 4u, in) != 4u) PANIC("short header read on %s", rom);
    if (fseek(in, 0, SEEK_END) != 0) PANIC("cannot seek ROM %s", rom);
    long total = ftell(in);
    if (total < 0 || (size_t)total <= skip) PANIC("ROM %s smaller than skip", rom);
    size_t n = (size_t)total - skip;
    if (limit && limit < n) n = limit;
    if (fseek(in, (long)skip, SEEK_SET) != 0) PANIC("cannot seek ROM %s", rom);
    unsigned char *buf = malloc(n);
    if (!buf) PANIC("out of memory baking %s", rom);
    if (fread(buf, 1u, n, in) != n) PANIC("short read on %s", rom);
    fclose(in);
    if (magic[0] == 0x37u && magic[1] == 0x80u) {
        for (size_t i = 0u; i + 1u < n; i += 2u) {
            unsigned char t = buf[i]; buf[i] = buf[i + 1u]; buf[i + 1u] = t;
        }
    } else if (magic[0] == 0x40u && magic[1] == 0x12u) {
        for (size_t i = 0u; i + 3u < n; i += 4u) {
            unsigned char t0 = buf[i], t1 = buf[i + 1u];
            buf[i] = buf[i + 3u]; buf[i + 1u] = buf[i + 2u];
            buf[i + 2u] = t1; buf[i + 3u] = t0;
        }
    }
    FILE *bout = fopen(bin_path, "wb");
    if (!bout || fwrite(buf, 1u, n, bout) != n || fclose(bout) != 0)
        PANIC("cannot write %s", bin_path);
    free(buf);

    FILE *cout = fopen(c_path, "w");
    if (!cout) PANIC("cannot write %s", c_path);
    fprintf(cout,
            "/* Baked by nobuild from ROM asset slice at build time (C23 #embed). */\n"
            "const unsigned char %s[] = {\n"
            "#embed \"embedded_assets.bin\"\n"
            "};\n"
            "const unsigned int %s_len = %zuu;\n",
            symbol, symbol, n);
    if (fclose(cout) != 0) PANIC("cannot finish %s", c_path);
    return 1;
}

#endif /* N64CORE_NOBUILD_H */
