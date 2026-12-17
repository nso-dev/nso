/* nes.c - the shared NES runtime (see nes.h). */
#include "nes.h"

#include <string.h>

/* ------------------------------------------------------------------ PPU */

static const uint8_t ppu_boot_palette[32] = {
    0x09, 0x01, 0x00, 0x01, 0x00, 0x02, 0x02, 0x0D, 0x08, 0x10, 0x08, 0x24, 0x00, 0x00, 0x04, 0x2C,
    0x09, 0x01, 0x34, 0x03, 0x00, 0x04, 0x00, 0x14, 0x08, 0x3A, 0x00, 0x02, 0x00, 0x20, 0x2C, 0x08,
};

static void cpu_set_nmi(Nes *n, bool on) { n->s.cpu.nmi_line = on; }
static void oam_dma_start(Nes *n, uint8_t page);
static void frame_end(Nes *n);

static uint16_t ciram_index(const Nes *n, uint16_t addr)
{
    uint16_t a = addr & 0x0FFF;
    return n->s.vertical_mirroring ? (a & 0x07FF) : (uint16_t)(((a >> 1) & 0x0400) | (a & 0x03FF));
}

static uint8_t vram_read(Nes *n, uint16_t addr)
{
    n->s.ppu.bus = addr;
    addr &= 0x3FFF;
    if (addr < 0x2000) return n->s.ppu.chr[addr];
    return n->s.ppu.ciram[ciram_index(n, addr)];
}

static void vram_write(Nes *n, uint16_t addr, uint8_t value)
{
    addr &= 0x3FFF;
    if (addr < 0x2000) n->s.ppu.chr[addr] = value;
    else n->s.ppu.ciram[ciram_index(n, addr)] = value;
}

static uint8_t palette_read(const NesPpu *p, uint16_t addr)
{
    addr &= 0x1F;
    if ((addr & 0x13) == 0x10) addr &= 0x0F;
    return p->palette[addr];
}

static void palette_write(NesPpu *p, uint16_t addr, uint8_t value)
{
    addr &= 0x1F;
    value &= 0x3F;
    if ((addr & 0x03) == 0) {
        p->palette[addr & 0x0F] = value;
        p->palette[(addr & 0x0F) | 0x10] = value;
    } else {
        p->palette[addr] = value;
    }
}

static void ppu_min_cycles(NesPpu *p)
{
    p->min_bg = p->show_bg ? (p->bg_left ? 0 : 8) : 300;
    p->min_spr = p->show_spr ? (p->spr_left ? 0 : 8) : 300;
    p->min_spr_std = p->min_spr;
}

/* the PPU's data bus latch: bits not driven by a read keep their last value, and fade after 3 frames */
static void ppu_set_open_bus(NesPpu *p, uint8_t mask, uint8_t value)
{
    if (mask == 0xFF) {
        p->open_bus = value;
        for (int i = 0; i < 8; i++) p->open_bus_stamp[i] = p->frame_count;
        return;
    }
    for (int i = 0; i < 8; i++) {
        uint8_t bit = (uint8_t)(1u << i);
        if (mask & bit) {
            p->open_bus = (uint8_t)((p->open_bus & ~bit) | (value & bit));
            p->open_bus_stamp[i] = p->frame_count;
        } else if (p->frame_count - p->open_bus_stamp[i] > 3) {
            p->open_bus &= (uint8_t)~bit;
        }
    }
}

static uint8_t ppu_apply_open_bus(NesPpu *p, uint8_t mask, uint8_t value)
{
    ppu_set_open_bus(p, (uint8_t)~mask, value);
    return value | (p->open_bus & mask);
}

static void ppu_inc_x(NesPpu *p)
{
    if ((p->v & 0x001F) == 31) p->v = (uint16_t)((p->v & ~0x001F) ^ 0x0400);
    else p->v++;
}

static void ppu_inc_y(NesPpu *p)
{
    uint16_t v = p->v;
    if ((v & 0x7000) != 0x7000) {
        v += 0x1000;
    } else {
        v &= (uint16_t)~0x7000;
        int y = (v & 0x03E0) >> 5;
        if (y == 29) {
            y = 0;
            v ^= 0x0800;
        } else if (y == 31) {
            y = 0;
        } else {
            y++;
        }
        v = (uint16_t)((v & ~0x03E0) | (y << 5));
    }
    p->v = v;
}

static void ppu_vram_increment(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    if (p->scanline >= 240 || !p->rendering) {
        p->v = (uint16_t)((p->v + (p->vram_inc32 ? 32 : 1)) & 0x7FFF);
        p->bus = p->v & 0x3FFF;
    } else {
        ppu_inc_x(p);
        ppu_inc_y(p);
    }
}

static uint8_t ppu_read_reg(Nes *n, uint16_t addr)
{
    NesPpu *p = &n->s.ppu;
    uint8_t mask = 0xFF, value = 0;
    switch (addr & 7) {
    case 2:
        p->w = false;
        value = (uint8_t)((p->overflow << 5) | (p->spr0_hit << 6) | (p->vbl << 7));
        p->vbl = false;
        cpu_set_nmi(n, false);
        if (p->scanline == 241 && p->cycle == 0) p->prevent_vbl = true;
        mask = 0x1F;
        break;
    case 4:
        if (p->scanline <= 239 && p->rendering) {
            if (p->cycle >= 257 && p->cycle <= 320) {
                int step = (p->cycle - 257) % 8 > 3 ? 3 : (p->cycle - 257) % 8;
                p->oam2_addr = (uint8_t)((p->cycle - 257) / 8 * 4 + step);
                p->oam_buf = p->oam2[p->oam2_addr];
            }
            value = p->oam_buf;
        } else {
            value = p->oam[p->oam_addr];
        }
        mask = 0x00;
        break;
    case 7:
        if (p->ignore_read) break;
        value = p->read_buffer;
        p->read_buffer = vram_read(n, p->bus & 0x3FFF);
        if ((p->bus & 0x3FFF) >= 0x3F00) {
            value = (uint8_t)((palette_read(p, p->bus) & (p->grayscale ? 0x30 : 0x3F)) | (p->open_bus & 0xC0));
            mask = 0xC0;
        } else {
            mask = 0x00;
        }
        p->ignore_read = 6;
        p->need_update = true;
        p->need_vram_inc = true;
        break;
    default:
        break;
    }
    return ppu_apply_open_bus(p, mask, value);
}

