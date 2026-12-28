/* n64scan.c - NSO N64 pure-C23 mechanical ROM analyzer & N64Recomp driver.
 *
 * Generic, ROM-driven static discovery (zero per-game hardcoding):
 *  - Normalizes .z64 / .v64 / .n64 to big-endian .z64
 *  - Detects CIC (6101/6102/6103/6105/6106) via IPL3 CRC32 & adjusts entry VRAM
 *  - Discovers boot segment + uncompressed secondary code segments via external
 *    JAL cluster alignment against ROM MIPS code blocks
 *  - Discovers all functions (entry, boot, JAL targets, LUI+ADDIU/ORI function
 *    pointers, MIPS stack-frame prologues) with branch-closure boundary healing
 *  - Fingerprints libultra OS functions by MIPS opcode/MMIO/struct signatures so
 *    N64Recomp binds them to systems/n64/runtime/n64core_os.h
 *  - Generates symbols.toml, config.toml, and recomp_table.c (sorted VRAM->fn
 *    dispatch table) and invokes tools/n64recomp/build/N64Recomp.
 *
 * Usage:
 *   n64scan --scan <rom>
 *   n64scan --recomp <rom> <out_dir>
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define BOOT_ROM_OFF 0x00001000u
#define BOOT_MAX_LEN 0x00100000u
#define MAX_SEGS     8u
#define MAX_FUNCS    32768u

typedef struct {
    char     name[32];
    uint32_t rom_off;
    uint32_t vram;
    uint32_t size;      /* .text size in bytes */
    uint32_t full_size; /* full segment size in bytes */
} CodeSeg;

typedef struct {
    uint32_t vram;
    uint32_t size;
    uint32_t seg_idx;
    bool     has_priv;   /* COP0 or CACHE or ERET/TLB */
    char     sym[48];    /* "" -> func_XXXXXXXX, or libultra name */
} FuncInfo;

typedef struct {
    uint32_t    crc;
    const char *cic_name;
    int32_t     entry_adj;
} CicInfo;

static const CicInfo CIC_TABLE[] = {
    { 0x6170A4A1u, "6101",  0 },
    { 0x90BB6CB5u, "6102",  0 },
    { 0x0B050EE0u, "6103", -0x100000 },
    { 0x98BC2C86u, "6105",  0 },
    { 0xACC8580Au, "6106", -0x200000 },
};

static uint32_t crc32_buf(const uint8_t *buf, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static uint8_t *load_rom_z64(const char *path, size_t *out_len, const char **out_fmt)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "n64scan: cannot open %s: %s\n", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0x1004) { fclose(f); return NULL; }
    rewind(f);

    uint8_t *buf = malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return NULL;
    }
    fclose(f);

    uint32_t magic = rd_be32(buf);
    if (magic == 0x80371240u) {
        *out_fmt = "z64";
    } else if (magic == 0x37804012u) {
        *out_fmt = "v64";
        for (size_t i = 0; i + 1u < (size_t)sz; i += 2u) {
            uint8_t t = buf[i]; buf[i] = buf[i + 1u]; buf[i + 1u] = t;
        }
    } else if (magic == 0x40123780u) {
        *out_fmt = "n64";
        for (size_t i = 0; i + 3u < (size_t)sz; i += 4u) {
            uint8_t a = buf[i], b = buf[i + 1u], c = buf[i + 2u], d = buf[i + 3u];
            buf[i] = d; buf[i + 1u] = c; buf[i + 2u] = b; buf[i + 3u] = a;
        }
    } else {
        fprintf(stderr, "n64scan: unrecognized N64 magic 0x%08x in %s\n", magic, path);
        free(buf);
        return NULL;
    }

    *out_len = (size_t)sz;
    return buf;
}

static const CicInfo *detect_cic(const uint8_t *rom)
{
    uint32_t crc = crc32_buf(rom + 0x40, 0x1000 - 0x40);
    for (size_t i = 0; i < sizeof CIC_TABLE / sizeof CIC_TABLE[0]; ++i) {
        if (CIC_TABLE[i].crc == crc) return &CIC_TABLE[i];
    }
    return NULL;
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t va = *(const uint32_t *)a;
    uint32_t vb = *(const uint32_t *)b;
    return (va > vb) - (va < vb);
}

static int cmp_func_vram(const void *a, const void *b)
{
    const FuncInfo *fa = (const FuncInfo *)a;
    const FuncInfo *fb = (const FuncInfo *)b;
    return (fa->vram > fb->vram) - (fa->vram < fb->vram);
}

static bool is_prologue(uint32_t w)
{
    return (w & 0xFFFF8000u) == 0x27BD8000u; /* addiu $sp, $sp, -N */
}

/* Parse makerom entry stub to find BSS start and boot() target */
static void parse_entry_stub(const uint8_t *rom, uint32_t entry,
                             uint32_t *out_bss, uint32_t *out_boot)
{
    *out_bss = 0u;
    *out_boot = 0u;
    uint32_t w0 = rd_be32(rom + BOOT_ROM_OFF + 0);
    uint32_t w2 = rd_be32(rom + BOOT_ROM_OFF + 8);
    if (((w0 >> 26) & 0x3Fu) == 15u && ((w2 >> 26) & 0x3Fu) == 9u &&
        ((w0 >> 16) & 0x1Fu) == ((w2 >> 21) & 0x1Fu)) {
        uint32_t bss = ((w0 & 0xFFFFu) << 16) + (uint32_t)(int32_t)(int16_t)(w2 & 0xFFFFu);
        if (bss > entry && bss <= entry + BOOT_MAX_LEN) *out_bss = bss;
    }
    for (size_t i = 0; i < 32u; ++i) {
        uint32_t w = rd_be32(rom + BOOT_ROM_OFF + i * 4u);
        if ((w >> 26) == 0u && (w & 0x3Fu) == 8u && ((w >> 21) & 0x1Fu) != 31u) {
            uint32_t reg = (w >> 21) & 0x1Fu;
            uint32_t hi = 0u;
            int32_t lo = 0;
            for (size_t j = i; j-- > 0; ) {
                uint32_t wj = rd_be32(rom + BOOT_ROM_OFF + j * 4u);
                uint32_t opj = (wj >> 26) & 0x3Fu;
                uint32_t rtj = (wj >> 16) & 0x1Fu;
                if (rtj == reg) {
                    if (opj == 15u) { hi = (wj & 0xFFFFu) << 16; break; }
                    else if (opj == 9u) lo = (int16_t)(wj & 0xFFFFu);
                    else if (opj == 13u) lo = (int32_t)(wj & 0xFFFFu);
                }
            }
            *out_boot = hi + (uint32_t)lo;
            break;
        }
    }
}

