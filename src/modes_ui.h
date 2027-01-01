/* modes_ui.h - the Settings screen (Completionist mode, Borrow mode, Menu colors, Music player),
 * the borrow confirmation, and the always-visible mode indicator. Opened from the Settings gear on
 * the home dock. Select on the games grid only borrows the selected game while Borrow mode waits
 * for a pick. Part of main.c's single translation unit, included after modes.h, music_ui.h and
 * notify.h. */
#ifndef NSO_MODES_UI_H
#define NSO_MODES_UI_H

enum { MODES_ROW_COMP = 0, MODES_ROW_BORROW, MODES_ROW_COLORS, MODES_ROW_COUNT };

static const char *const modesColorNames[3] = { "On controller connection", "Standard", "System" };

static struct {
    bool open;
    int row;
    int confirm;          /* 0 none, 1 borrow the selected game, 2 turn Borrow mode off refused */
    int confirmSel;       /* 0 yes, 1 no */
    int confirmGame;
} modesUi;

static bool Modes_SelectPressed(void)
{
    return IsKeyPressed(KEY_RIGHT_SHIFT)
        || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, GAMEPAD_BUTTON_MIDDLE_LEFT));
}

static void Modes_OpenScreen(void)
{
    modesUi.open = true;
    modesUi.row = MODES_ROW_COMP;
    modesUi.confirm = 0;
}

/* Grid: Select borrows the selected game when Borrow mode waits for a pick. */
static void Modes_GridSelect(void)
{
    if (GameIdx < ActiveGameCount()) {
        const GameEntry *g = &ActiveGames()[GameIdx];
        ModesBlock b = Modes_BlockOf(currentSystem, g);
        if (!GameBinaryPresent(g)) { Notify_Show("This game is not installed", (Texture2D){ 0 }, false); return; }
        if (b != MODES_OPEN) { Notify_Show(Modes_BlockText(b), (Texture2D){ 0 }, false); return; }
        modesUi.confirm = 1;
        modesUi.confirmSel = 1;
        modesUi.confirmGame = GameIdx;
        Sfx_Play(SFX_CLICK);
    }
}

static void Modes_ScreenInput(bool up, bool down, bool left, bool right, bool ok, bool back)
{
    if (back) { modesUi.open = false; Sfx_Play(SFX_SIDE_BACK); return; }
    if (up && modesUi.row > 0) { modesUi.row--; Sfx_Play(SFX_NAVIGATE); }
    if (down && modesUi.row < MODES_ROW_COUNT - 1) { modesUi.row++; Sfx_Play(SFX_NAVIGATE); }
    if (modesUi.row == MODES_ROW_COLORS && (left || right)) {
        Modes_CycleMenuColors(left ? -1 : 1);
        Sfx_Play(SFX_NAVIGATE);
        return;
    }
    if (!ok) return;
    if (modesUi.row == MODES_ROW_BORROW) {
        if (!Modes_ToggleBorrow()) {
            Notify_Show(TextFormat("Borrow mode stays on until the borrow ends (%s)", modes.borrowTitle),
                        (Texture2D){ 0 }, false);
            return;
        }
        Sfx_Play(SFX_CLICK);
    } else if (modesUi.row == MODES_ROW_COMP) {
        Modes_ToggleComp();
        Sfx_Play(SFX_CLICK);
    } else if (modesUi.row == MODES_ROW_COLORS) {
        Modes_CycleMenuColors(1);
        Sfx_Play(SFX_CLICK);
    }
}

static void Modes_ConfirmInput(bool left, bool right, bool ok, bool back)
{
    if (left || right) { modesUi.confirmSel = 1 - modesUi.confirmSel; Sfx_Play(SFX_NAVIGATE); }
    if (back) { modesUi.confirm = 0; Sfx_Play(SFX_SIDE_BACK); return; }
    if (!ok) return;
    if (modesUi.confirmSel == 0 && modesUi.confirmGame < ActiveGameCount()) {
        const GameEntry *g = &ActiveGames()[modesUi.confirmGame];
        if (Modes_Borrow(currentSystem, g))
            Notify_Show(TextFormat("Borrowed %s for 48 hours", modes.borrowTitle), (Texture2D){ 0 }, false);
        else
            Notify_Show("This game cannot be borrowed", (Texture2D){ 0 }, false);
    }
    modesUi.confirm = 0;
    Sfx_Play(SFX_CLICK);
}

