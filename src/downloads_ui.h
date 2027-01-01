/* downloads_ui.h - the Downloads screen (the dock's cloud icon), included by main.c after
 * portget_ui.h. Two views in the Switch eShop's style:
 *  - the grid: the Switch 2 eShop's grid, four cards per row (the system's art, under it a dark strip
 *    with a status pill and its title), B Back / A OK;
 *  - a system's page: its title and maker, a big picture with the selection ring and, under it, an
 *    L / R strip of the system's art and the covers of the games it sets up; on the right one red
 *    Download button and, while it runs, its progress.
 * Download (Dl_Start / Downloads_Poll): the system's repository is cloned into a temp folder off the
 * UI thread and copied into systems/<id>/ without replacing anything already there (ROMs, saves,
 * config stay); then every game of the system is set up through the PC ports build (portget_ui.h),
 * one after the other: installed ones are skipped, ones whose ROM is not in their roms/ folder are
 * listed and left out, the rest are built. Each finished game and the whole download end with a
 * floating notification (notify.h). The pure parts are downloads.h. */
#ifndef NSO_DOWNLOADS_UI_H
#define NSO_DOWNLOADS_UI_H

typedef enum { DLJ_IDLE = 0, DLJ_SYSTEM, DLJ_GAMES, DLJ_DONE, DLJ_FAIL } DljPhase;
typedef enum { DLG_WAIT = 0, DLG_BUILDING, DLG_READY, DLG_INSTALLED, DLG_NO_ROM, DLG_FAILED } DlgState;

#define MAX_GAMES_PER_DL PG_MAX
#define DL_COLS 4             /* the grid's cards per row */
#define DL_MAX_SYSTEMS 16

static struct {
    bool detail;              /* the system's page is open (else the grid) */
    int card;                 /* the chosen card: a dl_systems index */
    int thumb;                /* the strip's chosen picture: 0 the system's art, then its games' covers */
    ScreenAnim anim;
    RenderTexture2D rt;
    Texture2D covers[MAX_GAMES_PER_DL];
    int nCovers;
    Texture2D previewArt[DL_MAX_SYSTEMS];
    bool previewTried[DL_MAX_SYSTEMS];
    /* the download */
    DljPhase phase;
    int sys;                  /* dl_systems index of the running / last download */
    pthread_t th;
    atomic_bool finished;
    bool ok, empty;           /* the system step: cloned and copied; its repository had no files */
    char url[512], dest[2112];
    int ports[MAX_GAMES_PER_DL], nPorts, at;
    DlgState games[MAX_GAMES_PER_DL];
} dl;

/* The systems[] entry of a downloadable system, or -1 (not compiled in). */
static int Dl_SysIndex(int d)
{
    for (int s = 0; d >= 0 && d < dl_system_count && s < systemCount; s++)
        if (systems[s].platform && !strcmp(systems[s].platform->id, dl_systems[d].id)) return s;
    return -1;
}

/* The GameEntry for a port (matched by folder, else by module binary so smbr -> smb). */
static const GameEntry *Dl_FindGame(int s, const PortAsset *a)
{
    if (s < 0 || !a) return NULL;
    for (int g = 0; g < *systems[s].gameCount; g++)
        if (systems[s].games[g].dir && !strcmp(systems[s].games[g].dir, a->dir)) return &systems[s].games[g];
    for (int g = 0; g < *systems[s].gameCount; g++)
        if (systems[s].games[g].binary && a->file && !strcmp(systems[s].games[g].binary, a->file))
            return &systems[s].games[g];
    return NULL;
}

/* A port's game title, else its id. */
static const char *Dl_GameTitle(int s, const PortAsset *a)
{
    const GameEntry *e = Dl_FindGame(s, a);
    return e ? e->title : (a ? a->id : "");
}

/* The cover of a port's game (its GameEntry's boxartPath), or NULL. */
static const char *Dl_GameCover(int s, const PortAsset *a)
{
    const GameEntry *e = Dl_FindGame(s, a);
    return e ? e->boxartPath : NULL;
}

/* A cover from disk (NULL path or a missing file: none). */
static Texture2D Dl_LoadCover(const char *rel)
{
    Texture2D t = { 0 };
    if (rel && rel[0] && FileExists(GetDataPath(rel))) t = LoadTexture(GetDataPath(rel));
    if (t.id) SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    return t;
}

static void Dl_CoversUnload(void)
{
    for (int i = 0; i < dl.nCovers; i++)
        if (dl.covers[i].id) UnloadTexture(dl.covers[i]);
    dl.nCovers = 0;
}

/* The covers of the games the system sets up, for the strip. */
static void Dl_CoversLoad(int d)
{
    int s = Dl_SysIndex(d), idx[MAX_GAMES_PER_DL];
    int n = Dl_Ports(dl_systems[d].id, idx, MAX_GAMES_PER_DL);
    Dl_CoversUnload();
    for (int i = 0; i < n; i++) dl.covers[dl.nCovers++] = Dl_LoadCover(Dl_GameCover(s, &port_assets[idx[i]]));
}

