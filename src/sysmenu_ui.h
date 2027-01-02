/* sysmenu_ui.h - The systems menu (home): status HUD, the dock bar, the power dialog, the card row
 * and DrawSystemMenu. Part of main.c's single translation unit: main.c includes it at this point of
 * the file, after everything it uses. */
#ifndef NSO_SYSMENU_UI_H
#define NSO_SYSMENU_UI_H

static int menuBarFocus = -1;     /* -1 = system cards, else MENU_BAR_DL / _CTL / _PWR */

/* The Updates icon is only in the dock while an update waits (or runs); the others always. */
static bool MenuBar_Shown(int i) { return i != MENU_BAR_DL || Update_Glow() || uaAll; }
static int MenuBar_First(void) { return MenuBar_Shown(MENU_BAR_DL) ? MENU_BAR_DL : MENU_BAR_GET; }
/* The icon's place in the dock, counting only the icons shown. */
static int MenuBar_Slot(int i) { int n = 0; for (int k = 0; k < i; k++) if (MenuBar_Shown(k)) n++; return n; }
static int MenuBar_Count(void) { return MenuBar_Slot(MENU_BAR_ICON_COUNT); }
static int MenuBar_Step(int i, int dir) {
    for (int k = i + dir; k >= 0 && k < MENU_BAR_ICON_COUNT; k += dir) if (MenuBar_Shown(k)) return k;
    return i;
}
static bool powerDialogOpen = false;
static int powerDialogRow = 2;    /* Cancel is the default */

static const Color STATUS_INK     = { 227, 229, 228, 255 };
static const Color STATUS_DIM     = { 129, 131, 130, 255 };
static const Color STATUS_LED_ON  = { 156, 217,  79, 255 };
static const Color STATUS_LED_OFF = { 129, 131, 130, 255 };

static float StatusHudK(float sw, float sh)
{
    float k = sw / 1920.0f;
    float ky = sh / 1080.0f;
    if (ky < k) k = ky;
    if (k < 0.01f) k = 1.0f;
    return k;
}

static void StatusCpUtf8(int cp, char out[5])
{
    if (cp < 0x80) {
        out[0] = (char)cp; out[1] = 0;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = 0;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = 0;
    } else {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        out[4] = 0;
    }
}

static Vector2 StatusMeasureCp(Font font, int cp, float size)
{
    char u[5];
    StatusCpUtf8(cp, u);
    return MeasureTextEx(font, u, size, 0.0f);
}

static float StatusDrawCp(Font font, int cp, float x, float midY, float size, Color c)
{
    Vector2 m = StatusMeasureCp(font, cp, size);
    if (m.x <= 1.0f) return 0.0f;
    DrawTextCodepoint(font, cp, (Vector2){ x, midY - m.y * 0.5f }, size, c);
    return m.x;
}

static float StatusGlyphInkH(Font font, int cp, float size)
{
    int i = GetGlyphIndex(font, cp);
    if (i < 0 || font.recs[i].height <= 0.0f) return 0.0f;
    return font.recs[i].height * (size / (float)font.baseSize);
}

static float StatusGlyphOffY(Font font, int cp, float size)
{
    int i = GetGlyphIndex(font, cp);
    if (i < 0) return 0.0f;
    return (float)font.glyphs[i].offsetY * (size / (float)font.baseSize);
}

/* Draw cp so its ink is the same height as inkH and vertically centred on midY. */
static float StatusDrawCpMatched(Font font, int cp, float x, float midY,
                                 float size, float inkH, Color c)
{
    Vector2 m = StatusMeasureCp(font, cp, size);
    float offY = StatusGlyphOffY(font, cp, size);
    if (m.x <= 1.0f) return 0.0f;
    DrawTextCodepoint(font, cp, (Vector2){ x, midY - offY - inkH * 0.5f }, size, c);
    return m.x;
}

static void StatusDrawText(Font font, const char *s, float x, float midY, float size, Color c)
{
    Vector2 m = MeasureTextEx(font, s, size, 0.0f);
    DrawTextEx(font, s, (Vector2){ x, midY - m.y * 0.5f }, size, 0.0f, c);
}

