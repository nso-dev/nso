/* systems/snes/build.c - builds systems/snes/libsnescore.so and the SNES game
 * modules in systems/snes/repos/<game>/ directly (one recipe for every game;
 * the per-game nobuild.c drivers were removed).
 *
 *   clang -std=c23 -O2 -Wall -Wextra -Werror -o build build.c      (in systems/snes/)
 *
 *   ./build                    libsnescore.so + every game in repos/
 *   ./build core               only libsnescore.so
 *   ./build --list             discovered games and their matched ROMs (read-only)
 *   ./build <game> [game ...]  libsnescore.so + only the named games
 */
#define _DEFAULT_SOURCE
#define NOBUILD_IMPLEMENTATION
#define REBUILD_URSELF(binary_path, source_path)                                        \
    do {                                                                                \
        const char *cc_ = getenv("CC");                                                 \
        CMD(cc_ && cc_[0] ? cc_ : "clang", "-std=c23", "-O2", "-Wall", "-Wextra", "-Werror", \
            "-o", binary_path, source_path);                                            \
    } while (0)
#include "../../nobuild.h"
#include "runtime/snescore_nobuild.h"
#include "runtime/snescore_cyc_port.h"

#include <ctype.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_GAMES 256
#define MAX_DIRS  512

/* Repo names that neither equal, prefix, nor appear inside their ROM folder name. */
static const struct { const char *game, *folder; } ROM_FOLDER_ALIASES[] = {
    {"magicalquestmickey", "MagicalQuestStarringMickeyMouse"},
    {"tmntiv", "TeenageMutantNinjaTurtlesIVTurtlesinTime"},
    {"tmnttf", "TeenageMutantNinjaTurtlesTournamentFighters"},
    {"xmenmutantapocalypse", "XMenMutantApocalipse"},
};

/* Per-game ROM description and 4-byte save-state magic (replaces per-game module/nsomod.c). */
static const struct { const char *game, *rom_desc, *state_magic; } GAME_META[] = {
    {"aladdin", "Aladdin (USA)", "ALDN"},
    {"batmanreturns", "Batman Returns (USA)", "BTRN"},
    {"bikermicefrommars", "Biker Mice From Mars (EUR)", "BMFM"},
    {"castlevaniadraculax", "Castlevania - Dracula X (USA)", "CVDX"},
    {"demonscrest", "Demon's Crest (EUR)", "DMCR"},
    {"donkeykongcountry1", "Donkey Kong Country (USA)", "DKC1"},
    {"finalfight3", "Final Fight 3", "FFT3"},
    {"finalfight", "Final Fight", "FFGT"},
    {"gegegenokitarou", "Gegege no Kitarou: Fukkatsu! Tenma Daiou", "GGKT"},
    {"gooftroop", "Goof Troop", "GOOF"},
    {"gradiusiii", "Gradius III", "GRD3"},
    {"magicaladventure3", "Mickey & Donald: Magical Adventure 3", "MDM3"},
    {"magicalquestmickey", "The Magical Quest Starring Mickey Mouse", "MQMM"},
    {"marvelsuperheroes", "Marvel Super Heroes: War of the Gems", "MSHG"},
    {"megamanvii", "Mega Man 7", "MM07"},
    {"megamanx1", "Mega Man X", "MMX1"},
    {"megamanx2", "Mega Man X2", "MMX2"},
    {"megamanx3", "Mega Man X3", "MMX3"},
    {"pilotwings", "Pilotwings", "PLTW"},
    {"powerrangersthemovie", "Mighty Morphin Power Rangers: The Movie", "MMPR"},
    {"rockmanforte", "Rockman & Forte", "RMFT"},
    {"rocknrollracing", "Rock n' Roll Racing", "RNRR"},
    {"rtypeiii", "R-Type III: The Third Lightning", "RTP3"},
    {"starfox2", "Star Fox 2", "SFX2"},
    {"starfox", "Star Fox", "STFX"},
    {"streetfighterii", "Street Fighter II", "SF2T"},
    {"superghoulsnghosts", "Super Ghouls 'n Ghosts", "SGNG"},
    {"supermariokart", "Super Mario Kart", "SMKT"},
    {"supermariorpg", "Super Mario RPG: Legend of the Seven Stars", "SMRP"},
    {"superrtype", "Super R-Type", "SRTP"},
    {"swatkats", "SWAT Kats: The Radical Squadron", "SWAT"},
    {"tmntiv", "Teenage Mutant Ninja Turtles IV: Turtles in Time", "TMN4"},
    {"tmnttf", "Teenage Mutant Ninja Turtles: Tournament Fighters", "TMNF"},
    {"ultimatemortalkombat3", "Ultimate Mortal Kombat 3", "UMK3"},
    {"wildguns", "Wild Guns", "WLDG"},
    {"xmenmutantapocalypse", "X-Men: Mutant Apocalypse", "XMEN"},
    {"yoshisisland", "Super Mario World 2: Yoshi's Island", "SMW2"},
    {"yuyu", "Yu Yu Hakusho Final", "YUYU"},
};

