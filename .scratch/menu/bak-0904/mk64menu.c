/* Main menu (MAIN_MENU), C23 + raylib.
 *
 * Behaviour follows the game's main menu: player count columns, game mode rows,
 * the CC / time trials sub list, OK, L option and R data, the flashing selection
 * boxes and the squeeze in / out of items. The texture layout tables (MenuTexture)
 * come from the game's src/data/textures.c, compiled from the user's own
 * SpaghettiKart checkout by build.sh; the pixels come from mk64.o2r. */
#include "mk64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Same layout as the game's MenuTexture; textureData holds the "__OTR__..." resource name. */
typedef struct {
    int32_t type;
    const char *name;
    uint16_t width, height;
    int16_t dx, dy;
    uint16_t size;
} MenuTex;

extern MenuTex seg2_blue_sky_background_texture[], seg2_game_select_texture[];
extern MenuTex seg2_menu_1p_column[], seg2_menu_2p_column[], seg2_menu_3p_column[], seg2_menu_4p_column[];
extern MenuTex D_020047DC[], D_02004804[], D_0200482C[], D_02004854[];
extern MenuTex D_0200487C[], seg2_textureMenuLOption[], seg2_textureMenuRData[];
extern MenuTex seg2_50_CC_texture[], seg2_100_CC_texture[], seg2_150_CC_texture[], seg2_extra_CC_texture[];
extern MenuTex D_020049E4[], seg2_data_texture[];

/* Item kinds, numbered as the game's menu item types. */
enum {
    IT_GAME_SELECT = 0x0A, IT_1P, IT_2P, IT_3P, IT_4P, IT_OK, IT_OPTION, IT_DATA,
    IT_50CC, IT_100CC, IT_150CC, IT_EXTRA_CC, IT_016, IT_017, IT_TT_BEGIN, IT_TT_DATA,
    IT_01B = 0x1B, IT_BACKGROUND = 0x23,
};

/* gMainMenuSelection */
enum { SEL_NONE, SEL_OPTION, SEL_DATA, SEL_PLAYER, SEL_MODE, SEL_SUB, SEL_OK, SEL_OK_BACK, SEL_SUB_BACK };
enum { GRAND_PRIX, TIME_TRIALS, VERSUS, BATTLE };

static const uint32_t SND_CURSOR = 0x49008000, SND_SELECT = 0x49008001, SND_BACK = 0x49008002,
                      SND_OK_CLICKED = 0x49008016, SND_GP = 0x4900900A, SND_TT = 0x4900900B,
                      SND_VERSUS = 0x4900900C, SND_BATTLE = 0x4900900D, SND_SELECT_LEVEL = 0x4900900E,
                      SND_OK = 0x4900900F, SND_OPTION = 0x49009010, SND_DATA = 0x49009011;
enum { MUSIC_MAIN_MENU = 2 };

/* Rows below each player column (index = columns - 1), game modes per column, sub rows per mode. */
static const int8_t mode_rows_last[4] = { 1, 2, 1, 1 };
static const int32_t modes[4][3] = {
    { GRAND_PRIX, TIME_TRIALS, 0 }, { GRAND_PRIX, VERSUS, BATTLE }, { VERSUS, BATTLE, 0 }, { VERSUS, BATTLE, 0 },
};
static const int8_t sub_last[4][3] = { { 2, 1, 0 }, { 2, 2, 0 }, { 2, 0, 0 }, { 2, 0, 0 } };
static const int8_t sub_last_extra[4][3] = { { 3, 1, 0 }, { 3, 3, 0 }, { 3, 0, 0 }, { 3, 0, 0 } };