static int StatusBatteryGlyph(int cap)
{
    if (cap >= 90) return STATUS_NERD_BAT_FULL;
    if (cap >= 65) return STATUS_NERD_BAT_75;
    if (cap >= 40) return STATUS_NERD_BAT_50;
    if (cap >= 15) return STATUS_NERD_BAT_25;
    return STATUS_NERD_BAT_0;
}

static int StatusWifiGlyph(int wifi)
{
    if (wifi == SYSSTATUS_WIFI_ON) return STATUS_NERD_WIFI;
    if (wifi == SYSSTATUS_WIFI_DISCONNECTED) return STATUS_NERD_WIFI_DISC;
    return STATUS_NERD_WIFI_OFF;
}


static void DrawSystemMenuHud(float offsetX, float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    const float fs = 44.0f * k;
    const float midTop = 113.5f * k;
    Font textFont = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    SysStatus st;
    float x, gapTw, gapWp, gapPb, iconWifi, iconBat;
    char percent[8];
    Vector2 timeM, pctM, optM, startM, aM;
    float iconHint, midBot, startX, aX, optX, plusH, aH0, aSize;
    float bodyCx, bodyBot;

    SysStatus_Poll(&st, GetTime());

    /* Top right: time, Wi-Fi, [percent + battery]. Right-aligned to sw-72. */
    timeM = MeasureTextEx(textFont, st.time, fs, 0.0f);
    gapTw = 29.0f * k;
    gapWp = 31.0f * k;
    gapPb = 22.0f * k;
    iconWifi = 32.0f * k;
    iconBat = 36.0f * k;
    x = sw - 72.0f * k;
    if (st.hasBattery && statusNerdLoaded) {
        int bcp = StatusBatteryGlyph(st.capacity);
        Vector2 bm = StatusMeasureCp(statusNerdFont, bcp, iconBat);
        Vector2 boltM = { 0 };
        if (st.charging) boltM = StatusMeasureCp(statusNerdFont, STATUS_NERD_BOLT, iconBat * 0.72f);
        if (st.charging && boltM.x > 1.0f) {
            x -= boltM.x;
            StatusDrawCp(statusNerdFont, STATUS_NERD_BOLT, x, midTop, iconBat * 0.72f, STATUS_INK);
            x -= 6.0f * k;
        }
        x -= bm.x;
        StatusDrawCp(statusNerdFont, bcp, x, midTop, iconBat, STATUS_INK);
        x -= gapPb;
        snprintf(percent, sizeof(percent), "%d%%", st.capacity);
        pctM = MeasureTextEx(textFont, percent, fs, 0.0f);
        x -= pctM.x;
        StatusDrawText(textFont, percent, x, midTop, fs, STATUS_INK);
        x -= gapWp;
    }
    if (statusNerdLoaded) {
        int wcp = StatusWifiGlyph(st.wifi);
        Vector2 wm = StatusMeasureCp(statusNerdFont, wcp, iconWifi);
        Color wc = (st.wifi == SYSSTATUS_WIFI_ON) ? STATUS_INK : STATUS_DIM;
        x -= wm.x;
        StatusDrawCp(statusNerdFont, wcp, x, midTop, iconWifi, wc);
        x -= gapTw;
    }
    StatusDrawText(textFont, st.time, x - timeM.x, midTop, fs, STATUS_INK);

    /* Bottom right: Options   (🅐) Start — no key binds.
     * A is the same 🅐 glyph as the games-menu legend, scaled so its ink
     * height and vertical alignment match nf-fa-circle_plus. */
    midBot = sh - 61.0f * k;
    iconHint = 36.0f * k;
    startM = MeasureTextEx(textFont, "Start", fs, 0.0f);
    optM = MeasureTextEx(textFont, "Options", fs, 0.0f);
    plusH = (statusNerdLoaded
             ? StatusGlyphInkH(statusNerdFont, STATUS_NERD_CIRCLE_PLUS, iconHint)
             : iconHint);
    aH0 = StatusGlyphInkH(textFont, STATUS_A_GLYPH, iconHint);
    aSize = (aH0 > 0.1f && plusH > 0.1f) ? iconHint * (plusH / aH0) : iconHint;
    aM = StatusMeasureCp(textFont, STATUS_A_GLYPH, aSize);
    if (menuBarFocus >= 0) {
        Vector2 okM = MeasureTextEx(textFont, "OK", fs, 0.0f);
        float okX = sw - 97.0f * k - okM.x;
        aX = okX - 15.0f * k - aM.x;
        StatusDrawCpMatched(textFont, STATUS_A_GLYPH, aX, midBot, aSize, plusH, STATUS_INK);
        StatusDrawText(textFont, "OK", okX, midBot, fs, STATUS_INK);
    } else {
        startX = sw - 97.0f * k - startM.x;
        aX = startX - 15.0f * k - aM.x;
        optX = aX - 43.0f * k - optM.x;
        StatusDrawText(textFont, "Options", optX, midBot, fs, STATUS_INK);
        StatusDrawCpMatched(textFont, STATUS_A_GLYPH, aX, midBot, aSize, plusH, STATUS_INK);
        StatusDrawText(textFont, "Start", startX, midBot, fs, STATUS_INK);
    }

    /* Bottom left: one mini pad + its player lights per connected pad, player order (ctl_ui.h). */
    {
        float boxW = 120.0f * k, boxH = 76.0f * k;
        bodyCx = offsetX + 131.5f * k;
        bodyBot = sh - 36.5f * k;
        Ctl_DrawPlayerBar(bodyCx, bodyBot, boxW, boxH, boxW + 28.0f * k, k, 10.0f * k, 12.0f * k, 5.0f * k, MENU_BG);
    }
}




