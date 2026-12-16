/* repo_ui.h - The PC Ports list's catalog helpers and the controller-connected tip. Part of main.c's
 * single translation unit: main.c includes it at this point of the file, after everything it uses. */
#ifndef NSO_REPO_UI_H
#define NSO_REPO_UI_H

/* Grid title of the game this repo builds (same system + dir), else its name. */

/* The controller-connected tip: a line in the bottom legend bar's own style (its font, size and ink),
 * a small picture of the pad plus "<pad> connected (Player N)", in the middle of the legend bar, for
 * PAD_NOTICE_SEC. No panel and no drop animation. */
static void PadNotice_Draw(Font font) {
    const CtlTip *tip;
    if (!Ctl_TipCurrent(&tip)) return;
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const float k = StatusHudK(sw, sh), fs = 44.0f * k, midBot = sh - 61.0f * k;
    Font f = slotFont.texture.id ? slotFont : font;
    const char *name = tip->name[0] ? tip->name : T(S_PAD_CONTROLLER);
    const char *text = tip->player > 0 ? TextFormat(T(tip->gone ? S_PAD_DISCONNECTED_PLAYER : S_PAD_CONNECTED_PLAYER), name, tip->player)
                                       : TextFormat(T(tip->gone ? S_PAD_DISCONNECTED : S_PAD_CONNECTED), name);
    Vector2 tm = MeasureTextEx(f, text, fs, 0.0f);
    float iconW = 64.0f * k, iconH = 44.0f * k, gap = 16.0f * k;
    float total = iconW + gap + tm.x, x = (sw - total) * 0.5f;
    Ctl_DrawType((Rectangle){ x, midBot - iconH * 0.5f, iconW, iconH }, tip->type, false, MENU_BG);
    StatusDrawText(f, text, x + iconW + gap, midBot, fs, STATUS_INK);
}

/* Repository entry that builds this game of the active system (same dir), or -1. */
static int Game_Repo(const GameEntry *g) {
    if (!g || !g->dir) return -1;
    for (int i = 0; i < nso_repo_count && i < NSO_REPO_MAX; i++) {
        if (strcmp(nso_repos[i].system, ActiveSystem()->platform->id) == 0
            && strcmp(nso_repos[i].dir, g->dir) == 0) return i;
    }
    return -1;
}

#endif