/* Home positions of the items GAME_SELECT .. DATA, and the sub list offsets from the chosen column. */
static const struct { int16_t x, y; } home[8] = {
    { 0x3d, 0x11 }, { 0x15, 0x3e }, { 0x5c, 0x3e }, { 0xa3, 0x3e }, { 0xea, 0x3e }, { 0x10a, 0xc8 }, { 0x15, 0xc8 }, { 0x55, 0xc8 },
};
static const struct { int16_t x, y; } sub_offset[4] = { { 0x40, 0x41 }, { 0x40, 0x53 }, { 0x40, 0x65 }, { 0x40, 0x77 } };
/* How the OK item animates for each selection: 0 shown, 1 hidden, 2 squeeze in, 3 squeeze out. */
static const int8_t ok_anim[8] = { 3, 3, 3, 2, 0, 2, 2, 1 };
static const Color bg_tint = { 0xff, 0xaf, 0xaf, 0xff };

typedef struct {
    int type;
    int x, y;
    int state;
    int param1, param2;
    bool visible;
    int priority;
} Item;

enum { MAX_ITEMS = 24, MAX_TEX = 48 };

static struct {
    Archive *ar;
    struct { const char *name; Texture2D tex; } tex[MAX_TEX];
    int tex_count;
    Texture2D background;
    Item items[MAX_ITEMS];
    int item_count;
    int sel;
    int players;               /* gPlayerCount */
    int mode_col[4];           /* gGameModeMenuColumn */
    int sub_col[4][3];         /* gGameModeSubMenuColumn */
    int timing;                /* gMenuTimingCounter */
    int flash;                 /* gCycleFlashMenu */
    int trans_type, trans_time, trans_dur;
    int fade_kind;             /* gMenuFadeType: where the fade out leads */
    int result;
    bool extra;                /* has_unlocked_extra_mode: needs save data, off for now */
} M;

static Texture2D tex_of(const char *otr) {
    for (int i = 0; i < M.tex_count; i++) {
        if (M.tex[i].name == otr) return M.tex[i].tex;
    }
    Texture2D t = {0};
    if (M.tex_count >= MAX_TEX) return t;
    const char *n = strncmp(otr, "__OTR__", 7) == 0 ? otr + 7 : otr;
    t = otr_load_texture(M.ar, n, false);
    if (!t.id) fprintf(stderr, "menu: missing texture %s\n", n);
    M.tex[M.tex_count].name = otr;
    M.tex[M.tex_count].tex = t;
    M.tex_count++;
    return t;
}

static void preload(const MenuTex *m) {
    for (; m->name; m++) tex_of(m->name);
}

static const MenuTex *column_tex(int i) {
    static MenuTex *const t[4] = { seg2_menu_1p_column, seg2_menu_2p_column, seg2_menu_3p_column, seg2_menu_4p_column };
    return t[i];
}
static const MenuTex *column_mark(int i) {
    static MenuTex *const t[4] = { D_020047DC, D_02004804, D_0200482C, D_02004854 };
    return t[i];
}
static const MenuTex *cc_tex(int i) {
    static MenuTex *const t[4] = { seg2_50_CC_texture, seg2_100_CC_texture, seg2_150_CC_texture, seg2_extra_CC_texture };
    return t[i];
}
static const MenuTex *tt_tex(int i) { return i == 0 ? D_020049E4 : seg2_data_texture; }

bool menu_load(Archive *a) {
    M.ar = a;
    Image bg = otr_load_image(a, "textures/texture_tkmk00/background_blue_sky", true);
    if (!bg.data) {
        fprintf(stderr, "menu: missing background\n");
        return false;
    }
    /* drawn in grayscale mode: texel intensity times the menu's background color */
    unsigned char *p = bg.data;
    for (int i = 0; i < bg.width * bg.height; i++, p += 4) {
        float in = (p[0] + p[1] + p[2]) / 3.0f / 255.0f;
        p[0] = (unsigned char)(in * bg_tint.r + 0.5f);
        p[1] = (unsigned char)(in * bg_tint.g + 0.5f);
        p[2] = (unsigned char)(in * bg_tint.b + 0.5f);
    }
    M.background = otr_texture_from_image(bg);
    UnloadImage(bg);
    preload(seg2_game_select_texture);
    for (int i = 0; i < 4; i++) {
        preload(column_tex(i));
        preload(column_mark(i));
        preload(cc_tex(i));
    }
    preload(D_0200487C);
    preload(seg2_textureMenuLOption);
    preload(seg2_textureMenuRData);
    preload(D_020049E4);
    preload(seg2_data_texture);
    return true;
}

