/* n64core_rsp_rdp.h - NSO N64 framework (n64core): pure-C23 RSP + RDP
 * graphics & audio engine (F3D / F3DEX GBI display-list processor, 4KB TMEM
 * texture decoder, Z-buffered scanline triangle + TEXRECT/FILLRECT rasterizer
 * directly into RDRAM color/Z images). Header-only, zero external dependencies.
 *
 * Include after n64core_recomp.h.
 */
#ifndef N64CORE_RSP_RDP_H
#define N64CORE_RSP_RDP_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define N64_MAX_DL_DEPTH  32u
#define N64_MAX_MTX_DEPTH 16u
#define N64_MAX_VTX       32u
#define N64_MAX_LIGHTS    8u
#define N64_TMEM_SIZE     4096u

typedef struct {
    float m[4][4];
} N64Mat4;

typedef struct {
    float sx, sy, sz, inv_w;
    float s, t;
    float r, g, b, a;
    bool  valid;
} N64Vtx;

typedef struct {
    uint8_t fmt;      /* 0=RGBA, 1=YUV, 2=CI, 3=IA, 4=I */
    uint8_t siz;      /* 0=4b, 1=8b, 2=16b, 3=32b */
    uint16_t line;    /* 64-bit words per row */
    uint16_t tmem;    /* 64-bit word offset in TMEM */
    uint8_t palette;
    uint8_t cms, cmt; /* clamp/mirror flags */
    uint8_t masks, maskt;
    uint8_t shifts, shiftt;
    uint16_t uls, ult, lrs, lrt; /* 10.2 fixed */
} N64Tile;

typedef struct {
    float r, g, b;
    float dx, dy, dz;
} N64Light;

typedef struct N64CoreRspRdp {
    uint32_t seg[16];
    N64Mat4  mv_stack[N64_MAX_MTX_DEPTH];
    unsigned mv_top;
    N64Mat4  proj;
    N64Mat4  mvp;
    bool     mvp_dirty;

    /* Viewport */
    float vp_sx, vp_sy, vp_sz;
    float vp_tx, vp_ty, vp_tz;

    /* Scissor */
    int sc_x0, sc_y0, sc_x1, sc_y1;

    /* Geometry & Othermode */
    uint32_t geom_mode;
    uint32_t other_h;
    uint32_t other_l;
    uint32_t combine_h;
    uint32_t combine_l;

    /* Texture state */
    bool     tex_on;
    uint8_t  tex_tile;
    float    tex_scale_s;
    float    tex_scale_t;
    uint32_t timg_addr;
    uint8_t  timg_fmt;
    uint8_t  timg_siz;
    uint16_t timg_width;

    /* Color & Z images in RDRAM */
    uint32_t cimg_addr;
    uint8_t  cimg_fmt;
    uint8_t  cimg_siz;
    uint16_t cimg_width;
    uint32_t zimg_addr;

    /* Colors */
    uint32_t fill_color;
    uint8_t  prim_r, prim_g, prim_b, prim_a;
    uint8_t  env_r, env_g, env_b, env_a;
    uint8_t  fog_r, fog_g, fog_b, fog_a;

    /* Lights */
    unsigned num_lights;
    N64Light lights[N64_MAX_LIGHTS];
    float    amb_r, amb_g, amb_b;

    /* Vertices, tiles, 4KB TMEM */
    N64Vtx   vtx[N64_MAX_VTX];
    N64Tile  tiles[8];
    uint8_t  tmem[N64_TMEM_SIZE];

    /* Stats */
    uint64_t gfx_tasks;
    uint64_t aud_tasks;
    uint64_t tris_drawn;
    uint64_t rects_drawn;
} N64CoreRspRdp;

static inline void n64_mat4_ident(N64Mat4 *o)
{
    memset(o, 0, sizeof *o);
    o->m[0][0] = o->m[1][1] = o->m[2][2] = o->m[3][3] = 1.0f;
}

static inline void n64_mat4_mul(N64Mat4 *o, const N64Mat4 *a, const N64Mat4 *b)
{
    N64Mat4 r;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] +
                        a->m[i][2] * b->m[2][j] + a->m[i][3] * b->m[3][j];
        }
    }
    *o = r;
}

static inline void n64_rsp_init(N64CoreRspRdp *r)
{
    memset(r, 0, sizeof *r);
    n64_mat4_ident(&r->mv_stack[0]);
    n64_mat4_ident(&r->proj);
    n64_mat4_ident(&r->mvp);
    r->vp_sx = 160.0f; r->vp_sy = -120.0f; r->vp_sz = 511.0f;
    r->vp_tx = 160.0f; r->vp_ty =  120.0f; r->vp_tz = 511.0f;
    r->sc_x0 = 0; r->sc_y0 = 0; r->sc_x1 = 320; r->sc_y1 = 240;
    r->cimg_width = 320u;
    r->cimg_siz = 2u; /* 16-bit RGBA5551 */
    r->prim_r = r->prim_g = r->prim_b = r->prim_a = 255u;
    r->env_r = r->env_g = r->env_b = r->env_a = 255u;
    r->amb_r = r->amb_g = r->amb_b = 1.0f;
}