/* Pill under the system cards (Switch-home dock). Sizes are 1:1 at 1920x1080,
 * then scaled slightly down. Width follows the items (slots + equal end pads)
 * and the bar is centred horizontally. Vertically it sits in the middle of the
 * space between the cards and the bottom Options/Start legend, so both gaps match. */
static const Color MENU_BAR_FILL = { 58, 58, 58, 255 };     /* #3a3a3a */
static const Color MENU_BAR_ICON_COL = { 192, 192, 192, 255 }; /* #c0c0c0 */
static const float MENU_BAR_H = 140.0f;
static const float MENU_BAR_ICON = 84.0f;
static const float MENU_BAR_END_PAD = 5.0f;      /* circle edge to bar end, px at 1920 */
static const float MENU_BAR_CIRCLE_GAP = 20.0f;  /* gap between cursor circles, px at 1920 */
static const float MENU_BAR_SCALE = 0.85f;

/* Home motion (Switch 2): the tile ring glides between tiles, the focused tile lifts a little and
 * dips on A, the dock cursor glides between icons and scales in
 * when focus moves down from the row, and the Power dialog zooms in/out. Input never waits on these. */
static const float SYS_RING_GLIDE_SEC = 0.13f;
static const float SYS_FOCUS_LIFT     = 0.0f;     /* focused tile scale: 1 + this */
static const float SYS_PRESS_SEC      = 0.16f;
static const float SYS_PRESS_DIP      = 0.04f;
static const float SYS_NUDGE_SEC      = 0.18f;    /* end-of-row bump: out and back */
static const float SYS_NUDGE_PX       = 10.0f;    /* bump distance, px at 1920 */
static const float SYS_BREATH_SEC     = 1.8f;     /* ring brightness pulse while resting */
static const float HOME_TITLE_SEC     = 0.18f;
static const float HOME_FOCUS_SWAP_SEC = 0.12f;   /* ring <-> dock cursor fade */
static const float POWER_DLG_SEC      = 0.16f;
static const Color SYS_SLOT_EMPTY     = { 38, 38, 38, 255 };   /* the row's empty slots */

static float sysRingI, sysRingFrom, sysRingTo, sysRingT = 1.0f;
static bool sysRingInited;
static float sysFocus[MAX_SYSTEMS];
static float sysPressT = 1.0f;
static float sysNudgeT = 1.0f;
static float sysNudgeDir = 0.0f;
static float sysRowFocusA = 1.0f;     /* 1 = the row has focus (ring + title shown) */
static float barFocusA = 0.0f;        /* 1 = the dock has focus */
static float barCurI, barCurFrom, barCurTo, barCurT = 1.0f;
static int barPrevFocus = -1;
static float barIconF[MENU_BAR_ICON_COUNT];
static float barLabelT = 1.0f;
static float powerDlgA = 0.0f;

