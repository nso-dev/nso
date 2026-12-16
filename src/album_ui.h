/* album_ui.h - the Screenshots album (the dock's nf-fa-image icon, right of Downloads), in the
 * Nintendo Switch Album's style: the title with its icon at the top left, "Newest First | All (N)" at
 * the top right, thin divider lines under the header and above the bottom bar, a 5-column grid of
 * thumbnails with the glowing selection ring on the focused one and a scrollbar on the right, and
 * the shared bottom bar (B Back / A OK, upd_ui.h). A opens the focused screenshot full screen, B
 * goes back to the grid, B again closes the album. There is no left icon column.
 * Capture (F12 while a game runs): the frame NSO shows is saved with raylib
 * (LoadImageFromScreen, or the X screen copy Home uses when a hosted game's own window is on top)
 * as systems/<sys>/games/<id>/screenshots/<YYYYmmdd-HHMMSS>.png, with a notification.
 * The album lists every game's screenshots, newest first (by modification time). Thumbnails are
 * loaded lazily as they come on screen, cached, and unloaded when the album closes.
 * Included by main.c after downloads_ui.h. */
#ifndef NSO_ALBUM_UI_H
#define NSO_ALBUM_UI_H

#define ALBUM_COLS 5
#define ALBUM_MAX 2048
#define ALBUM_THUMB_W 640

typedef struct {
    char path[2304];
    long long mtime;
    Texture2D thumb;     /* id 0: not loaded yet */
    bool failed;         /* could not be loaded: not tried again */
} AlbumShot;

static struct {
    AlbumShot shots[ALBUM_MAX];
    int n;
    int sel;             /* focused tile */
    int top;             /* first visible row */
    bool full;           /* the focused screenshot is shown full screen */
    Texture2D fullTex;
    ScreenAnim anim;
    RenderTexture2D rt;
} album;


/* ---- listing ---- */

static int Album_CmpNewest(const void *a, const void *b)
{
    const AlbumShot *x = a, *y = b;
    if (x->mtime != y->mtime) return x->mtime < y->mtime ? 1 : -1;
    return strcmp(y->path, x->path);
}

