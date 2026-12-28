/* n64core_recomp.h - NSO N64 framework (n64core): pure-C23 runtime support
 * for N64Recomp-generated static recompilation units, including multi-segment
 * ROM loading and R4300i software TLB translation.
 *
 * Include after "recomp.h" (from tools/n64recomp/include/recomp.h).
 * Define N64CORE_RECOMP_IMPLEMENTATION in exactly one translation unit.
 */
#ifndef N64CORE_RECOMP_H
#define N64CORE_RECOMP_H

#include <stdalign.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define N64CORE_RDRAM_SIZE    (8u * 1024u * 1024u)
#define N64CORE_BOOT_ROM_OFF  0x00001000u
#define N64CORE_BOOT_MAX_LEN  0x00100000u
#define N64CORE_MAX_SECTIONS  64u
#define N64CORE_TLB_ENTRIES   32u

typedef struct N64CoreSegDesc {
    uint32_t rom_off;
    uint32_t vram;
    uint32_t size;
} N64CoreSegDesc;

typedef struct N64CoreFuncEntry {
    uint32_t       vram;
    recomp_func_t *fn;
} N64CoreFuncEntry;

typedef struct N64CoreTlbEntry {
    bool     valid;
    uint32_t vpn2;
    uint32_t mask;
    uint32_t pfn0;
    uint32_t pfn1;
} N64CoreTlbEntry;

typedef struct N64CoreMachine {
    alignas(16) uint8_t rdram[N64CORE_RDRAM_SIZE];
    recomp_context      ctx;
    uint32_t            f_odd_buf[64];
    const uint8_t      *rom;
    size_t              rom_size;
    size_t          rom_base_off;
    uint32_t            entry_vram;
    const N64CoreFuncEntry *funcs;
    size_t              func_count;
    int32_t             sec_addrs[N64CORE_MAX_SECTIONS];
    N64CoreTlbEntry     tlb[N64CORE_TLB_ENTRIES];
    bool                halted;
} N64CoreMachine;

static inline uint32_t n64core_vram_to_phys(uint32_t vram)
{
    return vram & 0x1FFFFFFFu;
}

static inline uint32_t n64core_vram_to_phys_tlb(const N64CoreMachine *m, uint32_t vram)
{
    if (vram >= 0x80000000u && vram < 0xC0000000u)
        return vram & 0x1FFFFFFFu;
    if (m) {
        for (unsigned i = 0u; i < N64CORE_TLB_ENTRIES; ++i) {
            const N64CoreTlbEntry *e = &m->tlb[i];
            if (!e->valid) continue;
            uint32_t page_sz = ((e->mask >> 13) + 1u) * 4096u;
            uint32_t region = page_sz * 2u;
            uint32_t base = e->vpn2 & ~(region - 1u);
            if (vram >= base && vram < base + region) {
                uint32_t off = vram - base;
                if (off < page_sz) return (e->pfn0 & ~(page_sz - 1u)) + off;
                return (e->pfn1 & ~(page_sz - 1u)) + (off - page_sz);
            }
        }
    }
    return vram & 0x1FFFFFFFu;
}

static inline void n64core_tlb_map(N64CoreMachine *m, int32_t index, uint32_t page_mask,
                                   uint32_t vaddr, uint32_t even_paddr, uint32_t odd_paddr)
{
    if (!m || index < 0 || (unsigned)index >= N64CORE_TLB_ENTRIES) return;
    m->tlb[index] = (N64CoreTlbEntry){
        .valid = true,
        .vpn2 = vaddr,
        .mask = page_mask,
        .pfn0 = even_paddr,
        .pfn1 = odd_paddr,
    };
}

static inline void n64core_tlb_unmap_all(N64CoreMachine *m)
{
    if (!m) return;
    memset(m->tlb, 0, sizeof m->tlb);
}

/* Write big-endian bytes (ROM/N64 byte order) into N64Recomp's host
 * word-swapped RDRAM layout (matching MEM_W / MEM_H(^2) / MEM_B(^3)). */
