/* scrape_ui.h - Box-art scraper flow (curl jobs, database and dates, ROM lists, candidate choice)
 * and the new-cover reveal. Part of main.c's single translation unit: main.c includes it at this
 * point of the file, after everything it uses. */
#ifndef NSO_SCRAPE_UI_H
#define NSO_SCRAPE_UI_H


static void ScrapeMenu_ClearNames(void)
{
    Scrape_FreeNames(scrape.names, scrape.nameCount);
    scrape.names = NULL;
    scrape.nameCount = 0;
}

static void ScrapeMenu_Idle(int status)
{
    Boxart_MissReset();
    if (scrape.part[0] != '\0') FileRemove(scrape.part);
    if (scrape.part2[0] != '\0') FileRemove(scrape.part2);
    scrape.part2[0] = '\0';
    ScrapeMenu_ClearNames();
    scrape.proc = NsoProcNone();
    scrape.phase = SCRAPE_IDLE;
    scrape.busy = false;
    scrape.cancel = false;
    scrape.part[0] = '\0';
    scrape.aliasHops = 0;
    if (status >= 0) Msg_Set(&scrape.msg, status, 0, NULL);
}

static int ScrapeMenu_SpawnCurl(const char *url, const char *outPath)
{
    char *argv[13];
    snprintf(scrape.part, sizeof(scrape.part), "%s", outPath);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "120";   /* NES index alone is ~16 MB */
    argv[4] = "--retry";   /* transient 5xx / timeouts: two spaced retries, no hammering */
    argv[5] = "2";
    argv[6] = "--retry-delay";
    argv[7] = "3";
    argv[8] = "--create-dirs";   /* fresh clone: assets/images/systems/<id>/ is absent */
    argv[9] = "-o";
    argv[10] = scrape.part;
    argv[11] = (char *)url;
    argv[12] = NULL;
    scrape.proc = NsoSpawnArgv(NULL, argv);
    return NsoProcOk(scrape.proc);
}

/* A download only replaces a cover once it fully decodes. */
static int ScrapeMenu_Decodes(const char *path)
{
    Image img = LoadBoxartImage(path);
    if (!img.data) return 0;
    UnloadImage(img);
    return 1;
}

static void ScrapeMenu_Finish(void)
{
    Boxart_MissReset();
    if (scrape.misses > 0) {
        Msg_Set(&scrape.msg, S_SCRAPE_DONE_MISSED, scrape.misses, NULL);
    } else {
        Msg_Set(&scrape.msg, S_SCRAPE_DONE, 0, NULL);
    }
    ScrapeMenu_ClearNames();
    scrape.proc = NsoProcNone();
    scrape.phase = SCRAPE_IDLE;
    scrape.busy = false;
    scrape.autoPick = false;
    scrape.part[0] = '\0';
}


/* Absolute path of a game's ROM file on disk; 0 when there is none. */
static int ScrapeMenu_RomPath(const GameEntry *g, char *dst, size_t n)
{
    if (!g || !g->rom || !g->rom[0]) return 0;
    snprintf(dst, n, "%s/%s", GetBaseDirectory(), g->rom);
    if (FileExists(dst) && !DirectoryExists(dst)) return 1;
    if (strncmp(g->rom, "repos/roms/", 11) == 0) {
        snprintf(dst, n, "%s/%s/%s", GetBaseDirectory(), Gs_RomRoot(), g->rom + 11);
        if (FileExists(dst) && !DirectoryExists(dst)) return 1;
    }
    return 0;
}

/* No-Intro / Redump name of the shown system's game gi, from its ROM content
 * (hashed once per scrape). NULL when unknown. */
static const char *ScrapeMenu_IdName(int gi)
{
    if (gi < 0 || gi >= MAX_GAMES || gi >= ActiveGameTotal() || scrape.db.n <= 0
        || strcmp(scrape.dbId, ActiveSystem()->platform->id) != 0)
        return NULL;
    if (scrape.idState[gi] == 0) {
        char rom[2400];
        const char *id = NULL;
        if (ScrapeMenu_RomPath(&ActiveGames()[gi], rom, sizeof(rom)))
            id = RomId_Identify(&scrape.db, scrape.dbId, rom);
        scrape.idState[gi] = id ? 2 : 1;
        if (id) snprintf(scrape.idName[gi], sizeof(scrape.idName[gi]), "%s", id);
    }
    return scrape.idState[gi] == 2 ? scrape.idName[gi] : NULL;
}

static void ScrapeMenu_DbPath(char *dst, size_t n)
{
    snprintf(dst, n, "%s/romid-%s.txt", GetDataPath("assets/cache"), scrape.id);
}

/* The DAT is fetched once per system and kept as a compact key list in
 * assets/cache. True = a download is running (SCRAPE_ROMDB). */