/* Find the end of .text within a ROM code slice by locating the last JR $ra
 * before a sustained non-code gap (or MIO0 header). */
static uint32_t find_text_end(const uint8_t *rom, uint32_t rom_off, uint32_t max_len)
{
    uint32_t last_jr = 0u;
    for (uint32_t off = 0u; off + 4u <= max_len; off += 4u) {
        if (off >= 0x1000u && memcmp(rom + rom_off + off, "MIO0", 4) == 0)
            break;
        uint32_t w = rd_be32(rom + rom_off + off);
        if (w == 0x03E00008u) {
            if (last_jr > 0u && off - last_jr > 0x20000u) break;
            last_jr = off + 8u;
        }
    }
    if (last_jr == 0u) return max_len;
    if (last_jr > max_len) last_jr = max_len;
    return (last_jr + 3u) & ~3u;
}

/* Generic discovery of uncompressed secondary code segments in ROM by matching
 * external JAL target clusters from seg 0 against ROM MIPS function boundaries. */
static size_t discover_segments(const uint8_t *rom, size_t rom_len, uint32_t entry,
                                CodeSeg *segs, size_t max_segs)
{
    size_t nsegs = 0u;
    uint32_t bss_start = 0u, boot_pc = 0u;
    parse_entry_stub(rom, entry, &bss_start, &boot_pc);

    uint32_t seg0_full = (uint32_t)((rom_len - BOOT_ROM_OFF < BOOT_MAX_LEN)
                                    ? (rom_len - BOOT_ROM_OFF) : BOOT_MAX_LEN);
    if (bss_start > entry && bss_start - entry < seg0_full)
        seg0_full = bss_start - entry;

    uint32_t seg0_text = find_text_end(rom, BOOT_ROM_OFF, seg0_full);
    segs[nsegs++] = (CodeSeg){
        .name = ".main",
        .rom_off = BOOT_ROM_OFF,
        .vram = entry,
        .size = seg0_text,
        .full_size = seg0_full,
    };

    /* Collect unique external JAL targets from seg0 .text in KSEG0 RDRAM */
    uint32_t *ext = malloc(4096u * sizeof(uint32_t));
    size_t next = 0u;
    if (!ext) return nsegs;
    for (uint32_t off = 0u; off + 4u <= seg0_text; off += 4u) {
        uint32_t w = rd_be32(rom + BOOT_ROM_OFF + off);
        if (((w >> 26) & 0x3Fu) == 3u) {
            uint32_t pc = entry + off;
            uint32_t t = (pc & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2);
            if (t >= 0x80000000u && t < 0x80800000u &&
                !(t >= entry && t < entry + seg0_full)) {
                if (next < 4096u) ext[next++] = t;
            }
        }
    }
    if (next < 3u) { free(ext); return nsegs; }
    qsort(ext, next, sizeof(uint32_t), cmp_u32);
    /* Deduplicate */
    size_t uniq = 0u;
    for (size_t i = 0u; i < next; ++i) {
        if (i == 0u || ext[i] != ext[i - 1u]) ext[uniq++] = ext[i];
    }

    /* Group into clusters separated by > 0x40000 bytes */
    size_t ci = 0u;
    while (ci < uniq && nsegs < max_segs) {
        size_t cj = ci + 1u;
        while (cj < uniq && ext[cj] - ext[cj - 1u] <= 0x40000u) cj++;
        size_t clen = cj - ci;
        if (clen >= 3u) {
            uint32_t base_vram = ext[ci] & ~0xFFFu;
            /* If cluster starts right at an exact 0x100 boundary like 0x80378800, keep min */
            uint32_t min_t = ext[ci];
            uint32_t max_t = ext[cj - 1u];
            uint32_t span = max_t - min_t;
            size_t sample_n = clen < 16u ? clen : 16u;

            uint32_t best_off = 0u;
            size_t best_score = 0u;
            uint32_t scan_start = BOOT_ROM_OFF + seg0_full;
            if (scan_start > 0x10000u) scan_start -= 0x10000u;
            scan_start &= ~0xFu;

            for (uint32_t off = scan_start; off + span + 16u < (uint32_t)rom_len; off += 0x10u) {
                size_t hits = 0u;
                for (size_t k = 0u; k < sample_n; ++k) {
                    uint32_t r = ext[ci + k] - min_t;
                    uint32_t w0 = rd_be32(rom + off + r);
                    uint32_t wm8 = (off + r >= 8u) ? rd_be32(rom + off + r - 8u) : 0u;
                    if (is_prologue(w0) || wm8 == 0x03E00008u) hits++;
                }
                if (hits < (sample_n * 3u + 3u) / 4u) continue;
                /* Confirm exact alignment by checking internal JAL targets around off */
                size_t score = hits * 4u;
                uint32_t w0 = off > 0x2000u ? off - 0x2000u : off;
                uint32_t w1 = off + span + 0x2000u;
                if (w1 > (uint32_t)rom_len) w1 = (uint32_t)rom_len;
                for (uint32_t p = w0; p + 4u <= w1; p += 4u) {
                    uint32_t pw = rd_be32(rom + p);
                    if (((pw >> 26) & 0x3Fu) == 3u) {
                        uint32_t pt = 0x80000000u | ((pw & 0x03FFFFFFu) << 2);
                        int64_t tr = (int64_t)off + ((int64_t)pt - (int64_t)min_t);
                        if (tr >= 8 && tr + 4 <= (int64_t)rom_len) {
                            uint32_t tw = rd_be32(rom + (uint32_t)tr);
                            uint32_t tm8 = rd_be32(rom + (uint32_t)tr - 8u);
                            if (is_prologue(tw) || tm8 == 0x03E00008u) score += 2u;
                        }
                    }
                }
                if (score > best_score) {
                    best_score = score;
                    best_off = off;
                }
            }

            if (best_score >= sample_n * 4u + 16u) {
                /* Walk backwards from best_off to find the true segment start
                 * (while contiguous MIPS code with internal JALs continues) */
                uint32_t seg_rom = best_off;
                uint32_t seg_vram = min_t;
                /* Check if earlier words contain JALs into [min_t - 0x40000, max_t + 0x10000] */
                uint32_t min_internal = min_t;
                uint32_t probe_back = seg_rom > 0x40000u ? 0x40000u : seg_rom - BOOT_ROM_OFF;
                for (uint32_t back = 0x10u; back <= probe_back; back += 0x10u) {
                    /* Stop if we cross MIO0 or seg0 */
                    if (seg_rom - back < BOOT_ROM_OFF + seg0_text) break;
                    if (memcmp(rom + seg_rom - back, "MIO0", 4) == 0) break;
                    /* Check for JR $ra or JAL into cluster in this 0x1000 window */
                    uint32_t w = rd_be32(rom + seg_rom - back);
                    if (((w >> 26) & 0x3Fu) == 3u) {
                        uint32_t t = 0x80000000u | ((w & 0x03FFFFFFu) << 2);
                        if (t < min_internal && t >= min_t - 0x40000u && t >= 0x80000000u)
                            min_internal = t & ~0xFFFu;
                    }
                }
                if (min_internal < seg_vram && (seg_vram - min_internal) <= seg_rom - BOOT_ROM_OFF) {
                    uint32_t delta = seg_vram - min_internal;
                    seg_rom -= delta;
                    seg_vram = min_internal;
                }
                (void)base_vram;

                uint32_t max_avail = (uint32_t)rom_len - seg_rom;
                if (max_avail > 0x100000u) max_avail = 0x100000u;
                uint32_t text_sz = find_text_end(rom, seg_rom, max_avail);
                if (text_sz < (max_t - seg_vram) + 0x100u)
                    text_sz = (max_t - seg_vram) + 0x100u;

                CodeSeg s = {0};
                snprintf(s.name, sizeof s.name, ".seg%zu", nsegs);
                s.rom_off = seg_rom;
                s.vram = seg_vram;
                s.size = text_sz;
                s.full_size = text_sz;
                segs[nsegs++] = s;
            }
        }
        ci = cj;
    }

    free(ext);
    return nsegs;
}

