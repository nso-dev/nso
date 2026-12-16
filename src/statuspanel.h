/* statuspanel.h - Statistics overlay (grid S key). Included by main.c
 * after the X Details card and drawn on the same card frame (Details_DrawFrame):
 * same fade, dimming, colors and text style. Shows the Statistics tab under its
 * tab label. B or S closes it. */
#ifndef NSO_STATUSPANEL_H
#define NSO_STATUSPANEL_H

#define STATUS_IMPLEMENTATION
#include "status.h"

/* Must fit a full catalog (the NES wiki list is well over 1024). */
#define STATUS_MAX_ROWS MAX_GAMES

/* Statistics categories: the StatusType ones plus PC Ports, the ports NSO gets ready itself
 * (portget.h) once installed; one not installed yet counts as Not available. */
#define STATUS_CAT_PORTS ST_COUNT
#define STATUS_CAT_COUNT (ST_COUNT + 1)

typedef struct {
    const GameEntry *game;
    int type;   /* StatusType or STATUS_CAT_PORTS */
    bool playable;
} StatusRow;

static StatusRow statusRows[STATUS_MAX_ROWS];
static int statusRowCount = 0, statusTop = 0;
static int statusCounts[STATUS_CAT_COUNT], statusTotal = 0, statusPlayable = 0;
static const char *statusSystemName = "";

/* Release builds only run emulated games, so the Statistics tab hides the
 * Recompilation and Native source port counts (and those games' rows). The
 * code stays; build without NSO_RELEASE, or with -DNSO_SHOW_ALL_SYSTEMS, to
 * see everything. */
#if defined(NSO_RELEASE) && !defined(NSO_SHOW_ALL_SYSTEMS)
#define STATUS_TYPE_SHOWN(t) ((t) != ST_RECOMP && (t) != ST_NATIVE)
#else
#define STATUS_TYPE_SHOWN(t) 1
#endif
/* Categories this system lists: PC Ports only when the system has one. Set by Status_Open. */
static bool statusCatShown[STATUS_CAT_COUNT];
static int Status_ShownTypes(void) {
    int n = 0;
    for (int t = 0; t < STATUS_CAT_COUNT; t++) if (statusCatShown[t]) n++;
    return n;
}

static const Color statusColors[STATUS_CAT_COUNT] = {
    { 66, 133, 244, 255 },    /* recompilation: blue */
    { 52, 168, 83, 255 },     /* native source port: green */
    { 245, 150, 40, 255 },    /* not available: orange */
    { 0, 172, 193, 255 },     /* PC Ports: cyan */
};

static const char *Status_TypeName(int t) {
    if (t == STATUS_CAT_PORTS) return T(S_TAB_PORTS);
    static const char *const en[ST_COUNT] = { "Recompilation", "Native source port", "Not available" };
    static const char *const pt[ST_COUNT] = { "Recompilação", "Port nativo (código-fonte)", "Indisponível" };
    return (Lang_Get() == LANG_PT ? pt : en)[t];
}

static const char *Status_Word(int id) {
    static const char *const en[] = { "Port status", "status", "Playable", "Not playable",
                                      "%d (%d%% of total)", "    \xF0\x9F\x85\x91 Back   " };
    static const char *const pt[] = { "Status dos ports", "status", "Jogável", "Não jogável",
                                      "%d (%d%% do total)", "    \xF0\x9F\x85\x91 Voltar   " };
    return (Lang_Get() == LANG_PT ? pt : en)[id];
}

