/* padgame_ui.h - Suspend Menu > Controller: the running NES game's own map (Mednafen NES games, SMBR) on the
 * Switch Online remap screen. A dark translucent overlay over the paused game, no separator: a top bar
 * ("Button to Change" + a small controller, the prompt centred), the white line-art NES controller of padui.h in
 * the middle, and thin white elbow leader lines from each button to bordered action rows (D-pad on the left,
 * B / A / Start / Select on the right). Each row shows the game's action (padmap.h PadMap_Legend, else the
 * button's name) and a badge with what it is bound to; the focused row is solid white with dark text.
 *
 * Up / Down / Left / Right move the focus; A asks for one button (padui.h's capture: a key or a pad button,
 * Esc or ten idle seconds cancel, holding it 0.9 s keeps the old one); X unbinds it (Do Not Set Button, saved
 * as "none": it does not fall back to the system's map); Y on A or B toggles Turbo (a Mednafen game only: its
 * nes.game.<slug>.turbo_a / turbo_b, a TURBO tag on the row; Mednafen's rapid_a / rapid_b); holding ZR (Left Shift) drops the game's keys
 * (nes.game.<slug>.map.*, turbo), so it follows the NES map again; B goes back to the Suspend Menu. Every change is
 * saved to nso.cfg at once. Included by main.c after padui.h. */
#ifndef NSO_PADGAME_UI_H
#define NSO_PADGAME_UI_H

/* The rows: left column (D-pad) then right column, top to bottom, ordered so no leader lines cross. Each
 * names its button and the point its line ends on, in DrawNesController's reference units (entered from
 * above in the top boxes, from below in the bottom ones). */
static const struct { int btn; float ax, ay; } PADGAME_ROW[8] = {
    { NES_BTN_UP, 131.0f, 219.0f }, { NES_BTN_LEFT, 104.0f, 239.0f },
    { NES_BTN_DOWN, 131.0f, 287.0f }, { NES_BTN_RIGHT, 158.0f, 267.0f },
    { NES_BTN_B, 308.5f, 250.0f }, { NES_BTN_A, 352.5f, 250.0f },
    { NES_BTN_START, 251.0f, 276.0f }, { NES_BTN_SELECT, 206.5f, 276.0f },
};
static int padGameSel = 0;

static void PadGame_Input(bool up, bool down, bool left, bool right, bool ok, bool back) {
    JsPad_Update();
    if (padListen) { PadUi_ListenPoll(); return; }
    if (back) { Sfx_Play(SFX_SIDE_BACK); PadUi_Close(); return; }
    int col = padGameSel / 4, row = padGameSel % 4, was = padGameSel;
    if (up && row > 0) row--;
    if (down && row < 3) row++;
    if (left) col = 0;
    if (right) col = 1;
    padGameSel = col * 4 + row;
    if (padGameSel != was) Sfx_Play(SFX_MENU_TICK);
    padFocus = PADGAME_ROW[padGameSel].btn;
    if (ok) {
        Sfx_Play(SFX_CLICK);
        PadUi_ListenBegin();   /* reads nothing until A is released */
        padStep = padFocus;
        padOne = true;
        return;
    }
    if (IsKeyPressed(KEY_X) || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X))) {
        Sfx_Play(SFX_CLICK);
        PadMap_Unbind(&PADCUR.b[padFocus]);
        Pad_SaveMap();
    }
    /* Turbo needs a binding to fire: on an unbound button it would only leave the game with no A / B at all. */
    int slot = gamePadTurbo ? PadMap_TurboSlot(padSys, padFocus) : -1;
    if (slot >= 0 && PadMap_Unbound(&PADCUR.b[padFocus])) {
        if (PADCUR.turbo[slot]) { PADCUR.turbo[slot] = false; Pad_SaveTurbo(); }
        slot = -1;
    }
    if (slot >= 0 && (IsKeyPressed(KEY_Y) || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y)))) {
        Sfx_Play(SFX_CLICK);
        PADCUR.turbo[slot] = !PADCUR.turbo[slot];
        Pad_SaveTurbo();
    }
    PadUi_ResetTick();
}

