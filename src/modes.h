/* modes.h - launcher modes: Borrow mode and Completionist mode (Jefferson's TODO list).
 *
 * Borrow mode: the user turns it on, then borrows one game of any system. For 48 hours only that
 * game can be played; every other game is blocked. When the 48 hours end the borrow is over and
 * another game can be borrowed. While the mode is on, some games are "lent out" (as if someone
 * else borrowed them): chosen from a seed, about one in four, stable until the next borrow ends.
 * The mode can only be turned off while no game is borrowed.
 *
 * Completionist mode: in each system the first game (catalog order) is open; each next game opens
 * when the one before it is completed. A game reports completion through the optional module
 * export nsomod_completed (sdk/nsomod.h), polled by main.c while the game runs.
 *
 * State lives in NSO's global nso.cfg, using its existing config functions.
 * Part of main.c's single translation unit. */
#ifndef NSO_MODES_H
#define NSO_MODES_H

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MODES_BORROW_SEC (48 * 3600)
#define MODES_KEY 256
#define MODES_DONE_MAX 1024

/* ModesBlock is declared in main.c, before GameTint. */

static struct {
    bool loaded;
    bool borrowOn;
    char borrowKey[MODES_KEY];    /* "" = nothing borrowed */
    char borrowTitle[128];
    long long borrowStart;        /* unix seconds */
    unsigned seed;                /* lent-out selection */
    bool compOn;
    int menuColors;               /* 0 on controller connection, 1 standard, 2 system */
    char done[MODES_DONE_MAX][MODES_KEY];
    int doneN;
} modes;

static void Modes_Parse(const char *key, const char *v)
{
    if (!strcmp(key, "borrow_mode")) modes.borrowOn = !strcmp(v, "1");
    else if (!strcmp(key, "borrow_game")) snprintf(modes.borrowKey, sizeof modes.borrowKey, "%s", v);
    else if (!strcmp(key, "borrow_title")) snprintf(modes.borrowTitle, sizeof modes.borrowTitle, "%s", v);
    else if (!strcmp(key, "borrow_start")) modes.borrowStart = atoll(v);
    else if (!strcmp(key, "seed")) modes.seed = (unsigned)strtoul(v, NULL, 10);
    else if (!strcmp(key, "completionist")) modes.compOn = !strcmp(v, "1");
    else if (!strcmp(key, "menu_colors")) { int c = atoi(v); modes.menuColors = (c >= 0 && c <= 2) ? c : 0; }
    else if (!strcmp(key, "completed") && v[0] && modes.doneN < MODES_DONE_MAX)
        snprintf(modes.done[modes.doneN++], MODES_KEY, "%s", v);
}

