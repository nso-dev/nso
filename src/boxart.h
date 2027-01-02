/* boxart.h - Box-art cache of the active system: textures per slot, the negative miss cache,
 * visible-cover management and the background cover loader (splash, and the reload after a game).
 * Part of main.c's single translation unit: main.c includes it at this point of the file, after
 * everything it uses. */
#ifndef NSO_BOXART_H
#define NSO_BOXART_H

/* gameIdx is local to the active system */
void UnloadBoxart(int gameIdx);

/* Negative cover cache: a game with no cover file used to cost a few stat()
 * calls per frame. The miss is remembered per slot (keyed like the loaded
 * slots, so a re-sort invalidates it) and only re-checked when the covers are unloaded
 * (system change). */
static char boxartMissKey[MAX_GAMES][COVER_KEY_MAX];

static void Boxart_MissReset(void)
{
    memset(boxartMissKey, 0, sizeof boxartMissKey);
}

Texture2D GetBoxart(int gameIdx) {
    int count = ActiveGameCount();
    if (gameIdx < 0 || gameIdx >= count || gameIdx >= MAX_GAMES) {
        return (Texture2D){0};
    }

    if (gameBoxarts[gameIdx].id != 0) {
        char now[COVER_KEY_MAX];
        const GameEntry *g = &ActiveGames()[gameIdx];
        Covers_Key(g->title, g->boxartPath, now, sizeof(now));
        if (coverSlotKey[gameIdx][0] && strcmp(coverSlotKey[gameIdx], now) != 0) {
            UnloadBoxart(gameIdx);
        } else {
            Cover_RememberGame(gameIdx, g);
            return gameBoxarts[gameIdx];
        }
    }

    /* The background loader owns this slot; wait for CoverLoader_Poll. */
    if (CoverLoader_Owns(gameIdx)) {
        return (Texture2D){0};
    }

    const char *rel = ActiveGames()[gameIdx].boxartPath;
    Image img;
    if (!rel || !rel[0]) {
        return (Texture2D){0};
    }
    {
        char mk[COVER_KEY_MAX];
        const GameEntry *mg = &ActiveGames()[gameIdx];
        Covers_Key(mg->title, mg->boxartPath, mk, sizeof(mk));
        if (boxartMissKey[gameIdx][0] && strcmp(boxartMissKey[gameIdx], mk) == 0)
            return (Texture2D){0};
        img = LoadBoxartImage(GetDataPath(rel));
        if (!img.data) {
            snprintf(boxartMissKey[gameIdx], sizeof(boxartMissKey[gameIdx]), "%s", mk);
            return (Texture2D){0};
        }
    }

    gameBoxarts[gameIdx] = LoadTextureFromImage(img);
    BoxartMetaRemember(gameIdx, img.width, img.height);
    Cover_RememberGame(gameIdx, &ActiveGames()[gameIdx]);
    UnloadImage(img);

    return gameBoxarts[gameIdx];
}

/* CPU-only cover decode + downscale (no GL, safe on the loader thread). */
static Image LoadBoxartImage(const char *path) {
    if (!path || path[0] == '\0') {
        return (Image){0};
    }

    if (!FileExists(path) || DirectoryExists(path)) {   /* quiet: missing covers are retried every frame */
        return (Image){0};
    }
    /* Decode by content: raylib's LoadImage picks the codec from the file
     * extension, so a download still named *.part failed with "Data format
     * not supported" even for a valid PNG. */
    Image img = (Image){0};
    {
        int fsz = 0;
        unsigned char *fdata = LoadFileData(path, &fsz);
        if (fdata) {
            const char *ext = NULL;
            if (fsz >= 8 && fdata[0] == 0x89 && fdata[1] == 'P' && fdata[2] == 'N' && fdata[3] == 'G') ext = ".png";
            else if (fsz >= 3 && fdata[0] == 0xFF && fdata[1] == 0xD8 && fdata[2] == 0xFF) ext = ".jpg";
            if (ext) img = LoadImageFromMemory(ext, fdata, fsz);
            else img = LoadImage(path);
            UnloadFileData(fdata);
        }
    }
    if (!img.data) {
        return img;
    }

    int nw, nh;
    Grid_BoxartFitSize(img.width, img.height, ASSET_MAX_BOXART_W, ASSET_MAX_BOXART_H, &nw, &nh);
    if (nw != img.width || nh != img.height) {
        ImageResize(&img, nw, nh);
    }
    return img;
}