void menu_unload(void) {
    for (int i = 0; i < M.tex_count; i++) UnloadTexture(M.tex[i].tex);
    UnloadTexture(M.background);
    M.tex_count = 0;
}

static void add_item(int type, int x, int y, int priority) {
    if (M.item_count >= MAX_ITEMS) return;
    Item *it = &M.items[M.item_count++];
    *it = (Item){ .type = type, .x = x, .y = y, .visible = true, .priority = priority };
    if (type == IT_OK) it->param1 = 0x20;
}

static void start_fade(int type, int dur) {
    M.trans_type = type;
    M.trans_dur = dur < 1 ? 1 : (dur > 0xFF ? 0xFF : dur);
    M.trans_time = 0;
}

void menu_begin(void) {
    M.item_count = 0;
    M.result = MENU_STAY;
    add_item(IT_BACKGROUND, 0, 0, 2);
    add_item(IT_GAME_SELECT, 0x15E, 0x11, 6);
    add_item(IT_4P, 0x15E, 0x3E, 6);
    add_item(IT_3P, 0x15E, 0x3E, 6);
    add_item(IT_2P, 0x15E, 0x3E, 6);
    add_item(IT_1P, 0x15E, 0x3E, 6);
    add_item(IT_OK, 0x15E, 0xC8, 6);
    add_item(IT_DATA, 0x15E, 0xC8, 6);
    add_item(IT_OPTION, 0x15E, 0xC8, 6);
    if (M.extra) add_item(IT_EXTRA_CC, 0, 0, 6);
    add_item(IT_150CC, 0, 0, 6);
    add_item(IT_100CC, 0, 0, 6);
    add_item(IT_50CC, 0, 0, 6);
    add_item(IT_TT_DATA, 0, 0, 6);
    add_item(IT_TT_BEGIN, 0, 0, 6);
    add_item(IT_01B, 0, 0, 12);
    /* coming from the title: gMenuFadeType MAIN */
    M.sel = SEL_PLAYER;
    M.players = 1;
    M.timing = 0;
    start_fade(1, 0x14); /* setup_menus: fade in from black over 20 frames */
    game_audio_play_sequence(MUSIC_MAIN_MENU);
}

static int cur_mode(void) { return modes[M.players - 1][M.mode_col[M.players - 1]]; }
static void reset_flash(void) { M.flash = 0x20; }
static bool fading(void) { return M.trans_type == 2 || M.trans_type == 3 || M.trans_type == 4 || M.trans_type == 7; }

/* ---- main_menu_act ---------------------------------------------------------------------- */