static void Status_Open(void) {
    statusRowCount = 0;
    statusTotal = statusPlayable = 0;
    statusTop = 0;
    memset(statusCounts, 0, sizeof(statusCounts));
    const System *sys = ActiveSystem();
    statusSystemName = sys->platform->name ? sys->platform->name : "";
    for (int t = 0; t < ST_COUNT; t++) statusCatShown[t] = STATUS_TYPE_SHOWN(t);
    statusCatShown[STATUS_CAT_PORTS] = false;
    for (int i = 0; i < *sys->gameCount && statusRowCount < STATUS_MAX_ROWS; i++) {
        const GameEntry *g = &sys->games[i];
        const PortAsset *pa = PortGet_ForModule(g->dir, g->binary);
        int gt = Status_Classify(g);
        if (pa) {   /* installed: PC Ports; not yet: Not available */
            statusCatShown[STATUS_CAT_PORTS] = true;
            gt = PortGet_Ready(pa) ? STATUS_CAT_PORTS : ST_NONE;
        }
        if (gt != STATUS_CAT_PORTS && !STATUS_TYPE_SHOWN(gt)) continue;
        StatusRow *r = &statusRows[statusRowCount++];
        r->game = g;
        r->type = gt;
        r->playable = GameIsLaunchable(g);
        statusCounts[r->type]++;
        statusTotal++;
        if (r->playable) statusPlayable++;
    }
    if (verReady[currentSystem]) {
        const GameEntry *extra[MAX_GAMES];
        int nExtra = Version_UnmatchedCatalog(currentSystem, extra, MAX_GAMES);
        for (int i = 0; i < nExtra && statusRowCount < STATUS_MAX_ROWS; i++) {
            const GameEntry *g = extra[i];
            /* These titles are not on disk; classify as Not available even if
             * the catalog row carries a path from the built-in list. */
            if (!STATUS_TYPE_SHOWN(ST_NONE)) continue;
            StatusRow *r = &statusRows[statusRowCount++];
            r->game = g;
            r->type = ST_NONE;
            r->playable = false;
            statusCounts[r->type]++;
            statusTotal++;
            if (r->playable) statusPlayable++;
        }
    }
    statusOpen = true;
    InfoBar_Request(INFO_BAR_STATUS);
}

static void Status_Close(void) {
    statusOpen = false;
    InfoBar_Request(INFO_BAR_MOSAIC);
}

static void Status_Update(float dt) {
    float target = statusOpen ? 1.0f : 0.0f;
    float step = dt * 1000.0f / DETAILS_FADE_DELTA_MS
               * (statusOpen ? DETAILS_FADE_IN_STEP : DETAILS_FADE_OUT_STEP);
    if (statusT < target) statusT = fminf(statusT + step, target);
    else if (statusT > target) statusT = fmaxf(statusT - step, target);
}

/* Room taken by the tab bar at the top of the card. */
static float Status_TabH(float sh) { return sh * 0.058f; }
static float Status_ContentOff(float sh) { return sh * 0.012f + Status_TabH(sh) + sh * 0.010f; }

/* Card height: 36px shorter than the Details card at 1920x1080, scaled. */
static float Status_CardHeight(float sh) {
    return roundf(sh * 0.905f) - roundf(36.0f * sh / 1080.0f);
}

/* Rows that fit the list column; shared by the input and the draw code. */
static int Status_Visible(void) {
    float sh = (float)GetScreenHeight();
    float top = sh * 0.047f + Status_ContentOff(sh);
    float bot = sh * 0.047f + Status_CardHeight(sh) - sh * 0.018f;
    int n = (int)((bot - top) / (sh * 0.046f));
    return n < 1 ? 1 : n;
}

static const char *Status_LegendText(void) {
    return T(S_STATUS_LEGEND);
}

static void Status_HandleInput(bool gpUp, bool gpDown, bool gpBack,
                               bool gpConfirm, bool gpLeft, bool gpRight) {
    (void)gpConfirm; (void)gpLeft; (void)gpRight;   /* one tab: no switching */
    bool back = IsKeyPressed(KEY_B) || gpBack;
    bool up = IsKeyPressed(KEY_UP) || IsKeyPressedRepeat(KEY_UP) || gpUp;
    bool down = IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN) || gpDown;
    if (!statusOpen) return;   /* sliding out */

    if (back) {
        Status_Close();
        return;
    }
    int vis = Status_Visible(), maxTop = statusRowCount > vis ? statusRowCount - vis : 0;
    int d = 0;
    if (down) d = 1;
    if (up) d = -1;
    if (IsKeyPressed(KEY_PAGE_DOWN) || IsKeyPressedRepeat(KEY_PAGE_DOWN)) d = vis - 1;
    if (IsKeyPressed(KEY_PAGE_UP) || IsKeyPressedRepeat(KEY_PAGE_UP)) d = -(vis - 1);
    if (IsKeyPressed(KEY_HOME)) d = -statusRowCount;
    if (IsKeyPressed(KEY_END)) d = statusRowCount;
    float wheel = GetMouseWheelMove();
    if (wheel != 0.0f) d -= (int)(wheel * 3.0f);
    statusTop += d;
    if (statusTop < 0) statusTop = 0;
    if (statusTop > maxTop) statusTop = maxTop;
}