static void lookup_game_meta(const char *game, const char **rom_desc, const char **state_magic)
{
    for (size_t i = 0; i < sizeof GAME_META / sizeof GAME_META[0]; ++i) {
        if (strcmp(game, GAME_META[i].game) == 0) {
            *rom_desc = GAME_META[i].rom_desc;
            *state_magic = GAME_META[i].state_magic;
            return;
        }
    }
    static char fallback_magic[5];
    size_t n = strlen(game);
    for (size_t i = 0; i < 4; ++i) {
        fallback_magic[i] = i < n ? (char)toupper((unsigned char)game[i]) : 'X';
    }
    fallback_magic[4] = '\0';
    *rom_desc = game;
    *state_magic = fallback_magic;
}

static const char *nso_dir;

static int cmp_cstr(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* Lowercase letters and digits only. */
static Cstr normalize(const char *s)
{
    char *out = malloc(strlen(s) + 1);
    size_t n = 0;
    for (; *s; ++s) {
        if (isalnum((unsigned char)*s)) out[n++] = (char)tolower((unsigned char)*s);
    }
    out[n] = 0;
    return out;
}

static size_t list_dirs(const char *dirpath, const char *must_contain, const char **out, size_t max)
{
    size_t n = 0;
    FOREACH_FILE_IN_DIR(name, dirpath, {
        if (name[0] != '.' && n < max && IS_DIR(PATH(dirpath, name)) &&
            (!must_contain || PATH_EXISTS(PATH(dirpath, name, must_contain)))) {
            out[n++] = strdup(name);
        }
    });
    qsort(out, n, sizeof out[0], cmp_cstr);
    return n;
}

static const char *find_rom_folder(const char *game, const char **folders, size_t count)
{
    for (size_t i = 0; i < sizeof ROM_FOLDER_ALIASES / sizeof ROM_FOLDER_ALIASES[0]; ++i) {
        if (strcmp(game, ROM_FOLDER_ALIASES[i].game) == 0) return ROM_FOLDER_ALIASES[i].folder;
    }
    Cstr g = normalize(game);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(normalize(folders[i]), g) == 0) return folders[i];
    }
    /* Unique folder whose name starts with, or contains, the game name. */
    for (int pass = 0; pass < 2; ++pass) {
        const char *hit = NULL;
        int hits = 0;
        for (size_t i = 0; i < count; ++i) {
            Cstr f = normalize(folders[i]);
            if (pass == 0 ? strncmp(f, g, strlen(g)) == 0 : strstr(f, g) != NULL) {
                hit = folders[i];
                ++hits;
            }
        }
        if (hits == 1) return hit;
    }
    return NULL;
}

static bool is_rom_file(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    static const char *const exts[] = {".sfc", ".smc", ".fig", ".swc"};
    for (size_t i = 0; i < sizeof exts / sizeof exts[0]; ++i) {
        if (strcasecmp(dot, exts[i]) == 0) return true;
    }
    return false;
}

/* The ROM in folder: prefer names starting with the folder name, then the shortest
 * (skips variants such as "(patched)" or "Final Fight Guy"). */
