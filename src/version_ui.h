/* version_ui.h - one grid tile per loose ROM or per-game folder; included by
 * main.c after GameIsLaunchable and before sortpanel.h / Order_Load. */
#ifndef NSO_VERSION_UI_H
#define NSO_VERSION_UI_H

#include <strings.h>

#define VERSION_MAX_MEMBERS 32
#define VERSION_PORT_LABEL "PC port"   /* config/versions-<id>.txt: the group plays its PC port */

typedef struct {
    char key[VERSION_NAME];
    char title[VERSION_NAME];
    int raw[VERSION_MAX_MEMBERS];
    int n;
    int sel;
} VerGroup;

static const GameEntry *verSrc[sizeof(systems) / sizeof(systems[0])];
static const int *verSrcN[sizeof(systems) / sizeof(systems[0])];
static GameEntry verLive[sizeof(systems) / sizeof(systems[0])][MAX_GAMES];
static int verCount[sizeof(systems) / sizeof(systems[0])];
static VerGroup verGrp[sizeof(systems) / sizeof(systems[0])][MAX_GAMES];
static int verGrpN[sizeof(systems) / sizeof(systems[0])];
static bool verReady[sizeof(systems) / sizeof(systems[0])];
static char *verSelText[sizeof(systems) / sizeof(systems[0])];

/* Writable catalog snapshot + scanned folder/loose extras. */
static GameEntry verRaw[sizeof(systems) / sizeof(systems[0])][MAX_GAMES];
static int verRawN[sizeof(systems) / sizeof(systems[0])];
static const GameEntry *verOrigin[sizeof(systems) / sizeof(systems[0])];
static const int *verOriginN[sizeof(systems) / sizeof(systems[0])];
static int verImported[sizeof(systems) / sizeof(systems[0])];
static char verFolderKey[sizeof(systems) / sizeof(systems[0])][MAX_GAMES][VERSION_NAME];
static char verFolderTitle[sizeof(systems) / sizeof(systems[0])][MAX_GAMES][VERSION_NAME];

static const char *Version_SysId(int sys)
{
    return (sys >= 0 && sys < SYSTEM_COUNT && systems[sys].platform)
        ? systems[sys].platform->id : "";
}

static void Version_SelPath(int sys, char *dst, size_t n)
{
    snprintf(dst, n, "%s/config/versions-%s.txt", GetBaseDirectory(), Version_SysId(sys));
}

static void Version_ParseGame(int sys, const GameEntry *g, VersionInfo *v)
{
    Version_Parse(g ? g->title : NULL, NULL, Version_SysId(sys),
                  (g && g->group && g->group[0]) ? g->group : NULL,
                  (g && g->version && g->version[0]) ? g->version : NULL, v);
}

static void Version_NormName(const char *s, char *dst, size_t n)
{
    if (dst && n) dst[0] = '\0';
    if (s && s[0]) Gs_Norm(s, dst, n);
}

/* The normalized base title, title and folder title of a raw row, made on first use. The lookups
 * compare one name against every row; normalizing each row again for each lookup was quadratic.
 * Whatever changes a row's rom, title or folder title calls Version_Touch. */
typedef struct { char base[VERSION_NAME], title[VERSION_NAME], folder[VERSION_NAME]; bool ok; } VerNorm;
static VerNorm verNorm[sizeof(systems) / sizeof(systems[0])][MAX_GAMES];

static void Version_Touch(int sys, int i)
{
    verNorm[sys][i].ok = false;
}

static const VerNorm *Version_RowNorm(int sys, int i)
{
    VerNorm *r = &verNorm[sys][i];
    if (!r->ok) {
        VersionInfo v;
        Version_ParseGame(sys, &verRaw[sys][i], &v);
        Version_NormName(v.base, r->base, sizeof(r->base));
        Version_NormName(verRaw[sys][i].title, r->title, sizeof(r->title));
        Version_NormName(verFolderTitle[sys][i], r->folder, sizeof(r->folder));
        r->ok = true;
    }
    return r;
}

/* What a row is grouped by: its folder title, else its base title, else its title (normalized; "" if none). */
static const char *Version_RawNorm(int sys, int i)
{
    const VerNorm *r;
    if (sys < 0 || i < 0 || i >= verRawN[sys]) return "";
    r = Version_RowNorm(sys, i);
    return r->folder[0] ? r->folder : r->base[0] ? r->base : r->title;
}

static int Version_GroupByTitle(int sys, const char *title);