static void ppu_write_reg(Nes *n, uint16_t addr, uint8_t value)
{
    NesPpu *p = &n->s.ppu;
    ppu_set_open_bus(p, 0xFF, value);
    switch (addr & 7) {
    case 0:
        p->t = (uint16_t)((p->t & ~0x0C00) | ((value & 0x03) << 10));
        p->vram_inc32 = value & 0x04;
        p->spr_table = (value & 0x08) ? 0x1000 : 0x0000;
        p->bg_table = (value & 0x10) ? 0x1000 : 0x0000;
        p->tall_sprites = value & 0x20;
        p->nmi_on_vbl = value & 0x80;
        if (!p->nmi_on_vbl) cpu_set_nmi(n, false);
        else if (p->vbl) cpu_set_nmi(n, true);
        break;
    case 1:
        p->grayscale = value & 0x01;
        p->bg_left = value & 0x02;
        p->spr_left = value & 0x04;
        p->show_bg = value & 0x08;
        p->show_spr = value & 0x10;
        p->emphasis = (uint8_t)(value >> 5);
        if (p->rendering != (p->show_bg || p->show_spr)) p->need_update = true;
        ppu_min_cycles(p);
        break;
    case 3:
        p->oam_addr = value;
        break;
    case 4:
        if (p->scanline >= 240 || !p->rendering) {
            if ((p->oam_addr & 0x03) == 0x02) value &= 0xE3;
            p->oam[p->oam_addr++] = value;
        } else {
            p->oam_addr = (uint8_t)(p->oam_addr + 4);
        }
        break;
    case 5:
        if (p->w) {
            p->t = (uint16_t)((p->t & ~0x73E0) | ((value & 0xF8) << 2) | ((value & 0x07) << 12));
        } else {
            p->x = value & 0x07;
            p->t = (uint16_t)((p->t & ~0x001F) | (value >> 3));
        }
        p->w = !p->w;
        break;
    case 6:
        if (p->w) {
            p->t = (uint16_t)((p->t & ~0x00FF) | value);
            p->need_update = true;
            p->vram_delay = 3;
            p->vram_pending = p->t;
        } else {
            p->t = (uint16_t)((p->t & ~0xFF00) | ((value & 0x3F) << 8));
        }
        p->w = !p->w;
        break;
    case 7:
        if ((p->bus & 0x3FFF) >= 0x3F00) {
            palette_write(p, p->bus, value);
        } else if (p->scanline >= 240 || !p->rendering) {
            vram_write(n, p->bus, value);
        } else {
            vram_write(n, p->bus, (uint8_t)(p->bus & 0xFF));
        }
        p->need_update = true;
        p->need_vram_inc = true;
        break;
    }
}

static void ppu_fetch_tile(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    if (!p->rendering) return;
    switch (p->cycle & 7) {
    case 1:
        p->prev_pal = p->cur_pal;
        p->cur_pal = p->tile_pal;
        p->shift_lo |= p->tile_lo;
        p->shift_hi |= p->tile_hi;
        p->tile_addr = (uint16_t)((vram_read(n, 0x2000 | (p->v & 0x0FFF)) << 4) | (p->v >> 12) | p->bg_table);
        break;
    case 3: {
        int shift = ((p->v >> 4) & 0x04) | (p->v & 0x02);
        uint16_t at = (uint16_t)(0x23C0 | (p->v & 0x0C00) | ((p->v >> 4) & 0x38) | ((p->v >> 2) & 0x07));
        p->tile_pal = (uint8_t)(((vram_read(n, at) >> shift) & 0x03) << 2);
        break;
    }
    case 5:
        p->tile_lo = vram_read(n, p->tile_addr);
        break;
    case 7:
        p->tile_hi = vram_read(n, (uint16_t)(p->tile_addr + 8));
        break;
    }
}

static uint16_t ppu_sprite_addr(const NesPpu *p, uint8_t tile, uint8_t line)
{
    if (p->tall_sprites)
        return (uint16_t)((((tile & 0x01) ? 0x1000 : 0x0000) | ((tile & ~0x01) << 4)) + (line >= 8 ? line + 8 : line));
    return (uint16_t)(((tile << 4) | p->spr_table) + line);
}

static void ppu_load_sprite(Nes *n, uint8_t y, uint8_t tile, uint8_t attr, uint8_t x)
{
    NesPpu *p = &n->s.ppu;
    bool vflip = attr & 0x80;
    uint8_t line = (uint8_t)(vflip ? (p->tall_sprites ? 15 : 7) - (p->scanline - y) : p->scanline - y);
    uint16_t addr = ppu_sprite_addr(p, tile, line);
    if (p->spr_index < p->spr_count && y < 240) {
        NesSprite *s = &p->spr[p->spr_index];
        s->behind = attr & 0x20;
        s->hflip = attr & 0x40;
        s->pal = (uint8_t)(((attr & 0x03) << 2) | 0x10);
        s->lo = vram_read(n, addr);
        s->hi = vram_read(n, (uint16_t)(addr + 8));
        s->x = x;
        if (p->scanline >= 0)
            for (int i = 0; i < 8 && x + i + 1 < 257; i++) p->has_sprite[x + i + 1] = true;
    } else {
        addr = ppu_sprite_addr(p, 0xFF, 0);
        vram_read(n, addr);
        vram_read(n, (uint16_t)(addr + 8));
    }
    p->spr_index++;
}

static uint8_t ppu_pixel(NesPpu *p)
{
    uint8_t bg = 0, spr_bg = 0;
    int cyc = p->cycle;
    if (cyc > p->min_bg) {
        spr_bg = (uint8_t)((((p->shift_lo << p->x) & 0x8000) >> 15) | (((p->shift_hi << p->x) & 0x8000) >> 14));
        bg = spr_bg;
    }
    if (p->has_sprite[cyc] && cyc > p->min_spr) {
        for (uint32_t i = 0; i < p->spr_count; i++) {
            int shift = cyc - p->spr[i].x - 1;
            if (shift < 0 || shift >= 8) continue;
            const NesSprite *s = &p->spr[i];
            uint8_t c = s->hflip ? (uint8_t)(((s->lo >> shift) & 1) | (((s->hi >> shift) & 1) << 1))
                                 : (uint8_t)((((s->lo << shift) & 0x80) >> 7) | (((s->hi << shift) & 0x80) >> 6));
            if (c == 0) continue;
            if (i == 0 && spr_bg && p->spr0_visible && cyc != 256 && p->show_bg && !p->spr0_hit && cyc > p->min_spr_std)
                p->spr0_hit = true;
            if (bg == 0 || !s->behind) return (uint8_t)(s->pal + c);
            break;
        }
    }
    return (uint8_t)(((p->x + ((cyc - 1) & 7) < 8) ? p->prev_pal : p->cur_pal) + bg);
}

static void ppu_draw(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    uint8_t c;
    if (p->rendering || (p->v & 0x3F00) != 0x3F00) {
        uint8_t i = ppu_pixel(p);
        c = p->palette[(i & 0x03) ? i : 0];
    } else {
        c = p->palette[p->v & 0x1F];
    }
    if (p->grayscale) c &= 0x30;
    n->fb[(p->scanline << 8) + p->cycle - 1] = c;
}

static bool ppu_in_range(const NesPpu *p, uint8_t y)
{
    return p->scanline >= y && p->scanline < y + (p->tall_sprites ? 16 : 8);
}

