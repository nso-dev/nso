/* Mario Kart 64 title screen (START_MENU) in raylib. Logic and values come from menu_items.c, menus.c and
 * code_800AF9B0.c; the screen is drawn with raylib textures, a raylib mesh for the waving flag and raylib cameras. */
#include "mk64.h"
#include "raymath.h"
#include "rlgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* audio/defines: sound effect ids used here (SOUND_ARG_LOAD values from sounds.h). */
enum : uint32_t {
    SOUND_INTRO_WELCOME = 0x49009009,
    SOUND_INTRO_ENTER_MENU = 0x4900801A,
};
enum { MUSIC_SEQ_TITLE_SCREEN = 1 };

Image otr_load_image(Archive *a, const char *name, bool opaque) {
    Image img = {0};
    size_t size = 0;
    unsigned char *d = archive_read(a, name, &size);
    if (!d || size < 80) {
        free(d);
        return img;
    }
    uint32_t type = le32(d + 64), w = le32(d + 68), h = le32(d + 72), n = le32(d + 76);
    const unsigned char *p = d + 80;
    if (w == 0 || h == 0 || 80 + (size_t)n > size) {
        free(d);
        return img;
    }
    unsigned char *rgba = MemAlloc((unsigned int)(w * h * 4));
    for (uint32_t i = 0; i < w * h; i++) {
        unsigned char *o = rgba + i * 4;
        if (type == 1 && (size_t)i * 4 + 4 <= n) { /* RGBA32 */
            memcpy(o, p + i * 4, 4);
        } else if (type == 2 && (size_t)i * 2 + 2 <= n) { /* RGBA16, big endian 5551 */
            uint16_t v = be16(p + i * 2);
            unsigned r = (v >> 11) & 31, g = (v >> 6) & 31, b = (v >> 1) & 31;
            o[0] = (unsigned char)((r << 3) | (r >> 2));
            o[1] = (unsigned char)((g << 3) | (g >> 2));
            o[2] = (unsigned char)((b << 3) | (b >> 2));
            o[3] = (v & 1) ? 255 : 0;
        } else {
            memset(o, 0, 4);
        }
        if (opaque) o[3] = 255;
    }
    free(d);
    img = (Image){.data = rgba, .width = (int)w, .height = (int)h, .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    return img;
}

Texture2D otr_texture_from_image(Image img) {
    Texture2D tex = {0};
    if (!img.data) return tex;
    tex = LoadTextureFromImage(img);
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_CLAMP);
    return tex;
}

Texture2D otr_load_texture(Archive *a, const char *name, bool opaque) {
    Image img = otr_load_image(a, name, opaque);
    Texture2D tex = otr_texture_from_image(img);
    UnloadImage(img);
    return tex;
}

/* ---- waving checkered flag: func_800B0004 and helpers (code_800AF9B0.c) ---- */

enum { FLAG_ROWS = 10, FLAG_COLS = 12, FLAG_QUADS = FLAG_ROWS * FLAG_COLS, FLAG_VERTS = FLAG_QUADS * 6 };

typedef struct {
    int16_t ob[3];
    int8_t n[3];
} FlagVtx;

static float sins(uint16_t x) { /* libultra sins through the 4096 entry sine table */
    return sinf((float)(x >> 4) * (2.0f * PI / 4096.0f));
}

/* func_800AF9E4: one cloth cell (column j, row i). Returns the prim color (black or white). */
static int flag_cell(FlagVtx *v, int j, int i, int cell, int16_t z0, int16_t z1, int x0, int w) {
    for (int k = 0; k < 4; k++) {
        v[k].ob[0] = (int16_t)(((k % 2) * w) + x0 - 504);
        v[k].ob[1] = (int16_t)((k / 2 == 0) ? (i * cell) - 420 : (i * cell) + cell - 420);
        float sag = (k % 2 == 0) ? (float)(j * j) * -0.07f : (float)((j + 1) * (j + 1)) * -0.07f;
        v[k].ob[1] = (int16_t)((float)v[k].ob[1] + sag);
        v[k].ob[2] = (k % 2 == 0) ? z0 : z1;
        v[k].n[0] = 0;
        v[k].n[1] = 0;
        v[k].n[2] = 120;
    }
    return ((((j / 2) + (i / 2)) & 1) == 0) ? 0 : 255;
}