/* Native / embed port: keep its launcher; a folder ROM becomes another version. */
static int Version_EntryIsPort(const GameEntry *g)
{
    return CatPick_IsPort(g);
}

static int Version_IsPort(int sys, int i)
{
    if (i < 0 || i >= verRawN[sys]) return 0;
    return Version_EntryIsPort(&verRaw[sys][i]);
}

static int Version_GroupHasPort(int sys, const VerGroup *g)
{
    if (!g) return 0;
    for (int m = 0; m < g->n; m++)
        if (Version_IsPort(sys, g->raw[m])) return 1;
    return 0;
}

/* Normalized catalog titles, made by Version_CatNormBegin for the length of a pass that looks many
 * names up (ApplyCatalog, the group titles of Rebuild, Unmatched); NULL outside such a pass. */
static char (*verCatNorm)[256];

static void Version_CatNormBegin(int sys)
{
    int n = (verOrigin[sys] && verOriginN[sys]) ? *verOriginN[sys] : 0;
    free(verCatNorm);
    verCatNorm = n > 0 ? (char (*)[256])calloc((size_t)n, sizeof(*verCatNorm)) : NULL;
    for (int i = 0; verCatNorm && i < n; i++)
        if (verOrigin[sys][i].title && verOrigin[sys][i].title[0])
            Gs_Norm(verOrigin[sys][i].title, verCatNorm[i], sizeof(verCatNorm[i]));
}

static void Version_CatNormEnd(void)
{
    free(verCatNorm);
    verCatNorm = NULL;
}

/* Best catalog row for a folder or file title (catpick.h): an exact title
 * wins, then curated entries (ROM / port / box art) over name-only wiki rows. */
static const GameEntry *Version_BestCatalog(int sys, const char *name)
{
    if (sys < 0 || sys >= SYSTEM_COUNT || !verOrigin[sys]) return NULL;
    return CatPick_BestNorm(verOrigin[sys], verOriginN[sys] ? *verOriginN[sys] : 0, name, verCatNorm);
}

/* Follow GameEntry.group so an odd title ("007 - GoldenEye") uses the
 * canonical catalog row ("GoldenEye 007"). */
static const GameEntry *Version_CanonicalCatalog(int sys, const char *name)
{
    const GameEntry *cat = Version_BestCatalog(sys, name);
    if (cat && cat->group && cat->group[0]) {
        const GameEntry *canon = Version_BestCatalog(sys, cat->group);
        if (canon) return canon;
    }
    return cat;
}

/* Catalog titles with no matching disk game (for Statistics "Not available").
 * Precompute per live game so this stays linear in the catalog size; calling
 * BestCatalog inside the catalog×live loop froze the UI for tens of seconds
 * when opening the status / scraper menu (NES wiki list × a full ROM set). */
static void Version_NormAdd(char (*have)[256], int *nHave, int cap, const char *s)
{
    char buf[256];
    if (!s || !s[0] || *nHave >= cap) return;
    Gs_Norm(s, buf, sizeof(buf));
    if (!buf[0]) return;
    for (int i = 0; i < *nHave; i++)
        if (strcmp(have[i], buf) == 0) return;
    snprintf(have[*nHave], 256, "%s", buf);
    (*nHave)++;
}

