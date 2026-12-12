/* fx_ui.h - Shared drawing effects: soft shadows, the bottom info bars (DrawInfoBarEx) and the
 * blurred mosaic backdrop behind overlays. Part of main.c's single translation unit: main.c
 * includes it at this point of the file, after everything it uses. */
#ifndef NSO_FX_UI_H
#define NSO_FX_UI_H

/* Soft shadow shared by the selected cover and the bottom button-legend
 * bars: 15 px gaussian falloff, 16 steps, peak alpha 0.315. `alpha` scales
 * the peak (cover grow, or the bar's own opacity). */
static const int SOFT_SHADOW_LAYERS = 16;
static const float SOFT_SHADOW_RADIUS = 15.0f;
static const float SOFT_SHADOW_PEAK = 0.315f;

static void DrawSoftShadow(Rectangle rec, float roundness, int segments, float alpha)
{
    if (alpha <= 0.0f) return;
    const float sigma = SOFT_SHADOW_RADIUS / 2.2f;
    const float step = SOFT_SHADOW_RADIUS / (float)SOFT_SHADOW_LAYERS;
    float aEdge = expf(-(SOFT_SHADOW_RADIUS / sigma) * (SOFT_SHADOW_RADIUS / sigma));
    float denom = 1.0f - aEdge;
    if (denom <= 0.0f) return;
    for (int k = 1; k <= SOFT_SHADOW_LAYERS; k++) {
        float r0 = (float)(k - 1) * step;
        float r1 = (float)k * step;
        float a0 = expf(-(r0 / sigma) * (r0 / sigma));
        float a1 = expf(-(r1 / sigma) * (r1 / sigma));
        float a = SOFT_SHADOW_PEAK * (a0 - a1) / denom;
        DrawRectangleRounded(
            (Rectangle){ rec.x - r1, rec.y - r1,
                         rec.width + 2.0f * r1, rec.height + 2.0f * r1 },
            roundness, segments, Fade(BLACK, a * alpha));
    }
}

