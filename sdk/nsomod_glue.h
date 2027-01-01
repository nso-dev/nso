/* nsomod_glue.h - shared module glue for NSO ports (header-only).
 *
 * Include it once from the port's module/nsomod.c, after nsomod.h and raylib.h.
 * The port defines the hooks below; this header owns what every port repeats:
 * the players 1-2 pad copy, the frame texture in NSO's raylib, the NsomodFrame
 * fill, and the five exports. Game code (step, pixels, audio, saves, snapshot
 * layout) stays in the port.
 *
 * Hooks the port defines before the include:
 *   GLUE_W, GLUE_H            framebuffer size
 *   GLUE_FPS                  frames per second (double)
 *   GLUE_SNAP_SIZE            snapshot size in bytes
 *   static uint8_t glue_rgba[GLUE_W * GLUE_H * 4];  RGBA8888 picture
 *   static uint8_t glue_rgb[GLUE_W * GLUE_H * 3];   RGB24 picture
 *   static bool glue_init(const NsomodConfig *cfg);  load the game; false on error
 *   static void glue_step(const NsomodInput *p1, const NsomodInput *p2);
 *                             apply both pads, step one frame, fill glue_rgba and glue_rgb
 *   static void glue_draw(void);  fill glue_rgba and glue_rgb for the current picture
 *   static size_t glue_audio(int16_t *out, size_t max);
 *   static bool glue_save(const char *path);
 *   static bool glue_load(const char *path);
 *   static void glue_shutdown(void);  release game state
 *   static bool glue_snap_save(void *buf);
 *   static bool glue_snap_load(const void *buf);
 *
 * Optional, for tools/oracle.c only (the nsomod_probe export, see sdk/nsomod.h):
 *   GLUE_PROBE                defined: export nsomod_probe
 *   GLUE_APU_HOOK(fn)         install fn(uint16_t addr, uint8_t value) as the core's sound
 *                             register write observer
 *   static void glue_probe(NsomodProbe *out);  fill ram, palette and channel (writes are the glue's)
 *
 * Optional, Completionist mode (the nsomod_completed export, see sdk/nsomod.h):
 *   GLUE_COMPLETED            defined: export nsomod_completed
 *   static bool glue_completed(void);  true once the game reached its ending
 */

#ifndef NSOMOD_GLUE_H
#define NSOMOD_GLUE_H

#include <string.h>

#define GLUE_EXPORT __attribute__((visibility("default")))

static Texture2D glue_tex;
static NsomodInput glue_pads[2];

#ifdef GLUE_PROBE
static NsomodApuWrite glue_writes[256];
static size_t glue_write_count;

static void glue_log_apu(uint16_t addr, uint8_t value)
{
    if (glue_write_count < sizeof glue_writes / sizeof glue_writes[0])
        glue_writes[glue_write_count++] = (NsomodApuWrite){NSOMOD_CYCLE_UNKNOWN, addr, value};
}
#endif

static void glue_upload(void)
{
    if (glue_tex.id)
        UpdateTexture(glue_tex, glue_rgba);
}

static bool glue_mod_init(const NsomodConfig *cfg)
{
    Image img;

#ifdef GLUE_PROBE
    GLUE_APU_HOOK(glue_log_apu);   /* before glue_init: its writes are the first frame's */
#endif
    if (!glue_init(cfg))
        return false;
    if (glue_tex.id)
        UnloadTexture(glue_tex);
    glue_tex = (Texture2D){0};
    img = GenImageColor(GLUE_W, GLUE_H, BLACK);
    if (!img.data)
        return false;
    glue_tex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (!glue_tex.id)
        return false;
    SetTextureFilter(glue_tex, TEXTURE_FILTER_POINT);
    glue_draw();
    glue_upload();
    return true;
}

static NsomodFrame glue_mod_frame(const NsomodInput *p1)
{
#ifdef GLUE_PROBE
    glue_write_count = 0;
#endif
    glue_step(p1 ? p1 : &glue_pads[0], &glue_pads[1]);
    glue_upload();
    return (NsomodFrame){glue_rgb, GLUE_W, GLUE_H, 4, 3};
}

static void glue_mod_shutdown(void)
{
    if (glue_tex.id)
        UnloadTexture(glue_tex);
    glue_tex = (Texture2D){0};
    memset(glue_pads, 0, sizeof glue_pads);
    glue_shutdown();
}

GLUE_EXPORT const NsomodApi *nsomod_get_api(void)
{
    static const NsomodApi api = {
        .version = NSOMOD_API_VERSION,
        .fb_w = GLUE_W,
        .fb_h = GLUE_H,
        .fps = GLUE_FPS,
        .channels = 2,
        .init = glue_mod_init,
        .frame = glue_mod_frame,
        .audio_pull = glue_audio,
        .state_save = glue_save,
        .state_load = glue_load,
        .shutdown = glue_mod_shutdown,
        .keep_loaded = true,
    };
    return &api;
}

GLUE_EXPORT const char *nsomod_raylib_version(void)
{
    return RAYLIB_VERSION;
}

GLUE_EXPORT bool nsomod_frame_texture(NsomodTexture *out)
{
    if (!out || !glue_tex.id)
        return false;
    *out = (NsomodTexture){glue_tex.id, GLUE_W, GLUE_H, false};
    return true;
}

GLUE_EXPORT void nsomod_input_pads(const NsomodInput *pads, int count)
{
    if (count < 0)
        count = 0;
    if (count > 2)
        count = 2;
    for (int i = 0; i < 2; ++i)
        glue_pads[i] = pads && i < count ? pads[i] : (NsomodInput){0};
}

GLUE_EXPORT const NsomodSnapshot *nsomod_snapshot(void)
{
    static const NsomodSnapshot snap = {
        .size = GLUE_SNAP_SIZE,
        .save = glue_snap_save,
        .load = glue_snap_load,
    };
    return &snap;
}

#ifdef GLUE_COMPLETED
bool glue_completed(void);
GLUE_EXPORT bool nsomod_completed(void)
{
    return glue_completed();
}
#endif

#ifdef GLUE_PROBE
bool glue_probe(NsomodProbe *out);
GLUE_EXPORT bool nsomod_probe(NsomodProbe *out)
{
    if (!out)
        return false;
    *out = (NsomodProbe){0};
    glue_probe(out);
    if (!out->writes) {
        out->writes = glue_writes;
        out->write_count = glue_write_count;
    }
    return true;
}
#endif

#endif /* NSOMOD_GLUE_H */