static void ppu_eval(NesPpu *p)
{
    if (!p->rendering) return;
    int cyc = p->cycle;
    if (cyc < 65) {
        p->oam_buf = 0xFF;
        p->oam2[(cyc - 1) >> 1] = 0xFF;
        return;
    }
    if (cyc & 1) {
        if (cyc == 65) {
            p->spr0_added = false;
            p->in_range = false;
            p->oam2_addr = 0;
            p->overflow_bug = 0;
            p->copy_done = false;
            p->eval_h = (p->oam_addr >> 2) & 0x3F;
            p->eval_l = p->oam_addr & 0x03;
            p->first_spr_addr = (uint8_t)(p->eval_h * 4);
            p->last_spr_addr = p->first_spr_addr;
        }
        p->oam_buf = p->oam[p->oam_addr];
        return;
    }
    if (cyc == 256) {
        p->spr0_visible = p->spr0_added;
        p->spr_count = (uint32_t)((p->oam2_addr + 3) >> 2);
    }
    if (p->copy_done) {
        p->eval_h = (p->eval_h + 1) & 0x3F;
        if (p->oam2_addr >= 0x20) p->oam_buf = p->oam2[p->oam2_addr & 0x1F];
    } else {
        if (!p->in_range && ppu_in_range(p, p->oam_buf)) p->in_range = true;
        if (p->oam2_addr < 0x20) {
            p->oam2[p->oam2_addr] = p->oam_buf;
            if (p->in_range) {
                if (cyc == 66) p->spr0_added = true;
                p->eval_l++;
                p->oam2_addr++;
                if (p->eval_l >= 4) {
                    p->eval_h = (p->eval_h + 1) & 0x3F;
                    p->eval_l = 0;
                    if (p->eval_h == 0) p->copy_done = true;
                }
                if ((p->oam2_addr & 0x03) == 0) {
                    p->in_range = false;
                    p->last_spr_addr = (uint8_t)((p->eval_h - 1) * 4);
                    if (p->eval_l != 0 && !ppu_in_range(p, p->oam_buf)) p->eval_l = 0;
                }
            } else {
                p->eval_h = (p->eval_h + 1) & 0x3F;
                p->eval_l = 0;
                if (p->eval_h == 0) p->copy_done = true;
            }
        } else {
            p->oam_buf = p->oam2[p->oam2_addr & 0x1F];
            if (p->in_range) {
                p->overflow = true;
                p->eval_l++;
                if (p->eval_l == 4) {
                    p->eval_h = (p->eval_h + 1) & 0x3F;
                    p->eval_l = 0;
                }
                if (p->overflow_bug == 0) {
                    p->overflow_bug = 3;
                } else {
                    p->overflow_bug--;
                    if (p->overflow_bug == 0) {
                        p->copy_done = true;
                        p->eval_l = 0;
                    }
                }
            } else {
                p->eval_h = (p->eval_h + 1) & 0x3F;
                p->eval_l = (p->eval_l + 1) & 0x03;
                if (p->eval_h == 0) p->copy_done = true;
            }
        }
    }
    p->oam_addr = (uint8_t)((p->eval_l & 0x03) | (p->eval_h << 2));
}

static void ppu_scanline_dot(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    int cyc = p->cycle;
    if (cyc <= 256) {
        ppu_fetch_tile(n);
        if (p->prev_rendering && (cyc & 7) == 0) {
            ppu_inc_x(p);
            if (cyc == 256) ppu_inc_y(p);
        }
        if (p->scanline >= 0) {
            ppu_draw(n);
            p->shift_lo <<= 1;
            p->shift_hi <<= 1;
            ppu_eval(p);
        } else if (cyc < 9) {
            if (cyc == 1) {
                p->vbl = false;
                cpu_set_nmi(n, false);
            }
            if (p->oam_addr >= 0x08 && p->rendering) p->oam[cyc - 1] = p->oam[(p->oam_addr & 0xF8) + cyc - 1];
        }
    } else if (cyc <= 320) {
        if (cyc == 257) {
            p->spr_index = 0;
            memset(p->has_sprite, 0, sizeof p->has_sprite);
            if (p->prev_rendering) p->v = (uint16_t)((p->v & ~0x041F) | (p->t & 0x041F));
        }
        if (p->rendering) {
            p->oam_addr = 0;
            switch ((cyc - 257) % 8) {
            case 0: vram_read(n, 0x2000 | (p->v & 0x0FFF)); break;
            case 2: vram_read(n, (uint16_t)(0x23C0 | (p->v & 0x0C00) | ((p->v >> 4) & 0x38) | ((p->v >> 2) & 0x07))); break;
            case 4: {
                const uint8_t *o = p->oam2 + p->spr_index * 4;
                ppu_load_sprite(n, o[0], o[1], o[2], o[3]);
                break;
            }
            }
            if (p->scanline == -1 && cyc >= 280 && cyc <= 304) p->v = (uint16_t)((p->v & ~0x7BE0) | (p->t & 0x7BE0));
        }
    } else if (cyc <= 336) {
        ppu_fetch_tile(n);
        if (cyc == 321) {
            if (p->rendering) p->oam_buf = p->oam2[0];
        } else if (p->prev_rendering && (cyc == 328 || cyc == 336)) {
            p->shift_lo <<= 8;
            p->shift_hi <<= 8;
            ppu_inc_x(p);
        }
    } else if (cyc == 337 || cyc == 339) {
        if (p->rendering) {
            p->tile_addr = vram_read(n, 0x2000 | (p->v & 0x0FFF));
            if (p->scanline == -1 && cyc == 339 && (p->frame_count & 1)) p->cycle = 340;
        }
    }
}

static void ppu_first_dot(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    p->cycle = 0;
    if (++p->scanline > 260) {
        p->scanline = -1;
        p->spr_count = 0;
        ppu_min_cycles(p);
    }
    if (p->scanline == 241) {
        n->s.pad[0] = n->s.pending_pad[0];
        n->s.pad[1] = n->s.pending_pad[1];
    }
    if (p->scanline < 240) {
        if (p->scanline == -1) {
            p->overflow = false;
            p->spr0_hit = false;
        } else if (p->prev_rendering) {
            if (p->scanline > 0 || !(p->frame_count & 1))
                p->bus = (uint16_t)((p->tile_addr << 4) | (p->v >> 12) | p->bg_table);
        }
    } else if (p->scanline == 240) {
        p->bus = p->v & 0x3FFF;
        frame_end(n);
        p->frame_count++;
    }
}

static void ppu_update_state(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    p->need_update = false;
    if (p->prev_rendering != p->rendering) {
        p->prev_rendering = p->rendering;
        if (p->scanline < 240 && !p->prev_rendering) {
            p->bus = p->v & 0x3FFF;
            if (p->cycle >= 65 && p->cycle <= 256) {
                p->oam_addr++;
                p->eval_h = (p->oam_addr >> 2) & 0x3F;
                p->eval_l = p->oam_addr & 0x03;
            }
        }
    }
    if (p->rendering != (p->show_bg || p->show_spr)) {
        p->rendering = p->show_bg || p->show_spr;
        p->need_update = true;
    }
    if (p->vram_delay > 0) {
        p->vram_delay--;
        if (p->vram_delay == 0) {
            p->v = p->vram_pending;
            p->t = p->v;
            if (p->scanline >= 240 || !p->rendering) p->bus = p->v & 0x3FFF;
        } else {
            p->need_update = true;
        }
    }
    if (p->ignore_read > 0) {
        p->ignore_read--;
        if (p->ignore_read > 0) p->need_update = true;
    }
    if (p->need_vram_inc) {
        p->need_vram_inc = false;
        ppu_vram_increment(n);
    }
}

