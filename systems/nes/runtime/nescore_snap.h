/* nescore_snap.h - NSO NES framework (nescore): relocatable snapshots for
 * rewind, reset and cross-session save states of ports that run a blocking
 * game on a dedicated stack (nescore_runner.h).
 * Lifted from systems/nes/repos/megaman/module/nsomod.c.
 *
 * A snapshot stores absolute pointers and return addresses of the module
 * (contexts, game stack, saved jump targets). They move when the module is
 * loaded at another address, so a snapshot records the module range it was
 * taken in and nescore_reloc_* moves every value inside that range to the
 * current one. */
#ifndef NESCORE_SNAP_H
#define NESCORE_SNAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nescore_ctx.h"

#define NESCORE_STATE_HEADER_SIZE 16u   /* magic[4], version, size, crc32 */

uint32_t nescore_crc32(const uint8_t *bytes, size_t size);
void     nescore_write_u32le(uint8_t *out, uint32_t value);
uint32_t nescore_read_u32le(const uint8_t *in);

/* Load range [base, end) of the module that contains 'anchor' (any address
 * in the module, e.g. one of its globals). Both 0 when not found. */
void nescore_module_range(const void *anchor, uintptr_t *base, uintptr_t *end);

uint64_t nescore_reloc_u64(uint64_t v, uint64_t old_base, uint64_t old_end, uint64_t new_base);
void nescore_reloc_ptr(void **p, uint64_t old_base, uint64_t old_end, uint64_t new_base);
void nescore_reloc_context(NescoreContext *c, uint64_t old_base, uint64_t old_end, uint64_t new_base);
/* Relocate every 8-byte word in [bytes, bytes + size) that points into the old
 * module range (saved stack bytes, or a whole machine struct's pointers). */
void nescore_reloc_words(void *bytes, size_t size, uint64_t old_base, uint64_t old_end, uint64_t new_base);

/* Bytes of the stack in use: from rsp to the top of the stack. */
size_t nescore_stack_used(const uint8_t *stack, size_t stack_size, uint64_t rsp);
/* Copy the used bytes (top - used .. top) out to dst / back in from src. */
void nescore_stack_pack(uint8_t *dst, const uint8_t *stack, size_t stack_size, size_t used);
void nescore_stack_unpack(uint8_t *stack, size_t stack_size, const uint8_t *src, size_t used);
bool nescore_stack_contains(const uint8_t *stack, size_t stack_size, uint64_t rsp);

/* Save-state files: 'path' must be absolute and its parent directory must be
 * the module's data_path (canonical). On success 'target' gets the canonical
 * path. Returns 1 when allowed. */
int nescore_state_path_allowed(const char *path, const char *data_path, char *target, size_t target_size);
/* Write header + payload to target.tmp (fsync) and rename it over target. */
bool nescore_state_write(const char *target, const char magic[4], uint32_t version,
                         const void *payload, size_t payload_size);
/* Read target, check size, magic, version and CRC, copy the payload out. */
bool nescore_state_read(const char *target, const char magic[4], uint32_t version,
                        void *payload, size_t payload_size);

#endif /* NESCORE_SNAP_H */
