#define REBUILD_URSELF(binary_path, source_path) \
    CMD("cc", "-std=c23", "-o", binary_path, source_path)

#define NOBUILD_IMPLEMENTATION
#include "./nobuild.h"

#include <limits.h>
#include <unistd.h>

static const char *cc(void) {
    const char *result = getenv("CC");
    return result ? result : "cc";
}

static void enter_source_dir(void) {
    char buf[PATH_MAX];
    ssize_t n;
    char *slash;

    n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n < 0)
        return;
    buf[n] = '\0';
    slash = strrchr(buf, '/');
    if (!slash)
        return;
    *slash = '\0';
    if (chdir(buf) != 0)
        PANIC("could not enter %s: %s", buf, strerror(errno));
}

static void build(void) {
    MKDIRS("obj");
    CMD("flock", "/tmp/nso-build.lock",
        "nice", "-n", "10", "ionice", "-c3",
        cc(), "-std=c23", "-O2", "-Wall", "-Wextra",
        "-I.", "-I/usr/local/include",
        "mk64intro.c", "mk64title.c", "mk64menu.c", "mk64input.c", "mk64audio.c", "nsozip.c",
        "obj/audio_heap.o",
        "obj/audio_session_presets.o",
        "obj/data.o",
        "obj/effects.o",
        "obj/heap.o",
        "obj/load.o",
        "obj/mixer.o",
        "obj/mk64sound.o",
        "obj/playback.o",
        "obj/port_eu.o",
        "obj/seqplayer.o",
        "obj/synthesis.o",
        "obj/textures.o",
        "-L/usr/local/lib64", "-lraylib", "-lm",
        "-o", "mk64intro");
}

int main(int argc, char *argv[]) {
    GO_REBUILD_URSELF(argc, argv);
    enter_source_dir();
    build();
    return EXIT_SUCCESS;
}