static inline void n64core_rdram_write_be(uint8_t *rdram, uint32_t vram,
                                          const uint8_t *src_be, size_t len)
{
    uint32_t phys = n64core_vram_to_phys(vram);
    for (size_t i = 0; i < len; ++i) {
        uint32_t addr = phys + (uint32_t)i;
        if (addr < N64CORE_RDRAM_SIZE)
            rdram[addr ^ 3u] = src_be[i];
    }
}

static inline void n64core_rdram_read_be(const uint8_t *rdram, uint32_t vram,
                                         uint8_t *dst_be, size_t len)
{
    uint32_t phys = n64core_vram_to_phys(vram);
    for (size_t i = 0; i < len; ++i) {
        uint32_t addr = phys + (uint32_t)i;
        dst_be[i] = (addr < N64CORE_RDRAM_SIZE) ? rdram[addr ^ 3u] : 0u;
    }
}

static inline uint32_t n64core_rdram_r32(const uint8_t *rdram, uint32_t vram)
{
    uint32_t phys = n64core_vram_to_phys(vram) & ~3u;
    if (phys + 4u > N64CORE_RDRAM_SIZE) return 0u;
    uint32_t val = 0u;
    memcpy(&val, rdram + phys, sizeof val);
    return val;
}

static inline void n64core_rdram_w32(uint8_t *rdram, uint32_t vram, uint32_t val)
{
    uint32_t phys = n64core_vram_to_phys(vram) & ~3u;
    if (phys + 4u <= N64CORE_RDRAM_SIZE)
        memcpy(rdram + phys, &val, sizeof val);
}

static inline uint16_t n64core_rdram_r16(const uint8_t *rdram, uint32_t vram)
{
    uint32_t phys = (n64core_vram_to_phys(vram) & ~1u) ^ 2u;
    if (phys + 2u > N64CORE_RDRAM_SIZE) return 0u;
    uint16_t val = 0u;
    memcpy(&val, rdram + phys, sizeof val);
    return val;
}

static inline void n64core_rdram_w16(uint8_t *rdram, uint32_t vram, uint16_t val)
{
    uint32_t phys = (n64core_vram_to_phys(vram) & ~1u) ^ 2u;
    if (phys + 2u <= N64CORE_RDRAM_SIZE)
        memcpy(rdram + phys, &val, sizeof val);
}

static inline uint8_t n64core_rdram_r8(const uint8_t *rdram, uint32_t vram)
{
    uint32_t phys = n64core_vram_to_phys(vram) ^ 3u;
    return (phys < N64CORE_RDRAM_SIZE) ? rdram[phys] : 0u;
}

static inline void n64core_rdram_w8(uint8_t *rdram, uint32_t vram, uint8_t val)
{
    uint32_t phys = n64core_vram_to_phys(vram) ^ 3u;
    if (phys < N64CORE_RDRAM_SIZE) rdram[phys] = val;
}