/* func_800AFC54: face normal of vertices (1, 2, 0), scaled to 120. */
static void flag_normal(const FlagVtx *q, int16_t out[3]) {
    const FlagVtx *a1 = &q[1], *a2 = &q[2], *a3 = &q[0];
    int s1 = a2->ob[0], s2 = a2->ob[1], s3 = a2->ob[2];
    int a = s2 - a1->ob[1], e = s3 - a1->ob[2], d = a3->ob[1] - s2;
    int b = a3->ob[2] - s3, f = a3->ob[0] - s1, c = s1 - a1->ob[0];
    float f14 = (float)(a * b - e * d), f16 = (float)(e * f - c * b), f18 = (float)(c * d - a * f);
    float res = sqrtf(f14 * f14 + f16 * f16 + f18 * f18);
    if (res < 0.001f) res = 0.001f;
    out[0] = (int16_t)(f14 * (float)(1.0 / res) * 120.0f);
    out[1] = (int16_t)(f16 * (float)(1.0 / res) * 120.0f);
    out[2] = (int16_t)(f18 * (float)(1.0 / res) * 120.0f);
}

typedef struct {
    Archive *ar;
    Texture2D sky, logo, copyright, push_start;
    Model flag;
    bool loaded;

    /* START_MENU state */
    int frame;          /* frames since the title was set up */
    int16_t flag_phase; /* D_8018EDB0 */
    int timing_counter; /* gMenuTimingCounter */
    int delay_timer;    /* gMenuDelayTimer */
    int trans_type;     /* gTransitionType[4] */
    int trans_time;     /* gCurrentTransitionTime[4] */
    int trans_dur;      /* gTransitionDuration[4] */
    bool done;
} TitleState;

static TitleState T;
extern uint32_t gGlobalTimer;

bool title_load(Archive *a) {
    T.ar = a;
    T.sky = otr_load_texture(a, "textures/texture_tkmk00/background_blue_sky", true);
    T.logo = otr_load_texture(a, "textures/other_textures/logo_mario_kart_64", false);
    T.copyright = otr_load_texture(a, "textures/player_selection/copyright_1996", false);
    T.push_start = otr_load_texture(a, "textures/player_selection/push_start_button", false);
    if (!T.sky.id || !T.logo.id || !T.copyright.id || !T.push_start.id) {
        fprintf(stderr, "title: missing textures\n");
        return false;
    }
    Mesh m = {0};
    m.vertexCount = FLAG_VERTS;
    m.triangleCount = FLAG_QUADS * 2;
    m.vertices = MemAlloc(FLAG_VERTS * 3 * sizeof(float));
    m.colors = MemAlloc(FLAG_VERTS * 4);
    m.texcoords = MemAlloc(FLAG_VERTS * 2 * sizeof(float));
    UploadMesh(&m, true);
    T.flag = LoadModelFromMesh(m);
    T.loaded = true;
    return true;
}

void title_unload(void) {
    if (!T.loaded) return;
    UnloadTexture(T.sky);
    UnloadTexture(T.logo);
    UnloadTexture(T.copyright);
    UnloadTexture(T.push_start);
    UnloadModel(T.flag);
    T.loaded = false;
}

void title_begin(void) {
    /* load_menu_states(START_MENU) */
    T.timing_counter = 0;
    T.delay_timer = 0;
    T.frame = 0;
    T.done = false;
    /* gFadeModeSelection == FADE_MODE_LOGO: func_8009DF6C(0x14), white fade in (type 8) */
    T.trans_type = 8;
    T.trans_dur = 0x14;
    T.trans_time = 0;
    /* menus.c START_MENU: func_800CA008(0, 0); play_sequence(MUSIC_SEQ_TITLE_SCREEN) */
    game_audio_reset();
    game_audio_play_sequence(MUSIC_SEQ_TITLE_SCREEN);
}

static bool fading(void) { return T.trans_type != 0; } /* is_screen_being_faded */

