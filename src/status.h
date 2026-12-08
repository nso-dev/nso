/* status.h - how each catalog game runs: recompilation, native port built from
 * full source / decompilation, emulated, or not available yet. Pure C (nso.h
 * types only): unit-tested in status_test.c, drawn by statuspanel.h (S key).
 * The type comes from the catalog entry: no dir/binary = not available; a
 * "recomp" directory = recompilation; any other directory must be listed in
 * status_dirs below (an unknown one is reported by Status_Known so the test
 * fails instead of guessing). */
#ifndef NSO_STATUS_H
#define NSO_STATUS_H

#include <stdbool.h>
#include "nso.h"

typedef enum { ST_RECOMP = 0, ST_NATIVE, ST_EMULATED, ST_NONE, ST_COUNT } StatusType;

/* Type of a catalog entry (ST_NONE when it has no dir or binary). */
StatusType Status_Classify(const GameEntry *g);
/* False when the entry has a dir that is neither "recomp" nor in the table. */
bool Status_Known(const GameEntry *g);
/* counts[type] += 1 for every game of games[0..n). */
void Status_Tally(const GameEntry *games, int n, int counts[ST_COUNT]);
/* Rounded share in percent (0 when total <= 0). */
int Status_Percent(int count, int total);

#endif /* NSO_STATUS_H */

#ifdef STATUS_IMPLEMENTATION
#ifndef STATUS_IMPLEMENTATION_ONCE
#define STATUS_IMPLEMENTATION_ONCE

#include <string.h>

typedef struct { const char *dir; StatusType type; } StatusDir;

/* Directories that do not say what they are. Native = port built from full
 * source or a decompilation; recomp = static recompilation (N64Recomp and
 * friends). */
static const StatusDir status_dirs[] = {
    { "systems/nes/smbr", ST_NATIVE },
    { "repos/nes/openmadoola", ST_NATIVE },
    { "repos/nes/opendana", ST_NATIVE },
    { "systems/nes/mm3", ST_RECOMP },
    { "systems/snes/smw", ST_NATIVE },
    { "repos/snes/zelda3", ST_NATIVE },
    { "repos/snes/sm", ST_NATIVE },
    { "systems/n64/starfox", ST_RECOMP },
    { "systems/n64/sm64", ST_NATIVE },
    { "systems/n64/soh", ST_NATIVE },
    { "systems/n64/2s2h", ST_NATIVE },
    { "systems/n64/perfect_dark", ST_NATIVE },
    { "systems/n64/battleship", ST_NATIVE },
    { "systems/n64/starship", ST_NATIVE },
    { "repos/n64/starship", ST_NATIVE },
    { "repos/n64/starship-src/build-cmake", ST_NATIVE },
    { "repos/n64/mk64", ST_NATIVE },
    { "repos/n64/spaghettikart-src/build-cmake", ST_NATIVE },
    { "systems/n64/spaghettikart", ST_NATIVE },
    { "systems/n64/paperboat", ST_NATIVE },
    { "systems/n64/midas", ST_NATIVE },
    { "systems/n64/gdiffuser", ST_NATIVE },
    { "systems/n64/ddr64", ST_NATIVE },
    { "systems/n64/aerogauge", ST_RECOMP },
    { "systems/n64/bk", ST_RECOMP },
    { "repos/n64/bk", ST_RECOMP },
    { "systems/n64/lighthouse", ST_NATIVE },
    { "repos/gamecube/dusklight/build/linux-default-relwithdebinfo", ST_NATIVE },
    { "repos/gamecube/melee-pc", ST_NATIVE },
    { "repos/gamecube/metroidprime", ST_NATIVE },
    { "repos/gamecube/papercut", ST_NATIVE },
    { "mednafen/src", ST_EMULATED },
    { "mupen64plus/mupen64plus-ui-console", ST_EMULATED },   /* N64 ROMs (version_ui.h) */
};

static const StatusDir *Status_Lookup(const char *dir)
{
    for (size_t i = 0; i < sizeof(status_dirs) / sizeof(status_dirs[0]); i++)
        if (strcmp(status_dirs[i].dir, dir) == 0) return &status_dirs[i];
    return NULL;
}

StatusType Status_Classify(const GameEntry *g)
{
    if (!g || !g->dir || !g->binary) return ST_NONE;
    const StatusDir *d = Status_Lookup(g->dir);
    if (d) return d->type;
    if (strstr(g->dir, "recomp")) return ST_RECOMP;
    return ST_NATIVE;
}

bool Status_Known(const GameEntry *g)
{
    if (!g || !g->dir || !g->binary) return true;
    return Status_Lookup(g->dir) || strstr(g->dir, "recomp");
}

void Status_Tally(const GameEntry *games, int n, int counts[ST_COUNT])
{
    for (int i = 0; i < n; i++) {
        if (games[i].group && games[i].group[0]) continue;   /* title alias, not its own game */
        counts[Status_Classify(&games[i])]++;
    }
}

int Status_Percent(int count, int total)
{
    if (total <= 0 || count <= 0) return 0;
    return (int)(((long)count * 100 + total / 2) / total);
}

#endif /* STATUS_IMPLEMENTATION_ONCE */
#endif /* STATUS_IMPLEMENTATION */