static void act(Pad pad) {
    uint16_t in = pad.pressed | pad.stick_pressed;
    if (in & BTN_START) in |= BTN_A;
    if (fading()) return;
    int pc = M.players - 1;
    switch (M.sel) {
    case SEL_PLAYER:
        if ((in & BTN_DR) && M.players < 4) {
            M.players++;
            reset_flash();
            game_audio_play_sfx(SND_CURSOR);
        }
        if ((in & BTN_DL) && M.players >= 2) {
            M.players--;
            reset_flash();
            game_audio_play_sfx(SND_CURSOR);
        }
        if (in & BTN_B) {
            start_fade(3, 0x14);
            game_audio_fade_out_sequence(0x19);
            M.fade_kind = MENU_TO_TITLE;
            game_audio_play_sfx(SND_BACK);
        } else if (in & BTN_A) {
            M.sel = SEL_MODE;
            reset_flash();
            game_audio_play_sfx(SND_SELECT);
        } else if (in & BTN_L) {
            M.sel = SEL_OPTION;
            start_fade(2, 10);
            M.fade_kind = MENU_TO_OPTIONS;
            game_audio_play_sfx(SND_OPTION);
        } else if (in & BTN_R) {
            M.sel = SEL_DATA;
            start_fade(2, 10);
            M.fade_kind = MENU_TO_DATA;
            game_audio_play_sfx(SND_DATA);
        }
        break;
    case SEL_MODE:
        if ((in & BTN_DD) && M.mode_col[pc] < mode_rows_last[pc]) {
            M.mode_col[pc]++;
            reset_flash();
            game_audio_play_sfx(SND_CURSOR);
        }
        if ((in & BTN_DU) && M.mode_col[pc] > 0) {
            M.mode_col[pc]--;
            reset_flash();
            game_audio_play_sfx(SND_CURSOR);
        }
        if (in & BTN_B) {
            M.sel = SEL_PLAYER;
            reset_flash();
            game_audio_play_sfx(SND_BACK);
        } else if (in & BTN_A) {
            switch (cur_mode()) {
            case GRAND_PRIX: M.sel = SEL_SUB; game_audio_play_sfx(SND_GP); break;
            case VERSUS: M.sel = SEL_SUB; game_audio_play_sfx(SND_VERSUS); break;
            case TIME_TRIALS: M.sel = SEL_SUB; game_audio_play_sfx(SND_TT); break;
            case BATTLE: M.sel = SEL_OK; game_audio_play_sfx(SND_BATTLE); break;
            default: M.sel = SEL_OK; break;
            }
            reset_flash();
            M.timing = 0;
        }
        break;
    case SEL_SUB:
    case SEL_SUB_BACK: {
        M.timing++;
        if ((M.timing == 100 || M.timing % 300 == 0) && (cur_mode() == GRAND_PRIX || cur_mode() == VERSUS)) {
            game_audio_play_sfx(SND_SELECT_LEVEL);
        }
        int *sub = &M.sub_col[pc][M.mode_col[pc]];
        if ((in & BTN_DU) && *sub > 0) {
            (*sub)--;
            reset_flash();
            game_audio_play_sfx(SND_CURSOR);
        }
        if (in & BTN_DD) {
            int last = (M.extra ? sub_last_extra : sub_last)[pc][M.mode_col[pc]];
            if (*sub < last) {
                (*sub)++;
                reset_flash();
                game_audio_play_sfx(SND_CURSOR);
            }
        }
        if (in & BTN_B) {
            M.sel = SEL_MODE;
            reset_flash();
            game_audio_play_sfx(SND_BACK);
        } else if (in & BTN_A) {
            reset_flash();
            if (M.players == 1 && M.mode_col[0] == 1 && *sub == 1) { /* time trials DATA */
                start_fade(2, 10);
                M.fade_kind = MENU_TO_DATA;
                game_audio_play_sfx(SND_DATA);
            } else {
                M.sel = SEL_OK;
                game_audio_play_sfx(SND_SELECT);
                M.timing = 0;
            }
        }
        break;
    }
    case SEL_OK:
    case SEL_OK_BACK:
        M.timing++;
        if (M.timing == 60 || M.timing % 300 == 0) game_audio_play_sfx(SND_OK);
        if (in & BTN_B) {
            M.sel = cur_mode() == BATTLE ? SEL_MODE : SEL_SUB;
            reset_flash();
            game_audio_play_sfx(SND_BACK);
            M.timing = 0;
        } else if (in & BTN_A) {
            start_fade(2, 10);
            M.fade_kind = MENU_TO_PLAYER_SELECT;
            game_audio_play_sfx(SND_OK_CLICKED);
        }
        break;
    default:
        break;
    }
}

/* ---- item motion ------------------------------------------------------------------------ */

static int ease_step(int from, int to) { /* a quarter of the way, at least 1, at most 16 */
    int d = to - from;
    if (d > 0) {
        d = d / 4 + 1;
        if (d > 16) d = 16;
    } else if (d < 0) {
        d = d / 4 - 1;
        if (d < -16) d = -16;
    }
    return from + d;
}