static void HomeApproach(float *v, float target, float sec, float dt)
{
    float step = (sec > 0.0f) ? dt / sec : 1.0f;
    if (*v < target) { *v += step; if (*v > target) *v = target; }
    else if (*v > target) { *v -= step; if (*v < target) *v = target; }
}

static void HomeGlide(float *cur, float *from, float *to, float *t, float want, float sec, float dt)
{
    if (want != *to) { *from = *cur; *to = want; *t = 0.0f; }
    if (*t < 1.0f) {
        *t += dt / sec;
        if (*t > 1.0f) *t = 1.0f;
        *cur = *from + (*to - *from) * HomeEaseOut(*t);
    }
}

static void HomeAnim_Press(void) { sysPressT = 0.0f; }

/* End of the row: the selected tile and its ring bump a few px in the pressed direction and come back. */
static void HomeAnim_Nudge(int dir) { sysNudgeDir = (float)dir; sysNudgeT = 0.0f; }

static float SysNudgeX(void)
{
    if (sysNudgeT >= 1.0f) return 0.0f;
    return sysNudgeDir * SYS_NUDGE_PX * sinf(sysNudgeT * 3.14159265f);
}

static void HomeAnim_Update(float dt)
{
    bool row = menuBarFocus < 0;
    if (!sysRingInited) {
        sysRingI = sysRingFrom = sysRingTo = (float)currentSystem;
        sysRingT = 1.0f;
        sysRingInited = true;
    }
    HomeGlide(&sysRingI, &sysRingFrom, &sysRingTo, &sysRingT, (float)currentSystem, SYS_RING_GLIDE_SEC, dt);
    for (int i = 0; i < systemCount; i++)
        HomeApproach(&sysFocus[i], (row && i == currentSystem) ? 1.0f : 0.0f, 0.14f, dt);
    if (sysPressT < 1.0f) { sysPressT += dt / SYS_PRESS_SEC; if (sysPressT > 1.0f) sysPressT = 1.0f; }
    if (sysNudgeT < 1.0f) { sysNudgeT += dt / SYS_NUDGE_SEC; if (sysNudgeT > 1.0f) sysNudgeT = 1.0f; }
    HomeApproach(&sysRowFocusA, row ? 1.0f : 0.0f, HOME_FOCUS_SWAP_SEC, dt);
    HomeApproach(&barFocusA, row ? 0.0f : 1.0f, HOME_FOCUS_SWAP_SEC, dt);
    if (!row) {
        if (barPrevFocus < 0) {   /* coming down from the row: the cursor appears on the icon, no glide */
            barCurI = barCurFrom = barCurTo = (float)MenuBar_Slot(menuBarFocus);
            barCurT = 1.0f;
            barLabelT = 0.0f;
        } else if (barPrevFocus != menuBarFocus) {
            barLabelT = 0.0f;
        }
        HomeGlide(&barCurI, &barCurFrom, &barCurTo, &barCurT, (float)MenuBar_Slot(menuBarFocus), SYS_RING_GLIDE_SEC, dt);
    }
    if (barLabelT < 1.0f) { barLabelT += dt / HOME_TITLE_SEC; if (barLabelT > 1.0f) barLabelT = 1.0f; }
    barPrevFocus = menuBarFocus;
    for (int i = 0; i < MENU_BAR_ICON_COUNT; i++)
        HomeApproach(&barIconF[i], (menuBarFocus == i) ? 1.0f : 0.0f, 0.14f, dt);
    HomeApproach(&powerDlgA, powerDialogOpen ? 1.0f : 0.0f, POWER_DLG_SEC, dt);
}

static float SystemTileScale(int i)
{
    float s;
    if (i < 0 || i >= systemCount) return 1.0f;
    s = 1.0f + SYS_FOCUS_LIFT * HomeEaseOut(sysFocus[i]);
    if (i == currentSystem && sysPressT < 1.0f) s *= 1.0f - SYS_PRESS_DIP * sinf(sysPressT * 3.14159265f);
    return s;
}

