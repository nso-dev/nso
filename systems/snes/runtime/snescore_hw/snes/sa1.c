/*
 * sa1.c — SA-1 coprocessor stub (interp816 removed from NSO pure-AOT runtime).
 *
 * Non-SA-1 cartridges never instantiate Sa1. If an SA-1 cartridge is loaded,
 * it reports clearly that SA-1 requires static recompilation rather than
 * running a 65816 interpreter.
 */
#include "sa1.h"

#include <stdio.h>
#include <stdlib.h>

struct Sa1 {
    uint8_t *rom;
    uint32_t rom_size;
    uint64_t master_clock;
};

Sa1 *sa1_create(uint8_t *rom, uint32_t rom_size,
                uint8_t *bwram, uint32_t bwram_size) {
    (void)bwram;
    (void)bwram_size;
    Sa1 *sa1 = (Sa1 *)calloc(1, sizeof(*sa1));
    if (!sa1) return sa1;
    sa1->rom = rom;
    sa1->rom_size = rom_size;
    fprintf(stderr, "[snes_aot] SA-1 cartridge detected: SA-1 coprocessor has no runtime interpreter (pure-AOT build)\n");
    return sa1;
}

void sa1_destroy(Sa1 *sa1) { free(sa1); }
void sa1_reset(Sa1 *sa1) { if (sa1) sa1->master_clock = 0; }
void sa1_set_cpu_bus_address(Sa1 *sa1, uint32_t address) { (void)sa1; (void)address; }
void sa1_sync(Sa1 *sa1, uint64_t master_clock) { if (sa1) sa1->master_clock = master_clock; }
bool sa1_timing_is_hybrid(void) { return false; }
void sa1_saveload(Sa1 *sa1, SaveLoadInfo *sli) { (void)sa1; (void)sli; }
bool sa1_set_observer(Sa1 *sa1, const uint32_t *addresses, size_t count,
                      Sa1Observer observer, void *context) {
    (void)sa1; (void)addresses; (void)count; (void)observer; (void)context;
    return false;
}
uint8_t sa1_cpu_read(Sa1 *sa1, uint8_t bank, uint16_t address, uint8_t open_bus) {
    if (!sa1 || !sa1->rom || !sa1->rom_size) return open_bus;
    if (bank >= 0xC0u) {
        uint32_t off = (((uint32_t)(bank - 0xC0u) << 16) | address) % sa1->rom_size;
        return sa1->rom[off];
    }
    if ((bank & 0x7Fu) < 0x40u && address >= 0x8000u) {
        uint32_t off = (((uint32_t)(bank & 0x3Fu) << 15) | (address & 0x7FFFu)) % sa1->rom_size;
        return sa1->rom[off];
    }
    return open_bus;
}
void sa1_cpu_write(Sa1 *sa1, uint8_t bank, uint16_t address, uint8_t data) {
    (void)sa1; (void)bank; (void)address; (void)data;
}
uint8_t *sa1_cpu_memory_ptr(Sa1 *sa1, uint8_t bank, uint16_t address) {
    (void)sa1; (void)bank; (void)address;
    return NULL;
}
bool sa1_cpu_irq_pending(const Sa1 *sa1) { (void)sa1; return false; }
uint64_t sa1_instructions_executed(const Sa1 *sa1) { (void)sa1; return 0; }
uint64_t sa1_master_clock(const Sa1 *sa1) { return sa1 ? sa1->master_clock : 0; }