static int Version_UnmatchedCatalog(int sys, const GameEntry **dst, int cap)
{
    int nOut = 0, nOrig, nLive, nHave = 0, haveCap;
    char (*have)[256] = NULL;
    const GameEntry **liveBest = NULL;
    if (sys < 0 || sys >= SYSTEM_COUNT || !verOrigin[sys] || !verReady[sys])
        return 0;
    if (!dst || cap <= 0) return 0;
    nOrig = verOriginN[sys] ? *verOriginN[sys] : 0;
    nLive = verCount[sys];
    if (nLive < 0) nLive = 0;
    if (nLive > MAX_GAMES) nLive = MAX_GAMES;
    haveCap = nLive * 3 + 1;
    if (haveCap < 1) haveCap = 1;
    have = (char (*)[256])calloc((size_t)haveCap, 256);
    liveBest = (const GameEntry **)calloc((size_t)(nLive > 0 ? nLive : 1),
                                          sizeof(*liveBest));
    if (!have || !liveBest) {
        free(have);
        free(liveBest);
        return 0;
    }
    Version_CatNormBegin(sys);
    for (int k = 0; k < nLive; k++) {
        int gi;
        const char *lt = verLive[sys][k].title;
        const char *lookup = lt;
        Version_NormAdd(have, &nHave, haveCap, lt);
        gi = Version_GroupByTitle(sys, lt ? lt : "");
        if (gi >= 0) {
            for (int m = 0; m < verGrp[sys][gi].n; m++) {
                int r = verGrp[sys][gi].raw[m];
                if (r < 0 || r >= verRawN[sys]) continue;
                if (verFolderTitle[sys][r][0]) {
                    Version_NormAdd(have, &nHave, haveCap, verFolderTitle[sys][r]);
                    lookup = verFolderTitle[sys][r];
                }
            }
        }
        liveBest[k] = Version_BestCatalog(sys, lookup && lookup[0] ? lookup : (lt ? lt : ""));
    }
    Version_CatNormEnd();
    for (int i = 0; i < nOrig && nOut < cap; i++) {
        const GameEntry *e = &verOrigin[sys][i];
        char eNorm[256];
        int matched = 0;
        if (!e->title || !e->title[0]) continue;
        if (Version_EntryIsPort(e)) continue;
        if (e->group && e->group[0]) continue;   /* title alias, not its own game */
        Gs_Norm(e->title, eNorm, sizeof(eNorm));
        if (!eNorm[0]) continue;
        for (int h = 0; h < nHave; h++)
            if (strcmp(have[h], eNorm) == 0) { matched = 1; break; }
        if (!matched) {
            for (int k = 0; k < nLive; k++)
                if (liveBest[k] == e) { matched = 1; break; }
        }
        if (!matched) dst[nOut++] = e;
    }
    free(have);
    free(liveBest);
    return nOut;
}

static void Version_ImportOrigin(int sys)
{
    if (!verOrigin[sys] || !verOriginN[sys]) return;
    int n = *verOriginN[sys];
    if (n > MAX_GAMES) n = MAX_GAMES;
    /* Disk is the source of truth: only native / embed ports are imported
     * as games. Catalog names are matched later for title, art, and Statistics. */
    while (verImported[sys] < n && verRawN[sys] < MAX_GAMES) {
        int src = verImported[sys]++;
        int i;
        if (!Version_EntryIsPort(&verOrigin[sys][src])) continue;
        i = verRawN[sys];
        verRaw[sys][i] = verOrigin[sys][src];
        Version_Touch(sys, i);
        verFolderKey[sys][i][0] = '\0';
        verFolderTitle[sys][i][0] = '\0';
        verRawN[sys]++;
    }
}

static int Version_GroupByTitle(int sys, const char *title)
{
    if (!title || !title[0] || sys < 0 || sys >= SYSTEM_COUNT) return -1;
    for (int i = 0; i < verGrpN[sys]; i++) {
        if (strcmp(verGrp[sys][i].title, title) == 0) return i;
        if (strcmp(verGrp[sys][i].key, title) == 0) return i;
    }
    return -1;
}

static bool Version_TextHas(int sys, const char *text, const char *groupTitle)
{
    int gi, srcN;
    if (Fav_Has(text, groupTitle)) return true;
    gi = Version_GroupByTitle(sys, groupTitle);
    if (gi < 0 || !verSrc[sys]) return false;
    srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
    for (int m = 0; m < verGrp[sys][gi].n; m++) {
        int r = verGrp[sys][gi].raw[m];
        const char *t;
        if (r < 0 || r >= srcN) continue;
        t = verSrc[sys][r].title;
        if (t && Fav_Has(text, t)) return true;
        if (r >= 0 && r < MAX_GAMES && verFolderTitle[sys][r][0]
            && Fav_Has(text, verFolderTitle[sys][r])) return true;
    }
    return false;
}

/* After un-favoriting / un-hiding the group, also drop leftover member titles. */
static int Version_ClearAliases(int sys, const char *groupTitle, const char *text,
                                char *out, size_t n)
{
    int gi, srcN;
    static char tmp[MAX_GAMES * 256], cur[MAX_GAMES * 256];
    if (!out || n == 0) return -1;
    if (!text) text = "";
    if (strlen(text) >= sizeof(cur)) return -1;
    memcpy(cur, text, strlen(text) + 1);
    gi = Version_GroupByTitle(sys, groupTitle);
    if (gi < 0) {
        snprintf(out, n, "%s", cur);
        return 0;
    }
    srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
    for (int m = 0; m < verGrp[sys][gi].n; m++) {
        int r = verGrp[sys][gi].raw[m];
        const char *t;
        if (r < 0 || r >= srcN || !verSrc[sys]) continue;
        t = verSrc[sys][r].title;
        if (!t || strcmp(t, groupTitle) == 0) continue;
        if (Fav_Write(cur, t, false, tmp, sizeof(tmp)) != 0) return -1;
        memcpy(cur, tmp, strlen(tmp) + 1);
    }
    if (strlen(cur) >= n) return -1;
    memcpy(out, cur, strlen(cur) + 1);
    return 0;
}