static bool Dl_SysInstalled(int d);

static bool Dl_Busy(void) { return dl.phase == DLJ_SYSTEM || dl.phase == DLJ_GAMES; }

/* Bundled Downloads cover art from assets/downloads/<id>.png (or the installed system's texture). */
static Texture2D Dl_SystemTex(int d)
{
    int s = Dl_SysIndex(d);
    if (s >= 0 && systems[s].platform && systems[s].platform->texture.id)
        return systems[s].platform->texture;
    if (d < 0 || d >= dl_system_count || d >= DL_MAX_SYSTEMS) return (Texture2D){ 0 };
    if (!dl.previewArt[d].id && !dl.previewTried[d]) {
        dl.previewTried[d] = true;
        char rel[96];
        snprintf(rel, sizeof(rel), "assets/downloads/%s.png", dl_systems[d].id);
        const char *path = GetDataPath(rel);
        if (FileExists(path)) {
            dl.previewArt[d] = LoadTexture(path);
            if (dl.previewArt[d].id) SetTextureFilter(dl.previewArt[d], TEXTURE_FILTER_BILINEAR);
        }
    }
    return dl.previewArt[d];
}

static void Downloads_Open(void)
{
    dlOpen = true;
    dl.anim.open = true;
    dl.detail = false;
    if (dl.card < 0 || dl.card >= dl_system_count) dl.card = 0;
    SetExitKey(KEY_NULL);   /* Esc is Back here */
}

static void Downloads_Close(void)
{
    dlOpen = false;
    dl.anim.open = false;   /* it slides out while the menu below already takes input */
    dl.detail = false;
    Dl_CoversUnload();
    SetExitKey(KEY_ESCAPE);
}

/* ---- the download ---- */

/* The system step, off the UI thread: a shallow clone into a temp folder, then its files into
 * systems/<id>/ (nothing there replaced). A clone of an empty repository is fine: nothing to copy. */
static void *Dl_SysWorker(void *arg)
{
    (void)arg;
    char tmp[2200] = "", src[2300];
    dl.ok = false;
    dl.empty = false;
    EnsureDirectoryTree("/tmp/nso");
    if (!Pg_Mkdtemp("/tmp/nso", "system.", tmp, sizeof(tmp))) {
        fprintf(stderr, "NSO: no temp folder for %s\n", dl.url);
    } else if (!Pg_Have("git")) {
        fprintf(stderr, "NSO: git is needed to download %s\n", dl.url);
    } else {
        snprintf(src, sizeof(src), "%s/src", tmp);
        char *argv[] = { "git", "clone", "--quiet", "--depth", "1", dl.url, src, NULL };
        if (Pg_Run(argv, NULL, NULL, 2) != 0) fprintf(stderr, "NSO: could not clone %s\n", dl.url);
        else {
            int copied = 0;
            dl.empty = !Dl_HasFiles(src);
            dl.ok = Dl_CopyTree(src, dl.dest, true, &copied);
            if (!dl.ok) fprintf(stderr, "NSO: could not copy %s into %s\n", dl.url, dl.dest);
            else fprintf(stderr, "NSO: %s: %d new file(s) in %s\n", dl.url, copied, dl.dest);
        }
    }
    if (tmp[0]) UpdRmTree(tmp);
    atomic_store(&dl.finished, true);
    return NULL;
}

static void Dl_Start(int d)
{
    if (Dl_Busy() || d < 0 || d >= dl_system_count) return;
    char rel[64];
    snprintf(rel, sizeof(rel), "systems/%s", dl_systems[d].id);
    snprintf(dl.url, sizeof(dl.url), "%s", dl_systems[d].url);
    snprintf(dl.dest, sizeof(dl.dest), "%s", GetDataPath(rel));
    dl.sys = d;
    dl.nPorts = Dl_Ports(dl_systems[d].id, dl.ports, MAX_GAMES_PER_DL);
    dl.at = 0;
    for (int i = 0; i < dl.nPorts; i++) dl.games[i] = DLG_WAIT;
    atomic_store(&dl.finished, false);
    dl.phase = DLJ_SYSTEM;
    if (pthread_create(&dl.th, NULL, Dl_SysWorker, NULL) != 0) {
        fprintf(stderr, "NSO: could not start the %s download\n", dl_systems[d].id);
        dl.phase = DLJ_FAIL;
    }
}

/* A notification with the system's art (kept by the system: not unloaded). */
static void Dl_NotifySystem(const char *text)
{
    int s = Dl_SysIndex(dl.sys);
    Notify_Show(text, s >= 0 ? systems[s].platform->texture : (Texture2D){ 0 }, false);
}

