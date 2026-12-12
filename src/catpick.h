/* Catalog row for a folder / file title. An exact title wins; among partial
 * word matches curated rows (ROM / port / box art) win over name-only wiki
 * rows. "Super Mario Bros. 2" is its own wiki row, not the SMB1 port. */
#ifndef NSO_CATPICK_H
#define NSO_CATPICK_H

#include "nso.h"
#include "gamesel.h"

static inline int CatPick_IsPort(const GameEntry *g)
{
    if (!g) return 0;
    if (g->mednafen && g->mednafen[0]) return 0;
    if (g->embeddedModule) return 1;
    if (g->dir && g->dir[0] && g->binary && g->binary[0]) return 1;
    return 0;
}

/* norm[i] = Gs_Norm of rows[i].title (256 bytes each), or NULL: a caller that looks many names up in
 * the same rows makes it once instead of Gs_MatchScore normalizing every title on every call. */
static inline const GameEntry *CatPick_BestNorm(const GameEntry *rows, int n, const char *name,
                                                const char (*norm)[256])
{
    const GameEntry *best = NULL;
    char nameNorm[256];
    int bestScore = 0, bestPri = -1;
    if (!rows || !name || !name[0]) return NULL;
    Gs_Norm(name, nameNorm, sizeof(nameNorm));
    for (int i = 0; i < n; i++) {
        const GameEntry *e = &rows[i];
        int score, pri = 0, exact, bestExact;
        if (!e->title || !e->title[0]) continue;
        score = norm ? Gs_MatchScoreNorm(nameNorm, norm[i]) : Gs_MatchScore(name, e->title);
        if (score < 500) continue;
        if (e->rom && e->rom[0]) pri += 2;
        if (CatPick_IsPort(e)) pri += 2;
        if (e->boxartPath && e->boxartPath[0]) pri += 1;
        exact = score >= 1000;
        bestExact = bestScore >= 1000;
        if (!best || exact > bestExact
            || (exact == bestExact && (pri > bestPri || (pri == bestPri && score > bestScore)))) {
            best = e;
            bestPri = pri;
            bestScore = score;
        }
    }
    return best;
}

static inline const GameEntry *CatPick_Best(const GameEntry *rows, int n, const char *name)
{
    return CatPick_BestNorm(rows, n, name, NULL);
}

#endif /* NSO_CATPICK_H */
