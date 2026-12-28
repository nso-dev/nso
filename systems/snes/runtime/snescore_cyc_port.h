/* snescore_cyc_port.h - NSO SNES framework (snescore): shared nobuild driver
 * for SNESRecomp ports.
 *
 * systems/snes/build.c fills a SnescoreCycPort for each game (generated C list,
 * ROM slice, module metadata) and calls snescore_cyc_port_build_module().
 *
 * Include after nobuild.h (with NOBUILD_IMPLEMENTATION) and snescore_nobuild.h. */
#ifndef SNESCORE_CYC_PORT_H
#define SNESCORE_CYC_PORT_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    const char *game;
    const char *rom_desc;
    const char *state_magic;
    const char *so;
    const char *module_src;
    const char *module_obj;
    const char *assets_symbol;
    size_t      rom_skip;
    size_t      rom_limit;
    const char *const *gen_sources;
    size_t      gen_count;
} SnescoreCycPort;

static const char *g_snes_rom;

static const char *const g_snescore_hw_sources[] = {
    "common_cpu_infra.c",
    "cpu_state.c",
    "crc32.c",
    "execution_mode.c",
    "beam_frame_driver.c",
    "guarded_patch.c",
    "program_module.c",
    "recomp_hw.c",
    "sha256.c",
    "util.c",
    "widescreen.c",
    "snes/apu.c",
    "snes/audio_shadow.c",
    "snes/cart.c",
    "snes/color_lut.c",
    "snes/cpu.c",
    "snes/cx4.c",
    "snes/dma.c",
    "snes/dsp.c",
    "snes/dsp_clock.c",
    "snes/dsp_shadow.c",
    "snes/dsp1.c",
    "snes/dsp1_hle.c",
    "snes/hd_jobs.c",

    "snes/aot_runner.c",
    "snes/joypad.c",
    "snes/last_cycle.c",
    "snes/metatile_background.c",
    "snes/msu1.c",
    "snes/ppu.c",
    "snes/ppu_legacy.c",
    "snes/sa1.c",
    "snes/sdd1.c",
    "snes/snes.c",
    "snes/snes_other.c",
    "snes/spc.c",
    "snes/superfx.c",
    "snes/tier2_capture.c",
    "snes/ws_guard.c",
    "snes/ws_picture_extend.c",
    "snes/ws_region.c",
    "snes/ws_shadow.c",
};

static inline Cstr snescore_cyc_port_obj_for(Cstr prefix, Cstr rel)
{
    size_t n = strlen(rel);
    char *flat = (char *)malloc(n + 1);
    if (!flat) PANIC("oom");
    for (size_t i = 0; i < n; ++i) {
        flat[i] = (rel[i] == '/' || rel[i] == '.') ? '_' : rel[i];
    }
    flat[n] = '\0';
    return CONCAT("build/", prefix, flat, ".o");
}

static inline void snescore_cyc_port_run(Cstr_Array args)
{
    Cmd cmd = { .line = args };
    cmd_run_sync(cmd);
}

/* ---- Parallel compile worker pool ------------------------------------ */
static inline size_t snescore_nb_jobs(void)
{
    const char *env = getenv("SNES_JOBS");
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
} SnescoreJobPool;

static inline void snescore_pool_init(SnescoreJobPool *p)
{
    p->max_jobs = snescore_nb_jobs();
    p->running = 0;
    p->failed = 0;
}

static inline void snescore_pool_reap_one(SnescoreJobPool *p)
{
    int status = 0;
    pid_t pid;
    do {
        pid = waitpid(-1, &status, 0);
    } while (pid < 0 && errno == EINTR);
    if (pid < 0) PANIC("waitpid failed: %s", strerror(errno));
    --p->running;
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        p->failed = 1;
    }
}

static inline void snescore_pool_submit(SnescoreJobPool *p, Cstr_Array args)
{
    while (p->running >= p->max_jobs) {
        snescore_pool_reap_one(p);
    }
    if (p->failed) {
        while (p->running > 0) snescore_pool_reap_one(p);
        PANIC("compile job failed");
    }
    Cmd cmd = { .line = args };
    (void)cmd_run_async(cmd, NULL, NULL);
    ++p->running;
}

