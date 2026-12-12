/* wikilive.h - Wiki-only catalog rows (SNES, GameCube, Mega Drive): titles whose covers were
 * scraped into assets/images/systems/<id>/ but are not in the static game arrays. Part of main.c's
 * single translation unit: main.c includes it at this point of the file, after everything it uses. */
#ifndef NSO_WIKILIVE_H
#define NSO_WIKILIVE_H

/* Writable catalog plus display-only rows for wiki titles whose covers have
 * been scraped into assets/images/systems/<id>/. The static *_games[] arrays
 * cannot grow, and those titles are not in them. Used by SNES and GameCube. */
typedef struct {
    const char *id;
    const char *titlesRel;
    GameEntry *srcGames;
    const int *srcCount;
    GameEntry liveGames[MAX_GAMES];
    char liveTitle[MAX_GAMES][SYSLIST_NAME];
    char livePath[MAX_GAMES][256];
    int liveCount;
    int catalogCount;
    int liveSys; /* index in systems[], or -1 if not installed */
} WikiLive;

static WikiLive wikiSnes;
static WikiLive wikiGc;
static WikiLive wikiMd;

static void WikiLive_Setup(WikiLive *w, const char *id, const char *titlesRel,
                           GameEntry *src, const int *srcCount)
{
    if (!w) return;
    w->id = id;
    w->titlesRel = titlesRel;
    w->srcGames = src;
    w->srcCount = srcCount;
    w->liveSys = -1;
    w->liveCount = 0;
    w->catalogCount = 0;
}

static WikiLive *WikiLive_ById(const char *id)
{
    if (id && strcmp(id, "snes") == 0) return &wikiSnes;
    if (id && strcmp(id, "gamecube") == 0) return &wikiGc;
    if (id && strcmp(id, "megadrive") == 0) return &wikiMd;
    return NULL;
}

static int WikiLive_SysIndex(const WikiLive *w)
{
    if (!w || !w->id) return -1;
    for (int i = 0; i < SYSTEM_COUNT; i++)
        if (strcmp(systems[i].platform->id, w->id) == 0) return i;
    return -1;
}

static void WikiLive_Install(WikiLive *w)
{
    int s, n;
    if (!w || !w->srcGames || !w->srcCount) return;
    s = WikiLive_SysIndex(w);
    if (s < 0 || w->liveSys >= 0) return;
    n = *w->srcCount;
    if (n > MAX_GAMES) n = MAX_GAMES;
    memcpy(w->liveGames, w->srcGames, sizeof(GameEntry) * (size_t)n);
    w->liveCount = n;
    w->catalogCount = n;
    w->liveSys = s;
    systems[s].games = w->liveGames;
    systems[s].gameCount = &w->liveCount;
}

static int WikiLive_FindTitle(const WikiLive *w, const char *title)
{
    if (!w || !title || !title[0]) return -1;
    for (int i = 0; i < w->liveCount; i++)
        if (w->liveGames[i].title && strcmp(w->liveGames[i].title, title) == 0)
            return i;
    return -1;
}

static int WikiLive_CatalogOf(const WikiLive *w, const char *title, const char *alias)
{
    const GameEntry *games;
    int n;
    char nt[256], na[256], ng[256];
    if (!w) return -1;
    games = w->liveSys >= 0 ? w->liveGames : w->srcGames;
    n = w->catalogCount > 0 ? w->catalogCount : (w->srcCount ? *w->srcCount : 0);
    if (!games) return -1;
    Gs_Norm(title ? title : "", nt, sizeof(nt));
    if (alias && alias[0]) Gs_Norm(alias, na, sizeof(na));
    else na[0] = '\0';
    for (int i = 0; i < n; i++) {
        if (!games[i].title) continue;
        if (title && strcmp(games[i].title, title) == 0) return i;
        if (alias && alias[0] && strcmp(games[i].title, alias) == 0) return i;
        Gs_Norm(games[i].title, ng, sizeof(ng));
        if (nt[0] && strcmp(ng, nt) == 0) return i;
        if (na[0] && strcmp(ng, na) == 0) return i;
    }
    return -1;
}

