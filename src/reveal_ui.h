/* reveal_ui.h - The new-cover reveal (a newly installed game's NEW placeholder flips to its cover on A).
 * Part of main.c's single translation unit: main.c includes it at this
 * point of the file, after everything it uses. */
#ifndef NSO_REVEAL_UI_H
#define NSO_REVEAL_UI_H

static void CoverReveal_Path(int sys, char *dst, size_t n)
{
    const char *id = (sys >= 0 && sys < systemCount && systems[sys].platform)
        ? systems[sys].platform->id : "sys";
    snprintf(dst, n, "%s/systems/%s/config/unrevealed.txt", GetBaseDirectory(), id);
}

static void CoverReveal_SetText(int sys, const char *text)
{
    if (sys < 0 || sys >= systemCount) return;
    free(coverRevealText[sys]);
    coverRevealText[sys] = NULL;
    if (text && text[0]) {
        size_t n = strlen(text) + 1;
        coverRevealText[sys] = malloc(n);
        if (coverRevealText[sys]) memcpy(coverRevealText[sys], text, n);
    }
}

static const char *CoverReveal_TextOf(int sys)
{
    if (sys < 0 || sys >= systemCount) return "";
    return coverRevealText[sys] ? coverRevealText[sys] : "";
}

static void CoverReveal_Save(int sys)
{
    char path[2112];
    const char *text;
    if (sys < 0 || sys >= systemCount) return;
    CoverReveal_Path(sys, path, sizeof(path));
    EnsureParentDirectory(path);
    text = CoverReveal_TextOf(sys);
    if (!text[0]) {
        if (FileExists(path)) remove(path);
        return;
    }
    if (!SaveFileText(path, text)) fprintf(stderr, "NSO: cannot save %s\n", path);
}

static void CoverReveal_LoadAll(void)
{
    int s;
    for (s = 0; s < systemCount; s++) {
        char path[2112];
        char *text;
        CoverReveal_Path(s, path, sizeof(path));
        if (!FileExists(path)) continue;
        text = LoadFileText(path);
        if (!text) continue;
        CoverReveal_SetText(s, text);
        UnloadFileText(text);
    }
}

static void CoverReveal_KeyOf(const GameEntry *g, char *dst, size_t n)
{
    Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL,
               dst, n);
}

static int CoverReveal_IsKey(int idx)
{
    char key[COVER_KEY_MAX];
    if (idx < 0 || idx >= MAX_GAMES || idx >= ActiveGameCount()) return 0;
    CoverReveal_KeyOf(&ActiveGames()[idx], key, sizeof(key));
    return CoverReveal_Has(CoverReveal_TextOf(currentSystem), key);
}

static int CoverReveal_Commit(int sys, const char *key, int want)
{
    static char buf[MAX_GAMES * 512];
    if (!key || !key[0] || sys < 0 || sys >= systemCount) return 0;
    if (CoverReveal_Write(CoverReveal_TextOf(sys), key, want, buf, sizeof(buf)) != 0) {
        fprintf(stderr, "NSO: unrevealed list too long, not saved\n");
        return 0;
    }
    CoverReveal_SetText(sys, buf);
    CoverReveal_Save(sys);
    return 1;
}

/* Show the NEW face while a newly installed cover is still unrevealed, including
 * the first half of the flip (scale 1→0 with HideAnim_FlipScale). */
static int CoverReveal_ShowNew(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES || !CoverReveal_IsKey(idx)) return 0;
    if (!coverRevealFlip[idx]) return 1;
    return coverRevealT[idx] < HIDEANIM_FLIP_SEC;
}

static void CoverReveal_Start(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES || !CoverReveal_IsKey(idx)) return;
    if (coverRevealFlip[idx]) return;
    coverRevealFlip[idx] = 1;
    coverRevealT[idx] = 0.0f;
    Sfx_Play(SFX_NAVIGATE);
}

/* A on an unrevealed (or still flipping) tile only starts/keeps the flip. */
static int CoverReveal_OnConfirm(int idx)
{
    if (idx < 0 || idx >= MAX_GAMES) return 0;
    if (!CoverReveal_IsKey(idx) && !coverRevealFlip[idx]) return 0;
    if (CoverReveal_IsKey(idx) && !coverRevealFlip[idx]) CoverReveal_Start(idx);
    return 1;
}

static void CoverReveal_ApplyScale(int idx, float *x, float *w)
{
    float t, sx, cx;
    if (idx < 0 || idx >= MAX_GAMES || !coverRevealFlip[idx] || !x || !w) return;
    t = coverRevealT[idx];
    sx = (t < HIDEANIM_FLIP_SEC)
        ? HideAnim_FlipScale(t)
        : HideAnim_FlipScale(2.0f * HIDEANIM_FLIP_SEC - t);
    cx = *x + *w * 0.5f;
    *w *= sx;
    *x = cx - *w * 0.5f;
}

static void CoverReveal_Finish(int idx)
{
    char key[COVER_KEY_MAX];
    if (idx < 0 || idx >= MAX_GAMES) return;
    if (idx < ActiveGameCount()) {
        CoverReveal_KeyOf(&ActiveGames()[idx], key, sizeof(key));
        CoverReveal_Commit(currentSystem, key, 0);
    }
    coverRevealFlip[idx] = 0;
    coverRevealT[idx] = 0.0f;
}

static void CoverReveal_Update(float dt)
{
    int i, n = ActiveGameCount();
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (i = 0; i < n; i++) {
        if (!coverRevealFlip[i]) continue;
        coverRevealT[i] += dt;
        if (coverRevealT[i] >= 2.0f * HIDEANIM_FLIP_SEC)
            CoverReveal_Finish(i);
    }
}

/* A game was just installed (a port build finished, not an update rebuild): its cover stays behind
 * the NEW placeholder until A plays the flip once. */
static void CoverReveal_ArmInstalled(const PortAsset *a)
{
    if (!a || !a->dir) return;
    for (int s = 0; s < systemCount; s++) {
        const GameEntry *games = systems[s].games;
        int n = systems[s].gameCount ? *systems[s].gameCount : 0;
        for (int g = 0; games && g < n; g++) {
            char key[COVER_KEY_MAX];
            if (!games[g].dir || strcmp(games[g].dir, a->dir) != 0) continue;
            CoverReveal_KeyOf(&games[g], key, sizeof(key));
            CoverReveal_Commit(s, key, 1);
            return;
        }
    }
}

#endif
