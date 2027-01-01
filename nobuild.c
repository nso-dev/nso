/* NSO top-level build driver, implemented with the shared Nobuild helpers. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#define REBUILD_URSELF(binary_path, source_path) \
    CMD(getenv("CC") && getenv("CC")[0] ? getenv("CC") : "clang", "-std=c23", "-O2", \
        "-Wall", "-Wextra", "-Werror", "-o", binary_path, source_path)
#define NOBUILD_IMPLEMENTATION
#include "nobuild.h"

/* System modules are separate repositories: build them only when their folder is present, so NSO
 * builds with no systems/ folder at all. */
#if __has_include("systems/snes/runtime/snescore_cyc_port.h")
/* Shared SNES runtime systems/snes/libsnescore.so (built once for all SNES ports). */
#include "systems/snes/runtime/snescore_nobuild.h"
#include "systems/snes/runtime/snescore_cyc_port.h"
#define NSO_HAVE_SNESCORE 1
#endif

#if __has_include("systems/nes/runtime/nescore_cyc_port.h")
/* Shared NES runtime systems/nes/libnescore.so (built once for all NES ports). */
#include "systems/nes/runtime/nescore_nobuild.h"
#include "systems/nes/runtime/nescore_cyc_port.h"
#define NSO_HAVE_NESCORE 1
#endif

#include <ctype.h>
#include <sys/stat.h>
#include <limits.h>
#include <stdint.h>

#define RAYLIB_WHOLE "-Wl,--whole-archive", "-lraylib", "-Wl,--no-whole-archive"
#define RAYLIB_EXPORT "-Wl,--dynamic-list=objs/raylib.dynlist"
#define RELEASE_LIBS "-L/usr/local/lib", "-Wl,-Bstatic", RAYLIB_WHOLE, "-Wl,-Bdynamic", \
    RAYLIB_EXPORT, "-lGL", "-lX11", "-lXtst", "-lXext", "-lm", "-ldl", "-lpthread"

#define CMD_IN(directory, ...) do { \
    Cstr_Array _args = cstr_array_make(__VA_ARGS__, NULL); \
    run_in(directory, (Cmd){.line = _args}); \
} while (0)

static Cstr cc(void)
{
    Cstr compiler = getenv("CC");
    return compiler && compiler[0] ? compiler : "clang";
}

static void run(Cstr_Array args)
{
    Cmd command = {.line = args};
    INFO("CMD: %s", cmd_show(command));
    cmd_run_sync(command);
}

static void enter_source_dir(void)
{
    char path[PATH_MAX];
    ssize_t size = readlink("/proc/self/exe", path, sizeof path - 1);
    if (size < 0) return;
    path[size] = '\0';
    char *slash = strrchr(path, '/');
    if (!slash) return;
    *slash = '\0';
    SETCWD(path);
}