static bool Modes_Write(void)
{
    char path[2200], borrowStart[32], seed[32], colors[16];
    Lang_ConfigPath(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (f) {
        while (fgetc(f) != EOF) {}
        bool bad = ferror(f) != 0;
        fclose(f);
        if (bad) { fprintf(stderr, "NSO: cannot read %s\n", path); return false; }
    } else if (errno != ENOENT) {
        fprintf(stderr, "NSO: cannot read %s\n", path);
        return false;
    }
    char *text = Cfg_ReadAll(path);
    snprintf(borrowStart, sizeof borrowStart, "%lld", modes.borrowStart);
    snprintf(seed, sizeof seed, "%u", modes.seed);
    snprintf(colors, sizeof colors, "%d", modes.menuColors);
    bool ok = text != nullptr;
    const char *const keys[] = { "borrow_mode", "borrow_game", "borrow_title", "borrow_start", "seed", "completionist", "menu_colors" };
    const char *const vals[] = { Cfg_FlagValue(modes.borrowOn), modes.borrowKey, modes.borrowTitle, borrowStart, seed,
                                 Cfg_FlagValue(modes.compOn), colors };
    for (size_t i = 0; ok && i < sizeof keys / sizeof keys[0]; i++)
        ok = Cfg_SetKey(&text, keys[i], vals[i]);
    if (ok) ok = Cfg_SetKey(&text, "completed", nullptr);
    if (ok && modes.doneN > 0) {
        size_t len = strlen(text), cap = len + 1;
        for (int i = 0; i < modes.doneN; i++) cap += strlen(modes.done[i]) + 11;
        char *grown = realloc(text, cap);
        if (!grown) ok = false;
        else {
            text = grown;
            if (len && text[len - 1] != '\n') text[len++] = '\n';
            for (int i = 0; i < modes.doneN; i++)
                len += (size_t)snprintf(text + len, cap - len, "completed=%s\n", modes.done[i]);
        }
    }
    if (ok) ok = Cfg_WriteAll(path, text);
    free(text);
    if (!ok) fprintf(stderr, "NSO: cannot save %s\n", path);
    return ok;
}

static void Modes_Save(void)
{
    Modes_Write();
}

static void Modes_Load(void)
{
    char path[2200], legacy[2200], dir[2200];
    modes.loaded = true;
    modes.seed = (unsigned)time(NULL);
    Lang_ConfigPath(path, sizeof path);
    char *text = Cfg_ReadAll(path);
    for (char *p = text, *next; p && *p; p = next) {
        next = strchr(p, '\n');
        if (next) *next++ = '\0';
        size_t len = strlen(p);
        while (len && (p[len - 1] == '\r' || p[len - 1] == ' ')) p[--len] = '\0';
        char *eq = strchr(p, '=');
        if (eq) { *eq = '\0'; Modes_Parse(p, eq + 1); }
    }
    free(text);

    /* One-time migration of the separate modes file into nso.cfg. */
    snprintf(dir, sizeof dir, "%s/saves/modes", GetBaseDirectory());
    snprintf(legacy, sizeof legacy, "%s/modes.txt", dir);
    FILE *f = fopen(legacy, "r");
    if (!f) return;
    char line[512];
    modes.doneN = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (eq) { *eq = '\0'; Modes_Parse(line, eq + 1); }
    }
    bool ok = !ferror(f);
    fclose(f);
    if (!ok || !Modes_Write()) {
        fprintf(stderr, "NSO: could not migrate %s; keeping it\n", legacy);
        return;
    }
    if (remove(legacy) != 0) { fprintf(stderr, "NSO: cannot remove %s\n", legacy); return; }
    rmdir(dir);
    snprintf(dir, sizeof dir, "%s/saves", GetBaseDirectory());
    rmdir(dir);
}

/* Stable key of a game: its folder (systems/<sys>/games/<id>). */
static void Modes_KeyOf(const GameEntry *g, char *out, size_t n)
{
    snprintf(out, n, "%s", g && g->dir ? g->dir : "");
}

static unsigned Modes_Hash(const char *s, unsigned seed)
{
    unsigned h = 2166136261u ^ seed;
    for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return h;
}

static bool Modes_Borrowed(void) { return modes.borrowOn && modes.borrowKey[0]; }

/* Ends the borrow when its 48 hours are over; picks a new lent-out set. */
static void Modes_Tick(void)
{
    if (!modes.loaded) Modes_Load();
    if (!Modes_Borrowed()) return;
    long long now = (long long)time(NULL);
    if (now >= modes.borrowStart + MODES_BORROW_SEC) {
        modes.borrowKey[0] = '\0';
        modes.borrowTitle[0] = '\0';
        modes.borrowStart = 0;
        modes.seed = (unsigned)now ^ (modes.seed * 2654435761u);
        Modes_Save();
        Notify_Show("Borrow over: you can borrow another game", (Texture2D){ 0 }, false);
    }
}

static long long Modes_BorrowLeft(void)
{
    if (!Modes_Borrowed()) return 0;
    long long left = modes.borrowStart + MODES_BORROW_SEC - (long long)time(NULL);
    return left > 0 ? left : 0;
}

static bool Modes_IsDone(const char *key)
{
    for (int i = 0; i < modes.doneN; i++) if (!strcmp(modes.done[i], key)) return true;
    return false;
}