void title_tick(Pad pad) {
    bool start_pressed = ((pad.pressed | pad.stick_pressed) & (BTN_A | BTN_START)) != 0;
    if (T.done) return;
    /* The previous frame drew everything; now run this frame's logic in the game's order. */
    if (T.frame > 0) {
        /* func_800B0004: the flag phase advances after each drawn visual frame */
        T.flag_phase = (int16_t)(T.flag_phase + 0x9C0);
        /* func_8009CA6C(4): advance the transition that was drawn */
        if (T.trans_type == 8) { /* draw_fade_in */
            T.trans_time++;
            if (T.trans_time >= T.trans_dur) T.trans_type = 0;
        } else if (T.trans_type == 2) { /* func_8009D77C */
            T.trans_time++;
            if (T.trans_dur + 1 < T.trans_time) {
                /* func_8009CE64: gMenuFadeType 0 => gMenuSelection++ (MAIN_MENU) */
                T.done = true;
                return;
            }
        }
    }
    /* splash_menu_act (update_menus, controller one) */
    if (!fading()) {
        T.delay_timer += 1;
        if (T.delay_timer >= 46 && start_pressed) {
            /* func_8009E1C0: func_8009DFE0(10), black fade out; gMenuFadeType = 0 */
            T.trans_type = 2;
            T.trans_dur = 10;
            T.trans_time = 0;
            game_audio_fade_out_sequence(0x19);
            game_audio_play_sfx(SOUND_INTRO_ENTER_MENU);
        }
    }
    /* func_80095574 */
    T.timing_counter += 1;
    if (T.timing_counter == 2) game_audio_play_sfx(SOUND_INTRO_WELCOME);
    /* gMenuTimingCounter >= 0x12D starts the attract demo race, which needs the race game (not ported yet). */
    T.frame++;
}

bool title_done(void) { return T.done; }

int title_fade_alpha(Color *color) {
    int a = 0;
    switch (T.trans_type) {
    case 8: /* draw_fade_in, color D_800E7AE8[1] (white) */
        *color = WHITE;
        a = 0xFF - (T.trans_time * 0xFF / T.trans_dur);
        break;
    case 2: /* func_8009D958, color D_800E7AE8[0] (black) */
        *color = BLACK;
        a = T.trans_time * 0xFF / T.trans_dur;
        if (a >= 0x100) a = 0xFF;
        break;
    default:
        break;
    }
    return a;
}

/* render_checkered_flag: raylib camera (guPerspective / guLookAt) and model matrix (guRotate X, Y, Z, guScale,
 * guTranslate), lit like the RSP: one directional light in view space plus ambient (D_800E8680). */
static void draw_flag(void) {
    const float rot_x = -51.0f, rot_y = -12.0f, rot_z = -18.0f;
    const float pos_x = -270.0f, pos_y = 750.0f, pos_z = 0.0f, scale = 1.0f;
    const float eye_z = 1800.0f;

    FlagVtx v[FLAG_QUADS * 4];
    int prim[FLAG_QUADS];
    for (int i = 0; i < FLAG_ROWS; i++) {
        for (int j = 0; j < FLAG_COLS; j++) {
            int res1 = (int)(sins((uint16_t)(T.flag_phase - (j * 0x9C0))) * 84.0f * (float)j * 0.18f);
            int res2 = (int)(sins((uint16_t)(T.flag_phase - ((j + 1) * 0x9C0))) * 84.0f * (float)(j + 1) * 0.18f);
            int q = i * FLAG_COLS + j;
            prim[q] = flag_cell(&v[q * 4], j, i, 84, (int16_t)res1, (int16_t)res2, j * 84, 84);
        }
    }
    /* func_800AFF58: column normals from the first row, smoothed into every row */
    int16_t cn[FLAG_COLS][3];
    for (int j = 0; j < FLAG_COLS; j++) flag_normal(&v[j * 4], cn[j]);
    for (int j = 0; j < FLAG_COLS; j++) {
        int i1 = (j == 0) ? 0 : j - 1;
        int i2 = (j == FLAG_COLS - 1) ? FLAG_COLS - 1 : j + 1;
        int16_t side[2][3];
        for (int k = 0; k < 3; k++) {
            side[0][k] = (int16_t)((cn[i1][k] + cn[j][k]) / 2);
            side[1][k] = (int16_t)((cn[i2][k] + cn[j][k]) / 2);
        }
        for (int i = 0; i < FLAG_ROWS; i++) {
            for (int k = 0; k < 4; k++) {
                FlagVtx *t = &v[(i * FLAG_COLS + j) * 4 + k];
                t->n[0] = (int8_t)side[k % 2][0];
                t->n[1] = (int8_t)side[k % 2][1];
                t->n[2] = (int8_t)side[k % 2][2];
            }
        }
    }

    Matrix model = MatrixMultiply(MatrixTranslate(pos_x, pos_y, pos_z),
                                  MatrixMultiply(MatrixScale(scale, scale, scale),
                                                 MatrixMultiply(MatrixRotateZ(rot_z * DEG2RAD),
                                                                MatrixMultiply(MatrixRotateY(rot_y * DEG2RAD),
                                                                               MatrixRotateX(rot_x * DEG2RAD)))));
    /* Light direction (40, 40, 20) is in view space; the look-at has no rotation, so view space is world space. */
    Vector3 l = Vector3Normalize((Vector3){40.0f / 127.0f, 40.0f / 127.0f, 20.0f / 127.0f});
    Matrix rot = model;
    rot.m12 = rot.m13 = rot.m14 = 0.0f;

    Mesh *m = &T.flag.meshes[0];
    static const int order[6] = {1, 2, 0, 3, 2, 1}; /* gSP1Triangle(1, 2, 0), gSP1Triangle(3, 2, 1) */
    for (int q = 0; q < FLAG_QUADS; q++) {
        for (int t = 0; t < 6; t++) {
            const FlagVtx *s = &v[q * 4 + order[t]];
            int o = q * 6 + t;
            m->vertices[o * 3 + 0] = s->ob[0];
            m->vertices[o * 3 + 1] = s->ob[1];
            m->vertices[o * 3 + 2] = s->ob[2];
            Vector3 n = Vector3Transform((Vector3){s->n[0], s->n[1], s->n[2]}, rot);
            float inten = (n.x * l.x + n.y * l.y + n.z * l.z) / 127.0f;
            float c = 31.0f + (inten > 0.0f ? inten * 255.0f : 0.0f);
            if (c > 255.0f) c = 255.0f;
            unsigned char shade = (unsigned char)c;
            unsigned char col = (unsigned char)(prim[q] * shade / 255); /* combiner PRIMITIVE * SHADE */
            m->colors[o * 4 + 0] = col;
            m->colors[o * 4 + 1] = col;
            m->colors[o * 4 + 2] = col;
            m->colors[o * 4 + 3] = 255;
        }
    }
    UpdateMeshBuffer(*m, 0, m->vertices, FLAG_VERTS * 3 * sizeof(float), 0);
    UpdateMeshBuffer(*m, 3, m->colors, FLAG_VERTS * 4, 0);

    Camera3D cam = {
        .position = {0.0f, 0.0f, eye_z},
        .target = {0.0f, 0.0f, 0.0f},
        .up = {0.0f, 1.0f, 0.0f},
        .fovy = 45.0f,
        .projection = CAMERA_PERSPECTIVE,
    };
    BeginMode3D(cam);
    rlDisableBackfaceCulling(); /* gSPClearGeometryMode(G_CULL_BACK) */
    T.flag.transform = model;
    DrawModel(T.flag, (Vector3){0, 0, 0}, 1.0f, WHITE);
    rlEnableBackfaceCulling();
    EndMode3D();
}

