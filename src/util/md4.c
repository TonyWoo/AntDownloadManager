#include "util/md4.h"

/* Pure C11 RFC 1320 MD4 implementation (zero external dependencies) */

static inline uint32_t rotl32(uint32_t x, unsigned int n) {
    return (x << n) | (x >> (32U - n));
}

static inline uint32_t md4_f(uint32_t x, uint32_t y, uint32_t z) { return (x & y) | ((~x) & z); }
static inline uint32_t md4_g(uint32_t x, uint32_t y, uint32_t z) { return (x & y) | (x & z) | (y & z); }
static inline uint32_t md4_h(uint32_t x, uint32_t y, uint32_t z) { return x ^ y ^ z; }

static inline uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static void md4_transform(uint32_t state[4], const uint8_t block[64]) {
    uint32_t x[16];
    for (int i = 0; i < 16; i++) {
        x[i] = read_le32(block + i * 4);
    }

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];

    /* Round 1 */
#define R1(A, B, C, D, k, s) (A) = rotl32((A) + md4_f((B), (C), (D)) + x[(k)], (s))
    R1(a, b, c, d,  0,  3); R1(d, a, b, c,  1,  7); R1(c, d, a, b,  2, 11); R1(b, c, d, a,  3, 19);
    R1(a, b, c, d,  4,  3); R1(d, a, b, c,  5,  7); R1(c, d, a, b,  6, 11); R1(b, c, d, a,  7, 19);
    R1(a, b, c, d,  8,  3); R1(d, a, b, c,  9,  7); R1(c, d, a, b, 10, 11); R1(b, c, d, a, 11, 19);
    R1(a, b, c, d, 12,  3); R1(d, a, b, c, 13,  7); R1(c, d, a, b, 14, 11); R1(b, c, d, a, 15, 19);
#undef R1

    /* Round 2 */
#define R2(A, B, C, D, k, s) (A) = rotl32((A) + md4_g((B), (C), (D)) + x[(k)] + 0x5A827999U, (s))
    R2(a, b, c, d,  0,  3); R2(d, a, b, c,  4,  5); R2(c, d, a, b,  8,  9); R2(b, c, d, a, 12, 13);
    R2(a, b, c, d,  1,  3); R2(d, a, b, c,  5,  5); R2(c, d, a, b,  9,  9); R2(b, c, d, a, 13, 13);
    R2(a, b, c, d,  2,  3); R2(d, a, b, c,  6,  5); R2(c, d, a, b, 10,  9); R2(b, c, d, a, 14, 13);
    R2(a, b, c, d,  3,  3); R2(d, a, b, c,  7,  5); R2(c, d, a, b, 11,  9); R2(b, c, d, a, 15, 13);
#undef R2

    /* Round 3 */
#define R3(A, B, C, D, k, s) (A) = rotl32((A) + md4_h((B), (C), (D)) + x[(k)] + 0x6ED9EBA1U, (s))
    R3(a, b, c, d,  0,  3); R3(d, a, b, c,  8,  9); R3(c, d, a, b,  4, 11); R3(b, c, d, a, 12, 15);
    R3(a, b, c, d,  2,  3); R3(d, a, b, c, 10,  9); R3(c, d, a, b,  6, 11); R3(b, c, d, a, 14, 15);
    R3(a, b, c, d,  1,  3); R3(d, a, b, c,  9,  9); R3(c, d, a, b,  5, 11); R3(b, c, d, a, 13, 15);
    R3(a, b, c, d,  3,  3); R3(d, a, b, c, 11,  9); R3(c, d, a, b,  7, 11); R3(b, c, d, a, 15, 15);
#undef R3

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void ant_md4_init(AntMd4Ctx *ctx) {
    if (!ctx) return;
    ctx->state[0] = 0x67452301U;
    ctx->state[1] = 0xEFCDAB89U;
    ctx->state[2] = 0x98BADCFEU;
    ctx->state[3] = 0x10325476U;
    ctx->byte_count = 0;
    memset(ctx->buffer, 0, sizeof(ctx->buffer));
}

void ant_md4_update(AntMd4Ctx *ctx, const void *data, size_t len) {
    if (!ctx || !data || len == 0) return;
    const uint8_t *in = (const uint8_t *)data;
    size_t idx = (size_t)(ctx->byte_count & 63ULL);
    ctx->byte_count += (uint64_t)len;

    if (idx > 0) {
        size_t take = 64 - idx;
        if (take > len) take = len;
        memcpy(ctx->buffer + idx, in, take);
        in += take;
        len -= take;
        idx += take;
        if (idx == 64) {
            md4_transform(ctx->state, ctx->buffer);
        }
    }

    while (len >= 64) {
        md4_transform(ctx->state, in);
        in += 64;
        len -= 64;
    }

    if (len > 0) {
        memcpy(ctx->buffer, in, len);
    }
}