static void WikiLive_CoverDest(WikiLive *w, const SysListGame *g, char *dst, size_t n)
{
    int cat;
    GameEntry *games;
    char slug[SYSLIST_NAME];
    if (!dst || n == 0) return;
    dst[0] = '\0';
    if (!w) return;
    cat = WikiLive_CatalogOf(w, g ? g->title : NULL, g && g->alias[0] ? g->alias : NULL);
    games = w->liveSys >= 0 ? w->liveGames : w->srcGames;
    if (cat >= 0 && games) {
        const char *rel = games[cat].boxartPath;
        if (rel && rel[0]) { snprintf(dst, n, "%s", rel); return; }
    }
    SysList_Slug(g && g->title[0] ? g->title : "untitled", slug, sizeof(slug));
    if (!slug[0]) snprintf(slug, sizeof(slug), "untitled");
    snprintf(dst, n, "assets/images/systems/%s/%s.png", w->id ? w->id : "snes", slug);
}


/* Display-only mosaic row: cover exists, no ROM / pipeline. */
static int Wiki_AddCover(const char *sysId, const char *title, const char *alias,
                         const char *rel)
{
    WikiLive *w = WikiLive_ById(sysId);
    char full[2304];
    int i;
    if (!w) return -1;
    if (w->liveSys < 0) WikiLive_Install(w);
    if (w->liveSys < 0 || !title || !title[0] || !rel || !rel[0]) return -1;
    i = WikiLive_FindTitle(w, title);
    if (i >= 0) return i;
    /* Same game already in the catalog under a close spelling, or under the
     * other region's name (wiki "Aero Fighters", catalog "Sonic Wings"). */
    i = WikiLive_CatalogOf(w, title, alias);
    if (i >= 0) return i;
    if (w->liveCount >= MAX_GAMES) return -1;
    if (strlen(rel) >= sizeof(w->livePath[0])) return -1;
    snprintf(full, sizeof(full), "%s/%s", GetBaseDirectory(), rel);
    if (!FileExists(full) || GetFileLength(full) <= 0) return -1;
    i = w->liveCount;
    snprintf(w->liveTitle[i], sizeof(w->liveTitle[0]), "%s", title);
    snprintf(w->livePath[i], sizeof(w->livePath[0]), "%s", rel);
    memset(&w->liveGames[i], 0, sizeof(w->liveGames[i]));
    w->liveGames[i].title = w->liveTitle[i];
    w->liveGames[i].boxartPath = w->livePath[i];
    w->liveGames[i].orient = SLOT_ORIENT_INHERIT;
    w->liveCount++;
    if (w->liveSys >= 0) Version_Refresh(w->liveSys);
    return i;
}

static void WikiLive_LoadScrapedCovers(WikiLive *w)
{
    char path[2112];
    char *text;
    SysListGame *list;
    int n, i;
    if (!w || !w->titlesRel) return;
    WikiLive_Install(w);
    if (w->liveSys < 0) return;
    snprintf(path, sizeof(path), "%s", GetDataPath(w->titlesRel));
    text = FileExists(path) ? LoadFileText(path) : NULL;
    if (!text) return;
    list = calloc((size_t)SYSLIST_MAX, sizeof(*list));
    if (!list) { UnloadFileText(text); return; }
    n = SysList_Parse(text, list, SYSLIST_MAX);
    UnloadFileText(text);
    if (n < 0) n = 0;
    for (i = 0; i < n && w->liveCount < MAX_GAMES; i++) {
        char dest[256];
        WikiLive_CoverDest(w, &list[i], dest, sizeof(dest));
        Wiki_AddCover(w->id, list[i].title,
                      list[i].alias[0] ? list[i].alias : NULL, dest);
    }
    free(list);
}

#endif