/* Rewrite an order file so member titles become the group title. */
static void Version_RewriteOrder(int sys, const char *text, char *out, size_t n)
{
    const char *p;
    size_t used = 0;
    if (!out || n == 0) return;
    out[0] = '\0';
    if (!text || sys < 0 || sys >= SYSTEM_COUNT) return;
    for (p = text; p && *p; ) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        while (len && p[len - 1] == '\r') len--;
        if (len) {
            char line[VERSION_NAME];
            const char *write = line;
            int matched = 0;
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, p, len);
            line[len] = '\0';
            for (int gi = 0; gi < verGrpN[sys] && !matched; gi++) {
                int srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
                if (strcmp(verGrp[sys][gi].title, line) == 0) { write = verGrp[sys][gi].title; matched = 1; break; }
                for (int m = 0; m < verGrp[sys][gi].n; m++) {
                    int r = verGrp[sys][gi].raw[m];
                    const char *t;
                    if (r < 0 || r >= srcN || !verSrc[sys]) continue;
                    t = verSrc[sys][r].title;
                    if (t && strcmp(t, line) == 0) { write = verGrp[sys][gi].title; matched = 1; break; }
                }
            }
            {
                int w = snprintf(out + used, n - used, "%s\n", write);
                if (w < 0 || (size_t)w >= n - used) { out[0] = '\0'; return; }
                used += (size_t)w;
            }
        }
        p = eol ? eol + 1 : NULL;
    }
}

static void Version_StatsAbsorb(int sys, const char *text, const char *const *titles,
                                SortKeys *keys, int count)
{
    if (!text || !keys || !titles) return;
    for (int i = 0; i < count; i++) {
        int gi, srcN;
        if (keys[i].lastPlayed || keys[i].playSecs) continue;
        gi = Version_GroupByTitle(sys, titles[i]);
        if (gi < 0 || !verSrc[sys]) continue;
        srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
        for (int m = 0; m < verGrp[sys][gi].n; m++) {
            int r = verGrp[sys][gi].raw[m];
            const char *t;
            const char *one[1];
            SortKeys tmp[1] = { 0 };
            if (r < 0 || r >= srcN) continue;
            t = verSrc[sys][r].title;
            if (t) {
                one[0] = t;
                Sort_StatsParse(text, one, tmp, 1);
                if (tmp[0].lastPlayed || tmp[0].playSecs) {
                    keys[i] = tmp[0];
                    break;
                }
            }
            if (r >= 0 && r < MAX_GAMES && verFolderTitle[sys][r][0]) {
                one[0] = verFolderTitle[sys][r];
                memset(tmp, 0, sizeof(tmp));
                Sort_StatsParse(text, one, tmp, 1);
                if (tmp[0].lastPlayed || tmp[0].playSecs) {
                    keys[i] = tmp[0];
                    break;
                }
            }
        }
    }
}


static void Version_DatesAbsorb(int sys, const char *text, const char *const *titles,
                                SortKeys *keys, int count)
{
    if (!text || !keys || !titles) return;
    for (int i = 0; i < count; i++) {
        int gi, srcN;
        if (keys[i].release) continue;
        gi = Version_GroupByTitle(sys, titles[i]);
        if (gi < 0 || !verSrc[sys]) continue;
        srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
        for (int m = 0; m < verGrp[sys][gi].n; m++) {
            int r = verGrp[sys][gi].raw[m];
            const char *one[1];
            SortKeys tmp[1] = { 0 };
            const char *t;
            if (r < 0 || r >= srcN) continue;
            t = verSrc[sys][r].title;
            if (t) {
                one[0] = t;
                Sort_DatesParse(text, one, tmp, 1);
                if (tmp[0].release) { keys[i].release = tmp[0].release; break; }
            }
            if (r >= 0 && r < MAX_GAMES && verFolderTitle[sys][r][0]) {
                memset(tmp, 0, sizeof(tmp));
                one[0] = verFolderTitle[sys][r];
                Sort_DatesParse(text, one, tmp, 1);
                if (tmp[0].release) { keys[i].release = tmp[0].release; break; }
            }
        }
    }
}

