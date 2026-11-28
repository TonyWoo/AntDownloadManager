#ifndef ANT_MD4_H
#define ANT_MD4_H

#include "common.h"

#define ANT_ED2K_PART_SIZE 9728000ULL /* Standard eD2k 9.28 MiB chunk size */

typedef struct {
    uint32_t state[4];
    uint64_t byte_count;
    uint8_t  buffer[64];
} AntMd4Ctx;

void ant_md4_init(AntMd4Ctx *ctx);
void ant_md4_update(AntMd4Ctx *ctx, const void *data, size_t len);
void ant_md4_final(AntMd4Ctx *ctx, uint8_t digest[16]);
void ant_md4_compute(const void *data, size_t len, uint8_t digest[16]);

/* Compute standard eD2k file root hash (single MD4 for <9.28 MiB, MD4 of part hashes for >=9.28 MiB) */
bool ant_ed2k_compute_file_hash(const wchar_t *file_path, uint8_t out_hash[16]);
bool ant_ed2k_compute_buffer_hash(const void *data, size_t len, uint8_t out_hash[16]);

/* Hex encoding / decoding helpers */
void ant_hex_encode(const uint8_t *bin, size_t len, wchar_t *out, size_t out_cap);
bool ant_hex_decode(const wchar_t *hex, uint8_t *out, size_t expected_bytes);

#endif /* ANT_MD4_H */