static Cstr path_basename(Cstr path)
{
    Cstr slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static int path_is_newer(Cstr input, Cstr output)
{
    struct stat input_stat, output_stat;
    if (stat(input, &input_stat) < 0 || stat(output, &output_stat) < 0) return 1;
    return input_stat.st_mtim.tv_sec > output_stat.st_mtim.tv_sec ||
        (input_stat.st_mtim.tv_sec == output_stat.st_mtim.tv_sec &&
         input_stat.st_mtim.tv_nsec > output_stat.st_mtim.tv_nsec);
}

static int signature_matches(Cstr path, Cstr signature)
{
    FILE *file = fopen(path, "r");
    char *line = NULL;
    size_t capacity = 0;
    ssize_t length;
    int matches;
    if (!file) return 0;
    length = getline(&line, &capacity, file);
    if (length > 0 && line[length - 1] == '\n') line[--length] = '\0';
    matches = length >= 0 && strcmp(line, signature) == 0;
    free(line);
    fclose(file);
    return matches;
}

static void write_signature(Cstr path, Cstr signature)
{
    FILE *file = fopen(path, "w");
    if (!file) PANIC("could not write %s: %s", path, strerror(errno));
    if (fprintf(file, "%s\n", signature) < 0) {
        int saved_errno = errno;
        fclose(file);
        PANIC("could not write %s: %s", path, strerror(saved_errno));
    }
    if (fclose(file) != 0)
        PANIC("could not write %s: %s", path, strerror(errno));
}

static int inputs_need_rebuild(Cstr output, Cstr signature_path,
                               Cstr signature, Cstr_Array inputs)
{
    if (!PATH_EXISTS(output) || !signature_matches(signature_path, signature)) return 1;
    for (size_t i = 0; i < inputs.count; ++i) {
        Cstr input = inputs.elems[i];
        if (!PATH_EXISTS(input) || path_is_newer(input, output)) return 1;
    }
    return 0;
}

static int depfile_needs_rebuild(Cstr depfile, Cstr output)
{
    FILE *file = fopen(depfile, "r");
    char dependencies[262144];
    size_t length = 0;
    int c, colon_seen = 0;
    char *save = NULL;
    if (!file) return 1;
    while ((c = fgetc(file)) != EOF) {
        if (!colon_seen) {
            if (c == ':') colon_seen = 1;
            continue;
        }
        if (c == '\\') {
            int next = fgetc(file);
            if (next == '\n') continue;
            if (next == EOF) break;
            if (length + 2 >= sizeof dependencies) PANIC("dependency file too large: %s", depfile);
            dependencies[length++] = (char)c;
            dependencies[length++] = (char)next;
            continue;
        }
        if (c == '\n') break;
        if (c == '\r') continue;
        if (length + 1 >= sizeof dependencies) PANIC("dependency file too large: %s", depfile);
        dependencies[length++] = (char)c;
    }
    fclose(file);
    if (!colon_seen) return 1;
    dependencies[length] = '\0';
    for (char *input = strtok_r(dependencies, " \t", &save); input;
         input = strtok_r(NULL, " \t", &save)) {
        if (!PATH_EXISTS(input) || path_is_newer(input, output)) return 1;
    }
    return 0;
}

static int object_needs_rebuild(Cstr output, Cstr depfile,
                                Cstr signature_path, Cstr signature)
{
    if (!PATH_EXISTS(output) || !PATH_EXISTS(depfile) ||
        !signature_matches(signature_path, signature)) return 1;
    return depfile_needs_rebuild(depfile, output);
}

static void run_if_inputs_changed(Cstr output, Cstr signature_path,
                                  Cstr_Array args, Cstr_Array inputs)
{
    Cstr signature = cstr_array_join("\x1f", args);
    if (!inputs_need_rebuild(output, signature_path, signature, inputs)) {
        INFO("Up to date: %s", output);
        return;
    }
    run(args);
    write_signature(signature_path, signature);
}

static void rebuild_if_header_changed(int argc, char **argv)
{
    if (!is_path1_modified_after_path2("nobuild.h", argv[0])) return;
    Cstr binary = argv[0];
    RENAME(binary, CONCAT(binary, ".old"));
    REBUILD_URSELF(binary, "nobuild.c");
    Cmd rerun = {
        .line = {
            .elems = (Cstr *)argv,
            .count = (size_t)argc,
        },
    };
    INFO("CMD: %s", cmd_show(rerun));
    cmd_run_sync(rerun);
    exit(EXIT_SUCCESS);
}

static int has_prefix(Cstr text, Cstr prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static int name_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The names of raylib's public API (every RLAPI function of raylib.h and rlgl.h) plus the host symbols of
 * tools/host-exports.txt, one per line, as an ld --dynamic-list: nso links raylib whole and exports exactly
 * these, so a port module (sdk/nsomod.h, "Shared raylib") calls NSO's own raylib and rlgl, in NSO's GL
 * context, without linking raylib itself. */
static void write_dynlist(Cstr output, Cstr host_exports, Cstr_Array headers)
{
    char **names = NULL, *line = NULL;
    size_t count = 0, capacity = 0, line_capacity = 0, unique = 0;
    ssize_t length;
    for (size_t i = 0; i <= headers.count; ++i) {
        Cstr path = i < headers.count ? headers.elems[i] : host_exports;
        FILE *file = fopen(path, "r");
        if (!file) PANIC("could not read %s: %s", path, strerror(errno));
        while ((length = getline(&line, &line_capacity, file)) >= 0) {
            while (length > 0 && isspace((unsigned char)line[length - 1])) line[--length] = '\0';
            char *start = line, *end = NULL;
            if (i < headers.count) {
                char *paren = has_prefix(line, "RLAPI") ? strchr(line, '(') : NULL;
                if (!paren) continue;
                end = paren;
                while (end > line && end[-1] == ' ') --end;
                start = end;
                while (start > line && (isalnum((unsigned char)start[-1]) || start[-1] == '_')) --start;
                if (start == end || start == line || (start[-1] != ' ' && start[-1] != '*') ||
                    isdigit((unsigned char)*start)) continue;
            } else {
                end = line + length;
                if (start == end || isdigit((unsigned char)*start)) continue;
                for (char *p = start; p < end; ++p)
                    if (!isalnum((unsigned char)*p) && *p != '_') { end = NULL; break; }
                if (!end) continue;
            }
            if (count == capacity) {
                capacity = capacity ? capacity * 2 : 1024;
                names = realloc(names, capacity * sizeof *names);
                if (!names) PANIC("out of memory");
            }
            names[count++] = strndup(start, (size_t)(end - start));
        }
        fclose(file);
    }
    free(line);
    qsort(names, count, sizeof *names, name_cmp);
    FILE *out = fopen(output, "w");
    if (!out) PANIC("could not write %s: %s", output, strerror(errno));
    fprintf(out, "/* Generated by nobuild from raylib's API headers and %s: exported to port modules. */\n{\n", host_exports);
    for (size_t i = 0; i < count; ++i) {
        if (i && strcmp(names[i], names[i - 1]) == 0) continue;
        fprintf(out, "    %s;\n", names[i]);
        ++unique;
    }
    fputs("};\n", out);
    if (fclose(out) != 0) PANIC("could not write %s: %s", output, strerror(errno));
    for (size_t i = 0; i < count; ++i) free(names[i]);
    free(names);
    INFO("Wrote %s (%zu names)", output, unique);
}

static void build_dynlist(void)
{
    Cstr include_dir = getenv("RAYLIB_INC");
    if (!include_dir || !include_dir[0]) include_dir = "/usr/local/include";
    Cstr output = "objs/raylib.dynlist";
    Cstr_Array headers = cstr_array_make(CONCAT(include_dir, "/raylib.h"), CONCAT(include_dir, "/rlgl.h"), NULL);
    Cstr_Array inputs = cstr_array_make("tools/host-exports.txt", headers.elems[0], headers.elems[1], NULL);
    Cstr signature = cstr_array_join("\x1f", inputs);
    MKDIRS("objs");
    if (!inputs_need_rebuild(output, "objs/raylib-dynlist.flags", signature, inputs)) {
        INFO("Up to date: %s", output);
        return;
    }
    write_dynlist(output, "tools/host-exports.txt", headers);
    write_signature("objs/raylib-dynlist.flags", signature);
}

static void put_u32(FILE *file, uint32_t value)
{
    unsigned char bytes[4] = { (unsigned char)value, (unsigned char)(value >> 8),
                               (unsigned char)(value >> 16), (unsigned char)(value >> 24) };
    if (fwrite(bytes, 1, 4, file) != 4) PANIC("could not write the asset pack: %s", strerror(errno));
}

/* The UI asset blob: "NSOAS01\0", count, header length, data offset, then per file (path offset, data offset,
 * size), the NUL-terminated paths (padded to 4) and the files (each 4-aligned). */
static void write_assets_pack(Cstr output, Cstr_Array files)
{
    size_t count = files.count, strtab = 0, payload = 0;
    uint32_t *path_offset = calloc(count, sizeof *path_offset), *data_offset = calloc(count, sizeof *data_offset);
    long *size = calloc(count, sizeof *size);
    if (!path_offset || !data_offset || !size) PANIC("out of memory");
    for (size_t i = 0; i < count; ++i) {
        FILE *file = fopen(files.elems[i], "rb");
        if (!file) PANIC("asset pack: missing %s", files.elems[i]);
        fseek(file, 0, SEEK_END);
        size[i] = ftell(file);
        fclose(file);
        path_offset[i] = (uint32_t)strtab;
        strtab += strlen(files.elems[i]) + 1;
    }
    size_t header_length = 8 + 4 + 4 + 4 + count * 12;
    strtab += (4 - (header_length + strtab) % 4) % 4;
    size_t first_data = header_length + strtab;
    for (size_t i = 0; i < count; ++i) {
        payload += (4 - payload % 4) % 4;
        data_offset[i] = (uint32_t)(first_data + payload);
        payload += (size_t)size[i];
    }
    FILE *out = fopen(output, "wb");
    if (!out) PANIC("could not write %s: %s", output, strerror(errno));
    fwrite("NSOAS01", 1, 8, out);
    put_u32(out, (uint32_t)count);
    put_u32(out, (uint32_t)header_length);
    put_u32(out, (uint32_t)first_data);
    for (size_t i = 0; i < count; ++i) {
        put_u32(out, path_offset[i]);
        put_u32(out, data_offset[i]);
        put_u32(out, (uint32_t)size[i]);
    }
    size_t written = 0;
    for (size_t i = 0; i < count; ++i) {
        fwrite(files.elems[i], 1, strlen(files.elems[i]) + 1, out);
        written += strlen(files.elems[i]) + 1;
    }
    for (; written < strtab; ++written) fputc(0, out);
    size_t position = 0;
    for (size_t i = 0; i < count; ++i) {
        for (; position % 4; ++position) fputc(0, out);
        FILE *file = fopen(files.elems[i], "rb");
        char buffer[65536];
        size_t got;
        if (!file) PANIC("asset pack: missing %s", files.elems[i]);
        while ((got = fread(buffer, 1, sizeof buffer, file)) > 0) {
            if (fwrite(buffer, 1, got, out) != got) PANIC("could not write %s: %s", output, strerror(errno));
            position += got;
        }
        fclose(file);
    }
    if (fclose(out) != 0) PANIC("could not write %s: %s", output, strerror(errno));
    free(path_offset); free(data_offset); free(size);
    INFO("Packed %zu files -> %s", count, output);
}

static void build_assets_pack(void)
{
    static const Cstr assets[] = {
        "assets/fonts/NotoSansCJKkr-Regular.otf", "assets/fonts/SymbolsNerdFont-Regular.ttf",
        "assets/fonts/LICENSE-NotoSansCJK.txt", "assets/fonts/LICENSE-NerdFonts.txt",
        "assets/ui/gamecube-lines.png",
        "assets/ui/pad-gamecube.png", "assets/ui/pad-n64.png",
        "assets/ui/pad-nes.png", "assets/ui/pad-snes.png", "assets/ui/megadrive-lines.png",
        "systems/nes/assets/nes.png",
        "systems/nes/assets/nes_open.ogg", "assets/sounds/game_open.ogg", "assets/sounds/navigate.ogg", "assets/sounds/click.ogg",
        "assets/sounds/coin.ogg", "assets/sounds/audio.ogg", "assets/sounds/rewind_open.ogg",
        "assets/sounds/menu_open.ogg", "assets/sounds/menu_tick.ogg", "assets/sounds/menu_enter.ogg",
        "assets/sounds/side_enter.ogg", "assets/sounds/side_leave.ogg", "assets/sounds/side_nav.ogg",
        "assets/sounds/side_accept.ogg", "assets/sounds/side_back.ogg",
        "shaders/crtgeom.glsl",
        NULL
    };
    Cstr output = "objs/assets.pack";
    Cstr_Array files = cstr_array_make(NULL);
    for (size_t i = 0; assets[i]; ++i) files = cstr_array_append(files, assets[i]);
    Cstr signature = cstr_array_join("\x1f", files);
    MKDIRS("objs");
    if (inputs_need_rebuild(output, "objs/assets-pack.flags", signature, files)) {
        write_assets_pack(output, files);
        write_signature("objs/assets-pack.flags", signature);
    } else {
        INFO("Up to date: %s", output);
    }

    /* the blob as a C array (#embed), linked into nso */
    Cstr object = "objs/assets-pack.o";
    Cstr_Array object_args = cstr_array_make(cc(), "-std=c23", "-c", "-o", object, "tools/assets-pack.c", NULL);
    Cstr_Array object_inputs = cstr_array_make("tools/assets-pack.c", output, NULL);
    run_if_inputs_changed(object, "objs/assets-pack-object.flags", object_args, object_inputs);
}

struct NsoSource { Cstr name, path; };

static const struct NsoSource nso_sources[] = {
    {"main", "src/main.c"}, {"menu_launcher", "src/menu_launcher.c"},
    {"n64pad", "src/n64pad.c"}, {"jspad", "src/jspad.c"},
    {"assetpack", "src/assetpack.c"}, {NULL, NULL}
};

static Cstr compile_nso_object(Cstr mode, const struct NsoSource *source,
                               int release, Cstr version)
{
    Cstr output = PATH("objs", mode, CONCAT(source->name, ".o"));
    Cstr depfile = PATH("objs", mode, CONCAT(source->name, ".d"));
    Cstr signature_file = PATH("objs", mode, CONCAT(source->name, ".flags"));
    Cstr_Array args = cstr_array_make(cc(), "-std=c23", "-Wall", "-Wextra", "-Werror",
                                     release ? "-O3" : "-O0", NULL);
    if (!release) args = cstr_array_append(args, "-g");
    args = cstr_array_append(args, "-Isrc");
    if (release) {
        args = cstr_array_append(args, "-DNSO_RELEASE");
        args = cstr_array_append(args, CONCAT("-DNSO_VERSION=\"", version, "\""));
    }
    args = cstr_array_append(args, "-pthread");
    args = cstr_array_append(args, "-MMD");
    args = cstr_array_append(args, "-MP");
    args = cstr_array_append(args, "-MF");
    args = cstr_array_append(args, depfile);
    args = cstr_array_append(args, "-MT");
    args = cstr_array_append(args, output);
    args = cstr_array_append(args, "-c");
    args = cstr_array_append(args, source->path);
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, output);

    Cstr signature = cstr_array_join("\x1f", args);
    if (object_needs_rebuild(output, depfile, signature_file, signature)) {
        run(args);
        write_signature(signature_file, signature);
    } else {
        INFO("Up to date: %s", output);
    }
    return output;
}

static void build_nso(int release, Cstr version)
{
    Cstr mode = release ? "release" : "dev";
    Cstr output = release ? "dist/nso" : "nso";
    Cstr link_signature_file = PATH("objs", mode, "link.flags");
    Cstr objects[sizeof(nso_sources) / sizeof(nso_sources[0])];
    size_t object_count = 0;
    Cstr_Array args;
    Cstr_Array inputs;
    MKDIRS("objs", mode);
    for (size_t i = 0; nso_sources[i].path; ++i) {
        if (release || strcmp(nso_sources[i].name, "assetpack") != 0)
            objects[object_count++] =
                compile_nso_object(mode, &nso_sources[i], release, version);
    }

    args = cstr_array_make(cc(), "-std=c23", "-Wall", "-Wextra", "-Werror",
                           release ? "-O3" : "-O0", NULL);
    if (!release) args = cstr_array_append(args, "-g");
    args = cstr_array_append(args, "-Isrc");
    if (release) {
        args = cstr_array_append(args, "-DNSO_RELEASE");
        args = cstr_array_append(args, CONCAT("-DNSO_VERSION=\"", version, "\""));
    }
    args = cstr_array_append(args, "-pthread");
    args = cstr_array_append(args, "-rdynamic");
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, output);
    for (size_t i = 0; i < object_count; ++i) args = cstr_array_append(args, objects[i]);
    if (release) {
        args = cstr_array_append(args, "objs/assets-pack.o");
        args = cstr_array_append(args, "-L/usr/local/lib");
        args = cstr_array_append(args, "-Wl,-Bstatic");
    }
    args = cstr_array_append(args, "-Wl,--whole-archive");
    args = cstr_array_append(args, "-lraylib");
    args = cstr_array_append(args, "-Wl,--no-whole-archive");
    if (release) args = cstr_array_append(args, "-Wl,-Bdynamic");
    args = cstr_array_append(args, CONCAT("-Wl,--dynamic-list=objs/raylib.dynlist"));
    if (release) args = cstr_array_append(args, "-lGL");
    args = cstr_array_append(args, "-lm");
    args = cstr_array_append(args, "-ldl");
    args = cstr_array_append(args, "-lX11");
    args = cstr_array_append(args, "-lXtst");
    args = cstr_array_append(args, "-lXext");
    if (release) args = cstr_array_append(args, "-lpthread");

    inputs = cstr_array_make("objs/raylib.dynlist", NULL);
    for (size_t i = 0; i < object_count; ++i) inputs = cstr_array_append(inputs, objects[i]);
    if (release) inputs = cstr_array_append(inputs, "objs/assets-pack.o");
    if (PATH_EXISTS("/usr/local/lib/libraylib.a"))
        inputs = cstr_array_append(inputs, "/usr/local/lib/libraylib.a");
    if (PATH_EXISTS("/usr/local/lib/libraylib.so"))
        inputs = cstr_array_append(inputs, "/usr/local/lib/libraylib.so");

    run_if_inputs_changed(output, link_signature_file, args, inputs);
}