/* Records a completion; true when it was new. */
static bool Modes_MarkDone(const char *key)
{
    if (!key || !key[0] || Modes_IsDone(key) || modes.doneN >= MODES_DONE_MAX) return false;
    snprintf(modes.done[modes.doneN++], MODES_KEY, "%s", key);
    Modes_Save();
    return true;
}

/* Completionist: open when it is the system's first game or the previous one is completed. */
static bool Modes_Unlocked(int sys, const GameEntry *g)
{
    if (sys < 0 || sys >= systemCount) return true;
    const GameEntry *games = systems[sys].games;
    int n = *systems[sys].gameCount;
    for (int i = 0; i < n; i++) {
        if (&games[i] != g && !(g->dir && games[i].dir && !strcmp(g->dir, games[i].dir))) continue;
        if (i == 0) return true;
        char prev[MODES_KEY];
        Modes_KeyOf(&games[i - 1], prev, sizeof prev);
        return Modes_IsDone(prev);
    }
    return true;
}

static bool Modes_LentOut(const char *key)
{
    return key[0] && Modes_Hash(key, modes.seed) % 4u == 0u;
}

static ModesBlock Modes_BlockOf(int sys, const GameEntry *g)
{
    if (!modes.loaded) Modes_Load();
    if (!g) return MODES_OPEN;
    char key[MODES_KEY];
    Modes_KeyOf(g, key, sizeof key);
    if (Modes_Borrowed() && strcmp(key, modes.borrowKey) != 0) return MODES_BLOCK_BORROW;
    if (modes.borrowOn && !Modes_Borrowed() && Modes_LentOut(key)) return MODES_BLOCK_LENT;
    if (modes.compOn && !Modes_Unlocked(sys, g)) return MODES_BLOCK_LOCKED;
    return MODES_OPEN;
}

static bool Modes_Allows(int sys, const GameEntry *g) { return Modes_BlockOf(sys, g) == MODES_OPEN; }

static const char *Modes_BlockText(ModesBlock b)
{
    switch (b) {
        case MODES_BLOCK_BORROW: return "Borrow mode: only the borrowed game can be played";
        case MODES_BLOCK_LENT: return "Borrowed by someone else";
        case MODES_BLOCK_LOCKED: return "Locked: complete the previous game to unlock";
        default: return "";
    }
}

/* Turns Borrow mode on, or off when nothing is borrowed. Returns false when refused. */
static bool Modes_ToggleBorrow(void)
{
    if (modes.borrowOn && Modes_Borrowed()) return false;
    modes.borrowOn = !modes.borrowOn;
    if (modes.borrowOn) modes.seed = (unsigned)time(NULL) ^ 0x9e3779b9u;
    Modes_Save();
    return true;
}

static void Modes_ToggleComp(void)
{
    modes.compOn = !modes.compOn;
    Modes_Save();
}

/* Borrows g. Lent-out games cannot be borrowed. */
static bool Modes_Borrow(int sys, const GameEntry *g)
{
    if (!modes.borrowOn || Modes_Borrowed() || !g || !g->dir) return false;
    char key[MODES_KEY];
    Modes_KeyOf(g, key, sizeof key);
    if (Modes_LentOut(key)) return false;
    if (modes.compOn && !Modes_Unlocked(sys, g)) return false;
    snprintf(modes.borrowKey, sizeof modes.borrowKey, "%s", key);
    snprintf(modes.borrowTitle, sizeof modes.borrowTitle, "%s", g->title ? g->title : key);
    modes.borrowStart = (long long)time(NULL);
    Modes_Save();
    return true;
}

#endif /* NSO_MODES_H */

/* Menu colors setting: 0 on controller connection (default), 1 standard, 2 system. */
static int Modes_MenuColors(void)
{
    if (!modes.loaded) Modes_Load();
    return modes.menuColors;
}

static void Modes_CycleMenuColors(int dir)
{
    if (!modes.loaded) Modes_Load();
    modes.menuColors = (modes.menuColors + dir + 3) % 3;
    Modes_Save();
}