static void Status_Bold(Font font, const char *text, Vector2 pos, float size, Color c) {
    DrawTextEx(font, text, pos, size, 2.0f, c);
    DrawTextEx(font, text, (Vector2){ pos.x + 1.2f, pos.y }, size, 2.0f, c);
}

/* Text ending at x. */
static void Status_TextR(Font font, const char *text, float x, float y, float size, float maxW, Color c) {
    float s = size;
    while (s > size * 0.6f && MeasureTextEx(font, text, s, 2.0f).x > maxW) s -= 1.0f;
    DrawTextEx(font, text, (Vector2){ x - MeasureTextEx(font, text, s, 2.0f).x, y }, s, 2.0f, c);
}

static void Status_DrawTabs(Font font, Rectangle card, float lw, float a, Color ink, Color line) {
    float sh = (float)GetScreenHeight();
    float tabH = Status_TabH(sh);
    float y = card.y + sh * 0.012f;
    float inset = sh * 0.01f;
    float x0 = card.x + lw + inset;
    float barW = card.width - lw - 2.0f * inset;
    float ts = sh * 0.024f;
    const char *lab = T(S_TAB_STATS);
    float tw = MeasureTextEx(font, lab, ts, 1.0f).x;
    float tx = x0 + (barW - tw) * 0.5f;
    DrawTextEx(font, lab, (Vector2){ tx, y + (tabH - ts) * 0.45f }, ts, 1.0f, Fade(ink, a));
    float uw = fminf(tw + sh * 0.016f, barW * 0.72f);
    DrawRectangleRec((Rectangle){ x0 + (barW - uw) * 0.5f, y + tabH - sh * 0.004f,
                                  uw, sh * 0.0035f }, Fade(ink, a));
    DrawLineEx((Vector2){ x0, y + tabH },
               (Vector2){ x0 + barW, y + tabH },
               1.0f, Fade(line, a));
}

static void Status_DrawStats(Font font, Rectangle card, float lw, float rad, float a,
                             Color ink, Color meta, Color light, Color track, Color line, Color inner) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float content = Status_ContentOff(sh);
    float lx = card.x + lw * 0.07f, lcw = lw * 0.86f;
    char heading[96];
    if (statusSystemName[0])
#if defined(NSO_RELEASE) && !defined(NSO_SHOW_ALL_SYSTEMS)
        snprintf(heading, sizeof(heading), "%s %s", statusSystemName, T(S_TAB_STATS));   /* "NES Port status" is about source ports */
#else
        snprintf(heading, sizeof(heading), "%s %s", statusSystemName, Status_Word(0));
