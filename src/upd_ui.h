/* upd_ui.h - the Updates screen (the dock's download icon), included by main.c after ctl_ui.h and
 * drawn in the Controllers screen's style (its title bar, left pane + right list, row selection ring,
 * bottom bar). Left: the installed and the latest version, then "What's New", a short list made from
 * the release notes (Update_Summary). Right: the state (checking, up to date, offline, available,
 * downloading with its progress, restarting), Update and Restart / Check Again, and the restart
 * notice. The check itself (Update_Start / Update_Poll in main.c) runs in the background on its own. */

enum { UPD_ROW_UPDATE = 0, UPD_ROW_CHECK };
static int updRow;

static void Upd_Open(void) {
    updOpen = true;
    updRow = 0;
    SetExitKey(KEY_NULL);           /* Esc is Back here */
    Update_CheckIfStale(600.0);     /* a fresh answer when the last check is older than 10 minutes */
}

static void Upd_Close(void) {
    updOpen = false;
    SetExitKey(KEY_ESCAPE);
}

/* The rows on the right for the state now; the count. */
static int Upd_Rows(int rows[2]) {
    int n = 0;
    if (updState == UPD_CHECKING || updState == UPD_INSTALLING || updState == UPD_RESTARTING) return 0;
    if (updState == UPD_AVAILABLE && Update_CanInstall()) rows[n++] = UPD_ROW_UPDATE;
    rows[n++] = UPD_ROW_CHECK;
    return n;
}

static void Upd_Input(bool up, bool down, bool ok, bool back) {
    int rows[2], n = Upd_Rows(rows);
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    ok = ok || IsKeyPressed(KEY_ENTER);
    if (back) { Upd_Close(); Sfx_Play(SFX_CLICK); return; }
    if (updRow > n - 1) updRow = n > 0 ? n - 1 : 0;
    if (up && updRow > 0) { updRow--; Sfx_Play(SFX_PLUCK); }
    if (down && updRow < n - 1) { updRow++; Sfx_Play(SFX_PLUCK); }
    if (!ok || n == 0) return;
    Sfx_Play(SFX_CLICK);
    if (rows[updRow] == UPD_ROW_UPDATE) Update_Install();
    else Update_Start();
}

/* Word-wrapped text from y (line tops), lines lh apart, at most up to yMax; the y after the last line.
 * indent: the x offset of the lines after the first (a bullet's hanging indent). */
static float Upd_Wrap(Font f, const char *s, float fs, float x, float indent, float maxW, float y, float lh,
                      float yMax, Color c) {
    char line[512];
    const char *p = s;
    bool first = true;
    while (*p && y + lh <= yMax + 0.5f) {
        size_t best = 0, i = 0;
        float w = first ? maxW : maxW - indent;
        while (p[i] == ' ') p++;
        if (!*p) break;
        for (;;) {   /* the longest run of whole words that fits */
            size_t j = i;
            while (p[j] && p[j] != ' ') j++;
            if (j >= sizeof(line)) break;
            memcpy(line, p, j);
            line[j] = '\0';
            if (MeasureTextEx(f, line, fs, 0.0f).x > w && best > 0) break;
            best = j;
            if (!p[j]) break;
            i = j + 1;
            if (MeasureTextEx(f, line, fs, 0.0f).x > w) break;
        }
        if (best == 0) best = strlen(p) < sizeof(line) - 1 ? strlen(p) : sizeof(line) - 1;
        memcpy(line, p, best);
        line[best] = '\0';
        if (y + lh * 2.0f > yMax + 0.5f && p[best]) {   /* the last line that fits: cut with "..." */
            Ctrl_Copy(line, sizeof(line), Ctl_Fit(f, p, fs, w));
        }
        DrawTextEx(f, line, (Vector2){ first ? x : x + indent, y }, fs, 0.0f, c);
        y += lh;
        p += best;
        first = false;
        if (line[0] && strstr(line, "...") && p[0] && y + lh > yMax) break;
    }
    return y;
}

static void Upd_DrawTile(Font f, Rectangle t, const char *label, const char *version, const char *note,
                         Color noteCol, bool lit, float k) {
    Vector2 m;
    const char *v;
    DrawRectangleRounded(t, 0.08f, 12, CTL_CARD);
    if (lit) DrawRectangleRoundedLinesEx(t, 0.08f, 12, 3.0f * k, MENU_BAR_LABEL_COL);
    m = MeasureTextEx(f, label, 30.0f * k, 0.0f);
    DrawTextEx(f, label, (Vector2){ t.x + (t.width - m.x) * 0.5f, t.y + 26.0f * k }, 30.0f * k, 0.0f, MENU_BAR_ICON_COL);
    v = Ctl_Fit(f, version, 64.0f * k, t.width - 24.0f * k);
    m = MeasureTextEx(f, v, 64.0f * k, 0.0f);
    DrawTextEx(f, v, (Vector2){ t.x + (t.width - m.x) * 0.5f, t.y + (t.height - m.y) * 0.5f + 4.0f * k }, 64.0f * k, 0.0f, WHITE);
    if (note && note[0]) {
        const char *nf = Ctl_Fit(f, note, 28.0f * k, t.width - 24.0f * k);
        m = MeasureTextEx(f, nf, 28.0f * k, 0.0f);
        DrawTextEx(f, nf, (Vector2){ t.x + (t.width - m.x) * 0.5f, t.y + t.height - 26.0f * k - m.y }, 28.0f * k, 0.0f, noteCol);
    }
}