static inline uint32_t n64_seg_addr(const N64CoreRspRdp *r, uint32_t addr)
{
    if (addr >= 0x80000000u && addr < 0xC0000000u)
        return addr & 0x1FFFFFFFu;
    uint32_t s = (addr >> 24) & 0x0Fu;
    return (r->seg[s] + (addr & 0x00FFFFFFu)) & 0x1FFFFFFFu;
}

static inline uint16_t n64_pack_rgba5551(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | (a >= 128u ? 1u : 0u));
}

static inline void n64_unpack_rgba5551(uint16_t px, uint8_t *r, uint8_t *g, uint8_t *b, uint8_t *a)
{
    uint8_t r5 = (uint8_t)((px >> 11) & 0x1Fu);
    uint8_t g5 = (uint8_t)((px >> 6)  & 0x1Fu);
    uint8_t b5 = (uint8_t)((px >> 1)  & 0x1Fu);
    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g5 << 3) | (g5 >> 2));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
    *a = (px & 1u) ? 255u : 0u;
}

static inline void n64_rdp_plot(N64CoreRspRdp *r, uint8_t *rdram,
                                int x, int y, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca)
{
    if (x < r->sc_x0 || x >= r->sc_x1 || y < r->sc_y0 || y >= r->sc_y1) return;
    if (x < 0 || y < 0 || r->cimg_addr == 0u || r->cimg_width == 0u) return;
    if (ca < 8u) return; /* alpha cutout */

    uint32_t idx = (uint32_t)y * (uint32_t)r->cimg_width + (uint32_t)x;
    if (r->cimg_siz == 3u) {
        uint32_t addr = 0x80000000u | (r->cimg_addr + idx * 4u);
        if (ca < 248u) {
            uint32_t dst = n64core_rdram_r32(rdram, addr);
            uint8_t dr = (uint8_t)(dst >> 24), dg = (uint8_t)(dst >> 16), db = (uint8_t)(dst >> 8);
            unsigned a = ca, ia = 255u - ca;
            cr = (uint8_t)((cr * a + dr * ia) / 255u);
            cg = (uint8_t)((cg * a + dg * ia) / 255u);
            cb = (uint8_t)((cb * a + db * ia) / 255u);
        }
        n64core_rdram_w32(rdram, addr, ((uint32_t)cr << 24) | ((uint32_t)cg << 16) | ((uint32_t)cb << 8) | 0xFFu);
    } else {
        uint32_t addr = 0x80000000u | (r->cimg_addr + idx * 2u);
        if (ca < 248u) {
            uint8_t dr, dg, db, da;
            n64_unpack_rgba5551(n64core_rdram_r16(rdram, addr), &dr, &dg, &db, &da);
            unsigned a = ca, ia = 255u - ca;
            cr = (uint8_t)((cr * a + dr * ia) / 255u);
            cg = (uint8_t)((cg * a + dg * ia) / 255u);
            cb = (uint8_t)((cb * a + db * ia) / 255u);
        }
        n64core_rdram_w16(rdram, addr, n64_pack_rgba5551(cr, cg, cb, 255u));
    }
}

static inline int n64_wrap_coord(int c, int max_c, uint8_t cm, uint8_t mask)
{
    if (cm & 2u) { /* clamp */
        if (c < 0) return 0;
        if (c > max_c) return max_c;
    }
    if (mask > 0u) {
        int m = (1 << mask);
        if ((cm & 1u) && ((c >> mask) & 1))
            c = (m - 1) - (c & (m - 1));
        else
            c &= (m - 1);
    } else if (max_c >= 0) {
        if (c < 0) c = 0;
        if (c > max_c) c = max_c;
    }
    return c;
}

