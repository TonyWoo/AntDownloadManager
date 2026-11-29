#ifndef ANT_SHA256_H
#define ANT_SHA256_H

#include "common.h"

typedef struct {
    uint32_t state[8];
    uint64_t bit_count;
    uint8_t  buffer[64];
    size_t   buf_len;
} AntSha256Ctx;

void ant_sha256_init(AntSha256Ctx *ctx);
void ant_sha256_update(AntSha256Ctx *ctx, const void *data, size_t len);
void ant_sha256_final(AntSha256Ctx *ctx, uint8_t digest[32]);
void ant_sha256_compute(const void *data, size_t len, uint8_t digest[32]);

bool ant_sha256_file(const wchar_t *file_path, uint8_t digest[32]);
void ant_sha256_to_hex(const uint8_t digest[32], char out_hex[65]);
bool ant_sha256_is_valid_hex(const char *hex);

/* Parse SHA256SUMS.txt or standalone .sha256 file to extract lowercase 64-char hex digest */
bool ant_sha256_parse_sums_file(const char *sums_utf8, const wchar_t *target_filename, char out_hex[65]);

#endif /* ANT_SHA256_H */