static inline void snescore_pool_wait_all(SnescoreJobPool *p)
{
    while (p->running > 0) {
        snescore_pool_reap_one(p);
    }
    if (p->failed) PANIC("compile job failed");
}

/* ---- systems/snes/libsnescore.so -------------------------------------
 * The snescore_hw runtime is built once into the shared library
 * systems/snes/libsnescore.so (objects in systems/snes/runtime/build/).
 * Every game module links against it (-lsnescore) instead of compiling its
 * own copy, so a runtime fix is one libsnescore rebuild for all games.
 * Game modules find it through -Wl,-rpath,'$ORIGIN/../..' (installed in
 * systems/snes/games/<id>/) or '$ORIGIN/../../..' (repo build/ dir).
 * Root ./nobuild also calls snescore_build_shared_lib(). */
static inline Cstr snescore_shared_lib_path(void)
{
    return PATH(snescore_nb_nso_dir("snescore"), "systems", "snes", "libsnescore.so");
}

static inline bool snescore_hw_tree_newer(Cstr dirpath, Cstr obj)
{
    bool newer = false;
    FOREACH_FILE_IN_DIR(name, dirpath, {
        if (!newer && strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            Cstr path = PATH(dirpath, name);
            if (IS_DIR(path)) {
                newer = name[0] != '.' && snescore_hw_tree_newer(path, obj);
            } else {
                newer = snescore_nb_newer(path, obj);
            }
        }
    });
    return newer;
}

/* Builds or refreshes systems/snes/libsnescore.so. Returns 1 if relinked. */
static inline int snescore_build_shared_lib(void)
{
    const char *nso = snescore_nb_nso_dir("snescore");
    Cstr rt = PATH(nso, "systems", "snes", "runtime");
    Cstr hw = PATH(rt, "snescore_hw");
    Cstr objdir = PATH(rt, "build");
    Cstr lib = snescore_shared_lib_path();
    size_t hw_count = sizeof(g_snescore_hw_sources) / sizeof(g_snescore_hw_sources[0]);
    int changed = 0;
    SnescoreJobPool pool;

    MKDIRS(objdir);
    snescore_pool_init(&pool);
    for (size_t i = 0; i <= hw_count; ++i) {
        int is_rtl = (i == hw_count);
        Cstr rel = is_rtl ? "snescore_rtl.c" : g_snescore_hw_sources[i];
        Cstr src = PATH(hw, rel);
        Cstr obj = PATH(objdir, snescore_cyc_port_obj_for("hw_", rel) + strlen("build/"));
        int dirty = !PATH_EXISTS(obj) || is_path1_modified_after_path2(src, obj) ||
                    snescore_hw_tree_newer(hw, obj);
        if (!dirty) continue;

        Cstr_Array args;
        if (is_rtl) {
            args = cstr_array_make(
                snescore_nb_cc(), SNESCORE_CFLAGS,
                snescore_nb_runtime_include(),
                CONCAT("-I", hw), CONCAT("-I", hw, "/snes"), NULL);
        } else {
            args = cstr_array_make(
                snescore_nb_cc(),
                "-std=c11", "-O2", "-fPIC", "-w",
                "-DSNESRECOMP_TRACE=0", "-DSNESRECOMP_ENABLE_MODS=0",
                "-DSYSTEM_VOLUME_MIXER_AVAILABLE=0",
                "-DSNESRECOMP_APU_NATIVE=1", "-DSNESRECOMP_DSP_NATIVE_MIX=1",
                "-DSNESRECOMP_PPU_SPAN_RENDERER=0", "-DSNESRECOMP_INTERP_FUSED_ROM_READ=1",
                "-DSNESRECOMP_LEGACY_MODE7_NATIVE=1", "-DSNESRECOMP_SA1_TIMER_NATIVE=1",
                "-DSNESRECOMP_SUPERFX_IDLE_NATIVE=1", "-DSNESRECOMP_CX4_GRAPHICS_HLE=1",
                "-DSNESRECOMP_SUPERFX_TASK_HLE=1", "-DSNESRECOMP_CRC32_SLICES=8",
                "-DSNESRECOMP_EXECUTION_DEFAULT_MODE=0",
                CONCAT("-I", hw), CONCAT("-I", hw, "/snes"), NULL);
        }
        /* Default visibility: game modules call these runtime symbols. */
        args = cstr_array_append(args, "-fvisibility=default");
        args = cstr_array_append(args, "-c");
        args = cstr_array_append(args, "-o");
        args = cstr_array_append(args, obj);
        args = cstr_array_append(args, src);
        snescore_pool_submit(&pool, args);
        changed = 1;
    }
    snescore_pool_wait_all(&pool);

    if (changed || !PATH_EXISTS(lib)) {
        Cstr_Array args = cstr_array_make(snescore_nb_cc(), "-shared", "-fPIC",
                                          "-Wl,-soname,libsnescore.so", "-o", lib, NULL);
        for (size_t i = 0; i <= hw_count; ++i) {
            Cstr rel = i == hw_count ? "snescore_rtl.c" : g_snescore_hw_sources[i];
            args = cstr_array_append(args, PATH(objdir, snescore_cyc_port_obj_for("hw_", rel) + strlen("build/")));
        }
        args = cstr_array_append(args, "-lm");
        snescore_cyc_port_run(args);
        return 1;
    }
    return 0;
}

