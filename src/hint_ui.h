/* hint_ui.h - Controller watch (pad profile and link) and the button-hint glyphs drawn in the info
 * bars (N64 C buttons, X/Y letters, charge ring). Part of main.c's single translation unit: main.c
 * includes it at this point of the file, after everything it uses. */
#ifndef NSO_HINT_UI_H
#define NSO_HINT_UI_H

/* Live pad profile + the existing info-bar close/open (INFO_BAR_FADE_SEC /
 * INFO_BAR_SLIDE_PX) when the hint labels change. fade starts at 1 so a
 * frame before the first Pad_Update stays pixel-identical. */
static NsoPadWatch padWatch = { .fade = 1.0f };
static const float PAD_NOTICE_SEC = 4.0f;


static NsoPadProfile Pad_Detect(void) {
    NsoPadProfile env;
    const char *flip = getenv("NSO_PAD_FLIP_AT");
    if (Nso_PadStyleEnvOverride(&env)) return env;
    if (flip && flip[0] && GetTime() >= atof(flip)) return NSO_PAD_PROFILE_N64;
    /* USB and Bluetooth both get N64 labels; no N64 pad keeps the default bar. */
    return Nso_PadProfileFromLink(Pad_LinkNow());
}

/* The controller-connected tip comes from the live pad list (Ctl_TipPoll, ctl_ui.h): any newly connected
 * pad, not the ones already connected at startup. */
static void Pad_Update(float dt) {
    Nso_PadWatchUpdate(&padWatch, Pad_Detect(), dt, INFO_BAR_FADE_SEC);
    padWatch.notice = false;
    Ctl_TipPoll();
}

static NsoPadProfile Pad_ActiveProfile(void) {
    return padWatch.drawn;
}

/* The pad the player typed N64 (Controllers > Button Mapping), and its link. */
static int Pad_N64Index(void) {
    return Ctl_N64Pad();
}

static NsoPadLink Pad_LinkNow(void) {
    int gp = Pad_N64Index();
    return gp >= 0 ? Ctl_LinkOfPad(gp) : NSO_PAD_LINK_NONE;
}


/* opacity 0..1; ySlide = (1-opacity)*INFO_BAR_SLIDE_PX so close is reverse of open.
 * Far-right aligned; 10px margin between text and rounded border. */

static int Hint_N64NerdCodepoint(int cp) {
    if (cp == 0x1F167) return HINT_NERD_CUP;    /* 🅧 Details → C-Up */
    if (cp == 0x1F168) return HINT_NERD_CDOWN;  /* 🅨 Move    → C-Down */
    return 0;
}

static float Hint_GlyphAdvance(Font font, int cp, float fontSize) {
    float scale = fontSize / (float)font.baseSize;
    int index = GetGlyphIndex(font, cp);
    if (font.glyphs[index].advanceX == 0) return font.recs[index].width * scale;
    return (float)font.glyphs[index].advanceX * scale;
}

static float Hint_GlyphHeight(Font font, int cp, float fontSize) {
    float scale = fontSize / (float)font.baseSize;
    int index = GetGlyphIndex(font, cp);
    return font.recs[index].height * scale;
}

/* X/Y are rasterized at 🅐's ink height (hintLetterFont.baseSize) and drawn 1:1. */
static float Hint_LetterCircleSize(Font ui, int cp, float fontSize) {
    if (hintLetterFont.texture.id != 0 && hintLetterFont.baseSize > 0)
        return (float)hintLetterFont.baseSize;
    float aH = Hint_GlyphHeight(ui, 0x1F150, fontSize);
    float cH = Hint_GlyphHeight(hintNerdFont, cp, fontSize);
    if (aH <= 0.0f || cH <= 0.0f) return fontSize;
    return fontSize * (aH / cH);
}

static int Hint_TextHasCp(const char *text, int want) {
    const char *p = text;
    if (!p) return 0;
    while (*p) {
        int sz = 0, cp = GetCodepointNext(p, &sz);
        p += sz;
        if (cp == want) return 1;
    }
    return 0;
}

/* The glyph drawn from hintLetterFont (at 🅐's ink height, 1:1) for cp, or 0: the status-legend
 * X / Y (nf-md-alpha_x/y_circle) and the N64 bar's 🅧 Details / 🅨 Move as C-Up / C-Down
 * (nf-md-arrow_up/down_drop_circle). */
static int Hint_LetterCp(int cp) {
    if ((cp == HINT_NERD_Y_CIRCLE && hintYNerdLoaded) || (cp == HINT_NERD_X_CIRCLE && hintXNerdLoaded)) return cp;
    int nerd = Hint_N64NerdCodepoint(cp);
    return (nerd && hintCNerdLoaded) ? nerd : 0;
}

/* N64 bar: same string as default, but 🅧/🅨 are drawn as the C-Up / C-Down Nerd Font glyphs.
 * Those and the status-legend Y (nf-md-alpha_y_circle) are sized and aligned to the 🅐/🅑 glyphs. */
static float Hint_N64Width(Font font, const char *text, float fontSize, float spacing) {
    float w = 0.0f;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            w += Hint_GlyphAdvance(hintLetterFont, lcp, ys) + spacing;
            continue;
        }
        int nerd = Hint_N64NerdCodepoint(cp);
        Font f = nerd ? hintNerdFont : font;
        int drawcp = nerd ? nerd : cp;
        w += Hint_GlyphAdvance(f, drawcp, fontSize) + spacing;
    }
    if (w > 0.0f) w -= spacing;
    return w;
}