static void Version_SetSelText(int sys, const char *text);

static void Version_LoadSel(int sys)
{
    char path[2112];
    Version_SelPath(sys, path, sizeof(path));
    free(verSelText[sys]);
    verSelText[sys] = NULL;
    if (FileExists(path)) {
        char *text = LoadFileText(path);
        if (text) { Version_SetSelText(sys, text); UnloadFileText(text); }
    }
}

static void Version_SetSelText(int sys, const char *text)
{
    free(verSelText[sys]);
    verSelText[sys] = NULL;
    if (text && text[0]) {
        /* LoadFileText-owned pointers are freed with UnloadFileText; keep a malloc copy. */
        size_t n = strlen(text) + 1;
        verSelText[sys] = (char *)malloc(n);
        if (verSelText[sys]) memcpy(verSelText[sys], text, n);
    }
}

static void Version_SaveGroup(int sys, const VerGroup *g)
{
    char path[2112], dir[2048];
    static char buf[MAX_GAMES * 200];
    VersionInfo v;
    const char *label;
    if (!g || g->sel < 0 || g->sel >= g->n || !verSrc[sys]) return;
    Version_ParseGame(sys, &verSrc[sys][g->raw[g->sel]], &v);
    label = v.label[0] ? v.label : "Original";
    if (Version_IsPort(sys, g->raw[g->sel])) label = VERSION_PORT_LABEL;   /* Play as: PC port */
    if (Version_SelSet(verSelText[sys], g->title, label, buf, sizeof(buf)) != 0) {
        fprintf(stderr, "NSO: versions list too long, not saved\n");
        return;
    }
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    MakeDirectory(dir);
    Version_SelPath(sys, path, sizeof(path));
    if (!SaveFileText(path, buf)) fprintf(stderr, "NSO: cannot save %s\n", path);
    Version_SetSelText(sys, buf);
}

/* Safer fill using group index. */
static void Version_FillLive(int sys, int liveIdx, int gi)
{
    const GameEntry *src;
    VerGroup *g;
    if (gi < 0 || gi >= verGrpN[sys] || !verSrc[sys]) return;
    g = &verGrp[sys][gi];
    if (g->sel < 0 || g->sel >= g->n) g->sel = 0;
    src = &verSrc[sys][g->raw[g->sel]];
    verLive[sys][liveIdx] = *src;
    verLive[sys][liveIdx].title = g->title;
    if (!verLive[sys][liveIdx].boxartPath || !verLive[sys][liveIdx].boxartPath[0]) {
        int srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
        for (int m = 0; m < g->n; m++) {
            int r = g->raw[m];
            const char *bp;
            if (r < 0 || r >= srcN) continue;
            bp = verSrc[sys][r].boxartPath;
            if (bp && bp[0]) {
                verLive[sys][liveIdx].boxartPath = bp;
                break;
            }
        }
    }
}

static void Version_PickTitle(int sys, VerGroup *g)
{
    VersionInfo v;
    const GameEntry *cat;
    const char *lookup = NULL;
    int srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
    if (!g || !verSrc[sys]) return;
    for (int m = 0; m < g->n; m++) {
        int r = g->raw[m];
        if (r < 0 || r >= srcN) continue;
        if (r >= 0 && r < MAX_GAMES && verFolderTitle[sys][r][0]) {
            snprintf(g->title, sizeof(g->title), "%s", verFolderTitle[sys][r]);
            lookup = verFolderTitle[sys][r];
            break;
        }
    }
    if (!lookup) {
        for (int m = 0; m < g->n; m++) {
            int r = g->raw[m];
            const char *t;
            if (r < 0 || r >= srcN) continue;
            t = verSrc[sys][r].title;
            Version_ParseGame(sys, &verSrc[sys][r], &v);
            if (t && v.base[0] && strcmp(t, v.base) == 0) {
                snprintf(g->title, sizeof(g->title), "%s", t);
                lookup = t;
                break;
            }
        }
    }
    if (!lookup) {
        Version_ParseGame(sys, &verSrc[sys][g->raw[g->sel < g->n ? g->sel : 0]], &v);
        snprintf(g->title, sizeof(g->title), "%s", v.base[0] ? v.base : (verSrc[sys][g->raw[0]].title ? verSrc[sys][g->raw[0]].title : ""));
        lookup = g->title;
    }
    cat = Version_CanonicalCatalog(sys, lookup && lookup[0] ? lookup : g->title);
    if (cat && cat->title && cat->title[0])
        snprintf(g->title, sizeof(g->title), "%s", cat->title);
}