static inline int snescore_cyc_port_compile_strict(SnescoreJobPool *pool,
                                                   const SnescoreCycPort *cfg,
                                                   Cstr src, Cstr obj,
                                                   int include_nso_sdk)
{
    const char *nso = snescore_nb_nso_dir(cfg->game);
    Cstr hw = PATH(nso, "systems", "snes", "runtime", "snescore_hw");
    int dirty = !PATH_EXISTS(obj) || is_path1_modified_after_path2(src, obj) ||
                snescore_nb_snescore_changed(obj) ||
                (include_nso_sdk && snescore_nb_host_changed(cfg->game, obj));
    if (!dirty) return 0;

    Cstr_Array args = cstr_array_make(snescore_nb_cc(), SNESCORE_CFLAGS,
                                      snescore_nb_runtime_include(),
                                      CONCAT("-I", hw),
                                      CONCAT("-I", hw, "/snes"),
                                      CONCAT("-DSNESCORE_CYC_GAME=\"", cfg->game, "\""),
                                      CONCAT("-DSNESCORE_CYC_ASSETS=", cfg->assets_symbol),
                                      CONCAT("-DSNESCORE_CYC_ASSETS_LEN=", cfg->assets_symbol, "_len"),
                                      CONCAT("-DSNESCORE_CYC_ROM_DESC=\"", cfg->rom_desc, "\""),
                                      CONCAT("-DSNESCORE_CYC_STATE_MAGIC=\"", cfg->state_magic, "\""),
                                      NULL);
    if (include_nso_sdk) {
        args = cstr_array_append(args, CONCAT("-I", nso, "/sdk"));
        args = cstr_array_append(args, snescore_nb_raylib_include());
    }
    args = cstr_array_append(args, "-c");
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, obj);
    args = cstr_array_append(args, src);
    snescore_pool_submit(pool, args);
    return 1;
}

static inline int snescore_cyc_port_compile_thirdparty(SnescoreJobPool *pool,
                                                       const SnescoreCycPort *cfg,
                                                       Cstr src, Cstr obj,
                                                       int is_generated)
{
    const char *nso = snescore_nb_nso_dir(cfg->game);
    Cstr hw = PATH(nso, "systems", "snes", "runtime", "snescore_hw");
    int dirty = !PATH_EXISTS(obj) || is_path1_modified_after_path2(src, obj);
    if (!dirty) return 0;

    Cstr_Array args = cstr_array_make(
        snescore_nb_cc(),
        "-std=c11", is_generated ? (getenv("SNES_GEN_OPT") && getenv("SNES_GEN_OPT")[0] ? getenv("SNES_GEN_OPT") : "-O0") : "-O2", "-fPIC", "-fvisibility=hidden", "-w",
        "-DSNESRECOMP_TRACE=0", "-DSNESRECOMP_ENABLE_MODS=0",
        "-DSYSTEM_VOLUME_MIXER_AVAILABLE=0",
        "-DSNESRECOMP_APU_NATIVE=1", "-DSNESRECOMP_DSP_NATIVE_MIX=1",
        "-DSNESRECOMP_PPU_SPAN_RENDERER=0", "-DSNESRECOMP_INTERP_FUSED_ROM_READ=1",
        "-DSNESRECOMP_LEGACY_MODE7_NATIVE=1", "-DSNESRECOMP_SA1_TIMER_NATIVE=1",
        "-DSNESRECOMP_SUPERFX_IDLE_NATIVE=1", "-DSNESRECOMP_CX4_GRAPHICS_HLE=1",
        "-DSNESRECOMP_SUPERFX_TASK_HLE=1", "-DSNESRECOMP_CRC32_SLICES=8",
        "-DSNESRECOMP_EXECUTION_DEFAULT_MODE=0",
        CONCAT("-I", hw),
        CONCAT("-I", hw, "/snes"),
        NULL);
    if (is_generated) {
        args = cstr_array_append(args, "-Wno-implicit-function-declaration");
        args = cstr_array_append(args, "-Icore/generated");
    }
    args = cstr_array_append(args, "-c");
    args = cstr_array_append(args, "-o");
    args = cstr_array_append(args, obj);
    args = cstr_array_append(args, src);
    snescore_pool_submit(pool, args);
    return 1;
}

