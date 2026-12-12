/* repo_ui.h - Repository downloads (gear screen): one tools/repo_sync.sh job at a time, the install
 * watch, notices and grid badges. Part of main.c's single translation unit: main.c includes it at
 * this point of the file, after everything it uses. */
#ifndef NSO_REPO_UI_H
#define NSO_REPO_UI_H

/* ---- Repository download (gear screen). One background job at a time:
 * tools/repo_sync.sh checks deps, clones or fast-forwards (only when the
 * remote moved), checks the ROM and builds; it writes logs/repos/<name>.log
 * and a one-line logs/repos/<name>.status. ---- */
#define REPO_MAX NSO_REPO_MAX
static NsoMsg repoMsg[REPO_MAX];
static bool repoHasResult[REPO_MAX];
static int repoQueue[REPO_MAX];
static int repoQueueLen = 0;
static int repoRunning = -1;
static NsoProc repoProc;
static int repoPollTick = 0;
static bool repoBuildOnly[REPO_MAX];   /* queued as Install: build mode, no fetch */
static int repoExitPlus1[REPO_MAX];    /* last repo_sync exit + 1; 0 = none */

static void Repo_Paths(int i, char *log, size_t ln, char *st, size_t sn) {
    snprintf(log, ln, "%s/logs/repos/%s.log", GetBaseDirectory(), nso_repos[i].name);
    snprintf(st, sn, "%s/logs/repos/%s.status", GetBaseDirectory(), nso_repos[i].name);
}

static bool Repo_ReadStatus(int i, char *dst, size_t n) {
    char log[2048], st[2048];
    Repo_Paths(i, log, sizeof(log), st, sizeof(st));
    FILE *f = fopen(st, "r");
    if (!f) return false;
    bool ok = fgets(dst, (int)n, f) != NULL;
    fclose(f);
    if (ok) dst[strcspn(dst, "\r\n")] = '\0';
    return ok && dst[0] != '\0';
}

/* "<key> [detail]" from repo_sync.sh -> translated message. */
static void Repo_SetFromStatus(int i, const char *line) {
    char key[64] = "";
    const char *detail = line + strcspn(line, " ");
    snprintf(key, sizeof(key), "%.*s", (int)strcspn(line, " "), line);
    while (*detail == ' ') detail++;
    int id = Repo_StatusKey(key);
    if (id < 0) Msg_Set(&repoMsg[i], S_RAW, 0, line);
    else Msg_Set(&repoMsg[i], id, 0, detail);
}

/* Disk-only state (no network): a few stat() calls. */
static RepoLocalState Repo_DiskState(int i, bool *binOut) {
    const RepoEntry *r = &nso_repos[i];
    char dir[2048], path[2304];
    snprintf(dir, sizeof(dir), "%s/%s", GetBaseDirectory(), r->dir);
    bool exists = DirectoryExists(dir);
    snprintf(path, sizeof(path), "%s/.git", dir);
    bool git = DirectoryExists(path);
    snprintf(path, sizeof(path), "%s/%s", dir, r->binary);
    bool bin = FileExists(path);
    bool rom = false;
    if (r->rom) {
        snprintf(path, sizeof(path), "%s/%s", dir, r->rom);
        rom = FileExists(path);
    }
    if (binOut) *binOut = bin;
    return Repo_LocalState(exists, git, bin, r->rom != NULL, rom);
}

static bool Repo_Busy(int i) {
    if (i == repoRunning) return true;
    for (int q = 0; q < repoQueueLen; q++) if (repoQueue[q] == i) return true;
    return false;
}

/* Install watch state (Repo_Watch below). */
static RepoLocalState repoDisk[REPO_MAX];
static bool repoDiskKnown[REPO_MAX];

/* One press can build it now (badge, notice, Install button). */
static bool Repo_Offer(int i) {
    if (i < 0 || i >= nso_repo_count || i >= REPO_MAX || !repoDiskKnown[i] || Repo_Busy(i)) return false;
    return Repo_CanInstall(repoDisk[i], repoExitPlus1[i] - 1);
}