/* The next game: skipped when installed or without its ROM, else its build starts. */
static void Dl_GameStep(int s)
{
    const PortAsset *a = &port_assets[dl.ports[dl.at]];
    DlgState *g = &dl.games[dl.at];
    if (*g == DLG_BUILDING) {   /* PortGet_Poll ends it */
        PgState st = PortGet_State(a);
        if (st == PG_BUSY) return;
        *g = st == PG_FAIL ? DLG_FAILED : DLG_READY;
        if (*g == DLG_READY)
            Notify_Show(TextFormat(T(S_DL_GAME_DONE), Dl_GameTitle(s, a)), Dl_LoadCover(Dl_GameCover(s, a)), true);
        dl.at++;
        return;
    }
    switch (Dl_GameState(a, GetBaseDirectory())) {
    case DL_GAME_READY: *g = DLG_INSTALLED; dl.at++; return;
    case DL_GAME_NO_ROM:
        *g = DLG_NO_ROM;
        fprintf(stderr, "NSO: %s: its ROM is not in %s, left out\n", a->id, a->romDir);
        dl.at++;
        return;
    case DL_GAME_BUILD: break;
    }
    PortGet_Start(a);
    if (PortGet_State(a) == PG_BUSY) *g = DLG_BUILDING;
    else { *g = DLG_FAILED; dl.at++; }
}

/* Once a frame (main loop): moves the download on. */
static void Downloads_Poll(void)
{
    if (dl.phase == DLJ_SYSTEM && atomic_load(&dl.finished)) {
        pthread_join(dl.th, NULL);
        if (!dl.ok) {
            dl.phase = DLJ_FAIL;
            Dl_NotifySystem(TextFormat(T(S_DL_FAILED), dl_systems[dl.sys].title));
            return;
        }
        Systems_Discover();    /* with its files in systems/<id>/ the system is on the home row */
        SysMod_LoadAll();
        PlatformArts_Load();   /* its card art, which was not on disk at boot */
        dl.phase = DLJ_GAMES;
    }
    if (dl.phase != DLJ_GAMES) return;
    int s = Dl_SysIndex(dl.sys);
    if (s >= 0 && dl.at < dl.nPorts) { Dl_GameStep(s); return; }
    dl.phase = DLJ_DONE;
    Dl_NotifySystem(TextFormat(T(S_DL_DONE), dl_systems[dl.sys].title));
}

/* ---- input ---- */

/* L / R on any pad (the strip). */
static int Dl_Shoulder(void)
{
    for (int gp = 0; gp < 4; gp++) {
        if (!IsGamepadAvailable(gp)) continue;
        if (IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_LEFT_TRIGGER_1)) return -1;
        if (IsGamepadButtonPressed(gp, GAMEPAD_BUTTON_RIGHT_TRIGGER_1)) return 1;
    }
    return 0;
}

static void Downloads_Input(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    ok = ok || IsKeyPressed(KEY_ENTER);
    if (dl.detail) {
        int move = (left ? -1 : right ? 1 : 0) + Dl_Shoulder();
        int last = dl.nCovers;   /* 0 = the system's art, then one per game */
        if (back) { dl.detail = false; Dl_CoversUnload(); Sfx_Play(SFX_CLICK); return; }
        if (move && dl.thumb + move >= 0 && dl.thumb + move <= last) { dl.thumb += move; Sfx_Play(SFX_NAVIGATE); }
        if (ok && !Dl_Busy()) { Sfx_Play(SFX_CLICK); Dl_Start(dl.card); }
        return;
    }
    if (back) { Downloads_Close(); Sfx_Play(SFX_CLICK); return; }
    int to = dl.card + (left ? -1 : right ? 1 : 0) + (up ? -DL_COLS : down ? DL_COLS : 0);
    if (to != dl.card && to >= 0 && to < dl_system_count) { dl.card = to; Sfx_Play(SFX_NAVIGATE); }
    if (ok) {
        Sfx_Play(SFX_CLICK);
        dl.detail = true;
        dl.thumb = 0;
        Dl_CoversLoad(dl.card);
    }
}

/* ---- drawing ---- */

static const Color DL_BUTTON = { 230, 64, 64, 255 };   /* the eShop's red button */
static const Color DL_DIM = { 150, 150, 150, 255 };