static void DrawInfoBarEx(Font font, const char *text, float opacity, float ySlide) {
    /* When the hint labels switch, reuse the stock close/open: multiply the
     * caller's opacity by padWatch.fade and add the stock slide on top.
     * At rest fade is 1, so this is a no-op (pixel-identical). */
    opacity *= padWatch.fade;
    ySlide += (1.0f - padWatch.fade) * INFO_BAR_SLIDE_PX;
    if (opacity <= 0.001f || !text) return;

    const float textPad = 10.0f;
    float fontSize = (float)font.baseSize + 1.0f;
    float spacing = 2.0f;
    char hintBuf[256];
    const char *draw = Nso_HintTextForProfile(Pad_ActiveProfile(), text, hintBuf, sizeof hintBuf);
    bool padBar = (text == PadUi_BarText());   /* the controller screen's bar: rings round its A / B glyphs */
    bool n64Hints = !padBar && (Pad_ActiveProfile() == NSO_PAD_PROFILE_N64) && hintNerdLoaded;
    bool yHint = !padBar && hintYNerdLoaded && Hint_TextHasCp(draw, HINT_NERD_Y_CIRCLE);
    bool xHint = !padBar && hintXNerdLoaded && Hint_TextHasCp(draw, HINT_NERD_X_CIRCLE);
    bool mixedHints = n64Hints || yHint || xHint;
    const char *mix = n64Hints ? text : draw;
    float glyphGap = 0.0f, glyphGapZ = 0.0f;
    Vector2 textSize;
    if (mixedHints) {
        textSize.x = Hint_N64Width(font, mix, fontSize, spacing);
        textSize.y = MeasureTextEx(font, n64Hints ? text : draw, fontSize, spacing).y;
        if (yHint)
            textSize.y = MeasureTextEx(font, "🅐", fontSize, spacing).y;
    } else {
        textSize = MeasureTextEx(font, draw, fontSize, spacing);
    }
    if (padBar) {
        /* room after each ringed A / B glyph / ZR word: the ring's edge ends 3 px short of the ':' */
        float th = fmaxf(2.0f, fontSize * 0.07f);
        float adv = Hint_GlyphAdvance(font, 0x1F151, fontSize);
        float zw = Hint_GlyphAdvance(font, 'Z', fontSize) + spacing + Hint_GlyphAdvance(font, 'R', fontSize);
        float zr = fmaxf(adv * 0.62f, zw * 0.5f + th);
        glyphGap = fmaxf(0.0f, adv * 0.12f + th * 0.5f + 3.0f - spacing);
        glyphGapZ = fmaxf(0.0f, (zr - zw * 0.5f) + th * 0.5f + 3.0f - spacing);
        for (const char *q = draw; *q; ) {
            int sz = 0, cp = GetCodepointNext(q, &sz);
            q += sz;
            if ((cp == 0x1F150 || cp == 0x1F151) && *q == ':') textSize.x += glyphGap;
            if (cp == 'R' && q - sz > draw && q[-sz - 1] == 'Z' && *q == ':') textSize.x += glyphGapZ;
        }
    }
    float barW = textSize.x + textPad * 2.0f;
    if (barW < 40.0f) barW = 40.0f;
    float barH = 61.0f;

    float screenW = (float)GetScreenWidth();
    float baseY = (float)GetScreenHeight() - 75.0f;
    /* Flush to far right; textPad is only inside the rounded rect. */
    float barX = screenW - barW +10;
    if (barX < 0.0f) {
        barX = 0.0f;
    }

    Rectangle rec = {
        .x = barX,
        .y = baseY + ySlide,
        .width = barW,
        .height = barH
    };

    DrawSoftShadow(rec, 0.35f, 8, opacity);
    DrawRectangleRounded(
        rec,
        0.35f,
        8,
        Fade(BLACK, 0.8f * opacity)
    );

    Vector2 textPosition = {
        .x = barX + textPad,
        .y = rec.y + (barH - textSize.y) * 0.5f
    };

    if (padBar) {
        float x = textPosition.x, zx = 0.0f;
        for (const char *q = draw; *q; ) {
            int sz = 0, cp = GetCodepointNext(q, &sz);
            float adv = Hint_GlyphAdvance(font, cp, fontSize);
            bool zrEnd = (cp == 'R' && q > draw && q[-1] == 'Z');
            if (cp == 'Z' && q[sz] == 'R') zx = x;
            q += sz;
            DrawTextCodepoint(font, cp, (Vector2){ x, textPosition.y }, fontSize, Fade(WHITE, opacity));
            if (cp == 0x1F150 || cp == 0x1F151 || zrEnd) {   /* A: remap, B: back, ZR: reset; the ring fills while held */
                float prog = PadUi_RingProgress(zrEnd ? 2 : cp == 0x1F150 ? 1 : 0);
                if (prog > 0.001f) {   /* centred on the ink of the glyph drawn (ZR: the two letters) */
                    Vector2 c, ink;
                    if (zrEnd) {
                        Vector2 c2, ink2;
                        Hint_GlyphInk(font, 'Z', zx, textPosition.y, fontSize, &c, &ink);
                        Hint_GlyphInk(font, 'R', zx + Hint_GlyphAdvance(font, 'Z', fontSize) + spacing, textPosition.y, fontSize, &c2, &ink2);
                        float l = fminf(c.x - ink.x * 0.5f, c2.x - ink2.x * 0.5f), rr = fmaxf(c.x + ink.x * 0.5f, c2.x + ink2.x * 0.5f);
                        float t = fminf(c.y - ink.y * 0.5f, c2.y - ink2.y * 0.5f), b = fmaxf(c.y + ink.y * 0.5f, c2.y + ink2.y * 0.5f);
                        c = (Vector2){ (l + rr) * 0.5f, (t + b) * 0.5f };
                        ink = (Vector2){ rr - l, b - t };
                    } else Hint_GlyphInk(font, cp, x, textPosition.y, fontSize, &c, &ink);
                    Hint_DrawChargeRing(c, ink, fontSize, prog, opacity);
                }
                if (*q == ':') x += zrEnd ? glyphGapZ : glyphGap;
            }
            x += adv + spacing;
        }
    } else if (mixedHints) {
        Hint_N64Draw(font, mix, textPosition, fontSize, spacing, textSize.y, Fade(WHITE, opacity));
    } else {
        DrawTextEx(font,
                   draw,
                   textPosition,
                   fontSize,
                   spacing,
                   Fade(WHITE, opacity));
    }

    /* Charging arc around the existing 🅨 while Y is held, centred on the ink of the glyph actually drawn
     * (🅨, the nerd Y circle or the N64 C-Down) and sized from it. Layout unchanged. */
    float holdY = padBar ? 0.0f : SortY_Progress();
    Vector2 holdC, holdInk;
    if (holdY > 0.001f) {
        bool found = mixedHints
            ? Hint_N64Center(font, mix, textPosition, fontSize, spacing, textSize.y, SORT_Y_HINT_CP, &holdC, &holdInk)
            : Hint_TextCenter(font, draw, textPosition, fontSize, spacing, SORT_Y_HINT_CP, &holdC, &holdInk);
        if (!found && n64Hints)   /* the N64 bar draws `text`, whose 🅨 is a C glyph from the nerd font */
            found = Hint_N64Center(font, text, textPosition, fontSize, spacing, textSize.y, SORT_Y_HINT_CP, &holdC, &holdInk);
        if (found) Hint_DrawChargeRing(holdC, holdInk, fontSize, holdY, opacity);
    }
}

static void InfoBar_Draw(Font font) {
    for (int i = 1; i < INFO_BAR_COUNT; i++) {
        const char *text = InfoBar_Text((InfoBarId)i);
        float op = infoBarOpacity[i];
        DrawInfoBarEx(font, text, op, (1.0f - op) * INFO_BAR_SLIDE_PX);
    }
}

