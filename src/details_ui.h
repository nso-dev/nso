/* details_ui.h - The X Details card of the games grid: version / install rows, Y move and the card
 * frame other panels share. Part of main.c's single translation unit: main.c includes it at this
 * point of the file, after everything it uses. */
#ifndef NSO_DETAILS_UI_H
#define NSO_DETAILS_UI_H

/* ---- X Details panel ---- */
static int detailsRow = 0;   /* 0 = version (when shown), 1 = install */

static void Details_Open(void) {
    detailsOpen = true;
    detailsRow = 0;
    Repo_RefreshLocal();
    InfoBar_Request(INFO_BAR_NONE);
}

static void Details_Close(void) {
    detailsOpen = false;
    InfoBar_Request(INFO_BAR_MOSAIC);
}

static bool SortY_IsDown(void) {
    return IsKeyDown(KEY_Y)
        || padCDownHeld
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonDown(nsoNavPad, NSO_BTN_Y));
}

static bool SortY_IsPressed(void) {
    return IsKeyPressed(KEY_Y)
        || padCDown
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y));
}

static void Grid_BeginMove(void) {
    gridLifted = true;
    gridLiftMoved = false;
    gridLiftFrom = GameIdx;
}

/* Keyboard Y, gamepad Y, and C-Down on the games grid: hold SORT_HOLD_SEC
 * to open the sort panel; a shorter tap starts Move.
 * The info menu's Y (favorite) is handled separately while Details is open. */
static void SortY_Update(bool canHold, bool canMove) {
    if (sortYConsumed) {
        if (!SortY_IsDown()) sortYConsumed = false;
        sortYHeld = false;
        return;
    }
    if (SortY_IsDown()) {
        if (!sortYHeld) {
            if (canHold && SortY_IsPressed()) {
                sortYHeld = true;
                sortYT0 = GetTime();
            }
            return;
        }
        if (!canHold) {
            sortYHeld = false;
            sortYConsumed = true;
            return;
        }
        if (GetTime() - sortYT0 >= (double)SORT_HOLD_SEC) {
            sortYHeld = false;
            sortYConsumed = true;
            SortPanel_Open();
        }
        return;
    }
    if (sortYHeld) {
        sortYHeld = false;
        if (canMove) Grid_BeginMove();
    }
}

static void Details_Update(float dt) {
    float target = detailsOpen ? 1.0f : 0.0f;
    float step = dt * 1000.0f / DETAILS_FADE_DELTA_MS
               * (detailsOpen ? DETAILS_FADE_IN_STEP : DETAILS_FADE_OUT_STEP);
    if (detailsT < target) detailsT = fminf(detailsT + step, target);
    else if (detailsT > target) detailsT = fmaxf(detailsT - step, target);
}

static int Details_Repo(const GameEntry *g) { return Game_Repo(g); }