static bool ScrapeMenu_StartDb(void)
{
    char path[2304], url[1024];
    if (scrape.db.n > 0 && strcmp(scrape.dbId, scrape.id) == 0) return false;
    RomId_Free(&scrape.db);
    scrape.dbId[0] = '\0';
    ScrapeMenu_DbPath(path, sizeof(path));
    if (RomId_LoadCache(path, &scrape.db) == 0) {
        snprintf(scrape.dbId, sizeof(scrape.dbId), "%s", scrape.id);
        return false;
    }
    if (RomId_DatUrl(url, sizeof(url), scrape.id) != 0) return false;
    MakeDirectory(GetDataPath("assets"));
    MakeDirectory(GetDataPath("assets/cache"));
    snprintf(path + strlen(path), sizeof(path) - strlen(path), ".part");
    if (!ScrapeMenu_SpawnCurl(url, path)) {
        scrape.part[0] = '\0';
        return false;
    }
    scrape.phase = SCRAPE_ROMDB;
    Msg_Set(&scrape.msg, S_SCRAPE_STEP_INDEX, 0, NULL);
    return true;
}

static void ScrapeMenu_DbDone(int code)
{
    char *text = code == 0 ? LoadFileText(scrape.part) : NULL;
    if (text) {
        RomIdDb db;
        char path[2304];
        if (RomId_ParseDat(text, scrape.id, &db) == 0 && db.n > 0) {
            ScrapeMenu_DbPath(path, sizeof(path));
            if (RomId_SaveCache(&db, path) != 0) fprintf(stderr, "NSO: cannot save %s\n", path);
            scrape.db = db;
            snprintf(scrape.dbId, sizeof(scrape.dbId), "%s", scrape.id);
        } else {
            RomId_Free(&db);
        }
        UnloadFileText(text);
    }
    if (scrape.part[0] != '\0') FileRemove(scrape.part);
    scrape.part[0] = '\0';
}

/* Release year + month of the shown system's games that have no date yet,
 * from libretro-database's metadat (one curl, two files). False = nothing to do. */
static bool ScrapeMenu_StartDates(void)
{
    const char *playlist = Scrape_Playlist(scrape.id);
    char urlYear[1024], urlMonth[1024], cache[2048];
    char *argv[16];
    if (!playlist || SortPanel_DatesMissing() == 0) return false;
    if (Scrape_DatUrl(urlYear, sizeof(urlYear), "releaseyear", playlist) != 0
        || Scrape_DatUrl(urlMonth, sizeof(urlMonth), "releasemonth", playlist) != 0) return false;
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(cache);
    snprintf(scrape.part, sizeof(scrape.part), "%s/dates-year.dat.part", cache);
    snprintf(scrape.part2, sizeof(scrape.part2), "%s/dates-month.dat.part", cache);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "60";
    argv[4] = "--retry";
    argv[5] = "2";
    argv[6] = "--retry-delay";
    argv[7] = "3";
    argv[8] = "-o";
    argv[9] = scrape.part;
    argv[10] = urlYear;
    argv[11] = "-o";
    argv[12] = scrape.part2;
    argv[13] = urlMonth;
    argv[14] = NULL;
    scrape.proc = NsoSpawnArgv(NULL, argv);
    if (!NsoProcOk(scrape.proc)) {
        scrape.part[0] = '\0';
        scrape.part2[0] = '\0';
        return false;
    }
    scrape.phase = SCRAPE_DATES;
    Msg_Set(&scrape.msg, S_SCRAPE_STEP_DATES, 0, NULL);
    return true;
}

static void ScrapeMenu_StartIndex(void)
{
    const char *playlist = Scrape_Playlist(scrape.id);
    char cache[2048];
    char indexPath[2200];
    char url[1024];
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(cache);
    snprintf(indexPath, sizeof(indexPath), "%s/index.json.part", cache);
    if (!playlist || Scrape_IndexUrl(url, sizeof(url), playlist) != 0) {
        ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
        return;
    }
    scrape.busy = true;
    scrape.phase = SCRAPE_INDEX;
    Msg_Set(&scrape.msg, S_SCRAPE_STEP_INDEX, 0, NULL);
    if (!ScrapeMenu_SpawnCurl(url, indexPath)) {
        scrape.busy = false;
        scrape.phase = SCRAPE_IDLE;
        Msg_Set(&scrape.msg, S_SCRAPE_NO_CURL, 0, NULL);
    }
}

static int ScrapeMenu_IsNes(void)
{
    const char *id = scrape.id[0] ? scrape.id : ActiveSystem()->platform->id;
    return id && strcmp(id, "nes") == 0;
}

static int ScrapeMenu_NesProbeSize(const char *url, int *w, int *h)
{
    char path[2400], cache[2048];
    char *argv[12];
    unsigned char buf[24];
    FILE *f;
    size_t n;
    int st;
    if (w) *w = 0;
    if (h) *h = 0;
    snprintf(cache, sizeof(cache), "%s", GetDataPath("assets/cache"));
    MakeDirectory(GetDataPath("assets"));
    MakeDirectory(cache);
    snprintf(path, sizeof(path), "%s/nes-art-probe.part", cache);
    argv[0] = "curl";
    argv[1] = "-fsSL";
    argv[2] = "--max-time";
    argv[3] = "8";
    argv[4] = "-r";
    argv[5] = "0-32";
    argv[6] = "-o";
    argv[7] = path;
    argv[8] = (char *)url;
    argv[9] = NULL;
    st = NsoRunArgv(NULL, argv);
    f = fopen(path, "rb");
    n = f ? fread(buf, 1, sizeof(buf), f) : 0;
    if (f) fclose(f);
    FileRemove(path);
    if (st != 0) return 0;
    return Scrape_PngSize(buf, n, w, h);
}