static Cstr find_rom(const char *folder)
{
    Cstr dirpath = PATH(nso_dir, "systems", "snes", "roms", folder);
    if (!IS_DIR(dirpath)) return NULL;
    Cstr f = normalize(folder);
    const char *best = NULL;
    bool best_prefix = false;
    size_t best_len = 0;
    FOREACH_FILE_IN_DIR(name, dirpath, {
        if (is_rom_file(name)) {
            Cstr stem = normalize(name);
            bool prefix = strncmp(stem, f, strlen(f)) == 0;
            size_t len = strlen(stem);
            if (!best || (prefix && !best_prefix) ||
                (prefix == best_prefix && (len < best_len || (len == best_len && strcmp(name, best) < 0)))) {
                best = strdup(name);
                best_prefix = prefix;
                best_len = len;
            }
        }
    });
    return best ? PATH("systems", "snes", "roms", folder, best) : NULL;
}

/* Copies a file; returns false on error. */
static bool copy_file(Cstr src, Cstr dst)
{
    FILE *in = fopen(src, "rb");
    FILE *out = in ? fopen(dst, "wb") : NULL;
    bool ok = in && out;
    char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
    if (in && ferror(in)) ok = false;
    if (in) fclose(in);
    if (out && fclose(out) != 0) ok = false;
    return ok;
}

/* Generated C of a game: every C file in repos/<game>/core/generated/, sorted. */
static size_t list_generated(const char *dirpath, const char **out, size_t max)
{
    size_t n = 0;
    if (!IS_DIR(dirpath)) return 0;
    FOREACH_FILE_IN_DIR(name, dirpath, {
        if (n < max && ENDS_WITH(name, ".c") && strcmp(name, "source_reads_v2.c") != 0) out[n++] = PATH("core", "generated", name);
    });
    qsort(out, n, sizeof out[0], cmp_cstr);
    return n;
}

#define MAX_GEN 4096

/* Builds repos/<game>/build/lib<game>mod.so and installs it as
 * systems/snes/games/<game>/lib<game>mod.so. Runs with cwd = repos/<game>. */
static bool build_game(const char *game, const char *rom)
{
    Cstr repo = PATH(nso_dir, "systems", "snes", "repos", game);
    Cstr rom_path = PATH(nso_dir, rom);
    struct stat st;
    if (stat(rom_path, &st) != 0) {
        fprintf(stderr, "%s: cannot stat ROM %s: %s\n", game, rom_path, strerror(errno));
        return false;
    }
    /* A 512-byte copier header is skipped; the rest of the ROM is baked. */
    size_t skip = (size_t)st.st_size % 1024 == 512 ? 512 : 0;

    const char *gen[MAX_GEN];
    size_t gen_count = list_generated(PATH(repo, "core", "generated"), gen, MAX_GEN);
    if (gen_count == 0) {
        fprintf(stderr, "%s: no generated C in %s/core/generated/\n", game, repo);
        return false;
    }

    const char *rom_desc = NULL, *state_magic = NULL;
    lookup_game_meta(game, &rom_desc, &state_magic);

    SnescoreCycPort cfg = {
        .game          = game,
        .rom_desc      = rom_desc,
        .state_magic   = state_magic,
        .so            = CONCAT("build/lib", game, "mod.so"),
        .module_src    = PATH(nso_dir, "systems", "snes", "runtime", "nsomod.c"),
        .module_obj    = "build/nsomod.o",
        .assets_symbol = CONCAT(game, "_assets"),
        .rom_skip      = skip,
        .rom_limit     = (size_t)st.st_size - skip,
        .gen_sources   = gen,
        .gen_count     = gen_count,
    };

    if (chdir(repo) != 0) {
        fprintf(stderr, "%s: cannot chdir to %s: %s\n", game, repo, strerror(errno));
        return false;
    }
    g_snes_rom = rom_path;
    snescore_cyc_port_build_module(&cfg);

    Cstr dst_dir = PATH(nso_dir, "systems", "snes", "games", game);
    Cstr dst_so = PATH(dst_dir, CONCAT("lib", game, "mod.so"));
    MKDIRS(dst_dir);
    bool ok = copy_file(cfg.so, dst_so);
    if (!ok) fprintf(stderr, "%s: cannot install %s as %s\n", game, cfg.so, dst_so);
    if (chdir(PATH(nso_dir, "systems", "snes")) != 0) PANIC("cannot return to systems/snes");
    return ok;
}