/* The system's art in r: installed system tile, else its cached preview art fitted in r. */
static void Dl_DrawArt(int d, Rectangle r, float round)
{
    int s = Dl_SysIndex(d);
    const PlatformEntry *p = s >= 0 ? systems[s].platform : NULL;
    if (p && p->texture.id) {
        float side = fminf(r.width, r.height);
        DrawRectangleRounded(r, round, 12, p->bg);
        DrawSystemTileBody(p, (Rectangle){ r.x + (r.width - side) * 0.5f, r.y + (r.height - side) * 0.5f, side, side }, 0.0f);
        return;
    }
    Texture2D t = Dl_SystemTex(d);
    DrawRectangleRounded(r, round, 12, CTL_CARD);
    if (!t.id) return;
    float tw = (float)t.width, th = (float)t.height;
    Rectangle src = { 0, 0, tw, th };
    if (tw * r.height > th * r.width) { src.width = th * r.width / r.height; src.x = (tw - src.width) * 0.5f; }
    else { src.height = tw * r.height / r.width; src.y = (th - src.height) * 0.5f; }
    DrawTexturePro(t, src, r, (Vector2){ 0 }, 0.0f, WHITE);
}

/* A cover fitted in r on the card colour; "?" when it has none (the grid's placeholder). */
static void Dl_DrawCover(Font f, Texture2D t, Rectangle r, float k)
{
    DrawRectangleRounded(r, 0.04f, 8, CTL_CARD);
    if (!t.id) {
        Vector2 m = MeasureTextEx(f, "?", r.height * 0.4f, 0.0f);
        DrawTextEx(f, "?", (Vector2){ r.x + (r.width - m.x) * 0.5f, r.y + (r.height - m.y) * 0.5f }, r.height * 0.4f, 0.0f, DL_DIM);
        return;
    }
    float sc = fminf(r.width / (float)t.width, r.height / (float)t.height), w = (float)t.width * sc, h = (float)t.height * sc;
    (void)k;
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height },
                   (Rectangle){ r.x + (r.width - w) * 0.5f, r.y + (r.height - h) * 0.5f, w, h }, (Vector2){ 0 }, 0.0f, WHITE);
}

static const Color DL_GRID_BG = { 24, 24, 24, 255 };     /* the Switch 2 eShop's #181818 */
static const Color DL_STRIP = { 48, 48, 48, 255 };       /* a card's info strip, #303030 */
static const Color DL_PILL_NEW = { 251, 214, 76, 255 };  /* the yellow "New" pill */
static const Color DL_PILL_DONE = { 146, 222, 128, 255 };
static const Color DL_PILL_INK = { 62, 52, 8, 255 };

/* The card art with its top corners rounded by the image itself: the fragment shader fades the
 * image's alpha outside the corner arcs (anti-aliased), so nothing is painted over it. */
static struct { Shader sh; int sizeLoc, srcLoc, radLoc; bool tried, ok; } dlRound;

static bool Dl_RoundShader(void)
{
    if (dlRound.tried) return dlRound.ok;
    dlRound.tried = true;
    dlRound.sh = LoadShaderFromMemory(NULL,
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "in vec4 fragColor;\n"
        "out vec4 finalColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform vec2 artSize;\n"      /* the art rectangle, logical pixels */
        "uniform vec4 srcRect;\n"      /* the drawn part of the texture, 0..1: x, y, w, h */
        "uniform float cornerRad;\n"
        "void main() {\n"
        "    vec2 uv = (fragTexCoord - srcRect.xy) / srcRect.zw;\n"
        "    vec2 p = uv * artSize;\n"
        "    float a = 1.0;\n"
        "    if (p.y < cornerRad && (p.x < cornerRad || p.x > artSize.x - cornerRad)) {\n"
        "        vec2 c = vec2(p.x < cornerRad ? cornerRad : artSize.x - cornerRad, cornerRad);\n"
        "        float d = length(p - c) - cornerRad;\n"
        "        float e = max(fwidth(d), 0.0001);\n"
        "        a = 1.0 - smoothstep(-0.5 * e, 0.5 * e, d);\n"
        "    }\n"
        "    vec4 t = texture(texture0, fragTexCoord) * fragColor;\n"
        "    finalColor = vec4(t.rgb, t.a * a);\n"
        "}\n");
    dlRound.ok = dlRound.sh.id > 0;
    if (dlRound.ok) {
        dlRound.sizeLoc = GetShaderLocation(dlRound.sh, "artSize");
        dlRound.srcLoc = GetShaderLocation(dlRound.sh, "srcRect");
        dlRound.radLoc = GetShaderLocation(dlRound.sh, "cornerRad");
    }
    return dlRound.ok;
}

/* The system's art covering r (cropped to r's aspect, centred); rad > 0 rounds its top corners
 * (the image's own alpha, via Dl_RoundShader). Nothing is drawn behind it. */