static void build_norumble(int release)
{
    Cstr mode = release ? "release" : "dev";
    Cstr output = "nso-norumble.so";
    Cstr depfile = PATH("objs", mode, "norumble.d");
    Cstr signature_file = PATH("objs", mode, "norumble.flags");
    MKDIRS("objs", mode);
    Cstr_Array args = cstr_array_make(cc(), "-std=c23", "-Wall", "-Wextra", "-Werror",
        release ? "-O3" : "-O0", NULL);
    if (!release) args = cstr_array_append(args, "-g");
    args = cstr_array_append(args, "-shared");
    args = cstr_array_append(args, "-fPIC");
    args = cstr_array_append(args, "-MMD");
    args = cstr_array_append(args, "-MP");
    args = cstr_array_append(args, "-MF");
    args = cstr_array_append(args, depfile);
    args = cstr_array_append(args, "-MT");
    args = cstr_array_append(args, output);
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, output);
    args = cstr_array_append(args, "src/norumble.c");
    Cstr signature = cstr_array_join("\x1f", args);
    if (object_needs_rebuild(output, depfile, signature_file, signature)) {
        run(args);
        write_signature(signature_file, signature);
    } else {
        INFO("Up to date: %s", output);
    }
}

static void copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb");
    FILE *out;
    uint8_t buf[65536];
    size_t n;
    if (!in) PANIC("could not read %s", from);
    out = fopen(to, "wb");
    if (!out) PANIC("could not write %s: %s", to, strerror(errno));
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) PANIC("could not write %s", to);
    fclose(in);
    if (fclose(out) != 0) PANIC("could not close %s", to);
}

