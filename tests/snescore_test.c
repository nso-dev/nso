/* tests/snescore_test.c - Fast functional unit test suite for systems/snes/libsnescore.so.
 *
 * Verifies the game-facing SNES runtime contracts (PPU registers, VRAM/OAM/CGRAM
 * uploads, DMA/HDMA transfers, hardware multiply/divide, and 65816 CpuState width
 * helpers) without testing hardware quirks or cycle-level minutiae.
 *
 * Build:
 *   clang -std=c23 -Wall -Wextra -Werror -O2 \
 *     -Isystems/snes/runtime/snescore_hw -Isystems/snes/runtime/snescore_hw/snes \
 *     -o tests/snescore_test tests/snescore_test.c \
 *     -Lsystems/snes -lsnescore -Wl,-rpath,'$ORIGIN/../systems/snes'
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_state.h"
#include "dma.h"
#include "ppu.h"
#include "snes.h"
#include "snescore_rtl.h"

extern Snes *g_snes;
extern Ppu *g_ppu;
extern Dma *g_dma;
extern uint8_t g_ram[0x20000];
extern CpuState g_cpu;
extern uint8_t ppu_read(Ppu *ppu, uint8_t adr);
extern void ppu_write(Ppu *ppu, uint8_t adr, uint8_t val);

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        g_checks++;                                                                      \
        if (!(cond)) {                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
            g_fails++;                                                                   \
        }                                                                                \
    } while (false)

#define CHECK_EQ_U32(actual, expected)                                                   \
    do {                                                                                 \
        g_checks++;                                                                      \
        uint32_t a_ = (uint32_t)(actual);                                                \
        uint32_t e_ = (uint32_t)(expected);                                              \
        if (a_ != e_) {                                                                  \
            fprintf(stderr, "FAIL %s:%d: %s == 0x%X (expected 0x%X)\n",                  \
                    __FILE__, __LINE__, #actual, a_, e_);                                \
            g_fails++;                                                                   \
        }                                                                                \
    } while (false)

static void test_ppu_registers(void)
{
    Ppu *ppu = ppu_init();
    CHECK(ppu != nullptr);
    ppu_reset(ppu);

    /* INIDISP ($2100): forced blank + brightness */
    ppu_write(ppu, 0x00, 0x8F);
    CHECK(PPU_forcedBlank(ppu) != 0);
    CHECK_EQ_U32(PPU_brightness(ppu), 15);
    ppu_write(ppu, 0x00, 0x0A);
    CHECK(PPU_forcedBlank(ppu) == 0);
    CHECK_EQ_U32(PPU_brightness(ppu), 10);

    /* OBSEL ($2101), BGMODE ($2105), MOSAIC ($2106) */
    ppu_write(ppu, 0x01, 0x63); /* size=3, nameSelect=0, base=3 -> $6000 */
    CHECK_EQ_U32(PPU_objSize(ppu), 3);
    CHECK_EQ_U32(PPU_objTileAdr1(ppu), 0x6000);

    ppu_write(ppu, 0x05, 0x19); /* Mode 1, BG3 prio, BG1 16x16 */
    CHECK_EQ_U32(PPU_mode(ppu), 1);
    CHECK(PPU_bg3priority(ppu) != 0);
    CHECK(PPU_bigTiles(ppu, 0) != 0);
    CHECK(PPU_bigTiles(ppu, 1) == 0);

    ppu_write(ppu, 0x06, 0x35); /* size=4, BG1+BG3 mosaic */
    CHECK_EQ_U32(PPU_mosaicSize(ppu), 4);
    CHECK(PPU_mosaicEnabled(ppu, 0) != 0);
    CHECK(PPU_mosaicEnabled(ppu, 1) == 0);
    CHECK(PPU_mosaicEnabled(ppu, 2) != 0);

    /* BG1SC..BG4SC ($2107-$210A) & BG12NBA/BG34NBA ($210B-$210C) */
    ppu_write(ppu, 0x07, 0x41); /* tilemap $4000, wider=1, higher=0 */
    CHECK_EQ_U32(PPU_bgTilemapAdr(ppu, 0), 0x4000);
    CHECK(PPU_bgTilemapWider(ppu, 0) != 0);
    CHECK(PPU_bgTilemapHigher(ppu, 0) == 0);

    ppu_write(ppu, 0x0B, 0x32); /* BG1 tiles $2000, BG2 tiles $3000 */
    CHECK_EQ_U32(PPU_bgTileAdr(ppu, 0), 0x2000);
    CHECK_EQ_U32(PPU_bgTileAdr(ppu, 1), 0x3000);

    /* TM / TS ($212C / $212D) & CGWSEL / CGADSUB / COLDATA ($2130-$2132) */
    ppu_write(ppu, 0x2C, 0x17); /* BG1+BG2+BG3+OBJ on main */
    ppu_write(ppu, 0x2D, 0x04); /* BG3 on sub */
    CHECK_EQ_U32(ppu->screenEnabled[0], 0x17);
    CHECK_EQ_U32(ppu->screenEnabled[1], 0x04);

    ppu_write(ppu, 0x30, 0x02); /* add subscreen */
    ppu_write(ppu, 0x31, 0xC3); /* subtract + half + BG1+BG2 */
    CHECK(PPU_addSubscreen(ppu));
    CHECK(PPU_subtractColor(ppu));
    CHECK(PPU_halfColor(ppu));
    CHECK_EQ_U32(PPU_mathEnabled(ppu), 0x03);

    ppu_write(ppu, 0x32, 0x20 | 0x1F); /* R = 31 */
    ppu_write(ppu, 0x32, 0x40 | 0x10); /* G = 16 */
    ppu_write(ppu, 0x32, 0x80 | 0x05); /* B = 5 */
    CHECK_EQ_U32(PPU_fixedColorR(ppu), 31);
    CHECK_EQ_U32(PPU_fixedColorG(ppu), 16);
    CHECK_EQ_U32(PPU_fixedColorB(ppu), 5);

    /* Double-write BG scroll registers ($210D BG1HOFS, $210E BG1VOFS) */
    ppu_write(ppu, 0x0D, 0x34);
    ppu_write(ppu, 0x0D, 0x01);
    CHECK_EQ_U32(ppu->hScroll[0] & 0x3FF, 0x134);

    ppu_write(ppu, 0x0E, 0x78);
    ppu_write(ppu, 0x0E, 0x02);
    CHECK_EQ_U32(ppu->vScroll[0] & 0x3FF, 0x278);

    ppu_free(ppu);
}