static void ppu_exec(Nes *n)
{
    NesPpu *p = &n->s.ppu;
    if (p->cycle < 340) {
        p->cycle++;
        if (p->scanline < 240) {
            ppu_scanline_dot(n);
        } else if (p->cycle == 1 && p->scanline == 241) {
            if (!p->prevent_vbl) {
                p->vbl = true;
                if (p->nmi_on_vbl) cpu_set_nmi(n, true);
            }
            p->prevent_vbl = false;
        }
    } else {
        ppu_first_dot(n);
    }
    if (p->need_update) ppu_update_state(n);
}

static void ppu_run(Nes *n, uint64_t to)
{
    NesPpu *p = &n->s.ppu;
    do {
        ppu_exec(n);
        p->master += 4;
    } while (p->master + 4 <= to);
}

static void ppu_power(NesPpu *p)
{
    memset(p, 0, sizeof *p);
    memcpy(p->palette, ppu_boot_palette, sizeof p->palette);
    p->scanline = -1;
    p->cycle = 340;
    p->frame_count = 1;
    ppu_min_cycles(p);
}

/* ------------------------------------------------------------------ APU */

static const uint8_t apu_length_table[32] = {
    10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
    12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};
static const uint16_t apu_noise_period[16] = { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 };
static const uint16_t apu_dmc_period[16] = { 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 };
static const int32_t apu_step_cycles[2][6] = {
    { 7457, 14913, 22371, 29828, 29829, 29830 },
    { 7457, 14913, 22371, 29829, 37281, 37282 },
};
static const uint8_t apu_step_type[6] = { 1, 2, 1, 0, 2, 0 };   /* 1 quarter frame, 2 half frame */
static const uint8_t apu_duty[4][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 1 }, { 0, 0, 0, 0, 0, 0, 1, 1 }, { 0, 0, 0, 0, 1, 1, 1, 1 }, { 1, 1, 1, 1, 1, 1, 0, 0 },
};
static const uint8_t apu_triangle[32] = {
    15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
};

static void cpu_irq_set(Nes *n, uint8_t src) { n->s.cpu.irq |= src; }
static void cpu_irq_clear(Nes *n, uint8_t src) { n->s.cpu.irq &= (uint8_t)~src; }
static void dmc_dma_start(Nes *n);
static void dmc_dma_stop(Nes *n);

/* an output change of channel ch at APU cycle t of the current audio block */
static void audio_level(Nes *n, int ch, uint32_t t, uint8_t value)
{
    if (n->ch_out[ch] == value) return;
    if (t > NES_AUDIO_BLOCK) t = NES_AUDIO_BLOCK;
    /* the console's non-linear mixer, recorded as a level step at cycle t */
    int32_t before, after;
    {
        uint8_t o[5];
        memcpy(o, n->ch_out, 5);
        int32_t sq = o[0] + o[1];
        int32_t tnd = 3 * o[2] + 2 * o[3] + o[4];
        before = (int32_t)(sq ? 95.88 * 32767.0 / (8128.0 / sq + 100.0) : 0) +
                 (int32_t)(tnd ? 159.79 * 32767.0 / (22638.0 / tnd + 100.0) : 0);
        o[ch] = value;
        sq = o[0] + o[1];
        tnd = 3 * o[2] + 2 * o[3] + o[4];
        after = (int32_t)(sq ? 95.88 * 32767.0 / (8128.0 / sq + 100.0) : 0) +
                (int32_t)(tnd ? 159.79 * 32767.0 / (22638.0 / tnd + 100.0) : 0);
    }
    n->mix[t] = (int16_t)(n->mix[t] + (after - before));
    n->ch_out[ch] = value;
}

static bool timer_tick(NesTimer *t, uint32_t target)
{
    int32_t to_run = (int32_t)(target - t->previous);
    if (to_run > t->timer) {
        t->previous += t->timer + 1u;
        t->timer = t->period;
        return true;
    }
    t->timer = (uint16_t)(t->timer - to_run);
    t->previous = target;
    return false;
}

static void length_load(Nes *n, NesLength *l, uint8_t index)
{
    if (l->enabled) {
        l->reload = apu_length_table[index];
        l->previous = l->counter;
        n->s.apu.need_run = true;
    }
}

static void length_init(Nes *n, NesLength *l, bool halt)
{
    n->s.apu.need_run = true;
    l->new_halt = halt;
}

static void length_reload(NesLength *l)
{
    if (l->reload) {
        if (l->counter == l->previous) l->counter = l->reload;
        l->reload = 0;
    }
    l->halt = l->new_halt;
}

static void length_tick(NesLength *l)
{
    if (l->counter > 0 && !l->halt) l->counter--;
}

static void length_enable(NesLength *l, bool on)
{
    if (!on) l->counter = 0;
    l->enabled = on;
}

static void envelope_init(Nes *n, NesEnvelope *e, uint8_t value)
{
    length_init(n, &e->len, value & 0x20);
    e->constant = value & 0x10;
    e->volume = value & 0x0F;
}

static void envelope_tick(NesEnvelope *e)
{
    if (e->start) {
        e->start = false;
        e->counter = 15;
        e->divider = (int8_t)e->volume;
        return;
    }
    if (--e->divider < 0) {
        e->divider = (int8_t)e->volume;
        if (e->counter > 0) e->counter--;
        else if (e->len.halt) e->counter = 15;
    }
}

static uint8_t envelope_volume(const NesEnvelope *e)
{
    if (!e->len.counter) return 0;
    return e->constant ? e->volume : e->counter;
}

static void square_target(Nes *n, int i)
{
    NesApu *a = &n->s.apu;
    uint16_t shift = (uint16_t)(a->sq[i].period >> a->sq[i].sweep_shift);
    if (a->sq[i].sweep_neg) {
        a->sq[i].sweep_target = (uint32_t)(a->sq[i].period - shift - (i == 0 ? 1 : 0));
        if (shift > a->sq[i].period) a->sq[i].sweep_target = 0;
    } else {
        a->sq[i].sweep_target = (uint32_t)a->sq[i].period + shift;
    }
}

static void square_period(Nes *n, int i, uint16_t period)
{
    NesApu *a = &n->s.apu;
    a->sq[i].period = period;
    a->sq[i].timer.period = (uint16_t)(period * 2 + 1);
    square_target(n, i);
}

static bool square_muted(const NesApu *a, int i)
{
    return a->sq[i].period < 8 || (!a->sq[i].sweep_neg && a->sq[i].sweep_target > 0x7FF);
}

static void square_output(Nes *n, int i, uint32_t t)
{
    NesApu *a = &n->s.apu;
    uint8_t out = square_muted(a, i) ? 0 : (uint8_t)(apu_duty[a->sq[i].duty][a->sq[i].duty_pos] * envelope_volume(&a->sq[i].env));
    audio_level(n, i, t, out);
}

static void square_run(Nes *n, int i, uint32_t target)
{
    NesApu *a = &n->s.apu;
    while (timer_tick(&a->sq[i].timer, target)) {
        a->sq[i].duty_pos = (a->sq[i].duty_pos - 1) & 7;
        square_output(n, i, a->sq[i].timer.previous);
    }
}

