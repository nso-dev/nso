/* padgame_ui.h - Suspend Menu > Controller: the running game's own map.
 * Shared by every system whose module supplies a controller (sdk/nsomod.h nsomod_controller):
 * the module supplies the art and button list, and each game's controls.cfg supplies its actions.
 * A asks for one button, X unbinds it, Y toggles Turbo where offered, holding ZR restores the
 * system's map, and B returns to the Suspend Menu. Changes are saved through NSO's config code. */
#ifndef NSO_PADGAME_UI_H
#define NSO_PADGAME_UI_H

static int padGameSel = 0;

/* The running game's action legends, read once when it starts. */
static struct {
    const NsomodControllerDesc *controller;
    char action[PAD_MAX_BTN][128];
} padGame;

static void PadGame_LoadLegends(const char *sys, const GameEntry *game) {
    memset(&padGame, 0, sizeof padGame);
    const NsomodControllerDesc *c = SysMod_Controller(sys);
    padGame.controller = c;
    if (!c || !game || !game->dir || !c->legend_file) return;
    const char *slash = strrchr(game->dir, '/');
    const char *repo = slash ? slash + 1 : game->dir;
    for (int i = 0; i < c->alias_count; i++)
        if (!strcmp(c->aliases[i].game, repo)) { repo = c->aliases[i].repo; break; }
    char rel[1024];
    snprintf(rel, sizeof rel, "systems/%s/repos/%s/%s", sys, repo, c->legend_file);
    char *text = Cfg_ReadAll(GetDataPath(rel));
    for (int i = 0; text && i < c->name_count && i < PAD_MAX_BTN; i++)
        Cfg_Get(text, c->names[i], padGame.action[i], sizeof padGame.action[i]);
    free(text);
}

