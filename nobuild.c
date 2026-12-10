/* NSO top-level build driver, implemented with the shared Nobuild helpers. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#define REBUILD_URSELF(binary_path, source_path) \
    CMD(getenv("CC") && getenv("CC")[0] ? getenv("CC") : "cc", "-std=c23", "-O2", \
        "-Wall", "-Wextra", "-Werror", "-o", binary_path, source_path)
#define NOBUILD_IMPLEMENTATION
#include "nobuild.h"

#include <ctype.h>
#include <limits.h>

#define RAYLIB_WHOLE "-Wl,--whole-archive", "-lraylib", "-Wl,--no-whole-archive"
#define RAYLIB_EXPORT "-Wl,--dynamic-list=build-release/raylib.dynlist"
#define RELEASE_LIBS "-L/usr/local/lib", "-Wl,-Bstatic", RAYLIB_WHOLE, "-Wl,-Bdynamic", \
    RAYLIB_EXPORT, "-lGL", "-lX11", "-lXtst", "-lXext", "-lm", "-ldl", "-lpthread"

#define CMD_IN(directory, ...) do { \
    Cstr_Array _args = cstr_array_make(__VA_ARGS__, NULL); \
    run_in(directory, (Cmd){.line = _args}); \
} while (0)

static Cstr cc(void)
{
    Cstr compiler = getenv("CC");
    return compiler && compiler[0] ? compiler : "cc";
}

static void run(Cstr_Array args)
{
    Cmd command = {.line = args};
    INFO("CMD: %s", cmd_show(command));
    cmd_run_sync(command);
}

static void run_in(Cstr directory, Cmd command)
{
    Cstr old_directory = GETCWD();
    SETCWD(directory);
    INFO("CMD: %s (in %s)", cmd_show(command), directory);
    cmd_run_sync(command);
    SETCWD(old_directory);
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

static int is_executable(Cstr path)
{
    return PATH_EXISTS(path) && access(path, X_OK) == 0;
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

static void build_dynlist(void)
{
    Cstr include_dir = getenv("RAYLIB_INC");
    if (!include_dir || !include_dir[0]) include_dir = "/usr/local/include";
    Cstr output = "build-release/raylib.dynlist";
    Cstr raylib_h = CONCAT(include_dir, "/raylib.h");
    Cstr rlgl_h = CONCAT(include_dir, "/rlgl.h");
    MKDIRS("build-release");
    Cstr_Array args = cstr_array_make("sh", "tools/raylib-dynlist.sh", output, raylib_h, rlgl_h, NULL);
    Cstr_Array inputs = cstr_array_make("tools/raylib-dynlist.sh", raylib_h, rlgl_h, NULL);
    run_if_inputs_changed(output, "build-release/raylib-dynlist.flags", args, inputs);
}

static void build_assets_pack(void)
{
    static const Cstr assets[] = {
        "assets/fonts/NotoSansCJKkr-Regular.otf", "assets/fonts/SymbolsNerdFont-Regular.ttf",
        "assets/fonts/LICENSE-NotoSansCJK.txt", "assets/fonts/LICENSE-NerdFonts.txt",
        "assets/images/ui/download.png", "assets/images/ui/gamecube-lines.png", "assets/images/ui/gear.png",
        "assets/images/ui/gear1.png", "assets/images/ui/pad-gamecube.png", "assets/images/ui/pad-n64.png",
        "assets/images/ui/pad-nes.png", "assets/images/ui/pad-snes.png", "assets/images/systems/nes/nes.png",
        "assets/images/systems/snes/snes.png", "assets/images/systems/n64/n64.png",
        "assets/images/systems/gamecube/gamecube.png", "assets/images/systems/megadrive/megadrive.png",
        "assets/data/snes-titles.txt", "assets/data/gamecube-titles.txt", "assets/data/megadrive-titles.txt",
        "assets/sounds/navigate.ogg", "assets/sounds/click.ogg", "assets/sounds/pluck.ogg",
        "assets/sounds/coin.ogg", "assets/sounds/audio.ogg", "assets/sounds/snes_open.wav",
        "assets/sounds/nes_open.wav", "shaders/crtgeom.glsl", NULL
    };
    Cstr output = "build-release/assets.pack";
    Cstr_Array args = cstr_array_make("python3", "tools/pack-assets.py", output, NULL);
    Cstr_Array inputs = cstr_array_make("tools/pack-assets.py", NULL);
    for (size_t i = 0; assets[i]; ++i) {
        args = cstr_array_append(args, assets[i]);
        inputs = cstr_array_append(inputs, assets[i]);
    }
    if (PATH_EXISTS("assets/images/n64_controller.png")) {
        args = cstr_array_append(args, "assets/images/n64_controller.png");
        inputs = cstr_array_append(inputs, "assets/images/n64_controller.png");
    }
    run_if_inputs_changed(output, "build-release/assets-pack.flags", args, inputs);

    Cstr object = "build-release/assets-pack.o";
    Cstr_Array object_args = cstr_array_make(cc(), "-c", "-o", object, "tools/assets-pack.S", NULL);
    Cstr_Array object_inputs = cstr_array_make("tools/assets-pack.S", output, NULL);
    run_if_inputs_changed(object, "build-release/assets-pack-object.flags", object_args, object_inputs);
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
    Cstr output = PATH("build", mode, CONCAT(source->name, ".o"));
    Cstr depfile = PATH("build", mode, CONCAT(source->name, ".d"));
    Cstr signature_file = PATH("build", mode, CONCAT(source->name, ".flags"));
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
    Cstr link_signature_file = PATH("build", mode, "link.flags");
    Cstr objects[sizeof(nso_sources) / sizeof(nso_sources[0])];
    size_t object_count = 0;
    Cstr_Array args;
    Cstr_Array inputs;
    MKDIRS("build", mode);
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
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, output);
    for (size_t i = 0; i < object_count; ++i) args = cstr_array_append(args, objects[i]);
    if (release) {
        args = cstr_array_append(args, "build-release/assets-pack.o");
        args = cstr_array_append(args, "-L/usr/local/lib");
        args = cstr_array_append(args, "-Wl,-Bstatic");
    }
    args = cstr_array_append(args, "-Wl,--whole-archive");
    args = cstr_array_append(args, "-lraylib");
    args = cstr_array_append(args, "-Wl,--no-whole-archive");
    if (release) args = cstr_array_append(args, "-Wl,-Bdynamic");
    args = cstr_array_append(args, CONCAT("-Wl,--dynamic-list=build-release/raylib.dynlist"));
    if (release) args = cstr_array_append(args, "-lGL");
    args = cstr_array_append(args, "-lm");
    args = cstr_array_append(args, "-ldl");
    args = cstr_array_append(args, "-lX11");
    args = cstr_array_append(args, "-lXtst");
    args = cstr_array_append(args, "-lXext");
    if (release) args = cstr_array_append(args, "-lpthread");

    inputs = cstr_array_make("build-release/raylib.dynlist", NULL);
    for (size_t i = 0; i < object_count; ++i) inputs = cstr_array_append(inputs, objects[i]);
    if (release) inputs = cstr_array_append(inputs, "build-release/assets-pack.o");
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
    Cstr depfile = PATH("build", mode, "norumble.d");
    Cstr signature_file = PATH("build", mode, "norumble.flags");
    MKDIRS("build", mode);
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

static const Cstr mupen_bins[] = {
    "mupen64plus/mupen64plus-ui-console/projects/unix/mupen64plus",
    "mupen64plus/mupen64plus-core/projects/unix/libmupen64plus.so.2",
    "mupen64plus/GLideN64/build/plugin/Release/mupen64plus-video-GLideN64.so",
    "mupen64plus/mupen64plus-audio-sdl/projects/unix/mupen64plus-audio-sdl.so",
    "mupen64plus/mupen64plus-input-sdl/projects/unix/mupen64plus-input-sdl.so",
    "mupen64plus/mupen64plus-rsp-hle/projects/unix/mupen64plus-rsp-hle.so", NULL
};

static const Cstr mupen_data[] = {
    "mupen64plus/mupen64plus-core/data/mupen64plus.ini", "mupen64plus/mupen64plus-core/data/font.ttf",
    "mupen64plus/mupen64plus-input-sdl/data/InputAutoCfg.ini", "mupen64plus/GLideN64/ini/GLideN64.custom.ini", NULL
};

static int time_is_after(struct timespec a, struct timespec b)
{
    return a.tv_sec > b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_nsec > b.tv_nsec);
}

/* 1 when path is one of the mupen64plus build outputs in mupen_bins (compared by device and inode, so the
 * versioned library behind the SONAME symlink counts too). */