static void test_vram_increment_and_remap(void)
{
    Ppu *ppu = ppu_init();
    ppu_reset(ppu);
    ppu_write(ppu, 0x00, 0x80); /* forced blank for VRAM access */

    /* Increment on high byte ($2115 = 0x80), step = 1 */
    ppu_write(ppu, 0x15, 0x80);
    ppu_write(ppu, 0x16, 0x00);
    ppu_write(ppu, 0x17, 0x10); /* word addr $1000 */
    ppu_write(ppu, 0x18, 0x34);
    ppu_write(ppu, 0x19, 0x12);
    ppu_write(ppu, 0x18, 0x78);
    ppu_write(ppu, 0x19, 0x56);
    CHECK_EQ_U32(ppu->vram[0x1000], 0x1234);
    CHECK_EQ_U32(ppu->vram[0x1001], 0x5678);

    /* Increment on low byte ($2115 = 0x01), step = 32 */
    ppu_write(ppu, 0x15, 0x01);
    ppu_write(ppu, 0x16, 0x00);
    ppu_write(ppu, 0x17, 0x20); /* word addr $2000 */
    ppu_write(ppu, 0x18, 0xAA);
    ppu_write(ppu, 0x18, 0xBB);
    CHECK_EQ_U32(ppu->vram[0x2000] & 0xFF, 0xAA);
    CHECK_EQ_U32(ppu->vram[0x2020] & 0xFF, 0xBB);

    /* Step = 128 ($2115 = 0x82) */
    ppu_write(ppu, 0x15, 0x82);
    ppu_write(ppu, 0x16, 0x00);
    ppu_write(ppu, 0x17, 0x30);
    ppu_write(ppu, 0x18, 0x11);
    ppu_write(ppu, 0x19, 0x22);
    ppu_write(ppu, 0x18, 0x33);
    ppu_write(ppu, 0x19, 0x44);
    CHECK_EQ_U32(ppu->vram[0x3000], 0x2211);
    CHECK_EQ_U32(ppu->vram[0x3080], 0x4433);

    /* Address remapping mode 1 (8-bit rotate: aaaaaaaaBBBccccc -> aaaaaaaacccccBBB) */
    ppu_write(ppu, 0x15, 0x84);
    ppu_write(ppu, 0x16, 0x21); /* BBB=001, ccccc=00001 -> remapped low byte = 0x09 */
    ppu_write(ppu, 0x17, 0x00);
    ppu_write(ppu, 0x18, 0xEF);
    ppu_write(ppu, 0x19, 0xBE);
    CHECK_EQ_U32(ppu->vram[0x0009], 0xBEEF);

    /* VRAM prefetch readback ($2139/$213A): VMADD prefetches $1000; first $213A
     * returns the prefetched word and increments pointer to $1001, second $213A
     * refreshes buffer with $1001, third read observes $1001. */
    ppu_write(ppu, 0x15, 0x80);
    ppu_write(ppu, 0x16, 0x00);
    ppu_write(ppu, 0x17, 0x10);
    CHECK_EQ_U32(ppu_read(ppu, 0x39), 0x34);
    CHECK_EQ_U32(ppu_read(ppu, 0x3A), 0x12);
    (void)ppu_read(ppu, 0x3A); /* dummy read advances prefetch to $1001 */
    CHECK_EQ_U32(ppu_read(ppu, 0x39), 0x78);
    CHECK_EQ_U32(ppu_read(ppu, 0x3A), 0x56);

    ppu_free(ppu);
}