#endif
    else
        snprintf(heading, sizeof(heading), "%s", Status_Word(0));
    Details_Text(font, heading, (Vector2){ lx, card.y + content }, sh * 0.030f, lcw, Fade(meta, a));
    float py = card.y + content + sh * 0.055f, pad = lcw * 0.055f;
    float legendRow = sh * 0.062f;
    Rectangle pc = { lx, py, lcw, sh * 0.19f + legendRow * Status_ShownTypes() };
    DrawRectangleRounded(pc, 2.0f * rad / pc.height * 2.0f, 12, Fade(inner, a));

    float ix = pc.x + pad, iw = pc.width - 2.0f * pad, y = pc.y + sh * 0.025f;
    int pct = Status_Percent(statusPlayable, statusTotal);
    char big[16], rest[48];
    snprintf(big, sizeof(big), "%d%%", pct);
    snprintf(rest, sizeof(rest), " %s", Status_Word(1));
    float bs = sh * 0.052f, ss = sh * 0.026f;
    Status_Bold(font, big, (Vector2){ ix, y }, bs, Fade(ink, a));
    float bw = MeasureTextEx(font, big, bs, 2.0f).x;
    DrawTextEx(font, rest, (Vector2){ ix + bw, y + bs - ss * 1.15f }, ss, 2.0f, Fade(light, a));

    float by = y + bs + sh * 0.035f, bh = sh * 0.022f, gap = sh * 0.004f;
    Rectangle tr = { ix, by, iw, bh };
    DrawRectangleRounded(tr, 1.0f, 12, Fade(track, a));
    int used = 0;
    for (int t = 0; t < STATUS_CAT_COUNT; t++) if (statusCounts[t] > 0) used++;
    float room = iw - gap * (float)(used > 0 ? used - 1 : 0), x = ix;
    for (int t = 0; t < STATUS_CAT_COUNT; t++) {
        if (statusCounts[t] <= 0 || statusTotal <= 0) continue;
        float w = room * (float)statusCounts[t] / (float)statusTotal;
        DrawRectangleRounded((Rectangle){ x, by, w, bh }, 1.0f, 12, Fade(statusColors[t], a));
        x += w + gap;
    }

    float ly = by + bh + sh * 0.025f, ds = sh * 0.011f, ts = sh * 0.023f;
    int shownN = Status_ShownTypes(), shownI = 0;
    for (int t = 0; t < STATUS_CAT_COUNT; t++) {
        if (!statusCatShown[t]) continue;
        float ry = ly + legendRow * (float)shownI, cy = ry + legendRow * 0.5f;
        DrawCircleV((Vector2){ ix + ds, cy }, ds, Fade(statusColors[t], a));
        float nx = ix + ds * 3.0f;
        char cnt[48];
        snprintf(cnt, sizeof(cnt), Status_Word(4), statusCounts[t], Status_Percent(statusCounts[t], statusTotal));
        Status_TextR(font, cnt, ix + iw, cy - ts * 0.5f, ts, iw * 0.5f, Fade(light, a));
        float cw = MeasureTextEx(font, cnt, ts, 2.0f).x;
        Details_Text(font, Status_TypeName(t), (Vector2){ nx, cy - ts * 0.5f }, ts,
                     iw - ds * 3.0f - cw - 12.0f, Fade(ink, a));
        shownI++;
        if (shownI < shownN)
            DrawLineEx((Vector2){ nx, ry + legendRow }, (Vector2){ ix + iw, ry + legendRow }, 1.0f, Fade(line, a));
    }

    float rx = card.x + lw + sw * 0.025f, rr = card.x + card.width - sw * 0.025f;
    float rowH = sh * 0.046f, top = card.y + content, fs = sh * 0.026f;
    int vis = Status_Visible();
    float typeX = rx + (rr - rx) * 0.60f;
    for (int k = 0; k < vis && statusTop + k < statusRowCount; k++) {
        const StatusRow *r = &statusRows[statusTop + k];
        float ry = top + rowH * (float)k, ty = ry + (rowH - fs) * 0.5f;
        DrawCircleV((Vector2){ rx + fs * 0.4f, ry + rowH * 0.5f }, fs * 0.3f, Fade(statusColors[r->type], a));
        Details_Text(font, r->game->title, (Vector2){ rx + fs * 1.1f, ty }, fs, typeX - rx - fs * 1.5f, Fade(ink, a));
        Details_Text(font, Status_TypeName(r->type), (Vector2){ typeX, ty }, fs * 0.9f, rr - typeX - sw * 0.1f, Fade(meta, a));
        Status_TextR(font, Status_Word(r->playable ? 2 : 3), rr, ty, fs * 0.9f, sw * 0.095f,
                     Fade(r->playable ? statusColors[ST_NATIVE] : light, a));
        if (k < vis - 1)
            DrawLineEx((Vector2){ rx + fs * 1.1f, ry + rowH }, (Vector2){ rr, ry + rowH }, 1.0f, Fade(line, a * 0.7f));
    }
}

static void Status_Draw(Font font) {
    if (statusT <= 0.0f) return;
    float a = statusT;
    const Color ink = { 44, 49, 50, 255 }, meta = { 92, 97, 98, 255 };
    const Color light = { 128, 134, 136, 255 }, track = { 214, 220, 222, 255 };
    const Color line = { 214, 220, 222, 255 }, inner = { 250, 252, 252, 255 };
    Rectangle card;
    float lw, rad;
    Details_DrawFrameH(a, &card, &lw, &rad, Status_CardHeight((float)GetScreenHeight()));
    Status_DrawTabs(font, card, lw, a, ink, line);
    Status_DrawStats(font, card, lw, rad, a, ink, meta, light, track, line, inner);

    InfoBar_Draw(font);
}

#endif /* NSO_STATUSPANEL_H */