static void build_release(const char *version)
{
    static const Cstr legacy_smbr_assets[] = {
        "dist/ports/nso-smbr-source.tar.gz", "dist/ports/nso-smbr-source.tar.gz.sha256",
        "dist/ports/nso-smbr-source.flags", NULL
    };
    if (!version || !version[0]) version = getenv("VERSION");
    if (!version || !version[0]) version = "0.2.3";
    if (strlen(version) > 100) PANIC("version string too long");
    for (size_t i = 0; version[i]; ++i) {
        unsigned char c = (unsigned char)version[i];
        if (!(isalnum(c) || c == '.' || c == '-' || c == '_')) PANIC("invalid version: %s", version);
    }

    Cstr asset = CONCAT("dist/nso-", version, "-linux-x86_64");
    for (size_t i = 0; legacy_smbr_assets[i]; ++i)
        if (PATH_EXISTS(legacy_smbr_assets[i])) RM(legacy_smbr_assets[i]);
    build_dynlist();
    build_assets_pack();
    build_norumble(1);

    MKDIRS("dist");
    build_nso(1, version);
    RM(asset);
    copy_file("dist/nso", asset);
    chmod(asset, 0755);
    INFO("Wrote %s", asset);
}

struct Test { Cstr source, output, libraries; };
static const struct Test test_list[] = {
        {"src/update_test.c", "tests/update_test", NULL}, {"src/savestate_test.c", "tests/savestate_test", NULL},
    {"src/updcore_test.c", "tests/updcore_test", "-pthread -ldl"},
    {"src/repos_test.c", "tests/repos_test", NULL}, {"src/portget_test.c", "tests/portget_test", NULL},
    {"src/downloads_test.c", "tests/downloads_test", NULL},
    {"src/lang_test.c", "tests/lang_test", NULL}, {"src/launch_test.c", "tests/launch_test", "-lm"},
    {"src/input_test.c", "tests/input_test", NULL}, {"src/order_test.c", "tests/order_test", NULL},
    {"src/gridlayout_test.c", "tests/gridlayout_test", "-lm"}, {"src/sort_test.c", "tests/sort_test", NULL},
    {"src/catalog_test.c", "tests/catalog_test", NULL}, {"src/gamesel_test.c", "tests/gamesel_test", NULL},
    {"src/syslist_test.c", "tests/syslist_test", NULL}, {"src/hide_test.c", "tests/hide_test", NULL},
    {"src/fav_test.c", "tests/fav_test", NULL}, {"src/covers_test.c", "tests/covers_test", NULL}, {"src/coverreveal_test.c", "tests/coverreveal_test", NULL},
    {"src/status_test.c", "tests/status_test", NULL},
    {"src/sysstatus_test.c", "tests/sysstatus_test", NULL}, {"src/enteranim_test.c", "tests/enteranim_test", "-lm"},
    {"src/rewindanim_test.c", "tests/rewindanim_test", "-lm"}, {"src/hideanim_test.c", "tests/hideanim_test", "-lm"},
    {"src/embed_test.c", "tests/embed_test", "-lm"}, {"src/sfx_test.c", "tests/sfx_test", "-lraylib -lm"},
    {"src/padmap_test.c", "tests/padmap_test", NULL}, {"src/crtparams_test.c", "tests/crtparams_test", "-lm"},
    {"src/ctrl_test.c", "tests/ctrl_test", NULL}, {"src/dbus_test.c", "tests/dbus_test", "-pthread"},
    {"src/bluez_test.c", "tests/bluez_test", "-pthread"}, {"src/jspad_test.c", "tests/jspad_test", NULL},
    {"src/portset_test.c", "tests/portset_test", NULL}, {"src/version_test.c", "tests/version_test", NULL},
    {"src/version_scan_test.c", "tests/version_scan_test", NULL}, {"src/oracle_test.c", "tests/oracle_test", "-lm"},
    {NULL, NULL, NULL}
};