static int find_seg_for_vram(const CodeSeg *segs, size_t nsegs, uint32_t vram)
{
    for (size_t i = 0u; i < nsegs; ++i) {
        if (vram >= segs[i].vram && vram < segs[i].vram + segs[i].size)
            return (int)i;
    }
    return -1;
}

/* Discover all functions across all discovered segments, with branch-closure
 * boundary healing so no function branches outside its own bounds. */
static size_t discover_all_funcs(const uint8_t *rom, size_t rom_len, const CodeSeg *segs, size_t nsegs,
                                 uint32_t entry, FuncInfo *out, size_t max_out)
{
    uint32_t *starts = malloc(MAX_FUNCS * sizeof(uint32_t));
    size_t nstarts = 0u;
    if (!starts) return 0u;

    uint32_t bss_start = 0u, boot_pc = 0u;
    parse_entry_stub(rom, entry, &bss_start, &boot_pc);
    starts[nstarts++] = entry;
    if (boot_pc >= segs[0].vram && boot_pc < segs[0].vram + segs[0].size)
        starts[nstarts++] = boot_pc;

    /* Pass 1: collect all JAL targets, LUI+ADDIU/ORI code pointers, and prologues */
    for (size_t si = 0u; si < nsegs; ++si) {
        const CodeSeg *s = &segs[si];
        uint32_t lui_val[32] = {0};
        bool     lui_ok[32]  = {false};

        for (uint32_t off = 0u; off + 4u <= s->size; off += 4u) {
            uint32_t w = rd_be32(rom + s->rom_off + off);
            uint32_t op = (w >> 26) & 0x3Fu;
            uint32_t pc = s->vram + off;

            if (op == 3u) { /* JAL */
                uint32_t t = (pc & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2);
                if (find_seg_for_vram(segs, nsegs, t) >= 0 && nstarts < MAX_FUNCS)
                    starts[nstarts++] = t;
            } else if (op == 15u) { /* LUI */
                uint32_t rt = (w >> 16) & 0x1Fu;
                lui_val[rt] = (w & 0xFFFFu) << 16;
                lui_ok[rt] = true;
            } else if ((op == 9u || op == 13u) && lui_ok[(w >> 21) & 0x1Fu]) { /* ADDIU / ORI */
                uint32_t rs = (w >> 21) & 0x1Fu;
                uint32_t rt = (w >> 16) & 0x1Fu;
                uint32_t addr = (op == 9u)
                    ? (lui_val[rs] + (uint32_t)(int32_t)(int16_t)(w & 0xFFFFu))
                    : (lui_val[rs] | (w & 0xFFFFu));
                if ((addr & 3u) == 0u) {
                    int tsi = find_seg_for_vram(segs, nsegs, addr);
                    if (tsi >= 0) {
                        uint32_t toff = addr - segs[tsi].vram;
                        uint32_t tw = rd_be32(rom + segs[tsi].rom_off + toff);
                        bool looks_fn = is_prologue(tw) ||
                            (toff >= 8u && rd_be32(rom + segs[tsi].rom_off + toff - 8u) == 0x03E00008u) ||
                            (toff >= 4u && rd_be32(rom + segs[tsi].rom_off + toff - 4u) == 0u);
                        if (looks_fn && nstarts < MAX_FUNCS)
                            starts[nstarts++] = addr;
                    }
                }
                if (rt != rs) lui_ok[rt] = false;
            } else if (op == 0u) {
                uint32_t rd = (w >> 11) & 0x1Fu;
                lui_ok[rd] = false;
            }

            /* Standard MIPS stack-frame prologue right after JR $ra+delay or NOP */
            if (is_prologue(w) && off >= 4u) {
                uint32_t wm4 = rd_be32(rom + s->rom_off + off - 4u);
                uint32_t wm8 = (off >= 8u) ? rd_be32(rom + s->rom_off + off - 8u) : 0u;
                if ((wm4 == 0u || wm8 == 0x03E00008u) && nstarts < MAX_FUNCS)
                    starts[nstarts++] = pc;
            }
        }
    }

    /* Pass 1b: scan ROM data for aligned function pointers into any code segment */
    for (size_t roff = 0x1000u; roff + 4u <= rom_len; roff += 4u) {
        uint32_t w = rd_be32(rom + roff);
        if ((w & 3u) != 0u || w < 0x80000400u || w >= 0x80800000u) continue;
        int tsi = find_seg_for_vram(segs, nsegs, w);
        if (tsi < 0) continue;
        uint32_t toff = w - segs[tsi].vram;
        uint32_t tw = rd_be32(rom + segs[tsi].rom_off + toff);
        if (tw == 0u) continue;
        bool at_boundary = (toff == 0u) || is_prologue(tw) ||
            (toff >= 8u && rd_be32(rom + segs[tsi].rom_off + toff - 8u) == 0x03E00008u) ||
            (toff >= 4u && rd_be32(rom + segs[tsi].rom_off + toff - 4u) == 0u);
        if (at_boundary && nstarts < MAX_FUNCS)
            starts[nstarts++] = w;
    }

    qsort(starts, nstarts, sizeof(uint32_t), cmp_u32);
    /* Deduplicate */
    size_t uniq = 0u;
    for (size_t i = 0u; i < nstarts; ++i) {
        if (i == 0u || starts[i] != starts[i - 1u]) starts[uniq++] = starts[i];
    }

    /* Build per-segment function list with branch-closure boundary healing */
    size_t nout = 0u;
    for (size_t si = 0u; si < nsegs; ++si) {
        const CodeSeg *s = &segs[si];
        uint32_t seg_end = s->vram + s->size;

        /* Gather starts belonging to this segment */
        size_t s0 = 0u;
        while (s0 < uniq && starts[s0] < s->vram) s0++;
        size_t s1 = s0;
        while (s1 < uniq && starts[s1] < seg_end) s1++;
        if (s0 == s1) continue;

        /* Mark spurious mid-function starts where an earlier function branches across them */
        bool *drop = calloc(s1 - s0, sizeof(bool));
        if (!drop) continue;

        for (size_t i = s0; i < s1; ++i) {
            if (drop[i - s0]) continue;
            uint32_t fstart = starts[i];
            /* Find current end */
            size_t nxt_i = i + 1u;
            while (nxt_i < s1 && drop[nxt_i - s0]) nxt_i++;
            uint32_t fend = (nxt_i < s1) ? starts[nxt_i] : seg_end;

            for (uint32_t pc = fstart; pc < fend; pc += 4u) {
                uint32_t w = rd_be32(rom + s->rom_off + (pc - s->vram));
                uint32_t op = (w >> 26) & 0x3Fu;
                if (op == 16u) break; /* Don't merge across COP0/assembly exception handlers */
                if (op == 1u || (op >= 4u && op <= 7u) || (op >= 20u && op <= 23u) ||
                    (op == 17u && ((w >> 21) & 0x1Fu) == 8u)) { /* branch or BC1F/BC1T */
                    int16_t imm = (int16_t)(w & 0xFFFFu);
                    uint32_t bt = pc + 4u + (uint32_t)((int32_t)imm * 4);
                    if (bt >= fend && bt < seg_end && bt - fstart < 0x1000u) {
                        /* Absorb all intermediate starts up to bt */
                        while (nxt_i < s1 && starts[nxt_i] <= bt) {
                            drop[nxt_i - s0] = true;
                            nxt_i++;
                        }
                        while (nxt_i < s1 && drop[nxt_i - s0]) nxt_i++;
                        fend = (nxt_i < s1) ? starts[nxt_i] : seg_end;
                    } else if (bt < fstart && bt >= s->vram && fstart - bt < 0x1000u) {
                        drop[i - s0] = true;
                        break;
                    }
                }
            }
        }

        for (size_t i = s0; i < s1 && nout < max_out; ++i) {
            if (drop[i - s0]) continue;
            size_t nxt_i = i + 1u;
            while (nxt_i < s1 && drop[nxt_i - s0]) nxt_i++;
            uint32_t fstart = starts[i];
            uint32_t fend = (nxt_i < s1) ? starts[nxt_i] : seg_end;

            /* Trim trailing 0x00000000 padding (keep delay slot after last non-zero) */
            while (fend > fstart + 8u &&
                   rd_be32(rom + s->rom_off + (fend - 4u - s->vram)) == 0u &&
                   rd_be32(rom + s->rom_off + (fend - 8u - s->vram)) == 0u) {
                fend -= 4u;
            }

            /* Check if function contains COP0 or CACHE instructions */
            bool has_priv = false;
            for (uint32_t pc = fstart; pc < fend; pc += 4u) {
                uint32_t w = rd_be32(rom + s->rom_off + (pc - s->vram));
                uint32_t op = (w >> 26) & 0x3Fu;
                uint32_t fmt = (w >> 21) & 0x1Fu;
                uint32_t fn6 = w & 0x3Fu;
                if (op == 16u || op == 47u ||
                    (op == 17u && (fmt == 16u || fmt == 17u) && (fn6 == 8u || fn6 == 9u))) {
                    has_priv = true; break;
                }
            }

            FuncInfo fi = {
                .vram = fstart,
                .size = fend - fstart,
                .seg_idx = (uint32_t)si,
                .has_priv = has_priv,
            };
            if (fstart == entry) snprintf(fi.sym, sizeof fi.sym, "entrypoint");
            out[nout++] = fi;
        }
        free(drop);
    }

    free(starts);
    qsort(out, nout, sizeof(FuncInfo), cmp_func_vram);
    return nout;
}

