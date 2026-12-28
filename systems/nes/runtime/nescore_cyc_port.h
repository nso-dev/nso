/* nescore_cyc_port.h - NSO NES framework (nescore): shared libnescore.so
 * builder, parallel clang worker pool, and NES game module builder. */
#ifndef NESCORE_CYC_PORT_H
#define NESCORE_CYC_PORT_H

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    const char *id;          /* repo subdir under systems/nes/repos/ */
    const char *game_dir;    /* games subdir (NULL = same as id) */
    const char *so_name;     /* output filename, e.g. "lib1942mod.so" */
    const char *game;        /* NESCORE_CYC_GAME display string */
    const char *asset;       /* NESCORE_CYC_ASSETS symbol name */
    const char *rom_desc;    /* NESCORE_CYC_ROM_DESC */
    const char *state_magic; /* NESCORE_CYC_STATE_MAGIC (<=4 chars) */
    const char *header;      /* NESCORE_CYC_HEADER initializer "{0x4e,...}" */
    unsigned    snap_size;   /* 0 = default 512 KiB */
    const char *rom_file;    /* filename under systems/nes/roms/ */
} NescoreCycPort;

static const Cstr g_nescore_cyc_sources[] = {
    "nescore_cyc/runner/cyc/cpu6502.c",
    "nescore_cyc/runner/cyc/cpu6502_interp.c",
    "nescore_cyc/runner/cyc/hw_machine.c",
    "nescore_cyc/runner/cyc/hw_mapper.c",
    "nescore_cyc/runner/cyc/hw_fds.c",
    "nescore_cyc/runner/cyc/hw_fds_audio.c",
    "nescore_cyc/runner/cyc/hw_fds_hle.c",
    "nescore_cyc/runner/cyc/hw_apu.c",
    "nescore_cyc/runner/cyc/hw_ppu.c",
    "nescore_cyc/runner/cyc/hw_palette.c",
    "nescore_cyc/runner/cyc/cyc_hooks.c",
    "nescore_cyc/runner/cyc/cyc_mod.c",
    "nescore_cyc/runner/cyc/cyc_ramview.c",
    "nescore_cyc/runner/cyc/cyc_render.c",
    "nescore_cyc/runner/cyc/cyc_ring.c",
    "nescore_cyc/runner/cyc/cyc_run.c",
    "nescore_cyc/runner/cyc/cyc_state.c",
    "nescore_cyc/runner/cyc/cyc_trace.c",
    "nescore_cyc/runner/cyc/cyc_video.c",
    "nescore_cyc/runner/cyc/nescore_cyc_probe.c",
    "nescore_cyc/runner/cyc/vendor/emu2413/emu2413.c",
    "nescore_cyc/runner/src/mod_function_hooks.c",
    "nescore_cyc/runner/src/mod_savestate.c",
    "nescore_snap.c",
};

#define NESCORE_CYC_DEFINES \
    "-DCYC_GAME_PLAYERS=1", \
    "-DCYC_GAME_REGION=0", \
    "-DNCYC_GAME_PLAYERS=1", \
    "-DNCYC_NATIVE_INTERVALS=1", \
    "-DNCYC_PPU_HLE=0", \
    "-DNCYC_REWIND_DEFAULT=0"

static inline Cstr nescore_obj_flat(Cstr objdir, Cstr prefix, Cstr rel)
{
    size_t n = strlen(rel);
    char *flat = (char *)malloc(n + 1);
    if (!flat) PANIC("oom");
    for (size_t i = 0; i < n; ++i)
        flat[i] = (rel[i] == '/' || rel[i] == '.') ? '_' : rel[i];
    flat[n] = '\0';
    return PATH(objdir, CONCAT(prefix, flat, ".o"));
}

static inline void nescore_run_sync(Cstr_Array args)
{
    Cmd cmd = { .line = args };
    cmd_run_sync(cmd);
}

