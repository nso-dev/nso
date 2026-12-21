/* Standalone raylib window that loads Mario Kart 64 from mk64.o2r: the logo intro, then the title screen.
 * Game logic and values come from the game (menu_items.c, menus.c). Drawing uses raylib
 * meshes, textures, camera and model transforms; sound goes through a raylib AudioStream. */
#include "mk64.h"
#include "raymath.h"
#include "rlgl.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crc64_table.inc"

enum {
    OP_SETTIMG_OTR_HASH = 0x20,
    OP_DL_OTR_HASH = 0x31,
    OP_VTX_OTR_HASH = 0x32,
    OP_MARKER = 0x33,
    OP_QUAD = 0xb5,
    OP_ENDDL = 0xb8,
    OP_TRI1 = 0xbf,
};

typedef struct {
    float x, y, z;
    float nx, ny, nz;
} LogoVert;

typedef struct {
    LogoVert *v;
    int count;
    int cap;
} TriList;

static uint64_t crc64_path(const char *t) {
    uint64_t crc = 0xffffffffffffffffULL;
    const unsigned char *s = (const unsigned char *)t;
    while (*s) {
        crc = kCrc64Table[(uint8_t)(crc >> 56) ^ *s++] ^ (crc << 8);
    }
    return crc;
}

static uint64_t swap32(uint64_t x) {
    return ((x & 0xffffffffULL) << 32) | (x >> 32);
}

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int16_t rd16s(const unsigned char *p) {
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t bits(uint32_t word, int start, int len) {
    return (word >> start) & ((1u << len) - 1u);
}

static void tri_push(TriList *t, LogoVert a, LogoVert b, LogoVert c) {
    if (t->count + 3 > t->cap) {
        int cap = t->cap ? t->cap * 2 : 256;
        LogoVert *n = realloc(t->v, (size_t)cap * sizeof(LogoVert));
        if (!n) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
        t->v = n;
        t->cap = cap;
    }
    t->v[t->count++] = a;
    t->v[t->count++] = b;
    t->v[t->count++] = c;
}

unsigned char *archive_read(Archive *a, const char *name, size_t *size) {
    int i = nsozip_find(a->zip, name);
    if (i < 0) return NULL;
    size_t n = nsozip_size(a->zip, i);
    unsigned char *buf = malloc(n ? n : 1);
    if (!buf) return NULL;
    if (!nsozip_read(a->zip, i, buf)) {
        free(buf);
        return NULL;
    }
    *size = n;
    return buf;
}

const char *hash_name(Archive *a, uint64_t h) {
    for (int i = 0; i < a->name_count; i++) {
        if (a->names[i].hash == h || a->names[i].swapped == h) return a->names[i].name;
    }
    return NULL;
}

static int load_vertices(Archive *a, const char *name, uint32_t offset, LogoVert *out, int max) {
    size_t size = 0;
    unsigned char *data = archive_read(a, name, &size);
    if (!data || size < 68) {
        free(data);
        return 0;
    }
    uint32_t count = rd32(data + 64);
    size_t base = 68 + offset;
    int n = 0;
    for (uint32_t i = 0; i < count && n < max; i++) {
        size_t off = base + (size_t)i * 16;
        if (off + 16 > size) break;
        LogoVert v;
        v.x = (float)rd16s(data + off);
        v.y = (float)rd16s(data + off + 2);
        v.z = (float)rd16s(data + off + 4);
        v.nx = (float)(int8_t)data[off + 12];
        v.ny = (float)(int8_t)data[off + 13];
        v.nz = (float)(int8_t)data[off + 14];
        out[n++] = v;
    }
    free(data);
    return n;
}

static void walk_dl(Archive *a, const char *name, LogoVert vbuf[32], TriList *tris, int depth) {
    if (depth > 16 || !name) return;
    size_t size = 0;
    unsigned char *data = archive_read(a, name, &size);
    if (!data || size < 72) {
        free(data);
        return;
    }
    size_t pos = 64;
    pos++; /* ucode */
    while (pos % 8 != 0) pos++;

    while (pos + 8 <= size) {
        uint32_t w0 = rd32(data + pos);
        uint32_t w1 = rd32(data + pos + 4);
        uint8_t op = (uint8_t)(w0 >> 24);
        int long_cmd = (op == OP_SETTIMG_OTR_HASH || op == OP_DL_OTR_HASH || op == OP_VTX_OTR_HASH || op == OP_MARKER);
        const char *ref = NULL;
        if (long_cmd) {
            if (pos + 16 > size) break;
            uint32_t hw0 = rd32(data + pos + 8);
            uint32_t hw1 = rd32(data + pos + 12);
            uint64_t h = ((uint64_t)hw0 << 32) | hw1;
            ref = hash_name(a, h);
            pos += 16;
        } else {
            pos += 8;
        }

        if (op == OP_DL_OTR_HASH) {
            if (ref) walk_dl(a, ref, vbuf, tris, depth + 1);
        } else if (op == OP_VTX_OTR_HASH) {
            int n = (int)bits(w0, 12, 8);
            int dest = (int)bits(w0, 1, 7) - n;
            LogoVert tmp[32];
            int got = ref ? load_vertices(a, ref, w1, tmp, 32) : 0;
            for (int i = 0; i < n && i < got; i++) {
                int slot = dest + i;
                if (slot >= 0 && slot < 32) vbuf[slot] = tmp[i];
            }
        } else if (op == OP_QUAD) {
            int i0 = (int)(bits(w1, 16, 8) / 2);
            int i1 = (int)(bits(w1, 8, 8) / 2);
            int i2 = (int)(bits(w1, 0, 8) / 2);
            int i3 = (int)(bits(w1, 24, 8) / 2);
            if (i0 < 32 && i1 < 32 && i2 < 32 && i3 < 32) {
                tri_push(tris, vbuf[i0], vbuf[i1], vbuf[i2]);
                tri_push(tris, vbuf[i0], vbuf[i2], vbuf[i3]);
            }
        } else if (op == OP_TRI1) {
            int i0 = (int)bits(w1, 17, 7);
            int i1 = (int)bits(w1, 9, 7);
            int i2 = (int)bits(w1, 1, 7);
            if (i0 < 32 && i1 < 32 && i2 < 32) {
                tri_push(tris, vbuf[i0], vbuf[i1], vbuf[i2]);
            }
        } else if (op == OP_ENDDL) {
            break;
        }
    }
    free(data);
}

static Texture2D load_reflection(Archive *a) {
    size_t size = 0;
    unsigned char *data = archive_read(a, "textures/startup_logo/startup_reflection_map_gold", &size);
    Texture2D tex = {0};
    if (!data || size < 80) {
        free(data);
        return tex;
    }
    uint32_t w = rd32(data + 68);
    uint32_t h = rd32(data + 72);
    uint32_t pix_size = rd32(data + 76);
    if (80 + pix_size > size || w == 0 || h == 0) {
        free(data);
        return tex;
    }
    unsigned char *rgba = malloc((size_t)w * h * 4);
    if (!rgba) {
        free(data);
        return tex;
    }
    const unsigned char *pix = data + 80;
    for (uint32_t i = 0; i < w * h; i++) {
        uint16_t v = (uint16_t)((pix[i * 2] << 8) | pix[i * 2 + 1]); /* N64 RGBA16, big endian */
        unsigned r = (v >> 11) & 31;
        unsigned g = (v >> 6) & 31;
        unsigned b = (v >> 1) & 31;
        unsigned al = v & 1;
        rgba[i * 4 + 0] = (unsigned char)(r * 255 / 31);
        rgba[i * 4 + 1] = (unsigned char)(g * 255 / 31);
        rgba[i * 4 + 2] = (unsigned char)(b * 255 / 31);
        rgba[i * 4 + 3] = al ? 255 : 0;
    }
    Image img = {
        .data = rgba,
        .width = (int)w,
        .height = (int)h,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
    };
    tex = LoadTextureFromImage(img);
    free(rgba);
    free(data);
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_REPEAT);
    return tex;
}