static const char *Version_SelLookup(int sys, const VerGroup *g)
{
    const char *p;
    if (!g) return NULL;
    p = Version_SelGet(verSelText[sys], g->title, g->key);
    if (p) return p;
    if (g->key[0] && strncmp(g->key, "folder:", 7) == 0)
        p = Version_SelGet(verSelText[sys], g->key + 7, NULL);
    if (p) return p;
    for (int m = 0; m < g->n; m++) {
        int r = g->raw[m];
        if (r < 0 || r >= MAX_GAMES) continue;
        if (verFolderTitle[sys][r][0]) {
            p = Version_SelGet(verSelText[sys], verFolderTitle[sys][r], NULL);
            if (p) return p;
        }
    }
    return NULL;
}

static int Version_SavedMember(int sys, const VerGroup *g, const char *saved,
                               const VersionInfo *info, const bool *play)
{
    if (!g || !saved || !saved[0] || !verSrc[sys]) return -1;
    if (strcmp(saved, VERSION_PORT_LABEL) == 0) {   /* the PC port, while it can play */
        for (int m = 0; m < g->n; m++)
            if (Version_IsPort(sys, g->raw[m]) && (!play || play[m])) return m;
        return -1;
    }
    for (int m = 0; m < g->n; m++) {
        if (play && !play[m]) continue;
        if (info && strcmp(info[m].label, saved) == 0) return m;
    }
    return -1;
}

static void Version_SelectDefault(int sys, VerGroup *g)
{
    VersionInfo info[VERSION_MAX_MEMBERS];
    bool play[VERSION_MAX_MEMBERS];
    char saved[VERSION_NAME] = "";
    const char *p;
    int hit, srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
    if (!g || g->n <= 0) return;
    for (int m = 0; m < g->n; m++) {
        int r = g->raw[m];
        memset(&info[m], 0, sizeof(info[m]));
        play[m] = false;
        if (r < 0 || r >= srcN || !verSrc[sys]) continue;
        Version_ParseGame(sys, &verSrc[sys][r], &info[m]);
        play[m] = GameIsLaunchable(&verSrc[sys][r]);
    }
    p = Version_SelLookup(sys, g);
    Version_SelLabelCopy(p, saved, sizeof(saved));
    hit = Version_SavedMember(sys, g, saved[0] ? saved : NULL, info, play);
    if (hit >= 0) g->sel = hit;
    else g->sel = Version_Prefer(info, play, g->n, NULL);
    if (g->sel < 0 || g->sel >= g->n) g->sel = 0;
}

static int Version_FindKey(int sys, const char *key, int nGrp, const VerGroup *grp)
{
    if (!key || !key[0]) return -1;
    for (int i = 0; i < nGrp; i++)
        if (strcmp(grp[i].key, key) == 0) return i;
    (void)sys;
    return -1;
}

/* Another folder group with the same normalized title, when a PC port
 * also uses that title: both ROM folders share one tile with the port. */
static int Version_FolderMergeInto(int sys, int i, int nBuilt, const VerGroup *built)
{
    const char *nk = Version_RawNorm(sys, i);
    int srcN = (verSrc[sys] && verSrcN[sys]) ? *verSrcN[sys] : 0;
    int hasPort = 0;
    if (!nk[0] || !built) return -1;
    for (int p = 0; p < srcN && !hasPort; p++)
        hasPort = Version_IsPort(sys, p) && strcmp(Version_RawNorm(sys, p), nk) == 0;
    if (!hasPort) return -1;
    for (int g = 0; g < nBuilt; g++) {
        if (strncmp(built[g].key, "folder:", 7) != 0) continue;
        for (int m = 0; m < built[g].n; m++)
            if (built[g].raw[m] == i || strcmp(Version_RawNorm(sys, built[g].raw[m]), nk) == 0) return g;
    }
    return -1;
}

/* The title a built group answers to besides its members: its folder's, or its port's name. */
static char verBuiltNorm[MAX_GAMES][VERSION_NAME];

static void Version_GroupNorm(const char *key, char *dst, size_t n)
{
    char pretty[VERSION_NAME];
    dst[0] = '\0';
    if (strncmp(key, "folder:", 7) == 0) {
        Version_PrettifyFolder(key + 7, pretty, sizeof(pretty));
        Version_NormName(pretty, dst, n);
    } else if (strncmp(key, "name:", 5) == 0) {
        snprintf(dst, n, "%s", key + 5);
    }
}

