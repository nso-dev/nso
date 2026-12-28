/* status_test.c - the port-type classification behind the S overlay.
 * The overlay tallies only the active system; each catalog is checked the
 * same way, plus a few known titles. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <string.h>
#include "nso.h"
#define NES_IMPLEMENTATION
#include "../systems/nes/nes.h"

void Sfx_Play(SfxId id) { (void)id; }   /* nes.h's open sound, not played by the test */
#define STATUS_IMPLEMENTATION
#include "status.h"

static int fails = 0;

static void expect(const char *what, int got, int want)
{
    if (got != want) {
        fprintf(stderr, "%s: got %d, want %d\n", what, got, want);
        fails++;
    }
}

static const GameEntry *find(const GameEntry *g, int n, const char *title)
{
    for (int i = 0; i < n; i++) if (strcmp(g[i].title, title) == 0) return &g[i];
    return NULL;
}

static void type_of(const GameEntry *g, int n, const char *title, StatusType want)
{
    const GameEntry *e = find(g, n, title);
    if (!e) { fprintf(stderr, "no game \"%s\"\n", title); fails++; return; }
    expect(title, Status_Classify(e), want);
}

/* Catalog titles (aliases skipped) whose type is ST_NONE, counted from the catalog itself. */
static int count_none(const GameEntry *g, int n)
{
    int none = 0;
    for (int i = 0; i < n; i++) {
        if (g[i].group && g[i].group[0]) continue;
        if (Status_Classify(&g[i]) == ST_NONE) none++;
    }
    return none;
}

static void check_sys(const char *name, const GameEntry *g, int n,
                      int want[ST_COUNT], int out[ST_COUNT])
{
    int counts[ST_COUNT] = { 0 };
    int listed = 0;
    char label[64];
    for (int i = 0; i < n; i++) {
        if (g[i].group && g[i].group[0]) continue;   /* title alias, not its own game */
        listed++;
        if (!Status_Known(&g[i])) {
            fprintf(stderr, "%s: unclassified dir: %s\n", name, g[i].dir);
            fails++;
        }
    }
    Status_Tally(g, n, counts);
    expect(name, counts[0] + counts[1] + counts[2], listed);
    snprintf(label, sizeof(label), "%s recomp", name);   expect(label, counts[ST_RECOMP], want[ST_RECOMP]);
    snprintf(label, sizeof(label), "%s native", name);   expect(label, counts[ST_NATIVE], want[ST_NATIVE]);
    snprintf(label, sizeof(label), "%s none", name);     expect(label, counts[ST_NONE], want[ST_NONE]);
    printf("%s: %d games — recomp %d (%d%%), native %d (%d%%), none %d (%d%%)\n",
           name, listed,
           counts[ST_RECOMP], Status_Percent(counts[ST_RECOMP], listed),
           counts[ST_NATIVE], Status_Percent(counts[ST_NATIVE], listed),
           counts[ST_NONE], Status_Percent(counts[ST_NONE], listed));
    for (int t = 0; t < ST_COUNT; t++) out[t] += counts[t];
}

int main(void)
{
    (void)Nes_PlayOpenSound;   /* defined by nes.h for main.c */
    int counts[ST_COUNT] = { 0 }, total;
    /* NES "none" comes from the catalog at run time, not a fixed number */
    check_sys("NES", nes_games, nes_game_count, (int[ST_COUNT]){ 0, 50, count_none(nes_games, nes_game_count) }, counts);
    total = 0;
    for (int i = 0; i < nes_game_count; i++) if (!nes_games[i].group || !nes_games[i].group[0]) total++;
    expect("sum of categories", counts[0] + counts[1] + counts[2], total);
    expect("NES native", counts[ST_NATIVE], 50);   /* the NES catalog: SMBR, Contra, Mega Man 1-6, Metroid, Teenage Mutant Ninja Turtles 2, Ninja Gaiden 1-3, Super C, Abadox, 1942, Galaga, Magic Carpet, Gradius, Super Mario Bros. 3, Super Mario Bros. 2, Batman: Return of the Joker, Alpha Mission, Tiger-Heli, Gun Smoke, Battletoads, Battletoads Double Dragon, Castlevania, Castlevania II, Castlevania III, Chip 'n Dale, Darkwing Duck, Double Dragon, Double Dragon II, Double Dragon III, Pac-Man, Ms. Pac-Man, Duck Hunt, Duck Tales, Duck Tales 2, Excitebike, Dr. Mario, Top Gun, The Legend of Kage, The Legend of Zelda, Mr. Gimmick, Tetris, Donkey Kong Classics, Road Fighter, and Ghosts'n Goblins, all native ports */

    type_of(nes_games, nes_game_count, "Super Mario Bros", ST_NATIVE);
    type_of(nes_games, nes_game_count, "Contra", ST_NATIVE);
    type_of(nes_games, nes_game_count, "Mega Man 2", ST_NATIVE);

    GameEntry unknown = { .title = "x", .dir = "repos/n64/mystery", .binary = "b" };
    expect("unknown dir is flagged", Status_Known(&unknown), 0);
    expect("unknown dir defaults to native", Status_Classify(&unknown), ST_NATIVE);
    GameEntry nobin = { .title = "x", .dir = "repos/n64/x-recomp" };
    expect("no binary = not available", Status_Classify(&nobin), ST_NONE);

    expect("percent 1/3", Status_Percent(1, 3), 33);
    expect("percent 2/3", Status_Percent(2, 3), 67);
    expect("percent of nothing", Status_Percent(5, 0), 0);
    expect("percent all", Status_Percent(7, 7), 100);

    if (fails) return 1;
    printf("status_test: ok\n");
    return 0;
}