static void Upd_Draw(float sw, float sh) {
    const float k = StatusHudK(sw, sh);
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    float left = 96.0f * k, top = 200.0f * k, listX = sw - 96.0f * k - 640.0f * k, listW = 640.0f * k;
    float rowH = 92.0f * k, rowGap = 22.0f * k, tileW = 300.0f * k, tileH = 210.0f * k, tileGap = 28.0f * k;
    float fs = 34.0f * k, divX = listX - 56.0f * k, paneR = divX - 40.0f * k;
    float secTitle = 44.0f * k, secGap = 34.0f * k;
    float row0 = 172.0f * k + secTitle, row1 = row0 + tileH + secGap * 2.0f + secTitle;
    bool known = updInfo.tag[0] != '\0', avail = updState == UPD_AVAILABLE;
    bool busy = updState == UPD_INSTALLING || updState == UPD_RESTARTING;
    char cur[32];
    int rows[2], nRows = Upd_Rows(rows);
    snprintf(cur, sizeof(cur), "%s", NSO_VERSION);

    DrawRectangle(0, 0, (int)sw, (int)sh, MENU_BG);
    {   /* title */
        float x = left, midY = 96.0f * k;
        if (menuBarFontLoaded) x += StatusDrawCp(menuBarFont, MENU_BAR_DOWNLOAD, x, midY, 72.0f * k, WHITE) + 24.0f * k;
        StatusDrawText(f, T(S_UPD_TITLE), x, midY, 52.0f * k, WHITE);
        DrawLineEx((Vector2){ left * 0.5f, 160.0f * k }, (Vector2){ sw - left * 0.5f, 160.0f * k }, 2.0f * k, CTL_LINE);
    }
    DrawLineEx((Vector2){ divX, 184.0f * k }, (Vector2){ divX, sh - 144.0f * k }, fmaxf(1.0f, 1.5f * k), CTL_SEP);
    {   /* section titles, centred across the left pane; a line above What's New */
        float lfs = 30.0f * k, secCx = divX * 0.5f, sepY = row0 + tileH + secGap;
        Vector2 m1 = MeasureTextEx(f, T(S_UPD_SEC_VERSION), lfs, 0.0f), m2 = MeasureTextEx(f, T(S_UPD_SEC_NEWS), lfs, 0.0f);
        StatusDrawText(f, T(S_UPD_SEC_VERSION), secCx - m1.x * 0.5f, row0 - secTitle * 0.55f, lfs, MENU_BAR_ICON_COL);
        DrawLineEx((Vector2){ left, sepY }, (Vector2){ paneR, sepY }, fmaxf(1.0f, 1.5f * k), CTL_SEP);
        StatusDrawText(f, T(S_UPD_SEC_NEWS), secCx - m2.x * 0.5f, row1 - secTitle * 0.55f, lfs, MENU_BAR_ICON_COL);
    }
    {   /* the two version tiles, centred in the left pane */
        float x0 = left + ((paneR - left) - (tileW * 2.0f + tileGap)) * 0.5f;
        const char *latest = known ? updInfo.tag : "-";
        Upd_DrawTile(f, (Rectangle){ x0, row0, tileW, tileH }, T(S_UPD_INSTALLED), cur,
                     updState == UPD_LATEST ? T(S_UPD_CURRENT) : "", MENU_BAR_ICON_COL, false, k);
        Upd_DrawTile(f, (Rectangle){ x0 + tileW + tileGap, row0, tileW, tileH }, T(S_UPD_LATEST), latest,
                     (avail || busy) ? T(S_UPD_NEW) : "", MENU_BAR_LABEL_COL, avail || busy, k);
    }
    {   /* What's New: the release's name, then one bullet per change */
        float x = left + 24.0f * k, w = paneR - x, y = row1 + 6.0f * k, yMax = sh - 150.0f * k, lh = 46.0f * k;
        float nfs = 32.0f * k;
        if (!known) {
            Upd_Wrap(f, T(S_UPD_NOTES_LATER), nfs, x, 0.0f, w, y, lh, yMax, MENU_BAR_ICON_COL);
        } else {
            StatusDrawText(f, Ctl_Fit(f, updInfo.name, 38.0f * k, w), x, y + 22.0f * k, 38.0f * k, WHITE);
            y += 62.0f * k;
            if (updSummaryN == 0) Upd_Wrap(f, T(S_UPD_NO_NOTES), nfs, x, 0.0f, w, y, lh, yMax, MENU_BAR_ICON_COL);
            for (const char *p = updSummary; *p && y + lh <= yMax; ) {
                char item[512];
                const char *e = strchr(p, '\n');
                size_t n = e ? (size_t)(e - p) : strlen(p);
                float bw = 30.0f * k, lineMid = MeasureTextEx(f, "Ag", nfs, 0.0f).y * 0.5f;
                if (n >= sizeof(item)) n = sizeof(item) - 1;
                memcpy(item, p, n);
                item[n] = '\0';
                DrawCircleV((Vector2){ x + 7.0f * k, y + lineMid }, 5.0f * k, MENU_BAR_LABEL_COL);   /* the bullet (no font glyph needed) */
                y = Upd_Wrap(f, item, nfs, x + bw, 0.0f, w - bw, y, lh, yMax, MENU_BAR_ICON_COL) + 8.0f * k;
                p += n + (e ? 1 : 0);
            }
            if (updMore > 0 && y + lh <= yMax)
                StatusDrawText(f, TextFormat(T(S_UPD_MORE), updMore), x, y + lh * 0.5f, nfs * 0.9f, MENU_BAR_ICON_COL);
        }
    }

    /* right column: the state, then the rows (or the progress) */
    {
        float y = top, nfs = 30.0f * k;
        const char *head, *sub = "";
        Color subCol = MENU_BAR_LABEL_COL;
        switch (updState) {
            case UPD_CHECKING: head = T(S_UPD_ST_CHECKING); break;
            case UPD_LATEST: head = T(S_UPD_ST_LATEST); sub = TextFormat("NSO %s", cur); break;
            case UPD_AVAILABLE:
                head = TextFormat(T(S_UPD_ST_AVAILABLE), updInfo.tag);
                sub = GetTime() < updFailUntil || updFailed ? T(S_UPD_ST_FAILED) : updInfo.name;
                break;
            case UPD_INSTALLING:
                head = updStage == UPD_STAGE_VERIFY ? T(S_UPD_ST_VERIFYING) : updStage == UPD_STAGE_INSTALL ? T(S_UPD_ST_APPLYING)
                                                    : TextFormat(T(S_UPD_ST_DOWNLOADING), updInfo.tag);
                sub = updInfo.name;
                break;
            case UPD_RESTARTING: head = T(S_UPD_ST_RESTARTING); sub = T(S_UPD_RESTART_NOW); break;
            default: head = T(S_UPD_ST_OFFLINE); sub = T(S_UPD_ST_OFFLINE_HINT); subCol = MENU_BAR_ICON_COL; break;
        }
        StatusDrawText(f, Ctl_Fit(f, head, 40.0f * k, listW), listX, y + 20.0f * k, 40.0f * k, WHITE);
        if (sub[0]) StatusDrawText(f, Ctl_Fit(f, sub, fs, listW), listX, y + 72.0f * k, fs, subCol);
        y += 130.0f * k;
        if (busy) {   /* the progress: downloaded bytes of the package, then a full bar while it installs */
            float frac = updState == UPD_RESTARTING || updStage == UPD_STAGE_VERIFY || updStage == UPD_STAGE_INSTALL ? 1.0f
                       : updInfo.size > 0 ? (float)((double)updGot / (double)updInfo.size) : 0.0f;
            float bar = 10.0f * k;
            frac = fmaxf(0.0f, fminf(1.0f, frac));
            DrawRectangleRounded((Rectangle){ listX, y, listW, bar }, 1.0f, 8, CTL_CARD);
            if (updState == UPD_INSTALLING && updInfo.size <= 0 && updStage <= UPD_STAGE_DOWNLOAD) {
                float t = (float)fmod(GetTime() * 0.6, 1.0), seg = listW * 0.25f;   /* size unknown: a moving segment */
                DrawRectangleRounded((Rectangle){ listX + (listW - seg) * t, y, seg, bar }, 1.0f, 8, MENU_BAR_LABEL_COL);
            } else if (frac > 0.0f) {
                DrawRectangleRounded((Rectangle){ listX, y, fmaxf(bar, listW * frac), bar }, 1.0f, 8, MENU_BAR_LABEL_COL);
            }
            y += 40.0f * k;
            if (updState == UPD_INSTALLING && updStage <= UPD_STAGE_DOWNLOAD && updInfo.size > 0)
                StatusDrawText(f, TextFormat("%d%%   %.1f / %.1f MB", (int)(frac * 100.0f + 0.5f),
                                             (double)updGot / 1048576.0, (double)updInfo.size / 1048576.0), listX, y, fs, MENU_BAR_LABEL_COL);
            y += 50.0f * k;
            if (updState == UPD_INSTALLING)
                Upd_Wrap(f, T(S_UPD_KEEP), nfs, listX, 0.0f, listW, y, 40.0f * k, sh - 150.0f * k, MENU_BAR_ICON_COL);
        } else {
            if (updRow > nRows - 1) updRow = nRows > 0 ? nRows - 1 : 0;
            for (int i = 0; i < nRows; i++) Ctl_DrawRowLine((Rectangle){ listX, y + (float)i * (rowH + rowGap), listW, rowH }, rowGap, k);
            for (int i = 0; i < nRows; i++, y += rowH + rowGap)
                Ctl_DrawRow(f, (Rectangle){ listX, y, listW, rowH }, T(rows[i] == UPD_ROW_UPDATE ? S_UPD_ROW_UPDATE : S_UPD_ROW_CHECK),
                            rows[i] == UPD_ROW_UPDATE ? updInfo.tag : NULL, updRow == i, k);
            y += rowGap;
        }
        if (avail || updState == UPD_INSTALLING) {   /* the restart notice */
            float ry = busy ? sh - 260.0f * k : y + 10.0f * k;
            const char *note = Update_CanInstall() ? T(S_UPD_RESTART) : T(S_UPD_DEV);
            Upd_Wrap(f, note, nfs, listX, 0.0f, listW, ry, 40.0f * k, sh - 150.0f * k, Update_CanInstall() ? MENU_BAR_LABEL_COL : STATUS_INK);
        }
    }

    {   /* bottom bar: the main controller (left); B Back, A OK */
        float midBot = sh - 61.0f * k, lfs = 44.0f * k, gs = 40.0f * k, x = sw - 97.0f * k;
        DrawLineEx((Vector2){ left * 0.5f, sh - 120.0f * k }, (Vector2){ sw - left * 0.5f, sh - 120.0f * k }, 2.0f * k, CTL_LINE);
        Ctl_DrawPlayerBar(left + 60.0f * k, sh - 16.0f * k, 120.0f * k, 76.0f * k, 120.0f * k + 28.0f * k, 0.0f,
                          5.0f * k, 11.0f * k, 6.0f * k, MENU_BG);
        if (nRows > 0) {
            x -= MeasureTextEx(f, T(S_CTL_OK), lfs, 0.0f).x;
            StatusDrawText(f, T(S_CTL_OK), x, midBot, lfs, STATUS_INK);
            x -= 15.0f * k + StatusMeasureCp(f, STATUS_A_GLYPH, gs).x;
            StatusDrawCp(f, STATUS_A_GLYPH, x, midBot, gs, STATUS_INK);
            x -= 43.0f * k;
        }
        x -= MeasureTextEx(f, T(S_CTL_BACK), lfs, 0.0f).x;
        StatusDrawText(f, T(S_CTL_BACK), x, midBot, lfs, STATUS_INK);
        x -= 15.0f * k + StatusMeasureCp(f, 0x1F151, gs).x;
        StatusDrawCp(f, 0x1F151, x, midBot, gs, STATUS_INK);
    }
}