static int is_mupen_output(Cstr path)
{
    struct stat st, output_stat;
    if (stat(path, &st) < 0) return 0;
    for (size_t i = 0; mupen_bins[i]; ++i) {
        if (stat(mupen_bins[i], &output_stat) == 0 &&
            output_stat.st_dev == st.st_dev && output_stat.st_ino == st.st_ino) return 1;
    }
    return 0;
}

/* Raises *newest (zero-initialized by the caller) to the modification time of the newest file under
 * directory, skipping the build outputs of the mupen64plus projects (git metadata, the make _obj
 * directories and the GLideN64 cmake build directory). */
static void newest_source_time(Cstr directory, struct timespec *newest)
{
    DIR *dir = opendir(directory);
    if (!dir) return;
    for (struct dirent *entry = readdir(dir); entry; entry = readdir(dir)) {
        Cstr name = entry->d_name;
        struct stat st;
        if (!strcmp(name, ".") || !strcmp(name, "..") || !strcmp(name, ".git") ||
            !strcmp(name, "_obj") || !strcmp(name, "build")) continue;
        Cstr path = PATH(directory, name);
        if (lstat(path, &st) < 0) continue;
        if (S_ISDIR(st.st_mode)) {
            newest_source_time(path, newest);
        } else if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && !is_mupen_output(path)) {
            if (time_is_after(st.st_mtim, *newest)) *newest = st.st_mtim;
        }
    }
    closedir(dir);
}