static void Album_AddDir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    for (struct dirent *de = readdir(d); de && album.n < ALBUM_MAX; de = readdir(d)) {
        size_t len = strlen(de->d_name);
        struct stat st;
        AlbumShot *s = &album.shots[album.n];
        if (len < 5 || strcasecmp(de->d_name + len - 4, ".png") != 0) continue;
        if (snprintf(s->path, sizeof(s->path), "%s/%s", dir, de->d_name) >= (int)sizeof(s->path)) continue;
        if (stat(s->path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        s->mtime = (long long)st.st_mtime;
        s->thumb = (Texture2D){ 0 };
        s->failed = false;
        album.n++;
    }
    closedir(d);
}

/* Every systems/<sys>/games/<id>/screenshots/ folder. */
static void Album_Scan(void)
{
    DIR *sys = opendir(GetDataPath("systems"));
    album.n = 0;
    if (!sys) return;
    for (struct dirent *se = readdir(sys); se; se = readdir(sys)) {
        char games[2200], sysrel[300];
        DIR *gd;
        if (snprintf(sysrel, sizeof(sysrel), "systems/%s", se->d_name) >= (int)sizeof(sysrel)) continue;
        if (se->d_name[0] == '.') continue;
        if (snprintf(games, sizeof(games), "%s/games", GetDataPath(sysrel)) >= (int)sizeof(games)) continue;
        gd = opendir(games);
        if (!gd) continue;
        for (struct dirent *ge = readdir(gd); ge; ge = readdir(gd)) {
            char shots[2300];
            if (ge->d_name[0] == '.') continue;
            if (snprintf(shots, sizeof(shots), "%s/%s/screenshots", games, ge->d_name) < (int)sizeof(shots)) Album_AddDir(shots);
        }
        closedir(gd);
    }
    closedir(sys);
    qsort(album.shots, (size_t)album.n, sizeof(album.shots[0]), Album_CmpNewest);
}

static void Album_UnloadTextures(void)
{
    for (int i = 0; i < album.n; i++) {
        if (album.shots[i].thumb.id) UnloadTexture(album.shots[i].thumb);
        album.shots[i].thumb = (Texture2D){ 0 };
    }
    if (album.fullTex.id) UnloadTexture(album.fullTex);
    album.fullTex = (Texture2D){ 0 };
}

/* The thumbnail of shot i, loaded (and shrunk) the first time it is drawn. */
static Texture2D Album_Thumb(int i)
{
    AlbumShot *s = &album.shots[i];
    if (!s->thumb.id && !s->failed) {
        Image img = LoadImage(s->path);
        if (img.data) {
            if (img.width > ALBUM_THUMB_W)
                ImageResize(&img, ALBUM_THUMB_W, (int)((long long)img.height * ALBUM_THUMB_W / img.width));
            s->thumb = LoadTextureFromImage(img);
            UnloadImage(img);
            if (s->thumb.id) SetTextureFilter(s->thumb, TEXTURE_FILTER_BILINEAR);
        }
        if (!s->thumb.id) s->failed = true;
    }
    return s->thumb;
}

/* ---- open / close ---- */

static void Album_Open(void)
{
    Album_UnloadTextures();
    Album_Scan();
    albumOpen = true;
    album.anim.open = true;
    album.sel = 0;
    album.top = 0;
    album.full = false;
    SetExitKey(KEY_NULL);   /* Esc is Back here */
}

static void Album_Close(void)
{
    albumOpen = false;
    album.anim.open = false;   /* it slides out while the menu below already takes input */
    album.full = false;
    Album_UnloadTextures();
    SetExitKey(KEY_ESCAPE);
}

static void Album_FullUnload(void)
{
    if (album.fullTex.id) UnloadTexture(album.fullTex);
    album.fullTex = (Texture2D){ 0 };
    album.full = false;
}

/* ---- input ---- */

static void Album_Input(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    ok = ok || IsKeyPressed(KEY_ENTER);
    if (album.full) {
        int move = (left || up) ? -1 : (right || down) ? 1 : 0;
        if (back || ok) { Album_FullUnload(); Sfx_Play(SFX_CLICK); return; }
        if (move && album.sel + move >= 0 && album.sel + move < album.n) {   /* browse full screen */
            album.sel += move;
            if (album.fullTex.id) UnloadTexture(album.fullTex);
            album.fullTex = (Texture2D){ 0 };
            Sfx_Play(SFX_NAVIGATE);
        }
        return;
    }
    if (back) { Album_Close(); Sfx_Play(SFX_CLICK); return; }
    if (album.n == 0) return;
    int to = album.sel + (left ? -1 : right ? 1 : 0) + (up ? -ALBUM_COLS : down ? ALBUM_COLS : 0);
    if (down && to >= album.n && album.sel / ALBUM_COLS < (album.n - 1) / ALBUM_COLS) to = album.n - 1;   /* last, shorter row */
    if (to != album.sel && to >= 0 && to < album.n) { album.sel = to; Sfx_Play(SFX_NAVIGATE); }
    if (ok) {
        album.full = true;
        Sfx_Play(SFX_CLICK);
    }
}

/* ---- drawing ---- */

static const Color ALBUM_DIM = { 170, 170, 170, 255 };

static void Album_DrawHeader(Font f, float sw, float k, float left)
{
    float x = left, midY = 96.0f * k;
    const char *sort = T(S_SHOT_NEWEST), *all = TextFormat(T(S_SHOT_ALL_N), album.n);
    if (menuBarFontLoaded) x += StatusDrawCp(menuBarFont, MENU_BAR_IMAGE, x, midY, 64.0f * k, WHITE) + 24.0f * k;
    StatusDrawText(f, T(S_SHOT_TITLE), x, midY, 52.0f * k, WHITE);
    x = sw - left;
    x -= MeasureTextEx(f, all, 40.0f * k, 0.0f).x;
    StatusDrawText(f, all, x, midY, 40.0f * k, WHITE);
    x -= 22.0f * k;
    DrawLineEx((Vector2){ x, midY - 22.0f * k }, (Vector2){ x, midY + 22.0f * k }, 2.0f * k, ALBUM_DIM);
    x -= 22.0f * k + MeasureTextEx(f, sort, 40.0f * k, 0.0f).x;
    StatusDrawText(f, sort, x, midY, 40.0f * k, ALBUM_DIM);
    DrawLineEx((Vector2){ left * 0.5f, 160.0f * k }, (Vector2){ sw - left * 0.5f, 160.0f * k }, 2.0f * k, CTL_LINE);
}

/* A picture fitted (whole) inside r. */
static void Album_DrawFit(Texture2D t, Rectangle r)
{
    if (!t.id || t.width <= 0 || t.height <= 0) return;
    float sc = fminf(r.width / (float)t.width, r.height / (float)t.height);
    float w = (float)t.width * sc, h = (float)t.height * sc;
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height },
                   (Rectangle){ r.x + (r.width - w) * 0.5f, r.y + (r.height - h) * 0.5f, w, h }, (Vector2){ 0 }, 0.0f, WHITE);
}