static void square_sweep(Nes *n, int i)
{
    NesApu *a = &n->s.apu;
    if (a->sq[i].sweep_div > 0) a->sq[i].sweep_div--;
    if (a->sq[i].sweep_div == 0 || a->sq[i].sweep_reload) {
        if (a->sq[i].sweep_div == 0 && a->sq[i].sweep_on && a->sq[i].sweep_shift && !square_muted(a, i))
            square_period(n, i, (uint16_t)a->sq[i].sweep_target);
        a->sq[i].sweep_div = a->sq[i].sweep_period;
        a->sq[i].sweep_reload = false;
    }
}

static void triangle_run(Nes *n, uint32_t target)
{
    NesApu *a = &n->s.apu;
    while (timer_tick(&a->tri.timer, target)) {
        if (a->tri.len.counter && a->tri.linear) {
            a->tri.pos = (a->tri.pos + 1) & 31;
            audio_level(n, 2, a->tri.timer.previous, a->tri.timer.period < 2 ? 7 : apu_triangle[a->tri.pos]);
        }
    }
}

static void noise_run(Nes *n, uint32_t target)
{
    NesApu *a = &n->s.apu;
    while (timer_tick(&a->noise.timer, target)) {
        uint16_t fb = (uint16_t)((a->noise.shift ^ (a->noise.shift >> (a->noise.mode ? 6 : 1))) & 1);
        a->noise.shift = (uint16_t)((a->noise.shift >> 1) | (fb << 14));
        audio_level(n, 3, a->noise.timer.previous, (a->noise.shift & 1) ? 0 : envelope_volume(&a->noise.env));
    }
}

static void dmc_init_sample(Nes *n)
{
    NesApu *a = &n->s.apu;
    a->dmc.addr = a->dmc.sample_addr;
    a->dmc.remaining = a->dmc.sample_len;
    a->dmc.need_run |= a->dmc.remaining > 0;
}

static void dmc_start_transfer(Nes *n)
{
    if (n->s.apu.dmc.empty && n->s.apu.dmc.remaining > 0) dmc_dma_start(n);
}

static void dmc_set_buffer(Nes *n, uint8_t value)
{
    NesApu *a = &n->s.apu;
    if (a->dmc.remaining > 0) {
        a->dmc.buffer = value;
        a->dmc.empty = false;
        if (++a->dmc.addr == 0) a->dmc.addr = 0x8000;
        if (--a->dmc.remaining == 0) {
            if (a->dmc.loop) dmc_init_sample(n);
            else if (a->dmc.irq_on) cpu_irq_set(n, NES_IRQ_DMC);
        }
    }
    if (a->dmc.sample_len == 1 && !a->dmc.loop && a->dmc.bits == 1 && a->dmc.timer.timer < 2) {
        a->dmc.shift = a->dmc.buffer;
        a->dmc.empty = false;
        dmc_init_sample(n);
        a->dmc.stop_delay = 3;
    }
}

static void dmc_run(Nes *n, uint32_t target)
{
    NesApu *a = &n->s.apu;
    while (timer_tick(&a->dmc.timer, target)) {
        if (!a->dmc.silence) {
            if (a->dmc.shift & 1) {
                if (a->dmc.level <= 125) a->dmc.level += 2;
            } else if (a->dmc.level >= 2) {
                a->dmc.level -= 2;
            }
            a->dmc.shift >>= 1;
        }
        if (--a->dmc.bits == 0) {
            a->dmc.bits = 8;
            if (a->dmc.empty) {
                a->dmc.silence = true;
            } else {
                a->dmc.silence = false;
                a->dmc.shift = a->dmc.buffer;
                a->dmc.empty = true;
                a->dmc.need_run = true;
                if (a->dmc.start_delay == 0) dmc_start_transfer(n);
            }
        }
        a->dmc.out = a->dmc.level;
        audio_level(n, 4, a->dmc.timer.previous, a->dmc.level);
    }
}

static void dmc_clock(Nes *n)
{
    NesApu *a = &n->s.apu;
    if (a->dmc.stop_delay && --a->dmc.stop_delay == 0) {
        a->dmc.remaining = 0;
        dmc_dma_stop(n);
    }
    if (a->dmc.start_delay && --a->dmc.start_delay == 0) dmc_start_transfer(n);
    a->dmc.need_run = a->dmc.stop_delay || a->dmc.start_delay || a->dmc.remaining;
}

static void apu_frame_tick(Nes *n, uint8_t type)
{
    NesApu *a = &n->s.apu;
    envelope_tick(&a->sq[0].env);
    envelope_tick(&a->sq[1].env);
    if (a->tri.reload_flag) a->tri.linear = a->tri.linear_reload;
    else if (a->tri.linear > 0) a->tri.linear--;
    if (!a->tri.control) a->tri.reload_flag = false;
    envelope_tick(&a->noise.env);
    if (type == 2) {
        length_tick(&a->sq[0].env.len);
        length_tick(&a->sq[1].env.len);
        length_tick(&a->tri.len);
        length_tick(&a->noise.env.len);
        square_sweep(n, 0);
        square_sweep(n, 1);
    }
}

static uint32_t apu_frame_run(Nes *n, int32_t *to_run)
{
    NesApu *a = &n->s.apu;
    uint32_t ran;
    int32_t step_at = apu_step_cycles[a->fc_mode][a->fc_step];
    if (a->fc_previous + *to_run >= step_at) {
        if (a->fc_mode == 0 && a->fc_step >= 3) {
            a->fc_irq = true;
            a->fc_irq_clear = 0;
            if (!a->fc_inhibit) {
                cpu_irq_set(n, NES_IRQ_FRAME);
            } else if (a->fc_step == 5) {
                a->fc_irq = false;
                a->fc_irq_clear = 0;
            }
        }
        uint8_t type = apu_step_type[a->fc_step];
        if (type && !a->fc_block) {
            apu_frame_tick(n, type);
            a->fc_block = 2;
        }
        ran = step_at < a->fc_previous ? 0 : (uint32_t)(step_at - a->fc_previous);
        *to_run -= (int32_t)ran;
        if (++a->fc_step == 6) {
            a->fc_step = 0;
            a->fc_previous = 0;
        } else {
            a->fc_previous += (int32_t)ran;
        }
    } else {
        ran = (uint32_t)*to_run;
        *to_run = 0;
        a->fc_previous += (int32_t)ran;
    }
    if (a->fc_new >= 0 && --a->fc_delay == 0) {
        a->fc_mode = (a->fc_new & 0x80) ? 1 : 0;
        a->fc_delay = -1;
        a->fc_step = 0;
        a->fc_previous = 0;
        a->fc_new = -1;
        if (a->fc_mode && !a->fc_block) {
            apu_frame_tick(n, 2);
            a->fc_block = 2;
        }
    }
    if (a->fc_block > 0) a->fc_block--;
    return ran;
}

static void apu_run(Nes *n)
{
    NesApu *a = &n->s.apu;
    int32_t to_run = (int32_t)(a->cycle - a->previous);
    while (to_run > 0) {
        a->previous += apu_frame_run(n, &to_run);
        length_reload(&a->sq[0].env.len);
        length_reload(&a->sq[1].env.len);
        length_reload(&a->noise.env.len);
        length_reload(&a->tri.len);
        square_run(n, 0, a->previous);
        square_run(n, 1, a->previous);
        noise_run(n, a->previous);
        triangle_run(n, a->previous);
        dmc_run(n, a->previous);
    }
}