/* Rank NES candidates by closeness to 512x731 portrait. One candidate
 * is used as-is. Probe failures stay last among the list. */
static int ScrapeMenu_NesBestIndex(const char **cands, int cn)
{
    const char *playlist;
    char url[2048];
    int i, best = 0, bestS = 0x7fffffff;
    if (cn <= 1) return 0;
    playlist = Scrape_Playlist(scrape.id[0] ? scrape.id : ActiveSystem()->platform->id);
    if (!playlist) return 0;
    for (i = 0; i < cn; i++) {
        int w = 0, h = 0, s;
        if (!cands[i] || Scrape_ImageUrl(url, sizeof(url), playlist, cands[i]) != 0)
            s = 0x7fffffff;
        else if (!ScrapeMenu_NesProbeSize(url, &w, &h))
            s = 0x7ffffffe;
        else
            s = Scrape_NesArtScore(w, h);
        if (s < bestS) {
            bestS = s;
            best = i;
        }
    }
    return best;
}


/* The title at scrape.game, its cover path (derived from the ROM when the catalog has none) and its catalog
 * names. False to skip it: not selected, or no ROM to name a cover after. */
static bool ScrapeMenu_Item(GameEntry *games, const char **title, const char **rel, const char **alias,
                            const char **catalog)
{
    GameEntry *game;
    if (scrape.listCount > 0) {
        *title = scrape.listTitle[scrape.game];
        *rel = scrape.listDest[scrape.game];
        *alias = scrape.listAlias[scrape.game][0] ? scrape.listAlias[scrape.game] : NULL;
        return true;
    }
    game = &games[scrape.game];
    *title = game->title ? game->title : "";
    *rel = game->boxartPath;
    *catalog = ScrapeMenu_CatalogTitle(game);
    if (scrape.onlyOn && (scrape.game >= MAX_GAMES || !scrape.only[scrape.game])) return false;
    if (!*rel || (*rel)[0] == '\0') {
        /* No cover path yet: a ROM on disk gets the slug path the
         * startup cover guess finds again. */
        char rom[2400];
        if (scrape.game >= MAX_GAMES || !ScrapeMenu_RomPath(game, rom, sizeof(rom))) return false;
        RomId_DestPath(scrape.id, *title, scrape.derived[scrape.game],
                       sizeof(scrape.derived[scrape.game]));
        if (scrape.derived[scrape.game][0])
            Version_SetBoxart(currentSystem, game, scrape.derived[scrape.game]);
        *rel = game->boxartPath;
    }
    return true;
}

/* The Named_Boxarts file for the title: the exact name from Select games when the index has it, else the
 * ROM's DAT name, else the title rules. byId is set when the DAT name picked it. */
static const char *ScrapeMenu_FileFor(const char *title, const char *alias, const char *catalog, int *byId)
{
    const char *file = NULL;
    if (scrape.listCount > 0) {
        file = scrape.listFile[scrape.game][0] ? scrape.listFile[scrape.game] : NULL;
        if (file && scrape.nameCount > 0) {
            int found = 0, ni;
            for (ni = 0; ni < scrape.nameCount; ni++) {
                if (scrape.names[ni] && strcmp(scrape.names[ni], file) == 0) { found = 1; break; }
            }
            if (!found) file = NULL;
        }
    }
    if (!file) {
        /* The ROM's DAT name is the box-art filename; title rules only
         * for ROMs the DAT does not know. */
        const char *idName = scrape.listCount > 0 ? NULL : ScrapeMenu_IdName(scrape.game);
        file = RomId_PickCover(idName, title, catalog, (const char **)scrape.names,
                               scrape.nameCount, byId);
        if (!file && alias)
            file = Scrape_MatchLooseCatalog(alias, catalog, (const char **)scrape.names, scrape.nameCount);
    }
    return file;
}

/* Same-game region/revision box arts: pause for a choice when there are two or more (true, the picker
 * owns the scan now); otherwise settle *file on the one to download. */