static bool func_calls(const uint8_t *rom, const CodeSeg *segs, const FuncInfo *f, uint32_t target)
{
    const CodeSeg *s = &segs[f->seg_idx];
    for (uint32_t off = 0u; off + 4u <= f->size; off += 4u) {
        uint32_t pc = f->vram + off;
        uint32_t w = rd_be32(rom + s->rom_off + (pc - s->vram));
        if (((w >> 26) & 0x3Fu) == 3u) {
            uint32_t t = (pc & 0xF0000000u) | ((w & 0x03FFFFFFu) << 2);
            if (t == target) return true;
        }
    }
    return false;
}

static bool func_has_lui(const uint8_t *rom, const CodeSeg *segs, const FuncInfo *f, uint16_t hi)
{
    const CodeSeg *s = &segs[f->seg_idx];
    for (uint32_t off = 0u; off + 4u <= f->size; off += 4u) {
        uint32_t w = rd_be32(rom + s->rom_off + (f->vram - s->vram) + off);
        if (((w >> 26) & 0x3Fu) == 15u && (w & 0xFFFFu) == hi) return true;
    }
    return false;
}

static bool func_has_word(const uint8_t *rom, const CodeSeg *segs, const FuncInfo *f,
                          uint32_t mask, uint32_t val)
{
    const CodeSeg *s = &segs[f->seg_idx];
    for (uint32_t off = 0u; off + 4u <= f->size; off += 4u) {
        uint32_t w = rd_be32(rom + s->rom_off + (f->vram - s->vram) + off);
        if ((w & mask) == val) return true;
    }
    return false;
}

