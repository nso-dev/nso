/* nescore_snap.h - NSO NES framework (nescore): save-state file I/O and
 * little-endian helpers for NESRecomp cycle ports. */
#ifndef NESCORE_SNAP_H
#define NESCORE_SNAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NESCORE_STATE_HEADER_SIZE 16u   /* magic[4], version, size, crc32 */

uint32_t nescore_crc32(const uint8_t *bytes, size_t size);
void     nescore_write_u32le(uint8_t *out, uint32_t value);
uint32_t nescore_read_u32le(const uint8_t *in);

/* Save-state files: 'path' must be absolute and its parent directory must be
 * the module's data_path (canonical). On success 'target' gets the canonical
 * path. Returns 1 when allowed. */
int  nescore_state_path_allowed(const char *path, const char *data_path,
                                char *target, size_t target_size);
bool nescore_state_write(const char *target, const char magic[4], uint32_t version,
                         const void *payload, size_t payload_size);
bool nescore_state_read(const char *target, const char magic[4], uint32_t version,
                        void *payload, size_t payload_size);

#endif /* NESCORE_SNAP_H */