static void DrawSystemMenuBar(float offsetX, float sw, float sh, SystemRowLayout L)
{
    const float kHud = StatusHudK(sw, sh);
    const float k = kHud * MENU_BAR_SCALE;
    float margin = MENU_BAR_CURSOR_MARGIN * kHud;
    float endPad = MENU_BAR_END_PAD * kHud;
    float gap = MENU_BAR_CIRCLE_GAP * kHud;
    float bh = MENU_BAR_H * k;
    float diam = fmaxf(1.0f, bh - 2.0f * margin);
    /* Horizontal: 5px end pad (circle edge to bar edge) and 20px gap
     * between the two cursor circles, at 1920x1080. Vertical margin and
     * circle size are unchanged. */
    float span = diam + gap;
    float pad = endPad + diam * 0.5f;
    float bw = diam + 2.0f * endPad + (float)(MenuBar_Count() - 1) * span;
    Font textFont = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    float fs = 44.0f * kHud, midBot = sh - 61.0f * kHud, plusH, textH, legendTop, cardsBot;
    float bx, by, midY, icon, firstCx;
    textH = MeasureTextEx(textFont, "Start", fs, 0.0f).y;
    plusH = statusNerdLoaded
          ? StatusGlyphInkH(statusNerdFont, STATUS_NERD_CIRCLE_PLUS, 36.0f * kHud)
          : 36.0f * kHud;
    legendTop = midBot - fmaxf(textH, plusH) * 0.5f;
    cardsBot = L.y + L.card;
    bx = offsetX + (sw - bw) * 0.5f;
    by = cardsBot + (legendTop - cardsBot - bh) * 0.5f;
    midY = by + bh * 0.5f;
    icon = MENU_BAR_ICON * k;
    firstCx = bx + pad;
    const int cps[MENU_BAR_ICON_COUNT] = { MENU_BAR_DOWNLOAD, MENU_BAR_CLOUD, MENU_BAR_IMAGE, MENU_BAR_CONTROLLERS, MENU_BAR_MUSIC, SB_NERD_GEAR, MENU_BAR_POWER };
    Rectangle bar = { bx, by, bw, bh };

    DrawRectangleRounded(bar, 1.0f, 64, MENU_BAR_FILL);
    if (!menuBarFontLoaded) return;
    {
        float ringW = diam * MENU_BAR_CURSOR_RING + MENU_BAR_CURSOR_RING_ADD * kHud;
        float fa = HomeEaseOut(barFocusA);
        for (int i = 0; i < MENU_BAR_ICON_COUNT; i++) {   /* the halo of a waiting update, under everything */
            float cx = firstCx + (float)MenuBar_Slot(i) * span;
            if (!MenuBar_Shown(i)) continue;
            if (i == MENU_BAR_DL && Update_Glow()) {   /* a soft, slowly breathing halo behind the download icon */
                float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 2.2f);
                for (int g = 6; g >= 1; g--)
                    DrawCircleV((Vector2){ cx, midY }, diam * (0.47f + 0.075f * (float)g * (0.85f + 0.15f * pulse)),
                                Fade(MENU_BAR_LABEL_COL, (0.035f + 0.05f * pulse) * (float)(7 - g) / 6.0f));
            }
        }
        if (fa > 0.001f)   /* the cursor glides between icons and scales in when focus comes down */
            DrawMenuBarCursor((Vector2){ firstCx + barCurI * span, midY }, diam, ringW, 0.86f + 0.14f * fa, fa);
        for (int i = 0; i < MENU_BAR_ICON_COUNT; i++) {
            float cx = firstCx + (float)MenuBar_Slot(i) * span;
            bool sel = (menuBarFocus == i);
            if (!MenuBar_Shown(i)) continue;
            bool glow = (i == MENU_BAR_DL && Update_Glow());
            float f = HomeEaseOut(barIconF[i]);
            float isz = icon * (1.0f + 0.06f * f);
            Color ic = (glow || sel) ? WHITE : MENU_BAR_ICON_COL;
            Vector2 m;
            if (!glow) ic = ColorLerp(MENU_BAR_ICON_COL, WHITE, f);
            m = StatusMeasureCp(menuBarFont, cps[i], isz);
            StatusDrawCp(menuBarFont, cps[i], cx - m.x * 0.5f, midY, isz, ic);
            if (i == MENU_BAR_DL && (Update_Glow() || GetTime() < updFailUntil)) {
                /* the legend above the icon, always on while an update waits (no need to select it) */
                char note[96];
                float nfs = 32.0f * kHud;
                Vector2 nm;
                if (GetTime() < updFailUntil) snprintf(note, sizeof(note), "%s", T(S_UPD_FAILED));
                else if (uaAll || updState == UPD_INSTALLING || updState == UPD_RESTARTING)
                    snprintf(note, sizeof(note), "%s", uaAll && updState != UPD_INSTALLING && updState != UPD_RESTARTING ? T(S_UPD_INSTALLING_ALL) : TextFormat(T(S_UPD_INSTALLING), updTag));
                else snprintf(note, sizeof(note), "%s", T(S_UPD_BADGE));
                nm = MeasureTextEx(textFont, note, nfs, 0.0f);
                {
                    float nx = fmaxf(cx - nm.x * 0.5f, 8.0f * kHud), ny = by - nm.y - 14.0f * kHud;
                    float a = 0.8f + 0.2f * sinf((float)GetTime() * 2.2f);
                    DrawTextEx(textFont, note, (Vector2){ nx, ny }, nfs, 0.0f, Fade(MENU_BAR_LABEL_COL, a));
                }
            }
            if (sel) {   /* the focused icon's name floats under it, fading/rising in on each move */
                const char *lab = i == MENU_BAR_MUS ? "Music" : i == MENU_BAR_SET ? "Settings" : T(i == MENU_BAR_PWR ? S_BAR_SHUTDOWN : i == MENU_BAR_CTL ? S_BAR_CONTROLLERS
                                    : i == MENU_BAR_SHOT ? S_SHOT_TITLE
                                    : i == MENU_BAR_GET ? S_BAR_DOWNLOADS : S_UPD_TITLE);
                float lfs = 36.0f * kHud, u = HomeEaseOut(barLabelT);
                Vector2 lm = MeasureTextEx(textFont, lab, lfs, 0.0f);
                float ly = midY + diam * 0.5f + 10.0f * kHud + (1.0f - u) * 6.0f * kHud;
                float lx = Clamp(cx - lm.x * 0.5f, offsetX + 24.0f * kHud, offsetX + sw - 24.0f * kHud - lm.x);
                DrawTextEx(textFont, lab, (Vector2){ lx, ly }, lfs, 0.0f,
                           Fade(MENU_BAR_LABEL_COL, u * fa));
            }
        }
    }
}