static Camera2D screen_camera(void) { /* the 320x240 N64 frame, scaled into the window */
    float zoom = (float)GetScreenHeight() / 240.0f;
    if ((float)GetScreenWidth() / 320.0f < zoom) zoom = (float)GetScreenWidth() / 320.0f;
    return (Camera2D){.offset = {((float)GetScreenWidth() - 320.0f * zoom) / 2.0f, ((float)GetScreenHeight() - 240.0f * zoom) / 2.0f}, .zoom = zoom};
}

void title_draw(void) {
    if (T.done) return;
    Camera2D c2 = screen_camera();
    /* priority 0: MENU_ITEM_UI_START_BACKGROUND (render_menu_textures, type 0: opaque) */
    BeginMode2D(c2);
    DrawTexture(T.sky, 0, 0, WHITE);
    EndMode2D();
    /* priority 0: START_MENU_FLAG */
    draw_flag();
    BeginMode2D(c2);
    BeginBlendMode(BLEND_ALPHA);
    /* priority 2: MENU_ITEM_UI_PUSH_START_BUTTON at dX 81, dY 179, blinking on gGlobalTimer */
    if (((gGlobalTimer / 8) % 3) != 0) DrawTexture(T.push_start, 81, 179, WHITE);
    /* priority 4: MENU_ITEM_UI_LOGO_AND_COPYRIGHT: render_game_logo(0xA0, 0x47), copyright at 98, 199 */
    int lh = 128, lw = T.logo.width * lh / T.logo.height;
    DrawTexturePro(T.logo, (Rectangle){0, 0, (float)T.logo.width, (float)T.logo.height},
                   (Rectangle){(float)(0xA0 - lw / 2), (float)(0x47 - lh / 2), (float)lw, (float)lh}, (Vector2){0, 0}, 0.0f, WHITE);
    DrawTexture(T.copyright, 98, 199, WHITE);
    EndBlendMode();
    EndMode2D();
}