static void ease_to(Item *it, int x, int y) {
    it->x = ease_step(it->x, x);
    it->y = ease_step(it->y, y);
}

/* the sub list slides out sideways at 8..16 px a frame */
static void slide_x(Item *it, int x) {
    int d = x - it->x;
    if (d > 0) {
        d = d / 4 + 1;
        if (d > 16) d = 16;
        if (d < 8) d = 8;
        it->x += d;
        if (it->x > x) it->x = x;
    } else if (d < 0) {
        d = d / 4 - 1;
        if (d < -8) d = -8;
        it->x += d;
        if (it->x < x) it->x = x;
    }
}

static bool going_back(void) { return M.sel == SEL_OK_BACK || M.sel == SEL_SUB_BACK; }

static void go_home(Item *it) {
    int i = it->type - IT_GAME_SELECT;
    if (going_back()) {
        it->x = home[i].x;
        it->y = home[i].y;
    } else {
        ease_to(it, home[i].x, home[i].y);
    }
}

static void shrink_param(Item *it) { /* squeeze in: param1 toward 0 */
    if (it->param1 > 0) {
        it->param1 = it->param1 - it->param1 / 12 - 2;
        if (it->param1 < 0) it->param1 = 0;
    }
}
static void grow_param(Item *it) { /* squeeze out: param1 toward 0x20 */
    if (it->param1 < 0x20) {
        it->param1 += 2;
        if (it->param1 > 0x20) it->param1 = 0x20;
    }
}

static bool is_chosen_column(const Item *it) { return it->type == M.players + 0x0A; }

/* columns and L/R while choosing the player count */
static void item_idle(Item *it) {
    switch (it->state) {
    case 0: go_home(it); break;
    case 1:
        go_home(it);
        it->state = 4;
        [[fallthrough]];
    case 4:
        if (it->param1 > 0) {
            shrink_param(it);
        } else {
            it->param1 = 0;
            it->state = 0;
        }
        break;
    case 2: it->state = 3; break;
    default: break;
    }
}

/* columns and L/R once a column is chosen: the others squeeze out */
static void item_chosen(Item *it) {
    switch (it->state) {
    case 0:
        go_home(it);
        it->state = is_chosen_column(it) ? 2 : 1;
        break;
    case 4:
        if (is_chosen_column(it)) {
            it->state = 2;
            it->param1 = 0;
            break;
        }
        it->state = 1;
        [[fallthrough]];
    case 1:
        go_home(it);
        if (going_back()) it->param1 = 0x20;
        else grow_param(it);
        break;
    case 3:
        if (is_chosen_column(it)) it->state = 2;
        break;
    default: break;
    }
}

static void column_motion(Item *it) {
    it->priority = is_chosen_column(it) ? 10 : 6;
    if (it->state == 2) {
        if (going_back()) {
            it->x = 0x80;
            it->y = 0x3E;
        } else {
            ease_to(it, 0x80, 0x3E);
        }
    } else if (it->state == 3) {
        int i = it->type - IT_GAME_SELECT;
        ease_to(it, home[i].x, home[i].y);
        if (it->x == home[i].x && it->y == home[i].y) it->state = 0;
    }
}

static Item *chosen_column(void) {
    for (int i = 0; i < M.item_count; i++) {
        if (is_chosen_column(&M.items[i])) return &M.items[i];
    }
    return &M.items[0];
}

