/* nescore_snap.c - NSO NES framework (nescore): save-state file I/O. */
#define _GNU_SOURCE
#include "nescore_snap.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

uint32_t nescore_crc32(const uint8_t *bytes, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            const uint32_t mask = 0u - (crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

void nescore_write_u32le(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8u);
    out[2] = (uint8_t)(value >> 16u);
    out[3] = (uint8_t)(value >> 24u);
}

uint32_t nescore_read_u32le(const uint8_t *in)
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8u) |
           ((uint32_t)in[2] << 16u) | ((uint32_t)in[3] << 24u);
}

int nescore_state_path_allowed(const char *path, const char *data_path,
                               char *target, size_t target_size)
{
    char base[PATH_MAX];
    char candidate[PATH_MAX];
    char *slash;

    if (!path || path[0] != '/' || !data_path || !data_path[0]) return 0;
    if (realpath(data_path, base) == NULL) return 0;
    if (strlen(path) >= sizeof(candidate)) return 0;
    strcpy(candidate, path);
    slash = strrchr(candidate, '/');
    if (!slash || slash == candidate || slash[1] == '\0' ||
        strcmp(slash + 1, ".") == 0 || strcmp(slash + 1, "..") == 0) {
        return 0;
    }
    *slash = '\0';
    {
        char canonical_parent[PATH_MAX];
        if (realpath(candidate, canonical_parent) == NULL) return 0;
        if (strcmp(canonical_parent, base) != 0) return 0;
        if (strlen(canonical_parent) + strlen(slash + 1) + 2u > target_size) return 0;
        strcpy(target, canonical_parent);
        strcat(target, "/");
        strcat(target, slash + 1);
    }
    return 1;
}

bool nescore_state_write(const char *target, const char magic[4], uint32_t version,
                         const void *payload, size_t payload_size)
{
    char temporary[PATH_MAX];
    uint8_t header[NESCORE_STATE_HEADER_SIZE];
    int fd = -1;
    FILE *file = NULL;
    bool ok = false;

    if (!target || !payload) return false;
    if (snprintf(temporary, sizeof temporary, "%s.tmp", target) >= (int)sizeof temporary) return false;

    memcpy(header, magic, 4);
    nescore_write_u32le(header + 4u, version);
    nescore_write_u32le(header + 8u, (uint32_t)payload_size);
    nescore_write_u32le(header + 12u, nescore_crc32((const uint8_t *)payload, payload_size));

    fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    if (fd < 0) goto out;
    file = fdopen(fd, "wb");
    if (!file) { close(fd); fd = -1; goto out; }
    fd = -1;
    if (fwrite(header, 1, sizeof header, file) != sizeof header) goto out;
    if (fwrite(payload, 1, payload_size, file) != payload_size) goto out;
    if (fflush(file) != 0) goto out;
    if (fsync(fileno(file)) != 0) goto out;
    if (fclose(file) != 0) { file = NULL; goto out; }
    file = NULL;
    if (rename(temporary, target) != 0) goto out;
    ok = true;

out:
    if (file) fclose(file);
    else if (fd >= 0) close(fd);
    if (!ok && temporary[0]) unlink(temporary);
    return ok;
}

bool nescore_state_read(const char *target, const char magic[4], uint32_t version,
                        void *payload, size_t payload_size)
{
    uint8_t header[NESCORE_STATE_HEADER_SIZE];
    FILE *file;
    bool ok = false;
    long file_size;

    if (!target || !payload) return false;
    file = fopen(target, "rb");
    if (!file) return false;
    if (fseek(file, 0, SEEK_END) != 0) goto out;
    file_size = ftell(file);
    if (file_size < 0) goto out;
    if ((size_t)file_size != NESCORE_STATE_HEADER_SIZE + payload_size) goto out;
    if (fseek(file, 0, SEEK_SET) != 0) goto out;
    if (fread(header, 1, sizeof header, file) != sizeof header) goto out;
    if (memcmp(header, magic, 4) != 0) goto out;
    if (nescore_read_u32le(header + 4u) != version) goto out;
    if (nescore_read_u32le(header + 8u) != payload_size) goto out;
    if (fread(payload, 1, payload_size, file) != payload_size) goto out;
    if (fgetc(file) != EOF) goto out;
    if (nescore_read_u32le(header + 12u) != nescore_crc32((const uint8_t *)payload, payload_size)) goto out;
    ok = true;
out:
    fclose(file);
    return ok;
}