static bool ScrapeMenu_Choose(const char *title, const char *alias, const char *catalog, const char *dest,
                              const char **file)
{
    /* NES collects more than the picker cap so dated/hack names
     * earlier in the index cannot hide a 512x731 official art. */
    enum { NES_ART_CAND_MAX = 256 };
    const char *cands[NES_ART_CAND_MAX];
    const char *q = title;
    int nes = ScrapeMenu_IsNes();
    int cap = nes ? NES_ART_CAND_MAX : SCRAPE_CHOICE_MAX;
    int cn = Scrape_CollectMatchesCatalog(q, catalog, (const char **)scrape.names,
                                   scrape.nameCount, cands, cap);
    int best = 0;
    if (cn <= 0 && alias) {
        q = alias;
        cn = Scrape_CollectMatchesCatalog(q, catalog, (const char **)scrape.names,
                                   scrape.nameCount, cands, cap);
    }
    if (nes && cn >= 1)
        best = ScrapeMenu_NesBestIndex(cands, cn);
    if (cn >= 2 && !scrape.autoPick) {
        int ci, shown = 0;
        const char *win = cands[best];
        scrape.choiceCur = 0;
        if (nes && win) {
            scrape.choices[shown++] = win;
            for (ci = 0; ci < cn && shown < SCRAPE_CHOICE_MAX; ci++)
                if (cands[ci] && strcmp(cands[ci], win) != 0)
                    scrape.choices[shown++] = cands[ci];
        } else {
            for (ci = 0; ci < cn && shown < SCRAPE_CHOICE_MAX; ci++) {
                scrape.choices[shown] = cands[ci];
                if (*file && cands[ci] && strcmp(cands[ci], *file) == 0)
                    scrape.choiceCur = shown;
                shown++;
            }
        }
        scrape.choiceN = shown;
        snprintf(scrape.choiceTitle, sizeof(scrape.choiceTitle), "%s", title);
        snprintf(scrape.dest, sizeof(scrape.dest), "%s", dest);
        scrape.active = scrape.game;
        scrape.aliasHops = 0;
        scrape.phase = SCRAPE_CHOOSE;
        return true;
    }
    if (cn >= 1) {
        if (nes) {
            *file = cands[best];
        } else {
            int ci, keep = 0;
            for (ci = 0; ci < cn; ci++)
                if (*file && cands[ci] && strcmp(cands[ci], *file) == 0)
                    keep = 1;
            if (!keep) *file = cands[0];
        }
    }
    return false;
}

static void ScrapeMenu_Advance(void)
{
    int count = scrape.listCount > 0 ? scrape.listCount : ActiveGameTotal();   /* hidden titles get their covers too */
    GameEntry *games = ActiveGames();
    const char *playlist = Scrape_Playlist(scrape.id);

    int work = 0;
    scrape.phase = SCRAPE_SCAN;
    while (scrape.game < count) {
        char dest[2048];
        char part[2064];
        char url[2048];
        const char *file;
        const char *title;
        const char *rel;
        const char *alias = NULL;
        const char *catalog = NULL;
        int present, byId = 0;
        enum { SCRAPE_SCAN_BURST = 8 };

        if (!ScrapeMenu_Item(games, &title, &rel, &alias, &catalog)) {
            scrape.game++;
            continue;
        }
        {
            char prog[160];
            snprintf(prog, sizeof(prog), "%.130s  %d/%d", title, scrape.game + 1, count);
            Msg_Set(&scrape.msg, S_RAW, 0, prog);
        }
        if (!rel || rel[0] == '\0') {
            scrape.game++;
            continue;
        }
        snprintf(dest, sizeof(dest), "%s", GetDataPath(rel));
        present = FileExists(dest) && Scrape_LooksLikeImage(dest);
        if (!scrape.replace && present) {
            scrape.game++;
            if (++work >= SCRAPE_SCAN_BURST) return;
            continue;
        }
        file = ScrapeMenu_FileFor(title, alias, catalog, &byId);
        /* An exact filename from Select games or the ROM's own DAT name is already a pick, so it skips the picker. */
        if (file && !byId && !(scrape.listCount > 0 && scrape.listFile[scrape.game][0])
            && ScrapeMenu_Choose(title, alias, catalog, dest, &file))
            return;
        if (!file || !playlist || Scrape_ImageUrl(url, sizeof(url), playlist, file) != 0) {
            scrape.misses++;
            Msg_Set(&scrape.msg, S_SCRAPE_NO_ART, 0, title);
            scrape.game++;
            if (++work >= SCRAPE_SCAN_BURST) return;
            continue;
        }
        snprintf(part, sizeof(part), "%s.part", dest);
        snprintf(scrape.dest, sizeof(scrape.dest), "%s", dest);
        scrape.active = scrape.game;
        scrape.aliasHops = 0;
        scrape.phase = SCRAPE_FILE;
        if (!ScrapeMenu_SpawnCurl(url, part)) {
            scrape.misses++;
            scrape.game++;
            continue;
        }
        return;
    }

    ScrapeMenu_Finish();
}

/* On-disk folder for the current system (NES, SNES, ...), same names
 * the games menu uses. GameCube has no Gs_RomFolder, so "GameCube". */
static const char *ScrapeMenu_RomFolder(void)
{
    const char *id, *folder;
    if (!ActiveSystem() || !ActiveSystem()->platform) return NULL;
    id = ActiveSystem()->platform->id;
    folder = Gs_RomFolder(id);
    if (!folder && id && strcmp(id, "gamecube") == 0) folder = "GameCube";
    return folder;
}