/* CC rows (GP / VS) and BEGIN / DATA (time trials) under the chosen game mode */
static void sub_item(Item *it) {
    int base, m1, m2;
    if (it->type <= IT_EXTRA_CC) { base = IT_50CC; m1 = GRAND_PRIX; m2 = VERSUS; }
    else if (it->type <= IT_017) { base = IT_016; m1 = VERSUS; m2 = VERSUS; }
    else { base = IT_TT_BEGIN; m1 = TIME_TRIALS; m2 = TIME_TRIALS; }
    int mode = cur_mode(), pc = M.players - 1;
    bool mine = mode == m1 || mode == m2;
    bool in_mode = M.sel == SEL_MODE || M.sel == SEL_SUB || M.sel == SEL_OK || going_back();
    const Item *col = chosen_column();
    int ox = sub_offset[it->type - base].x, oy = sub_offset[it->type - base].y;
    switch (it->state) {
    case 0:
        if (!mine) {
            it->visible = false;
            break;
        }
        it->param2 = M.mode_col[pc];
        if (M.sel == SEL_MODE || M.sel == SEL_SUB || M.sel == SEL_OK) {
            it->visible = true;
            it->x = col->x;
            it->y = M.mode_col[pc] * 0x12 + col->y + 0x41;
            it->param1 = 0;
            it->state = 1;
        } else if (going_back()) {
            it->x = col->x + ox;
            it->y = M.mode_col[pc] * 0x12 + col->y + oy;
            it->param1 = it->y - col->y;
            it->visible = true;
            it->state = 2;
        } else {
            it->visible = false;
        }
        break;
    case 1:
        if (!in_mode || !mine) {
            it->visible = false;
            it->state = 0;
            break;
        }
        if (it->param2 != M.mode_col[pc]) it->state = 0;
        it->x = col->x + it->param1;
        slide_x(it, col->x + ox);
        it->param1 = it->x - col->x;
        if (it->param1 == ox) {
            it->state = 2;
            it->param1 = it->y - col->y;
        }
        break;
    case 2:
        if (!in_mode || !mine) {
            it->visible = false;
            it->state = 0;
            break;
        }
        if (it->param2 != M.mode_col[pc]) it->state = 0;
        it->x = col->x + ox;
        it->y = col->y + it->param1;
        ease_to(it, it->x, M.mode_col[pc] * 0x12 + col->y + oy);
        it->param1 = it->y - col->y;
        break;
    }
}

static void ok_motion(Item *it) {
    go_home(it);
    switch (ok_anim[M.sel - 1]) {
    case 0: it->param1 = 0; break;
    case 1: it->param1 = 0x20; break;
    case 2: shrink_param(it); break;
    case 3: grow_param(it); break;
    }
}

static void update_items(void) {
    bool choosing = M.sel == SEL_OPTION || M.sel == SEL_DATA || M.sel == SEL_PLAYER;
    for (int i = 0; i < M.item_count; i++) {
        Item *it = &M.items[i];
        switch (it->type) {
        case IT_GAME_SELECT: go_home(it); break;
        case IT_OK: ok_motion(it); break;
        case IT_OPTION:
        case IT_DATA:
            if (choosing) item_idle(it);
            else if (M.sel >= SEL_MODE) item_chosen(it);
            break;
        case IT_1P: case IT_2P: case IT_3P: case IT_4P:
            if (choosing) item_idle(it);
            else if (M.sel >= SEL_MODE) item_chosen(it);
            column_motion(it);
            break;
        case IT_50CC: case IT_100CC: case IT_150CC: case IT_EXTRA_CC:
        case IT_016: case IT_017: case IT_TT_BEGIN: case IT_TT_DATA:
            sub_item(it);
            break;
        default: break; /* IT_01B: Controller Pak messages for time trials, no pak here */
        }
    }
}

void menu_tick(Pad pad) {
    if (M.result != MENU_STAY) return;
    /* advance the transition that was drawn last frame */
    if (M.trans_type == 1) {
        if (++M.trans_time >= M.trans_dur) M.trans_type = 0;
    } else if (M.trans_type == 2 || M.trans_type == 3) {
        if (M.trans_dur + 1 < ++M.trans_time) {
            M.result = M.fade_kind;
            return;
        }
    }
    act(pad);
    update_items();
    M.flash++;
}

int menu_result(void) { return M.result; }

/* ---- drawing (320x240 frame) ------------------------------------------------------------ */