static void assign_sym(FuncInfo *funcs, size_t nfuncs, size_t idx, const char *name)
{
    /* Avoid duplicate symbol names */
    for (size_t i = 0u; i < nfuncs; ++i) {
        if (strcmp(funcs[i].sym, name) == 0) return;
    }
    if (funcs[idx].sym[0] == '\0')
        snprintf(funcs[idx].sym, sizeof funcs[idx].sym, "%s", name);
}

/* Generic 2-pass MIPS libultra OS function fingerprinter (constants + call graph) */
static size_t fingerprint_libultra(const uint8_t *rom, const CodeSeg *segs,
                                   FuncInfo *funcs, size_t nfuncs)
{
    uint32_t v_disable_int = 0u, v_restore_int = 0u, v_get_count = 0u;
    uint32_t v_create_mq = 0u, v_set_ev = 0u, v_start_thr = 0u;
    uint32_t v_sp_status = 0u, v_send_mesg = 0u, v_recv_mesg = 0u;

    /* Pass 1: hardware-opcode and unmistakable constant leaf primitives */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->sym[0] != 0 || f->seg_idx != 0u) continue;
        uint32_t nw = f->size / 4u;

        if (nw <= 6u && func_has_word(rom, segs, f, 0xFFFFFFFFu, 0x40024800u)) {
            assign_sym(funcs, nfuncs, i, "osGetCount");
            v_get_count = f->vram;
        } else if (nw <= 14u &&
                   func_has_word(rom, segs, f, 0xFFE0FFFFu, 0x40006000u) &&
                   func_has_word(rom, segs, f, 0xFFE0FFFFu, 0x40806000u)) {
            if (func_has_word(rom, segs, f, 0xFC00FFFFu, 0x3000FFFEu) ||
                func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFFEu)) {
                assign_sym(funcs, nfuncs, i, "__osDisableInt");
                v_disable_int = f->vram;
            } else if (func_has_word(rom, segs, f, 0xFC0007FFu, 0x00000025u)) {
                assign_sym(funcs, nfuncs, i, "__osRestoreInt");
                v_restore_int = f->vram;
            }
        } else if (func_has_word(rom, segs, f, 0xFFFFFFFFu, 0x42000002u)) {
            if (func_has_word(rom, segs, f, 0xFFE0FFFFu, 0x40802800u))
                assign_sym(funcs, nfuncs, i, "osMapTLB");
            else
                assign_sym(funcs, nfuncs, i, "osUnmapTLBAll");
        } else if (func_has_word(rom, segs, f, 0xFC1F0000u, 0xBC010000u)) {
            assign_sym(funcs, nfuncs, i, "osWritebackDCacheAll");
        } else if (func_has_word(rom, segs, f, 0xFC1F0000u, 0xBC110000u) ||
                   func_has_word(rom, segs, f, 0xFC1F0000u, 0xBC150000u)) {
            assign_sym(funcs, nfuncs, i, "osInvalDCache");
        } else if (func_has_word(rom, segs, f, 0xFC1F0000u, 0xBC100000u)) {
            assign_sym(funcs, nfuncs, i, "osInvalICache");
        } else if (func_has_word(rom, segs, f, 0xFC1F0000u, 0xBC190000u)) {
            assign_sym(funcs, nfuncs, i, "osWritebackDCache");
        } else if (func_has_lui(rom, segs, f, 0xA450u)) {
            if (nw <= 6u) assign_sym(funcs, nfuncs, i, "osAiGetLength");
            else if (nw >= 60u) assign_sym(funcs, nfuncs, i, "osAiSetFrequency");
            else if (nw >= 20u && nw <= 55u) assign_sym(funcs, nfuncs, i, "osAiSetNextBuffer");
        } else if (nw <= 8u && func_has_lui(rom, segs, f, 0xA404u) &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xAC000010u)) {
            assign_sym(funcs, nfuncs, i, "__osSpSetStatus");
            v_sp_status = f->vram;
        } else if (nw <= 16u &&
                   func_has_word(rom, segs, f, 0xFFFFFFFFu, 0xAC800008u) && /* sw $zero, 0x08($a0) */
                   func_has_word(rom, segs, f, 0xFFFFFFFFu, 0xAC80000Cu)) { /* sw $zero, 0x0c($a0) */
            assign_sym(funcs, nfuncs, i, "osCreateMesgQueue");
            v_create_mq = f->vram;
        } else if (nw <= 32u &&
                   func_has_lui(rom, segs, f, 0x8000u) &&
                   func_has_lui(rom, segs, f, 0xA000u) &&
                   func_has_lui(rom, segs, f, 0x1FFFu)) {
            assign_sym(funcs, nfuncs, i, "osVirtualToPhysical");
        } else if (nw >= 10u && nw <= 24u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000125u)) { /* SP_CLR_HALT|... = 0x125 */
            assign_sym(funcs, nfuncs, i, "osSpTaskStartGo");
        } else if (nw <= 12u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000400u)) { /* SP_SET_YIELD = 0x400 */
            assign_sym(funcs, nfuncs, i, "osSpTaskYield");
        } else if (nw >= 50u && nw <= 120u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24002B00u) && /* 0x2b00 */
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000040u)) { /* sizeof(OSTask) */
            assign_sym(funcs, nfuncs, i, "osSpTaskLoad");
        } 
    }

    /* Mark internal libultra assembly context-switch routines (branching into COP0/ERET) as priv */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->seg_idx != 0u || f->has_priv) continue;
        const CodeSeg *s = &segs[0];
        for (uint32_t off = 0u; off + 4u <= f->size; off += 4u) {
            uint32_t pc = f->vram + off;
            uint32_t w = rd_be32(rom + s->rom_off + (pc - s->vram));
            uint32_t op = (w >> 26) & 0x3Fu;
            if (op == 1u || (op >= 4u && op <= 7u) || (op >= 20u && op <= 23u)) {
                int16_t imm = (int16_t)(w & 0xFFFFu);
                uint32_t bt = pc + 4u + (uint32_t)((int32_t)imm * 4);
                if (bt < f->vram || bt >= f->vram + f->size) {
                    f->has_priv = true;
                    break;
                }
            }
        }
    }

    /* Compute libultra link region [lib_lo, lib_hi] from Pass 1 hardware anchors */
    uint32_t lib_lo = 0xFFFFFFFFu, lib_hi = 0u;
    for (size_t i = 0u; i < nfuncs; ++i) {
        if (funcs[i].sym[0] != 0 && strcmp(funcs[i].sym, "entrypoint") != 0) {
            if (funcs[i].vram < lib_lo) lib_lo = funcs[i].vram;
            if (funcs[i].vram > lib_hi) lib_hi = funcs[i].vram;
        }
    }
    if (lib_lo < lib_hi) {
        lib_lo = (lib_lo > 0x1000u) ? (lib_lo - 0x1000u) : 0u;
        lib_hi += 0x4000u;
    } else {
        lib_lo = 0u; lib_hi = 0xFFFFFFFFu;
    }

    /* Pass 2: call-graph & OS struct-offset patterns (inside [lib_lo, lib_hi]) */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->sym[0] != 0 || f->seg_idx != 0u || f->vram < lib_lo || f->vram > lib_hi) continue;
        uint32_t nw = f->size / 4u;
        bool uses_int = v_disable_int && v_restore_int &&
                        func_calls(rom, segs, f, v_disable_int) &&
                        func_calls(rom, segs, f, v_restore_int);

        if (uses_int && v_get_count && func_calls(rom, segs, f, v_get_count) && nw <= 45u) {
            assign_sym(funcs, nfuncs, i, "osGetTime");
        } else if (uses_int && nw <= 32u &&
                   func_has_word(rom, segs, f, 0xFC0007FFu, 0x000000C0u)) { /* sll *, *, 3 */
            assign_sym(funcs, nfuncs, i, "osSetEventMesg");
            v_set_ev = f->vram;
        } else if (uses_int && nw >= 45u && nw <= 115u &&
                   (func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FF03u) ||
                    func_has_word(rom, segs, f, 0xFC00FFFFu, 0x3400FF03u))) { /* sr = 0xff03 */
            assign_sym(funcs, nfuncs, i, "osCreateThread");
        } else if (v_disable_int && func_calls(rom, segs, f, v_disable_int) &&
                   nw >= 50u && nw <= 110u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000008u) &&
                   !func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFFFu)) {
            assign_sym(funcs, nfuncs, i, "osStartThread");
            v_start_thr = f->vram;
        } else if (uses_int && nw >= 14u && nw <= 35u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFDFu)) {
            assign_sym(funcs, nfuncs, i, "osViBlack");
        } else if (uses_int && nw >= 70u && nw <= 140u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FCFFu)) {
            assign_sym(funcs, nfuncs, i, "osViSetSpecialFeatures");
        } else if (uses_int && nw >= 14u && nw <= 24u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xAC000004u) &&
                   !func_has_word(rom, segs, f, 0xFC00FFFFu, 0xAC000008u)) {
            assign_sym(funcs, nfuncs, i, "osViSwapBuffer");
        } else if (uses_int && nw >= 18u && nw <= 32u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xAC000008u) &&
                   !func_has_word(rom, segs, f, 0xFC00FFFFu, 0xA4000002u) &&
                   !func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFDFu)) {
            assign_sym(funcs, nfuncs, i, "osViSetMode");
        } else if (uses_int && nw >= 20u && nw <= 35u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xA4000002u)) { /* sh retraceCount, 2(*) */
            assign_sym(funcs, nfuncs, i, "osViSetEvent");
        } else if (nw >= 90u && nw <= 180u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000190u)) { /* 400 (osInitialize) */
            assign_sym(funcs, nfuncs, i, "osInitialize");
        }
    }

    /* Pass 3: message queues, managers, SI/EEPROM using Pass 2 anchors */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->sym[0] != 0 || f->seg_idx != 0u || f->vram < lib_lo || f->vram > lib_hi) continue;
        uint32_t nw = f->size / 4u;
        bool uses_int = v_disable_int && v_restore_int &&
                        func_calls(rom, segs, f, v_disable_int) &&
                        func_calls(rom, segs, f, v_restore_int);

        if (v_create_mq && v_set_ev &&
            func_calls(rom, segs, f, v_create_mq) &&
            func_calls(rom, segs, f, v_set_ev)) {
            if (func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400000Du))
                assign_sym(funcs, nfuncs, i, "osCreateViManager");
            else
                assign_sym(funcs, nfuncs, i, "osCreatePiManager");
        } else if (uses_int && v_start_thr && func_calls(rom, segs, f, v_start_thr) &&
                   nw >= 55u && nw <= 110u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFFFu)) {
            /* Distinguish osRecvMesg (reads mq->msg[first]) vs osSendMesg (writes mq->msg[last]) */
            if (!v_recv_mesg) { assign_sym(funcs, nfuncs, i, "osRecvMesg"); v_recv_mesg = f->vram; }
            else if (!v_send_mesg) { assign_sym(funcs, nfuncs, i, "osSendMesg"); v_send_mesg = f->vram; }
        } else if (uses_int && nw >= 40u && nw <= 70u &&
                   !func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFFFu) &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xAC000004u)) {
            assign_sym(funcs, nfuncs, i, "osSetThreadPri");
        } else if (v_create_mq && func_calls(rom, segs, f, v_create_mq) &&
                   nw >= 90u && nw <= 160u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x240000FFu)) {
            assign_sym(funcs, nfuncs, i, "osContInit");
        } else if (nw >= 60u && nw <= 100u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24002EE0u)) {
            assign_sym(funcs, nfuncs, i, "osEepromLongRead");
        }
    }
    /* Pass 4: osPiStartDma, osSpTaskYielded, osContStartReadData, osContGetReadData, osEepromLongWrite, osEepromProbe */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->sym[0] != 0 || f->seg_idx != 0u || f->vram < lib_lo || f->vram > lib_hi) continue;
        uint32_t nw = f->size / 4u;
        if (v_send_mesg && func_calls(rom, segs, f, v_send_mesg) &&
            nw >= 45u && nw <= 90u &&
            func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400000Bu) &&
            func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400000Cu)) {
            assign_sym(funcs, nfuncs, i, "osPiStartDma");
        } else if (nw >= 18u && nw <= 45u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x2400FFFDu)) {
            assign_sym(funcs, nfuncs, i, "osSpTaskYielded");
        } else if (nw >= 30u && nw <= 60u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24000006u) && /* pad++ (sizeof OSContPad == 6) */
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0xA4000000u)) { /* sh buttons, 0(pad) */
            assign_sym(funcs, nfuncs, i, "osContGetReadData");
        } else if (nw >= 18u && nw <= 40u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x30008000u)) { /* andi *, *, CONT_EEPROM (0x8000) */
            assign_sym(funcs, nfuncs, i, "osEepromProbe");
        }
    }
    /* Second pass for osEepromLongWrite & osContStartReadData & osContGetReadData */
    for (size_t i = 0u; i < nfuncs; ++i) {
        FuncInfo *f = &funcs[i];
        if (f->sym[0] != 0 || f->seg_idx != 0u || f->vram < lib_lo || f->vram > lib_hi) continue;
        uint32_t nw = f->size / 4u;
        if (nw >= 60u && nw <= 100u && func_has_word(rom, segs, f, 0xFC00FFFFu, 0x24002EE0u)) {
            assign_sym(funcs, nfuncs, i, "osEepromLongWrite");
        } else if (v_recv_mesg && func_calls(rom, segs, f, v_recv_mesg) &&
                   nw >= 35u && nw <= 65u &&
                   func_has_word(rom, segs, f, 0xFC00FFFFu, 0x240000FFu)) {
            assign_sym(funcs, nfuncs, i, "osContStartReadData");
        }
    }
    (void)v_sp_status;

    size_t named = 0u;
    for (size_t i = 0u; i < nfuncs; ++i) {
        if (funcs[i].sym[0] != 0 && strcmp(funcs[i].sym, "entrypoint") != 0) named++;
    }
    return named;
}