static inline int snescore_cyc_port_build_module(const SnescoreCycPort *cfg)
{
    const char *nso = snescore_nb_nso_dir(cfg->game);
    Cstr export_map = snescore_nb_export_map();
    int changed = 0;
    SnescoreJobPool pool;

    MKDIRS("build");
    if (!g_snes_rom) {
        PANIC("%s: no ROM path given", cfg->game);
    }

    /* 1. Build the shared snescore runtime once (systems/snes/libsnescore.so) */
    Cstr lib = snescore_shared_lib_path();
    changed |= snescore_build_shared_lib();
    changed |= snescore_nb_newer(lib, cfg->so);

    /* 2. Bake ROM assets at build time before launching parallel compiles */
    int embedded_changed = snescore_nb_embed_rom(g_snes_rom, cfg->assets_symbol,
                                                 cfg->rom_skip, cfg->rom_limit);
    if (embedded_changed && PATH_EXISTS("build/embedded_rom.o")) {
        RM("build/embedded_rom.o");
    }
    changed |= embedded_changed;

    /* 3. Compile generated C files, embedded_rom.c, and shared nsomod.c in parallel */
    snescore_pool_init(&pool);
    for (size_t i = 0; i < cfg->gen_count; ++i) {
        Cstr src = cfg->gen_sources[i];
        Cstr obj = snescore_cyc_port_obj_for("gen_", src);
        changed |= snescore_cyc_port_compile_thirdparty(&pool, cfg, src, obj, 1);
    }
    changed |= snescore_cyc_port_compile_thirdparty(&pool, cfg, "build/embedded_rom.c",
                                                    "build/embedded_rom.o", 0);
    changed |= snescore_cyc_port_compile_strict(&pool, cfg, cfg->module_src, cfg->module_obj, 1);
    snescore_pool_wait_all(&pool);

    /* 4. Link game module against libsnescore.so */
    if (changed || !PATH_EXISTS(cfg->so) ||
        is_path1_modified_after_path2(export_map, cfg->so)) {
        Cstr_Array args = cstr_array_make(snescore_nb_cc(), "-shared", "-fPIC", "-fvisibility=hidden",
                                          "-o", cfg->so, cfg->module_obj, "build/embedded_rom.o", NULL);
        for (size_t i = 0; i < cfg->gen_count; ++i) {
            args = cstr_array_append(args, snescore_cyc_port_obj_for("gen_", cfg->gen_sources[i]));
        }
        args = cstr_array_append(args, CONCAT("-L", PATH(nso, "systems", "snes")));
        args = cstr_array_append(args, "-lsnescore");
        args = cstr_array_append(args, "-Wl,-rpath,$ORIGIN/../..");
        args = cstr_array_append(args, "-Wl,-rpath,$ORIGIN/../../..");
        args = cstr_array_append(args, "-lm");
        args = cstr_array_append(args, snescore_nb_version_script());
        snescore_cyc_port_run(args);
    }
    return changed;
}

#endif /* SNESCORE_CYC_PORT_H */