static void Album_DrawGrid(Font f, float sw, float sh, float k)
{
    float left = 96.0f * k, gap = 24.0f * k, top = 196.0f * k;
    float right = sw - left - 24.0f * k;
    float cw = (right - left - gap * (float)(ALBUM_COLS - 1)) / (float)ALBUM_COLS, ch = cw * 9.0f / 16.0f;
    float bottom = sh - 140.0f * k;
    int rows = (album.n + ALBUM_COLS - 1) / ALBUM_COLS;
    int visRows = (int)((bottom - top + gap) / (ch + gap));
    int selRow = album.sel / ALBUM_COLS;
    if (visRows < 1) visRows = 1;
    if (selRow < album.top) album.top = selRow;
    if (selRow >= album.top + visRows) album.top = selRow - visRows + 1;
    if (album.top > rows - visRows) album.top = rows - visRows;
    if (album.top < 0) album.top = 0;

    for (int i = album.top * ALBUM_COLS; i < album.n && i < (album.top + visRows + 1) * ALBUM_COLS; i++) {
        Rectangle c = { left + (float)(i % ALBUM_COLS) * (cw + gap),
                        top + (float)(i / ALBUM_COLS - album.top) * (ch + gap), cw, ch };
        if (c.y > bottom) break;
        DrawRectangleRec(c, BLACK);
        Album_DrawFit(Album_Thumb(i), c);
    }
    if (album.n == 0) {
        Vector2 m = MeasureTextEx(f, T(S_SHOT_NONE), 44.0f * k, 0.0f);
        StatusDrawText(f, T(S_SHOT_NONE), (sw - m.x) * 0.5f, (top + bottom) * 0.5f, 44.0f * k, ALBUM_DIM);
    }
    if (album.n > 0 && album.sel < album.n) {   /* the ring, over the covers */
        Rectangle c = { left + (float)(album.sel % ALBUM_COLS) * (cw + gap),
                        top + (float)(selRow - album.top) * (ch + gap), cw, ch };
        Ctl_DrawRing(c, 4.0f * k, k, 1.0f);
    }
    /* rows (and the ring) scrolled under the header or the bottom bar are covered */
    DrawRectangle(0, 0, (int)sw, (int)(top - 16.0f * k), MENU_BG);
    DrawRectangle(0, (int)(bottom + 16.0f * k), (int)sw, (int)(sh - bottom), MENU_BG);
    if (rows > visRows) {   /* the scrollbar on the right */
        float tx = sw - left * 0.5f - 4.0f * k, th = bottom - top;
        float kh = fmaxf(40.0f * k, th * (float)visRows / (float)rows);
        float ky = top + (th - kh) * (float)album.top / (float)(rows - visRows);
        DrawRectangleRounded((Rectangle){ tx, top, 6.0f * k, th }, 1.0f, 6, (Color){ 70, 70, 70, 255 });
        DrawRectangleRounded((Rectangle){ tx, ky, 6.0f * k, kh }, 1.0f, 6, (Color){ 200, 200, 200, 255 });
    }
    Album_DrawHeader(f, sw, k, left);
    Screen_DrawBackOk(f, sw, sh, k, album.n > 0);
}