static void usage(const char *prog)
{
    fprintf(stderr, "Usage: %s [core|--list|<game> ...]\n", prog);
}

int main(int argc, char **argv)
{
    /* Work from systems/snes/ (the directory of this binary) so self-rebuild finds build.c. */
    char exe[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (len < 0) PANIC("cannot resolve /proc/self/exe: %s", strerror(errno));
    exe[len] = 0;
    *strrchr(exe, '/') = 0;
    if (chdir(exe) != 0) PANIC("cannot chdir to %s: %s", exe, strerror(errno));

    /* Like GO_REBUILD_URSELF, but keyed on this binary's real path, so it also
     * works when invoked from another directory (e.g. systems/snes/build). */
    Cstr self = PATH(exe, "build");
    if (is_path1_modified_after_path2("build.c", self)) {
        RENAME(self, CONCAT(self, ".old"));
        REBUILD_URSELF(self, "build.c");
        execv(self, argv);
        PANIC("cannot restart %s: %s", self, strerror(errno));
    }

    if (!getenv("NSO_DIR") || !getenv("NSO_DIR")[0]) {
        char *root = realpath("../..", NULL);
        if (!root) PANIC("cannot resolve ../.. from %s", exe);
        setenv("NSO_DIR", root, 1);
    }
    nso_dir = realpath(getenv("NSO_DIR"), NULL);
    if (!nso_dir) PANIC("NSO_DIR %s does not exist", getenv("NSO_DIR"));

    const char *games[MAX_GAMES];
    size_t game_count = list_dirs("repos", PATH("core", "generated"), games, MAX_GAMES);
    const char *folders[MAX_DIRS];
    size_t folder_count = list_dirs("roms", NULL, folders, MAX_DIRS);

    const char *roms[MAX_GAMES];
    size_t unmatched = 0;
    for (size_t i = 0; i < game_count; ++i) {
        const char *folder = find_rom_folder(games[i], folders, folder_count);
        roms[i] = folder ? find_rom(folder) : NULL;
        if (!roms[i]) ++unmatched;
    }

    bool list = argc == 2 && strcmp(argv[1], "--list") == 0;
    if (list) {
        for (size_t i = 0; i < game_count; ++i) {
            printf("%-24s %s\n", games[i], roms[i] ? roms[i] : "NO ROM FOUND");
        }
        printf("%zu games, %zu matched\n", game_count, game_count - unmatched);
        return unmatched ? 1 : 0;
    }
    if (argc == 2 && strcmp(argv[1], "core") == 0) {
        snescore_build_shared_lib();
        return 0;
    }

    /* Select games: all, or the ones named on the command line. */
    bool selected[MAX_GAMES] = {0};
    if (argc < 2) {
        for (size_t i = 0; i < game_count; ++i) selected[i] = true;
    }
    for (int a = 1; a < argc; ++a) {
        size_t i = 0;
        while (i < game_count && strcmp(games[i], argv[a]) != 0) ++i;
        if (i == game_count) {
            fprintf(stderr, "unknown game '%s'\n", argv[a]);
            usage(argv[0]);
            return 1;
        }
        selected[i] = true;
    }

    snescore_build_shared_lib();

    size_t built = 0, failed = 0;
    const char *failures[MAX_GAMES];
    for (size_t i = 0; i < game_count; ++i) {
        if (!selected[i]) continue;
        printf("=== %s\n", games[i]);
        if (!roms[i]) {
            fprintf(stderr, "%s: no ROM found under systems/snes/roms/\n", games[i]);
            failures[failed++] = games[i];
        } else if (build_game(games[i], roms[i])) {
            ++built;
        } else {
            failures[failed++] = games[i];
        }
    }

    printf("\nSNES build summary: %zu built, %zu failed\n", built, failed);
    for (size_t i = 0; i < failed; ++i) printf("  FAILED: %s\n", failures[i]);
    return failed ? 1 : 0;
}