static void Modes_Text(Font f, const char *s, float x, float y, float size, Color c)
{
    DrawTextEx(f, s, (Vector2){ x, y }, size, 0.0f, c);
}

static void Modes_ScreenDraw(Font f, float sw, float sh)
{
    DrawRectangle(0, 0, (int)sw, (int)sh, MENU_BG);
    float x = sw * 0.12f, y = sh * 0.10f;
    Modes_Text(f, "Settings", x, y, sh * 0.055f, WHITE);
    y += sh * 0.12f;
    long long left = Modes_BorrowLeft();
    const char *borrowState = !modes.borrowOn ? "Off"
        : Modes_Borrowed() ? TextFormat("On - borrowed: %s (%lld h %02lld min left)", modes.borrowTitle,
                                        left / 3600, (left % 3600) / 60)
        : "On - no game borrowed: pick a game and press Select to borrow it";
    const char *labels[MODES_ROW_COUNT] = { "Completionist mode", "Borrow mode", "Menu colors" };
    const char *values[MODES_ROW_COUNT] = { modes.compOn ? "On" : "Off", borrowState,
                                            modesColorNames[Modes_MenuColors()] };
    for (int i = 0; i < MODES_ROW_COUNT; i++) {
        Rectangle r = { x, y, sw * 0.76f, sh * 0.09f };
        bool cur = i == modesUi.row;
        if (cur) DrawRectangleRec(r, WHITE);
        else DrawRectangleLinesEx(r, fmaxf(2.0f, sh * 0.0028f), WHITE);
        Color ink = cur ? (Color){ 230, 0, 18, 255 } : WHITE;
        Modes_Text(f, labels[i], r.x + sw * 0.02f, r.y + r.height * 0.25f, sh * 0.036f, ink);
        if (values[i][0]) {
            float vs = sh * 0.026f;
            float vw = MeasureTextEx(f, values[i], vs, 0.0f).x;
            Modes_Text(f, values[i], r.x + r.width - vw - sw * 0.02f, r.y + r.height * 0.32f, vs, ink);
        }
        y += sh * 0.11f;
    }
    y += sh * 0.03f;
    Modes_Text(f, "Borrow mode: borrow one game; for 48 hours only that game can be played.", x, y, sh * 0.024f, LIGHTGRAY);
    Modes_Text(f, "Some games are borrowed by someone else. It can only be turned off while nothing is borrowed.",
               x, y + sh * 0.035f, sh * 0.024f, LIGHTGRAY);
    Modes_Text(f, "Completionist mode: in each system, complete a game to unlock the next one.",
               x, y + sh * 0.08f, sh * 0.024f, LIGHTGRAY);
    Modes_Text(f, "Up/Down choose    Left/Right change Menu colors    A change / open    B back", x, sh * 0.92f, sh * 0.024f, LIGHTGRAY);
}

static void Modes_ConfirmDraw(Font f, float sw, float sh)
{
    if (modesUi.confirm != 1 || modesUi.confirmGame >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[modesUi.confirmGame];
    DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.6f));
    Rectangle box = { sw * 0.25f, sh * 0.35f, sw * 0.5f, sh * 0.28f };
    DrawRectangleRounded(box, 0.08f, 12, MENU_BG);
    DrawRectangleRoundedLinesEx(box, 0.08f, 12, 2.0f, LIGHTGRAY);
    const char *q = TextFormat("Borrow %s for 48 hours?", g->title ? g->title : "");
    float qs = sh * 0.034f;
    Modes_Text(f, q, box.x + (box.width - MeasureTextEx(f, q, qs, 0.0f).x) * 0.5f, box.y + box.height * 0.18f, qs, WHITE);
    const char *note = "Until then, no other game can be played.";
    float ns = sh * 0.024f;
    Modes_Text(f, note, box.x + (box.width - MeasureTextEx(f, note, ns, 0.0f).x) * 0.5f, box.y + box.height * 0.42f, ns, LIGHTGRAY);
    const char *opt[2] = { "Yes", "No" };
    for (int i = 0; i < 2; i++) {
        Rectangle r = { box.x + box.width * (i == 0 ? 0.18f : 0.54f), box.y + box.height * 0.62f, box.width * 0.28f, box.height * 0.24f };
        bool cur = modesUi.confirmSel == i;
        if (cur) DrawRectangleRec(r, WHITE); else DrawRectangleLinesEx(r, 2.0f, WHITE);
        float os = sh * 0.03f;
        Modes_Text(f, opt[i], r.x + (r.width - MeasureTextEx(f, opt[i], os, 0.0f).x) * 0.5f,
                   r.y + (r.height - os) * 0.5f, os, cur ? (Color){ 230, 0, 18, 255 } : WHITE);
    }
}