static Texture2D Boxart_LoadTexture(const char *path)
{
    Image img = LoadBoxartImage(path);
    Texture2D t = { 0 };
    if (img.data) {
        t = LoadTextureFromImage(img);
        UnloadImage(img);
        if (t.id) SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    }
    return t;
}

static Rectangle Boxart_DrawFitted(Texture2D t, Rectangle box, int align)
{
    if (!t.id || t.width <= 0 || t.height <= 0) return (Rectangle){ box.x, box.y, 0, 0 };
    float scale = fminf(box.width / (float)t.width, box.height / (float)t.height);
    float w = (float)t.width * scale, h = (float)t.height * scale;
    Rectangle dst = { box.x + (box.width - w) * (float)align * 0.5f, box.y + (box.height - h) * 0.5f, w, h };
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height }, dst, (Vector2){ 0 }, 0.0f, WHITE);
    return dst;
}

void UnloadBoxart(int gameIdx) {
    if (gameIdx < 0 || gameIdx >= MAX_GAMES) return;

    if (gameBoxarts[gameIdx].id != 0) {
        UnloadTexture(gameBoxarts[gameIdx]);
        gameBoxarts[gameIdx] = (Texture2D){0};
    }
}

void UnloadAllBoxarts(void) {
    Boxart_MissReset();
    for (int i = 0; i < MAX_GAMES; i++) {
        UnloadBoxart(i);
        coverSlotKey[i][0] = '\0';
        boxartMetaW[i] = 0.0f;
        boxartMetaH[i] = 0.0f;
        coverRevealFlip[i] = 0;
        coverRevealT[i] = 0.0f;
    }
    coverSlotN = 0;
}

/* Safety net for the visible screen only. While the reload worker is running
 * it owns the queue; Poll uploads in priority order without blocking input. */