static inline void n64_sample_tmem(const N64CoreRspRdp *r, uint8_t tile_idx, int s, int t,
                                   uint8_t *or_, uint8_t *og, uint8_t *ob, uint8_t *oa)
{
    const N64Tile *tl = &r->tiles[tile_idx & 7u];
    int w = (int)((tl->lrs - tl->uls) >> 2);
    int h = (int)((tl->lrt - tl->ult) >> 2);
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    s = n64_wrap_coord(s - (int)(tl->uls >> 2), w, tl->cms, tl->masks);
    t = n64_wrap_coord(t - (int)(tl->ult >> 2), h, tl->cmt, tl->maskt);

    uint32_t row_bytes = (uint32_t)tl->line * 8u;
    uint32_t base = (uint32_t)tl->tmem * 8u + (uint32_t)t * row_bytes;

    if (tl->fmt == 0u && tl->siz == 2u) { /* RGBA16 */
        uint32_t off = (base + (uint32_t)s * 2u) & (N64_TMEM_SIZE - 2u);
        uint16_t px = (uint16_t)(((uint16_t)r->tmem[off] << 8) | r->tmem[off + 1u]);
        n64_unpack_rgba5551(px, or_, og, ob, oa);
    } else if (tl->fmt == 0u && tl->siz == 3u) { /* RGBA32 */
        uint32_t off = (base + (uint32_t)s * 4u) & (N64_TMEM_SIZE - 4u);
        *or_ = r->tmem[off]; *og = r->tmem[off + 1u]; *ob = r->tmem[off + 2u]; *oa = r->tmem[off + 3u];
    } else if (tl->fmt == 3u && tl->siz == 2u) { /* IA16 */
        uint32_t off = (base + (uint32_t)s * 2u) & (N64_TMEM_SIZE - 2u);
        uint8_t i = r->tmem[off], a = r->tmem[off + 1u];
        *or_ = *og = *ob = i; *oa = a;
    } else if (tl->fmt == 3u && tl->siz == 1u) { /* IA8 */
        uint32_t off = (base + (uint32_t)s) & (N64_TMEM_SIZE - 1u);
        uint8_t b = r->tmem[off];
        uint8_t i = (uint8_t)((b & 0xF0u) | (b >> 4));
        uint8_t a = (uint8_t)((b & 0x0Fu) | ((b & 0x0Fu) << 4));
        *or_ = *og = *ob = i; *oa = a;
    } else if (tl->fmt == 3u && tl->siz == 0u) { /* IA4 */
        uint32_t off = (base + ((uint32_t)s >> 1)) & (N64_TMEM_SIZE - 1u);
        uint8_t nib = (s & 1) ? (r->tmem[off] & 0x0Fu) : (r->tmem[off] >> 4);
        uint8_t i3 = (nib >> 1) & 7u;
        *or_ = *og = *ob = (uint8_t)((i3 << 5) | (i3 << 2) | (i3 >> 1));
        *oa = (nib & 1u) ? 255u : 0u;
    } else if (tl->fmt == 4u && tl->siz == 1u) { /* I8 */
        uint32_t off = (base + (uint32_t)s) & (N64_TMEM_SIZE - 1u);
        *or_ = *og = *ob = *oa = r->tmem[off];
    } else if (tl->fmt == 4u && tl->siz == 0u) { /* I4 */
        uint32_t off = (base + ((uint32_t)s >> 1)) & (N64_TMEM_SIZE - 1u);
        uint8_t nib = (s & 1) ? (r->tmem[off] & 0x0Fu) : (r->tmem[off] >> 4);
        *or_ = *og = *ob = *oa = (uint8_t)(nib | (nib << 4));
    } else if (tl->fmt == 2u) { /* CI4 / CI8 via TLUT in upper 2KB TMEM */
        uint8_t idx = 0u;
        if (tl->siz == 0u) {
            uint32_t off = (base + ((uint32_t)s >> 1)) & (N64_TMEM_SIZE - 1u);
            uint8_t nib = (s & 1) ? (r->tmem[off] & 0x0Fu) : (r->tmem[off] >> 4);
            idx = (uint8_t)((tl->palette << 4) | nib);
        } else {
            uint32_t off = (base + (uint32_t)s) & (N64_TMEM_SIZE - 1u);
            idx = r->tmem[off];
        }
        uint32_t toff = 2048u + (uint32_t)idx * 8u;
        uint16_t px = (uint16_t)(((uint16_t)r->tmem[toff & 4094u] << 8) | r->tmem[(toff + 1u) & 4095u]);
        n64_unpack_rgba5551(px, or_, og, ob, oa);
    } else {
        *or_ = *og = *ob = *oa = 255u;
    }
}