static void ScrapeMenu_NoRomsText(char *dst, size_t n)
{
    const char *folder = ScrapeMenu_RomFolder();
    snprintf(dst, n, T(S_EMU_NO_ROMS), folder ? folder : "");
}

/* Catalog indices of titles that have a ROM in roms/<System>/.
 * Uses the same listing as the games menu (loose files and one level of
 * per-game folders). Read only: does not touch scrape.only or write files. */
static int ScrapeMenu_ListRoms(int *dst, int max)
{
    enum { SCRAPE_ROM_FILES = 1024 };
    static char baseBuf[SCRAPE_ROM_FILES][256];
    const char *bases[SCRAPE_ROM_FILES];
    const char *titles[MAX_GAMES];
    int matched[SCRAPE_ROM_FILES];
    unsigned char has[MAX_GAMES];
    int total = ActiveGameTotal();
    int n = 0, i, cap, nfiles = 0;
    const char *folder;
    char dir[2400];
    GameEntry *games = ActiveGames();
    VersionScanItem *items;
    int nscan, j;

    memset(has, 0, sizeof has);
    cap = total < MAX_GAMES ? total : MAX_GAMES;
    for (i = 0; i < cap; i++) {
        titles[i] = games[i].title ? games[i].title : "";
        if (games[i].rom && games[i].rom[0]) {
            char path[2400];
            snprintf(path, sizeof(path), "%s/%s", GetBaseDirectory(), games[i].rom);
            if (FileExists(path) && !DirectoryExists(path)) has[i] = 1;
            else if (strncmp(games[i].rom, "repos/roms/", 11) == 0) {
                snprintf(path, sizeof(path), "%s/%s/%s", GetBaseDirectory(),
                         Gs_RomRoot(), games[i].rom + 11);
                if (FileExists(path) && !DirectoryExists(path)) has[i] = 1;
            }
        }
    }
    folder = ScrapeMenu_RomFolder();
    if (folder) {
        snprintf(dir, sizeof(dir), "%s/%s/%s", GetBaseDirectory(), Gs_RomRoot(), folder);
        items = (VersionScanItem *)calloc((size_t)MAX_GAMES, sizeof(*items));
        if (items) {
            nscan = Version_ScanDir(dir, folder, items, MAX_GAMES);
            for (j = 0; j < nscan; j++) {
                const char *rel, *name;
                if (items[j].isPatch) continue;
                rel = items[j].rel;
                name = items[j].name;
                if (nfiles < SCRAPE_ROM_FILES) {
                    Gs_RomBase(name, baseBuf[nfiles], sizeof(baseBuf[0]));
                    bases[nfiles] = baseBuf[nfiles];
                    nfiles++;
                }
                for (i = 0; i < cap; i++) {
                    const char *bn;
                    if (has[i]) continue;
                    if (games[i].rom && games[i].rom[0] && strcmp(games[i].rom, rel) == 0) {
                        has[i] = 1;
                        continue;
                    }
                    if (!games[i].rom || !games[i].rom[0] || !name || !name[0]) continue;
                    bn = GetFileName(games[i].rom);
                    if (bn && strcmp(bn, name) == 0) has[i] = 1;
                }
            }
            if (nfiles > 0) {
                Gs_MatchAll(bases, nfiles, titles, cap, matched);
                for (i = 0; i < nfiles; i++) {
                    int ti = matched[i];
                    if (ti >= 0 && ti < cap) has[ti] = 1;
                }
            }
            free(items);
        }
    }
    for (i = 0; i < cap; i++) {
        if (!has[i]) continue;
        if (dst && n < max) dst[n] = i;
        n++;
    }
    if (dst && n > max) n = max;
    return n;
}

static int ScrapeMenu_MarkRoms(void)
{
    int idx[MAX_GAMES], n, i;
    memset(scrape.only, 0, sizeof scrape.only);
    n = ScrapeMenu_ListRoms(idx, MAX_GAMES);
    for (i = 0; i < n; i++) scrape.only[idx[i]] = true;
    return n;
}


static void ScrapeMenu_StartFromRoms(int replace)
{
    scrape.romOnly = true;
    scrape.autoPick = true;
    ScrapeMenu_Start(replace);
}

static int ScrapeMenu_Choosing(void)
{
    return scrape.busy && scrape.phase == SCRAPE_CHOOSE;
}

static const char *ScrapeMenu_ChoiceTitle(void)
{
    return scrape.choiceTitle;
}

static int ScrapeMenu_ChoiceCount(void)
{
    return scrape.choiceN;
}

static int ScrapeMenu_ChoiceCur(void)
{
    return scrape.choiceCur;
}


static int ScrapeMenu_ChoiceGame(void)
{
    return scrape.active >= 0 ? scrape.active : scrape.game;
}

static const char *ScrapeMenu_ChoiceName(int i)
{
    if (i < 0 || i >= scrape.choiceN || !scrape.choices[i]) return "";
    return scrape.choices[i];
}

