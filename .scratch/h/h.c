#define _POSIX_C_SOURCE 200809L
#include "raylib.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "padmap.h"
#include "draw.inc"
/* usage: h out.png bw "lit,lit,..." bg(0 transparent / 1 dark)  — lit = N64 button indexes */
int main(int argc, char **argv) {
    float bw = atof(argv[2]);
    bool lit[PAD_MAX_BTN] = { false };
    char *s = strdup(argv[3]), *tok;
    for (tok = strtok(s, ","); tok; tok = strtok(NULL, ",")) lit[atoi(tok)] = true;
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(640, 480, "h");
    float boxH = PADN64_H * bw / PADN64_W;
    int W = (int)ceilf(bw) + 12, H = (int)ceilf(boxH) + 12;
    RenderTexture2D rt = LoadRenderTexture(W * 4, H * 4);
    BeginTextureMode(rt);
    ClearBackground((Color){ 255, 255, 255, 0 });
    DrawN64Controller(6.0f * 4, 6.0f * 4, bw * 4, fmaxf(1.5f, 1.3f * 1920.0f * 0.387f * 4 / 340.0f), lit, WHITE);
    EndTextureMode();
    GenTextureMipmaps(&rt.texture);
    SetTextureFilter(rt.texture, TEXTURE_FILTER_TRILINEAR);
    RenderTexture2D out = LoadRenderTexture(W, H);
    BeginTextureMode(out);
    ClearBackground(atoi(argv[4]) ? (Color){ 40, 40, 60, 255 } : (Color){ 0, 0, 0, 0 });
    DrawTexturePro(rt.texture, (Rectangle){ 0, 0, (float)rt.texture.width, -(float)rt.texture.height }, (Rectangle){ 0, 0, (float)W, (float)H }, (Vector2){ 0, 0 }, 0, WHITE);
    EndTextureMode();
    Image im = LoadImageFromTexture(out.texture);
    ImageFlipVertical(&im);
    ExportImage(im, argv[1]);
    CloseWindow();
    return 0;
}