static void Dl_DrawArtFill(int d, Rectangle r, float rad)
{
    Texture2D t = Dl_SystemTex(d);
    if (!t.id) {
        DrawRectangleRec(r, CTL_CARD);
        return;
    }
    float tw = (float)t.width, th = (float)t.height;
    Rectangle src = { 0, 0, tw, th };
    if (tw * r.height > th * r.width) { src.width = th * r.width / r.height; src.x = (tw - src.width) * 0.5f; }
    else { src.height = tw * r.height / r.width; src.y = (th - src.height) * 0.5f; }
    bool rounded = rad > 0.0f && Dl_RoundShader();
    if (rounded) {
        float size[2] = { r.width, r.height };
        float sr[4] = { src.x / tw, src.y / th, src.width / tw, src.height / th };
        BeginShaderMode(dlRound.sh);
        SetShaderValue(dlRound.sh, dlRound.sizeLoc, size, SHADER_UNIFORM_VEC2);
        SetShaderValue(dlRound.sh, dlRound.srcLoc, sr, SHADER_UNIFORM_VEC4);
        SetShaderValue(dlRound.sh, dlRound.radLoc, &rad, SHADER_UNIFORM_FLOAT);
    }
    DrawTexturePro(t, src, r, (Vector2){ 0 }, 0.0f, WHITE);
    if (rounded) EndShaderMode();
}

/* One eShop card: the system's art on top, the #303030 strip below with the status pill (yellow
 * New, green Installed) and the system's title, centred together. */
static void Dl_DrawCard(Font f, int d, Rectangle c, float k)
{
    float rad = 10.0f * k;
    float ih = c.height * 260.0f / 340.0f, sy = c.y + ih, sh2 = c.height - ih;
    bool inst = Dl_SysInstalled(d);
    {   /* the strip, its bottom corners rounded; its top runs under the art, so that edge is straight */
        Rectangle st = { c.x, sy - rad, c.width, sh2 + rad };
        DrawRectangleRounded(st, 2.0f * rad / fminf(st.width, st.height), 12, DL_STRIP);
    }
    Dl_DrawArtFill(d, (Rectangle){ c.x, c.y, c.width, ih }, rad);

    const char *pill = inst ? T(S_DL_INSTALLED) : T(S_DL_NEW);
    float pfs = 24.0f * k, lfs = 31.0f * k, pad = 9.0f * k, ph = 31.0f * k, gap = 12.0f * k;
    float pw = MeasureTextEx(f, pill, pfs, 0.0f).x + pad * 2.0f;
    float avail = c.width - pw - gap - 40.0f * k;
    while (lfs > 20.0f * k && MeasureTextEx(f, dl_systems[d].title, lfs, 0.0f).x > avail) lfs -= 1.0f * k;
    const char *label = Ctl_Fit(f, dl_systems[d].title, lfs, avail);
    float lw = MeasureTextEx(f, label, lfs, 0.0f).x;
    float x = c.x + (c.width - pw - gap - lw) * 0.5f, mid = sy + sh2 * 0.5f;
    DrawRectangleRounded((Rectangle){ x, mid - ph * 0.5f, pw, ph }, 0.22f, 8, inst ? DL_PILL_DONE : DL_PILL_NEW);
    float tw = MeasureTextEx(f, pill, pfs, 0.0f).x;
    StatusDrawText(f, pill, x + (pw - tw) * 0.5f, mid, pfs, DL_PILL_INK);
    StatusDrawText(f, label, x + pw + gap, mid, lfs, WHITE);
}

/* BeginScissorMode takes framebuffer pixels; Screen_DrawSmooth draws into a 2x RenderTexture. */
static void Dl_BeginScissor(float x, float y, float w, float h, float sw, float sh)
{
    float sx = sw > 0.0f ? (float)GetRenderWidth() / sw : 1.0f;
    float sy = sh > 0.0f ? (float)GetRenderHeight() / sh : 1.0f;
    BeginScissorMode((int)floorf(x * sx), (int)floorf(y * sy), (int)ceilf(w * sx), (int)ceilf(h * sy));
}

static void Dl_DrawGrid(Font f, float sw, float sh, float k)
{
    float left = 136.0f * k, gap = 16.0f * k, top = 44.0f * k, pitch = 348.0f * k;
    float cw = (sw - left * 2.0f - gap * (float)(DL_COLS - 1)) / (float)DL_COLS, ch = 340.0f * k;
    float bottom = sh - 124.0f * k;
    int rows = (dl_system_count + DL_COLS - 1) / DL_COLS, row = dl.card / DL_COLS;
    float view = bottom - top, content = (float)rows * pitch - (pitch - ch);
    float maxScroll = fmaxf(0.0f, content - view);
    float scroll = Clamp(top + (float)row * pitch + ch + 14.0f * k - bottom, 0.0f, maxScroll);
    if (row == 0) scroll = 0.0f;
    DrawRectangle(0, 0, (int)sw, (int)sh, DL_GRID_BG);
    float ringPad = 16.0f * k;
    Dl_BeginScissor(0.0f, top - ringPad, sw, (bottom - top) + ringPad * 2.0f, sw, sh);
    for (int d = 0; d < dl_system_count; d++) {
        Rectangle c = { left + (float)(d % DL_COLS) * (cw + gap), top + (float)(d / DL_COLS) * pitch - scroll, cw, ch };
        if (c.y + ch < top || c.y > bottom) continue;
        Dl_DrawCard(f, d, c, k);
        if (d == dl.card) Ctl_DrawRing(c, 10.0f * k, k, 1.0f);
    }
    EndScissorMode();
    if (maxScroll > 0.0f) {   /* the thin rounded scrollbar on the right edge */
        float bw = 6.0f * k, bh = view * view / content, by = top + (view - bh) * scroll / maxScroll;
        DrawRectangleRounded((Rectangle){ sw - 26.0f * k, by, bw, bh }, 1.0f, 8, (Color){ 106, 106, 106, 255 });
    }
    Screen_DrawBackOk(f, sw, sh, k, true);
}