/* Row-vector 4x4, same convention as libultra guRotate/guLookAt. */
typedef float Mat4[4][4];

static void mat_ident(Mat4 m) {
    memset(m, 0, sizeof(Mat4));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}

static void mat_mul(Mat4 res, const Mat4 a, const Mat4 b) {
    Mat4 tmp;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    memcpy(res, tmp, sizeof(tmp));
}

static void mat_rotate(Mat4 m, float deg, float x, float y, float z) {
    float len = sqrtf(x * x + y * y + z * z);
    if (len != 0.0f) {
        x /= len;
        y /= len;
        z /= len;
    }
    float a = deg * DEG2RAD;
    float s = sinf(a);
    float c = cosf(a);
    float t = 1.0f - c;
    mat_ident(m);
    m[0][0] = t * x * x + c;
    m[0][1] = t * x * y + s * z;
    m[0][2] = t * x * z - s * y;
    m[1][0] = t * x * y - s * z;
    m[1][1] = t * y * y + c;
    m[1][2] = t * y * z + s * x;
    m[2][0] = t * x * z + s * y;
    m[2][1] = t * y * z - s * x;
    m[2][2] = t * z * z + c;
}

static void mat_scale(Mat4 m, float x, float y, float z) {
    mat_ident(m);
    m[0][0] = x;
    m[1][1] = y;
    m[2][2] = z;
}