static void test_oam_and_cgram(void)
{
    Ppu *ppu = ppu_init();
    ppu_reset(ppu);
    ppu_write(ppu, 0x00, 0x80);

    /* OAM low table: word-buffered writes via $2104 */
    ppu_write(ppu, 0x02, 0x00);
    ppu_write(ppu, 0x03, 0x00);
    ppu_write(ppu, 0x04, 0x40); /* sprite 0 X */
    ppu_write(ppu, 0x04, 0x50); /* sprite 0 Y -> commits word 0 = 0x5040 */
    ppu_write(ppu, 0x04, 0x12); /* sprite 0 tile */
    ppu_write(ppu, 0x04, 0x34); /* sprite 0 attr -> commits word 1 = 0x3412 */
    CHECK_EQ_U32(ppu->oam[0], 0x5040);
    CHECK_EQ_U32(ppu->oam[1], 0x3412);

    /* OAM high table (bit 0 of $2103 = 1) */
    ppu_write(ppu, 0x02, 0x00);
    ppu_write(ppu, 0x03, 0x01);
    ppu_write(ppu, 0x04, 0xAA);
    ppu_write(ppu, 0x04, 0x55);
    CHECK_EQ_U32(ppu->highOam[0], 0xAA);
    CHECK_EQ_U32(ppu->highOam[1], 0x55);

    /* OAM readback via $2138 */
    ppu_write(ppu, 0x02, 0x00);
    ppu_write(ppu, 0x03, 0x00);
    CHECK_EQ_U32(ppu_read(ppu, 0x38), 0x40);
    CHECK_EQ_U32(ppu_read(ppu, 0x38), 0x50);

    /* CGRAM 15-bit BGR555 write ($2121/$2122) & readback ($213B) */
    ppu_write(ppu, 0x21, 0x03);
    ppu_write(ppu, 0x22, 0xE0);
    ppu_write(ppu, 0x22, 0x7F); /* masked to 15 bits: 0x7FE0 */
    CHECK_EQ_U32(ppu->cgram[3], 0x7FE0);
    ppu_write(ppu, 0x21, 0x03);
    CHECK_EQ_U32(ppu_read(ppu, 0x3B), 0xE0);
    CHECK_EQ_U32(ppu_read(ppu, 0x3B) & 0x7F, 0x7F);

    ppu_free(ppu);
}