static inline void n64_rdp_draw_tri(N64CoreRspRdp *r, uint8_t *rdram,
                                    uint8_t i0, uint8_t i1, uint8_t i2)
{
    if (i0 >= N64_MAX_VTX || i1 >= N64_MAX_VTX || i2 >= N64_MAX_VTX) return;
    const N64Vtx *v0 = &r->vtx[i0], *v1 = &r->vtx[i1], *v2 = &r->vtx[i2];
    if (!v0->valid || !v1->valid || !v2->valid) return;

    float area = (v1->sx - v0->sx) * (v2->sy - v0->sy) - (v2->sx - v0->sx) * (v1->sy - v0->sy);
    if (fabsf(area) < 0.01f) return;
    /* Backface cull: G_CULL_BACK=0x2000, G_CULL_FRONT=0x1000 */
    if ((r->geom_mode & 0x00002000u) && area > 0.0f) return;
    if ((r->geom_mode & 0x00001000u) && area < 0.0f) return;

    float inv_area = 1.0f / area;
    int min_x = (int)floorf(fminf(v0->sx, fminf(v1->sx, v2->sx)));
    int max_x = (int)ceilf(fmaxf(v0->sx, fmaxf(v1->sx, v2->sx)));
    int min_y = (int)floorf(fminf(v0->sy, fminf(v1->sy, v2->sy)));
    int max_y = (int)ceilf(fmaxf(v0->sy, fmaxf(v1->sy, v2->sy)));

    if (min_x < r->sc_x0) min_x = r->sc_x0;
    if (min_y < r->sc_y0) min_y = r->sc_y0;
    if (max_x >= r->sc_x1) max_x = r->sc_x1 - 1;
    if (max_y >= r->sc_y1) max_y = r->sc_y1 - 1;
    if (min_x > max_x || min_y > max_y) return;

    bool z_cmp = (r->other_l & 0x10u) != 0u && r->zimg_addr != 0u;
    bool z_upd = (r->other_l & 0x20u) != 0u && r->zimg_addr != 0u;
    bool use_tex = r->tex_on;

    r->tris_drawn++;

    for (int y = min_y; y <= max_y; ++y) {
        float py = (float)y + 0.5f;
        for (int x = min_x; x <= max_x; ++x) {
            float px = (float)x + 0.5f;
            float w0 = ((v1->sx - px) * (v2->sy - py) - (v2->sx - px) * (v1->sy - py)) * inv_area;
            float w1 = ((v2->sx - px) * (v0->sy - py) - (v0->sx - px) * (v2->sy - py)) * inv_area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            if (z_cmp || z_upd) {
                float zf = w0 * v0->sz + w1 * v1->sz + w2 * v2->sz;
                if (zf < 0.0f) zf = 0.0f;
                if (zf > 65535.0f) zf = 65535.0f;
                uint16_t zi = (uint16_t)zf;
                uint32_t zaddr = 0x80000000u | (r->zimg_addr + ((uint32_t)y * (uint32_t)r->cimg_width + (uint32_t)x) * 2u);
                if (z_cmp && zi > n64core_rdram_r16(rdram, zaddr)) continue;
                if (z_upd) n64core_rdram_w16(rdram, zaddr, zi);
            }

            float cr = w0 * v0->r + w1 * v1->r + w2 * v2->r;
            float cg = w0 * v0->g + w1 * v1->g + w2 * v2->g;
            float cb = w0 * v0->b + w1 * v1->b + w2 * v2->b;
            float ca = w0 * v0->a + w1 * v1->a + w2 * v2->a;

            if (use_tex) {
                float ts = w0 * v0->s + w1 * v1->s + w2 * v2->s;
                float tt = w0 * v0->t + w1 * v1->t + w2 * v2->t;
                uint8_t tr, tg, tb, ta;
                n64_sample_tmem(r, r->tex_tile, (int)ts, (int)tt, &tr, &tg, &tb, &ta);
                cr = (cr * (float)tr) * (1.0f / 255.0f);
                cg = (cg * (float)tg) * (1.0f / 255.0f);
                cb = (cb * (float)tb) * (1.0f / 255.0f);
                ca = (ca * (float)ta) * (1.0f / 255.0f);
            }

            int ir = (int)cr, ig = (int)cg, ib = (int)cb, ia = (int)ca;
            if (ir < 0) ir = 0; else if (ir > 255) ir = 255;
            if (ig < 0) ig = 0; else if (ig > 255) ig = 255;
            if (ib < 0) ib = 0; else if (ib > 255) ib = 255;
            if (ia < 0) ia = 0; else if (ia > 255) ia = 255;
            n64_rdp_plot(r, rdram, x, y, (uint8_t)ir, (uint8_t)ig, (uint8_t)ib, (uint8_t)ia);
        }
    }
}

static inline void n64_rsp_load_mtx(N64CoreRspRdp *r, const uint8_t *rdram,
                                    uint32_t addr, uint8_t flags)
{
    N64Mat4 m;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            uint32_t idx = (uint32_t)(i * 4 + j);
            int16_t ip = (int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + idx * 2u));
            uint16_t fp = n64core_rdram_r16(rdram, 0x80000000u | (addr + 32u + idx * 2u));
            m.m[i][j] = (float)ip + (float)fp * (1.0f / 65536.0f);
        }
    }
    bool is_proj = (flags & 0x01u) != 0u;
    bool is_load = (flags & 0x02u) != 0u;
    bool is_push = (flags & 0x04u) != 0u;
    if (is_proj) {
        if (is_load) r->proj = m;
        else n64_mat4_mul(&r->proj, &m, &r->proj);
    } else {
        if (is_push && r->mv_top + 1u < N64_MAX_MTX_DEPTH) {
            r->mv_stack[r->mv_top + 1u] = r->mv_stack[r->mv_top];
            r->mv_top++;
        }
        if (is_load) r->mv_stack[r->mv_top] = m;
        else n64_mat4_mul(&r->mv_stack[r->mv_top], &m, &r->mv_stack[r->mv_top]);
    }
    r->mvp_dirty = true;
}