static int run_cmd(char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Replace N64Recomp "    0 = MEM_..." (from lw $zero, ...) with "    (void)MEM_..." */
static void sanitize_recomp_dir(const char *recomp_dir)
{
    DIR *d = opendir(recomp_dir);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        size_t nlen = strlen(de->d_name);
        if (nlen < 3u || strcmp(de->d_name + nlen - 2u, ".c") != 0) continue;
        char fp[2048];
        snprintf(fp, sizeof fp, "%s/%s", recomp_dir, de->d_name);
        FILE *f = fopen(fp, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0) { fclose(f); continue; }
        char *buf = malloc((size_t)sz + 1u);
        if (!buf) { fclose(f); continue; }
        if (fread(buf, 1u, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); continue; }
        buf[sz] = '\0';
        fclose(f);
        if (!strstr(buf, "\n    0 = ")) { free(buf); continue; }
        FILE *out = fopen(fp, "wb");
        if (!out) { free(buf); continue; }
        const char *p = buf;
        while (*p) {
            const char *hit = strstr(p, "\n    0 = ");
            if (!hit) { fputs(p, out); break; }
            fwrite(p, 1u, (size_t)(hit - p), out);
            fputs("\n    (void)", out);
            p = hit + 9u;
        }
        fclose(out);
        free(buf);
    }
    closedir(d);
}