void ant_md4_final(AntMd4Ctx *ctx, uint8_t digest[16]) {
    if (!ctx || !digest) return;
    uint64_t bit_len = ctx->byte_count * 8ULL;
    size_t idx = (size_t)(ctx->byte_count & 63ULL);

    ctx->buffer[idx++] = 0x80U;
    if (idx > 56) {
        memset(ctx->buffer + idx, 0, 64 - idx);
        md4_transform(ctx->state, ctx->buffer);
        idx = 0;
    }
    memset(ctx->buffer + idx, 0, 56 - idx);
    write_le32(ctx->buffer + 56, (uint32_t)(bit_len & 0xFFFFFFFFULL));
    write_le32(ctx->buffer + 60, (uint32_t)((bit_len >> 32) & 0xFFFFFFFFULL));
    md4_transform(ctx->state, ctx->buffer);

    for (int i = 0; i < 4; i++) {
        write_le32(digest + i * 4, ctx->state[i]);
    }
}

void ant_md4_compute(const void *data, size_t len, uint8_t digest[16]) {
    AntMd4Ctx ctx;
    ant_md4_init(&ctx);
    if (data && len > 0) {
        ant_md4_update(&ctx, data, len);
    }
    ant_md4_final(&ctx, digest);
}

bool ant_ed2k_compute_buffer_hash(const void *data, size_t len, uint8_t out_hash[16]) {
    if (!out_hash) return false;
    if (len < (size_t)ANT_ED2K_PART_SIZE) {
        ant_md4_compute(data ? data : "", len, out_hash);
        return true;
    }

    const uint8_t *p = (const uint8_t *)data;
    AntMd4Ctx root;
    ant_md4_init(&root);
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > (size_t)ANT_ED2K_PART_SIZE) chunk = (size_t)ANT_ED2K_PART_SIZE;
        uint8_t part_hash[16];
        ant_md4_compute(p + off, chunk, part_hash);
        ant_md4_update(&root, part_hash, 16);
        off += chunk;
    }
    /* Standard eMule/aMule rule: exact multiples of 9.28 MiB append MD4("") */
    if ((len % (size_t)ANT_ED2K_PART_SIZE) == 0) {
        uint8_t empty_hash[16];
        ant_md4_compute("", 0, empty_hash);
        ant_md4_update(&root, empty_hash, 16);
    }
    ant_md4_final(&root, out_hash);
    return true;
}

bool ant_ed2k_compute_file_hash(const wchar_t *file_path, uint8_t out_hash[16]) {
    if (!file_path || !out_hash) return false;
    HANDLE h = CreateFileW(file_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 0) {
        CloseHandle(h);
        return false;
    }
    uint64_t total = (uint64_t)fsz.QuadPart;

    uint8_t *buf = (uint8_t *)malloc(65536);
    if (!buf) {
        CloseHandle(h);
        return false;
    }

    bool ok = true;
    if (total < ANT_ED2K_PART_SIZE) {
        AntMd4Ctx ctx;
        ant_md4_init(&ctx);
        uint64_t rem = total;
        while (rem > 0) {
            DWORD want = (rem > 65536ULL) ? 65536U : (DWORD)rem;
            DWORD got = 0;
            if (!ReadFile(h, buf, want, &got, NULL) || got == 0) {
                ok = false;
                break;
            }
            ant_md4_update(&ctx, buf, got);
            rem -= got;
        }
        if (ok) ant_md4_final(&ctx, out_hash);
    } else {
        AntMd4Ctx root;
        ant_md4_init(&root);
        uint64_t rem = total;
        while (rem > 0) {
            uint64_t part_rem = (rem > ANT_ED2K_PART_SIZE) ? ANT_ED2K_PART_SIZE : rem;
            AntMd4Ctx part;
            ant_md4_init(&part);
            while (part_rem > 0) {
                DWORD want = (part_rem > 65536ULL) ? 65536U : (DWORD)part_rem;
                DWORD got = 0;
                if (!ReadFile(h, buf, want, &got, NULL) || got == 0) {
                    ok = false;
                    break;
                }
                ant_md4_update(&part, buf, got);
                part_rem -= got;
                rem -= got;
            }
            if (!ok) break;
            uint8_t part_hash[16];
            ant_md4_final(&part, part_hash);
            ant_md4_update(&root, part_hash, 16);
        }
        if (ok && (total % ANT_ED2K_PART_SIZE) == 0) {
            uint8_t empty_hash[16];
            ant_md4_compute("", 0, empty_hash);
            ant_md4_update(&root, empty_hash, 16);
        }
        if (ok) ant_md4_final(&root, out_hash);
    }

    free(buf);
    CloseHandle(h);
    return ok;
}

void ant_hex_encode(const uint8_t *bin, size_t len, wchar_t *out, size_t out_cap) {
    static const wchar_t hex_chars[16] = L"0123456789ABCDEF";
    if (!out || out_cap == 0) return;
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 2 < out_cap; i++) {
        out[pos++] = hex_chars[(bin[i] >> 4) & 0x0FU];
        out[pos++] = hex_chars[bin[i] & 0x0FU];
    }
    out[pos] = L'\0';
}

static int hex_nibble(wchar_t c) {
    if (c >= L'0' && c <= L'9') return (int)(c - L'0');
    if (c >= L'a' && c <= L'f') return (int)(c - L'a' + 10);
    if (c >= L'A' && c <= L'F') return (int)(c - L'A' + 10);
    return -1;
}

bool ant_hex_decode(const wchar_t *hex, uint8_t *out, size_t expected_bytes) {
    if (!hex || !out || expected_bytes == 0) return false;
    if (wcslen(hex) != expected_bytes * 2) return false;
    for (size_t i = 0; i < expected_bytes; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}