static inline void n64_rsp_load_vtx(N64CoreRspRdp *r, const uint8_t *rdram,
                                    uint32_t addr, unsigned count, unsigned v0)
{
    if (r->mvp_dirty) {
        n64_mat4_mul(&r->mvp, &r->mv_stack[r->mv_top], &r->proj);
        r->mvp_dirty = false;
    }
    bool lighting = (r->geom_mode & 0x00020000u) != 0u;
    const N64Mat4 *mv = &r->mv_stack[r->mv_top];

    for (unsigned i = 0u; i < count && v0 + i < N64_MAX_VTX; ++i) {
        uint32_t va = 0x80000000u | (addr + i * 16u);
        float vx = (float)(int16_t)n64core_rdram_r16(rdram, va + 0u);
        float vy = (float)(int16_t)n64core_rdram_r16(rdram, va + 2u);
        float vz = (float)(int16_t)n64core_rdram_r16(rdram, va + 4u);
        int16_t ts = (int16_t)n64core_rdram_r16(rdram, va + 8u);
        int16_t tt = (int16_t)n64core_rdram_r16(rdram, va + 10u);
        uint8_t c0 = n64core_rdram_r8(rdram, va + 12u);
        uint8_t c1 = n64core_rdram_r8(rdram, va + 13u);
        uint8_t c2 = n64core_rdram_r8(rdram, va + 14u);
        uint8_t c3 = n64core_rdram_r8(rdram, va + 15u);

        float cx = vx * r->mvp.m[0][0] + vy * r->mvp.m[1][0] + vz * r->mvp.m[2][0] + r->mvp.m[3][0];
        float cy = vx * r->mvp.m[0][1] + vy * r->mvp.m[1][1] + vz * r->mvp.m[2][1] + r->mvp.m[3][1];
        float cz = vx * r->mvp.m[0][2] + vy * r->mvp.m[1][2] + vz * r->mvp.m[2][2] + r->mvp.m[3][2];
        float cw = vx * r->mvp.m[0][3] + vy * r->mvp.m[1][3] + vz * r->mvp.m[2][3] + r->mvp.m[3][3];

        N64Vtx *o = &r->vtx[v0 + i];
        if (cw <= 0.001f) { o->valid = false; continue; }
        float inv_w = 1.0f / cw;
        o->sx = r->vp_tx + (cx * inv_w) * r->vp_sx;
        o->sy = r->vp_ty - (cy * inv_w) * r->vp_sy;
        o->sz = (r->vp_tz + (cz * inv_w) * r->vp_sz) * 32.0f;
        o->inv_w = inv_w;
        o->s = (float)ts * r->tex_scale_s * (1.0f / 32.0f);
        o->t = (float)tt * r->tex_scale_t * (1.0f / 32.0f);
        o->valid = true;

        if (lighting) {
            float nx = (float)(int8_t)c0 * (1.0f / 127.0f);
            float ny = (float)(int8_t)c1 * (1.0f / 127.0f);
            float nz = (float)(int8_t)c2 * (1.0f / 127.0f);
            float wnx = nx * mv->m[0][0] + ny * mv->m[1][0] + nz * mv->m[2][0];
            float wny = nx * mv->m[0][1] + ny * mv->m[1][1] + nz * mv->m[2][1];
            float wnz = nx * mv->m[0][2] + ny * mv->m[1][2] + nz * mv->m[2][2];
            float nlen = sqrtf(wnx * wnx + wny * wny + wnz * wnz);
            if (nlen > 1e-4f) { wnx /= nlen; wny /= nlen; wnz /= nlen; }
            float lr = r->amb_r, lg = r->amb_g, lb = r->amb_b;
            for (unsigned li = 0u; li < r->num_lights && li < N64_MAX_LIGHTS; ++li) {
                float d = wnx * r->lights[li].dx + wny * r->lights[li].dy + wnz * r->lights[li].dz;
                if (d > 0.0f) {
                    lr += d * r->lights[li].r;
                    lg += d * r->lights[li].g;
                    lb += d * r->lights[li].b;
                }
            }
            o->r = fminf(255.0f, lr * 255.0f);
            o->g = fminf(255.0f, lg * 255.0f);
            o->b = fminf(255.0f, lb * 255.0f);
            o->a = (float)c3;
        } else {
            o->r = (float)c0; o->g = (float)c1; o->b = (float)c2; o->a = (float)c3;
        }
    }
}

