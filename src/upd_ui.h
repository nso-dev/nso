/* upd_ui.h - shared full-screen UI pieces used by the Downloads screen (and later screens): the
 * bottom bar (B Back / A OK) and the supersampled draw with the open / close animation.
 * Included by main.c after ctl_ui.h. */

/* The screens' bottom bar (Controllers style): the main controller on the left; B Back, and A OK
 * when ok. */
static void Screen_DrawBackOk(Font f, float sw, float sh, float k, bool ok) {
    float left = 96.0f * k, midBot = sh - 61.0f * k, lfs = 44.0f * k, gs = 40.0f * k, x = sw - 97.0f * k;
    DrawLineEx((Vector2){ left * 0.5f, sh - 120.0f * k }, (Vector2){ sw - left * 0.5f, sh - 120.0f * k }, 2.0f * k, CTL_LINE);
    Ctl_DrawPlayerBar(left + 60.0f * k, sh - 16.0f * k, 120.0f * k, 76.0f * k, 120.0f * k + 28.0f * k, 0.0f,
                      5.0f * k, 11.0f * k, 6.0f * k, MENU_BG);
    if (ok) {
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

/* draw supersampled 2x into rt, as Ctl_DrawSmooth; while opening / closing it fades and grows in
 * (screenanim.h). The Updates and Downloads screens. */
static void Screen_DrawSmooth(ScreenAnim *anim, bool open, RenderTexture2D *rt, void (*draw)(float, float), float sw, float sh)
{
    int w = (int)sw * 2, h = (int)sh * 2;
    float v;
    anim->open = open;
    ScreenAnim_Step(anim, GetFrameTime(), SCREEN_ANIM_OPEN_SEC);
    if (!ScreenAnim_Drawn(anim)) return;
    v = ScreenAnim_Visible(anim);
    if (uiInRt || w < 2 || h < 2) { if (open) draw(sw, sh); return; }
    if (rt->id && (rt->texture.width != w || rt->texture.height != h)) {
        UnloadRenderTexture(*rt);
        *rt = (RenderTexture2D){ 0 };
    }
    if (!rt->id) {
        *rt = LoadRenderTexture(w, h);
        if (rt->id) SetTextureFilter(rt->texture, TEXTURE_FILTER_BILINEAR);
    }
    if (!rt->id) { if (open) draw(sw, sh); return; }
    BeginTextureMode(*rt);
    ClearBackground((Color){ 0, 0, 0, 0 });
    rlPushMatrix();
    rlScalef(2.0f, 2.0f, 1.0f);
    draw(sw, sh);
    rlPopMatrix();
    EndTextureMode();
    Screen_BlitAnimated(rt->texture, w, h, sw, sh, v);
}