/* What a button is bound to: the pad button's Nintendo label, else the key, else "-" (Do Not Set). */
static const char *PadGame_BindText(const PadBind *b) {
    const PadBtnInfo *pi = PadMap_PadInfo(b->pad);
    const PadKeyInfo *ki = PadMap_KeyInfo(b->key);
    if (pi) return pi->label;
    if (ki) return ki->name;
    return b->jsKind != PAD_JS_NONE ? "Pad" : "-";
}

/* One bordered box of n rows (first row centre y0, row height rh); the badge sits on the controller side. */
static void PadGame_Box(Font font, float x, float w, float y0, float rh, int first, int n, bool left, float fs, float a,
                        const char *slug) {
    const Color dark = { 24, 24, 28, 255 };
    float th = fmaxf(1.0f, roundf(rh / 70.0f)), pad = rh * 0.22f;
    Rectangle box = { x, roundf(y0 - rh * 0.5f), w, roundf(rh * (float)n) };
    for (int i = 0; i < n; i++) {
        int r = first + i, btn = PADGAME_ROW[r].btn;
        bool cur = r == padGameSel;
        Rectangle row = { box.x, box.y + rh * (float)i, w, rh };
        DrawRectangleRec(row, cur ? Fade(WHITE, a) : Fade(BLACK, 0.6f * a));
        if (i) DrawRectangleRec((Rectangle){ row.x + pad, row.y, w - 2.0f * pad, th }, Fade(WHITE, 0.45f * a));
        Color ink = Fade(cur ? dark : WHITE, a);
        const char *act = PadMap_Legend("nes", slug, btn);
        if (!act) act = T(PadUi_Label(btn));
        const char *bind = PadGame_BindText(&PADCUR.b[btn]);
        float bs = fs * 0.8f;
        Vector2 bm = MeasureTextEx(font, bind, bs, 1.0f);
        float bw = fmaxf(bm.x + pad, rh * 0.62f), bh = rh * 0.62f, cy = row.y + rh * 0.5f;
        Rectangle badge = { left ? row.x + w - pad - bw : row.x + pad, cy - bh * 0.5f, bw, bh };
        DrawRectangleRounded(badge, 0.5f, 12, Fade(cur ? dark : WHITE, a));
        DrawTextEx(font, bind, (Vector2){ roundf(badge.x + (bw - bm.x) * 0.5f), roundf(cy - bm.y * 0.5f) }, bs, 1.0f,
                   Fade(cur ? WHITE : dark, a));
        float room = w - bw - 3.0f * pad, s = fs;
        int slot = gamePadTurbo ? PadMap_TurboSlot(&PADSYS_NES, btn) : -1;
        if (slot >= 0 && PADCUR.turbo[slot]) {   /* TURBO tag on the row's far side */
            const char *tag = T(S_PG_TURBO);
            float ts = fs * 0.5f;
            Vector2 tm = MeasureTextEx(font, tag, ts, 1.0f);
            Rectangle tr = { 0, cy - bh * 0.4f, tm.x + pad, bh * 0.8f };
            tr.x = left ? row.x + pad : row.x + w - pad - tr.width;
            DrawRectangleRoundedLinesEx(tr, 0.5f, 12, fmaxf(1.0f, th), ink);
            DrawTextEx(font, tag, (Vector2){ roundf(tr.x + (tr.width - tm.x) * 0.5f), roundf(cy - tm.y * 0.5f) }, ts, 1.0f, ink);
            room -= tr.width + pad;
        }
        Vector2 m = MeasureTextEx(font, act, s, 1.0f);
        if (m.x > room) { s *= room / m.x; m = MeasureTextEx(font, act, s, 1.0f); }
        float tx = left ? badge.x - pad - m.x : badge.x + bw + pad;
        DrawTextEx(font, act, (Vector2){ roundf(tx), roundf(cy - m.y * 0.5f) }, s, 1.0f, ink);
    }
    DrawRectangleLinesEx(box, th, Fade(WHITE, a));
}