/* Execute an N64 F3D / F3DEX GBI display list in RDRAM */
static inline void n64_rsp_run_gfx(N64CoreRspRdp *r, uint8_t *rdram, uint32_t dl_vram)
{
    uint32_t stack[N64_MAX_DL_DEPTH];
    unsigned sp = 0u;
    uint32_t pc = n64_seg_addr(r, dl_vram);
    unsigned steps = 0u;
    r->gfx_tasks++;

    while (steps++ < 200000u) {
        uint32_t w0 = n64core_rdram_r32(rdram, 0x80000000u | pc);
        uint32_t w1 = n64core_rdram_r32(rdram, 0x80000000u | (pc + 4u));
        pc += 8u;
        uint8_t cmd = (uint8_t)(w0 >> 24);

        switch (cmd) {
        case 0x00: /* G_SPNOOP */
        case 0xE6: /* G_RDPLOADSYNC */
        case 0xE7: /* G_RDPPIPESYNC */
        case 0xE8: /* G_RDPTILESYNC */
        case 0xE9: /* G_RDPFULLSYNC */
            break;

        case 0x01: /* G_MTX */
            n64_rsp_load_mtx(r, rdram, n64_seg_addr(r, w1), (uint8_t)((w0 >> 16) & 0xFFu));
            break;

        case 0x03: { /* G_MOVEMEM */
            uint8_t type = (uint8_t)((w0 >> 16) & 0xFFu);
            uint32_t addr = n64_seg_addr(r, w1);
            if (type == 0x80u) { /* G_MV_VIEWPORT */
                r->vp_sx = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 0u)) * 0.25f;
                r->vp_sy = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 2u)) * 0.25f;
                r->vp_sz = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 4u)) * 0.25f;
                r->vp_tx = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 8u)) * 0.25f;
                r->vp_ty = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 10u)) * 0.25f;
                r->vp_tz = (float)(int16_t)n64core_rdram_r16(rdram, 0x80000000u | (addr + 12u)) * 0.25f;
            } else if (type >= 0x86u && type <= 0x94u && ((type - 0x86u) & 1u) == 0u) {
                unsigned li = (type - 0x86u) / 2u;
                float lr = (float)n64core_rdram_r8(rdram, 0x80000000u | (addr + 0u)) * (1.0f / 255.0f);
                float lg = (float)n64core_rdram_r8(rdram, 0x80000000u | (addr + 1u)) * (1.0f / 255.0f);
                float lb = (float)n64core_rdram_r8(rdram, 0x80000000u | (addr + 2u)) * (1.0f / 255.0f);
                if (li == r->num_lights) {
                    r->amb_r = lr; r->amb_g = lg; r->amb_b = lb;
                } else if (li < N64_MAX_LIGHTS) {
                    float dx = (float)(int8_t)n64core_rdram_r8(rdram, 0x80000000u | (addr + 8u));
                    float dy = (float)(int8_t)n64core_rdram_r8(rdram, 0x80000000u | (addr + 9u));
                    float dz = (float)(int8_t)n64core_rdram_r8(rdram, 0x80000000u | (addr + 10u));
                    float l = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (l > 1e-4f) { dx /= l; dy /= l; dz /= l; }
                    r->lights[li] = (N64Light){ lr, lg, lb, dx, dy, dz };
                }
            }
            break;
        }

        case 0x04: { /* G_VTX (F3D) */
            unsigned n = ((w0 >> 20) & 0x0Fu) + 1u;
            unsigned v0 = (w0 >> 16) & 0x0Fu;
            n64_rsp_load_vtx(r, rdram, n64_seg_addr(r, w1), n, v0);
            break;
        }

        case 0x06: { /* G_DL */
            uint8_t branch = (uint8_t)((w0 >> 16) & 0xFFu);
            if (!branch && sp < N64_MAX_DL_DEPTH) stack[sp++] = pc;
            pc = n64_seg_addr(r, w1);
            break;
        }

        case 0xB6: /* G_CLEARGEOMETRYMODE */
            r->geom_mode &= ~w1;
            break;

        case 0xB7: /* G_SETGEOMETRYMODE */
            r->geom_mode |= w1;
            break;

        case 0xB8: /* G_ENDDL */
            if (sp == 0u) return;
            pc = stack[--sp];
            break;

        case 0xB9: { /* G_SETOTHERMODE_L */
            unsigned shift = (w0 >> 8) & 0xFFu;
            unsigned len = w0 & 0xFFu;
            uint32_t mask = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << shift);
            r->other_l = (r->other_l & ~mask) | (w1 & mask);
            break;
        }

        case 0xBA: { /* G_SETOTHERMODE_H */
            unsigned shift = (w0 >> 8) & 0xFFu;
            unsigned len = w0 & 0xFFu;
            uint32_t mask = (len >= 32u) ? 0xFFFFFFFFu : (((1u << len) - 1u) << shift);
            r->other_h = (r->other_h & ~mask) | (w1 & mask);
            break;
        }

        case 0xBB: /* G_TEXTURE */
            r->tex_on = (w0 & 1u) != 0u;
            r->tex_tile = (uint8_t)((w0 >> 8) & 7u);
            r->tex_scale_s = (float)((w1 >> 16) & 0xFFFFu) * (1.0f / 65536.0f);
            r->tex_scale_t = (float)(w1 & 0xFFFFu) * (1.0f / 65536.0f);
            break;

        case 0xBC: { /* G_MOVEWORD */
            uint8_t idx = (uint8_t)(w0 & 0xFFu);
            uint16_t off = (uint16_t)((w0 >> 8) & 0xFFFFu);
            if (idx == 0x06u) { /* G_MW_SEGMENT */
                r->seg[(off >> 2) & 0x0Fu] = w1 & 0x1FFFFFFFu;
            } else if (idx == 0x02u) { /* G_MW_NUMLIGHT */
                r->num_lights = (w1 >= 0x80000000u) ? (((w1 - 0x80000000u) / 32u) - 1u) : 1u;
                if (r->num_lights > N64_MAX_LIGHTS) r->num_lights = N64_MAX_LIGHTS;
            }
            break;
        }

        case 0xBD: /* G_POPMTX */
            if (r->mv_top > 0u) { r->mv_top--; r->mvp_dirty = true; }
            break;

        case 0xBF: /* G_TRI1 (F3D: indices * 10) */
            n64_rdp_draw_tri(r, rdram,
                             (uint8_t)(((w1 >> 16) & 0xFFu) / 10u),
                             (uint8_t)(((w1 >> 8)  & 0xFFu) / 10u),
                             (uint8_t)((w1 & 0xFFu) / 10u));
            break;

        case 0xE4: /* G_TEXRECT */
        case 0xE5: { /* G_TEXRECTFLIP */
            int xh = (int)((w1 >> 12) & 0xFFFu) >> 2;
            int yh = (int)(w1 & 0xFFFu) >> 2;
            int xl = (int)((w0 >> 12) & 0xFFFu) >> 2;
            int yl = (int)(w0 & 0xFFFu) >> 2;
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            /* Read following word (G_RDPHALF_1 / inline s,t,dsdx,dtdy) */
            uint32_t w2 = n64core_rdram_r32(rdram, 0x80000000u | pc);
            uint32_t w3 = n64core_rdram_r32(rdram, 0x80000000u | (pc + 4u));
            pc += 8u;
            int16_t s0 = (int16_t)(w2 >> 16), t0 = (int16_t)(w2 & 0xFFFFu);
            int16_t dsdx = (int16_t)(w3 >> 16), dtdy = (int16_t)(w3 & 0xFFFFu);
            if (((w2 >> 24) == 0xB4u) || ((w2 >> 24) == 0xE1u)) {
                /* F3D split TEXRECT: 2nd cmd is RDPHALF_1, 3rd is RDPHALF_2 */
                uint32_t w5 = n64core_rdram_r32(rdram, 0x80000000u | (pc + 4u));
                pc += 8u;
                s0 = (int16_t)(w3 >> 16); t0 = (int16_t)(w3 & 0xFFFFu);
                dsdx = (int16_t)(w5 >> 16); dtdy = (int16_t)(w5 & 0xFFFFu);
            }
            if (dsdx == 0) dsdx = 1024;
            if (dtdy == 0) dtdy = 1024;
            r->rects_drawn++;
            for (int y = yh; y < yl; ++y) {
                int tt = ((int)t0 << 5) + (y - yh) * (int)dtdy;
                for (int x = xh; x < xl; ++x) {
                    int ss = ((int)s0 << 5) + (x - xh) * (int)dsdx;
                    uint8_t tr, tg, tb, ta;
                    n64_sample_tmem(r, tile, ss >> 10, tt >> 10, &tr, &tg, &tb, &ta);
                    n64_rdp_plot(r, rdram, x, y, tr, tg, tb, ta);
                }
            }
            break;
        }

        case 0xED: /* G_SETSCISSOR */
            r->sc_x0 = (int)((w0 >> 12) & 0xFFFu) >> 2;
            r->sc_y0 = (int)(w0 & 0xFFFu) >> 2;
            r->sc_x1 = (int)((w1 >> 12) & 0xFFFu) >> 2;
            r->sc_y1 = (int)(w1 & 0xFFFu) >> 2;
            break;

        case 0xF0: { /* G_LOADTLUT */
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            unsigned count = (((w1 >> 12) & 0xFFFu) >> 2) + 1u;
            uint32_t dst = (uint32_t)r->tiles[tile].tmem * 8u;
            for (unsigned i = 0u; i < count && i < 256u; ++i) {
                uint16_t px = n64core_rdram_r16(rdram, 0x80000000u | (r->timg_addr + i * 2u));
                uint32_t off = (dst + i * 8u) & (N64_TMEM_SIZE - 2u);
                r->tmem[off] = (uint8_t)(px >> 8);
                r->tmem[off + 1u] = (uint8_t)(px & 0xFFu);
            }
            break;
        }

        case 0xF2: { /* G_SETTILESIZE */
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            r->tiles[tile].uls = (uint16_t)((w0 >> 12) & 0xFFFu);
            r->tiles[tile].ult = (uint16_t)(w0 & 0xFFFu);
            r->tiles[tile].lrs = (uint16_t)((w1 >> 12) & 0xFFFu);
            r->tiles[tile].lrt = (uint16_t)(w1 & 0xFFFu);
            break;
        }

        case 0xF3: { /* G_LOADBLOCK */
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            unsigned texels = ((w1 >> 12) & 0xFFFu) + 1u;
            unsigned bpp_bits = 4u << r->timg_siz;
            unsigned nbytes = (texels * bpp_bits + 7u) / 8u;
            if (nbytes > N64_TMEM_SIZE) nbytes = N64_TMEM_SIZE;
            uint32_t dst = (uint32_t)r->tiles[tile].tmem * 8u;
            for (unsigned i = 0u; i < nbytes; ++i) {
                r->tmem[(dst + i) & (N64_TMEM_SIZE - 1u)] =
                    n64core_rdram_r8(rdram, 0x80000000u | (r->timg_addr + i));
            }
            break;
        }

        case 0xF4: { /* G_LOADTILE */
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            unsigned uls = ((w0 >> 12) & 0xFFFu) >> 2;
            unsigned ult = (w0 & 0xFFFu) >> 2;
            unsigned lrs = ((w1 >> 12) & 0xFFFu) >> 2;
            unsigned lrt = (w1 & 0xFFFu) >> 2;
            unsigned bpp = 1u << r->timg_siz; /* nibbles per texel: 1,2,4,8 */
            uint32_t dst_base = (uint32_t)r->tiles[tile].tmem * 8u;
            uint32_t dst_stride = (uint32_t)r->tiles[tile].line * 8u;
            uint32_t src_stride = ((uint32_t)r->timg_width * bpp) / 2u;
            for (unsigned y = ult; y <= lrt; ++y) {
                uint32_t row_off = ((uls * bpp) / 2u);
                uint32_t row_len = (((lrs - uls + 1u) * bpp) + 1u) / 2u;
                for (unsigned x = 0u; x < row_len; ++x) {
                    uint32_t doff = dst_base + (y - ult) * dst_stride + x;
                    if (doff < N64_TMEM_SIZE)
                        r->tmem[doff] = n64core_rdram_r8(rdram, 0x80000000u | (r->timg_addr + y * src_stride + row_off + x));
                }
            }
            break;
        }

        case 0xF5: { /* G_SETTILE */
            uint8_t tile = (uint8_t)((w1 >> 24) & 7u);
            N64Tile *tl = &r->tiles[tile];
            tl->fmt = (uint8_t)((w0 >> 21) & 7u);
            tl->siz = (uint8_t)((w0 >> 19) & 3u);
            tl->line = (uint16_t)((w0 >> 9) & 0x1FFu);
            tl->tmem = (uint16_t)(w0 & 0x1FFu);
            tl->palette = (uint8_t)((w1 >> 20) & 0x0Fu);
            tl->cmt = (uint8_t)((w1 >> 18) & 3u);
            tl->maskt = (uint8_t)((w1 >> 14) & 0x0Fu);
            tl->shiftt = (uint8_t)((w1 >> 10) & 0x0Fu);
            tl->cms = (uint8_t)((w1 >> 8) & 3u);
            tl->masks = (uint8_t)((w1 >> 4) & 0x0Fu);
            tl->shifts = (uint8_t)(w1 & 0x0Fu);
            break;
        }

        case 0xF6: { /* G_FILLRECT */
            int xh = (int)((w1 >> 12) & 0xFFFu) >> 2;
            int yh = (int)(w1 & 0xFFFu) >> 2;
            int xl = (int)((w0 >> 12) & 0xFFFu) >> 2;
            int yl = (int)(w0 & 0xFFFu) >> 2;
            unsigned cyc = (r->other_h >> 20) & 3u;
            if (cyc >= 2u) { xl++; yl++; } /* FILL/COPY mode is inclusive */
            r->rects_drawn++;
            uint16_t fc16 = (uint16_t)(r->fill_color & 0xFFFFu);
            uint8_t fr, fg, fb, fa;
            if (cyc == 3u) { /* G_CYC_FILL */
                if (r->cimg_addr == r->zimg_addr && r->zimg_addr != 0u) {
                    /* Z-buffer clear */
                    for (int y = yh; y < yl; ++y) {
                        if (y < r->sc_y0 || y >= r->sc_y1) continue;
                        for (int x = xh; x < xl; ++x) {
                            if (x < r->sc_x0 || x >= r->sc_x1) continue;
                            uint32_t za = 0x80000000u | (r->zimg_addr + ((uint32_t)y * r->cimg_width + (uint32_t)x) * 2u);
                            n64core_rdram_w16(rdram, za, fc16);
                        }
                    }
                    break;
                }
                n64_unpack_rgba5551(fc16, &fr, &fg, &fb, &fa);
                fa = 255u;
            } else {
                fr = r->prim_r; fg = r->prim_g; fb = r->prim_b; fa = r->prim_a;
            }
            for (int y = yh; y < yl; ++y) {
                for (int x = xh; x < xl; ++x) {
                    n64_rdp_plot(r, rdram, x, y, fr, fg, fb, fa);
                }
            }
            break;
        }

        case 0xF7: /* G_SETFILLCOLOR */
            r->fill_color = w1;
            break;
        case 0xF8: /* G_SETFOGCOLOR */
            r->fog_r = (uint8_t)(w1 >> 24); r->fog_g = (uint8_t)(w1 >> 16);
            r->fog_b = (uint8_t)(w1 >> 8);  r->fog_a = (uint8_t)w1;
            break;
        case 0xFA: /* G_SETPRIMCOLOR */
            r->prim_r = (uint8_t)(w1 >> 24); r->prim_g = (uint8_t)(w1 >> 16);
            r->prim_b = (uint8_t)(w1 >> 8);  r->prim_a = (uint8_t)w1;
            break;
        case 0xFB: /* G_SETENVCOLOR */
            r->env_r = (uint8_t)(w1 >> 24); r->env_g = (uint8_t)(w1 >> 16);
            r->env_b = (uint8_t)(w1 >> 8);  r->env_a = (uint8_t)w1;
            break;
        case 0xFC: /* G_SETCOMBINE */
            r->combine_h = w0; r->combine_l = w1;
            break;
        case 0xFD: /* G_SETTIMG */
            r->timg_fmt = (uint8_t)((w0 >> 21) & 7u);
            r->timg_siz = (uint8_t)((w0 >> 19) & 3u);
            r->timg_width = (uint16_t)((w0 & 0xFFFu) + 1u);
            r->timg_addr = n64_seg_addr(r, w1);
            break;
        case 0xFE: /* G_SETZIMG */
            r->zimg_addr = n64_seg_addr(r, w1);
            break;
        case 0xFF: /* G_SETCIMG */
            r->cimg_fmt = (uint8_t)((w0 >> 21) & 7u);
            r->cimg_siz = (uint8_t)((w0 >> 19) & 3u);
            r->cimg_width = (uint16_t)((w0 & 0xFFFu) + 1u);
            r->cimg_addr = n64_seg_addr(r, w1);
            break;

        default:
            break;
        }
    }
}

static inline void n64_rsp_run_task(N64CoreRspRdp *r, uint8_t *rdram, uint32_t task_vram)
{
    uint32_t type = n64core_rdram_r32(rdram, task_vram + 0x00u);
    uint32_t data_ptr = n64core_rdram_r32(rdram, task_vram + 0x30u);
    if (type == 1u && data_ptr != 0u) { /* M_GFXTASK */
        n64_rsp_run_gfx(r, rdram, data_ptr);
    } else if (type == 2u) { /* M_AUDTASK */
        r->aud_tasks++;
    }
}

#endif /* N64CORE_RSP_RDP_H */