/* The project directory of a mupen64plus output: its first two path components
 * (mupen64plus/<project>/...). */
static Cstr mupen_project_dir(Cstr output)
{
    size_t slashes = 0;
    for (size_t i = 0; output[i]; ++i) {
        if (output[i] == '/' && ++slashes == 2) {
            char *copy = strndup(output, i);
            if (!copy) PANIC("out of memory");
            return copy;
        }
    }
    return output;
}

/* Up to date when every output in mupen_bins exists and is newer than every source of its own project
 * and of mupen64plus-core, whose API headers the other projects include. */
static int mupen64plus_up_to_date(void)
{
    Cstr core = NULL;
    for (size_t i = 0; mupen_bins[i]; ++i) {
        Cstr project = mupen_project_dir(mupen_bins[i]);
        if (!strcmp(path_basename(project), "mupen64plus-core")) core = project;
    }
    for (size_t i = 0; mupen_bins[i]; ++i) {
        struct stat output_stat;
        struct timespec newest = {0};
        Cstr project = mupen_project_dir(mupen_bins[i]);
        if (stat(mupen_bins[i], &output_stat) < 0) return 0;
        newest_source_time(project, &newest);
        if (core && strcmp(core, project) != 0) newest_source_time(core, &newest);
        if (time_is_after(newest, output_stat.st_mtim)) return 0;
    }
    return 1;
}

static void build_mupen64plus(void)
{
    if (mupen64plus_up_to_date()) {
        INFO("Up to date: Mupen64Plus");
        return;
    }
    Cstr root = GETCWD();
    Cstr api = CONCAT("APIDIR=", root, "/mupen64plus/mupen64plus-core/src/api");
    static const Cstr projects[] = {"ui-console", "audio-sdl", "input-sdl", "rsp-hle", NULL};
    CMD_IN("mupen64plus/mupen64plus-core/projects/unix", "make", "all");
    for (size_t i = 0; projects[i]; ++i) {
        Cstr dir = PATH("mupen64plus", CONCAT("mupen64plus-", projects[i]), "projects", "unix");
        CMD_IN(dir, "make", "all", api);
    }
    CMD("cmake", "-S", "mupen64plus/GLideN64/src", "-B", "mupen64plus/GLideN64/build", "-DMUPENPLUSAPI=On",
        "-DCMAKE_BUILD_TYPE=Release");
    CMD("cmake", "--build", "mupen64plus/GLideN64/build", "--parallel");
}