/* One line of the progress list: a game and how it went. */
static const char *Dl_GameNote(DlgState g)
{
    switch (g) {
    case DLG_BUILDING: return T(S_DL_G_BUILDING);
    case DLG_READY: return T(S_DL_G_READY);
    case DLG_INSTALLED: return T(S_DL_G_INSTALLED);
    case DLG_NO_ROM: return T(S_DL_G_NO_ROM);
    case DLG_FAILED: return T(S_DL_G_FAILED);
    default: return T(S_DL_G_WAIT);
    }
}

static void Dl_DrawProgress(Font f, int s, float x, float y, float w, float k)
{
    const char *head;
    int done = dl.phase == DLJ_SYSTEM ? 0 : 1 + dl.at, total = 1 + dl.nPorts;
    if (dl.phase == DLJ_SYSTEM) head = T(S_DL_ST_SYSTEM);
    else if (dl.phase == DLJ_GAMES && dl.at < dl.nPorts)
        head = TextFormat(T(S_DL_ST_GAME), Dl_GameTitle(s, &port_assets[dl.ports[dl.at]]));
    else if (dl.phase == DLJ_FAIL) head = TextFormat(T(S_DL_FAILED), dl_systems[dl.sys].title);
    else head = TextFormat(T(S_DL_DONE), dl_systems[dl.sys].title);
    StatusDrawText(f, Ctl_Fit(f, head, 34.0f * k, w), x, y, 34.0f * k, WHITE);
    y += 44.0f * k;
    {   /* the bar: steps done of the system + its games; a moving segment while the system clones */
        float bar = 10.0f * k, frac = Clamp((float)done / (float)total, 0.0f, 1.0f);
        DrawRectangleRounded((Rectangle){ x, y, w, bar }, 1.0f, 8, CTL_CARD);
        if (dl.phase == DLJ_SYSTEM) {
            float t = (float)fmod(GetTime() * 0.6, 1.0), seg = w * 0.25f;
            DrawRectangleRounded((Rectangle){ x + (w - seg) * t, y, seg, bar }, 1.0f, 8, MENU_BAR_LABEL_COL);
        } else if (frac > 0.0f) {
            DrawRectangleRounded((Rectangle){ x, y, fmaxf(bar, w * frac), bar }, 1.0f, 8, MENU_BAR_LABEL_COL);
        }
        y += 52.0f * k;
    }
    if (dl.phase != DLJ_SYSTEM && dl.empty) {
        StatusDrawText(f, Ctl_Fit(f, T(S_DL_EMPTY), 28.0f * k, w), x, y, 28.0f * k, DL_DIM);
        y += 48.0f * k;
    }
    for (int i = 0; i < dl.nPorts && dl.phase != DLJ_SYSTEM; i++, y += 50.0f * k) {
        const char *note = Dl_GameNote(dl.games[i]);
        float nw = MeasureTextEx(f, note, 30.0f * k, 0.0f).x;
        Color nc = dl.games[i] == DLG_NO_ROM || dl.games[i] == DLG_FAILED ? (Color){ 240, 120, 110, 255 }
                 : dl.games[i] == DLG_WAIT ? DL_DIM : MENU_BAR_LABEL_COL;
        StatusDrawText(f, Ctl_Fit(f, Dl_GameTitle(s, &port_assets[dl.ports[i]]), 30.0f * k, w - nw - 24.0f * k), x, y, 30.0f * k, STATUS_INK);
        StatusDrawText(f, note, x + w - nw, y, 30.0f * k, nc);
    }
}