static void DrawPowerDialog(float sw, float sh)
{
    const float k = StatusHudK(sw, sh);
    Font font = (slotFont.texture.id != 0) ? slotFont : GetFontDefault();
    const float a = HomeEaseOut(powerDlgA), z = 0.94f + 0.06f * a;   /* zoom + fade in/out */
    const float fs = 44.0f * k * z, rowH = 72.0f * k * z, pad = 28.0f * k * z;
    const float pw = 560.0f * k * z, ph = pad * 2.0f + rowH * 3.0f;
    float px = (sw - pw) * 0.5f, py = (sh - ph) * 0.5f;
    static const StrId labels[3] = { S_PWR_SHUTDOWN, S_PWR_CLOSE, S_PWR_CANCEL };

    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.45f * a));
    DrawRectangleRounded((Rectangle){ px, py, pw, ph }, 0.12f, 16, Fade(MENU_BG, a));
    for (int i = 0; i < 3; i++) {
        float y = py + pad + rowH * (float)i;
        bool sel = (powerDialogRow == i);
        const char *s = T(labels[i]);
        Vector2 m;
        if (sel) {
            DrawRectangleRounded((Rectangle){ px + pad * 0.4f, y, pw - pad * 0.8f, rowH },
                                 0.35f, 12, Fade(MENU_BAR_FILL, a));
        }
        m = MeasureTextEx(font, s, fs, 0.0f);
        DrawTextEx(font, s, (Vector2){ px + (pw - m.x) * 0.5f, y + (rowH - m.y) * 0.5f },
                   fs, 0.0f, Fade(sel ? WHITE : MENU_BAR_ICON_COL, a));
    }
}