static void package_mupen64plus(void)
{
    static const Cstr licenses[] = {"core", "ui-console", "audio-sdl", "input-sdl", "rsp-hle", NULL};
    RM("build-release/mupen64plus");
    MKDIRS("build-release", "mupen64plus", "data");
    MKDIRS("build-release", "mupen64plus", "LICENSES");
    for (size_t i = 0; mupen_bins[i]; ++i) {
        if (!PATH_EXISTS(mupen_bins[i])) PANIC("missing Mupen64Plus output: %s", mupen_bins[i]);
        CMD("cp", "-f", mupen_bins[i], "build-release/mupen64plus/");
    }
    for (size_t i = 0; mupen_data[i]; ++i) {
        if (!PATH_EXISTS(mupen_data[i])) PANIC("missing Mupen64Plus data: %s", mupen_data[i]);
        CMD("cp", "-f", mupen_data[i], "build-release/mupen64plus/data/");
    }
    for (size_t i = 0; licenses[i]; ++i) {
        Cstr name = CONCAT("mupen64plus-", licenses[i], ".txt");
        CMD("cp", "-f", PATH("mupen64plus", CONCAT("mupen64plus-", licenses[i]), "LICENSES"),
            PATH("build-release", "mupen64plus", "LICENSES", name));
    }
    CMD("cp", "-f", "mupen64plus/GLideN64/LICENSE", "build-release/mupen64plus/LICENSES/GLideN64.txt");
}

static void build_mednafen(void)
{
    if (!PATH_EXISTS("mednafen/configure")) {
        if (is_executable("build-release/mednafen")) return;
        PANIC("Mednafen source missing. Put the prepared checkout at ./mednafen or provide build-release/mednafen");
    }
    Cstr_Array configure_args = cstr_array_make("./configure",
        "--enable-nes", "--enable-snes", "--enable-md",
        "--disable-apple2", "--disable-gb", "--disable-gba", "--disable-lynx",
        "--disable-ngp", "--disable-pce", "--disable-pce-fast", "--disable-pcfx",
        "--disable-psx", "--disable-sasplay", "--disable-sms", "--disable-snes-faust",
        "--disable-ss", "--disable-ssfplay", "--disable-vb", "--disable-wswan", NULL);
    Cstr config_signature = CONCAT(cstr_array_join("\x1f", configure_args),
        "\x1f" "CC=", cc(), "\x1f" "CXX=", getenv("CXX") ? getenv("CXX") : "g++",
        "\x1f" "CFLAGS=", getenv("CFLAGS") ? getenv("CFLAGS") : "",
        "\x1f" "CXXFLAGS=", getenv("CXXFLAGS") ? getenv("CXXFLAGS") : "",
        "\x1f" "CPPFLAGS=", getenv("CPPFLAGS") ? getenv("CPPFLAGS") : "",
        "\x1f" "LDFLAGS=", getenv("LDFLAGS") ? getenv("LDFLAGS") : "");
    Cstr config_stamp = "mednafen/.nobuild-config.flags";
    if (!PATH_EXISTS("mednafen/config.status") ||
        path_is_newer("mednafen/configure", "mednafen/config.status") ||
        path_is_newer("mednafen/configure.ac", "mednafen/config.status") ||
        !signature_matches(config_stamp, config_signature)) {
        run_in("mednafen", (Cmd){.line = configure_args});
        write_signature(config_stamp, config_signature);
    } else {
        INFO("Up to date: Mednafen configuration");
    }
    char jobs[32];
    long count = sysconf(_SC_NPROCESSORS_ONLN);
    if (count < 1) count = 1;
    if (count > 32) count = 32;
    snprintf(jobs, sizeof jobs, "-j%ld", count);
    CMD_IN("mednafen", "make", jobs);
    if (!is_executable("mednafen/src/mednafen")) PANIC("Mednafen build did not produce mednafen/src/mednafen");
    MKDIRS("build-release");
    Cstr_Array copy_args = cstr_array_make("cp", "-f", "mednafen/src/mednafen", "build-release/mednafen", NULL);
    Cstr_Array copy_inputs = cstr_array_make("mednafen/src/mednafen", NULL);
    run_if_inputs_changed("build-release/mednafen", "build-release/mednafen-copy.flags",
                          copy_args, copy_inputs);
}

