/* crtgeom.h - NSO "CRT Effect" for what NSO draws itself (embedded games, the
 * rewind overlay): shaders/crtgeom.glsl, built for raylib (NSO_RAYLIB variant).
 * Mednafen (NES/SNES) runs the same file through its own patched shader path.
 *
 * The shader is derived from MAME-PSGS (Apache-2.0, Marco Gomez); see the file. */
#ifndef NSO_CRTGEOM_H
#define NSO_CRTGEOM_H
#include <stdbool.h>
#include "raylib.h"
#include "crtparams.h"

/* Compile shaders/crtgeom.glsl (path to the file) once, after the window exists. */
bool CrtGeom_Load(const char *glslPath);
void CrtGeom_Unload(void);
/* h > 0: the shader sees the source as h lines tall (its beam lines, glow and dot mask then work on h rows,
 * however sharp the texture is): a frame captured at window size looks like the console's. 0: the texture's own. */
void CrtGeom_SetVirtualHeight(float h);
/* The fine settings of the next CrtGeom_Draw calls (crtparams.h values; angleSet: use the angle value). */
void CrtGeom_SetParams(const float val[CRTP_COUNT], bool angleSet);
bool CrtGeom_Ready(void);
/* Draw the sub-rectangle src (texels) of tex into dst with the CRT look; beamScan
 * false = smooth between lines. tint fades like DrawTexturePro's.
 * src.height may be negative (a bottom-up texture, as Embed_TextureSrc with flip_y):
 * the shader needs a positive VidSize, so that case is copied upright first. */
void CrtGeom_Draw(Texture2D tex, Rectangle src, Rectangle dst, bool beamScan, Color tint);

#ifdef CRTGEOM_IMPLEMENTATION
#ifndef CRTGEOM_IMPLEMENTATION_ONCE
#define CRTGEOM_IMPLEMENTATION_ONCE
#include <stdlib.h>
#include <string.h>

static struct {
    Shader sh;
    Shader blit;           /* upscale + 2-px phosphor at the final resolution */
    RenderTexture rt;      /* non-MSAA, ~960x720 for a 4:3 1080p dest */
    int rtW, rtH;
    RenderTexture flat;    /* top-down copy of a bottom-up src (negative height) */
    int flatW, flatH;
    bool tried;
    int locTex, locTexSize, locOrigin, locSize, locAspect, locScan;
    int locP[CRTP_COUNT], locAngleSet, locMask;
    int locBlitMask;
    float val[CRTP_COUNT];
    float angleSet;
    float virtualH;
} crtGeom;

/* the uniform each CRTP_* parameter feeds (crtgeom.glsl) */
static const char *const crtGeomUniform[CRTP_COUNT] = {
    [CRTP_GAMMA] = "CRTgamma", [CRTP_MGAMMA] = "monitorgamma", [CRTP_OVERSCAN] = "overscanK",
    [CRTP_SAT] = "saturationAmt", [CRTP_CURV] = "curvR", [CRTP_DIST] = "curvD", [CRTP_ANGLE] = "angleY",
    [CRTP_ASPECT] = "aspectK", [CRTP_CORNER] = "cornersize", [CRTP_CSMOOTH] = "cornersmooth",
    [CRTP_HALATION] = "halation", [CRTP_FILMIC] = "filmicReinhardAmt",
};

void CrtGeom_SetVirtualHeight(float h) { crtGeom.virtualH = h > 0.0f ? h : 0.0f; }

void CrtGeom_SetParams(const float val[CRTP_COUNT], bool angleSet)
{
    memcpy(crtGeom.val, val, sizeof(crtGeom.val));
    crtGeom.angleSet = angleSet ? 1.0f : 0.0f;
}

bool CrtGeom_Ready(void) { return crtGeom.sh.id > 0; }

void CrtGeom_Unload(void)
{
    if (crtGeom.sh.id) UnloadShader(crtGeom.sh);
    if (crtGeom.blit.id) UnloadShader(crtGeom.blit);
    if (crtGeom.rt.id) UnloadRenderTexture(crtGeom.rt);
    if (crtGeom.flat.id) UnloadRenderTexture(crtGeom.flat);
    memset(&crtGeom, 0, sizeof(crtGeom));
}

