/* fonts.h - Font loading: each font file read once, glyph sets cut from memory, the
 * enter-transition fonts loaded on first use. Part of main.c's single translation unit: main.c
 * includes it at this point of the file, after everything it uses. */
#ifndef NSO_FONTS_H
#define NSO_FONTS_H

/* A font file read from disk once; every glyph set of it is cut from this buffer (LoadFontFromMemory). */
#define FONT_NOTO "assets/fonts/NotoSansCJKkr-Regular.otf"
#define FONT_NERD "assets/fonts/SymbolsNerdFont-Regular.ttf"
typedef struct { unsigned char *data; int size; const char *ext; } FontFile;

static FontFile FontFile_Open(const char *rel)
{
    FontFile f = { 0 };
    f.data = LoadFileData(GetDataPath(rel), &f.size);
    f.ext = strrchr(rel, '.');
    return f;
}

static Font FontFile_Load(const FontFile *f, int size, const int *codepoints, int count)
{
    return f->data ? LoadFontFromMemory(f->ext, f->data, f->size, size, codepoints, count) : (Font){ 0 };
}

static void FontFile_Close(FontFile *f)
{
    UnloadFileData(f->data);
    f->data = NULL;
}

/* The Nerd Font glyph sets of the hints, favorites, rewind star, status bar and dock; font = the main text font. */
static void Fonts_LoadNerd(Font font)
{
    FontFile nerd = FontFile_Open(FONT_NERD);
    hintNerdLoaded = false;
    hintYNerdLoaded = false;
    hintXNerdLoaded = false;
    hintCNerdLoaded = false;
    hintNerdFont = (Font){ 0 };
    hintLetterFont = (Font){ 0 };
    if (nerd.data) {
        int nerdCps[2] = { HINT_NERD_CUP, HINT_NERD_CDOWN };
        hintNerdFont = FontFile_Load(&nerd, 36, nerdCps, 2);
        hintNerdLoaded = (hintNerdFont.texture.id != 0 && hintNerdFont.glyphCount >= 2);
        if (hintNerdLoaded) {
            SetTextureFilter(hintNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (hintNerdFont.texture.id) {
            UnloadFont(hintNerdFont);
            hintNerdFont = (Font){ 0 };
        }
        /* 🅐/🅑 are baked at 36 and drawn at baseSize (1:1). X/Y ink is
         * taller at the same font size, so load them at the size that
         * matches 🅐's ink height and draw 1:1 with the same filter. */
        {
            int letterCps[4] = { HINT_NERD_Y_CIRCLE, HINT_NERD_X_CIRCLE, HINT_NERD_CUP, HINT_NERD_CDOWN };
            int letterSize = 36;
            int aGi = GetGlyphIndex(font, 0x1F150);
            Font probe = FontFile_Load(&nerd, 36, letterCps, 2);
            if (probe.texture.id && probe.glyphCount >= 2 && aGi >= 0
                && font.recs != NULL && probe.recs != NULL
                && font.recs[aGi].height > 1.0f && probe.recs[0].height > 1.0f) {
                letterSize = (int)lroundf((float)font.baseSize
                    * font.recs[aGi].height / probe.recs[0].height);
                if (letterSize < 8) letterSize = 36;
            }
            if (probe.texture.id) UnloadFont(probe);
            hintLetterFont = FontFile_Load(&nerd, letterSize, letterCps, 4);
            if (hintLetterFont.texture.id != 0 && hintLetterFont.glyphCount >= 2) {
                int gi = GetGlyphIndex(hintLetterFont, HINT_NERD_Y_CIRCLE);
                hintYNerdLoaded = (gi >= 0 && hintLetterFont.glyphs[gi].value == HINT_NERD_Y_CIRCLE
                                   && hintLetterFont.recs[gi].width > 1.0f);
                gi = GetGlyphIndex(hintLetterFont, HINT_NERD_X_CIRCLE);
                hintXNerdLoaded = (gi >= 0 && hintLetterFont.glyphs[gi].value == HINT_NERD_X_CIRCLE
                                   && hintLetterFont.recs[gi].width > 1.0f);
                int cu = GetGlyphIndex(hintLetterFont, HINT_NERD_CUP), cd = GetGlyphIndex(hintLetterFont, HINT_NERD_CDOWN);
                hintCNerdLoaded = cu >= 0 && cd >= 0 && hintLetterFont.glyphs[cu].value == HINT_NERD_CUP
                                  && hintLetterFont.glyphs[cd].value == HINT_NERD_CDOWN
                                  && hintLetterFont.recs[cu].width > 1.0f && hintLetterFont.recs[cd].width > 1.0f;
                SetTextureFilter(hintLetterFont.texture, TEXTURE_FILTER_BILINEAR);
            } else if (hintLetterFont.texture.id) {
                UnloadFont(hintLetterFont);
                hintLetterFont = (Font){ 0 };
            }
        }
    }
    favNerdLoaded = false;
    favNerdFont = (Font){ 0 };
    if (nerd.data) {
        int favCps[3] = { FAV_HEART, FAV_HEART_O, HIDE_BLOCK };
        favNerdFont = FontFile_Load(&nerd, 64, favCps, 3);
        int starCp = 0xF005;   /* nf-fa-star: the N64 rewind captions' Star button */
        if (rwStarGlyphFont.texture.id) UnloadFont(rwStarGlyphFont);
        rwStarGlyphFont = FontFile_Load(&nerd, 48, &starCp, 1);
        if (rwStarGlyphFont.texture.id) SetTextureFilter(rwStarGlyphFont.texture, TEXTURE_FILTER_BILINEAR);
        Rewind_SetStarFont(rwStarGlyphFont);
        favNerdLoaded = (favNerdFont.texture.id != 0 && favNerdFont.glyphCount >= 2
                         && favNerdFont.recs[0].width > 1.0f && favNerdFont.recs[1].width > 1.0f);
        hideNerdLoaded = false;
        if (favNerdLoaded) {
            int gi = GetGlyphIndex(favNerdFont, HIDE_BLOCK);
            hideNerdLoaded = (gi >= 0 && favNerdFont.glyphs[gi].value == HIDE_BLOCK
                              && favNerdFont.recs[gi].width > 1.0f);
            SetTextureFilter(favNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (favNerdFont.texture.id) {
            UnloadFont(favNerdFont);
            favNerdFont = (Font){ 0 };
        }
    }
    statusNerdLoaded = false;
    statusNerdFont = (Font){ 0 };
    if (nerd.data) {
        int statusCps[] = {
            STATUS_NERD_WIFI, STATUS_NERD_WIFI_OFF, STATUS_NERD_WIFI_DISC,
            STATUS_NERD_BAT_FULL, STATUS_NERD_BAT_75, STATUS_NERD_BAT_50,
            STATUS_NERD_BAT_25, STATUS_NERD_BAT_0, STATUS_NERD_BOLT,
            STATUS_NERD_CIRCLE_PLUS
        };
        statusNerdFont = FontFile_Load(&nerd, 48, statusCps,
                                    (int)(sizeof(statusCps) / sizeof(statusCps[0])));
        statusNerdLoaded = (statusNerdFont.texture.id != 0
                            && statusNerdFont.glyphCount >= 1);
        if (statusNerdLoaded) {
            SetTextureFilter(statusNerdFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (statusNerdFont.texture.id) {
            UnloadFont(statusNerdFont);
            statusNerdFont = (Font){ 0 };
        }
    }
    sbGearNerdLoaded = false;
    sbGearNerdFont = (Font){ 0 };
    if (nerd.data) {
        /* Baked at 256: the sidebar draws it at ~225 px inside its 4x icon texture (downscale, crisp). */
        int gearCp = SB_NERD_GEAR;
        sbGearNerdFont = FontFile_Load(&nerd, 256, &gearCp, 1);
        sbGearNerdLoaded = (sbGearNerdFont.texture.id != 0 && sbGearNerdFont.glyphCount >= 1
                            && sbGearNerdFont.recs[0].width > 1.0f);
        if (sbGearNerdLoaded) {
            SetTextureFilter(sbGearNerdFont.texture, TEXTURE_FILTER_BILINEAR);
            sbGearUtf8[0] = (char)(0xE0 | (SB_NERD_GEAR >> 12));   /* 3-byte UTF-8 (BMP) */
            sbGearUtf8[1] = (char)(0x80 | ((SB_NERD_GEAR >> 6) & 0x3F));
            sbGearUtf8[2] = (char)(0x80 | (SB_NERD_GEAR & 0x3F));
            sbGearUtf8[3] = '\0';
        } else if (sbGearNerdFont.texture.id) {
            UnloadFont(sbGearNerdFont);
            sbGearNerdFont = (Font){ 0 };
        }
    }
    menuBarFontLoaded = false;
    menuBarFont = (Font){ 0 };
    if (nerd.data) {
        int barCps[MENU_BAR_ICON_COUNT] = { MENU_BAR_DOWNLOAD, MENU_BAR_CLOUD, MENU_BAR_IMAGE, MENU_BAR_CONTROLLERS, MENU_BAR_MUSIC, SB_NERD_GEAR, MENU_BAR_POWER };
        menuBarFont = FontFile_Load(&nerd, 128, barCps, MENU_BAR_ICON_COUNT);
        menuBarFontLoaded = (menuBarFont.texture.id != 0 && menuBarFont.glyphCount >= MENU_BAR_ICON_COUNT);
        for (int g = 0; menuBarFontLoaded && g < MENU_BAR_ICON_COUNT; g++)   /* a glyph the font lacks is blank */
            if (menuBarFont.recs[g].width < 1.0f) {
                TraceLog(LOG_WARNING, "NSO: %s has no glyph U+%X", FONT_NERD, barCps[g]);
                menuBarFontLoaded = false;
            }
        if (menuBarFontLoaded) {
            SetTextureFilter(menuBarFont.texture, TEXTURE_FILTER_BILINEAR);
        } else if (menuBarFont.texture.id) {
            UnloadFont(menuBarFont);
            menuBarFont = (Font){ 0 };
        }
    }
    FontFile_Close(&nerd);
}

/* Enter transition: the wordmark glyph (256 px) and the letters of "PC Ports" (160 px), large for a clean
 * downscale. Loaded the first time a system is opened, not at boot. */
static void EnterFonts_Load(void)
{
    static bool done;
    if (done) return;
    done = true;
    FontFile nerd = FontFile_Open(FONT_NERD), noto = FontFile_Open(FONT_NOTO);
    enterLogoOk = false;
    if (nerd.data) {
        int cps[1] = { ENTER_LOGO_CP };
        enterLogoFont = FontFile_Load(&nerd, 256, cps, 1);
        enterLogoOk = enterLogoFont.texture.id != 0 && enterLogoFont.glyphCount >= 1
                      && enterLogoFont.recs[0].width > 1.0f;
        if (enterLogoOk) SetTextureFilter(enterLogoFont.texture, TEXTURE_FILTER_BILINEAR);
    }
    int tcps[64], ntc = 0, cp;
    for (cp = 'A'; cp <= 'Z'; cp++) tcps[ntc++] = cp;
    for (cp = 'a'; cp <= 'z'; cp++) tcps[ntc++] = cp;
    for (cp = '0'; cp <= '9'; cp++) tcps[ntc++] = cp;
    tcps[ntc++] = ' ';
    enterTextFont = FontFile_Load(&noto, 160, tcps, ntc);
    enterTextOk = enterTextFont.texture.id != 0;
    if (enterTextOk) SetTextureFilter(enterTextFont.texture, TEXTURE_FILTER_BILINEAR);
    FontFile_Close(&nerd);
    FontFile_Close(&noto);
}

#endif