static bool apu_need_run(Nes *n)
{
    NesApu *a = &n->s.apu;
    if (a->dmc.need_run) dmc_clock(n);
    if (a->dmc.need_run || a->need_run) {
        a->need_run = false;
        return true;
    }
    int32_t to_run = (int32_t)(a->cycle - a->previous);
    if (a->fc_new >= 0 || a->fc_block > 0 || a->fc_previous + to_run >= apu_step_cycles[a->fc_mode][a->fc_step] - 1)
        return true;
    if (a->dmc.irq_on && a->dmc.remaining > 0) {
        uint32_t empty_in = (uint32_t)(a->dmc.bits + (a->dmc.remaining - 1) * 8) * a->dmc.timer.period;
        if ((uint32_t)to_run >= empty_in) return true;
    }
    return false;
}

static void audio_block(Nes *n);

static void apu_clock(Nes *n)
{
    NesApu *a = &n->s.apu;
    a->cycle++;
    if (a->cycle == NES_AUDIO_BLOCK - 1) {
        dmc_clock(n);
        apu_run(n);
        audio_block(n);
        a->cycle = 0;
        a->previous = 0;
        a->sq[0].timer.previous = a->sq[1].timer.previous = 0;
        a->tri.timer.previous = a->noise.timer.previous = a->dmc.timer.previous = 0;
    } else if (apu_need_run(n)) {
        apu_run(n);
    }
}

static bool apu_frame_irq_flag(Nes *n)
{
    NesApu *a = &n->s.apu;
    if (a->fc_irq) {
        uint64_t clock = n->s.cpu.cycles;
        if (a->fc_irq_clear == 0) {
            a->fc_irq_clear = clock + ((clock & 1) ? 2 : 1);
        } else if (clock >= a->fc_irq_clear) {
            a->fc_irq_clear = 0;
            a->fc_irq = false;
        }
    }
    return a->fc_irq;
}

static uint8_t apu_status(Nes *n)
{
    NesApu *a = &n->s.apu;
    apu_run(n);
    uint8_t v = (uint8_t)((a->sq[0].env.len.counter > 0) | ((a->sq[1].env.len.counter > 0) << 1) |
                          ((a->tri.len.counter > 0) << 2) | ((a->noise.env.len.counter > 0) << 3) |
                          ((a->dmc.remaining > 0) << 4));
    if (apu_frame_irq_flag(n)) v |= 0x40;
    if (n->s.cpu.irq & NES_IRQ_DMC) v |= 0x80;
    v |= n->s.open_bus & 0x20;
    cpu_irq_clear(n, NES_IRQ_FRAME);
    return v;
}

static void apu_write(Nes *n, uint16_t addr, uint8_t value)
{
    NesApu *a = &n->s.apu;
    apu_run(n);
    if (addr < 0x4008) {
        int i = (addr >> 2) & 1;
        switch (addr & 3) {
        case 0:
            envelope_init(n, &a->sq[i].env, value);
            a->sq[i].duty = value >> 6;
            break;
        case 1:
            a->sq[i].sweep_on = value & 0x80;
            a->sq[i].sweep_neg = value & 0x08;
            a->sq[i].sweep_period = (uint8_t)(((value & 0x70) >> 4) + 1);
            a->sq[i].sweep_shift = value & 0x07;
            square_target(n, i);
            a->sq[i].sweep_reload = true;
            break;
        case 2:
            square_period(n, i, (uint16_t)((a->sq[i].period & 0x0700) | value));
            break;
        case 3:
            length_load(n, &a->sq[i].env.len, value >> 3);
            square_period(n, i, (uint16_t)((a->sq[i].period & 0xFF) | ((value & 0x07) << 8)));
            a->sq[i].duty_pos = 0;
            a->sq[i].env.start = true;
            break;
        }
        square_output(n, i, a->previous);
        return;
    }
    switch (addr) {
    case 0x4008:
        a->tri.control = value & 0x80;
        a->tri.linear_reload = value & 0x7F;
        length_init(n, &a->tri.len, a->tri.control);
        break;
    case 0x400A:
        a->tri.timer.period = (uint16_t)((a->tri.timer.period & 0xFF00) | value);
        break;
    case 0x400B:
        length_load(n, &a->tri.len, value >> 3);
        a->tri.timer.period = (uint16_t)((a->tri.timer.period & 0xFF) | ((value & 0x07) << 8));
        a->tri.reload_flag = true;
        break;
    case 0x400C:
        envelope_init(n, &a->noise.env, value);
        break;
    case 0x400E:
        a->noise.timer.period = (uint16_t)(apu_noise_period[value & 0x0F] - 1);
        a->noise.mode = value & 0x80;
        break;
    case 0x400F:
        length_load(n, &a->noise.env.len, value >> 3);
        a->noise.env.start = true;
        break;
    case 0x4010:
        a->dmc.irq_on = value & 0x80;
        a->dmc.loop = value & 0x40;
        a->dmc.timer.period = (uint16_t)(apu_dmc_period[value & 0x0F] - 1);
        if (!a->dmc.irq_on) cpu_irq_clear(n, NES_IRQ_DMC);
        break;
    case 0x4011:
        a->dmc.level = value & 0x7F;
        a->dmc.out = a->dmc.level;
        audio_level(n, 4, a->previous, a->dmc.level);
        break;
    case 0x4012:
        a->dmc.sample_addr = (uint16_t)(0xC000 | (value << 6));
        break;
    case 0x4013:
        a->dmc.sample_len = (uint16_t)((value << 4) | 1);
        break;
    case 0x4015:
        cpu_irq_clear(n, NES_IRQ_DMC);
        length_enable(&a->sq[0].env.len, value & 0x01);
        length_enable(&a->sq[1].env.len, value & 0x02);
        length_enable(&a->tri.len, value & 0x04);
        length_enable(&a->noise.env.len, value & 0x08);
        if (!(value & 0x10)) {
            if (a->dmc.stop_delay == 0) a->dmc.stop_delay = (n->s.cpu.cycles & 1) ? 3 : 2;
            a->dmc.need_run = true;
        } else if (a->dmc.remaining == 0) {
            dmc_init_sample(n);
            a->dmc.start_delay = (n->s.cpu.cycles & 1) ? 3 : 2;
            a->dmc.need_run = true;
        }
        break;
    case 0x4017:
        a->fc_new = value;
        a->fc_delay = (n->s.cpu.cycles & 1) ? 4 : 3;
        a->fc_inhibit = value & 0x40;
        if (a->fc_inhibit) {
            cpu_irq_clear(n, NES_IRQ_FRAME);
            a->fc_irq = false;
            a->fc_irq_clear = 0;
        }
        break;
    }
}