static void Details_HandleInput(bool gpConfirm, bool gpBack,
                                bool gpLeft, bool gpRight, bool gpUp, bool gpDown) {
    bool gp = IsGamepadAvailable(nsoNavPad);
    if (!detailsOpen) return;   /* sliding out */
    if (IsKeyPressed(KEY_B) || gpBack) {
        Details_Close();
        return;
    }
    if (GameIdx >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[GameIdx];
    bool confirm = IsKeyPressed(KEY_A) || gpConfirm;
    int repo = Details_Repo(g);
    bool hasVer = Version_CountAt(currentSystem, g->title) > 1;
    bool hasInst = Repo_Offer(repo);
    if (hasVer && hasInst) {
        if (IsKeyPressed(KEY_UP) || gpUp) detailsRow = 0;
        if (IsKeyPressed(KEY_DOWN) || gpDown) detailsRow = 1;
    } else if (hasVer) detailsRow = 0;
    else detailsRow = 1;
    if (hasVer && detailsRow == 0) {
        int dir = 0;
        if (IsKeyPressed(KEY_RIGHT) || gpRight) dir = 1;
        if (IsKeyPressed(KEY_LEFT) || gpLeft) dir = -1;
        if (dir && Version_Cycle(currentSystem, GameIdx, dir)) {
            Sfx_Play(SFX_CLICK);
            /* "PC port" chosen: NSO gets it ready in the background */
            const GameEntry *now = &ActiveGames()[GameIdx];
            const PortAsset *pa = PortGet_ForModule(now->dir, now->binary);
            if (pa && !PortGet_Ready(pa)) PortGet_Start(pa);
        }
    }
    if (hasInst && detailsRow == 1) {   /* Install is the highlighted row while offered */
        if (confirm) Repo_Enqueue(repo, true);
    }
    if (IsKeyPressed(KEY_Y) || padCDown || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y))) {
        Sfx_Play(SFX_CLICK);
        Fav_ToggleCurrent();
        if (favOn[currentSystem]) {
            SortPanel_Apply(currentSystem, sortMode[currentSystem], true);
            CoverLoader_Start();
            if (GameIdx >= ActiveGameCount()) Details_Close();
        }
    }
    /* Info menu only: keyboard X and gamepad X hide/unhide. Grid tap/hold X is unchanged.
     * The cover flips out on the grid after Details fades, then the remaining
     * tiles close the gap. No sound. The title is saved now; the list is rebuilt
     * when the cover vanishes so the flip can still draw it. */
    if (IsKeyPressed(KEY_X) || padCUp || (gp && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_X))) {
        int keep = GameIdx;
        const char *title = g->title;
        Hidden_ToggleCurrent();
        bool hidden = Hidden_IsTitle(currentSystem, title);
        bool leaves = showHidden[currentSystem] ? !hidden : hidden;
        if (leaves) {
            Details_Close();
            HideFlip_Begin(keep);
        }
    }
}

/* Draw `text` at most maxW wide (shrinks down to 60% of size). */
static float Details_Text(Font font, const char *text, Vector2 pos, float size, float maxW, Color c) {
    float s = size;
    while (s > size * 0.6f && MeasureTextEx(font, text, s, 2.0f).x > maxW) s -= 1.0f;
    DrawTextEx(font, text, pos, s, 2.0f, c);
    return s;
}

/* Video-style gradient glow around the highlighted row: pink top, cyan right,
 * blue corners; traced along the rounded outline so it follows the corners. */
static void Details_GlowRect(Rectangle r, float rad, float th, float alpha) {
    const Color cTL = { 110, 150, 245, 255 }, cTR = { 245, 185, 232, 255 };
    const Color cBR = { 90, 125, 245, 255 },  cBL = { 190, 235, 250, 255 };
    const int steps = 10;
    Vector2 ctr[4] = { { r.x + r.width - rad, r.y + rad }, { r.x + r.width - rad, r.y + r.height - rad },
                       { r.x + rad, r.y + r.height - rad }, { r.x + rad, r.y + rad } };
    Vector2 prev = { 0 };
    for (int k = 0; k <= 4 * (steps + 1); k++) {
        int q = (k / (steps + 1)) % 4, j = k % (steps + 1);
        float a = (-90.0f + 90.0f * (float)q + 90.0f * (float)j / (float)steps) * DEG2RAD;
        Vector2 p = { ctr[q].x + rad * cosf(a), ctr[q].y + rad * sinf(a) };
        float u = (p.x - r.x) / r.width, v = (p.y - r.y) / r.height;
        Color col = ColorLerp(ColorLerp(cTL, cTR, u), ColorLerp(cBL, cBR, u), v);
        col = Fade(col, alpha);
        if (k > 0) DrawLineEx(prev, p, th, col);
        DrawCircleV(p, th * 0.5f, col);
        prev = p;
    }
}

/* The card frame shared by Details and Status: dimmed grid, one rounded panel
 * (lighter left column). Returns the card, its left column width and radius. */
static void Details_DrawFrameH(float a, Rectangle *cardOut, float *lwOut, float *radOut, float height) {
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    const Color colL = { 240, 245, 244, 255 }, colR = { 229, 235, 237, 255 };

    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.40f * a));

    /* Integer bounds; the same rounded panel is drawn twice, each clipped to
     * its own column, so every pixel is blended exactly once (no seam, no
     * shade change mid-fade, corners intact). */
    Rectangle card = { roundf(sw * 0.042f), roundf(sh * 0.047f), roundf(sw * 0.916f), height };
    float rad = sh * 0.012f, lw = roundf(sw * 0.259f);
    float rnd = 2.0f * rad / fminf(card.width, card.height);
    int cx0 = (int)card.x, cy0 = (int)card.y, split = cx0 + (int)lw;
    int cx1 = cx0 + (int)card.width, ch = (int)card.height;
    BeginScissorMode(cx0, cy0, split - cx0, ch);
    DrawRectangleRounded(card, rnd, 12, Fade(colL, a));
    EndScissorMode();
    BeginScissorMode(split, cy0, cx1 - split, ch);
    DrawRectangleRounded(card, rnd, 12, Fade(colR, a));
    EndScissorMode();
    *cardOut = card;
    *lwOut = lw;
    *radOut = rad;
}