void ManageVisibleBoxarts(int gameCount, float viewportY) {
    if (gameCount <= 0) return;
    if (coverLoaderHasWork()) return;

    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    int n = gameCount;
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (int i = 0; i < n; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    int vis[MAX_GAMES];
    int vn = Covers_Screen(slots, n, viewportY, (float)g.screenH, vis, MAX_GAMES);
    int budget = 4;
    for (int k = 0; k < vn && budget > 0; k++) {
        int i = vis[k];
        if (gameBoxarts[i].id == 0 && GetBoxart(i).id != 0) budget--;
    }
}

/* ---- Background cover loader (splash, and reload after a game) ----
 * A worker thread decodes/resizes cover images (LoadImage, CPU only); the
 * main thread uploads finished ones with LoadTextureFromImage, since GL
 * textures must be created on the main thread.
 *
 * Decode and upload follow Covers_ReloadOrder: the visible screen first
 * (what the user will see on return), then the first and last screens of
 * the list, then the remaining middle. Visible covers are uploaded as soon
 * as they are ready; later blocks use a per-frame budget so input and
 * frames stay unblocked. */
static struct {
    pthread_t thread;
    bool running;              /* thread started and not yet joined */
    int count;
    int order[MAX_GAMES];
    int orderN;
    int visibleN;              /* prefix of order[] that is the visible screen */
    int prefetchN;             /* prefix that is visible + first + last */
    char *paths[MAX_GAMES];
    Image images[MAX_GAMES];
    atomic_int ready[MAX_GAMES];  /* 1 = images[i] decoded (maybe empty) */
    bool uploaded[MAX_GAMES];
    char keys[MAX_GAMES][COVER_KEY_MAX];
    atomic_bool cancel;
    atomic_uint gen;               /* bumped on cancel/stop; stale work must not apply */
    unsigned batchGen;             /* generation of the in-flight batch */
} coverLoader;

static bool coverLoaderHasWork(void)
{
    return coverLoader.running || coverLoader.count > 0;
}

static bool CoverLoader_Owns(int gameIdx)
{
    if (gameIdx < 0 || gameIdx >= coverLoader.count) return false;
    if (coverLoader.uploaded[gameIdx]) return false;
    return coverLoader.running || coverLoader.count > 0;
}

/* Declared here so the cover loader can aim at the cursor's screen; the
 * later block only comments and related mosaic state. */
static int GameIdx = 0;
static int launchingGameIdx = 0;
static bool isLaunching = false;
static float viewportY = 0.0f;
static float targetViewportY = 0.0f;
static float viewportSlideFromY = 0.0f;
static float viewportSlideT = 1.0f;   /* 0..1; 1 = already at the target */
/* Linear page slide (~15 frames at 60 fps). */
static const float GRID_PAGE_SLIDE_SEC = 15.0f / 60.0f;

static void CoverLoader_BuildOrder(int count)
{
    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    int n = count;
    if (n > MAX_GAMES) n = MAX_GAMES;
    for (int i = 0; i < n; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    float viewH = (float)g.screenH;
    if (viewH < 1.0f) viewH = 1.0f;
    float totalH = g.totalH;
    int cursor = GameIdx;
    if (isLaunching && launchingGameIdx >= 0 && launchingGameIdx < n) {
        cursor = launchingGameIdx;
    }
    if (cursor < 0) cursor = 0;
    if (n > 0 && cursor >= n) cursor = n - 1;
    float curY = GridTargetViewportY(&g, cursor, n, viewportY);
    curY = GridClampViewportY(&g, curY, n);

    coverLoader.orderN = Covers_ReloadOrder(slots, n, viewH, totalH, curY,
                                            coverLoader.order, MAX_GAMES);
    int vis[MAX_GAMES], first[MAX_GAMES], lastv[MAX_GAMES];
    int vn = Covers_Screen(slots, n, curY, viewH, vis, MAX_GAMES);
    float lastY = totalH > viewH ? totalH - viewH : 0.0f;
    int fn = Covers_Screen(slots, n, 0.0f, viewH, first, MAX_GAMES);
    int ln = Covers_Screen(slots, n, lastY, viewH, lastv, MAX_GAMES);
    unsigned char seen[MAX_GAMES];
    memset(seen, 0, sizeof seen);
    int pref = 0;
    for (int k = 0; k < vn; k++) {
        int i = vis[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    for (int k = 0; k < fn; k++) {
        int i = first[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    for (int k = 0; k < ln; k++) {
        int i = lastv[k];
        if (i >= 0 && i < n && !seen[i]) { seen[i] = 1; pref++; }
    }
    coverLoader.visibleN = vn;
    coverLoader.prefetchN = pref;
}

static void *CoverLoaderThread(void *arg) {
    (void)arg;
    unsigned gen = coverLoader.batchGen;
    int walkN = coverLoader.orderN > 0 ? coverLoader.orderN : coverLoader.count;
    for (int k = 0; k < walkN; k++) {
        if (atomic_load(&coverLoader.cancel) || atomic_load(&coverLoader.gen) != gen) break;
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count) continue;
        if (coverLoader.uploaded[i] || atomic_load(&coverLoader.ready[i])) continue;
        if (!coverLoader.paths[i]) {
            if (atomic_load(&coverLoader.gen) != gen) break;
            atomic_store(&coverLoader.ready[i], 1);
            continue;
        }
        Image img = LoadBoxartImage(coverLoader.paths[i]);
        if (atomic_load(&coverLoader.gen) != gen) {
            if (img.data) UnloadImage(img);
            break;
        }
        coverLoader.images[i] = img;
        atomic_store(&coverLoader.ready[i], 1);
    }
    return NULL;
}

/* Cancel, bump the generation so stale decodes are ignored, join, and free
 * anything not handed to the GPU. */
static void CoverLoader_Stop(void) {
    atomic_fetch_add(&coverLoader.gen, 1);
    atomic_store(&coverLoader.cancel, true);
    if (coverLoader.running) {
        pthread_join(coverLoader.thread, NULL);
        coverLoader.running = false;
    }
    for (int i = 0; i < coverLoader.count; i++) {
        if (atomic_load(&coverLoader.ready[i]) && !coverLoader.uploaded[i]) {
            UnloadImage(coverLoader.images[i]);
        }
        free(coverLoader.paths[i]);
        coverLoader.paths[i] = NULL;
    }
    coverLoader.count = 0;
    coverLoader.orderN = 0;
    coverLoader.visibleN = 0;
    coverLoader.prefetchN = 0;
}

static void CoverLoader_Start(void) {
    CoverLoader_Stop();
    int count = ActiveGameCount();
    if (count > MAX_GAMES) count = MAX_GAMES;
    if (count <= 0) return;
    CoverLoader_BuildOrder(count);
    for (int i = 0; i < count; i++) {
        coverLoader.images[i] = (Image){0};
        Cover_RememberGame(i, &ActiveGames()[i]);
        memcpy(coverLoader.keys[i], coverSlotKey[i], sizeof(coverLoader.keys[i]));
        if (gameBoxarts[i].id != 0) {
            /* Already on the GPU (kept through a game, or still loaded). */
            coverLoader.paths[i] = NULL;
            atomic_store(&coverLoader.ready[i], 1);
            coverLoader.uploaded[i] = true;
        } else {
            const char *rel = ActiveGames()[i].boxartPath;
            coverLoader.paths[i] = (rel && rel[0]) ? strdup(GetDataPath(rel)) : NULL;
            atomic_store(&coverLoader.ready[i], 0);
            coverLoader.uploaded[i] = false;
        }
    }
    coverLoader.count = count;
    coverLoader.batchGen = atomic_load(&coverLoader.gen);
    atomic_store(&coverLoader.cancel, false);
    coverLoader.running = pthread_create(&coverLoader.thread, NULL,
                                         CoverLoaderThread, NULL) == 0;
    if (!coverLoader.running) {
        coverLoader.count = 0; /* fall back: grid loads covers itself */
        coverLoader.orderN = 0;
        for (int i = 0; i < count; i++) { free(coverLoader.paths[i]); coverLoader.paths[i] = NULL; }
    }
}

/* Test harness only: NSO_COVER_RELOAD_LOG=path appends monotonic-ms stamps.
 * No stdout. Absent env = no file I/O. */
static bool coverReloadVisibleLogged = false;

static void CoverReload_Stamp(const char *ev)
{
    const char *path = getenv("NSO_COVER_RELOAD_LOG");
    if (!path || !path[0] || !ev) return;
    FILE *f = fopen(path, "a");
    if (!f) return;
    struct timespec ts;
    long long ms = 0;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        ms = (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
    fprintf(f, "%lld %s\n", ms, ev);
    fclose(f);
}

/* Upload decoded covers; returns true when every cover is on the GPU.
 * The visible screen has no per-frame cap; first/last then the middle do,
 * so the menu stays usable while the rest fills in. */
/* Set when a grid is about to be shown (splash, or return from a game);
 * cleared once the visible screen's covers are on the GPU. */
static bool mosaicRevealWait = false;
/* Frozen blurred snapshot of the grid as it was before a hide/filter re-list.
 * The new list and covers are built behind it; the grid is shown once ready. */
static bool mosaicBlurHeld = false;
static void MosaicBlur_HoldEnd(void)
{
    mosaicBlurHeld = false;
}

/* True once every cover of the screen the user will see is on the GPU (or
 * has no file). The grid is not revealed before this: the exit animation /
 * splash holds its frame instead, so no empty slot is ever shown. */
static bool CoverLoader_VisibleReady(void)
{
    if (coverLoader.count > 0) {
        if (coverLoader.visibleN <= 0) return true;
        for (int k = 0; k < coverLoader.visibleN && k < coverLoader.orderN; k++) {
            int i = coverLoader.order[k];
            if (i >= 0 && i < coverLoader.count && !coverLoader.uploaded[i]) return false;
        }
        return true;
    }
    int count = ActiveGameCount();
    if (count <= 0) return true;
    if (count > MAX_GAMES) count = MAX_GAMES;
    GridLayout g = GetGridLayout();
    CoversRect slots[MAX_GAMES];
    for (int i = 0; i < count; i++) {
        slots[i].x = g.slots[i].x;
        slots[i].y = g.slots[i].y;
        slots[i].width = g.slots[i].width;
        slots[i].height = g.slots[i].height;
    }
    int cursor = GameIdx;
    if (isLaunching && launchingGameIdx >= 0 && launchingGameIdx < count)
        cursor = launchingGameIdx;
    float curY = GridTargetViewportY(&g, cursor, count, viewportY);
    curY = GridClampViewportY(&g, curY, count);
    int vis[MAX_GAMES];
    int vn = Covers_Screen(slots, count, curY, (float)g.screenH, vis, MAX_GAMES);
    for (int k = 0; k < vn; k++) {
        int i = vis[k];
        if (i < 0 || i >= count) continue;
        if (gameBoxarts[i].id != 0) continue;
        const char *rel = ActiveGames()[i].boxartPath;
        const char *path;
        if (!rel || !rel[0]) continue;
        path = GetDataPath(rel);
        if (path && path[0] && FileExists(path) && !DirectoryExists(path)) return false;
    }
    return true;
}

static bool CoverLoader_Poll(void) {
    if (coverLoader.count <= 0) return true;
    if (atomic_load(&coverLoader.gen) != coverLoader.batchGen) return false;
    int visLeft = 0, prefLeft = 0;
    int walkN = coverLoader.orderN > 0 ? coverLoader.orderN : coverLoader.count;
    for (int k = 0; k < walkN; k++) {
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count || coverLoader.uploaded[i]) continue;
        if (k < coverLoader.visibleN) visLeft++;
        else if (k < coverLoader.prefetchN) prefLeft++;
    }
    if (visLeft == 0 && !coverReloadVisibleLogged && coverLoader.visibleN > 0) {
        coverReloadVisibleLogged = true;
        CoverReload_Stamp("reload-visible");
    }
    int budget;
    if (visLeft > 0) budget = visLeft;          /* finish the on-screen block now */
    else if (prefLeft > 0) budget = 12;         /* first and last screens next */
    else budget = 6;                            /* middle, progressively */

    bool done = true;
    for (int k = 0; k < walkN; k++) {
        int i = (coverLoader.orderN > 0) ? coverLoader.order[k] : k;
        if (i < 0 || i >= coverLoader.count) continue;
        if (coverLoader.uploaded[i]) continue;
        if (!atomic_load(&coverLoader.ready[i])) { done = false; continue; }
        if (budget <= 0) { done = false; break; }
        if (atomic_load(&coverLoader.gen) != coverLoader.batchGen) return false;
        {
            int dest = i, n = ActiveGameTotal(), shown = ActiveGameCount(), j;
            char now[COVER_KEY_MAX];
            if (n > MAX_GAMES) n = MAX_GAMES;
            dest = -1;
            for (j = 0; j < n; j++) {
                const GameEntry *g = &ActiveGames()[j];
                Covers_Key(g->title, g->boxartPath, now, sizeof(now));
                if (coverLoader.keys[i][0] && strcmp(now, coverLoader.keys[i]) == 0) {
                    dest = j;
                    break;
                }
            }
            if (dest < 0) dest = i;
            if (dest >= shown) {
                if (coverLoader.images[i].data) UnloadImage(coverLoader.images[i]);
                coverLoader.images[i] = (Image){0};
                coverLoader.uploaded[i] = true;
                budget--;
                continue;
            }
            if (coverLoader.images[i].data) {
                if (gameBoxarts[dest].id != 0) UnloadTexture(gameBoxarts[dest]);
                gameBoxarts[dest] = LoadTextureFromImage(coverLoader.images[i]);
                BoxartMetaRemember(dest, coverLoader.images[i].width, coverLoader.images[i].height);
                Cover_RememberGame(dest, &ActiveGames()[dest]);
                UnloadImage(coverLoader.images[i]);
            }
        }
        coverLoader.images[i] = (Image){0};
        coverLoader.uploaded[i] = true;
        budget--;
    }
    if (done) {
        CoverReload_Stamp("reload-done");
        CoverLoader_Stop();
    }
    return done;
}

#endif