static void build_release(const char *version)
{
    static const Cstr legacy_smbr_assets[] = {
        "dist/ports/nso-smbr-source.tar.gz", "dist/ports/nso-smbr-source.tar.gz.sha256",
        "dist/ports/nso-smbr-source.flags", NULL
    };
    if (!version || !version[0]) version = getenv("VERSION");
    if (!version || !version[0]) version = "0.2.2";
    if (strlen(version) > 100) PANIC("version string too long");
    for (size_t i = 0; version[i]; ++i) {
        unsigned char c = (unsigned char)version[i];
        if (!(isalnum(c) || c == '.' || c == '-' || c == '_')) PANIC("invalid version: %s", version);
    }

    Cstr name = CONCAT("nso-", version, "-linux-x86_64");
    Cstr directory = PATH("dist", name);
    Cstr archive = CONCAT(directory, ".tar.gz");
    for (size_t i = 0; legacy_smbr_assets[i]; ++i)
        if (PATH_EXISTS(legacy_smbr_assets[i])) RM(legacy_smbr_assets[i]);
    build_dynlist();
    build_assets_pack();
    build_norumble(1);
    build_mupen64plus();
    package_mupen64plus();
    build_mednafen();

    MKDIRS("dist");
    build_nso(1, version);
    RM(directory);
    MKDIRS("dist", name);
    CMD("cp", "-f", "dist/nso", "nso-norumble.so", "build-release/mednafen", "README.md", "CHANGELOG.md", directory);
    CMD("cp", "-rf", "build-release/mupen64plus", directory);
    CMD("tar", "-C", "dist", "-czf", archive, name);
    INFO("Wrote %s", archive);
}

struct Test { Cstr source, output, libraries; };
static const struct Test test_list[] = {
    {"src/scrape_test.c", "tests/scrape_test", NULL}, {"src/romid_test.c", "tests/romid_test", NULL},
    {"src/update_test.c", "tests/update_test", NULL}, {"src/savestate_test.c", "tests/savestate_test", NULL},
    {"src/repos_test.c", "tests/repos_test", NULL}, {"src/portget_test.c", "tests/portget_test", NULL},
    {"src/lang_test.c", "tests/lang_test", NULL}, {"src/launch_test.c", "tests/launch_test", "-lm"},
    {"src/input_test.c", "tests/input_test", NULL}, {"src/order_test.c", "tests/order_test", NULL},
    {"src/gridlayout_test.c", "tests/gridlayout_test", "-lm"}, {"src/sort_test.c", "tests/sort_test", NULL},
    {"src/catalog_test.c", "tests/catalog_test", NULL}, {"src/gamesel_test.c", "tests/gamesel_test", NULL},
    {"src/sneslist_test.c", "tests/sneslist_test", NULL}, {"src/hide_test.c", "tests/hide_test", NULL},
    {"src/fav_test.c", "tests/fav_test", NULL}, {"src/covers_test.c", "tests/covers_test", NULL},
    {"src/coverreveal_test.c", "tests/coverreveal_test", NULL}, {"src/status_test.c", "tests/status_test", NULL},
    {"src/sysstatus_test.c", "tests/sysstatus_test", NULL}, {"src/enteranim_test.c", "tests/enteranim_test", "-lm"},
    {"src/rewindanim_test.c", "tests/rewindanim_test", "-lm"}, {"src/hideanim_test.c", "tests/hideanim_test", "-lm"},
    {"src/embed_test.c", "tests/embed_test", "-lm"}, {"src/sfx_test.c", "tests/sfx_test", "-lraylib -lm"},
    {"systems/n64/sm64/reloc_test.c", "tests/sm64reloc_test", NULL},
    {"src/padmap_test.c", "tests/padmap_test", NULL}, {"src/crtparams_test.c", "tests/crtparams_test", "-lm"},
    {"src/ctrl_test.c", "tests/ctrl_test", NULL}, {"src/dbus_test.c", "tests/dbus_test", "-pthread"},
    {"src/bluez_test.c", "tests/bluez_test", "-pthread"}, {"src/jspad_test.c", "tests/jspad_test", NULL},
    {"src/portset_test.c", "tests/portset_test", NULL}, {"src/version_test.c", "tests/version_test", NULL},
    {"src/version_scan_test.c", "tests/version_scan_test", NULL}, {NULL, NULL, NULL}
};

