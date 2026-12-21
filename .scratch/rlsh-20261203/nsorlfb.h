#pragma once
/* NSO (C23): the game's framebuffers and textures on raylib (RenderTexture2D, Texture2D).
 *
 * Framebuffers as raylib RenderTextures. Fast3D's rlgl backend (gfx_rlgl.cpp)
 * asks for a framebuffer, a new size, a clear or a CPU copy, and raylib does the work:
 * LoadRenderTexture / UnloadRenderTexture make and free the framebuffer, its colour texture and
 * its depth buffer; SetTextureFilter, ClearBackground, LoadImageFromTexture, ImageCrop and
 * ImageFormat do the rest. Plain types only here: raylib.h's Image clashes with the game's, so
 * only nsorlfb.c includes it.
 *
 * The colour texture is RGBA and NSO draws it with alpha blending, so alpha stays 1: the game's
 * draws write colour only (nsorlfb_frame_begin), clears write all four channels. */
#include <stdint.h>
#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)
#error "nsorlfb: C23 (bool is a keyword)"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NsoRlFb {
    unsigned int fbo;     /* raylib RenderTexture2D.id */
    unsigned int color;   /* its colour texture (RGBA8, bilinear) */
    int width, height;
} NsoRlFb;

/* A new framebuffer of width x height (at least 1 x 1), cleared to opaque black. */
NsoRlFb nsorlfb_load(int width, int height);
void nsorlfb_unload(NsoRlFb* fb);
/* A new size: a new RenderTexture (raylib has no resize). True when the textures changed. */
bool nsorlfb_resize(NsoRlFb* fb, int width, int height);
/* The bound framebuffer: colour (opaque black, alpha too) and/or depth (if its mask is on). */
void nsorlfb_clear(bool color);
/* Rows bottom up (as GL stores them) of the lower-left width x height, as RGBA5551 into out
 * (stride width). False when there was nothing to read. */
bool nsorlfb_read_rgba5551(const NsoRlFb* fb, int width, int height, uint16_t* out);
/* Around one game frame: colour writes without alpha, then raylib's default mask again. */
void nsorlfb_frame_begin(void);
void nsorlfb_frame_end(void);

/* Textures (Fast3D's decoded RGBA8 tiles): raylib's LoadTextureFromImage, UpdateTexture, UnloadTexture
 * and SetTextureFilter. A texture is its GL id and size; Fast3D's handles stay in gfx_rlgl.cpp. Wrap
 * stays there too: N64 S and T wrap differ, and raylib's SetTextureWrap sets both alike.
 * nsorltex_upload: the pixels into texture id (same size: updated in place) or, for a new size or
 * id 0, a new texture (the old one unloaded). Returns the texture's id afterwards (0 on failure). */
unsigned int nsorltex_upload(unsigned int id, int oldWidth, int oldHeight, const uint8_t* rgba8, int width, int height);
void nsorltex_unload(unsigned int id);
/* bilinear (true) or point (false), minification and magnification alike */
void nsorltex_filter(unsigned int id, bool linear);

#ifdef __cplusplus
}
#endif