static void test_dma_and_hdma(void)
{
    static uint8_t wram[0x20000];
    memset(wram, 0, sizeof wram);

    Snes *snes = snes_init(wram);
    CHECK(snes != nullptr);
    g_snes = snes;
    g_ppu = snes->ppu;
    snes_reset(snes, true);
    snes_write(snes, 0x002100, 0x80); /* forced blank */

    /* 1. WRAM -> VRAM mode-1 (word) DMA on channel 0 */
    constexpr uint16_t src_addr = 0x0200;
    for (uint16_t i = 0; i < 8; i++) {
        wram[src_addr + i * 2 + 0] = (uint8_t)(0x10 + i);
        wram[src_addr + i * 2 + 1] = (uint8_t)(0xA0 + i);
    }
    snes_write(snes, 0x002115, 0x80);
    snes_write(snes, 0x002116, 0x00);
    snes_write(snes, 0x002117, 0x04); /* VRAM word $0400 */

    dma_write(snes->dma, 0x4300, 0x01); /* mode 1: B, B+1 */
    dma_write(snes->dma, 0x4301, 0x18); /* $2118/$2119 VMDATA */
    dma_write(snes->dma, 0x4302, src_addr & 0xFF);
    dma_write(snes->dma, 0x4303, src_addr >> 8);
    dma_write(snes->dma, 0x4304, 0x7E);
    dma_write(snes->dma, 0x4305, 16);   /* 16 bytes = 8 words */
    dma_write(snes->dma, 0x4306, 0);
    dma_startDma(snes->dma, 0x01, false);
    dma_runDmaTimed(snes->dma, nullptr);

    for (uint16_t i = 0; i < 8; i++) {
        uint16_t expected = (uint16_t)(((0xA0u + i) << 8) | (0x10u + i));
        CHECK_EQ_U32(snes->ppu->vram[0x0400 + i], expected);
    }
    CHECK_EQ_U32(snes->dma->channel[0].size, 0);
    CHECK_EQ_U32(snes->dma->channel[0].aAdr, src_addr + 16);

    /* 2. Fixed-source fill DMA WRAM -> CGRAM ($2122) */
    wram[0x0300] = 0x1F;
    snes_write(snes, 0x002121, 0x10);
    dma_write(snes->dma, 0x4310, 0x08); /* mode 0 + fixed A address */
    dma_write(snes->dma, 0x4311, 0x22); /* $2122 CGDATA */
    dma_write(snes->dma, 0x4312, 0x00);
    dma_write(snes->dma, 0x4313, 0x03);
    dma_write(snes->dma, 0x4314, 0x7E);
    dma_write(snes->dma, 0x4315, 4);    /* 2 palette entries */
    dma_write(snes->dma, 0x4316, 0);
    dma_startDma(snes->dma, 0x02, false);
    dma_runDmaTimed(snes->dma, nullptr);

    CHECK_EQ_U32(snes->ppu->cgram[0x10], 0x1F1F);
    CHECK_EQ_U32(snes->ppu->cgram[0x11], 0x1F1F);
    CHECK_EQ_U32(snes->dma->channel[1].aAdr, 0x0300);

    /* 3. HDMA direct table driving COLDATA ($2132) across scanlines */
    /* Table at $7E:0400: 2 lines of R=10, then 1 line of R=25, then terminate (0x00) */
    wram[0x0400] = 0x02;
    wram[0x0401] = 0x20 | 10;
    wram[0x0402] = 0x01;
    wram[0x0403] = 0x20 | 25;
    wram[0x0404] = 0x00;

    dma_write(snes->dma, 0x4320, 0x00); /* direct, mode 0 */
    dma_write(snes->dma, 0x4321, 0x32); /* $2132 COLDATA */
    dma_write(snes->dma, 0x4322, 0x00);
    dma_write(snes->dma, 0x4323, 0x04);
    dma_write(snes->dma, 0x4324, 0x7E);
    dma_startDma(snes->dma, 0x04, true);
    dma_initHdma(snes->dma);

    dma_doHdma(snes->dma); /* line 0: loads R=10 */
    CHECK_EQ_U32(PPU_fixedColorR(snes->ppu), 10);
    dma_doHdma(snes->dma); /* line 1: still R=10 */
    CHECK_EQ_U32(PPU_fixedColorR(snes->ppu), 10);
    dma_doHdma(snes->dma); /* line 2: advances to R=25 */
    CHECK_EQ_U32(PPU_fixedColorR(snes->ppu), 25);

    g_snes = nullptr;
    g_ppu = nullptr;
    snes_free(snes);
}