static Color rdp_color(int r, int g, int b) { /* the fill color goes through RGBA5551 */
    r &= 0xFF; g &= 0xFF; b &= 0xFF;
    return (Color){ (unsigned char)((r & 0xF8) | (r >> 5)), (unsigned char)((g & 0xF8) | (g >> 5)),
                    (unsigned char)((b & 0xF8) | (b >> 5)), 255 };
}

static void box(int x0, int y0, int x1, int y1, Color c) { /* inclusive corners, clipped to the screen */
    if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
    if (x0 >= 320 || y0 >= 240 || x1 < 0 || y1 < 0) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 319) x1 = 319;
    if (y1 > 239) y1 = 239;
    DrawRectangle(x0, y0, x1 - x0 + 1, y1 - y0 + 1, c);
}

static void flash_box(int x0, int y0, int x1, int y1, int speed) {
    int g = ((M.flash % speed) << 9) / speed;
    if (g > 0x100) g = 0x200 - g;
    if (g > 0xFF) g = 0xFF;
    box(x0, y0, x1, y1, rdp_color(g, g, g));
}

static void draw_tex(const MenuTex *m, int x, int y) {
    for (; m->name; m++) {
        Texture2D t = tex_of(m->name);
        if (t.id) DrawTexture(t, x + m->dx, y + m->dy, WHITE);
    }
}

/* squeezed toward the middle: squeeze 0 = whole, 32 = gone */
static void draw_tex_squeezed(const MenuTex *m, int x, int y, int squeeze) {
    if (squeeze >= 32) return;
    float k = (float)(32 - squeeze) / 32.0f;
    for (; m->name; m++) {
        Texture2D t = tex_of(m->name);
        if (!t.id) continue;
        int sx = x + m->dx + (int)((float)(m->width / 2) * (1.0f - k));
        DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height },
                       (Rectangle){ (float)sx, (float)(y + m->dy), (float)m->width * k, (float)m->height },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    }
}

static void draw_column(const Item *it) {
    int index = it->type - IT_1P;
    if (it->param1 < 32) {
        int x0 = it->x + it->param1, x1 = it->x - it->param1 + 63, y = it->y;
        bool chosen = index + 1 == M.players;
        if (chosen) {
            if (M.sel == SEL_OPTION || M.sel == SEL_DATA || M.sel == SEL_PLAYER) flash_box(x0, y, x1, y + 53, 64);
            else box(x0, y, x1, y + 53, rdp_color(255, 459, 220));
        } else {
            box(x0, y, x1, y + 53, rdp_color(0, 0, 0));
        }
        y += 65;
        for (int r = 0; r <= mode_rows_last[index]; r++, y += 18) {
            if (r == M.mode_col[index] && chosen && M.sel >= SEL_MODE) {
                if (M.sel == SEL_MODE) flash_box(x0, y, x1, y + 17, 64);
                else box(x0, y, x1, y + 17, rdp_color(255, 249, 220));
            } else {
                box(x0, y, x1, y + 17, rdp_color(1, 1, 1));
            }
        }
    }
    if (it->state == 1 || it->state == 4) {
        draw_tex_squeezed(column_tex(index), it->x, it->y, it->param1);
        draw_tex_squeezed(column_mark(index), it->x, it->y, it->param1);
    } else {
        draw_tex(column_tex(index), it->x, it->y);
        draw_tex(column_mark(index), it->x, it->y);
    }
}

static void draw_lr(const Item *it) {
    const MenuTex *m = it->type == IT_OPTION ? seg2_textureMenuLOption : seg2_textureMenuRData;
    int which = it->type - IT_OK; /* 1 option, 2 data, as SEL_OPTION / SEL_DATA */
    if (it->param1 < 0x20) {
        int t = it->param1 * 0x3A / 64;
        int x0 = it->x + 1 + t, x1 = it->x - t + m->width - 1, y1 = it->y + m->height - 2;
        if (which == M.sel) flash_box(x0, it->y, x1, y1, 4);
        else box(x0, it->y, x1, y1, rdp_color(1, 1, 1));
    }
    draw_tex_squeezed(m, it->x, it->y, it->param1);
}

