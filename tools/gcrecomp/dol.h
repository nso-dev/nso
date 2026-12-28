/* GameCube DOL executable parser (big-endian header, 0x100 bytes). */
#ifndef GCRECOMP_DOL_H
#define GCRECOMP_DOL_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DOL_HEADER_SIZE 0x100u
#define DOL_TEXT_SECTIONS 7
#define DOL_DATA_SECTIONS 11
#define DOL_SECTIONS (DOL_TEXT_SECTIONS + DOL_DATA_SECTIONS)

typedef struct {
    uint32_t offset;  /* offset in the DOL file */
    uint32_t addr;    /* virtual load address */
    uint32_t size;
    int text;         /* 1 = executable text section */
} DolSection;

typedef struct {
    const uint8_t *data;
    size_t size;
    DolSection sections[DOL_SECTIONS]; /* only sections with size > 0 */
    int section_count;
    uint32_t bss_addr;
    uint32_t bss_size;
    uint32_t entry;
} Dol;

static inline uint32_t gc_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Parses a DOL image held in memory. Returns 0 on success, -1 with a reason in err. */
static inline int dol_parse(const uint8_t *data, size_t size, Dol *dol, char *err, size_t errsz)
{
    memset(dol, 0, sizeof *dol);
    dol->data = data;
    dol->size = size;
    if (size < DOL_HEADER_SIZE) {
        snprintf(err, errsz, "file too small for a DOL header (%zu bytes)", size);
        return -1;
    }
    for (int i = 0; i < DOL_SECTIONS; i++) {
        uint32_t off = gc_be32(data + 0x00 + 4 * i);
        uint32_t addr = gc_be32(data + 0x48 + 4 * i);
        uint32_t len = gc_be32(data + 0x90 + 4 * i);
        if (len == 0) continue;
        if (off < DOL_HEADER_SIZE || off > size || len > size - off) {
            snprintf(err, errsz, "section %d out of file bounds (offset 0x%X, size 0x%X)", i, off, len);
            return -1;
        }
        if (len > UINT32_MAX - addr) {
            snprintf(err, errsz, "section %d address range wraps (0x%08X + 0x%X)", i, addr, len);
            return -1;
        }
        dol->sections[dol->section_count++] = (DolSection){off, addr, len, i < DOL_TEXT_SECTIONS};
    }
    dol->bss_addr = gc_be32(data + 0xD8);
    dol->bss_size = gc_be32(data + 0xDC);
    dol->entry = gc_be32(data + 0xE0);
    if (dol->section_count == 0) {
        snprintf(err, errsz, "DOL has no sections");
        return -1;
    }
    return 0;
}

/* Maps a virtual address range to file bytes, or NULL if not inside one section. */
static inline const uint8_t *dol_ptr(const Dol *dol, uint32_t addr, uint32_t len)
{
    for (int i = 0; i < dol->section_count; i++) {
        const DolSection *s = &dol->sections[i];
        if (addr >= s->addr && addr - s->addr <= s->size && len <= s->size - (addr - s->addr))
            return dol->data + s->offset + (addr - s->addr);
    }
    return NULL;
}

static inline int dol_read32(const Dol *dol, uint32_t addr, uint32_t *out)
{
    const uint8_t *p = dol_ptr(dol, addr, 4);
    if (!p) return -1;
    *out = gc_be32(p);
    return 0;
}

static inline int dol_is_text(const Dol *dol, uint32_t addr)
{
    for (int i = 0; i < dol->section_count; i++) {
        const DolSection *s = &dol->sections[i];
        if (s->text && addr >= s->addr && addr - s->addr < s->size) return 1;
    }
    return 0;
}

#endif