static void Hint_N64Draw(Font font, const char *text, Vector2 pos, float fontSize, float spacing, float lineH, Color tint) {
    float x = pos.x;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            float aOff = StatusGlyphOffY(font, 0x1F150, fontSize);
            float yOff = StatusGlyphOffY(hintLetterFont, lcp, ys);
            float aH = Hint_GlyphHeight(font, 0x1F150, fontSize);
            float yH = Hint_GlyphHeight(hintLetterFont, lcp, ys);
            float y = pos.y + aOff - yOff + (aH - yH) * 0.5f;
            DrawTextCodepoint(hintLetterFont, lcp, (Vector2){ x, y }, ys, tint);
            x += Hint_GlyphAdvance(hintLetterFont, lcp, ys) + spacing;
            continue;
        }
        int nerd = Hint_N64NerdCodepoint(cp);
        Font f = nerd ? hintNerdFont : font;
        int drawcp = nerd ? nerd : cp;
        float y = pos.y;
        if (nerd) {
            float h = Hint_GlyphHeight(f, drawcp, fontSize);
            y = pos.y + (lineH - h) * 0.5f;
        }
        DrawTextCodepoint(f, drawcp, (Vector2){ x, y }, fontSize, tint);
        x += Hint_GlyphAdvance(f, drawcp, fontSize) + spacing;
    }
}

/* The ink of codepoint `cp` of `f`, drawn at (x, y) with size: its centre and size, in screen pixels. */
static void Hint_GlyphInk(Font f, int cp, float x, float y, float size, Vector2 *c, Vector2 *ink)
{
    float k = size / (float)f.baseSize;
    int gi = GetGlyphIndex(f, cp);
    float ox = (float)f.glyphs[gi].offsetX * k, oy = (float)f.glyphs[gi].offsetY * k;
    float w = f.recs[gi].width * k, h = f.recs[gi].height * k;
    *ink = (Vector2){ w, h };
    *c = (Vector2){ x + ox + w * 0.5f, y + oy + h * 0.5f };
}

/* Centre and size of the ink of `want` (the source codepoint, e.g. 🅨) as Hint_N64Draw draws it, so a charge
 * ring sits round the glyph actually drawn. false if the text has none. */
static bool Hint_N64Center(Font font, const char *text, Vector2 pos, float fontSize, float spacing, float lineH,
                           int want, Vector2 *c, Vector2 *ink) {
    float x = pos.x;
    const char *p = text;
    while (*p) {
        int sz = 0;
        int cp = GetCodepointNext(p, &sz);
        p += sz;
        int lcp = Hint_LetterCp(cp);
        float adv;
        if (lcp) {
            float ys = Hint_LetterCircleSize(font, lcp, fontSize);
            adv = Hint_GlyphAdvance(hintLetterFont, lcp, ys);
            if (cp == want) {
                float aOff = StatusGlyphOffY(font, 0x1F150, fontSize);
                float yOff = StatusGlyphOffY(hintLetterFont, lcp, ys);
                float aH = Hint_GlyphHeight(font, 0x1F150, fontSize);
                float yH = Hint_GlyphHeight(hintLetterFont, lcp, ys);
                Hint_GlyphInk(hintLetterFont, lcp, x, pos.y + aOff - yOff + (aH - yH) * 0.5f, ys, c, ink);
                return true;
            }
        } else {
            int nerd = Hint_N64NerdCodepoint(cp);
            Font f = nerd ? hintNerdFont : font;
            int drawcp = nerd ? nerd : cp;
            adv = Hint_GlyphAdvance(f, drawcp, fontSize);
            if (cp == want) {
                float y = pos.y;
                if (nerd) y = pos.y + (lineH - Hint_GlyphHeight(f, drawcp, fontSize)) * 0.5f;
                Hint_GlyphInk(f, drawcp, x, y, fontSize, c, ink);
                return true;
            }
        }
        x += adv + spacing;
    }
    return false;
}

/* The same for a codepoint drawn in the bar's own font (DrawTextEx). */
static bool Hint_TextCenter(Font font, const char *text, Vector2 pos, float fontSize, float spacing,
                            int want, Vector2 *c, Vector2 *ink)
{
    float x = pos.x;
    for (const char *p = text; p && *p; ) {
        int sz = 0, cp = GetCodepointNext(p, &sz);
        if (cp == want) {
            Hint_GlyphInk(font, cp, x, pos.y, fontSize, c, ink);
            return true;
        }
        x += Hint_GlyphAdvance(font, cp, fontSize) + spacing;
        p += sz;
    }
    return false;
}

/* A charge ring round an ink box: centred on it, a little outside its larger side (the reach the rings
 * always had round the 🅐/🅑 glyphs: 0.62 of their advance). */
static void Hint_DrawChargeRing(Vector2 c, Vector2 ink, float fontSize, float prog, float opacity)
{
    float th = fmaxf(2.0f, fontSize * 0.07f);
    float r = fmaxf(ink.x, ink.y) * 0.62f;
    DrawRing(c, r - th * 0.5f, r + th * 0.5f, -90.0f, -90.0f + 360.0f * prog, 48, Fade(WHITE, opacity));
}

#endif