static void ScrapeMenu_StartChosenFile(const char *file)
{
    const char *playlist = Scrape_Playlist(scrape.id);
    char url[2048], part[2304];
    ScrapeMenu_ChoicePrevStop();
    if (!file || !playlist || Scrape_ImageUrl(url, sizeof(url), playlist, file) != 0) {
        scrape.misses++;
        Msg_Set(&scrape.msg, S_SCRAPE_NO_ART, 0, scrape.choiceTitle);
        scrape.game++;
        scrape.choiceN = 0;
        scrape.phase = SCRAPE_SCAN;
        return;
    }
    snprintf(part, sizeof(part), "%s.part", scrape.dest);
    scrape.active = scrape.game;
    scrape.aliasHops = 0;
    scrape.choiceN = 0;
    scrape.phase = SCRAPE_FILE;
    if (!ScrapeMenu_SpawnCurl(url, part)) {
        scrape.misses++;
        scrape.game++;
        scrape.phase = SCRAPE_SCAN;
    }
}

/* 1 if the picker consumed the input. accept/back/prev/next are edge flags. */
static int ScrapeMenu_HandleChoice(int accept, int back, int prev, int next)
{
    if (!ScrapeMenu_Choosing()) return 0;
    if (prev && scrape.choiceN > 0)
        scrape.choiceCur = (scrape.choiceCur + scrape.choiceN - 1) % scrape.choiceN;
    if (next && scrape.choiceN > 0)
        scrape.choiceCur = (scrape.choiceCur + 1) % scrape.choiceN;
    if (accept && scrape.choiceN > 0 && scrape.choices[scrape.choiceCur]) {
        ScrapeMenu_StartChosenFile(scrape.choices[scrape.choiceCur]);
        return 1;
    }
    if (back) {
        scrape.misses++;
        scrape.game++;
        scrape.choiceN = 0;
        scrape.phase = SCRAPE_SCAN;
        return 1;
    }
    return 1;
}

/* ROM DAT ready (or unavailable: name matching only): dates, then covers. */
static void ScrapeMenu_AfterDb(void)
{
    if (ScrapeMenu_StartDates()) return;
    if (scrape.indexNext) {
        ScrapeMenu_StartIndex();
    } else {
        scrape.phase = SCRAPE_IDLE;
        scrape.busy = false;
        Msg_Set(&scrape.msg, S_SCRAPE_DONE, 0, NULL);
    }
}

static void ScrapeMenu_Start(int replace)
{
    const char *playlist;
    int count;
    int need = 0;

    if (scrape.busy) return;
    if (scrape.romOnly) {
        scrape.romOnly = false;
        scrape.listCount = 0;
        if (ScrapeMenu_MarkRoms() == 0) {
            scrape.onlyOn = false;
            Msg_Set(&scrape.msg, S_EMU_NO_ROMS, 0, ScrapeMenu_RomFolder() ? ScrapeMenu_RomFolder() : "");
            return;
        }
        scrape.onlyOn = true;
    }
    playlist = Scrape_Playlist(ActiveSystem()->platform->id);
    if (!playlist) {
        Msg_Set(&scrape.msg, S_SCRAPE_NO_SOURCE, 0, NULL);
        return;
    }
    count = scrape.listCount > 0 ? scrape.listCount : ActiveGameTotal();
    if (!replace) {
        for (int i = 0; i < count; i++) {
            const char *rel = scrape.listCount > 0 ? scrape.listDest[i] : ActiveGames()[i].boxartPath;
            char path[2304];
            if (scrape.listCount == 0 && scrape.onlyOn && (i >= MAX_GAMES || !scrape.only[i])) continue;
            if (!rel || rel[0] == '\0') {
                if (scrape.listCount == 0 && ScrapeMenu_RomPath(&ActiveGames()[i], path, sizeof(path)))
                    need = 1;   /* a ROM with no cover path yet */
                continue;
            }
            if (strlen(rel) >= 1024) continue;
            snprintf(path, sizeof(path), "%s/%s", GetBaseDirectory(), rel);
            if (!FileExists(path) || !Scrape_LooksLikeImage(path)) need = 1;
        }
    }
    snprintf(scrape.id, sizeof(scrape.id), "%s", ActiveSystem()->platform->id);
    scrape.replace = replace;
    scrape.misses = 0;
    scrape.cancel = false;
    scrape.busy = true;
    scrape.indexNext = replace || need;   /* dates first (own files), then the covers */
    memset(scrape.idState, 0, sizeof scrape.idState);
    if ((scrape.indexNext || SortPanel_DatesMissing() > 0) && ScrapeMenu_StartDb()) return;
    ScrapeMenu_AfterDb();
}

static void ScrapeMenu_Cancel(void)
{
    if (!scrape.busy) return;
    scrape.cancel = true;
    if (NsoProcOk(scrape.proc)) NsoSpawnKill(scrape.proc);
    ScrapeMenu_ChoicePrevStop();
    Msg_Set(&scrape.msg, S_SCRAPE_CANCELLED, 0, NULL);
}