/* Builds one test program incrementally, like the NSO objects: rebuild only when the output, its depfile
 * (source and included headers) or its flags signature is missing or stale. Returns 1 when it was rebuilt. */
static int build_test_program(Cstr source, Cstr output, Cstr libraries, Cstr_Array extra)
{
    Cstr name = path_basename(output);
    Cstr depfile = PATH("objs", "tests", CONCAT(name, ".d"));
    Cstr signature_file = PATH("objs", "tests", CONCAT(name, ".flags"));
    Cstr_Array args = cstr_array_make(cc(), "-std=c23", "-Wall", "-Wextra", "-Werror", "-O0", "-g", "-Isrc", NULL);
    args = cstr_array_append(args, "-MMD");
    args = cstr_array_append(args, "-MP");
    args = cstr_array_append(args, "-MF");
    args = cstr_array_append(args, depfile);
    args = cstr_array_append(args, "-MT");
    args = cstr_array_append(args, output);
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, output);
    args = cstr_array_append(args, source);
    if (libraries) {
        char *copy = strdup(libraries);
        char *save = NULL;
        for (char *token = strtok_r(copy, " ", &save); token; token = strtok_r(NULL, " ", &save))
            args = cstr_array_append(args, strdup(token));
        free(copy);
    }
    for (size_t i = 0; i < extra.count; ++i) args = cstr_array_append(args, extra.elems[i]);
    Cstr signature = cstr_array_join("\x1f", args);
    if (!object_needs_rebuild(output, depfile, signature_file, signature)) return 0;
    run(args);
    write_signature(signature_file, signature);
    return 1;
}