/* The first built group with a member or a name of the normalized title nk, or -1. */
static int Version_NormGroup(int sys, const char *nk, int nBuilt, const VerGroup *built)
{
    for (int g = 0; g < nBuilt; g++) {
        for (int m = 0; m < built[g].n; m++)
            if (strcmp(Version_RawNorm(sys, built[g].raw[m]), nk) == 0) return g;
        if (strcmp(verBuiltNorm[g], nk) == 0) return g;
    }
    return -1;
}

static void Version_AddMember(VerGroup *g, int i)
{
    if (g->n < VERSION_MAX_MEMBERS) g->raw[g->n++] = i;
}

/* Puts raw row i in a built group. Folder groups share a key (versions = files in that folder);
 * a port joins a folder or another port by normalized title; a loose file joins a port only, and
 * otherwise stays a single-version game. */
static void Version_PlaceRow(int sys, int i, int *nBuilt, VerGroup *built)
{
    char key[VERSION_NAME];
    const char *nk = "";
    int gi = -1;
    if (verFolderKey[sys][i][0]) {
        snprintf(key, sizeof(key), "%s", verFolderKey[sys][i]);
        gi = Version_FolderMergeInto(sys, i, *nBuilt, built);
        if (gi >= 0) { Version_AddMember(&built[gi], i); return; }
    } else {
        nk = Version_RawNorm(sys, i);
        if (nk[0]) gi = Version_NormGroup(sys, nk, *nBuilt, built);
        if (gi >= 0 && (Version_IsPort(sys, i)
                        || (strncmp(built[gi].key, "folder:", 7) != 0 && Version_GroupHasPort(sys, &built[gi])))) {
            Version_AddMember(&built[gi], i);
            return;
        }
        if (Version_IsPort(sys, i) && nk[0]) snprintf(key, sizeof(key), "name:%.154s", nk);
        else snprintf(key, sizeof(key), "loose:%d", i);
    }
    gi = Version_FindKey(sys, key, *nBuilt, built);
    if (gi < 0) {
        if (*nBuilt >= MAX_GAMES) return;
        gi = (*nBuilt)++;
        snprintf(built[gi].key, sizeof(built[gi].key), "%s", key);
        Version_GroupNorm(built[gi].key, verBuiltNorm[gi], sizeof(verBuiltNorm[gi]));
    }
    Version_AddMember(&built[gi], i);
}

static void Version_Rebuild(int sys)
{
    int srcN = (verSrc[sys] && verSrcN[sys]) ? *verSrcN[sys] : 0;
    static VerGroup built[MAX_GAMES];
    int nBuilt = 0;
    static int oldSel[MAX_GAMES];
    static char oldKey[MAX_GAMES][VERSION_NAME];
    int oldN = verGrpN[sys];
    static char liveOrder[MAX_GAMES][VERSION_NAME];
    int liveN = verCount[sys];

    if (sys < 0 || sys >= SYSTEM_COUNT) return;
    if (srcN > MAX_GAMES) srcN = MAX_GAMES;
    for (int i = 0; i < oldN && i < MAX_GAMES; i++) {
        oldSel[i] = verGrp[sys][i].sel;
        snprintf(oldKey[i], sizeof(oldKey[i]), "%s", verGrp[sys][i].key);
    }
    for (int i = 0; i < liveN && i < MAX_GAMES; i++) {
        const char *t = verLive[sys][i].title;
        snprintf(liveOrder[i], sizeof(liveOrder[i]), "%s", t ? t : "");
    }

    memset(built, 0, sizeof(built));
    for (int pass = 0; pass < 2; pass++)   /* folder rows first, then the rest */
        for (int i = 0; i < srcN; i++)
            if ((verFolderKey[sys][i][0] != '\0') == (pass == 0)) Version_PlaceRow(sys, i, &nBuilt, built);

    Version_CatNormBegin(sys);
    for (int i = 0; i < nBuilt; i++) {
        int prev = -1;
        Version_PickTitle(sys, &built[i]);
        for (int k = 0; k < oldN; k++)
            if (strcmp(oldKey[k], built[i].key) == 0) { prev = k; break; }
        if (prev >= 0 && oldSel[prev] >= 0 && oldSel[prev] < built[i].n)
            built[i].sel = oldSel[prev];
        else
            Version_SelectDefault(sys, &built[i]);
        /* If we restored a stale index past a shrink, clamp via default already. */
        if (built[i].sel < 0 || built[i].sel >= built[i].n) Version_SelectDefault(sys, &built[i]);
    }
    Version_CatNormEnd();

    /* Live order: keep existing groups in place, append new ones. */
    {
        int used[MAX_GAMES] = { 0 };
        int out = 0;
        if (verReady[sys] && liveN > 0) {
            for (int i = 0; i < liveN && out < nBuilt; i++) {
                int gi = -1;
                for (int k = 0; k < nBuilt; k++) {
                    if (used[k]) continue;
                    if (strcmp(built[k].title, liveOrder[i]) == 0
                        || strcmp(built[k].key, liveOrder[i]) == 0) { gi = k; break; }
                }
                if (gi < 0) continue;
                verGrp[sys][out] = built[gi];
                used[gi] = 1;
                verGrpN[sys] = out + 1;
                Version_FillLive(sys, out, out);
                out++;
            }
        }
        for (int k = 0; k < nBuilt; k++) {
            if (used[k]) continue;
            if (out >= MAX_GAMES) break;
            verGrp[sys][out] = built[k];
            verGrpN[sys] = out + 1;
            Version_FillLive(sys, out, out);
            out++;
        }
        verGrpN[sys] = out;
        verCount[sys] = out;
    }
    if (verReady[sys] && sys == currentSystem)
        Covers_SyncToGames(verLive[sys], verCount[sys],
                           hideReady[sys] ? hideShown[sys] : verCount[sys]);
}