bool CrtGeom_Load(const char *glslPath)
{
    if (crtGeom.tried) return CrtGeom_Ready();
    crtGeom.tried = true;
    char *src = glslPath ? LoadFileText(glslPath) : NULL;
    if (!src) return false;
    static const char vhead[] = "#version 330\n#define NSO_RAYLIB 1\n#define NSO_VERT 1\n";
    static const char fhead[] = "#version 330\n#define NSO_RAYLIB 1\n";
    size_t n = strlen(src);
    char *vs = malloc(sizeof(vhead) + n), *fs = malloc(sizeof(fhead) + n);
    if (vs && fs) {
        memcpy(vs, vhead, sizeof(vhead) - 1);
        memcpy(vs + sizeof(vhead) - 1, src, n + 1);
        memcpy(fs, fhead, sizeof(fhead) - 1);
        memcpy(fs + sizeof(fhead) - 1, src, n + 1);
        crtGeom.sh = LoadShaderFromMemory(vs, fs);
    }
    free(vs);
    free(fs);
    UnloadFileText(src);
    if (crtGeom.sh.id <= 0) { crtGeom.sh = (Shader){ 0 }; return false; }
    crtGeom.locTex = GetShaderLocation(crtGeom.sh, "Tex0");
    crtGeom.locTexSize = GetShaderLocation(crtGeom.sh, "TexSize");
    crtGeom.locOrigin = GetShaderLocation(crtGeom.sh, "VidOrigin");
    crtGeom.locSize = GetShaderLocation(crtGeom.sh, "VidSize");
    crtGeom.locAspect = GetShaderLocation(crtGeom.sh, "OutAspect");
    crtGeom.locScan = GetShaderLocation(crtGeom.sh, "ScanAmt");
    if (crtGeom.val[CRTP_GAMMA] == 0.0f)   /* the stock values until somebody sets others */
        for (int i = 0; i < CRTP_COUNT; i++) crtGeom.val[i] = crtParamInfo[i].def;
    for (int i = 0; i < CRTP_COUNT; i++) crtGeom.locP[i] = GetShaderLocation(crtGeom.sh, crtGeomUniform[i]);
    crtGeom.locAngleSet = GetShaderLocation(crtGeom.sh, "angleSet");
    crtGeom.locMask = GetShaderLocation(crtGeom.sh, "DotMask");
    static const char blitFs[] =
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "in vec4 fragColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform float DotMask;\n"
        "out vec4 finalColor;\n"
        "void main(){\n"
        "  vec3 c = texture(texture0, fragTexCoord).rgb;\n"
        "  if (DotMask > 0.5) {\n"
        "    vec3 m = mix(vec3(1.0, 0.7, 1.0), vec3(0.7, 1.0, 0.7), floor(mod(gl_FragCoord.x, 2.0)));\n"
        "    c *= m * 1.05;\n"
        "  }\n"
        "  finalColor = vec4(c, 1.0) * fragColor;\n"
        "}\n";
    crtGeom.blit = LoadShaderFromMemory(NULL, blitFs);
    crtGeom.locBlitMask = crtGeom.blit.id ? GetShaderLocation(crtGeom.blit, "DotMask") : -1;
    return true;
}