/* A test runs when it was just rebuilt or when it did not pass the last time it ran (no .passed stamp). */
static int test_needs_run(Cstr output, int rebuilt)
{
    return rebuilt || !PATH_EXISTS(PATH("objs", "tests", CONCAT(path_basename(output), ".passed")));
}

static void run_test(Cstr_Array args, Cstr output)
{
    Cstr stamp = PATH("objs", "tests", CONCAT(path_basename(output), ".passed"));
    unlink(stamp);
    run(args);
    write_signature(stamp, "passed");
}

static void check(void)
{
    int ran = 0;
    setenv("SDL_AUDIODRIVER", "dummy", 1);
    setenv("PULSE_SERVER", "none", 1);
    setenv("ALSA_CONFIG_PATH", "/dev/null", 1);
    MKDIRS("tests");
    MKDIRS("objs", "tests");
    build_dynlist();
    for (size_t i = 0; test_list[i].source; ++i) {
        const struct Test *test = &test_list[i];
        int rebuilt = build_test_program(test->source, test->output, test->libraries, (Cstr_Array){0});
        if (!test_needs_run(test->output, rebuilt)) continue;
        run_test(cstr_array_make(test->output, NULL), test->output);
        ran++;
    }
    int mod_rebuilt = build_test_program("src/sharedrl_testmod.c", "tests/sharedrl_testmod.so", NULL,
                                         cstr_array_make("-fPIC", "-shared", NULL));
    int shared_rebuilt = build_test_program("src/sharedrl_test.c", "tests/sharedrl_test", NULL,
                                            cstr_array_make("-pthread", RELEASE_LIBS, NULL));
    if (test_needs_run("tests/sharedrl_test", mod_rebuilt || shared_rebuilt)) {
        Cstr stamp = "objs/tests/sharedrl_test.passed";
        unlink(stamp);
        CMD("./tests/sharedrl_test", "./tests/sharedrl_testmod.so");
        CMD("sh", "-c",
            "nm -D --defined-only tests/sharedrl_test | grep -qw rlDrawRenderBatchActive && "
            "nm -D --defined-only tests/sharedrl_test | grep -qw LoadRenderTexture && "
            "! nm -D --defined-only tests/sharedrl_test | grep -qw main");
        write_signature(stamp, "passed");
        ran++;
    }
    if (ran == 0) INFO("all checks up to date");
    else INFO("all checks passed");
}