static void lookat_dir(const Mat4 mv, float ax, float ay, float az, float out[3]) {
    out[0] = ax * mv[0][0] + ay * mv[0][1] + az * mv[0][2];
    out[1] = ax * mv[1][0] + ay * mv[1][1] + az * mv[1][2];
    out[2] = ax * mv[2][0] + ay * mv[2][1] + az * mv[2][2];
    float len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    if (len != 0.0f) {
        out[0] /= len;
        out[1] /= len;
        out[2] /= len;
    }
}

static void modelview_for_texgen(Mat4 mv, float rot_x, float rot_y, float scale_z) {
    Mat4 look, rx, ry, sc, tmp;
    mat_ident(look); /* eye (0,0,z) looking at origin, up +Y: upper 3x3 is identity */
    mat_rotate(rx, rot_x, 1, 0, 0);
    mat_rotate(ry, rot_y, 0, 1, 0);
    mat_scale(sc, 1, 1, scale_z);
    mat_mul(tmp, rx, look);
    mat_mul(mv, ry, tmp);
    Mat4 out;
    mat_mul(out, sc, mv);
    memcpy(mv, out, sizeof(out));
}

static void update_texcoords(Mesh *mesh, const LogoVert *src, int count, float rot_x, float rot_y, float scale_z) {
    Mat4 mv;
    modelview_for_texgen(mv, rot_x, rot_y, scale_z);
    float cx[3], cy[3];
    lookat_dir(mv, 0, 1, 0, cx); /* default lookat 0 */
    lookat_dir(mv, 1, 0, 0, cy); /* default lookat 1 */
    const float tex_scale = 1984.0f; /* gSPTexture scale 0x07c0 */
    for (int i = 0; i < count; i++) {
        float dotx = (src[i].nx * cx[0] + src[i].ny * cx[1] + src[i].nz * cx[2]) / 127.0f;
        float doty = (src[i].nx * cy[0] + src[i].ny * cy[1] + src[i].nz * cy[2]) / 127.0f;
        if (dotx < -1) dotx = -1;
        if (dotx > 1) dotx = 1;
        if (doty < -1) doty = -1;
        if (doty > 1) doty = 1;
        dotx = (dotx + 1.0f) / 4.0f;
        doty = (doty + 1.0f) / 4.0f;
        int U = (int)(dotx * tex_scale);
        int V = (int)(doty * tex_scale);
        mesh->texcoords[i * 2 + 0] = (U / 32.0f) / 32.0f;
        mesh->texcoords[i * 2 + 1] = (V / 32.0f) / 32.0f;
    }
    UpdateMeshBuffer(*mesh, 1, mesh->texcoords, count * 2 * (int)sizeof(float), 0);
}

static Mesh mesh_from_tris(const TriList *tris) {
    Mesh mesh = {0};
    mesh.vertexCount = tris->count;
    mesh.triangleCount = tris->count / 3;
    mesh.vertices = MemAlloc((unsigned)tris->count * 3 * sizeof(float));
    mesh.texcoords = MemAlloc((unsigned)tris->count * 2 * sizeof(float));
    mesh.normals = MemAlloc((unsigned)tris->count * 3 * sizeof(float));
    mesh.colors = MemAlloc((unsigned)tris->count * 4);
    for (int i = 0; i < tris->count; i++) {
        mesh.vertices[i * 3 + 0] = tris->v[i].x;
        mesh.vertices[i * 3 + 1] = tris->v[i].y;
        mesh.vertices[i * 3 + 2] = tris->v[i].z;
        float len = sqrtf(tris->v[i].nx * tris->v[i].nx + tris->v[i].ny * tris->v[i].ny + tris->v[i].nz * tris->v[i].nz);
        if (len == 0) len = 1;
        mesh.normals[i * 3 + 0] = tris->v[i].nx / len;
        mesh.normals[i * 3 + 1] = tris->v[i].ny / len;
        mesh.normals[i * 3 + 2] = tris->v[i].nz / len;
        mesh.colors[i * 4 + 0] = 255;
        mesh.colors[i * 4 + 1] = 255;
        mesh.colors[i * 4 + 2] = 255;
        mesh.colors[i * 4 + 3] = 255;
        mesh.texcoords[i * 2 + 0] = 0;
        mesh.texcoords[i * 2 + 1] = 0;
    }
    UploadMesh(&mesh, true);
    return mesh;
}