/* Always-visible indicator while Borrow mode or Completionist mode is on: a pill at the top right
 * of the menus, and a small one in the top right corner during a game. */
static void Modes_IndicatorDraw(Font f)
{
    if (!modes.borrowOn && !modes.compOn) return;
    if (modesUi.open) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    bool inGame = currentState == EMBED;
    char text[256] = "";
    Color fill = { 230, 0, 18, 235 };
    if (modes.borrowOn) {
        long long left = Modes_BorrowLeft();
        if (Modes_Borrowed())
            snprintf(text, sizeof text, "BORROW MODE  |  %s  |  %lld h %02lld min left", modes.borrowTitle,
                     left / 3600, (left % 3600) / 60);
        else
            snprintf(text, sizeof text, "BORROW MODE  |  no game borrowed%s", inGame ? "" : "  |  Select: borrow");
        fill = (Color){ 240, 140, 0, 235 };
    }
    if (modes.compOn) {
        size_t l = strlen(text);
        snprintf(text + l, sizeof text - l, "%sCOMPLETIONIST MODE", l ? "   ||   " : "");
    }
    float fs = sh * (inGame ? 0.018f : 0.024f);
    Vector2 m = MeasureTextEx(f, text, fs, 0.0f);
    float padX = fs * 0.7f, padY = fs * 0.35f;
    Rectangle pill = { sw - m.x - padX * 2.0f - sw * 0.015f, sh * 0.015f, m.x + padX * 2.0f, m.y + padY * 2.0f };
    DrawRectangleRounded(pill, 1.0f, 16, inGame ? Fade(fill, 0.55f) : fill);
    Modes_Text(f, text, pill.x + padX, pill.y + padY, fs, WHITE);
}

/* Label on the selected game when a mode blocks it. */
static void Modes_SelectedNoteDraw(Font f)
{
    if (currentState != MOSAIC || GameIdx >= ActiveGameCount()) return;
    if (!modes.borrowOn && !modes.compOn) return;
    const GameEntry *g = &ActiveGames()[GameIdx];
    ModesBlock b = Modes_BlockOf(currentSystem, g);
    const char *s = NULL;
    if (b != MODES_OPEN) s = Modes_BlockText(b);
    else if (modes.borrowOn && !Modes_Borrowed() && GameBinaryPresent(g)) s = "Select: borrow this game for 48 hours";
    if (!s) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float fs = sh * 0.026f;
    Vector2 m = MeasureTextEx(f, s, fs, 0.0f);
    Modes_Text(f, s, (sw - m.x) * 0.5f, sh * 0.86f, fs, b != MODES_OPEN ? (Color){ 255, 170, 60, 255 } : WHITE);
}

/* Once a frame while an in-process game runs: ask the module whether it is completed. */
static void Modes_PollCompletion(void)
{
    static void *seenSo;
    static nsomod_completed_fn fn;
    static bool announced;
    if (currentState != EMBED || !embed.active || embed.external || !embed.so) return;
    if (embed.so != seenSo) {
        seenSo = embed.so;
        fn = (nsomod_completed_fn)dlsym(embed.so, NSOMOD_COMPLETED_ENTRY);
        announced = false;
    }
    if (!fn || announced || !fn()) return;
    announced = true;
    if (launchingGameIdx < 0 || launchingGameIdx >= ActiveGameCount()) return;
    const GameEntry *g = &ActiveGames()[launchingGameIdx];
    char key[MODES_KEY];
    Modes_KeyOf(g, key, sizeof key);
    if (!Modes_MarkDone(key)) return;
    /* the next game of this system in catalog order */
    const GameEntry *games = systems[currentSystem].games;
    int n = *systems[currentSystem].gameCount;
    for (int i = 0; i + 1 < n; i++)
        if (games[i].dir && !strcmp(games[i].dir, key)) {
            Notify_Show(modes.compOn ? TextFormat("Completed! Unlocked: %s", games[i + 1].title ? games[i + 1].title : "")
                                     : "Game completed!", (Texture2D){ 0 }, false);
            return;
        }
    Notify_Show("Game completed!", (Texture2D){ 0 }, false);
}

#endif /* NSO_MODES_UI_H */