static void apu_power(NesApu *a)
{
    memset(a, 0, sizeof *a);
    a->dmc.sample_addr = 0xC000;
    a->dmc.sample_len = 1;
    a->dmc.empty = true;
    a->dmc.bits = 8;
    a->dmc.silence = true;
    a->dmc.timer.period = (uint16_t)(apu_dmc_period[0] - 1);
    a->dmc.timer.timer = a->dmc.timer.period;
    a->noise.shift = 1;
    a->noise.timer.period = (uint16_t)(apu_noise_period[0] - 1);
    a->fc_new = 0;
    a->fc_delay = 3;
}

/* the block's mixed level, one value per APU cycle, box-filtered down to the output rate, DC removed */
static void audio_block(Nes *n)
{
    int32_t level = n->hp_prev_in;
    for (uint32_t t = 0; t < NES_AUDIO_BLOCK - 1; t++) {
        level += n->mix[t];
        n->audio_acc += level;
        n->audio_n++;
        n->audio_phase += 1.0;
        if (n->audio_phase >= n->audio_step) {
            n->audio_phase -= n->audio_step;
            int32_t in = (int32_t)(n->audio_acc / n->audio_n);
            n->audio_acc = 0;
            n->audio_n = 0;
            int32_t out = in - n->hp_prev_out;
            n->hp_prev_out += (in - n->hp_prev_out) >> 8;
            if (out > 32767) out = 32767;
            if (out < -32768) out = -32768;
            if (n->audio_len < sizeof n->audio / sizeof n->audio[0]) n->audio[n->audio_len++] = (int16_t)out;
        }
    }
    level += n->mix[NES_AUDIO_BLOCK - 1] + n->mix[NES_AUDIO_BLOCK];
    n->hp_prev_in = level;
    memset(n->mix, 0, sizeof n->mix);
}

/* ------------------------------------------------------------------ CPU bus */

static void pad_refresh(Nes *n)
{
    n->s.pad_shift[0] = n->s.pad[0];
    n->s.pad_shift[1] = n->s.pad[1];
}

static void pad_write_apply(Nes *n)
{
    bool was = n->s.strobe;
    n->s.strobe = n->s.pad_write_value & 1;
    if (was && !n->s.strobe) pad_refresh(n);
}

static uint8_t pad_read(Nes *n, int port)
{
    if (n->s.strobe) pad_refresh(n);
    uint8_t bit = n->s.pad_shift[port] & 1;
    n->s.pad_shift[port] = (uint8_t)((n->s.pad_shift[port] >> 1) | 0x80);
    return (uint8_t)((n->s.open_bus & 0xE0) | bit);
}

static void start_cycle(Nes *n, bool read)
{
    NesCpu *c = &n->s.cpu;
    c->master += read ? 5 : 7;
    c->cycles++;
    ppu_run(n, c->master - 1);
    apu_clock(n);
    if (n->s.pad_write_pending && --n->s.pad_write_pending == 0) pad_write_apply(n);
}

static void end_cycle(Nes *n, bool read)
{
    NesCpu *c = &n->s.cpu;
    c->master += read ? 7 : 5;
    ppu_run(n, c->master - 1);
    c->prev_need_nmi = c->need_nmi;
    if (!c->prev_nmi_line && c->nmi_line) c->need_nmi = true;
    c->prev_nmi_line = c->nmi_line;
    c->prev_run_irq = c->run_irq;
    c->run_irq = c->irq && !(c->p & NES_I);
}

/* the bus access itself (no cycle): what the CPU or a DMA unit reads */
static uint8_t bus_read(Nes *n, uint16_t addr)
{
    uint8_t v;
    if (addr < 0x2000) {
        v = n->s.ram[addr & 0x07FF];
    } else if (addr < 0x4000) {
        v = ppu_read_reg(n, addr);
    } else if (addr == 0x4015) {
        return apu_status(n);          /* the external bus keeps its value */
    } else if (addr == 0x4016 || addr == 0x4017) {
        v = pad_read(n, addr & 1);
    } else if (addr < 0x8000) {
        v = n->s.open_bus;
    } else {
        v = nes_prg(n, addr);
    }
    n->s.open_bus = v;
    return v;
}

static void log_write(Nes *n, uint16_t addr, uint8_t value)
{
    if (n->write_count < NES_MAX_WRITES)
        n->writes[n->write_count++] = (NesWrite){ (uint32_t)(n->s.cpu.cycles - n->nmi_cycle), addr, value };
}

static void bus_write(Nes *n, uint16_t addr, uint8_t value)
{
    if (addr < 0x2000) {
        n->s.ram[addr & 0x07FF] = value;
    } else if (addr < 0x4000) {
        ppu_write_reg(n, addr, value);
    } else if (addr < 0x4018) {
        log_write(n, addr, value);
        if (addr == 0x4014) {
            oam_dma_start(n, value);
        } else if (addr == 0x4016) {
            n->s.pad_write_value = value;
            n->s.pad_write_pending = (n->s.cpu.cycles & 1) ? 1 : 2;
        } else {
            apu_write(n, addr, value);
        }
    } else if (addr >= 0x8000) {
        n->s.prg_bank = value;
        n->s.bank_switched = true;
    }
    n->s.open_bus = value;
}

static void oam_dma_start(Nes *n, uint8_t page)
{
    n->s.cpu.oam_dma = true;
    n->s.cpu.oam_page = page;
    n->s.cpu.need_halt = true;
}

static void dmc_dma_start(Nes *n)
{
    n->s.cpu.dmc_dma = true;
    n->s.cpu.need_dummy = true;
    n->s.cpu.need_halt = true;
}

static void dmc_dma_stop(Nes *n)
{
    NesCpu *c = &n->s.cpu;
    if (!c->dmc_dma) return;
    if (c->need_halt) {
        c->dmc_dma = false;
        c->need_dummy = false;
        c->need_halt = false;
    } else {
        c->abort_dmc = true;
    }
}

static void dma_cycle(Nes *n)
{
    NesCpu *c = &n->s.cpu;
    if (c->abort_dmc) {
        c->dmc_dma = false;
        c->abort_dmc = false;
        c->need_dummy = false;
        c->need_halt = false;
    } else if (c->need_halt) {
        c->need_halt = false;
    } else if (c->need_dummy) {
        c->need_dummy = false;
    }
    start_cycle(n, true);
}

static uint8_t dma_read(Nes *n, uint16_t addr, uint16_t *prev, bool internal)
{
    uint8_t v;
    if (!internal) {
        v = (addr >= 0x4000 && addr <= 0x401F) ? n->s.open_bus : bus_read(n, addr);
        *prev = addr;
        return v;
    }
    uint16_t ia = (uint16_t)(0x4000 | (addr & 0x1F));
    switch (ia) {
    case 0x4015:
        v = bus_read(n, ia);
        if (ia != addr) bus_read(n, addr);
        break;
    case 0x4016:
    case 0x4017:
        v = *prev == ia ? n->s.open_bus : bus_read(n, ia);
        if (ia != addr) {
            uint8_t ext = bus_read(n, addr);
            v = (uint8_t)((ext & 0xE0) | ((v & ~0xE0) & (ext & ~0xE0)));
        }
        break;
    default:
        v = bus_read(n, addr);
        break;
    }
    *prev = ia;
    return v;
}