static void Version_Install(int sys)
{
    if (sys < 0 || sys >= SYSTEM_COUNT) return;
    if (!verReady[sys]) {
        verOrigin[sys] = systems[sys].games;
        verOriginN[sys] = systems[sys].gameCount;
        verImported[sys] = 0;
        verRawN[sys] = 0;
        Version_ImportOrigin(sys);
        verSrc[sys] = verRaw[sys];
        verSrcN[sys] = &verRawN[sys];
        Version_LoadSel(sys);
    }
    Version_Rebuild(sys);
    systems[sys].games = verLive[sys];
    systems[sys].gameCount = &verCount[sys];
    verReady[sys] = true;
}

static void Version_Refresh(int sys)
{
    if (sys < 0 || sys >= SYSTEM_COUNT || !verReady[sys]) return;
    Version_ImportOrigin(sys);
    Version_Rebuild(sys);
}

static int Version_CountAt(int sys, const char *title)
{
    int gi = Version_GroupByTitle(sys, title);
    return gi < 0 ? 1 : verGrp[sys][gi].n;
}

static void Version_LabelAt(int sys, const char *title, char *dst, size_t n, int *index, int *total)
{
    int gi = Version_GroupByTitle(sys, title);
    VersionInfo v;
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (index) *index = 0;
    if (total) *total = 1;
    if (gi < 0 || !verSrc[sys]) return;
    if (index) *index = verGrp[sys][gi].sel;
    if (total) *total = verGrp[sys][gi].n;
    if (verGrp[sys][gi].sel < 0 || verGrp[sys][gi].sel >= verGrp[sys][gi].n) return;
    Version_ParseGame(sys, &verSrc[sys][verGrp[sys][gi].raw[verGrp[sys][gi].sel]], &v);
    Version_FormatDisplay(verGrp[sys][gi].title, &v, dst, n);
}

static void Cover_Replace(int gameIdx);

static bool Version_Cycle(int sys, int gameIdx, int delta)
{
    const char *title;
    int gi, srcN;
    VerGroup *g;
    int next;
    if (sys < 0 || gameIdx < 0 || gameIdx >= verCount[sys]) return false;
    title = verLive[sys][gameIdx].title;
    /* After SortPanel_Apply, systems[sys].games is verLive (possibly reordered). */
    title = systems[sys].games[gameIdx].title;
    gi = Version_GroupByTitle(sys, title);
    if (gi < 0 || verGrp[sys][gi].n < 2) return false;
    g = &verGrp[sys][gi];
    next = g->sel + delta;
    while (next < 0) next += g->n;
    next %= g->n;
    if (next == g->sel) return false;
    g->sel = next;
    srcN = verSrcN[sys] ? *verSrcN[sys] : 0;
    if (g->raw[g->sel] < 0 || g->raw[g->sel] >= srcN) return false;
    systems[sys].games[gameIdx] = verSrc[sys][g->raw[g->sel]];
    systems[sys].games[gameIdx].title = g->title;
    Version_SaveGroup(sys, g);
    Cover_Replace(gameIdx);
    return true;
}

#endif /* NSO_VERSION_UI_H */