static int do_recomp(const char *rom_path, const char *out_dir)
{
    size_t rom_len = 0;
    const char *fmt = "?";
    uint8_t *rom = load_rom_z64(rom_path, &rom_len, &fmt);
    if (!rom) return 1;

    const CicInfo *cic = detect_cic(rom);
    uint32_t raw_pc = rd_be32(rom + 8);
    uint32_t entry = raw_pc + (uint32_t)(cic ? cic->entry_adj : 0);

    CodeSeg segs[MAX_SEGS];
    size_t nsegs = discover_segments(rom, rom_len, entry, segs, MAX_SEGS);

    FuncInfo *funcs = calloc(MAX_FUNCS, sizeof(FuncInfo));
    if (!funcs) { free(rom); return 1; }
    size_t nfuncs = discover_all_funcs(rom, rom_len, segs, nsegs, entry, funcs, MAX_FUNCS);
    size_t nlib = fingerprint_libultra(rom, segs, funcs, nfuncs);

    char recomp_dir[512], z64_path[512], syms_path[512], cfg_path[512];
    snprintf(recomp_dir, sizeof recomp_dir, "%s/recomp", out_dir);
    snprintf(z64_path, sizeof z64_path, "%s/rom.z64", out_dir);
    snprintf(syms_path, sizeof syms_path, "%s/symbols.toml", out_dir);
    snprintf(cfg_path, sizeof cfg_path, "%s/config.toml", out_dir);

    {
        char tmp[512];
        snprintf(tmp, sizeof tmp, "%s", out_dir);
        for (char *q = tmp + 1; *q; ++q) {
            if (*q == '/') { *q = 0; mkdir(tmp, 0755); *q = '/'; }
        }
        mkdir(tmp, 0755);
    }
    mkdir(recomp_dir, 0755);

    FILE *fz = fopen(z64_path, "wb");
    if (!fz || fwrite(rom, 1, rom_len, fz) != rom_len) {
        if (fz) fclose(fz);
        free(funcs); free(rom);
        return 1;
    }
    fclose(fz);

    FILE *fs = fopen(syms_path, "w");
    if (!fs) { free(funcs); free(rom); return 1; }
    for (size_t si = 0u; si < nsegs; ++si) {
        fprintf(fs, "[[section]]\nname = \"%s\"\nrom = 0x%x\nvram = 0x%08x\nsize = 0x%x\nfunctions = [\n",
                segs[si].name, segs[si].rom_off, segs[si].vram, segs[si].size);
        for (size_t i = 0u; i < nfuncs; ++i) {
            if (funcs[i].seg_idx != si) continue;
            if (funcs[i].sym[0] != '\0')
                fprintf(fs, "    { name = \"%s\", vram = 0x%08x, size = 0x%x },\n",
                        funcs[i].sym, funcs[i].vram, funcs[i].size);
            else
                fprintf(fs, "    { name = \"func_%08X\", vram = 0x%08x, size = 0x%x },\n",
                        funcs[i].vram, funcs[i].vram, funcs[i].size);
        }
        fprintf(fs, "]\n\n");
    }
    fclose(fs);

    size_t nstubs = 0u;
    FILE *fc = fopen(cfg_path, "w");
    if (!fc) { free(funcs); free(rom); return 1; }
    fprintf(fc, "[input]\nentrypoint = 0x%08x\nsymbols_file_path = \"symbols.toml\"\n"
                "rom_file_path = \"rom.z64\"\noutput_func_path = \"recomp\"\n"
                "functions_per_output_file = 100\n", entry);
    fprintf(fc, "[patches]\nstubs = [\n");
    for (size_t i = 0u; i < nfuncs; ++i) {
        if (funcs[i].has_priv && funcs[i].sym[0] == '\0') {
            fprintf(fc, "    \"func_%08X\",\n", funcs[i].vram);
            nstubs++;
        }
    }
    fprintf(fc, "]\n");
    fclose(fc);

    printf("n64scan: %s (%s, CIC=%s, entry=0x%08x, segs=%zu, funcs=%zu, libultra=%zu, priv_stubbed=%zu)\n",
           rom_path, fmt, cic ? cic->cic_name : "unk", entry, nsegs, nfuncs, nlib, nstubs);
    for (size_t si = 0u; si < nsegs; ++si) {
        printf("  seg[%zu] %-6s rom=0x%06x vram=0x%08x size=0x%x\n",
               si, segs[si].name, segs[si].rom_off, segs[si].vram, segs[si].size);
    }

    const char *nso_env = getenv("NSO_DIR");
    char recomp_bin[1024];
    if (nso_env && nso_env[0]) snprintf(recomp_bin, sizeof recomp_bin, "%s/tools/n64recomp/build/N64Recomp", nso_env);
    else snprintf(recomp_bin, sizeof recomp_bin, "tools/n64recomp/build/N64Recomp");
    char *argv[] = { recomp_bin, cfg_path, NULL };
    int rc = run_cmd(argv);
    if (rc == 0) {
        char fhp[1024];
        snprintf(fhp, sizeof(fhp), "%s/recomp/funcs.h", out_dir);
        FILE *fh = fopen(fhp, "a");
        if (fh) {
            fprintf(fh, "void osMapTLB_recomp(uint8_t* rdram, recomp_context* ctx);\n");
            fprintf(fh, "void osUnmapTLBAll_recomp(uint8_t* rdram, recomp_context* ctx);\n");
            fclose(fh);
        }
        char rdir[1024];
        snprintf(rdir, sizeof(rdir), "%s/recomp", out_dir);
        sanitize_recomp_dir(rdir);
    }
    if (rc == 0) {
        char tbl_path[512];
        snprintf(tbl_path, sizeof tbl_path, "%s/recomp/recomp_table.c", out_dir);
        FILE *ft = fopen(tbl_path, "w");
        if (ft) {
            fprintf(ft, "/* Generated by systems/n64/tools/n64scan. */\n");
            fprintf(ft, "#include \"recomp.h\"\n#include \"funcs.h\"\n#include \"n64core_recomp.h\"\nextern void osMapTLB_recomp(uint8_t*, recomp_context*);\nextern void osUnmapTLBAll_recomp(uint8_t*, recomp_context*);\nextern void __osSpSetStatus_recomp(uint8_t*, recomp_context*);\n\n");
            fprintf(ft, "const uint32_t n64core_gen_entry_vram = 0x%08xu;\n", entry);
            fprintf(ft, "const N64CoreSegDesc n64core_gen_segs[] = {\n");
            for (size_t si = 0u; si < nsegs; ++si) {
                fprintf(ft, "    { 0x%08xu, 0x%08xu, 0x%08xu },\n",
                        segs[si].rom_off, segs[si].vram, segs[si].full_size);
            }
            fprintf(ft, "};\nconst size_t n64core_gen_seg_count = %zuu;\n\n", nsegs);
            fprintf(ft, "const N64CoreFuncEntry n64core_gen_funcs[] = {\n");
            for (size_t i = 0u; i < nfuncs; ++i) {
                if (funcs[i].vram == entry)
                    fprintf(ft, "    { 0x%08xu, recomp_entrypoint },\n", funcs[i].vram);
                else if (funcs[i].sym[0] != 0)
                    fprintf(ft, "    { 0x%08xu, %s_recomp },\n", funcs[i].vram, funcs[i].sym);
                else if (!funcs[i].has_priv)
                    fprintf(ft, "    { 0x%08xu, func_%08X },\n", funcs[i].vram, funcs[i].vram);
            }
            fprintf(ft, "};\nconst size_t n64core_gen_func_count = sizeof n64core_gen_funcs / sizeof n64core_gen_funcs[0];\n");
            fclose(ft);
        }
    }
    free(funcs);
    free(rom);
    return rc;
}