static void Power_ShutDown(void)
{
#ifndef _WIN32
    pid_t pid = fork();
    if (pid == 0) {
        execlp("doas", "doas", "poweroff", (char *)NULL);
        _exit(127);
    }
#endif
}

/* System-card art. 16:9 banners keep the existing square centre crop; wider
 * art (Mega Drive is 2:1) is fitted in full so the logo is not cropped. */
static void DrawSystemCardArt(const PlatformEntry *p, Rectangle dst, float r, Color tint)
{
    float tw, th, side, k;
    Rectangle src;
    if (!p || p->texture.id == 0) return;
    tw = (float)p->texture.width;
    th = (float)p->texture.height;
    if (th < 1.0f || tw < 1.0f) return;
    if (tw * 9.0f > th * 16.0f + 1.0f) {
        float scale = fminf(dst.width / tw, dst.height / th);
        float w = tw * scale, h = th * scale;
        Rectangle d = { dst.x + (dst.width - w) * 0.5f,
                        dst.y + (dst.height - h) * 0.5f, w, h };
        DrawTexturePro(p->texture, (Rectangle){ 0, 0, tw, th }, d,
                       (Vector2){ 0 }, 0.0f, tint);
        return;
    }
    side = th;
    src = (Rectangle){ (tw - side) * 0.5f, 0.0f, side, side };
    k = side / dst.width;
    DrawTexturePro(p->texture,
                   (Rectangle){ src.x, src.y + r * k, side, side - 2.0f * r * k },
                   (Rectangle){ dst.x, dst.y + r, dst.width, dst.height - 2.0f * r },
                   (Vector2){ 0 }, 0.0f, tint);
    DrawTexturePro(p->texture,
                   (Rectangle){ src.x + r * k, src.y, side - 2.0f * r * k, side },
                   (Rectangle){ dst.x + r, dst.y, dst.width - 2.0f * r, dst.height },
                   (Vector2){ 0 }, 0.0f, tint);
}


/* Neutral round avatar: NSO has no user avatar yet. Swap this drawing when one exists. */
static void DrawPlayingAvatar(Vector2 c, float radius)
{
    Color body = { 196, 196, 200, 255 };
    DrawCircleV(c, radius, (Color){ 108, 108, 114, 255 });
    DrawCircleV((Vector2){ c.x, c.y - radius * 0.28f }, radius * 0.30f, body);
    DrawCircleSector((Vector2){ c.x, c.y + radius * 0.62f }, radius * 0.52f, 180.0f, 360.0f, 32, body);
}

static const Color USER_BADGE_DARK = { 18, 18, 18, 255 };

static void DrawUserAvatar(Vector2 c, float radius)
{
    for (int i = 4; i >= 1; i--) {
        float spread = radius * 0.025f * (float)i;
        DrawCircleV((Vector2){ c.x + radius * 0.025f, c.y + radius * 0.035f },
                    radius + spread, (Color){ 0, 0, 0, 10 });
    }
    DrawCircleV(c, radius, WHITE);
    DrawCircleV(c, radius * 0.895f, USER_BADGE_DARK);
    DrawPlayingAvatar(c, radius * 0.755f);
}

/* "Playing" badge on the main-menu tile of the system whose game is parked.
 * Proportions measured from the Switch 2 home: separate avatar and pill,
 * inset from the tile's lower-left corner. */