/* ---- Parallel compile worker pool ------------------------------------ */
static inline size_t nescore_nb_jobs(void)
{
    const char *env = getenv("NES_JOBS");
    if (env && env[0]) {
        long v = strtol(env, NULL, 10);
        if (v >= 1 && v <= 128) return (size_t)v;
    }
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 1) return 4;
    if (n > 64) return 64;
    return (size_t)n;
}

typedef struct {
    size_t max_jobs;
    size_t running;
    int    failed;
} NescoreJobPool;

static inline void nescore_pool_init(NescoreJobPool *p)
{
    p->max_jobs = nescore_nb_jobs();
    p->running = 0;
    p->failed = 0;
}

static inline void nescore_pool_reap_one(NescoreJobPool *p)
{
    int status = 0;
    pid_t pid;
    do { pid = waitpid(-1, &status, 0); } while (pid < 0 && errno == EINTR);
    if (pid < 0) PANIC("waitpid failed: %s", strerror(errno));
    --p->running;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) p->failed = 1;
}

static inline void nescore_pool_submit(NescoreJobPool *p, Cstr_Array args)
{
    while (p->running >= p->max_jobs) nescore_pool_reap_one(p);
    if (p->failed) {
        while (p->running > 0) nescore_pool_reap_one(p);
        PANIC("compile job failed");
    }
    Cmd cmd = { .line = args };
    (void)cmd_run_async(cmd, NULL, NULL);
    ++p->running;
}

static inline void nescore_pool_wait_all(NescoreJobPool *p)
{
    while (p->running > 0) nescore_pool_reap_one(p);
    if (p->failed) PANIC("compile job failed");
}

/* ---- systems/nes/libnescore.so --------------------------------------- */
static inline Cstr nescore_shared_lib_path(void)
{
    return PATH(nescore_nb_nso_dir("nescore"), "systems", "nes", "libnescore.so");
}

/* Builds or refreshes systems/nes/libnescore.so. Returns 1 if relinked. */
static inline int nescore_build_shared_lib(void)
{
    const char *nso = nescore_nb_nso_dir("nescore");
    Cstr rt = PATH(nso, "systems", "nes", "runtime");
    Cstr cyc_dir = PATH(rt, "nescore_cyc", "runner", "cyc");
    Cstr inc_dir = PATH(rt, "nescore_cyc", "runner", "include");
    Cstr sdk_dir = PATH(nso, "sdk");
    Cstr objdir = PATH(rt, "build");
    Cstr lib = nescore_shared_lib_path();
    size_t count = sizeof(g_nescore_cyc_sources) / sizeof(g_nescore_cyc_sources[0]);
    int changed = 0;
    NescoreJobPool pool;

    MKDIRS(objdir);
    nescore_pool_init(&pool);
    for (size_t i = 0; i < count; ++i) {
        Cstr rel = g_nescore_cyc_sources[i];
        Cstr src = PATH(rt, rel);
        Cstr obj = nescore_obj_flat(objdir, "rt_", rel);
        int dirty = !PATH_EXISTS(obj) || is_path1_modified_after_path2(src, obj) ||
                    nescore_nb_nescore_changed(obj) ||
                    nescore_nb_host_changed("nescore", obj);
        if (!dirty) continue;

        int is_strict = (strcmp(rel, "nescore_snap.c") == 0);
        Cstr_Array args;
        if (is_strict) {
            args = cstr_array_make(
                nescore_nb_cc(),
                "-std=c23", "-O2", "-Wall", "-Wextra", "-Werror",
                "-fPIC", "-fvisibility=default",
                "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2",
                CONCAT("-I", rt), NULL);
        } else {
            args = cstr_array_make(
                nescore_nb_cc(),
                "-std=c23", "-O2", "-fPIC", "-fvisibility=default", "-w",
                "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2",
                NESCORE_CYC_DEFINES,
                CONCAT("-I", rt),
                CONCAT("-I", cyc_dir),
                CONCAT("-I", inc_dir),
                CONCAT("-I", sdk_dir), NULL);
        }
        args = cstr_array_append(args, "-c");
        args = cstr_array_append(args, "-o");
        args = cstr_array_append(args, obj);
        args = cstr_array_append(args, src);
        nescore_pool_submit(&pool, args);
        changed = 1;
    }
    nescore_pool_wait_all(&pool);

    if (changed || !PATH_EXISTS(lib)) {
        Cstr_Array args = cstr_array_make(
            nescore_nb_cc(), "-shared", "-fPIC",
            "-Wl,-soname,libnescore.so", "-Wl,--no-undefined",
            "-o", lib, NULL);
        for (size_t i = 0; i < count; ++i) {
            args = cstr_array_append(args, nescore_obj_flat(objdir, "rt_", g_nescore_cyc_sources[i]));
        }
        args = cstr_array_append(args, "-lm");
        nescore_run_sync(args);
        return 1;
    }
    return 0;
}