/* Intro logo logic, from MENU_ITEM_UI_LOGO_INTRO. One step is one 30 Hz game tick. */
typedef struct {
    int timer;
    float motion;
    float speed;
    float rot_y;
    float rot_x;
    float scale;
} Intro;

static void intro_init(Intro *in) {
    in->timer = 0;
    in->motion = 0;
    in->speed = 3.0f;
    in->rot_x = 0;
    in->rot_y = -270.0f;
    in->scale = 3.0f;
}

static void intro_tick(Intro *in) {
    if (in->timer < 80) {
        in->speed = 3.0f;
    } else if (in->timer < 90) {
        if (in->motion < 1.0f) in->motion += 0.1f;
        in->speed += 0.1f;
    } else if (in->timer < 160) {
        in->speed += 0.1f;
    } else if (in->timer < 400) {
        in->speed += 0.3f;
    }
    in->rot_y -= in->speed;
    in->timer += 1;
    if (in->rot_y < -360.0f) in->rot_y += 360.0f;
}

static Matrix raylib_model_matrix(float rot_x, float rot_y, float sx, float sy, float sz) {
    Matrix s = MatrixScale(sx, sy, sz);
    Matrix ry = MatrixRotateY(rot_y * DEG2RAD);
    Matrix rx = MatrixRotateX(rot_x * DEG2RAD);
    /* raylib MatrixMultiply(left, right) applies left first to a vector.
     * Intro order: local scale (1, 1, scale), then rot Y, then rot X. */
    return MatrixMultiply(s, MatrixMultiply(ry, rx));
}

/* Scene flow of the menus game state (gMenuSelection), one tick per 30 Hz game frame. */
typedef enum { SCENE_INTRO, SCENE_TITLE, SCENE_MAIN_MENU } Scene;

typedef struct {
    Intro *intro;
    Scene scene;
    int tick;            /* game frames since boot */
    int intro_fade;      /* gCurrentTransitionTime[4] of the logo fade (type 7), -1 before it starts */
    bool logo_sound;     /* param2 of MENU_ITEM_UI_LOGO_INTRO cleared */
    int press_start_at;
    struct { int tick; uint16_t buttons; } script[64]; /* --press TICK:BUTTONS, deterministic tests */
    int script_count;
} Game;

uint32_t gGlobalTimer; /* the 30 Hz visual clock */

enum : uint32_t { SOUND_INTRO_LOGO = 0x49018008 };

static void game_tick(Game *g) {
    if (g->press_start_at >= 0 && g->tick == g->press_start_at) pad_inject(BTN_START);
    for (int i = 0; i < g->script_count; i++) {
        if (g->script[i].tick == g->tick) pad_inject(g->script[i].buttons);
    }
    Pad pad = pad_take();
    if (g->scene == SCENE_INTRO) {
        if (g->intro_fade >= 0) {
            /* func_8009D77C advances after drawing; past duration + 1 => func_8009CE64: START_MENU, FADE_MODE_LOGO */
            g->intro_fade++;
            if (40 + 1 < g->intro_fade) {
                g->scene = SCENE_TITLE;
                title_begin();
            }
        }
        if (g->scene == SCENE_INTRO) {
            intro_tick(g->intro);
            int param1 = g->intro->timer - 1; /* menuItem->param1 starts at -1 */
            if (param1 == 0xB4) {
                g->intro_fade = 0;       /* func_8009E000(40): white fade out */
                game_audio_fade_out_all(100); /* func_800CA388(100) */
            }
            if (!g->logo_sound && param1 >= 3) {
                g->logo_sound = true;
                game_audio_play_sfx(SOUND_INTRO_LOGO);
            }
        }
    }
    if (g->scene == SCENE_TITLE) {
        title_tick(pad);
        if (title_done()) {
            g->scene = SCENE_MAIN_MENU;
            menu_begin();
            pad = (Pad){0};
        }
    }
    if (g->scene == SCENE_MAIN_MENU) {
        menu_tick(pad);
        switch (menu_result()) {
        case MENU_TO_TITLE: /* B on the player count: back to the title screen */
            g->scene = SCENE_TITLE;
            title_begin();
            break;
        case MENU_STAY: break;
        default: break;      /* character select, options and data are not ported yet: stays black */
        }
    }
    game_audio_tick();
    gGlobalTimer++;
    g->tick++;
}