static void draw_ok(const Item *it) {
    const MenuTex *m = D_0200487C;
    if (it->param1 < 0x20) {
        int s = (it->param1 << 5) / 64;
        int x = it->x + m->dx, y = it->y + m->dy;
        if (M.sel == SEL_OK || M.sel == SEL_OK_BACK) flash_box(x + s, y, x - s + 0x1E, y + 0x12, 64);
        else box(x + s, y, x - s + 0x1E, y + 0x12, rdp_color(1, 1, 1));
    }
    draw_tex_squeezed(m, it->x, it->y, it->param1);
}

static void draw_sub(const Item *it) {
    int pc = M.players - 1;
    int chosen = M.sub_col[pc][M.mode_col[pc]];
    int mode = cur_mode();
    int base;
    const MenuTex *m;
    if (it->type <= IT_EXTRA_CC) {
        if (mode != GRAND_PRIX && mode != VERSUS) return;
        base = IT_50CC;
        m = cc_tex(it->type - IT_50CC);
    } else if (it->type >= IT_TT_BEGIN) {
        if (mode != TIME_TRIALS) return;
        base = IT_TT_BEGIN;
        m = tt_tex(it->type - IT_TT_BEGIN);
    } else {
        return;
    }
    if (M.sel >= SEL_SUB && chosen == it->type - base) {
        if (M.sel >= SEL_OK) box(it->x, it->y, it->x + 0x3F, it->y + 0x11, rdp_color(255, 249, 220));
        else flash_box(it->x, it->y, it->x + 0x3F, it->y + 0x11, 64);
    } else {
        box(it->x, it->y, it->x + 0x3F, it->y + 0x11, rdp_color(1, 1, 1));
    }
    draw_tex(m, it->x, it->y);
}

static void draw_item(const Item *it) {
    if (!it->visible) return;
    switch (it->type) {
    case IT_BACKGROUND: DrawTexture(M.background, it->x, it->y, WHITE); break;
    case IT_GAME_SELECT: draw_tex(seg2_game_select_texture, it->x, it->y); break;
    case IT_1P: case IT_2P: case IT_3P: case IT_4P: draw_column(it); break;
    case IT_OK: draw_ok(it); break;
    case IT_OPTION: case IT_DATA: draw_lr(it); break;
    case IT_50CC: case IT_100CC: case IT_150CC: case IT_EXTRA_CC: case IT_TT_BEGIN: case IT_TT_DATA: draw_sub(it); break;
    default: break;
    }
}

static Camera2D menu_camera(void) {
    float zoom = (float)GetScreenHeight() / 240.0f;
    if ((float)GetScreenWidth() / 320.0f < zoom) zoom = (float)GetScreenWidth() / 320.0f;
    return (Camera2D){ .offset = { ((float)GetScreenWidth() - 320.0f * zoom) / 2.0f, ((float)GetScreenHeight() - 240.0f * zoom) / 2.0f }, .zoom = zoom };
}

void menu_draw(void) {
    BeginMode2D(menu_camera());
    BeginScissorMode(0, 0, GetScreenWidth(), GetScreenHeight());
    for (int prio = 0; prio <= 15; prio++) { /* lower priorities first, list order inside one */
        for (int i = 0; i < M.item_count; i++) {
            if (M.items[i].priority == prio) draw_item(&M.items[i]);
        }
    }
    EndScissorMode();
    EndMode2D();
}

int menu_fade_alpha(Color *color) {
    *color = BLACK;
    int a = 0;
    switch (M.trans_type) {
    case 1: a = 0xFF - M.trans_time * 0xFF / M.trans_dur; break;  /* fade in from black */
    case 2:
    case 3: a = M.trans_time * 0xFF / M.trans_dur; break;         /* fade out to black */
    default: break;
    }
    if (a > 0xFF) a = 0xFF;
    if (a < 0) a = 0;
    return a;
}