static void DrawPlayingBadge(Rectangle tile)
{
    Font f = slotFont.texture.id != 0 ? slotFont : GetFontDefault();
    const char *text = "Playing";
    float k = tile.width;
    float d = k * (66.0f / 305.0f), ar = d * 0.5f;
    float margin = k * (17.0f / 305.0f);
    Vector2 ac = { tile.x + margin + ar, tile.y + tile.height - margin - ar };
    float pillH = k * (64.0f / 305.0f);
    float pillL = ac.x + ar + k * (3.0f / 305.0f);
    float pillR = tile.x + tile.width - margin;
    Rectangle pill = { pillL, ac.y - pillH * 0.5f, pillR - pillL, pillH };
    float border = k * (3.0f / 305.0f);

    for (int i = 4; i >= 1; i--) {
        float spread = k * 0.0012f * (float)i;
        DrawRectangleRounded((Rectangle){ pill.x - spread, pill.y - spread + k * 0.002f,
                                           pill.width + 2.0f * spread, pill.height + 2.0f * spread },
                             1.0f, 24, (Color){ 0, 0, 0, 8 });
    }
    DrawRectangleRounded(pill, 1.0f, 32, WHITE);
    DrawRectangleRounded((Rectangle){ pill.x + border, pill.y + border,
                                       pill.width - 2.0f * border, pill.height - 2.0f * border },
                         1.0f, 32, USER_BADGE_DARK);

    float fs = k * (40.0f / 305.0f);
    Vector2 m = MeasureTextEx(f, text, fs, 0.0f);
    if (m.x > pill.width - 4.0f * border) {
        fs *= (pill.width - 4.0f * border) / m.x;
        m = MeasureTextEx(f, text, fs, 0.0f);
    }
    GlyphInfo glyph = GetGlyphInfo(f, 'P');
    Rectangle atlas = GetGlyphAtlasRec(f, 'P');
    float textY = ac.y - (float)(glyph.offsetY + fabsf(atlas.height) * 0.5f) * fs / (float)f.baseSize;
    if (f.texture.id == GetFontDefault().texture.id) textY = ac.y - m.y * 0.5f;
    DrawTextEx(f, text, (Vector2){ pill.x + (pill.width - m.x) * 0.5f, textY }, fs, 0.0f, WHITE);

    DrawUserAvatar(ac, ar);
}

static void DrawSystemMenu(float offsetX) {
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    DrawRectangleRec((Rectangle){ offsetX, 0.0f, sw, sh }, MENU_BG);

    SystemRowLayout L = SystemRow(sw, sh);
    float gap = L.gap, card = L.card, pitch = card + gap;
    float x0 = offsetX + L.x0, y = L.y;
    float r = card * MENU_CARD_ROUNDNESS * 0.5f; /* corner radius in px */

    /* Empty slots fill the rest of the row, as on the Switch 2 home. */
    for (int i = HomeCount(); i < HomeCount() + 16; i++) {
        float x = x0 + (float)i * pitch;
        if (x >= offsetX + sw) break;
        DrawRectangleRounded((Rectangle){ x, y, card, card }, MENU_CARD_ROUNDNESS, 16, SYS_SLOT_EMPTY);
    }
    for (int i = 0; i < HomeCount(); i++) {
        float s = SystemTileScale(i), c = card * s;
        Rectangle dst = { x0 + (float)i * pitch - (c - card) * 0.5f, y - (c - card) * 0.5f, c, c };
        if (i == currentSystem) dst.x += SysNudgeX() * card / SYS_TILE;
        if (dst.x > offsetX + sw || dst.x + c < offsetX) continue;
        DrawSystemTileBody(systems[i].platform, dst, r * s);
        if (live.parked && live.sys == i) DrawPlayingBadge(dst);
    }

    /* The ring glides between tiles (sysRingI) and fades over to the dock cursor when the dock has focus. */
    if (sysRowFocusA > 0.001f && HomeCount() > 0) {
        float gapT, ringT, a = HomeEaseOut(sysRowFocusA), s = SystemTileScale(currentSystem);
        float ringX = x0 + sysRingI * pitch + SysNudgeX() * card / SYS_TILE;
        float breath = 0.70f + 0.30f * (0.5f + 0.5f * sinf((float)GetTime() * 2.0f * 3.14159265f / SYS_BREATH_SEC));
        MenuSelectRingParams(card, &gapT, &ringT);
        DrawMenuSelectRing((Rectangle){ ringX, y, card, card }, r, gapT, ringT, s * (0.97f + 0.03f * a), a * breath);
    }

    DrawSystemMenuBar(offsetX, sw, sh, L);
    DrawSystemMenuHud(offsetX, sw, sh);
    if (powerDialogOpen || powerDlgA > 0.001f) DrawPowerDialog(sw, sh);
    Ctl_DrawSmooth(sw, sh);   /* draws while open and while its close animation runs */
    Downloads_DrawSmooth(sw, sh);
    Album_DrawSmooth(sw, sh);
}

#endif