static inline recomp_func_t *n64core_lookup_func(const N64CoreMachine *m, uint32_t vram)
{
    if (!m || !m->funcs || m->func_count == 0u) return NULL;
    size_t lo = 0u, hi = m->func_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        uint32_t mv = m->funcs[mid].vram;
        if (mv == vram) return m->funcs[mid].fn;
        if (mv < vram) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

static inline void n64core_machine_init(N64CoreMachine *m,
                                        const uint8_t *rom, size_t rom_size,
                                        uint32_t entry_vram,
                                        const N64CoreFuncEntry *funcs, size_t func_count)
{
    memset(m, 0, sizeof *m);
    m->rom = rom;
    m->rom_size = rom_size;
    m->entry_vram = entry_vram;
    m->funcs = funcs;
    m->func_count = func_count;
    m->ctx.f_odd = m->f_odd_buf;
    m->ctx.status_reg = 0x34000000u; /* FR=1, CU1=1, CU0=1 */
    m->ctx.mips3_float_mode = 1u;
    m->ctx.r29 = (gpr)(int32_t)0x803FFFE0u; /* initial $sp */
    m->sec_addrs[0] = (int32_t)entry_vram;

    /* Standard N64 boot globals in low RDRAM (osTvType=NTSC, osRomType=cart, osMemSize=8MB) */
    n64core_rdram_w32(m->rdram, 0x80000300u, 1u);               /* osTvType = OS_TV_NTSC */
    n64core_rdram_w32(m->rdram, 0x80000304u, 0u);               /* osRomType = cart */
    n64core_rdram_w32(m->rdram, 0x80000308u, 0xB0000000u);      /* osRomBase */
    n64core_rdram_w32(m->rdram, 0x8000030Cu, 0u);               /* osResetType = cold */
    n64core_rdram_w32(m->rdram, 0x80000310u, 0u);               /* osCicId */
    n64core_rdram_w32(m->rdram, 0x80000314u, 0u);               /* osVersion */
    n64core_rdram_w32(m->rdram, 0x80000318u, N64CORE_RDRAM_SIZE); /* osMemSize = 8MB */

    if (rom && rom_size > N64CORE_BOOT_ROM_OFF) {
        size_t boot_len = rom_size - N64CORE_BOOT_ROM_OFF;
        if (boot_len > N64CORE_BOOT_MAX_LEN) boot_len = N64CORE_BOOT_MAX_LEN;
        n64core_rdram_write_be(m->rdram, entry_vram, rom + N64CORE_BOOT_ROM_OFF, boot_len);
    }
}

static inline void n64core_machine_init_baked(N64CoreMachine *m,
                                              const uint8_t *assets, size_t assets_len,
                                              size_t rom_base_off, uint32_t entry_vram,
                                              const N64CoreFuncEntry *funcs, size_t func_count)
{
    n64core_machine_init(m, NULL, 0u, entry_vram, funcs, func_count);
    m->rom = assets;
    m->rom_size = assets_len;
    m->rom_base_off = rom_base_off;
    if (assets && N64CORE_BOOT_ROM_OFF >= rom_base_off) {
        size_t off = N64CORE_BOOT_ROM_OFF - rom_base_off;
        if (off < assets_len) {
            size_t boot_len = assets_len - off;
            if (boot_len > N64CORE_BOOT_MAX_LEN) boot_len = N64CORE_BOOT_MAX_LEN;
            n64core_rdram_write_be(m->rdram, entry_vram, assets + off, boot_len);
        }
    }
}

void n64core_recomp_bind(N64CoreMachine *m);

#ifdef N64CORE_RECOMP_IMPLEMENTATION

static N64CoreMachine *n64core_active_machine = NULL;
int32_t *section_addresses = NULL;

void n64core_recomp_bind(N64CoreMachine *m)
{
    n64core_active_machine = m;
    section_addresses = m ? m->sec_addrs : NULL;
}

void cop0_status_write(recomp_context *ctx, gpr value)
{
    if (!ctx) return;
    ctx->status_reg = (uint32_t)value;
    ctx->mips3_float_mode = ((value >> 26) & 1u) ? 1u : 0u;
}

gpr cop0_status_read(recomp_context *ctx)
{
    return ctx ? (gpr)ctx->status_reg : 0u;
}

static void n64core_missing_func(uint8_t *rdram, recomp_context *ctx)
{
    (void)rdram;
    (void)ctx;
}

recomp_func_t *get_function(int32_t vram)
{
    recomp_func_t *fn = n64core_lookup_func(n64core_active_machine, (uint32_t)vram);
    return fn ? fn : n64core_missing_func;
}

void switch_error(const char *func, uint32_t vram, uint32_t jtbl)
{
    fprintf(stderr, "n64core: switch_error in %s at 0x%08x (jtbl 0x%08x)\n",
            func ? func : "?", vram, jtbl);
    if (n64core_active_machine) n64core_active_machine->halted = true;
}

void do_break(uint32_t vram)
{
    fprintf(stderr, "n64core: BREAK at 0x%08x\n", vram);
    if (n64core_active_machine) n64core_active_machine->halted = true;
}

void recomp_syscall_handler(uint8_t *rdram, recomp_context *ctx, int32_t instruction_vram)
{
    (void)rdram;
    (void)ctx;
    fprintf(stderr, "n64core: SYSCALL at 0x%08x\n", (uint32_t)instruction_vram);
}

void pause_self(uint8_t *rdram)
{
    (void)rdram;
    if (n64core_active_machine) n64core_active_machine->halted = true;
}

#endif /* N64CORE_RECOMP_IMPLEMENTATION */
#endif /* N64CORE_RECOMP_H */