static void Dl_DrawDetail(Font f, float sw, float sh, float k)
{
    int d = dl.card, s = Dl_SysIndex(d);
    float left = 72.0f * k, heroW = 1100.0f * k, heroH = heroW * 9.0f / 16.0f, heroY = 180.0f * k;
    float rx = left + heroW + 80.0f * k, rw = sw - rx - 72.0f * k;
    Rectangle hero = { left, heroY, heroW, heroH };
    StatusDrawText(f, Ctl_Fit(f, dl_systems[d].title, 52.0f * k, heroW), left, 76.0f * k, 52.0f * k, WHITE);
    StatusDrawText(f, dl_systems[d].maker, left, 132.0f * k, 28.0f * k, DL_DIM);
    if (dl.thumb == 0) Dl_DrawArt(d, hero, 0.03f);
    else Dl_DrawCover(f, dl.covers[dl.thumb - 1], hero, k);
    Ctl_DrawRing(hero, 14.0f * k, k, 1.0f);
    {   /* the strip: constrained inside the hero column width; scrolls & clips when wider than heroW */
        int n = 1 + dl.nCovers;
        float tw = 150.0f * k, thh = tw * 9.0f / 16.0f, tg = 14.0f * k, y = heroY + heroH + 34.0f * k;
        float bs = 40.0f * k, by = y + (thh - bs) * 0.5f, capGap = 16.0f * k;
        float clipX = left + bs + capGap, clipW = heroW - 2.0f * (bs + capGap);
        float stripW = (float)n * tw + (float)(n - 1) * tg;
        float x0, lx, rxCap;
        if (stripW <= clipW) {
            x0 = clipX + (clipW - stripW) * 0.5f;
            lx = x0 - capGap - bs;
            rxCap = x0 + stripW + capGap;
        } else {
            float selCenter = (float)dl.thumb * (tw + tg) + tw * 0.5f;
            float scroll = Clamp(selCenter - clipW * 0.5f, 0.0f, stripW - clipW);
            x0 = clipX - scroll;
            lx = left;
            rxCap = left + heroW - bs;
        }
        float pad = 4.0f * k;
        Dl_BeginScissor(clipX - pad, y - pad, clipW + pad * 2.0f, thh + pad * 2.0f, sw, sh);
        for (int i = 0; i < n; i++) {
            Rectangle r = { x0 + (float)i * (tw + tg), y, tw, thh };
            if (r.x + tw < clipX - pad || r.x > clipX + clipW + pad) continue;
            if (i == 0) Dl_DrawArt(d, r, 0.06f);
            else Dl_DrawCover(f, dl.covers[i - 1], r, k);
            if (i == dl.thumb) DrawRectangleRoundedLinesEx(r, 0.06f, 8, 3.0f * k, WHITE);
            else DrawRectangleRec(r, Fade(MENU_BG, 0.35f));
        }
        EndScissorMode();
        for (int side = 0; side < 2; side++) {   /* the L / R key caps */
            const char *cap = side ? "R" : "L";
            float bx = side ? rxCap : lx;
            Vector2 m = MeasureTextEx(f, cap, 28.0f * k, 0.0f);
            DrawRectangleRoundedLinesEx((Rectangle){ bx, by, bs, bs }, 0.2f, 8, 2.0f * k, STATUS_INK);
            DrawTextEx(f, cap, (Vector2){ bx + (bs - m.x) * 0.5f, by + (bs - m.y) * 0.5f }, 28.0f * k, 0.0f, STATUS_INK);
        }
    }
    {   /* the Download button; dimmed while a download runs */
        Rectangle b = { rx, heroY, rw, 104.0f * k };
        Vector2 m = MeasureTextEx(f, T(S_DL_DOWNLOAD), 40.0f * k, 0.0f);
        DrawRectangleRounded(b, 0.22f, 12, Dl_Busy() ? Fade(DL_BUTTON, 0.45f) : DL_BUTTON);
        DrawTextEx(f, T(S_DL_DOWNLOAD), (Vector2){ b.x + (b.width - m.x) * 0.5f, b.y + (b.height - m.y) * 0.5f },
                   40.0f * k, 0.0f, Dl_Busy() ? Fade(WHITE, 0.6f) : WHITE);
    }
    if (dl.phase != DLJ_IDLE && dl.sys == d) Dl_DrawProgress(f, s, rx, heroY + 170.0f * k, rw, k);
    Screen_DrawBackOk(f, sw, sh, k, !Dl_Busy());
}

static void Downloads_Draw(float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    DrawRectangle(0, 0, (int)sw, (int)sh, MENU_BG);
    if (dl.detail) Dl_DrawDetail(f, sw, sh, k);
    else Dl_DrawGrid(f, sw, sh, k);
}

static void Downloads_DrawSmooth(float sw, float sh)
{
    Screen_DrawSmooth(&dl.anim, dlOpen, &dl.rt, Downloads_Draw, sw, sh);
}



/* ---- Update all (the dock's Updates icon): every installed system gets its repository's current
 * files (systems/<id>/, the user's roms/, config/ and saves/ left alone), then every installed game
 * of those systems is built again from its repository's current source. The system step runs off the
 * UI thread; the game builds are the portget_ui.h jobs, one after the other. NSO's own update
 * (selfupdate.h) follows once these are done. ---- */
typedef enum { UA_IDLE = 0, UA_SYSTEMS, UA_GAMES, UA_DONE } UaPhase;
static struct {
    UaPhase phase;
    pthread_t th;
    atomic_bool finished;
    bool ok;
    int ports[PG_MAX], nPorts, at;
    bool started;             /* the build of ports[at] was started */
    bool failed;
} ua;