static void PadGame_Draw(Font font, float a) {
    if (!padOpen || !padPrefix || a <= 0.0f) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight(), k = sh / 1080.0f;
    const char *slug = padPrefix + strlen("nes.game.");
    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.45f * a));

    /* top bar */
    float barH = roundf(sh * 0.10f), fs = roundf(38.0f * k);
    DrawRectangle(0, 0, (int)sw, (int)barH, Fade(BLACK, 0.6f * a));
    {
        bool none[NES_BTN_COUNT] = { false };
        float iw = 96.0f * k, ix = roundf(sw * 0.03f), is = iw / 340.0f;
        DrawNesController(ix - is, roundf(barH * 0.5f - 74.0f * is) - is, iw, none, Fade(WHITE, a));
        Vector2 m = MeasureTextEx(font, T(S_PG_TITLE), fs, 1.0f);
        DrawTextEx(font, T(S_PG_TITLE), (Vector2){ ix + iw + 18.0f * k, roundf((barH - m.y) * 0.5f) }, fs, 1.0f, Fade(WHITE, a));
        const char *prompt = T(padListen ? S_PG_PRESS : S_PG_SELECT);
        m = MeasureTextEx(font, prompt, fs, 1.0f);
        DrawTextEx(font, prompt, (Vector2){ roundf((sw - m.x) * 0.5f), roundf((barH - m.y) * 0.5f) }, fs, 1.0f, Fade(WHITE, a));
    }

    /* the controller, centred: padui.h's texture (lit buttons, the focused one, the one being asked blinks) */
    float bw0, boxH0, bx0, cy0, bw = sw * 0.30f, s = bw / 340.0f, cx = sw * 0.5f, cy = sh * 0.54f;
    PadUi_Prepare();
    PadUi_Geom(&bw0, &boxH0, &bx0, &cy0);
    if (padRT.id) {
        float f = bw / bw0;
        DrawTexturePro(padRT.texture, (Rectangle){ 0, 0, (float)padRT.texture.width, -(float)padRT.texture.height },
                       (Rectangle){ cx - 168.5f * s - PADUI_MARGIN * f, cy - 73.5f * s - PADUI_MARGIN * f,
                                    (float)padRTW * f, (float)padRTH * f }, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    }

    /* rows: two boxes per side, the top ones above the D-pad, the bottom ones below it */
    float rh = roundf(76.0f * k), m = rh * 0.8f, lw = fmaxf(1.5f, 2.0f * k);
    float topY = cy + (239.0f - 239.5f) * s - m - rh, botY = cy + (287.0f - 239.5f) * s + m;
    float boxW = sw * 0.25f, lx = sw * 0.04f, rx = sw * 0.71f;
    for (int r = 0; r < 8; r++) {
        bool leftSide = r < 4, top = r % 4 < 2;
        float y = (top ? topY : botY) + rh * (float)(r % 2);
        Vector2 an = { cx + (PADGAME_ROW[r].ax - 239.5f) * s, cy + (PADGAME_ROW[r].ay - 239.5f) * s };
        Vector2 st = { leftSide ? lx + boxW : rx, y }, el = { an.x, y };
        DrawLineEx(st, el, lw, Fade(WHITE, a));
        DrawLineEx(el, an, lw, Fade(WHITE, a));
        DrawCircleV(an, lw * 1.6f, Fade(WHITE, a));
    }
    PadGame_Box(font, lx, boxW, topY, rh, 0, 2, true, fs, a, slug);
    PadGame_Box(font, lx, boxW, botY, rh, 2, 2, true, fs, a, slug);
    PadGame_Box(font, rx, boxW, topY, rh, 4, 2, false, fs, a, slug);
    PadGame_Box(font, rx, boxW, botY, rh, 6, 2, false, fs, a, slug);
}

#endif /* NSO_PADGAME_UI_H */
