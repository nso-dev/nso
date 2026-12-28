/* recomp.h - NSO N64 framework wrapper around upstream N64Recomp recomp.h.
 * Marks RDRAM memory accesses volatile so GCC -O2 never hoists cross-thread
 * or DMA polling loops (such as libultra audio/VI spin-waits) out of loops.
 */
#ifndef N64CORE_RECOMP_WRAPPER_H
#define N64CORE_RECOMP_WRAPPER_H

#include_next <recomp.h>

#undef MEM_W
#undef MEM_H
#undef MEM_B
#undef MEM_HU
#undef MEM_BU

#define MEM_W(offset, reg)     (*(volatile int32_t*)(rdram + ((((reg) + (offset))) - 0xFFFFFFFF80000000)))

#define MEM_H(offset, reg)     (*(volatile int16_t*)(rdram + ((((reg) + (offset)) ^ 2) - 0xFFFFFFFF80000000)))

#define MEM_B(offset, reg)     (*(volatile int8_t*)(rdram + ((((reg) + (offset)) ^ 3) - 0xFFFFFFFF80000000)))

#define MEM_HU(offset, reg)     (*(volatile uint16_t*)(rdram + ((((reg) + (offset)) ^ 2) - 0xFFFFFFFF80000000)))

#define MEM_BU(offset, reg)     (*(volatile uint8_t*)(rdram + ((((reg) + (offset)) ^ 3) - 0xFFFFFFFF80000000)))

#endif