static bool UpdateAll_Busy(void) { return ua.phase == UA_SYSTEMS || ua.phase == UA_GAMES; }

static bool Dl_SysInstalled(int d)
{
    return Dl_IsInstalled(GetBaseDirectory(), dl_systems[d].id);
}
static void *Ua_SysWorker(void *arg)
{
    (void)arg;
    ua.ok = true;
    for (int d = 0; d < dl_system_count; d++) {
        char tmp[2200] = "", src[2300], dest[2112], rel[64];
        if (!Dl_SysInstalled(d)) continue;
        snprintf(rel, sizeof(rel), "systems/%s", dl_systems[d].id);
        snprintf(dest, sizeof(dest), "%s", GetDataPath(rel));
        EnsureDirectoryTree("/tmp/nso");
        if (!Pg_Mkdtemp("/tmp/nso", "update.", tmp, sizeof(tmp))) { ua.ok = false; continue; }
        snprintf(src, sizeof(src), "%s/src", tmp);
        char *argv[] = { "git", "clone", "--quiet", "--depth", "1", (char *)dl_systems[d].url, src, NULL };
        if (!Pg_Have("git") || Pg_Run(argv, NULL, NULL, 2) != 0) {
            fprintf(stderr, "NSO: could not download the %s update from %s\n", dl_systems[d].id, dl_systems[d].url);
            ua.ok = false;
        } else if (Dl_HasFiles(src) && !Dl_CopyUpdate(src, dest)) {
            fprintf(stderr, "NSO: could not update %s\n", dest);
            ua.ok = false;
        }
        UpdRmTree(tmp);
    }
    atomic_store(&ua.finished, true);
    return NULL;
}

static void UpdateAll_Start(void)
{
    if (UpdateAll_Busy() || Dl_Busy()) return;
    ua.nPorts = 0;
    ua.at = 0;
    ua.started = false;
    ua.failed = false;
    for (int d = 0; d < dl_system_count; d++) {
        int idx[PG_MAX], n;
        if (!Dl_SysInstalled(d)) continue;
        n = Dl_Ports(dl_systems[d].id, idx, PG_MAX);
        for (int i = 0; i < n && ua.nPorts < PG_MAX; i++)
            if (Dl_GameState(&port_assets[idx[i]], GetBaseDirectory()) == DL_GAME_READY) ua.ports[ua.nPorts++] = idx[i];
    }
    atomic_store(&ua.finished, false);
    ua.phase = UA_SYSTEMS;
    if (pthread_create(&ua.th, NULL, Ua_SysWorker, NULL) != 0) {
        fprintf(stderr, "NSO: could not start the update\n");
        ua.phase = UA_DONE;
        ua.failed = true;
    }
}

/* Once a frame (main loop), after PortGet_Poll. */
static void UpdateAll_Poll(void)
{
    if (ua.phase == UA_SYSTEMS && atomic_load(&ua.finished)) {
        pthread_join(ua.th, NULL);
        if (!ua.ok) ua.failed = true;
        ua.phase = UA_GAMES;
    }
    if (ua.phase != UA_GAMES) return;
    if (ua.at < ua.nPorts) {
        const PortAsset *a = &port_assets[ua.ports[ua.at]];
        if (!ua.started) {
            PortGet_StartEx(a, true);
            if (PortGet_State(a) == PG_BUSY) { ua.started = true; return; }
            ua.failed = true;   /* could not start (no ROM, no thread) */
        } else {
            PgState st = PortGet_State(a);
            if (st == PG_BUSY) return;
            if (st == PG_FAIL) ua.failed = true;
        }
        ua.at++;
        ua.started = false;
        return;
    }
    ua.phase = UA_DONE;
}

/* The Updates icon was pressed: the installed systems and games first, then NSO itself when its
 * update can be installed here (a release build). */

static void UpdateAll_Begin(void)
{
    if (uaAll || UpdateAll_Busy()) return;
    uaAll = true;
    UpdateAll_Start();
    if (!UpdateAll_Busy()) ua.failed = true;
}

static void UpdateAll_Finish(void)
{
    if (!uaAll || UpdateAll_Busy()) return;
    uaAll = false;
    ua.phase = UA_IDLE;
    if (updState == UPD_AVAILABLE && Update_Install()) return;   /* NSO restarts into the new version */
    if (ua.failed || (updState == UPD_AVAILABLE && Update_CanInstall())) {
        updFailUntil = GetTime() + 5.0;
        Notify_Show(T(S_UPD_FAILED_ALL), (Texture2D){ 0 }, false);
    } else {
        Notify_Show(T(S_UPD_ALL_DONE), (Texture2D){ 0 }, false);
    }
}
#endif