static void Album_DrawFull(float sw, float sh)
{
    if (!album.fullTex.id && album.sel >= 0 && album.sel < album.n) {
        album.fullTex = LoadTexture(album.shots[album.sel].path);
        if (album.fullTex.id) SetTextureFilter(album.fullTex, TEXTURE_FILTER_BILINEAR);
    }
    DrawRectangle(0, 0, (int)sw, (int)sh, BLACK);
    Album_DrawFit(album.fullTex, (Rectangle){ 0, 0, sw, sh });
}

static void Album_Draw(float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    if (album.full) { Album_DrawFull(sw, sh); return; }
    DrawRectangle(0, 0, (int)sw, (int)sh, MENU_BG);
    Album_DrawGrid(f, sw, sh, k);
}

static void Album_DrawSmooth(float sw, float sh)
{
    Screen_DrawSmooth(&album.anim, albumOpen, &album.rt, Album_Draw, sw, sh);
}

/* ---- capture ---- */

static bool rlShotDrop;
static bool shotPending;
static char shotPath[2400];

/* F12 while a game runs (called once a frame). The frame is saved just before it is shown. */
static void Album_CaptureInput(void)
{
    bool inGame = (currentState == EMBED && !Embed_IsParked() && !Embed_IsLeaving()) || Live_Busy();
    if (!inGame || !IsKeyPressed(KEY_F12)) return;
    const GameEntry *g = (launchingGameIdx >= 0 && launchingGameIdx < ActiveGameCount())
        ? &ActiveGames()[launchingGameIdx] : NULL;
    if (!g || !g->dir || !g->dir[0]) return;
    char dir[2300];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(dir, sizeof(dir), "%s/screenshots", GetDataPath(g->dir));
    EnsureDirectoryTree(dir);
    for (int n = 0; n < 100; n++) {   /* a second shot in the same second gets -2, -3, ... */
        if (n == 0) snprintf(shotPath, sizeof(shotPath), "%s/%04d%02d%02d-%02d%02d%02d.png", dir,
                             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        else snprintf(shotPath, sizeof(shotPath), "%s/%04d%02d%02d-%02d%02d%02d-%d.png", dir,
                      tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, n + 1);
        if (!FileExists(shotPath)) break;
    }
    shotPending = true;
}

/* Before EndDrawing of a drawn frame: saves the pending capture and shows the notification. */
static void Album_CaptureFrame(void)
{
    if (!shotPending) return;
    shotPending = false;
    Image img = { 0 };
    rlDrawRenderBatchActive();
    img = Screen_CaptureImage();   /* raylib's LoadImageFromScreen, or the hosted game's window */
    if (!img.data || !ExportImage(img, shotPath)) {
        fprintf(stderr, "NSO: could not save the screenshot %s\n", shotPath);
        if (img.data) UnloadImage(img);
        return;
    }
    fprintf(stderr, "NSO: screenshot saved to %s\n", shotPath);
    rlShotDrop = true;   /* raylib's own F12 copy is written at the end of this frame */
    Image small = ImageCopy(img);
    UnloadImage(img);
    Texture2D t = { 0 };
    if (small.data) {
        if (small.width > 320) ImageResize(&small, 320, (int)((long long)small.height * 320 / small.width));
        t = LoadTextureFromImage(small);
        UnloadImage(small);
    }
    Notify_Show(T(S_SHOT_SAVED), t, true);
    Sfx_Play(SFX_CLICK);
}

/* Once a frame, before EndDrawing: removes the screenshotNNN.png that raylib's built-in F12 capture
 * wrote at the end of the previous frame (after our own save). */
static void Album_CaptureCleanup(void)
{
    static int rlShot = -1;
    char cwdShot[64];
    if (rlShot < 0) for (rlShot = 0; FileExists(TextFormat("screenshot%03i.png", rlShot)); rlShot++) {}
    if (!rlShotDrop) return;
    rlShotDrop = false;
    snprintf(cwdShot, sizeof(cwdShot), "screenshot%03i.png", rlShot);
    if (FileExists(cwdShot) && remove(cwdShot) == 0) rlShot++;
}

#endif