/* Closes a running NSO before another one is launched: the PID in the lock file of instance.h (the same
 * path), SIGTERM so it ends through its own cleanup (a running game is closed too), SIGKILL if it is still
 * there after 5 s. Nothing is done when no NSO holds the lock. */
static void close_running_nso(void)
{
    CMD("sh", "-c",
        "d=${XDG_RUNTIME_DIR:-/tmp}; case $d in /*) ;; *) d=/tmp ;; esac; f=$d/nso-$(id -u).lock; "
        "[ -e \"$f\" ] || exit 0; flock -n \"$f\" true && exit 0; "
        "p=$(tr -dc 0-9 < \"$f\"); "
        "if [ -z \"$p\" ] || ! tr '\\0' '\\n' < /proc/$p/cmdline 2>/dev/null | grep -qx './nso'; then "
        "p=$(pgrep -x nso | head -n 1); fi; "
        "[ -n \"$p\" ] || exit 0; "
        "echo \"[INFO] closing the running NSO (PID $p)\"; kill -TERM \"$p\" 2>/dev/null; "
        "i=0; while [ $i -lt 50 ] && kill -0 \"$p\" 2>/dev/null; do sleep 0.1; i=$((i + 1)); done; "
        "if kill -0 \"$p\" 2>/dev/null; then kill -KILL \"$p\" 2>/dev/null; sleep 0.2; fi; exit 0");
}

static void test_target(void)
{
    check();
    build_dynlist();
    build_nso(0, NULL);
    build_norumble(0);
    close_running_nso();
    CMD("sh", "-c", "DISPLAY=:1 setsid nohup ./nso >/dev/null 2>&1 </dev/null &");
}

/* tools/oracle: the test-only Mesen2 comparison tool (tools/oracle.c); never part of nso or a release. */
static void build_oracle(void)
{
    Cstr_Array args = cstr_array_make(cc(), "-std=c23", "-Wall", "-Wextra", "-Werror", "-O2", "-rdynamic",
                                      "-o", "tools/oracle", "tools/oracle.c", "-ldl", NULL);
    Cstr_Array inputs = cstr_array_make("tools/oracle.c", "tools/oracle.h", "sdk/nsomod.h", NULL);
    MKDIRS("objs");
    run_if_inputs_changed("tools/oracle", "objs/oracle.flags", args, inputs);
}

static void build_snescore(void)
{
#ifdef NSO_HAVE_SNESCORE
    if (!PATH_EXISTS("systems/snes/runtime/snescore_cyc_port.h")) return;
    if (!getenv("NSO_DIR")) setenv("NSO_DIR", ".", 1);
    snescore_build_shared_lib();
#endif
}

static void build_nescore(void)
{
#ifdef NSO_HAVE_NESCORE
    if (!PATH_EXISTS("systems/nes/runtime/nescore_cyc_port.h")) return;
    if (!getenv("NSO_DIR")) setenv("NSO_DIR", ".", 1);
    nescore_build_shared_lib();
#endif
}