static void PadGame_Input(bool up, bool down, bool left, bool right, bool ok, bool back) {
    JsPad_Update();
    if (padListen) { PadUi_ListenPoll(); return; }
    if (back) { Sfx_Play(SFX_SIDE_BACK); PadUi_Close(); return; }
    const NsomodControllerDesc *c = SysMod_Controller(padSys->id);
    if (!c || c->button_count < 4) return;
    int per = c->button_count / 2;
    if (padGameSel >= c->button_count) padGameSel = 0;
    int col = padGameSel / per, row = padGameSel % per, was = padGameSel;
    if (up && row > 0) row--;
    if (down && row < per - 1) row++;
    if (left) col = 0;
    if (right) col = 1;
    if (col * per + row >= c->button_count) return;
    padGameSel = col * per + row;
    if (padGameSel != was) Sfx_Play(SFX_MENU_TICK);
    padFocus = c->buttons[padGameSel].btn;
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
    int slot = c->turbo ? PadMap_TurboSlot(padSys, padFocus) : -1;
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
                        const NsomodControllerDesc *c) {
    const Color dark = { 24, 24, 28, 255 };
    float th = fmaxf(1.0f, roundf(rh / 70.0f)), pad = rh * 0.22f;
    Rectangle box = { x, roundf(y0 - rh * 0.5f), w, roundf(rh * (float)n) };
    for (int i = 0; i < n; i++) {
        int r = first + i, btn = c->buttons[r].btn;
        bool cur = r == padGameSel;
        Rectangle row = { box.x, box.y + rh * (float)i, w, rh };
        DrawRectangleRec(row, cur ? Fade(WHITE, a) : Fade(BLACK, 0.6f * a));
        if (i) DrawRectangleRec((Rectangle){ row.x + pad, row.y, w - 2.0f * pad, th }, Fade(WHITE, 0.45f * a));
        Color ink = Fade(cur ? dark : WHITE, a);
        const char *act = padGame.controller == c && btn >= 0 && btn < PAD_MAX_BTN ? padGame.action[btn] : "";
        if (!act[0]) act = T(PadUi_Label(btn));
        const char *bind = PadGame_BindText(&PADCUR.b[btn]);
        float bs = fs * 0.8f;
        Vector2 bm = MeasureTextEx(font, bind, bs, 1.0f);
        float bw = fmaxf(bm.x + pad, rh * 0.62f), bh = rh * 0.62f, cy = row.y + rh * 0.5f;
        Rectangle badge = { left ? row.x + w - pad - bw : row.x + pad, cy - bh * 0.5f, bw, bh };
        DrawRectangleRounded(badge, 0.5f, 12, Fade(cur ? dark : WHITE, a));
        DrawTextEx(font, bind, (Vector2){ roundf(badge.x + (bw - bm.x) * 0.5f), roundf(cy - bm.y * 0.5f) }, bs, 1.0f,
                   Fade(cur ? WHITE : dark, a));
        float room = w - bw - 3.0f * pad, s = fs;
        int slot = c->turbo ? PadMap_TurboSlot(padSys, btn) : -1;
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
    const NsomodControllerDesc *c = SysMod_Controller(padSys->id);
    if (!c || c->button_count < 4) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight(), k = sh / 1080.0f;
    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.45f * a));

    /* top bar */
    float barH = roundf(sh * 0.10f), fs = roundf(38.0f * k);
    DrawRectangle(0, 0, (int)sw, (int)barH, Fade(BLACK, 0.6f * a));
    {
        bool none[PAD_MAX_BTN] = { false };
        float iw = 96.0f * k, ix = roundf(sw * 0.03f), is = iw / c->width;
        PadUi_DrawArt(c, ix, roundf(barH * 0.5f - c->height * 0.5f * is), iw, none, Fade(WHITE, a));
        Vector2 m = MeasureTextEx(font, T(S_PG_TITLE), fs, 1.0f);
        DrawTextEx(font, T(S_PG_TITLE), (Vector2){ ix + iw + 18.0f * k, roundf((barH - m.y) * 0.5f) }, fs, 1.0f, Fade(WHITE, a));
        const char *prompt = T(padListen ? S_PG_PRESS : S_PG_SELECT);
        m = MeasureTextEx(font, prompt, fs, 1.0f);
        DrawTextEx(font, prompt, (Vector2){ roundf((sw - m.x) * 0.5f), roundf((barH - m.y) * 0.5f) }, fs, 1.0f, Fade(WHITE, a));
    }

    /* the controller, centred: padui.h's texture (lit buttons, the focused one, the one being asked blinks) */
    float bw0, boxH0, bx0, cy0, bw = sw * c->game_width, s = bw / c->width, cx = sw * 0.5f, cy = sh * 0.54f;
    float refX = c->x + c->width * 0.5f, refY = c->y + c->height * 0.5f;
    PadUi_Prepare();
    PadUi_Geom(&bw0, &boxH0, &bx0, &cy0);
    if (padRT.id) {
        float f = bw / bw0;
        DrawTexturePro(padRT.texture, (Rectangle){ 0, 0, (float)padRT.texture.width, -(float)padRT.texture.height },
                       (Rectangle){ cx - (refX - c->x) * s - PADUI_MARGIN * f, cy - (refY - c->y) * s - PADUI_MARGIN * f,
                                    (float)padRTW * f, (float)padRTH * f }, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    }

    /* rows: two boxes per side, one above and one below the controller's middle */
    int per = c->button_count / 2, group = per / 2;
    float rh = roundf(76.0f * k), m = rh * 0.8f, lw = fmaxf(1.5f, 2.0f * k);
    float topY = cy + (c->top - refY) * s - m - rh * (float)(group - 1);
    float botY = cy + (c->bottom - refY) * s + m;
    float boxW = sw * 0.25f, lx = sw * 0.04f, rx = sw * 0.71f;
    for (int r = 0; r < c->button_count; r++) {
        bool leftSide = r < per;
        int row = r % per;
        float y = (row < group ? topY : botY) + rh * (float)(row % group);
        Vector2 an = { cx + (c->buttons[r].x - refX) * s, cy + (c->buttons[r].y - refY) * s };
        Vector2 st = { leftSide ? lx + boxW : rx, y }, el = { an.x, y };
        DrawLineEx(st, el, lw, Fade(WHITE, a));
        DrawLineEx(el, an, lw, Fade(WHITE, a));
        DrawCircleV(an, lw * 1.6f, Fade(WHITE, a));
    }
    for (int side = 0; side < 2; side++) {
        int first = side * per;
        float x = side ? rx : lx;
        PadGame_Box(font, x, boxW, topY, rh, first, group, side == 0, fs, a, c);
        PadGame_Box(font, x, boxW, botY, rh, first + group, per - group, side == 0, fs, a, c);
    }
}

#endif /* NSO_PADGAME_UI_H */