static void UnloadBlurResources(void) {
    if (mosaicRT.id) UnloadRenderTexture(mosaicRT);
    if (blurRT_A.id) UnloadRenderTexture(blurRT_A);
    if (blurRT_B.id) UnloadRenderTexture(blurRT_B);
    if (blurShader.id) UnloadShader(blurShader);
    mosaicRT = (RenderTexture2D){0};
    blurRT_A = (RenderTexture2D){0};
    blurRT_B = (RenderTexture2D){0};
    blurShader = (Shader){0};
    blurDirLoc = -1;
    blurRT_W = 0;
    blurRT_H = 0;
    blurShaderOk = false;
}

static void EnsureBlurResources(int screenW, int screenH) {
    if (screenW < 1) screenW = 1;
    if (screenH < 1) screenH = 1;
    if (mosaicRT.id && blurRT_W == screenW && blurRT_H == screenH) {
        return;
    }

    if (mosaicRT.id) UnloadRenderTexture(mosaicRT);
    if (blurRT_A.id) UnloadRenderTexture(blurRT_A);
    if (blurRT_B.id) UnloadRenderTexture(blurRT_B);

    mosaicRT = LoadRenderTexture(screenW, screenH);
    int hw = screenW / 2;
    int hh = screenH / 2;
    if (hw < 1) hw = 1;
    if (hh < 1) hh = 1;
    blurRT_A = LoadRenderTexture(hw, hh);
    blurRT_B = LoadRenderTexture(hw, hh);
    SetTextureFilter(mosaicRT.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(blurRT_A.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(blurRT_B.texture, TEXTURE_FILTER_BILINEAR);
    blurRT_W = screenW;
    blurRT_H = screenH;

    if (!blurShader.id) {
        /* Separable 5-tap blur; dir is UV step (texel * axis). */
        const char *blurFs =
            "#version 330\n"
            "in vec2 fragTexCoord;\n"
            "in vec4 fragColor;\n"
            "out vec4 finalColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec2 dir;\n"
            "void main() {\n"
            "    vec4 c = vec4(0.0);\n"
            "    c += texture(texture0, fragTexCoord + dir * -2.0) * 0.06136;\n"
            "    c += texture(texture0, fragTexCoord + dir * -1.0) * 0.24477;\n"
            "    c += texture(texture0, fragTexCoord) * 0.38774;\n"
            "    c += texture(texture0, fragTexCoord + dir *  1.0) * 0.24477;\n"
            "    c += texture(texture0, fragTexCoord + dir *  2.0) * 0.06136;\n"
            "    finalColor = c * fragColor;\n"
            "}\n";
        blurShader = LoadShaderFromMemory(NULL, blurFs);
        blurShaderOk = (blurShader.id > 0);
        if (blurShaderOk) {
            blurDirLoc = GetShaderLocation(blurShader, "dir");
        }
    }
}

/* Draw RT texture upright to dest (raylib RTs are flipped on Y). */
static void DrawRT(Texture2D tex, Rectangle dest, Color tint) {
    Rectangle src = { 0.0f, 0.0f, (float)tex.width, -(float)tex.height };
    DrawTexturePro(tex, src, dest, (Vector2){0, 0}, 0.0f, tint);
}

/* strength scales the tap spacing of every pass (1 = the standard frosted look). */
static void DrawBlurredMosaicBackdrop(Color clearColor, float strength) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    EnsureBlurResources(sw, sh);
    if (!mosaicRT.id) return;

    float fw = (float)sw;
    float fh = (float)sh;
    float hw = (float)blurRT_A.texture.width;
    float hh = (float)blurRT_A.texture.height;

    if (blurShaderOk && blurDirLoc >= 0) {
        /* Downsample to half-res */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        DrawRT(mosaicRT.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        EndTextureMode();

        /* H blur A -> B */
        BeginTextureMode(blurRT_B);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { strength / hw, 0.0f };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_A.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        /* V blur B -> A */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 0.0f, strength / hh };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_B.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        /* Second pass for stronger frosted look */
        BeginTextureMode(blurRT_B);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 1.5f * strength / hw, 0.0f };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_A.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        BeginShaderMode(blurShader);
        {
            float dir[2] = { 0.0f, 1.5f * strength / hh };
            SetShaderValue(blurShader, blurDirLoc, dir, SHADER_UNIFORM_VEC2);
            DrawRT(blurRT_B.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        }
        EndShaderMode();
        EndTextureMode();

        DrawRT(blurRT_A.texture, (Rectangle){0, 0, fw, fh}, WHITE);
    } else {
        /* Fallback: soft downsample + upscale */
        BeginTextureMode(blurRT_A);
        ClearBackground(clearColor);
        DrawRT(mosaicRT.texture, (Rectangle){0, 0, hw, hh}, WHITE);
        EndTextureMode();
        DrawRT(blurRT_A.texture, (Rectangle){0, 0, fw, fh}, WHITE);
    }
}

#endif
