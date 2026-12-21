/* NSO (C23): the game's framebuffers, textures and shader programs on raylib's RenderTexture2D, Texture2D and Shader
 * (see include/fast/backends/nsorlfb.h). */
#if defined(NSO_RLGL)
#include "fast/backends/nsorlfb.h"

#include <stddef.h>
#include <string.h>

#include <raylib.h>   /* NSO's raylib: declarations only, the calls resolve to NSO's copy */
#include <rlgl.h>

static bool sInFrame;

static RenderTexture2D AsRenderTexture(const NsoRlFb* fb) {
    return (RenderTexture2D){
        .id = fb->fbo,
        .texture = { .id = fb->color, .width = fb->width, .height = fb->height, .mipmaps = 1,
                     .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 },
    };
}

/* glClear honours the colour mask and the scissor: all four channels, whole buffer, then the
 * frame's write state again. */
static void ClearBound(bool color) {
    if (sInFrame) rlDisableScissorTest();
    rlColorMask(color, color, color, color);
    ClearBackground(BLACK);
    rlColorMask(true, true, true, !sInFrame);
    if (sInFrame) rlEnableScissorTest();
}

NsoRlFb nsorlfb_load(int width, int height) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    const RenderTexture2D rt = LoadRenderTexture(width, height);
    SetTextureFilter(rt.texture, TEXTURE_FILTER_BILINEAR);
    rlEnableFramebuffer(rt.id);   /* a new texture's contents are undefined: opaque black */
    ClearBound(true);
    rlDisableFramebuffer();
    return (NsoRlFb){ .fbo = rt.id, .color = rt.texture.id, .width = rt.texture.width, .height = rt.texture.height };
}

void nsorlfb_unload(NsoRlFb* fb) {
    if (fb->fbo != 0) UnloadRenderTexture(AsRenderTexture(fb));   /* colour texture, depth buffer, framebuffer */
    *fb = (NsoRlFb){};
}

bool nsorlfb_resize(NsoRlFb* fb, int width, int height) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    if (fb->fbo != 0 && fb->width == width && fb->height == height) return false;
    nsorlfb_unload(fb);
    *fb = nsorlfb_load(width, height);
    return true;
}

void nsorlfb_clear(bool color) {
    if (!sInFrame) {
        ClearBound(color);
        return;
    }
    /* Fast3D sets its own scissor and depth mask around this call */
    rlColorMask(color, color, color, color);
    ClearBackground(BLACK);
    rlColorMask(true, true, true, false);
}

bool nsorlfb_read_rgba5551(const NsoRlFb* fb, int width, int height, uint16_t* out) {
    if (fb->color == 0 || out == nullptr || width < 1 || height < 1) return false;
    Image img = LoadImageFromTexture(AsRenderTexture(fb).texture);
    if (img.data == nullptr) return false;
    ImageCrop(&img, (Rectangle){ 0, 0, (float)width, (float)height });
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R5G5B5A1);   /* r << 11 | g << 6 | b << 1 | a */
    const uint16_t* px = img.data;
    for (int y = 0; y < img.height; y++)
        memcpy(out + (size_t)y * (size_t)width, px + (size_t)y * (size_t)img.width, (size_t)img.width * sizeof *px);
    UnloadImage(img);
    return true;
}

void nsorlfb_frame_begin(void) {
    sInFrame = true;
    rlColorMask(true, true, true, false);
}

void nsorlfb_frame_end(void) {
    sInFrame = false;
    rlColorMask(true, true, true, true);
}

/* ---- textures ---- */

static Texture2D AsTexture(unsigned int id, int width, int height) {
    return (Texture2D){ .id = id, .width = width, .height = height, .mipmaps = 1,
                        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
}

unsigned int nsorltex_upload(unsigned int id, int oldWidth, int oldHeight, const uint8_t* rgba8, int width, int height) {
    if (width < 1 || height < 1) return id;
    if (id != 0 && oldWidth == width && oldHeight == height) {
        UpdateTexture(AsTexture(id, width, height), rgba8);
        return id;
    }
    if (id != 0) UnloadTexture(AsTexture(id, oldWidth, oldHeight));
    /* LoadTextureFromImage only reads the pixels */
    const Image img = { .data = (void*)rgba8, .width = width, .height = height, .mipmaps = 1,
                        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    return LoadTextureFromImage(img).id;
}

void nsorltex_unload(unsigned int id) {
    if (id != 0) UnloadTexture(AsTexture(id, 0, 0));
}

void nsorltex_filter(unsigned int id, bool linear) {
    if (id != 0) SetTextureFilter(AsTexture(id, 0, 0), linear ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);
}
/* ---- shader programs ---- */

static_assert(sizeof(NsoRlShader) == sizeof(Shader) && offsetof(NsoRlShader, id) == offsetof(Shader, id) &&
                  offsetof(NsoRlShader, locs) == offsetof(Shader, locs),
              "NsoRlShader must be raylib's Shader");

static Shader AsShader(const NsoRlShader* sh) {
    return (Shader){ .id = sh->id, .locs = sh->locs };
}

bool nsorlsh_load(NsoRlShader* out, const char* vs, const char* fs) {
    const Shader s = LoadShaderFromMemory(vs, fs);
    *out = (NsoRlShader){};
    /* a compile failure gives id 0 (with a locs table of its own: freed here), a link failure
     * raylib's default program (its locs are raylib's: UnloadShader leaves them) */
    if (s.id == 0 || s.id == rlGetShaderIdDefault()) {
        UnloadShader(s);
        return false;
    }
    *out = (NsoRlShader){ .id = s.id, .locs = s.locs };
    return true;
}

void nsorlsh_unload(NsoRlShader* sh) {
    if (sh->id != 0) UnloadShader(AsShader(sh));   /* program and locs */
    *sh = (NsoRlShader){};
}

int nsorlsh_uniform(const NsoRlShader* sh, const char* name) {
    return GetShaderLocation(AsShader(sh), name);
}

int nsorlsh_attrib(const NsoRlShader* sh, const char* name) {
    return GetShaderLocationAttrib(AsShader(sh), name);
}

void nsorlsh_set_ints(const NsoRlShader* sh, int loc, const int* v, int count) {
    if (loc >= 0) SetShaderValueV(AsShader(sh), loc, v, SHADER_UNIFORM_INT, count);
}

void nsorlsh_set_floats(const NsoRlShader* sh, int loc, const float* v, int count) {
    if (loc >= 0) SetShaderValueV(AsShader(sh), loc, v, SHADER_UNIFORM_FLOAT, count);
}
#endif