/* the CPU halted for OAM and DMC DMA before the read cycle at addr (2A03 get/put cycle alignment) */
static void dma_run(Nes *n, uint16_t addr)
{
    NesCpu *c = &n->s.cpu;
    uint16_t prev = addr;
    bool internal = (addr & 0xFFE0) == 0x4000;
    bool pad_port = addr == 0x4016 || addr == 0x4017;
    bool skip_first = internal && c->dmc_dma && pad_port && (n->s.apu.dmc.addr & 0x1F) == (addr & 0x1F);
    c->need_halt = false;
    start_cycle(n, true);
    if (!(c->abort_dmc && pad_port) && !skip_first) bus_read(n, addr);
    end_cycle(n, true);
    if (c->abort_dmc) {
        c->dmc_dma = false;
        c->abort_dmc = false;
        if (!c->oam_dma) {
            c->need_dummy = false;
            return;
        }
    }
    uint16_t count = 0;
    uint8_t spr = 0, v = 0;
    while (c->dmc_dma || c->oam_dma) {
        if ((c->cycles & 1) == 0) {
            if (c->dmc_dma && !c->need_halt && !c->need_dummy) {
                dma_cycle(n);
                v = dma_read(n, n->s.apu.dmc.addr, &prev, internal);
                end_cycle(n, true);
                c->dmc_dma = false;
                c->abort_dmc = false;
                dmc_set_buffer(n, v);
            } else if (c->oam_dma) {
                dma_cycle(n);
                v = dma_read(n, (uint16_t)(c->oam_page * 0x100 + spr), &prev, internal);
                end_cycle(n, true);
                spr++;
                count++;
            } else {
                dma_cycle(n);
                if (!pad_port) bus_read(n, addr);
                end_cycle(n, true);
            }
        } else if (c->oam_dma && (count & 1)) {
            dma_cycle(n);
            bus_write(n, 0x2004, v);
            end_cycle(n, true);
            if (++count == 0x200) c->oam_dma = false;
        } else {
            dma_cycle(n);
            if (!pad_port) bus_read(n, addr);
            end_cycle(n, true);
        }
    }
}

uint8_t nes_read(Nes *n, uint16_t addr)
{
    if (n->s.cpu.need_halt) dma_run(n, addr);
    start_cycle(n, true);
    uint8_t v = bus_read(n, addr);
    end_cycle(n, true);
    return v;
}

void nes_fetch(Nes *n, uint16_t addr, uint8_t value)
{
    if (n->s.cpu.need_halt) dma_run(n, addr);
    start_cycle(n, true);
    n->s.open_bus = value;
    end_cycle(n, true);
}

void nes_write(Nes *n, uint16_t addr, uint8_t value)
{
    start_cycle(n, false);
    bus_write(n, addr, value);
    end_cycle(n, false);
}

void nes_interrupt(Nes *n)
{
    NesCpu *c = &n->s.cpu;
    nes_read(n, c->pc);
    nes_read(n, c->pc);
    nes_write(n, (uint16_t)(0x100 | c->sp--), (uint8_t)(c->pc >> 8));
    nes_write(n, (uint16_t)(0x100 | c->sp--), (uint8_t)c->pc);
    uint16_t vector = 0xFFFE;
    if (c->need_nmi) {
        c->need_nmi = false;
        vector = 0xFFFA;
        n->nmi_cycle = c->cycles;
    }
    nes_write(n, (uint16_t)(0x100 | c->sp--), (uint8_t)(c->p | NES_U));
    c->p |= NES_I;
    uint8_t lo = nes_read(n, vector);
    c->pc = (uint16_t)(lo | (nes_read(n, (uint16_t)(vector + 1)) << 8));
}

/* the end-of-frame point: what tools/oracle records (Mesen's endFrame) and what frame() returns */
static void frame_end(Nes *n)
{
    NesApu *a = &n->s.apu;
    memcpy(n->picture, n->fb, sizeof n->picture);
    memcpy(n->ram_end, n->s.ram, sizeof n->ram_end);
    memcpy(n->frame_writes, n->writes, n->write_count * sizeof n->writes[0]);
    n->frame_write_count = n->write_count;
    n->write_count = 0;
    const NesEnvelope *env[2] = { &a->sq[0].env, &a->sq[1].env };
    for (int i = 0; i < 2; i++) {
        n->channel_end[i][0] = env[i]->len.counter;
        n->channel_end[i][1] = env[i]->constant ? env[i]->volume : env[i]->counter;
        n->channel_end[i][2] = 0;
    }
    n->channel_end[2][0] = a->tri.len.counter;
    n->channel_end[2][1] = 0;
    n->channel_end[2][2] = a->tri.linear;
    n->channel_end[3][0] = a->noise.env.len.counter;
    n->channel_end[3][1] = a->noise.env.constant ? a->noise.env.volume : a->noise.env.counter;
    n->channel_end[3][2] = 0;
    n->channel_end[4][0] = a->dmc.remaining;
    n->channel_end[4][1] = a->dmc.out;
    n->channel_end[4][2] = 0;
    n->s.frame_done = true;
}

void nes_attach(Nes *n, const uint8_t *prg, uint32_t prg_banks, uint32_t sample_rate)
{
    n->prg = prg;
    n->prg_banks = prg_banks;
    n->audio_step = NES_CPU_HZ / (sample_rate ? sample_rate : 48000);
}

void nes_power(Nes *n, const uint8_t *prg, uint32_t prg_banks, bool vertical_mirroring, uint32_t sample_rate)
{
    memset(n, 0, sizeof *n);
    nes_attach(n, prg, prg_banks, sample_rate);
    n->s.vertical_mirroring = vertical_mirroring;
    ppu_power(&n->s.ppu);
    apu_power(&n->s.apu);
    NesCpu *c = &n->s.cpu;
    c->sp = 0xFD;
    c->p = NES_I;
    c->cycles = UINT64_MAX;
    c->pc = (uint16_t)(nes_prg(n, 0xFFFC) | (nes_prg(n, 0xFFFD) << 8));
    c->master = 12;
    for (int i = 0; i < 8; i++) {
        start_cycle(n, true);
        end_cycle(n, true);
    }
}

size_t nes_audio_take(Nes *n, int16_t *out, size_t max)
{
    size_t k = n->audio_len < max ? n->audio_len : max;
    memcpy(out, n->audio, k * sizeof *out);
    memmove(n->audio, n->audio + k, (n->audio_len - k) * sizeof *out);
    n->audio_len -= k;
    return k;
}

void nes_picture_rgb(const Nes *n, const uint32_t pal[64], uint8_t *rgb24, uint8_t *rgba)
{
    for (int i = 0; i < NES_W * NES_H; i++) {
        uint32_t c = pal[n->picture[i] & 0x3F];
        uint8_t r = (uint8_t)(c >> 16), g = (uint8_t)(c >> 8), b = (uint8_t)c;
        if (rgb24) {
            rgb24[i * 3] = r;
            rgb24[i * 3 + 1] = g;
            rgb24[i * 3 + 2] = b;
        }
        if (rgba) {
            rgba[i * 4] = r;
            rgba[i * 4 + 1] = g;
            rgba[i * 4 + 2] = b;
            rgba[i * 4 + 3] = 255;
        }
    }
}