static void CoverReveal_Path(int sys, char *dst, size_t n)
{
    const char *id = (sys >= 0 && sys < SYSTEM_COUNT && systems[sys].platform)
        ? systems[sys].platform->id : "sys";
    snprintf(dst, n, "%s/config/unrevealed-%s.txt", GetBaseDirectory(), id);
}

static void CoverReveal_SetText(int sys, const char *text)
{
    if (sys < 0 || sys >= SYSTEM_COUNT) return;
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
    if (sys < 0 || sys >= SYSTEM_COUNT) return "";
    return coverRevealText[sys] ? coverRevealText[sys] : "";
}

static void CoverReveal_Save(int sys)
{
    char dir[2048], path[2112];
    const char *text;
    if (sys < 0 || sys >= SYSTEM_COUNT) return;
    snprintf(dir, sizeof(dir), "%s/config", GetBaseDirectory());
    MakeDirectory(dir);
    CoverReveal_Path(sys, path, sizeof(path));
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
    for (s = 0; s < SYSTEM_COUNT; s++) {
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

static int CoverReveal_Sys(void)
{
    int s;
    if (scrape.id[0]) {
        for (s = 0; s < SYSTEM_COUNT; s++)
            if (systems[s].platform && systems[s].platform->id
                && strcmp(systems[s].platform->id, scrape.id) == 0)
                return s;
    }
    return currentSystem;
}

static void CoverReveal_KeyOf(const GameEntry *g, char *dst, size_t n)
{
    Covers_Key(g ? g->title : NULL, g ? g->boxartPath : NULL, g ? g->rom : NULL,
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
    if (!key || !key[0] || sys < 0 || sys >= SYSTEM_COUNT) return 0;
    if (CoverReveal_Write(CoverReveal_TextOf(sys), key, want, buf, sizeof(buf)) != 0) {
        fprintf(stderr, "NSO: unrevealed list too long, not saved\n");
        return 0;
    }
    CoverReveal_SetText(sys, buf);
    CoverReveal_Save(sys);
    return 1;
}

/* Show the NEW face while a scraped cover is still unrevealed, including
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

static int CoverReveal_GridIndex(int scrapeIdx)
{
    int n, i, total;
    if (scrapeIdx < 0) return -1;
    n = ActiveGameCount();
    total = ActiveGameTotal();
    if (n > MAX_GAMES) n = MAX_GAMES;
    if (total > MAX_GAMES) total = MAX_GAMES;
    if (scrape.listCount > 0) {
        const char *title = (scrapeIdx < scrape.listCount) ? scrape.listTitle[scrapeIdx] : NULL;
        const char *rel = (scrapeIdx < scrape.listCount) ? scrape.listDest[scrapeIdx] : NULL;
        if (title && title[0]) {
            for (i = 0; i < total; i++) {
                const GameEntry *g = &ActiveGames()[i];
                if (g->title && strcmp(g->title, title) == 0) return i;
            }
        }
        if (rel && rel[0]) {
            for (i = 0; i < total; i++) {
                const GameEntry *g = &ActiveGames()[i];
                if (g->boxartPath && strcmp(g->boxartPath, rel) == 0) return i;
            }
        }
        return -1;
    }
    return (scrapeIdx < total) ? scrapeIdx : -1;
}

/* Mark as unrevealed and persist. Do not start the flip; A does that.
 * The cover may already be on disk or still loading — the placeholder
 * is drawn from this list, not from whether a texture exists. */
static void CoverReveal_Arm(int gi)
{
    char key[COVER_KEY_MAX];
    int sys, total;
    const GameEntry *g;
    if (gi < 0 || gi >= MAX_GAMES) return;
    total = ActiveGameTotal();
    if (gi >= total) return;
    g = &ActiveGames()[gi];
    CoverReveal_KeyOf(g, key, sizeof(key));
    sys = CoverReveal_Sys();
    CoverReveal_Commit(sys, key, 1);
    coverRevealFlip[gi] = 0;
    coverRevealT[gi] = 0.0f;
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

/* The index download exited with code: parse it and start on the first title. */
static void ScrapeMenu_IndexDone(int code)
{
    int size = 0;
    unsigned char *data;
    char *text;
    int parsed;
    if (code != 0) {
        ScrapeMenu_Idle(code == 127 ? S_SCRAPE_NO_CURL : S_SCRAPE_DOWNLOAD_FAILED);
        return;
    }
    data = LoadFileData(scrape.part, &size);
    FileRemove(scrape.part);
    scrape.part[0] = '\0';
    if (!data || size <= 0) {
        if (data) UnloadFileData(data);
        ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
        return;
    }
    text = malloc((size_t)size + 1);
    if (!text) {
        UnloadFileData(data);
        ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
        return;
    }
    memcpy(text, data, (size_t)size);
    text[size] = '\0';
    UnloadFileData(data);
    parsed = Scrape_ParseIndex(text, &scrape.names, &scrape.nameCount);
    free(text);
    if (parsed != 0) {
        ScrapeMenu_Idle(S_SCRAPE_INDEX_TOO_LARGE);
        return;
    }
    if (scrape.nameCount == 0) {
        ScrapeMenu_Idle(S_SCRAPE_NO_INDEX);
        return;
    }
    scrape.game = 0;
    ScrapeMenu_Advance();
}

/* A cover was installed: reload it, and arm the reveal of a NEW placeholder. */
static void ScrapeMenu_CoverArrived(void)
{
    Boxart_MissReset();
    if (scrape.active >= 0) {
        int gi = CoverReveal_GridIndex(scrape.active);
        int wasNew = 0;
        if (gi >= 0 && gi < MAX_GAMES && gi < ActiveGameTotal()) {
            const GameEntry *g = &ActiveGames()[gi];
            wasNew = GameIsLaunchable(g)
                && (gameBoxarts[gi].id == 0 || CoverReveal_IsKey(gi)
                    || CoverReveal_ShowNew(gi));
        }
        UnloadBoxart(scrape.active);
        GetBoxart(scrape.active);
        if (gi >= 0 && gi < ActiveGameCount() && gi != scrape.active)
            GetBoxart(gi);
        if (wasNew) CoverReveal_Arm(gi);
    }
}

/* A cover download exited with code: follow a text alias, or install the image and go on. */
static void ScrapeMenu_FileDone(int code)
{
    int ok = code == 0 && FileExists(scrape.part) && GetFileLength(scrape.part) > 0;
    if (ok && scrape.aliasHops < 2) {
        char alias[256];
        if (Scrape_AliasTarget(scrape.part, alias, sizeof(alias))) {
            char url[2048];
            char part[2200];
            const char *playlist = Scrape_Playlist(scrape.id);
            snprintf(part, sizeof(part), "%s", scrape.part);
            FileRemove(scrape.part);
            scrape.part[0] = '\0';
            scrape.aliasHops++;
            if (playlist && Scrape_ImageUrl(url, sizeof(url), playlist, alias) == 0
                && ScrapeMenu_SpawnCurl(url, part))
                return;
            scrape.misses++;
            scrape.aliasHops = 0;
            scrape.game++;
            ScrapeMenu_Advance();
            return;
        }
    }
    if (ok && Scrape_LooksLikeImage(scrape.part) && ScrapeMenu_Decodes(scrape.part)) {
        FileRemove(scrape.dest);
        if (FileMove(scrape.part, scrape.dest) != 0) {
            FileRemove(scrape.part);
            scrape.misses++;
        } else {
            ScrapeMenu_CoverArrived();
        }
    } else {
        FileRemove(scrape.part);
        scrape.misses++;
        Msg_Set(&scrape.msg, S_SCRAPE_DOWNLOAD_FAILED, 0, NULL);
    }
    scrape.part[0] = '\0';
    scrape.aliasHops = 0;
    scrape.game++;
    ScrapeMenu_Advance();
}

/* The release year/month downloads exited with code. */
static void ScrapeMenu_DatesDone(int code)
{
    char *year = code == 0 ? LoadFileText(scrape.part) : NULL;
    char *month = code == 0 ? LoadFileText(scrape.part2) : NULL;
    if (year && month) SortPanel_DatesScrape(year, month);
    if (year) UnloadFileText(year);
    if (month) UnloadFileText(month);
    FileRemove(scrape.part);
    FileRemove(scrape.part2);
    scrape.part[0] = '\0';
    scrape.part2[0] = '\0';
    if (scrape.indexNext) ScrapeMenu_StartIndex();
    else if (year && month) ScrapeMenu_Finish();
    else ScrapeMenu_Idle(S_SCRAPE_DOWNLOAD_FAILED);
}

static void ScrapeMenu_Poll(void)
{

    int code = 1;
    if (!scrape.busy || scrape.phase == SCRAPE_IDLE) return;
    if (scrape.cancel) {
        if (NsoProcOk(scrape.proc) && !NsoSpawnExited(&scrape.proc, NULL)) return;
        ScrapeMenu_Idle(S_SCRAPE_CANCELLED);
        return;
    }
    if (scrape.phase == SCRAPE_SCAN) {
        ScrapeMenu_Advance();
        return;
    }
    if (scrape.phase == SCRAPE_CHOOSE) {
        ScrapeMenu_ChoicePrevPoll();
        return;
    }
    if (!NsoProcOk(scrape.proc) || !NsoSpawnExited(&scrape.proc, &code)) return;

    if (scrape.phase == SCRAPE_ROMDB) {
        ScrapeMenu_DbDone(code);
        ScrapeMenu_AfterDb();
        return;
    }

    if (scrape.phase == SCRAPE_INDEX) { ScrapeMenu_IndexDone(code); return; }

    if (scrape.phase == SCRAPE_FILE) { ScrapeMenu_FileDone(code); return; }

    if (scrape.phase == SCRAPE_DATES) ScrapeMenu_DatesDone(code);
}

#endif