/* Data-only system module libraries, for systems without a shared runtime library of their own
 * (N64, GameCube): systems/<id>/lib<id>core.so, built from systems/<id>/[runtime/]<id>_system.c,
 * exporting the system's data descriptor (sdk/nsomod.h nsomod_system). */
static bool data_sysmod_headers_newer(const char *dir, const char *lib)
{
    static const char *const suffixes[] = { "_theme.h", "_padart.h", NULL };
    for (int i = 0; suffixes[i]; i++) {
        char h[512];
        /* systems/<id>/...: the id is the folder name before an optional /runtime */
        char d[256];
        snprintf(d, sizeof d, "%s", dir);
        size_t n = strlen(d);
        if (n > 8 && !strcmp(d + n - 8, "/runtime")) d[n - 8] = '\0';
        const char *base = strrchr(d, '/');
        snprintf(h, sizeof h, "%s/%s%s", dir, base ? base + 1 : d, suffixes[i]);
        if (PATH_EXISTS(h) && is_path1_modified_after_path2(h, lib)) return true;
    }
    return false;
}

static void build_data_sysmod(const char *id)
{
    char src[256], lib[256], soname[128], dir[256];
    snprintf(dir, sizeof dir, "systems/%s/runtime", id);
    snprintf(src, sizeof src, "%s/%s_system.c", dir, id);
    if (!PATH_EXISTS(src)) {
        snprintf(dir, sizeof dir, "systems/%s", id);
        snprintf(src, sizeof src, "%s/%s_system.c", dir, id);
    }
    if (!PATH_EXISTS(src)) return;
    snprintf(lib, sizeof lib, "systems/%s/lib%score.so", id, id);
    snprintf(soname, sizeof soname, "-Wl,-soname,lib%score.so", id);
    if (PATH_EXISTS(lib) && !is_path1_modified_after_path2(src, lib) &&
        !is_path1_modified_after_path2("sdk/nsomod.h", lib) && !data_sysmod_headers_newer(dir, lib))
        return;
    Cstr_Array args = cstr_array_make(cc(), "-std=c23", "-O2", "-Wall", "-Wextra", "-Werror",
                                      "-fPIC", "-shared", soname, "-o", lib, src, "-ldl", NULL);
    run(args);
}

static void clean(void)
{
    RM("objs");
    
    RM("dist/nso");
    static const Cstr outputs[] = {
        "nso", "nso-norumble.so", "nobuild.old",
        "tests/update_test", "tests/updcore_test", "tests/savestate_test",
        "tests/repos_test", "tests/portget_test", "tests/downloads_test", "tests/lang_test", "tests/launch_test",
        "tests/input_test", "tests/order_test", "tests/gridlayout_test", "tests/embed_test",
        "tests/sfx_test", "tests/sort_test", "tests/catalog_test",
        "tests/gamesel_test", "tests/syslist_test", "tests/hide_test", "tests/fav_test",
        "tests/covers_test", "tests/coverreveal_test", "tests/status_test", "tests/enteranim_test",
        "tests/rewindanim_test", "tests/hideanim_test", "tests/padmap_test", "tests/ctrl_test", "tests/dbus_test", "tests/bluez_test", "tests/jspad_test", "tests/crtparams_test",
        "tests/portset_test", "tests/version_test", "tests/version_scan_test", "tests/sysstatus_test",
        "tests/sharedrl_test", "tests/sharedrl_testmod.so", "tests/oracle_test", "tools/oracle", NULL
    };
    for (size_t i = 0; outputs[i]; ++i) RM(outputs[i]);
}

static void usage(Cstr program)
{
    fprintf(stderr, "Usage: %s [build|release [VERSION]|check|test|oracle|clean]\n", program);
}

int main(int argc, char **argv)
{
    enter_source_dir();
    GO_REBUILD_URSELF(argc, argv);
    rebuild_if_header_changed(argc, argv);
    Cstr program = argv[0];
    (void)shift_args(&argc, &argv);
    Cstr target = argc ? shift_args(&argc, &argv) : "build";
    if (!strcmp(target, "build") || !strcmp(target, "all") || !strcmp(target, "nso") || !strcmp(target, "linux")) {
        build_dynlist(); build_nso(0, NULL); build_norumble(0); build_snescore(); build_nescore(); build_data_sysmod("n64"); build_data_sysmod("gamecube");
    } else if (!strcmp(target, "release")) {
        Cstr version = argc ? shift_args(&argc, &argv) : NULL;
        build_release(version);
    } else if (!strcmp(target, "check")) {
        check();
    } else if (!strcmp(target, "test")) {
        test_target();
    } else if (!strcmp(target, "oracle")) {
        build_oracle();
    } else if (!strcmp(target, "clean")) {
        clean();
    } else {
        usage(program);
        return 2;
    }
    return 0;
}