int main(int argc, char **argv) {
    const char *o2r = "/home/vulto/downloads/nso-0.2.1-linux-x86_64/ports/N64/spaghettikart/mk64.o2r";
    const char *shot_dir = NULL;
    int shot_ticks[64];
    int shot_count = 0;
    int press_start_at = -1; /* --press-start N: deterministic Start press at game frame N */
    bool mute = false;
    struct { int tick; uint16_t buttons; } script[64];
    int script_count = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot_dir = argv[++i];
        } else if (strcmp(argv[i], "--at") == 0 && i + 1 < argc) {
            if (shot_count < 64) shot_ticks[shot_count++] = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--press-start") == 0 && i + 1 < argc) {
            press_start_at = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--press") == 0 && i + 1 < argc) {
            /* --press TICK:KEYS with KEYS from A B Z S(tart) U D L R(ight) l(L) r(R) */
            const char *arg = argv[++i];
            const char *c = strchr(arg, ':');
            if (c && script_count < 64) {
                uint16_t b = 0;
                for (const char *k = c + 1; *k; k++) {
                    switch (*k) {
                    case 'A': b |= BTN_A; break;
                    case 'B': b |= BTN_B; break;
                    case 'Z': b |= BTN_Z; break;
                    case 'S': b |= BTN_START; break;
                    case 'U': b |= BTN_DU; break;
                    case 'D': b |= BTN_DD; break;
                    case 'L': b |= BTN_DL; break;
                    case 'R': b |= BTN_DR; break;
                    case 'l': b |= BTN_L; break;
                    case 'r': b |= BTN_R; break;
                    default: break;
                    }
                }
                script[script_count].tick = atoi(arg);
                script[script_count].buttons = b;
                script_count++;
            }
        } else if (strcmp(argv[i], "--mute") == 0) {
            mute = true;
        } else if (strcmp(argv[i], "--audio-dump") == 0 && i + 1 < argc) {
            game_audio_dump_to(argv[++i]); /* also write the sound to a WAV file */
        } else {
            o2r = argv[i];
        }
    }

    Archive ar = {0};
    ar.zip = nsozip_open(o2r);
    if (!ar.zip) {
        fprintf(stderr, "cannot open %s\n", o2r);
        return 1;
    }
    ar.name_count = nsozip_count(ar.zip);
    ar.names = calloc((size_t)ar.name_count, sizeof(NameHash));
    for (int i = 0; i < ar.name_count; i++) {
        const char *n = nsozip_name(ar.zip, i);
        ar.names[i].name = (char *)n;
        ar.names[i].hash = crc64_path(n ? n : "");
        ar.names[i].swapped = swap32(ar.names[i].hash);
    }

    TriList logo = {0};
    TriList blur = {0};
    LogoVert vbuf[32] = {0};
    walk_dl(&ar, "models/data_segment2/D_02007F60", vbuf, &logo, 0);
    memset(vbuf, 0, sizeof(vbuf));
    walk_dl(&ar, "models/startup_logo/startup_texture_dl4", vbuf, &blur, 0);
    printf("logo triangles %d, trail triangles %d\n", logo.count / 3, blur.count / 3);

    SetConfigFlags(FLAG_MSAA_4X_HINT);
    InitWindow(960, 720, "Mario Kart 64");
    rlSetClipPlanes(100.0, 12800.0);

    Texture2D refl = load_reflection(&ar);
    Mesh logo_mesh = mesh_from_tris(&logo);
    Mesh blur_mesh = mesh_from_tris(&blur);
    Model logo_model = LoadModelFromMesh(logo_mesh);
    Model blur_model = LoadModelFromMesh(blur_mesh);
    SetMaterialTexture(&logo_model.materials[0], MATERIAL_MAP_DIFFUSE, refl);
    SetMaterialTexture(&blur_model.materials[0], MATERIAL_MAP_DIFFUSE, refl);

    Camera3D cam = {0};
    cam.position = (Vector3){0.0f, 0.0f, 2500.0f};
    cam.target = (Vector3){0.0f, 0.0f, 0.0f};
    cam.up = (Vector3){0.0f, 1.0f, 0.0f};
    cam.fovy = 45.0f;
    cam.projection = CAMERA_PERSPECTIVE;

    if (!title_load(&ar)) return 1;
    if (!menu_load(&ar)) return 1;
    if (!mute) game_audio_init(&ar);

    Intro intro;
    intro_init(&intro);
    Game g = {.intro = &intro, .intro_fade = -1, .press_start_at = press_start_at, .script_count = script_count};
    memcpy(g.script, script, sizeof script);
    double acc = 0;
    int shot_i = 0;

    const double logic_step = 1.0 / 30.0; /* game logic is 30 Hz, independent of render fps */
    while (!WindowShouldClose()) {
        pad_poll(); /* presses are gathered until the next game frame takes them */
        if (shot_dir) {
            /* Deterministic screenshots: jump to the requested logic tick. */
            while (shot_i < shot_count && g.tick < shot_ticks[shot_i]) game_tick(&g);
        } else {
            acc += GetFrameTime();
            if (acc > 0.25) acc = 0.25; /* don't let a hitch run a burst of logic */
            while (acc >= logic_step) {
                game_tick(&g);
                acc -= logic_step;
            }
        }
        if (!mute) game_audio_update();

        BeginDrawing();
        ClearBackground(BLACK);
        if (g.scene == SCENE_INTRO) {
            update_texcoords(&logo_model.meshes[0], logo.v, logo.count, intro.rot_x, intro.rot_y, intro.scale);
            update_texcoords(&blur_model.meshes[0], blur.v, blur.count, intro.rot_x, intro.rot_y, 2.0f);

            BeginMode3D(cam);

            logo_model.transform = raylib_model_matrix(intro.rot_x, intro.rot_y, 1, 1, intro.scale);
            DrawModel(logo_model, (Vector3){0, 0, 0}, 1.0f, WHITE);

            if (intro.motion > 0) {
                float speed = intro.speed > 10.0f ? 10.0f : intro.speed;
                int alpha = 192;
                BeginBlendMode(BLEND_ALPHA);
                for (int i = 0; i < 12; i++, alpha -= 16) {
                    float extra = (float)(i + 1) * intro.motion * speed;
                    blur_model.transform = raylib_model_matrix(intro.rot_x, intro.rot_y + extra, 1, 1, 2.0f);
                    Color tint = {255, 255, 255, (unsigned char)alpha};
                    DrawModel(blur_model, (Vector3){0, 0, 0}, 1.0f, tint);
                }
                EndBlendMode();
            }
            EndMode3D();
            if (g.intro_fade >= 0) {
                /* func_8009D978: white box, alpha gCurrentTransitionTime * 255 / 40 */
                int a = g.intro_fade * 0xFF / 40;
                if (a >= 0x100) a = 0xFF;
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), (Color){255, 255, 255, (unsigned char)a});
            }
        } else if (g.scene == SCENE_TITLE) {
            title_draw();
            Color fc;
            int a = title_fade_alpha(&fc);
            if (a > 0) {
                fc.a = (unsigned char)a;
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), fc);
            }
        } else if (g.scene == SCENE_MAIN_MENU && menu_result() == MENU_STAY) {
            menu_draw();
            Color fc;
            int a = menu_fade_alpha(&fc);
            if (a > 0) {
                fc.a = (unsigned char)a;
                DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), fc);
            }
        }
        EndDrawing();

        if (shot_dir && shot_i < shot_count && g.tick >= shot_ticks[shot_i]) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s-%03d.png", shot_dir, g.scene == SCENE_INTRO ? "intro" : g.scene == SCENE_TITLE ? "title" : "menu", shot_ticks[shot_i]);
            TakeScreenshot(path);
            printf("wrote %s tick %d scene %d timer %d rotY %.1f motion %.1f\n", path, g.tick, (int)g.scene, intro.timer, intro.rot_y, intro.motion);
            shot_i++;
            if (shot_i >= shot_count) break;
        }
    }

    if (!mute) game_audio_shutdown();
    title_unload();
    menu_unload();
    UnloadModel(logo_model);
    UnloadModel(blur_model);
    UnloadTexture(refl);
    CloseWindow();
    nsozip_close(ar.zip);
    free(ar.names);
    free(logo.v);
    free(blur.v);
    return 0;
}