/* Disk-only state for repos without a job result yet. */
static void Repo_RefreshLocal(void) {
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (repoHasResult[i] || Repo_Busy(i)) continue;
        bool bin = false;
        RepoLocalState ls = Repo_DiskState(i, &bin);
        int id = (ls == REPO_LOCAL_COPY && bin) ? S_REPO_LOCAL_READY : Repo_LocalStr(ls);
        if (repoDiskKnown[i] && repoDisk[i] == ls && Repo_Offer(i)) id = S_REPO_INSTALLABLE;
        Msg_Set(&repoMsg[i], id, 0, NULL);
    }
}

static void Repo_StartNext(void) {
    static char a[10][2304];
    char *argv[12];
    if (repoRunning >= 0 || repoQueueLen == 0) return;
    int i = repoQueue[0];
    memmove(repoQueue, repoQueue + 1, sizeof(int) * (size_t)(--repoQueueLen));
    const RepoEntry *r = &nso_repos[i];
    snprintf(a[0], sizeof(a[0]), "%s/tools/repo_sync.sh", GetBaseDirectory());
    Repo_Paths(i, a[1], sizeof(a[1]), a[2], sizeof(a[2]));
    snprintf(a[3], sizeof(a[3]), "%s/%s", GetBaseDirectory(), r->dir);
    snprintf(a[4], sizeof(a[4]), "%s", r->url);
    snprintf(a[5], sizeof(a[5]), "%s", r->binary);
    snprintf(a[6], sizeof(a[6]), "%s", r->rom ? r->rom : "-");
    snprintf(a[7], sizeof(a[7]), "%s", r->deps ? r->deps : "-");
    snprintf(a[8], sizeof(a[8]), "%s", r->build);
    snprintf(a[9], sizeof(a[9]), "%s", repoBuildOnly[i] ? "build" : "sync");
    argv[0] = "sh";
    for (int k = 0; k < 10; k++) argv[k + 1] = a[k];
    argv[11] = NULL;
    FileRemove(a[2]);
    repoProc = NsoSpawnArgv(NULL, argv);
    repoHasResult[i] = true;
    if (!NsoProcOk(repoProc)) {
        Msg_Set(&repoMsg[i], S_REPO_START_FAILED, 0, NULL);
        return;
    }
    repoRunning = i;
    Msg_Set(&repoMsg[i], S_REPO_CHECKING, 0, NULL);
}

/* buildOnly = Install: build the checkout on disk, never clone or fetch. */
static void Repo_Enqueue(int i, bool buildOnly) {
    if (i < 0 || i >= nso_repo_count || i >= REPO_MAX || Repo_Busy(i)) return;
    repoBuildOnly[i] = buildOnly;
    repoQueue[repoQueueLen++] = i;
    repoHasResult[i] = true;
    Msg_Set(&repoMsg[i], S_REPO_QUEUED, 0, NULL);
    Repo_StartNext();
}

static bool repoWatchNow = true;   /* re-check disk state on the next frame */

static void Repo_Poll(void) {
    int code = 1;
    if (repoRunning < 0) return;
    if (!NsoSpawnExited(&repoProc, &code)) {
        char line[160];
        if (++repoPollTick % 15 == 0 && Repo_ReadStatus(repoRunning, line, sizeof(line))) {
            Repo_SetFromStatus(repoRunning, line);
        }
        return;
    }
    char line[160];
    if (Repo_ReadStatus(repoRunning, line, sizeof(line))) {
        Repo_SetFromStatus(repoRunning, line);
    } else {
        Msg_Set(&repoMsg[repoRunning], Repo_ExitStr(code), 0, NULL);
    }
    repoExitPlus1[repoRunning] = code + 1;
    repoRunning = -1;
    repoWatchNow = true;
    Repo_StartNext();
}