static int do_scan(const char *rom_path)
{
    size_t rom_len = 0;
    const char *fmt = "?";
    uint8_t *rom = load_rom_z64(rom_path, &rom_len, &fmt);
    if (!rom) return 1;

    const CicInfo *cic = detect_cic(rom);
    uint32_t raw_pc = rd_be32(rom + 8);
    uint32_t entry = raw_pc + (uint32_t)(cic ? cic->entry_adj : 0);

    CodeSeg segs[MAX_SEGS];
    size_t nsegs = discover_segments(rom, rom_len, entry, segs, MAX_SEGS);
    FuncInfo *funcs = calloc(MAX_FUNCS, sizeof(FuncInfo));
    size_t nfuncs = funcs ? discover_all_funcs(rom, rom_len, segs, nsegs, entry, funcs, MAX_FUNCS) : 0u;
    size_t nlib = funcs ? fingerprint_libultra(rom, segs, funcs, nfuncs) : 0u;

    printf("fmt=%s size=%zuMB CIC=%s entry=0x%08x segs=%zu funcs=%zu libultra=%zu\n",
           fmt, rom_len / (1024u * 1024u), cic ? cic->cic_name : "unk",
           entry, nsegs, nfuncs, nlib);
    for (size_t si = 0u; si < nsegs; ++si) {
        printf("  seg[%zu] %-6s rom=0x%06x vram=0x%08x size=0x%x\n",
               si, segs[si].name, segs[si].rom_off, segs[si].vram, segs[si].size);
    }
    if (funcs) {
        printf("  Fingerprinted libultra symbols:\n");
        for (size_t i = 0u; i < nfuncs; ++i) {
            if (funcs[i].sym[0] != '\0' && strcmp(funcs[i].sym, "entrypoint") != 0)
                printf("    0x%08x %s\n", funcs[i].vram, funcs[i].sym);
        }
    }

    free(funcs);
    free(rom);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--scan") == 0)
        return do_scan(argv[2]);
    if (argc == 4 && strcmp(argv[1], "--recomp") == 0)
        return do_recomp(argv[2], argv[3]);
    fprintf(stderr, "Usage:\n  %s --scan <rom>\n  %s --recomp <rom> <out_dir>\n", argv[0], argv[0]);
    return 2;
}

