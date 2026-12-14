#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* padmap_test.c - NES controller mapping: config, Mednafen words, ports' config.ini. */
#define LANG_IMPLEMENTATION
#include "padmap.h"
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* A taught pad for PadMap_DeriveJs: "y" (the Nintendo X) is button 3, "dpup" button 11, the rest button 0. */
static bool TaughtRaw(void *ctx, const char *sdl, bool onlyTaught, int *kind, int *idx)
{
    (void)ctx; (void)onlyTaught;
    *kind = PAD_JS_BUTTON;
    *idx = !strcmp(sdl, "y") ? 3 : !strcmp(sdl, "dpup") ? 11 : 0;
    return true;
}

int main(void)
{
    NesPadMap m, r;
    char buf[2048], val[200], *w[40];

    /* defaults: nothing is handed to the games */
    PadMap_NesDefaults(&m);
    CHECK(m.b[NES_BTN_A].key == KEY_X && m.b[NES_BTN_B].key == KEY_Z && m.b[NES_BTN_START].key == KEY_ENTER);
    CHECK(m.b[NES_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && m.b[NES_BTN_B].pad == GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
    CHECK(!m.custom && PadMap_MednafenWords(&m, buf, sizeof(buf), w, 40) == 0);
    PadMap_NesLoad(&r, "nes.rumble=1\nlanguage=pt\n");
    CHECK(!r.custom && r.b[NES_BTN_UP].key == KEY_UP);

    /* NSO's menus read the map's semantic buttons: directions, A / B / Start,
     * Details (X or C-up), Sort (Y or C-down), Sidebar (C-left). */
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_UP) == NES_BTN_UP);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_LEFT) == NES_BTN_LEFT);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_CONFIRM) == NES_BTN_A);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_BACK) == NES_BTN_B);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_START) == NES_BTN_START);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_DETAILS) == -1);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_SORT) == -1);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_SIDEBAR) == -1);
    CHECK(PadMap_MenuIndex(&PADSYS_SNES, PAD_MENU_DETAILS) == SNES_BTN_X);
    CHECK(PadMap_MenuIndex(&PADSYS_SNES, PAD_MENU_SORT) == SNES_BTN_Y);
    CHECK(PadMap_MenuIndex(&PADSYS_SNES, PAD_MENU_SIDEBAR) == -1);
    CHECK(PadMap_MenuIndex(&PADSYS_N64, PAD_MENU_DETAILS) == N64_BTN_CUP);
    CHECK(PadMap_MenuIndex(&PADSYS_N64, PAD_MENU_SORT) == N64_BTN_CDOWN);
    CHECK(PadMap_MenuIndex(&PADSYS_N64, PAD_MENU_SIDEBAR) == N64_BTN_CLEFT);
    CHECK(PadMap_MenuIndex(&PADSYS_GC, PAD_MENU_DETAILS) == GC_BTN_X);
    CHECK(PadMap_MenuIndex(&PADSYS_GC, PAD_MENU_SORT) == GC_BTN_Y);
    CHECK(PadMap_MenuIndex(&PADSYS_GC, PAD_MENU_SIDEBAR) == GC_BTN_CLEFT);
    CHECK(PadMap_MenuIndex(NULL, PAD_MENU_UP) == -1);
    CHECK(PadMap_MenuIndex(&PADSYS_NES, PAD_MENU_COUNT) == -1);

    /* names */
    CHECK(PadMap_KeyByName("left shift") == KEY_LEFT_SHIFT && PadMap_KeyByName("Z") == KEY_Z);
    CHECK(PadMap_KeyByName("Keypad 4") == KEY_KP_4 && PadMap_KeyByName("nope") == 0 && PadMap_KeyByName(NULL) == 0);
    CHECK(!PadMap_KeyBindable(KEY_ESCAPE) && !PadMap_KeyBindable(KEY_BACKSPACE) && !PadMap_KeyBindable(KEY_END));
    CHECK(PadMap_KeyBindable(KEY_RIGHT_SHIFT) && PadMap_KeyInfo(KEY_ENTER)->scan == 40);
    CHECK(PadMap_PadByName("dpup") == GAMEPAD_BUTTON_LEFT_FACE_UP && PadMap_PadByName("lefttrigger+") == GAMEPAD_BUTTON_LEFT_TRIGGER_2);
    CHECK(PadMap_PadByName("guide") == -1 && !PadMap_PadBindable(GAMEPAD_BUTTON_MIDDLE));
    CHECK(strcmp(PadMap_PadInfo(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)->label, "A") == 0);

    /* raw controls */
    {
        int kind, idx;
        CHECK(PadMap_JsParse("b12", &kind, &idx) && kind == PAD_JS_BUTTON && idx == 12);
        CHECK(PadMap_JsParse("a2-", &kind, &idx) && kind == PAD_JS_AXIS_NEG && idx == 2);
        CHECK(PadMap_JsParse("a3+", &kind, &idx) && kind == PAD_JS_AXIS_POS && idx == 3);
        CHECK(PadMap_JsParse("none", &kind, &idx) && kind == PAD_JS_NONE);
        CHECK(!PadMap_JsParse("b", &kind, &idx) && !PadMap_JsParse("a2", &kind, &idx) && !PadMap_JsParse("x1", &kind, &idx));
        CHECK(!PadMap_JsParse("b3x", &kind, &idx) && !PadMap_JsParse("b999", &kind, &idx));
    }

    /* config round trip, odd key names included */
    {
        char dir[] = "/tmp/nso-padmap-test-XXXXXX", path[256], text[8192];
        FILE *f;
        size_t n;
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof(path), "%s/nso.cfg", dir);
        f = fopen(path, "w");
        fputs("language=pt\nnes.rumble=1\n", f);
        fclose(f);
        m.b[NES_BTN_A].key = KEY_EQUAL;
        m.b[NES_BTN_B].key = KEY_BACKSLASH;
        m.b[NES_BTN_START].key = KEY_RIGHT_CONTROL;
        m.b[NES_BTN_UP].key = 0;
        m.b[NES_BTN_A].pad = GAMEPAD_BUTTON_RIGHT_TRIGGER_2;
        m.b[NES_BTN_B].pad = -1;
        m.b[NES_BTN_A].jsKind = PAD_JS_BUTTON; m.b[NES_BTN_A].jsIdx = 5;
        m.b[NES_BTN_LEFT].jsKind = PAD_JS_AXIS_NEG; m.b[NES_BTN_LEFT].jsIdx = 2;
        snprintf(m.joyId, sizeof(m.joyId), "00031234abcd81110004000d00000000");
        CHECK(PadMap_NesSave(&m, path));
        f = fopen(path, "r");
        n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = '\0';
        CHECK(strstr(text, "language=pt\n") && strstr(text, "nes.rumble=1\n"));
        CHECK(strstr(text, "nes.map.a.key==\n") && strstr(text, "nes.map.b.key=\\\n"));
        PadMap_NesLoad(&r, text);
        CHECK(r.custom && !memcmp(r.b, m.b, sizeof(m.b)) && !strcmp(r.joyId, m.joyId));
        CHECK(r.b[NES_BTN_UP].key == 0 && r.b[NES_BTN_B].pad == -1 && r.b[NES_BTN_START].key == KEY_RIGHT_CONTROL);
        CHECK(PadMap_NesClear(path));   /* back to the default, the other keys stay */
        f = fopen(path, "r");
        n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = '\0';
        CHECK(strstr(text, "nes.map") == NULL && strstr(text, "language=pt\n") && strstr(text, "nes.rumble=1\n"));
        PadMap_NesLoad(&r, text);
        CHECK(!r.custom && r.b[NES_BTN_A].key == KEY_X);
        CHECK(PadMap_NesClear("/nonexistent/nso.cfg"));
        {   /* one game's own map (Suspend Menu): over the system's, which stays; cleared, it inherits again */
            NesPadMap global, game;
            PadMap_NesDefaults(&global);
            global.b[NES_BTN_A].key = KEY_K;
            global.custom = true;
            CHECK(!PadMap_LoadGame(&PADSYS_NES, "nes.game.super-mario-bros", &global, &game, "language=pt\n"));
            CHECK(game.b[NES_BTN_A].key == KEY_K);   /* no override: the system's map */
            CHECK(!PadMap_LoadGame(&PADSYS_NES, "nes.game.super-mario-bros", &global, &game, NULL));
            CHECK(PadMap_SaveAs(&PADSYS_NES, "nes.game.super-mario-bros", &m, path));
            CHECK(PadMap_NesSave(&global, path));
            f = fopen(path, "r");
            n = fread(text, 1, sizeof(text) - 1, f);
            fclose(f);
            text[n] = '\0';
            CHECK(strstr(text, "nes.game.super-mario-bros.map.a.key==\n") && strstr(text, "nes.map.a.key=K\n"));
            CHECK(PadMap_LoadGame(&PADSYS_NES, "nes.game.super-mario-bros", &global, &game, text));
            CHECK(game.custom && !memcmp(game.b, m.b, sizeof(m.b)) && !strcmp(game.joyId, m.joyId));
            CHECK(!PadMap_LoadGame(&PADSYS_NES, "nes.game.zelda", &global, &game, text));   /* other games: global */
            CHECK(game.b[NES_BTN_A].key == KEY_K);
            CHECK(PadMap_ClearAs(&PADSYS_NES, "nes.game.super-mario-bros", path));
            f = fopen(path, "r");
            n = fread(text, 1, sizeof(text) - 1, f);
            fclose(f);
            text[n] = '\0';
            CHECK(!strstr(text, "nes.game.") && strstr(text, "nes.map.a.key=K\n") && strstr(text, "language=pt\n"));
            CHECK(!PadMap_LoadGame(&PADSYS_NES, "nes.game.super-mario-bros", &global, &game, text));
            CHECK(game.b[NES_BTN_A].key == KEY_K);
            CHECK(PadMap_NesClear(path));
        }
        unlink(path);
        rmdir(dir);
    }
    PadMap_NesLoad(&r, "nes.map.a.key=Nonsense\nnes.map.a.pad=zz\nnes.map.a.js=q\n");
    CHECK(r.custom && r.b[NES_BTN_A].key == KEY_X && r.b[NES_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT
          && r.b[NES_BTN_A].jsKind == PAD_JS_NONE);

    m.custom = true;

    /* Mednafen: the keyboard by scancode, the pad by js index and device id */
    PadMap_MednafenValue(&m.b[NES_BTN_A], m.joyId, val, sizeof(val));
    CHECK(strcmp(val, "keyboard 0x0 46 || joystick 0x00031234abcd81110004000d00000000 button_5") == 0);
    PadMap_MednafenValue(&m.b[NES_BTN_LEFT], m.joyId, val, sizeof(val));
    CHECK(strcmp(val, "keyboard 0x0 80 || joystick 0x00031234abcd81110004000d00000000 abs_2-") == 0);
    PadMap_MednafenValue(&m.b[NES_BTN_UP], m.joyId, val, sizeof(val));
    CHECK(strcmp(val, "") == 0);
    PadMap_MednafenValue(&m.b[NES_BTN_A], "", val, sizeof(val));
    CHECK(strcmp(val, "keyboard 0x0 46") == 0);
    {
        int n = PadMap_MednafenWords(&m, buf, sizeof(buf), w, 40);
        CHECK(n == 20 && strcmp(w[0], "-nes.input.port1.gamepad.up") == 0 && strcmp(w[1], "") == 0);
        CHECK(strcmp(w[14], "-nes.input.port1.gamepad.a") == 0 && strstr(w[15], "button_5") != NULL);
        CHECK(PadMap_MednafenWords(&m, buf, 40, w, 40) == 0 && PadMap_MednafenWords(&m, buf, sizeof(buf), w, 19) == 0);
    }

    /* the ports' config.ini: only player 1's two sections change */
    {
        const char *ini = "# settings\n[Display]\nWindowScale = 3\n[Keyboard.Player1]\nA = Z\nb = X\nselect = Tab\n"
                          "[Keyboard.Player2]\nA = Q\n[Gamepad.Player1]\nup = dpup\n[Rewind]\nEnabled = 1";
        char out[4096];
        PadMap_NesDefaults(&r);
        r.b[NES_BTN_A].key = KEY_SPACE;
        r.b[NES_BTN_A].pad = GAMEPAD_BUTTON_LEFT_TRIGGER_2;
        r.b[NES_BTN_B].pad = -1;
        CHECK(PadMap_IniMerge(ini, &r, out, sizeof(out)));
        CHECK(strstr(out, "# settings\n[Display]\nWindowScale = 3\n[Keyboard.Player1]\n"));
        CHECK(strstr(out, "[Keyboard.Player2]\nA = Q\n") && strstr(out, "[Rewind]\nEnabled = 1\n"));
        CHECK(strstr(out, "a = Space\nb = Z\nselect = Right Shift\n") != NULL || strstr(out, "a = Space\n") != NULL);
        CHECK(strstr(out, "b = Z\n") && strstr(out, "select = Right Shift\n") && strstr(out, "start = Return\n"));
        CHECK(strstr(out, "up = dpup\n") && strstr(out, "a = lefttrigger+\n") && strstr(out, "b = none\n"));
        CHECK(!strstr(out, "A = Z") && !strstr(out, "select = Tab"));
        {   /* each key once per section */
            int c = 0;
            for (const char *p = strstr(out, "start = "); p; p = strstr(p + 1, "start = ")) c++;
            CHECK(c == 2);
        }
        CHECK(!PadMap_IniMerge(ini, &r, out, 60));
        CHECK(PadMap_IniMerge(NULL, &r, out, sizeof(out)));   /* no file yet: both sections */
        CHECK(strstr(out, "[Keyboard.Player1]\n") == out && strstr(out, "[Gamepad.Player1]\n") != NULL);
        {   /* merging twice changes nothing */
            char again[4096];
            CHECK(PadMap_IniMerge(out, &r, again, sizeof(again)) && strcmp(out, again) == 0);
        }
    }

    /* SNES: twelve buttons for the games, ZL / ZR only kept in the config */
    {
        NesPadMap sm, sr;
        char dir[] = "/tmp/nso-padmap-test-XXXXXX", path[256], text[8192], out[4096], again[4096];
        FILE *f;
        size_t n;
        PadMap_Defaults(&PADSYS_SNES, &sm);
        CHECK(sm.b[SNES_BTN_A].key == KEY_X && sm.b[SNES_BTN_B].key == KEY_Z && sm.b[SNES_BTN_X].key == KEY_S);
        CHECK(sm.b[SNES_BTN_Y].key == KEY_A && sm.b[SNES_BTN_L].key == KEY_C && sm.b[SNES_BTN_R].key == KEY_V);
        CHECK(sm.b[SNES_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && sm.b[SNES_BTN_Y].pad == GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        CHECK(sm.b[SNES_BTN_ZR].pad == GAMEPAD_BUTTON_RIGHT_TRIGGER_2 && sm.b[SNES_BTN_ZL].key == 0);
        CHECK(PADSYS_SNES.btnA == SNES_BTN_A && PADSYS_SNES.btnZR == SNES_BTN_ZR && PADSYS_NES.btnZR == -1);
        CHECK(PadMap_MednafenWordsSys(&PADSYS_SNES, &sm, buf, sizeof(buf), w, 40) == 0);   /* default: nothing handed over */
        sm.custom = true;
        sm.b[SNES_BTN_Y].key = KEY_G;
        sm.b[SNES_BTN_L].key = 0;
        sm.b[SNES_BTN_ZL].key = KEY_Q;
        sm.b[SNES_BTN_X].jsKind = PAD_JS_BUTTON; sm.b[SNES_BTN_X].jsIdx = 7;
        snprintf(sm.joyId, sizeof(sm.joyId), "00031234abcd81110004000d00000000");
        {
            int k = PadMap_MednafenWordsSys(&PADSYS_SNES, &sm, buf, sizeof(buf), w, 40);
            CHECK(k == 24 && strcmp(w[0], "-snes.input.port1.gamepad.up") == 0);
            CHECK(strcmp(w[12], "-snes.input.port1.gamepad.y") == 0 && strcmp(w[13], "keyboard 0x0 10") == 0);
            CHECK(strcmp(w[16], "-snes.input.port1.gamepad.x") == 0 && strstr(w[17], "button_7") != NULL);
            CHECK(strcmp(w[20], "-snes.input.port1.gamepad.l") == 0 && strcmp(w[21], "") == 0);
            CHECK(PadMap_MednafenWordsSys(&PADSYS_SNES, &sm, buf, sizeof(buf), w, 23) == 0);
        }
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof(path), "%s/nso.cfg", dir);
        f = fopen(path, "w");
        fputs("language=pt\nnes.map.a.key=Q\n", f);
        fclose(f);
        CHECK(PadMap_Save(&PADSYS_SNES, &sm, path));
        f = fopen(path, "r");
        n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = '\0';
        CHECK(strstr(text, "snes.map.y.key=G\n") && strstr(text, "snes.map.zl.key=Q\n") && strstr(text, "snes.map.zr.pad=righttrigger+\n"));
        PadMap_Load(&PADSYS_SNES, &sr, text);
        CHECK(sr.custom && !memcmp(sr.b, sm.b, sizeof(sm.b)) && !strcmp(sr.joyId, sm.joyId));
        PadMap_NesLoad(&r, text);   /* the two systems do not share keys */
        CHECK(r.b[NES_BTN_A].key == KEY_Q && r.b[NES_BTN_UP].key == KEY_UP);
        CHECK(PadMap_Clear(&PADSYS_SNES, path));
        f = fopen(path, "r");
        n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = '\0';
        CHECK(!strstr(text, "snes.map") && strstr(text, "nes.map.a.key=Q\n") && strstr(text, "language=pt\n"));
        unlink(path);
        rmdir(dir);

        /* snesrecomp keybinds.ini: [player1] only, keyboard */
        {
            const char *ini = "# SNES\n[player1]\na = X\nb = Z\nl = C\n[player2]\na = None\n";
            CHECK(PadMap_SnesKeybinds(ini, &sm, out, sizeof(out)));
            CHECK(strstr(out, "[player1]\n") && strstr(out, "y = G\n") && strstr(out, "l = none\n") && strstr(out, "x = S\n"));
            CHECK(strstr(out, "[player2]\na = None\n") && !strstr(out, "zl"));
            CHECK(PadMap_SnesKeybinds(out, &sm, again, sizeof(again)) && strcmp(out, again) == 0);
            CHECK(PadMap_SnesKeybinds(NULL, &sm, out, sizeof(out)) && strstr(out, "[player1]\n") == out);
        }
        /* zelda3 / sm ini: the two Controls lines */
        {
            const char *ini = "[General]\nWindow = 1\n[KeyMap]\n#Controls = a, b\nControls = Up, Down, Left, Right, Right Shift, Return, x, z, s, a, c, v\n"
                              "CheatLife = w\n[GamepadMap]\nControls = DpadUp, DpadDown\nTurbo = L2\n[Other]\nx = 1\n";
            CHECK(PadMap_ZeldaMerge(ini, &sm, out, sizeof(out)));
            CHECK(strstr(out, "[General]\nWindow = 1\n[KeyMap]\n#Controls = a, b\n"));
            CHECK(strstr(out, ", Return, x, z, s, g, , c") == NULL);
            CHECK(strstr(out, "Return, x, z, s, g, , v\nCheatLife = w\n") != NULL);
            CHECK(strstr(out, "[GamepadMap]\nControls = DpadUp, DpadDown, DpadLeft, DpadRight, Back, Start, B, A, Y, X, Lb, Rb\nTurbo = L2\n[Other]\nx = 1\n"));
            CHECK(PadMap_ZeldaMerge(out, &sm, again, sizeof(again)) && strcmp(out, again) == 0);
            CHECK(PadMap_ZeldaMerge("", &sm, out, sizeof(out)) && strstr(out, "[KeyMap]\nControls = ") == out && strstr(out, "[GamepadMap]\nControls = "));
            CHECK(!PadMap_ZeldaMerge(ini, &sm, out, 50));
            PadMap_Defaults(&PADSYS_SNES, &sr);
            CHECK(PadMap_ZeldaMerge(ini, &sr, out, sizeof(out)));
            CHECK(strstr(out, "Controls = Up, Down, Left, Right, Right Shift, Return, x, z, s, a, c, v\n") != NULL);
        }
    }

    /* Mega Drive: the six-button pad, Mednafen's md gamepad6 */
    {
        PadSysMap mm, mr;
        char path[] = "/tmp/padmap_md_test.cfg", text[4096];
        FILE *f;
        size_t n;
        CHECK(PADSYS_MD.count == MD_BTN_COUNT && MD_BTN_COUNT == 12 && PADSYS_MD.btnA == MD_BTN_C && PADSYS_MD.btnB == MD_BTN_B);
        CHECK(!strcmp(PADMAP_MD_NAMES[MD_BTN_MODE], "mode") && !strcmp(PADMAP_MD_NAMES[MD_BTN_Z], "z") && PadMap_NameIndex(&PADSYS_MD, "c") == MD_BTN_C);
        PadMap_Defaults(&PADSYS_MD, &mm);
        CHECK(mm.b[MD_BTN_A].key == KEY_A && mm.b[MD_BTN_B].key == KEY_S && mm.b[MD_BTN_C].key == KEY_D);
        CHECK(mm.b[MD_BTN_X].key == KEY_Q && mm.b[MD_BTN_Y].key == KEY_W && mm.b[MD_BTN_Z].key == KEY_E);
        CHECK(mm.b[MD_BTN_START].key == KEY_ENTER && mm.b[MD_BTN_MODE].key == KEY_RIGHT_SHIFT);
        CHECK(mm.b[MD_BTN_START].pad == GAMEPAD_BUTTON_MIDDLE_RIGHT && mm.b[MD_BTN_MODE].pad == GAMEPAD_BUTTON_MIDDLE_LEFT);
        for (int i = 0; i < MD_BTN_COUNT; i++)   /* every button has its own pad button */
            for (int j = i + 1; j < MD_BTN_COUNT; j++) CHECK(mm.b[i].pad != mm.b[j].pad && mm.b[i].key != mm.b[j].key);
        CHECK(PadMap_MenuIndex(&PADSYS_MD, PAD_MENU_DETAILS) == MD_BTN_X && PadMap_MenuIndex(&PADSYS_MD, PAD_MENU_SORT) == MD_BTN_Y);
        CHECK(PadMap_MednafenWordsSys(&PADSYS_MD, &mm, buf, sizeof(buf), w, 40) == 0);   /* default: nothing handed over */
        CHECK(PadMap_MednafenTypeWords(&PADSYS_MD, 1, buf, sizeof(buf), w, 40) == 2);
        CHECK(!strcmp(w[0], "-md.input.port1") && !strcmp(w[1], "gamepad6"));
        CHECK(PadMap_MednafenTypeWords(&PADSYS_NES, 1, buf, sizeof(buf), w, 40) == 0);   /* the default type needs no word */
        CHECK(PadMap_MednafenTypeWords(&PADSYS_MD, 1, buf, 10, w, 40) == 0);
        mm.custom = true;
        mm.b[MD_BTN_Z].key = KEY_G;
        PadMap_Unbind(&mm.b[MD_BTN_MODE]);
        mm.b[MD_BTN_C].jsKind = PAD_JS_BUTTON; mm.b[MD_BTN_C].jsIdx = 4;
        snprintf(mm.joyId, sizeof(mm.joyId), "00031234abcd81110004000d00000000");
        {
            int k = PadMap_MednafenWordsPort(&PADSYS_MD, &mm, 2, buf, sizeof(buf), w, 40);
            CHECK(k == 26 && !strcmp(w[0], "-md.input.port2") && !strcmp(w[1], "gamepad6"));
            CHECK(!strcmp(w[2], "-md.input.port2.gamepad6.up") && !strcmp(w[3], "keyboard 0x0 82"));
            CHECK(!strcmp(w[14], "-md.input.port2.gamepad6.c") && strstr(w[15], "button_4") != NULL);
            CHECK(!strcmp(w[20], "-md.input.port2.gamepad6.z") && !strcmp(w[21], "keyboard 0x0 10"));
            CHECK(!strcmp(w[24], "-md.input.port2.gamepad6.mode") && !strcmp(w[25], ""));
            CHECK(PadMap_MednafenWordsSys(&PADSYS_MD, &mm, buf, sizeof(buf), w, 25) == 0);   /* too few words */
            CHECK(PadMap_MednafenWordsSys(&PADSYS_MD, &mm, buf, 40, w, 40) == 0);           /* too small a buffer */
        }
        remove(path);
        CHECK(PadMap_Save(&PADSYS_MD, &mm, path));
        f = fopen(path, "r");
        CHECK(f != NULL);
        n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        CHECK(strstr(text, "md.map.z.key=G\n") && strstr(text, "md.map.mode.key=none\n") && strstr(text, "md.map.mode.pad=none\n"));
        CHECK(strstr(text, "md.map.c.js=b4\n") && strstr(text, "md.map.start.pad=start\n"));
        PadMap_Load(&PADSYS_MD, &mr, text);
        CHECK(mr.custom && !memcmp(mr.b, mm.b, sizeof(mm.b)) && PadMap_Unbound(&mr.b[MD_BTN_MODE]));
        CHECK(PadMap_Clear(&PADSYS_MD, path));
        f = fopen(path, "r");
        n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        CHECK(!strstr(text, "md.map"));
        PadMap_Load(&PADSYS_MD, &mr, text);
        CHECK(!mr.custom && mr.b[MD_BTN_Z].key == KEY_E);
        remove(path);
    }

    /* N64: D-pad, stick directions, Start, A, B, Z, L, R, C buttons; nothing for Mednafen */
    {
        PadSysMap nm, nr;
        char path[] = "/tmp/padmap_n64_test.cfg", *text = NULL;
        FILE *f;
        long len;
        CHECK(PADSYS_N64.count == N64_BTN_COUNT && N64_BTN_COUNT <= PAD_MAX_BTN && PADSYS_N64.btnA == N64_BTN_A && PADSYS_N64.btnB == N64_BTN_B);
        PadMap_Defaults(&PADSYS_N64, &nm);
        CHECK(nm.b[N64_BTN_SUP].key == KEY_UP && nm.b[N64_BTN_CUP].key == KEY_I && nm.b[N64_BTN_Z].key == KEY_LEFT_SHIFT);
        CHECK(nm.b[N64_BTN_UP].key == 0 && nm.b[N64_BTN_UP].pad == GAMEPAD_BUTTON_LEFT_FACE_UP && nm.b[N64_BTN_SUP].pad == -1);
        CHECK(nm.b[N64_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && nm.b[N64_BTN_B].pad == GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        CHECK(strcmp(PADMAP_N64_NAMES[N64_BTN_CRIGHT], "cright") == 0 && strcmp(PADMAP_N64_NAMES[N64_BTN_SLEFT], "stickleft") == 0);
        nm.b[N64_BTN_Z].key = KEY_Q;
        nm.b[N64_BTN_CLEFT].key = KEY_G;
        nm.b[N64_BTN_SDOWN].jsKind = PAD_JS_AXIS_POS; nm.b[N64_BTN_SDOWN].jsIdx = 1;
        remove(path);
        CHECK(PadMap_Save(&PADSYS_N64, &nm, path));
        f = fopen(path, "r");
        CHECK(f != NULL);
        if (f) {
            fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
            text = calloc(1, (size_t)len + 1);
            CHECK(fread(text, 1, (size_t)len, f) == (size_t)len);
            fclose(f);
            CHECK(strstr(text, "n64.map.z.key=Q\n") && strstr(text, "n64.map.cleft.key=G\n") && strstr(text, "n64.map.stickdown.js=a1+\n"));
            PadMap_Load(&PADSYS_N64, &nr, text);
            CHECK(nr.custom && nr.b[N64_BTN_Z].key == KEY_Q && nr.b[N64_BTN_CLEFT].key == KEY_G && nr.b[N64_BTN_CUP].key == KEY_I);
            CHECK(nr.b[N64_BTN_SDOWN].jsKind == PAD_JS_AXIS_POS && nr.b[N64_BTN_SDOWN].jsIdx == 1);
            free(text);
        }
        CHECK(PadMap_Clear(&PADSYS_N64, path));
        f = fopen(path, "r");
        if (f) { char buf2[64] = { 0 }; CHECK(fread(buf2, 1, sizeof(buf2) - 1, f) == 0); fclose(f); }
        remove(path);
    }

    /* GameCube: D-pad, stick, Start, A, B, X, Y, Z, L / R digital and analog, C-stick. */
    {
        PadSysMap gm, gr;
        char path[] = "/tmp/padmap_gc_test.cfg", *text = NULL;
        FILE *f;
        long len;
        CHECK(PADSYS_GC.count == GC_BTN_COUNT && GC_BTN_COUNT <= PAD_MAX_BTN
              && PADSYS_GC.btnA == GC_BTN_A && PADSYS_GC.btnB == GC_BTN_B && PADSYS_GC.btnZR == -1);
        CHECK(strcmp(PADSYS_GC.id, "gamecube") == 0);
        PadMap_Defaults(&PADSYS_GC, &gm);
        CHECK(gm.b[GC_BTN_SUP].key == KEY_UP && gm.b[GC_BTN_CUP].key == KEY_I && gm.b[GC_BTN_Z].key == KEY_Q);
        CHECK(gm.b[GC_BTN_A].key == KEY_X && gm.b[GC_BTN_X].key == KEY_S && gm.b[GC_BTN_Y].key == KEY_A);
        CHECK(gm.b[GC_BTN_UP].key == 0 && gm.b[GC_BTN_UP].pad == GAMEPAD_BUTTON_LEFT_FACE_UP && gm.b[GC_BTN_SUP].pad == -1);
        CHECK(gm.b[GC_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && gm.b[GC_BTN_LA].pad == GAMEPAD_BUTTON_LEFT_TRIGGER_2);
        CHECK(strcmp(PADMAP_GC_NAMES[GC_BTN_RA], "ranalog") == 0 && strcmp(PADMAP_GC_NAMES[GC_BTN_CRIGHT], "cright") == 0);
        gm.b[GC_BTN_Z].key = KEY_G;
        gm.b[GC_BTN_LA].jsKind = PAD_JS_AXIS_POS; gm.b[GC_BTN_LA].jsIdx = 2;
        remove(path);
        CHECK(PadMap_Save(&PADSYS_GC, &gm, path));
        f = fopen(path, "r");
        CHECK(f != NULL);
        if (f) {
            fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
            text = calloc(1, (size_t)len + 1);
            CHECK(fread(text, 1, (size_t)len, f) == (size_t)len);
            fclose(f);
            CHECK(strstr(text, "gamecube.map.z.key=G\n") && strstr(text, "gamecube.map.lanalog.js=a2+\n"));
            CHECK(strstr(text, "nes.map.") == NULL && strstr(text, "n64.map.") == NULL);
            PadMap_Load(&PADSYS_GC, &gr, text);
            CHECK(gr.custom && gr.b[GC_BTN_Z].key == KEY_G && gr.b[GC_BTN_CUP].key == KEY_I);
            CHECK(gr.b[GC_BTN_LA].jsKind == PAD_JS_AXIS_POS && gr.b[GC_BTN_LA].jsIdx == 2);
            free(text);
        }
        CHECK(PadMap_Clear(&PADSYS_GC, path));
        f = fopen(path, "r");
        if (f) { char buf2[64] = { 0 }; CHECK(fread(buf2, 1, sizeof(buf2) - 1, f) == 0); fclose(f); }
        remove(path);
    }

    /* The live pad at launch: the same model on another bus / duplicate takes the map; another model not. */
    {
        PadSysMap live;
        memset(&live, 0, sizeof(live));
        live.custom = true;
        snprintf(live.joyId, sizeof(live.joyId), "00031234abcd01110008000f00000000");
        live.b[NES_BTN_A].jsKind = PAD_JS_BUTTON; live.b[NES_BTN_A].jsIdx = 0;
        live.b[NES_BTN_LEFT].jsKind = PAD_JS_AXIS_NEG; live.b[NES_BTN_LEFT].jsIdx = 6;
        CHECK(PadMap_BindLive(&live, "00051234abcd80010008000f00000001"));
        CHECK(strcmp(live.joyId, "00051234abcd80010008000f00000001") == 0);
        CHECK(live.b[NES_BTN_LEFT].jsIdx == 6 && live.b[NES_BTN_A].jsIdx == 0);
        PadMap_MednafenValue(&live.b[NES_BTN_A], live.joyId, val, sizeof(val));
        CHECK(strstr(val, "joystick 0x00051234abcd80010008000f00000001 button_0") != NULL);
        CHECK(!PadMap_BindLive(&live, "00035678ef0101140008000b00000000"));   /* another model */
        CHECK(!PadMap_BindLive(&live, "00051234abcd80010004000d00000000"));   /* other axes / buttons */
        CHECK(!PadMap_BindLive(&live, "short") && !PadMap_BindLive(NULL, live.joyId));
        CHECK(strcmp(live.joyId, "00051234abcd80010008000f00000001") == 0);
        CHECK(JsPad_IdField("00051234abcd80010008000f00000001", 1) == 0x1234 && JsPad_IdField("x", 1) == 0);
    }

    /* Mednafen port 2: the same map on the second pad */
    {
        PadSysMap pm;
        char pb[2048], *pw[40];
        PadMap_Defaults(&PADSYS_NES, &pm);
        pm.custom = true;
        snprintf(pm.joyId, sizeof(pm.joyId), "00051234abcd00010004000d00000001");
        pm.b[NES_BTN_A].jsKind = PAD_JS_BUTTON; pm.b[NES_BTN_A].jsIdx = 0;
        int k = PadMap_MednafenWordsPort(&PADSYS_NES, &pm, 2, pb, sizeof(pb), pw, 40);
        CHECK(k == 20 && strcmp(pw[0], "-nes.input.port2.gamepad.up") == 0);
        CHECK(strcmp(pw[14], "-nes.input.port2.gamepad.a") == 0 && strstr(pw[15], "joystick 0x00051234abcd00010004000d00000001 button_0"));
        CHECK(PadMap_MednafenWordsPort(&PADSYS_NES, &pm, 0, pb, sizeof(pb), pw, 40) == 0);
        CHECK(PadMap_MednafenWordsSys(&PADSYS_NES, &pm, pb, sizeof(pb), pw, 40) == 20 && strcmp(pw[0], "-nes.input.port1.gamepad.up") == 0);
    }

    /* Do Not Set Button: a game's unbound button saves as "none" and loads unbound, never the system's binding */
    {
        char dir[] = "/tmp/padmap_unbind_XXXXXX", path[256], text[16384];
        NesPadMap global, game, back;
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof(path), "%s/nso.cfg", dir);
        PadMap_NesDefaults(&global);
        game = global;
        PadMap_Unbind(&game.b[NES_BTN_B]);
        CHECK(PadMap_Unbound(&game.b[NES_BTN_B]) && !PadMap_Unbound(&game.b[NES_BTN_A]));
        CHECK(PadMap_SaveAs(&PADSYS_NES, "nes.game.super-mario-bros", &game, path));
        FILE *f = fopen(path, "r");
        size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        CHECK(strstr(text, "nes.game.super-mario-bros.map.b.key=none\n") && strstr(text, "nes.game.super-mario-bros.map.b.pad=none\n")
              && strstr(text, "nes.game.super-mario-bros.map.b.js=none\n"));
        CHECK(PadMap_LoadGame(&PADSYS_NES, "nes.game.super-mario-bros", &global, &back, text));
        CHECK(PadMap_Unbound(&back.b[NES_BTN_B]) && back.b[NES_BTN_A].key == KEY_X);
        char pb[2048], *pw[40], val[160];
        PadMap_MednafenValue(&back.b[NES_BTN_B], back.joyId, val, sizeof(val));
        CHECK(val[0] == '\0');   /* Mednafen: nothing bound */
        CHECK(PadMap_MednafenWords(&back, pb, sizeof(pb), pw, 40) == 20 && !strcmp(pw[12], "-nes.input.port1.gamepad.b") && !pw[13][0]);
        unlink(path);
        rmdir(dir);
    }
    /* a taught pad: an unbound button stays unbound, a remapped one follows its own pad button */
    {
        PadSysMap m;
        PadMap_NesDefaults(&m);
        PadMap_Unbind(&m.b[NES_BTN_B]);
        m.b[NES_BTN_A].pad = GAMEPAD_BUTTON_RIGHT_FACE_UP;   /* A on the pad's X */
        PadMap_DeriveJs(&PADSYS_NES, &m, TaughtRaw, NULL);
        CHECK(PadMap_Unbound(&m.b[NES_BTN_B]));
        CHECK(m.b[NES_BTN_A].pad == GAMEPAD_BUTTON_RIGHT_FACE_UP && m.b[NES_BTN_A].jsKind == PAD_JS_BUTTON && m.b[NES_BTN_A].jsIdx == 3);
        CHECK(m.b[NES_BTN_UP].jsKind == PAD_JS_BUTTON && m.b[NES_BTN_UP].jsIdx == 11);
    }
    /* turbo in a port: a held button is pressed 3 frames, released 3, and a plain button never gaps */
    CHECK(PadMap_TurboPress(true, true, 0) && PadMap_TurboPress(true, true, 2) && !PadMap_TurboPress(true, true, 3));
    CHECK(!PadMap_TurboPress(true, true, 5) && PadMap_TurboPress(true, true, 6));
    CHECK(PadMap_TurboPress(true, false, 3) && !PadMap_TurboPress(false, true, 0));

    /* NES turbo: a game's A / B saved as "1" (removed when off), kept with the system's map, cleared by Reset */
    {
        char dir[] = "/tmp/padmap_turbo_XXXXXX", path[256], text[16384], pb[4096], *pw[40];
        const char *pre = "nes.game.contra";
        NesPadMap global, game, back;
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof(path), "%s/nso.cfg", dir);
        PadMap_NesDefaults(&global);
        global.b[NES_BTN_A].key = KEY_C;
        game = global;
        game.turbo[0] = true;
        CHECK(PadMap_SaveTurbo(&PADSYS_NES, pre, &game, path));
        FILE *f = fopen(path, "r");
        size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        CHECK(!strcmp(text, "nes.game.contra.turbo_a=1\n"));   /* B off: no key, and no map keys */
        CHECK(!PadMap_LoadGame(&PADSYS_NES, pre, &global, &back, text));   /* no map of its own: the system's, with turbo */
        CHECK(back.turbo[0] && !back.turbo[1] && back.custom && back.b[NES_BTN_A].key == KEY_C);
        game.turbo[1] = true;
        CHECK(PadMap_SaveTurbo(&PADSYS_NES, pre, &game, path));
        f = fopen(path, "r");
        n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        PadMap_LoadAs(&PADSYS_NES, pre, &back, text);
        CHECK(back.turbo[0] && back.turbo[1] && !back.custom);
        /* Mednafen: A / B on rapid_a / rapid_b, the plain one emptied; the other game's off clears rapid_* */
        game.turbo[1] = false;
        game.custom = true;
        char val[160], valB[160];
        PadMap_MednafenValue(&game.b[NES_BTN_A], game.joyId, val, sizeof(val));
        PadMap_MednafenValue(&game.b[NES_BTN_B], game.joyId, valB, sizeof(valB));
        int k = PadMap_MednafenWords(&game, pb, sizeof(pb), pw, 40);
        CHECK(k == 20 && !strcmp(pw[12], "-nes.input.port1.gamepad.b") && !strcmp(pw[13], valB) && valB[0]);
        CHECK(!strcmp(pw[14], "-nes.input.port1.gamepad.a") && !pw[15][0]);
        CHECK(!strcmp(pw[16], "-nes.input.port1.gamepad.rapid_a") && !strcmp(pw[17], val) && val[0]);
        CHECK(!strcmp(pw[18], "-nes.input.port1.gamepad.rapid_b") && !pw[19][0]);
        game.turbo[0] = false;
        game.turbo[1] = true;
        k = PadMap_MednafenWords(&game, pb, sizeof(pb), pw, 40);
        CHECK(k == 20 && !strcmp(pw[14], "-nes.input.port1.gamepad.a") && !strcmp(pw[15], val));
        CHECK(!strcmp(pw[12], "-nes.input.port1.gamepad.b") && !pw[13][0]);
        CHECK(!strcmp(pw[16], "-nes.input.port1.gamepad.rapid_a") && !pw[17][0]);
        CHECK(!strcmp(pw[18], "-nes.input.port1.gamepad.rapid_b") && !strcmp(pw[19], valB));
        game.turbo[1] = false;
        k = PadMap_MednafenWords(&game, pb, sizeof(pb), pw, 40);
        CHECK(k == 20 && !strcmp(pw[15], val) && !pw[17][0] && pw[13][0] && !pw[19][0]);   /* off: a / b set, rapid_* cleared */
        /* the live hand-over (a running Mednafen game): the same words as "setting value" lines, turbo B and a remap */
        {
            static char live[8192], want[512];
            game.turbo[1] = true;
            k = PadMap_MednafenWords(&game, pb, sizeof(pb), pw, 40);
            CHECK(PadMap_LiveText(pw, k, live, sizeof(live)) > 0);
            snprintf(want, sizeof(want), "nes.input.port1.gamepad.b \nnes.input.port1.gamepad.a %s\n", val);
            CHECK(strstr(live, want) != NULL);
            snprintf(want, sizeof(want), "\nnes.input.port1.gamepad.rapid_a \nnes.input.port1.gamepad.rapid_b %s\n", valB);
            CHECK(strstr(live, want) != NULL && live[strlen(live) - 1] == '\n' && live[0] != '-');
            game.turbo[1] = false;
            PadBind keep = game.b[NES_BTN_A];
            game.b[NES_BTN_A] = game.b[NES_BTN_B];   /* A remapped to what B has */
            k = PadMap_MednafenWords(&game, pb, sizeof(pb), pw, 40);
            CHECK(PadMap_LiveText(pw, k, live, sizeof(live)) > 0);
            snprintf(want, sizeof(want), "nes.input.port1.gamepad.b %s\nnes.input.port1.gamepad.a %s\n", valB, valB);
            CHECK(strstr(live, want) != NULL && strstr(live, "nes.input.port1.gamepad.rapid_b \n") != NULL);
            game.b[NES_BTN_A] = keep;
            CHECK(PadMap_LiveText(pw, k, live, 16) == -1 && PadMap_LiveText(pw, 0, live, sizeof(live)) == 0 && !live[0]);
        }
        /* the default map hands its words over too: after a turbo game the plain a / b come back, rapid_* empty */
        {
            NesPadMap def;
            char dv[160];
            PadMap_NesDefaults(&def);
            PadMap_MednafenValue(&def.b[NES_BTN_B], def.joyId, dv, sizeof(dv));
            k = PadMap_MednafenDefaultWords(pb, sizeof(pb), pw, 40);
            CHECK(k == 20 && !strcmp(pw[12], "-nes.input.port1.gamepad.b") && !strcmp(pw[13], dv) && dv[0]);
            CHECK(!strcmp(pw[18], "-nes.input.port1.gamepad.rapid_b") && !pw[19][0] && !pw[17][0]);
            CHECK(PadMap_MednafenDefaultWords(pb, 20, pw, 40) == 0 && PadMap_MednafenDefaultWords(pb, sizeof(pb), pw, 19) == 0);
        }
        /* Reset drops the turbo keys with the map's, leaving the rest of the file */
        CHECK(PadMap_SaveTurbo(&PADSYS_NES, pre, &(PadSysMap){ .turbo = { true, true } }, path));
        CHECK(Cfg_SaveKey(path, "language", "en"));
        CHECK(PadMap_ClearAs(&PADSYS_NES, pre, path));
        f = fopen(path, "r");
        n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
        if (f) fclose(f);
        text[n] = '\0';
        CHECK(!strcmp(text, "language=en\n"));
        PadMap_LoadGame(&PADSYS_NES, pre, &global, &back, text);
        CHECK(!back.turbo[0] && !back.turbo[1] && !back.custom);
        unlink(path);
        rmdir(dir);
    }
    /* per-game legends, else NULL (the plain button name) */
    CHECK(!strcmp(PadMap_Legend("nes", "super-mario-bros", NES_BTN_A), "Jump"));
    CHECK(!strcmp(PadMap_Legend("nes", "super-mario-bros", NES_BTN_B), "Run / Fireball"));
    CHECK(PadMap_Legend("nes", "zelda", NES_BTN_A) == NULL && PadMap_Legend("snes", "super-mario-bros", NES_BTN_A) == NULL);
    CHECK(PadMap_Legend("nes", "super-mario-bros", NES_BTN_COUNT) == NULL && PadMap_Legend(NULL, NULL, 0) == NULL);

    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("padmap_test: ok");
    return 0;
}