/* ---- Install watch. Disk-only (no network), every REPO_WATCH_SEC, when the
 * window regains focus and right after a repo_sync job exits. A transition
 * into "can build now" (downloaded, ROM present if needed, not built) shows
 * a notice; A on it, the repo row or Details > Install runs repo_sync.sh in
 * build mode. ROMs are never fetched: ROM needed only says where to put it. */
#define REPO_WATCH_SEC 3.0
static struct { int repo; RepoNote note; double until; } repoNotice = { -1, REPO_NOTE_NONE, 0.0 };

/* Grid title of the game this repo builds (same system + dir), else its name. */

static const char *Repo_Title(int i) {
    for (int s = 0; s < SYSTEM_COUNT; s++) {
        if (strcmp(systems[s].platform->id, nso_repos[i].system) != 0) continue;
        System_Prepare(s);   /* the grid's titles, not the raw catalog's */
        for (int g = 0; g < *systems[s].gameCount; g++) {
            const GameEntry *e = &systems[s].games[g];
            if (e->dir && e->title && strcmp(e->dir, nso_repos[i].dir) == 0) return e->title;
        }
    }
    return nso_repos[i].name;
}

static void Repo_Watch(void) {
    static double next = 0.0;
    static bool wasFocused = true;
    bool focused = IsWindowFocused();
    double now = GetTime();
    if (focused && !wasFocused) repoWatchNow = true;
    wasFocused = focused;
    if (!repoWatchNow && now < next) return;
    repoWatchNow = false;
    next = now + REPO_WATCH_SEC;
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (Repo_Busy(i)) continue;   /* mid-job: judge it when it exits */
        if (!repoDiskKnown[i] && repoExitPlus1[i] == 0) {
            char line[160];   /* earlier run's result (logs/repos/<name>.status) */
            if (Repo_ReadStatus(i, line, sizeof(line))) repoExitPlus1[i] = Repo_StatusExit(line) + 1;
        }
        RepoLocalState st = Repo_DiskState(i, NULL);
        RepoNote note = Repo_Transition(repoDiskKnown[i], repoDisk[i], st);
        bool changed = repoDiskKnown[i] && repoDisk[i] != st;
        repoDisk[i] = st;
        repoDiskKnown[i] = true;
        /* Disk moved on from the last job's message (ROM dropped in, binary
         * deleted...): show the disk state. ROM needed / installed keep the
         * job's more detailed line. */
        if (changed && (note == REPO_NOTE_NONE || note == REPO_NOTE_INSTALLABLE)) repoHasResult[i] = false;
        if (note == REPO_NOTE_INSTALLABLE) repoExitPlus1[i] = 0;   /* new state: offer again */
        if (note == REPO_NOTE_NONE) continue;
        repoNotice.repo = i;
        repoNotice.note = note;
        repoNotice.until = now + (note == REPO_NOTE_INSTALLABLE ? 10.0 : 7.0);
    }
    Repo_RefreshLocal();
}

/* The notice takes A only while it offers an install that is still valid. */
static bool Repo_NoticeActionable(void) {
    return repoNotice.repo >= 0 && repoNotice.note == REPO_NOTE_INSTALLABLE
        && GetTime() < repoNotice.until && Repo_Offer(repoNotice.repo);
}