static void Details_DrawFrame(float a, Rectangle *cardOut, float *lwOut, float *radOut) {
    Details_DrawFrameH(a, cardOut, lwOut, radOut, roundf((float)GetScreenHeight() * 0.905f));
}

/* Details card as in the video: frosted, dimmed grid behind; one light card
 * (one rounded panel; lighter cover column left, text column right). */
static void Details_Draw(Font font) {
    if (detailsT <= 0.0f || GameIdx >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[GameIdx];
    float a = detailsT;   /* linear opacity; the card never moves or resizes */
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    const Color ink = { 44, 49, 50, 255 }, meta = { 92, 97, 98, 255 };
    Rectangle card;
    float lw, rad;
    Details_DrawFrame(a, &card, &lw, &rad);

    Texture2D tex = gameBoxarts[GameIdx];
    float cvW, cvH;
    FitAspectInCell(sw * 0.208f, sh * 0.30f, GridItemAspect(GameIdx), &cvW, &cvH);
    Rectangle cr = { card.x + (lw - cvW) * 0.5f, sh * 0.139f, cvW, cvH };
    if (tex.id) {
        DrawTexturePro(tex, (Rectangle){ 0, 0, (float)tex.width, (float)tex.height }, cr,
                       (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    } else {
        DrawRectangleRec(cr, Fade(DARKGRAY, a));
        DrawMissingCover(tex, cr, Fade(WHITE, a), g);
    }

    float tx = sw * 0.334f, tw = card.x + card.width - sw * 0.05f - tx;
    float titleSize = sh * 0.040f, heartSize = sh * 0.048f, iconGap = sw * 0.012f;
    const Color heartCol = { 230, 36, 40, 255 };
    int heartCp = Fav_IsTitle(currentSystem, g->title) ? FAV_HEART : FAV_HEART_O;
    bool blocked = Hidden_IsTitle(currentSystem, g->title);
    float heartW = favNerdLoaded ? Hint_GlyphAdvance(favNerdFont, heartCp, heartSize) : 0.0f;
    float blockW = hideNerdLoaded ? Hint_GlyphAdvance(favNerdFont, HIDE_BLOCK, heartSize) : 0.0f;
    float iconsW = 0.0f;
    if (favNerdLoaded) iconsW += heartW;
    if (hideNerdLoaded) iconsW += (iconsW > 0.0f ? iconGap : 0.0f) + blockW;
    float titleMax = tw - (iconsW > 0.0f ? iconsW + iconGap : 0.0f);
    titleSize = Details_Text(font, g->title ? g->title : "", (Vector2){ tx, sh * 0.140f },
                             titleSize, titleMax, Fade(ink, a));
    float hy = sh * 0.140f;
    if (favNerdLoaded) {
        float hh = Hint_GlyphHeight(favNerdFont, heartCp, heartSize);
        hy = sh * 0.140f + (titleSize - hh) * 0.5f;
    } else if (hideNerdLoaded) {
        float hh = Hint_GlyphHeight(favNerdFont, HIDE_BLOCK, heartSize);
        hy = sh * 0.140f + (titleSize - hh) * 0.5f;
    }
    if (favNerdLoaded) {
        float hx = tx + tw - iconsW;
        DrawTextCodepoint(favNerdFont, heartCp, (Vector2){ hx, hy },
                          heartSize, Fade(heartCol, a));
    }
    if (hideNerdLoaded) {
        float bx = tx + tw - blockW;
        Color blockCol = blocked ? heartCol : (Color){ 150, 150, 150, 255 };
        DrawTextCodepoint(favNerdFont, HIDE_BLOCK, (Vector2){ bx, hy },
                          heartSize, Fade(blockCol, blocked ? a : a * 0.55f));
    }

    int repo = Details_Repo(g);
    char source[2304], status[192] = "";
    if (repo >= 0) {
        const char *u = nso_repos[repo].url;
        if (strncmp(u, "https://", 8) == 0) u += 8;
        snprintf(source, sizeof(source), "%s", u);
        Msg_Format(&repoMsg[repo], status, sizeof(status));
        if (repo == repoRunning) strncat(status, "...", sizeof(status) - strlen(status) - 1);
    } else {
        snprintf(source, sizeof(source), "%s", g->dir ? g->dir : "-");
    }
    if (!g->dir || !g->binary) snprintf(status, sizeof(status), "%s", T(S_DET_UNAVAILABLE));
    else if (!status[0]) snprintf(status, sizeof(status), "%s",
                                  T(GameBinaryPresent(g) ? S_DET_INSTALLED : S_DET_NOT_INSTALLED));

    /* Video's two grey meta lines: "Label: value   Label: value". */
    float ms = sh * 0.026f;
    Details_Text(font, TextFormat("%s: %s      %s: %s", T(S_DET_SYSTEM), ActiveSystem()->platform->name,
                                  T(S_DET_STATUS), status),
                 (Vector2){ tx, sh * 0.220f - ms * 0.5f }, ms, tw, Fade(meta, a));
    Details_Text(font, TextFormat("%s: %s", T(S_DET_SOURCE), source),
                 (Vector2){ tx, sh * 0.253f - ms * 0.5f }, ms, tw, Fade(meta, a));

    /* Version selector (left/right) when a group has more than one release. */
    int verN = 1, verI = 0;
    char verLab[VERSION_NAME];
    verLab[0] = '\0';
    Version_LabelAt(currentSystem, g->title, verLab, sizeof(verLab), &verI, &verN);
    float rowY = sh * 0.32f, rowH = sh * 0.085f, rowGap = sh * 0.018f;
    if (verN > 1) {
        float rs = sh * 0.033f, rh = rowH, ry = rowY;
        float rx = tx - sw * 0.012f, rw = sw * 0.56f;
        Rectangle rr = { rx, ry, rw, rh };
        bool focus = detailsRow == 0 || !Repo_Offer(repo);
        DrawRectangleRounded(rr, 2.0f * rad / rh, 12, Fade((Color){ 250, 252, 252, 255 }, a));
        if (focus) Details_GlowRect(rr, rad, fmaxf(2.0f, sh * 0.0045f), a);
        char line[256];
        char playAs[VERSION_NAME];
        if (Version_PlayAs(currentSystem, g->title, playAs, sizeof(playAs)))   /* a PC port and its ROM(s) */
            snprintf(line, sizeof(line), "%s:  ‹  %s  ›", T(S_DET_PLAYAS), playAs);
        else
            snprintf(line, sizeof(line), "%s:  ‹  %s  ›", T(S_DET_VERSION), verLab[0] ? verLab : "");
        Details_Text(font, line, (Vector2){ tx, ry + (rh - rs) * 0.5f }, rs, rw - sw * 0.03f,
                     Fade(ink, a));
        rowY = ry + rh + rowGap;
    }

    /* Install is highlighted while offered (and focused when both rows exist). */
    if (Repo_Offer(repo)) {
        float rs = sh * 0.033f, rh = rowH, ry = rowY;
        float rx = tx - sw * 0.012f, rw = sw * 0.56f;
        Rectangle rr = { rx, ry, rw, rh };
        bool focus = detailsRow == 1 || verN <= 1;
        DrawRectangleRounded(rr, 2.0f * rad / rh, 12, Fade((Color){ 250, 252, 252, 255 }, a));
        if (focus) Details_GlowRect(rr, rad, fmaxf(2.0f, sh * 0.0045f), a);
        Details_Text(font, T(S_DET_INSTALL), (Vector2){ tx, ry + (rh - rs) * 0.5f }, rs, rw - sw * 0.03f,
                     Fade(ink, a));
    }

    DrawInfoBarEx(font, T(showHidden[currentSystem] ? S_DET_INFO_HIDDEN : S_DET_INFO), a, 0.0f);
}

#endif
