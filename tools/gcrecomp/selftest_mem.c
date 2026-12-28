/* Flat big-endian guest memory for the gcrecomp self-test runner. */
#include <stdio.h>
#include "gcrecomp_ctx.h"

uint8_t test_mem[0x2000];

static uint32_t off(uint32_t a) { return a & 0x1FFF; }
uint8_t t_r8(GcCtx *c, uint32_t a) { (void)c; return test_mem[off(a)]; }
uint16_t t_r16(GcCtx *c, uint32_t a) { return (uint16_t)(t_r8(c, a) << 8 | t_r8(c, a + 1)); }
uint32_t t_r32(GcCtx *c, uint32_t a) { return (uint32_t)t_r16(c, a) << 16 | t_r16(c, a + 2); }
uint64_t t_r64(GcCtx *c, uint32_t a) { return (uint64_t)t_r32(c, a) << 32 | t_r32(c, a + 4); }
void t_w8(GcCtx *c, uint32_t a, uint8_t v) { (void)c; test_mem[off(a)] = v; }
void t_w16(GcCtx *c, uint32_t a, uint16_t v) { t_w8(c, a, (uint8_t)(v >> 8)); t_w8(c, a + 1, (uint8_t)v); }
void t_w32(GcCtx *c, uint32_t a, uint32_t v) { t_w16(c, a, (uint16_t)(v >> 16)); t_w16(c, a + 2, (uint16_t)v); }
void t_w64(GcCtx *c, uint32_t a, uint64_t v) { t_w32(c, a, (uint32_t)(v >> 32)); t_w32(c, a + 4, (uint32_t)v); }
void t_un(GcCtx *c, uint32_t pc, uint32_t i) { (void)c; fprintf(stderr, "unimplemented at %08X (%08X)\n", pc, i); }