void CrtGeom_Draw(Texture2D tex, Rectangle src, Rectangle dst, bool beamScan, Color tint)
{
    if (!CrtGeom_Ready() || !tex.id || dst.width < 1.0f || dst.height < 1.0f) {
        DrawTexturePro(tex, src, dst, (Vector2){ 0 }, 0.0f, tint);
        return;
    }
    /* Internal pass: about 960x720 for a 4:3 1080p dest, never larger than the dest. */
    int iw = (int)(dst.width + 0.5f), ih = (int)(dst.height + 0.5f);
    if (ih > 720) {
        ih = 720;
        iw = (int)((720.0f * dst.width / dst.height) + 0.5f);
        if (iw < 1) iw = 1;
        iw &= ~1; ih &= ~1;
    }
    if (iw < 1) iw = 1;
    if (ih < 1) ih = 1;

    /* The shader clamps and scales with a positive VidSize (picture size in
     * texels). A negative src height is only a DrawTexturePro flip for a
     * bottom-up texture (Embed_TexSrc when the picture is a RenderTexture).
     * Blit it with a positive source height so this RenderTexture is top-down
     * in memory, like an RGB24 upload, and draw that. */
    if (src.width < 0.0f || src.height < 0.0f) {
        if (crtGeom.flat.id && (crtGeom.flatW != iw || crtGeom.flatH != ih)) {
            UnloadRenderTexture(crtGeom.flat);
            crtGeom.flat = (RenderTexture){ 0 };
        }
        if (!crtGeom.flat.id) {
            crtGeom.flat = LoadRenderTexture(iw, ih);
            crtGeom.flatW = iw;
            crtGeom.flatH = ih;
        }
        if (crtGeom.flat.id) {
            float aw = src.width  < 0.0f ? -src.width  : src.width;
            float ah = src.height < 0.0f ? -src.height : src.height;
            BeginTextureMode(crtGeom.flat);
            ClearBackground(BLACK);
            DrawTexturePro(tex, (Rectangle){ src.x, src.y, aw, ah },
                           (Rectangle){ 0, 0, (float)iw, (float)ih }, (Vector2){ 0 }, 0.0f, WHITE);
            EndTextureMode();
            tex = crtGeom.flat.texture;
            src = (Rectangle){ 0, 0, (float)iw, (float)ih };
        }
    }

    if (crtGeom.rt.id && (crtGeom.rtW != iw || crtGeom.rtH != ih)) {
        UnloadRenderTexture(crtGeom.rt);
        crtGeom.rt = (RenderTexture){ 0 };
    }
    if (!crtGeom.rt.id) {
        crtGeom.rt = LoadRenderTexture(iw, ih);
        crtGeom.rtW = iw;
        crtGeom.rtH = ih;
        if (crtGeom.rt.id) SetTextureFilter(crtGeom.rt.texture, TEXTURE_FILTER_BILINEAR);
    }
    if (!crtGeom.rt.id) {
        /* Fallback: run the CRT shader straight to the dest (mask included). */
        float one = 1.0f;
        float texSize[2] = { (float)tex.width, (float)tex.height };
        float origin[2] = { src.x, src.y }, size[2] = { src.width, src.height };
        if (crtGeom.virtualH > 0.0f && src.height > 0.0f) {
            float f = crtGeom.virtualH / src.height;
            texSize[0] *= f; texSize[1] *= f;
            origin[0] *= f; origin[1] *= f;
            size[0] *= f; size[1] *= f;
        }
        float aspect = dst.height / dst.width, scan = beamScan ? 1.0f : 0.0f;
        int unit = 0;
        BeginShaderMode(crtGeom.sh);
        SetShaderValue(crtGeom.sh, crtGeom.locTex, &unit, SHADER_UNIFORM_INT);
        SetShaderValue(crtGeom.sh, crtGeom.locTexSize, texSize, SHADER_UNIFORM_VEC2);
        SetShaderValue(crtGeom.sh, crtGeom.locOrigin, origin, SHADER_UNIFORM_VEC2);
        SetShaderValue(crtGeom.sh, crtGeom.locSize, size, SHADER_UNIFORM_VEC2);
        SetShaderValue(crtGeom.sh, crtGeom.locAspect, &aspect, SHADER_UNIFORM_FLOAT);
        SetShaderValue(crtGeom.sh, crtGeom.locScan, &scan, SHADER_UNIFORM_FLOAT);
        SetShaderValue(crtGeom.sh, crtGeom.locMask, &one, SHADER_UNIFORM_FLOAT);
        for (int i = 0; i < CRTP_COUNT; i++) SetShaderValue(crtGeom.sh, crtGeom.locP[i], &crtGeom.val[i], SHADER_UNIFORM_FLOAT);
        SetShaderValue(crtGeom.sh, crtGeom.locAngleSet, &crtGeom.angleSet, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(tex, src, dst, (Vector2){ 0 }, 0.0f, tint);
        EndShaderMode();
        return;
    }

    float texSize[2] = { (float)tex.width, (float)tex.height };
    float origin[2] = { src.x, src.y }, size[2] = { src.width, src.height };
    if (crtGeom.virtualH > 0.0f && src.height > 0.0f) {
        float f = crtGeom.virtualH / src.height;
        texSize[0] *= f; texSize[1] *= f;
        origin[0] *= f; origin[1] *= f;
        size[0] *= f; size[1] *= f;
    }
    float aspect = dst.height / dst.width, scan = beamScan ? 1.0f : 0.0f, maskOff = 0.0f, maskOn = 1.0f;
    int unit = 0;
    BeginTextureMode(crtGeom.rt);
    ClearBackground(BLACK);
    BeginShaderMode(crtGeom.sh);
    SetShaderValue(crtGeom.sh, crtGeom.locTex, &unit, SHADER_UNIFORM_INT);
    SetShaderValue(crtGeom.sh, crtGeom.locTexSize, texSize, SHADER_UNIFORM_VEC2);
    SetShaderValue(crtGeom.sh, crtGeom.locOrigin, origin, SHADER_UNIFORM_VEC2);
    SetShaderValue(crtGeom.sh, crtGeom.locSize, size, SHADER_UNIFORM_VEC2);
    SetShaderValue(crtGeom.sh, crtGeom.locAspect, &aspect, SHADER_UNIFORM_FLOAT);
    SetShaderValue(crtGeom.sh, crtGeom.locScan, &scan, SHADER_UNIFORM_FLOAT);
    SetShaderValue(crtGeom.sh, crtGeom.locMask, &maskOff, SHADER_UNIFORM_FLOAT);
    for (int i = 0; i < CRTP_COUNT; i++) SetShaderValue(crtGeom.sh, crtGeom.locP[i], &crtGeom.val[i], SHADER_UNIFORM_FLOAT);
    SetShaderValue(crtGeom.sh, crtGeom.locAngleSet, &crtGeom.angleSet, SHADER_UNIFORM_FLOAT);
    DrawTexturePro(tex, src, (Rectangle){ 0, 0, (float)iw, (float)ih }, (Vector2){ 0 }, 0.0f, WHITE);
    EndShaderMode();
    EndTextureMode();

    /* Upscale and apply the 2-px phosphor at the output resolution (keeps the mask sharp). */
    Rectangle blitSrc = { 0, 0, (float)iw, -(float)ih };
    if (crtGeom.blit.id) {
        BeginShaderMode(crtGeom.blit);
        SetShaderValue(crtGeom.blit, crtGeom.locBlitMask, &maskOn, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(crtGeom.rt.texture, blitSrc, dst, (Vector2){ 0 }, 0.0f, tint);
        EndShaderMode();
    } else {
        DrawTexturePro(crtGeom.rt.texture, blitSrc, dst, (Vector2){ 0 }, 0.0f, tint);
    }
}
#endif
#endif
#endif