/* Builds one test program incrementally, like the NSO objects: rebuild only when the output, its depfile
 * (source and included headers) or its flags signature is missing or stale. Returns 1 when it was rebuilt. */
static int build_test_program(Cstr source, Cstr output, Cstr libraries, Cstr_Array extra)
{
    Cstr name = path_basename(output);
    Cstr depfile = PATH("build", "tests", CONCAT(name, ".d"));
    Cstr signature_file = PATH("build", "tests", CONCAT(name, ".flags"));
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
    return rebuilt || !PATH_EXISTS(PATH("build", "tests", CONCAT(path_basename(output), ".passed")));
}

static void run_test(Cstr_Array args, Cstr output)
{
    Cstr stamp = PATH("build", "tests", CONCAT(path_basename(output), ".passed"));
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
    MKDIRS("build", "tests");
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
        Cstr stamp = "build/tests/sharedrl_test.passed";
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

static void clean(void)
{
    RM("build");
    RM("build-release");
    RM("dist/nso");
    static const Cstr outputs[] = {
        "nso", "nso-norumble.so", "nobuild.old",
        "tests/scrape_test", "tests/romid_test", "tests/update_test", "tests/savestate_test",
        "tests/repos_test", "tests/portget_test", "tests/lang_test", "tests/launch_test",
        "tests/input_test", "tests/order_test", "tests/gridlayout_test", "tests/embed_test",
        "tests/sfx_test", "tests/sm64reloc_test", "tests/sort_test", "tests/catalog_test",
        "tests/gamesel_test", "tests/sneslist_test", "tests/hide_test", "tests/fav_test",
        "tests/covers_test", "tests/coverreveal_test", "tests/status_test", "tests/enteranim_test",
        "tests/rewindanim_test", "tests/hideanim_test", "tests/padmap_test", "tests/ctrl_test", "tests/dbus_test", "tests/bluez_test", "tests/jspad_test", "tests/crtparams_test",
        "tests/portset_test", "tests/version_test", "tests/version_scan_test", "tests/sysstatus_test",
        "tests/sharedrl_test", "tests/sharedrl_testmod.so", NULL
    };
    for (size_t i = 0; outputs[i]; ++i) RM(outputs[i]);
}

static void usage(Cstr program)
{
    fprintf(stderr, "Usage: %s [build|release [VERSION]|mupen64plus|mednafen|check|test|clean]\n", program);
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
        build_dynlist(); build_nso(0, NULL); build_norumble(0);
    } else if (!strcmp(target, "release")) {
        Cstr version = argc ? shift_args(&argc, &argv) : NULL;
        build_release(version);
    } else if (!strcmp(target, "mupen64plus")) {
        build_mupen64plus();
    } else if (!strcmp(target, "mednafen")) {
        build_mednafen();
    } else if (!strcmp(target, "check")) {
        check();
    } else if (!strcmp(target, "test")) {
        test_target();
    } else if (!strcmp(target, "clean")) {
        clean();
    } else {
        usage(program);
        return 2;
    }
    return 0;
}