static inline int nescore_cyc_port_build(const NescoreCycPort *cfg)
{
    const char *nso = nescore_nb_nso_dir(cfg->id);
    Cstr rt = PATH(nso, "systems", "nes", "runtime");
    Cstr cyc_dir = PATH(rt, "nescore_cyc", "runner", "cyc");
    Cstr inc_dir = PATH(rt, "nescore_cyc", "runner", "include");
    Cstr repo_dir = PATH(nso, "systems", "nes", "repos", cfg->id);
    Cstr gen_dir = PATH(repo_dir, "core", "generated");
    Cstr build_dir = PATH(repo_dir, "build");
    Cstr out_dir = PATH(nso, "systems", "nes", "games", cfg->game_dir ? cfg->game_dir : cfg->id);
    Cstr out_so = PATH(out_dir, cfg->so_name);
    Cstr rom_path = PATH(nso, "systems", "nes", "roms", cfg->rom_file);
    Cstr emb_c = PATH(build_dir, "embedded_rom.c");
    Cstr emb_o = PATH(build_dir, "embedded_rom.o");
    Cstr mod_c = PATH(rt, "nsomod.c");
    Cstr mod_o = PATH(build_dir, "nsomod.o");
    Cstr export_map = PATH(rt, "export.map");
    Cstr lib = nescore_shared_lib_path();

    MKDIRS(build_dir);
    MKDIRS(out_dir);

    int relink = 0;
    if (!PATH_EXISTS(emb_c) || is_path1_modified_after_path2(rom_path, emb_c)) {
        /* Skip 16-byte iNES header (plus 512-byte trainer if flag 6 bit 2 set). */
        size_t skip = 16;
        FILE *rf = fopen(rom_path, "rb");
        if (rf) {
            unsigned char hdr[16];
            if (fread(hdr, 1, 16, rf) == 16 && (hdr[6] & 0x04)) skip += 512;
            fclose(rf);
        }
        relink |= nescore_nb_embed_rom(rom_path, cfg->asset, skip, 0, emb_c);
    }

    /* Collect all generated C files in core/generated. */
    Cstr gen_srcs[256];
    size_t gen_count = 0;
    FOREACH_FILE_IN_DIR(name, gen_dir, {
        size_t len = strlen(name);
        if (len > 2 && strcmp(name + len - 2, ".c") == 0) {
            if (gen_count >= 256) PANIC("%s: too many generated files", cfg->id);
            gen_srcs[gen_count++] = CONCAT(name);
        }
    });
    if (gen_count == 0) PANIC("%s: no generated .c files in %s", cfg->id, gen_dir);

    NescoreJobPool pool;
    nescore_pool_init(&pool);

    /* Compile generated bank/dispatch C files */
    for (size_t i = 0; i < gen_count; ++i) {
        Cstr src = PATH(gen_dir, gen_srcs[i]);
        Cstr obj = nescore_obj_flat(build_dir, "gen_", gen_srcs[i]);
        if (!PATH_EXISTS(obj) || is_path1_modified_after_path2(src, obj) ||
            nescore_nb_nescore_changed(obj)) {
            Cstr_Array args = cstr_array_make(
                nescore_nb_cc(),
                "-std=c23", "-O2", "-fPIC", "-fvisibility=hidden", "-w",
                "-D_POSIX_C_SOURCE=200809L", "-D_DEFAULT_SOURCE", "-D_FORTIFY_SOURCE=2",
                NESCORE_CYC_DEFINES,
                CONCAT("-I", cyc_dir),
                CONCAT("-I", inc_dir),
                "-c", "-o", obj, src, NULL);
            nescore_pool_submit(&pool, args);
            relink = 1;
        }
    }

    /* Compile embedded_rom.c */
    if (!PATH_EXISTS(emb_o) || is_path1_modified_after_path2(emb_c, emb_o)) {
        Cstr_Array args = cstr_array_make(
            nescore_nb_cc(),
            "-std=c23", "-O0", "-fPIC", "-fvisibility=hidden",
            "-c", "-o", emb_o, emb_c, NULL);
        nescore_pool_submit(&pool, args);
        relink = 1;
    }

    /* Compile shared systems/nes/runtime/nsomod.c with per-game -D defines */
    if (!PATH_EXISTS(mod_o) || is_path1_modified_after_path2(mod_c, mod_o) ||
        nescore_nb_nescore_changed(mod_o) || nescore_nb_host_changed(cfg->id, mod_o)) {
        char snap_buf[64] = {0};
        Cstr_Array args = cstr_array_make(
            nescore_nb_cc(), NESCORE_CFLAGS,
            nescore_nb_runtime_include(),
            nescore_nb_raylib_include(),
            CONCAT("-I", nso, "/sdk"),
            CONCAT("-I", cyc_dir),
            CONCAT("-I", inc_dir),
            NESCORE_CYC_DEFINES,
            CONCAT("-DNESCORE_CYC_GAME=\"", cfg->game, "\""),
            CONCAT("-DNESCORE_CYC_ASSETS=", cfg->asset),
            CONCAT("-DNESCORE_CYC_ASSETS_LEN=", cfg->asset, "_len"),
            CONCAT("-DNESCORE_CYC_HEADER=", cfg->header),
            CONCAT("-DNESCORE_CYC_ROM_DESC=\"", cfg->rom_desc, "\""),
            CONCAT("-DNESCORE_CYC_STATE_MAGIC=\"", cfg->state_magic, "\""),
            NULL);
        if (cfg->snap_size > 0) {
            snprintf(snap_buf, sizeof(snap_buf), "-DGLUE_SNAP_SIZE=%uu", cfg->snap_size);
            args = cstr_array_append(args, strdup(snap_buf));
        }
        args = cstr_array_append(args, "-c");
        args = cstr_array_append(args, "-o");
        args = cstr_array_append(args, mod_o);
        args = cstr_array_append(args, mod_c);
        nescore_pool_submit(&pool, args);
        relink = 1;
    }

    nescore_pool_wait_all(&pool);

    if (relink || !PATH_EXISTS(out_so) || is_path1_modified_after_path2(lib, out_so)) {
        Cstr_Array args = cstr_array_make(
            nescore_nb_cc(), "-shared", "-fPIC",
            CONCAT("-Wl,--version-script=", export_map),
            "-o", out_so, mod_o, emb_o, NULL);
        for (size_t i = 0; i < gen_count; ++i) {
            args = cstr_array_append(args, nescore_obj_flat(build_dir, "gen_", gen_srcs[i]));
        }
        args = cstr_array_append(args, CONCAT("-L", nso, "/systems/nes"));
        args = cstr_array_append(args, "-lnescore");
        args = cstr_array_append(args, "-Wl,-rpath,$ORIGIN/../..");
        args = cstr_array_append(args, "-Wl,-rpath,$ORIGIN/../../..");
        args = cstr_array_append(args, "-lm");
        nescore_run_sync(args);
        INFO("built %s", out_so);
        return 1;
    }
    return 0;
}

#endif /* NESCORE_CYC_PORT_H */