/* Upd_Draw supersampled 2x, as Ctl_DrawSmooth. */
static RenderTexture2D updSsRt;

static void Upd_DrawSmooth(float sw, float sh)
{
    int w = (int)sw * 2, h = (int)sh * 2;
    if (uiInRt || w < 2 || h < 2) { Upd_Draw(sw, sh); return; }
    if (updSsRt.id && (updSsRt.texture.width != w || updSsRt.texture.height != h)) {
        UnloadRenderTexture(updSsRt);
        updSsRt = (RenderTexture2D){ 0 };
    }
    if (!updSsRt.id) {
        updSsRt = LoadRenderTexture(w, h);
        if (updSsRt.id) SetTextureFilter(updSsRt.texture, TEXTURE_FILTER_BILINEAR);
    }
    if (!updSsRt.id) { Upd_Draw(sw, sh); return; }
    BeginTextureMode(updSsRt);
    ClearBackground((Color){ 0, 0, 0, 0 });
    rlPushMatrix();
    rlScalef(2.0f, 2.0f, 1.0f);
    Upd_Draw(sw, sh);
    rlPopMatrix();
    EndTextureMode();
    rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD);
    BeginBlendMode(BLEND_CUSTOM);
    DrawTexturePro(updSsRt.texture, (Rectangle){ 0, 0, (float)w, -(float)h }, (Rectangle){ 0, 0, sw, sh },
                   (Vector2){ 0, 0 }, 0.0f, WHITE);
    EndBlendMode();
}