static void test_hw_multiply_and_divide(void)
{
    static uint8_t wram[0x20000];
    Snes *snes = snes_init(wram);
    g_snes = snes;
    g_ppu = snes->ppu;
    snes_reset(snes, true);

    /* 8x8 unsigned multiply: 37 * 19 = 703 */
    snes_write(snes, 0x004202, 37);
    snes_write(snes, 0x004203, 19);
    snes_advance_master_cycles(snes, 200);
    uint16_t prod = (uint16_t)(snes_read(snes, 0x004216) | (snes_read(snes, 0x004217) << 8));
    CHECK_EQ_U32(prod, 37u * 19u);

    /* 255 * 255 = 65025 */
    snes_write(snes, 0x004202, 255);
    snes_write(snes, 0x004203, 255);
    snes_advance_master_cycles(snes, 200);
    prod = (uint16_t)(snes_read(snes, 0x004216) | (snes_read(snes, 0x004217) << 8));
    CHECK_EQ_U32(prod, 65025u);

    /* 16/8 unsigned divide: 1000 / 7 = 142 rem 6 */
    snes_write(snes, 0x004204, 1000 & 0xFF);
    snes_write(snes, 0x004205, 1000 >> 8);
    snes_write(snes, 0x004206, 7);
    snes_advance_master_cycles(snes, 300);
    uint16_t quot = (uint16_t)(snes_read(snes, 0x004214) | (snes_read(snes, 0x004215) << 8));
    uint16_t rem  = (uint16_t)(snes_read(snes, 0x004216) | (snes_read(snes, 0x004217) << 8));
    CHECK_EQ_U32(quot, 142u);
    CHECK_EQ_U32(rem, 6u);

    /* Divide by zero: quotient = 0xFFFF, remainder = dividend */
    snes_write(snes, 0x004204, 0x34);
    snes_write(snes, 0x004205, 0x12);
    snes_write(snes, 0x004206, 0);
    snes_advance_master_cycles(snes, 300);
    quot = (uint16_t)(snes_read(snes, 0x004214) | (snes_read(snes, 0x004215) << 8));
    rem  = (uint16_t)(snes_read(snes, 0x004216) | (snes_read(snes, 0x004217) << 8));
    CHECK_EQ_U32(quot, 0xFFFFu);
    CHECK_EQ_U32(rem, 0x1234u);

    g_snes = nullptr;
    g_ppu = nullptr;
    snes_free(snes);
}

static void test_cpu_state_helpers(void)
{
    /* WRAM mirror mapping */
    CHECK_EQ_U32((uint32_t)cpu_wram_offset(0x7E, 0x1234), 0x01234u);
    CHECK_EQ_U32((uint32_t)cpu_wram_offset(0x7F, 0x5678), 0x15678u);
    CHECK_EQ_U32((uint32_t)cpu_wram_offset(0x00, 0x1FFF), 0x01FFFu);
    CHECK_EQ_U32((uint32_t)cpu_wram_offset(0x80, 0x0042), 0x00042u);
    CHECK(cpu_wram_offset(0x00, 0x2000) == -1);
    CHECK(cpu_wram_offset(0x40, 0x0000) == -1);

    /* 65816 A/X/Y width semantics */
    CpuState cpu = {};
    cpu.A = 0x1234;
    cpu.X = 0xABCD;
    cpu.Y = 0xBEEF;

    /* 8-bit A write preserves high byte B; 8-bit X/Y writes zero high byte */
    cpu_write_a8(&cpu, 0x56);
    CHECK_EQ_U32(cpu.A, 0x1256u);
    CHECK_EQ_U32(cpu_read_a8(&cpu), 0x56u);

    cpu_write_x8(&cpu, 0x77);
    cpu_write_y8(&cpu, 0x88);
    CHECK_EQ_U32(cpu.X, 0x0077u);
    CHECK_EQ_U32(cpu.Y, 0x0088u);

    /* M/X-flag dispatching reads/writes */
    cpu.A = 0x9911;
    cpu.m_flag = 1;
    CHECK_EQ_U32(cpu_read_a_m(&cpu), 0x0011u);
    cpu_write_a_m(&cpu, 0x4422);
    CHECK_EQ_U32(cpu.A, 0x9922u);

    cpu.m_flag = 0;
    CHECK_EQ_U32(cpu_read_a_m(&cpu), 0x9922u);
    cpu_write_a_m(&cpu, 0x4422);
    CHECK_EQ_U32(cpu.A, 0x4422u);

    /* cpu_p_to_mirrors: setting X=1 clears high bytes of X and Y */
    cpu.X = 0x3344;
    cpu.Y = 0x5566;
    cpu.P = (uint8_t)(CPU_P_M | CPU_P_X | CPU_P_Z | CPU_P_C);
    cpu_p_to_mirrors(&cpu);
    CHECK_EQ_U32(cpu.m_flag, 1u);
    CHECK_EQ_U32(cpu.x_flag, 1u);
    CHECK_EQ_U32(cpu._flag_Z, 1u);
    CHECK_EQ_U32(cpu._flag_C, 1u);
    CHECK_EQ_U32(cpu.X, 0x0044u);
    CHECK_EQ_U32(cpu.Y, 0x0066u);

    /* Round-trip mirrors -> P */
    cpu.P = 0;
    cpu_mirrors_to_p(&cpu);
    CHECK_EQ_U32(cpu.P, (uint32_t)(CPU_P_M | CPU_P_X | CPU_P_Z | CPU_P_C));
}