/* Top-centre toast, same look as the info bar. */
static void Repo_NoticeDraw(Font font) {
    int i = repoNotice.repo;
    double left = repoNotice.until - GetTime();
    if (i < 0 || left <= 0.0) return;
    if (repoNotice.note == REPO_NOTE_INSTALLABLE && !Repo_Offer(i)) return;
    char text[512];
    const RepoEntry *r = &nso_repos[i];
    if (repoNotice.note == REPO_NOTE_ROM_NEEDED) {
        snprintf(text, sizeof(text), T(S_NOTE_ROM), Repo_Title(i), r->rom ? r->rom : "-", r->dir);
    } else {
        snprintf(text, sizeof(text), T(repoNotice.note == REPO_NOTE_INSTALLABLE ? S_NOTE_INSTALL
                                                                              : S_NOTE_INSTALLED),
                 Repo_Title(i));
    }
    float op = (float)fmin(1.0, fmin(left / 0.4, (GetTime() - (repoNotice.until
                 - (repoNotice.note == REPO_NOTE_INSTALLABLE ? 10.0 : 7.0))) / 0.25));
    if (op <= 0.0f) return;
    float fs = (float)font.baseSize;
    char hintBuf[512];
    const char *draw = Nso_HintTextForProfile(Pad_ActiveProfile(), text, hintBuf, sizeof hintBuf);
    Vector2 m = MeasureTextEx(font, draw, fs, 2.0f);
    float w = m.x + 48.0f, h = 56.0f;   /* clears the gear screen's tabs */
    float x = ((float)GetScreenWidth() - w) * 0.5f, y = 14.0f - (1.0f - op) * 20.0f;
    DrawRectangleRounded((Rectangle){ x, y, w, h }, 0.35f, 8, Fade(BLACK, 0.85f * op));
    DrawCircleV((Vector2){ x + 14.0f, y + h * 0.5f }, 5.0f,
                Fade(repoNotice.note == REPO_NOTE_ROM_NEEDED ? ORANGE : (Color){ 0, 190, 255, 255 }, op));
    DrawTextEx(font, draw, (Vector2){ x + 24.0f, y + (h - m.y) * 0.5f }, fs, 2.0f, Fade(WHITE, op));
}

/* The controller-connected tip: a line in the bottom legend bar's own style (its font, size and ink),
 * a small picture of the pad plus "<pad> connected (Player N)", in the middle of the legend bar, for
 * PAD_NOTICE_SEC. No panel and no drop animation. */
static void PadNotice_Draw(Font font) {
    const CtlTip *tip;
    if (!Ctl_TipCurrent(&tip)) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const float k = StatusHudK(sw, sh), fs = 44.0f * k, midBot = sh - 61.0f * k;
    Font f = slotFont.texture.id ? slotFont : font;
    const char *name = tip->name[0] ? tip->name : T(S_PAD_CONTROLLER);
    const char *text = tip->player > 0 ? TextFormat(T(tip->gone ? S_PAD_DISCONNECTED_PLAYER : S_PAD_CONNECTED_PLAYER), name, tip->player)
                                       : TextFormat(T(tip->gone ? S_PAD_DISCONNECTED : S_PAD_CONNECTED), name);
    Vector2 tm = MeasureTextEx(f, text, fs, 0.0f);
    float iconW = 64.0f * k, iconH = 44.0f * k, gap = 16.0f * k;
    float total = iconW + gap + tm.x, x = (sw - total) * 0.5f;
    Ctl_DrawType((Rectangle){ x, midBot - iconH * 0.5f, iconW, iconH }, tip->type, false, MENU_BG);
    StatusDrawText(f, text, x + iconW + gap, midBot, fs, STATUS_INK);
}

/* Repository entry that builds this game of the active system (same dir), or -1. */
static int Game_Repo(const GameEntry *g) {
    if (!g || !g->dir) return -1;
    for (int i = 0; i < nso_repo_count && i < REPO_MAX; i++) {
        if (strcmp(nso_repos[i].system, ActiveSystem()->platform->id) == 0
            && strcmp(nso_repos[i].dir, g->dir) == 0) return i;
    }
    return -1;
}

/* Small "Install" pill used on game tiles. */
static void Repo_BadgeDraw(Font font, Rectangle tile) {
    float fs = fmaxf(14.0f, fminf(24.0f, tile.height * 0.09f));
    const char *t = T(S_DET_INSTALL);
    Vector2 m = MeasureTextEx(font, t, fs, 1.0f);
    Rectangle b = { tile.x + tile.width - m.x - 22.0f, tile.y + 8.0f, m.x + 14.0f, m.y + 6.0f };
    DrawRectangleRounded(b, 0.5f, 8, (Color){ 0, 150, 220, 235 });
    DrawTextEx(font, t, (Vector2){ b.x + 7.0f, b.y + 3.0f }, fs, 1.0f, WHITE);
}

#endif