static void test_save_load_and_rewind(void)
{
    /* Minimal valid 64 KiB LoROM image with header at $7FC0. */
    constexpr size_t ROM_LEN = 65536u;
    uint8_t *rom = calloc(1, ROM_LEN);
    CHECK(rom != nullptr);
    memcpy(rom + 0x7FC0, "SNESCORE SNAP TEST   ", 21);
    rom[0x7FD5] = 0x20; /* LoROM */
    rom[0x7FD6] = 0x00; /* ROM only */
    rom[0x7FD7] = 0x06; /* 64 KiB */
    rom[0x7FD8] = 0x00; /* 0 SRAM */
    rom[0x7FD9] = 0x01; /* NTSC */
    rom[0x7FDC] = 0xFF;
    rom[0x7FDD] = 0xFF;
    rom[0x7FDE] = 0x00;
    rom[0x7FDF] = 0x00;
    /* Reset vector -> $8000 (STP / WAI safe loop) */
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x0000] = 0xCB; /* WAI */

    CHECK(snescore_hw_init("snap_test", rom, ROM_LEN));
    CHECK(g_snes != nullptr && g_ppu != nullptr && g_dma != nullptr);

    constexpr size_t SNAP_CAP = 768u * 1024u;
    uint8_t *snap1 = malloc(SNAP_CAP);
    uint8_t *snap2 = malloc(SNAP_CAP);
    CHECK(snap1 != nullptr && snap2 != nullptr);

    /* Mutate WRAM, VRAM, CGRAM, OAM, PPU regs, DMA regs, and CPU regs. */
    g_ram[0x0123] = 0x5A;
    g_ram[0x1FEDC] = 0xA5;
    g_ppu->vram[0x0200] = 0xBEEF;
    g_ppu->cgram[0x22] = 0x3E1F;
    g_ppu->oam[0x10] = 0x4242;
    ppu_write(g_ppu, 0x00, 0x0F); /* INIDISP: full brightness */
    ppu_write(g_ppu, 0x05, 0x01); /* BGMODE: Mode 1 */
    dma_write(g_dma, 0x4302, 0x34);
    dma_write(g_dma, 0x4303, 0x12);
    g_cpu.A = 0xCAFE;
    g_cpu.X = 0x1122;
    g_cpu.Y = 0x3344;

    /* Too-small buffer must fail cleanly. */
    size_t tiny_len = 0;
    CHECK(!snescore_hw_state_save(snap1, 64u, &tiny_len));

    /* Save snapshot S1 and verify compact raw size (< 768 KiB). */
    size_t len1 = 0;
    CHECK(snescore_hw_state_save(snap1, SNAP_CAP, &len1));
    CHECK(len1 > 0x30000u && len1 < SNAP_CAP);

    /* Clobber all state to distinct values and save S2. */
    g_ram[0x0123] = 0x00;
    g_ram[0x1FEDC] = 0x00;
    g_ppu->vram[0x0200] = 0x0000;
    g_ppu->cgram[0x22] = 0x0000;
    g_ppu->oam[0x10] = 0x0000;
    ppu_write(g_ppu, 0x00, 0x80);
    ppu_write(g_ppu, 0x05, 0x07);
    dma_write(g_dma, 0x4302, 0x99);
    dma_write(g_dma, 0x4303, 0x88);
    g_cpu.A = 0x0001;
    g_cpu.X = 0x0002;
    g_cpu.Y = 0x0003;

    size_t len2 = 0;
    CHECK(snescore_hw_state_save(snap2, SNAP_CAP, &len2));
    CHECK(len1 == len2 && memcmp(snap1, snap2, len1) != 0);

    /* Negative validation checks: null, truncated, trailing byte, corrupted magic. */
    CHECK(!snescore_hw_state_load(nullptr, len1));
    CHECK(!snescore_hw_state_load(snap1, len1 - 1u));
    CHECK(!snescore_hw_state_load(snap1, len1 + 1u));
    uint8_t *bad = malloc(len1);
    CHECK(bad != nullptr);
    memcpy(bad, snap1, len1);
    /* Corrupt the trailing PJR3 raster state header magic (located near end). */
    bool found_magic = false;
    for (size_t off = len1 - 24u; off > 0u; --off) {
        if (bad[off] == 'P' && bad[off + 1] == 'J' && bad[off + 2] == 'R' && bad[off + 3] == '3') {
            bad[off] ^= 0xFFu;
            found_magic = true;
            break;
        }
    }
    CHECK(found_magic);
    CHECK(!snescore_hw_state_load(bad, len1));
    free(bad);

    /* Restore S1 and verify every mutated field + internal pointer preservation. */
    CHECK(snescore_hw_state_load(snap1, len1));
    CHECK(g_cpu.ram == g_ram);
    CHECK_EQ_U32(g_ram[0x0123], 0x5Au);
    CHECK_EQ_U32(g_ram[0x1FEDC], 0xA5u);
    CHECK_EQ_U32(g_ppu->vram[0x0200], 0xBEEFu);
    CHECK_EQ_U32(g_ppu->cgram[0x22], 0x3E1Fu);
    CHECK_EQ_U32(g_ppu->oam[0x10], 0x4242u);
    CHECK_EQ_U32(PPU_forcedBlank(g_ppu), 0u);
    CHECK_EQ_U32(PPU_brightness(g_ppu), 0x0Fu);
    CHECK_EQ_U32(PPU_mode(g_ppu), 1u);
    CHECK_EQ_U32(g_dma->channel[0].aAdr, 0x1234u);
    CHECK_EQ_U32(g_cpu.A, 0xCAFEu);
    CHECK_EQ_U32(g_cpu.X, 0x1122u);
    CHECK_EQ_U32(g_cpu.Y, 0x3344u);

    /* Rewind ring-buffer simulation across 8 distinct frames. */
    constexpr int SLOTS = 8;
    uint8_t *ring = malloc(SNAP_CAP * SLOTS);
    size_t slot_lens[SLOTS] = {};
    CHECK(ring != nullptr);
    for (int i = 0; i < SLOTS; ++i) {
        g_ram[0x0500] = (uint8_t)(0x10 + i);
        g_cpu.A = (uint16_t)(0x4000u + (unsigned)i);
        CHECK(snescore_hw_state_save(ring + (size_t)i * SNAP_CAP, SNAP_CAP, &slot_lens[i]));
    }
    /* Rewind to slot 2, then jump to slot 6. */
    CHECK(snescore_hw_state_load(ring + 2u * SNAP_CAP, slot_lens[2]));
    CHECK_EQ_U32(g_ram[0x0500], 0x12u);
    CHECK_EQ_U32(g_cpu.A, 0x4002u);
    CHECK(snescore_hw_state_load(ring + 6u * SNAP_CAP, slot_lens[6]));
    CHECK_EQ_U32(g_ram[0x0500], 0x16u);
    CHECK_EQ_U32(g_cpu.A, 0x4006u);

    free(ring);
    free(snap1);
    free(snap2);
    snescore_hw_shutdown();
    free(rom);
}

int main(void)
{
    test_ppu_registers();
    test_vram_increment_and_remap();
    test_oam_and_cgram();
    test_dma_and_hdma();
    test_hw_multiply_and_divide();
    test_cpu_state_helpers();
    test_save_load_and_rewind();

    if (g_fails != 0) {
        fprintf(stderr, "snescore_test: %d/%d checks FAILED\n", g_fails, g_checks);
        return 1;
    }
    printf("snescore_test: ok (%d checks passed)\n", g_checks);
    return 0;
}
