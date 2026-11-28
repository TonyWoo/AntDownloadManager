#include "util/sha256.h"
#include "util/url_parser.h"

static const uint32_t g_sha256_k[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static inline uint32_t rotr32(uint32_t x, unsigned int n) {
    return (x >> n) | (x << (32U - n));
}

static void sha256_transform(AntSha256Ctx *ctx, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = ctx->state[0];
    uint32_t b = ctx->state[1];
    uint32_t c = ctx->state[2];
    uint32_t d = ctx->state[3];
    uint32_t e = ctx->state[4];
    uint32_t f = ctx->state[5];
    uint32_t g = ctx->state[6];
    uint32_t h = ctx->state[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + g_sha256_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

void ant_sha256_init(AntSha256Ctx *ctx) {
    if (!ctx) return;
    ctx->state[0] = 0x6a09e667U;
    ctx->state[1] = 0xbb67ae85U;
    ctx->state[2] = 0x3c6ef372U;
    ctx->state[3] = 0xa54ff53aU;
    ctx->state[4] = 0x510e527fU;
    ctx->state[5] = 0x9b05688cU;
    ctx->state[6] = 0x1f83d9abU;
    ctx->state[7] = 0x5be0cd19U;
    ctx->bit_count = 0;
    ctx->buf_len = 0;
}

void ant_sha256_update(AntSha256Ctx *ctx, const void *data, size_t len) {
    if (!ctx || (!data && len > 0)) return;
    const uint8_t *p = (const uint8_t *)data;
    ctx->bit_count += (uint64_t)len * 8ULL;

    if (ctx->buf_len > 0) {
        size_t need = 64 - ctx->buf_len;
        if (len < need) {
            memcpy(ctx->buffer + ctx->buf_len, p, len);
            ctx->buf_len += len;
            return;
        }
        memcpy(ctx->buffer + ctx->buf_len, p, need);
        sha256_transform(ctx, ctx->buffer);
        p += need;
        len -= need;
        ctx->buf_len = 0;
    }

    while (len >= 64) {
        sha256_transform(ctx, p);
        p += 64;
        len -= 64;
    }

    if (len > 0) {
        memcpy(ctx->buffer, p, len);
        ctx->buf_len = len;
    }
}

void ant_sha256_final(AntSha256Ctx *ctx, uint8_t digest[32]) {
    if (!ctx || !digest) return;
    uint8_t pad[64];
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;

    uint64_t total_bits = ctx->bit_count;
    size_t pad_len = (ctx->buf_len < 56) ? (56 - ctx->buf_len) : (120 - ctx->buf_len);

    /* Append padding without modifying bit_count */
    const uint8_t *p = pad;
    size_t rem = pad_len;
    while (rem > 0) {
        size_t take = 64 - ctx->buf_len;
        if (take > rem) take = rem;
        memcpy(ctx->buffer + ctx->buf_len, p, take);
        ctx->buf_len += take;
        p += take;
        rem -= take;
        if (ctx->buf_len == 64) {
            sha256_transform(ctx, ctx->buffer);
            ctx->buf_len = 0;
        }
    }

    for (int i = 0; i < 8; i++) {
        ctx->buffer[56 + i] = (uint8_t)((total_bits >> ((7 - i) * 8)) & 0xFFU);
    }
    sha256_transform(ctx, ctx->buffer);
    ctx->buf_len = 0;

    for (int i = 0; i < 8; i++) {
        digest[i * 4]     = (uint8_t)((ctx->state[i] >> 24) & 0xFFU);
        digest[i * 4 + 1] = (uint8_t)((ctx->state[i] >> 16) & 0xFFU);
        digest[i * 4 + 2] = (uint8_t)((ctx->state[i] >> 8) & 0xFFU);
        digest[i * 4 + 3] = (uint8_t)(ctx->state[i] & 0xFFU);
    }
}

void ant_sha256_compute(const void *data, size_t len, uint8_t digest[32]) {
    AntSha256Ctx ctx;
    ant_sha256_init(&ctx);
    ant_sha256_update(&ctx, data, len);
    ant_sha256_final(&ctx, digest);
}

bool ant_sha256_file(const wchar_t *file_path, uint8_t digest[32]) {
    if (!file_path || !file_path[0] || !digest) return false;
    HANDLE hFile = CreateFileW(file_path, GENERIC_READ, FILE_SHARE_READ,
                               NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    uint8_t *buf = (uint8_t *)malloc(65536);
    if (!buf) {
        CloseHandle(hFile);
        return false;
    }

    AntSha256Ctx ctx;
    ant_sha256_init(&ctx);
    bool ok = true;
    while (true) {
        DWORD rd = 0;
        if (!ReadFile(hFile, buf, 65536, &rd, NULL)) {
            ok = false;
            break;
        }
        if (rd == 0) break;
        ant_sha256_update(&ctx, buf, rd);
    }

    free(buf);
    CloseHandle(hFile);
    if (!ok) return false;

    ant_sha256_final(&ctx, digest);
    return true;
}

void ant_sha256_to_hex(const uint8_t digest[32], char out_hex[65]) {
    static const char hex_chars[] = "0123456789abcdef";
    if (!digest || !out_hex) return;
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2]     = hex_chars[(digest[i] >> 4) & 0x0F];
        out_hex[i * 2 + 1] = hex_chars[digest[i] & 0x0F];
    }
    out_hex[64] = '\0';
}

static bool is_hex_char(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static char to_lower_ascii(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

bool ant_sha256_is_valid_hex(const char *hex) {
    if (!hex) return false;
    for (int i = 0; i < 64; i++) {
        if (!is_hex_char(hex[i])) return false;
    }
    return hex[64] == '\0';
}

static bool ascii_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (to_lower_ascii(*a) != to_lower_ascii(*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

bool ant_sha256_parse_sums_file(const char *sums_utf8, const wchar_t *target_filename, char out_hex[65]) {
    if (!sums_utf8 || !out_hex) return false;
    out_hex[0] = '\0';

    char target_u8[MAX_PATH * 3] = {0};
    if (target_filename && target_filename[0]) {
        ant_wide_to_utf8(target_filename, target_u8, sizeof(target_u8));
    }

    const char *p = sums_utf8;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
    }

    char fallback_hex[65] = {0};
    int standalone_count = 0;

    while (*p) {
        const char *line_start = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        size_t line_len = (size_t)(p - line_start);
        while (*p == '\r' || *p == '\n') p++;

        /* Trim leading whitespace */
        while (line_len > 0 && (*line_start == ' ' || *line_start == '\t')) {
            line_start++;
            line_len--;
        }
        /* Trim trailing whitespace */
        while (line_len > 0 && (line_start[line_len - 1] == ' ' || line_start[line_len - 1] == '\t')) {
            line_len--;
        }
        if (line_len < 64 || line_start[0] == '#') continue;

        bool valid_hash = true;
        char candidate[65];
        for (int i = 0; i < 64; i++) {
            if (!is_hex_char(line_start[i])) {
                valid_hash = false;
                break;
            }
            candidate[i] = to_lower_ascii(line_start[i]);
        }
        candidate[64] = '\0';
        if (!valid_hash) continue;

        if (line_len == 64) {
            /* Standalone hash (e.g., AntGet.exe.sha256) */
            if (standalone_count == 0) {
                memcpy(fallback_hex, candidate, 65);
            }
            standalone_count++;
            continue;
        }

        if (line_start[64] != ' ' && line_start[64] != '\t') continue;

        const char *fn = line_start + 64;
        const char *line_end = line_start + line_len;
        while (fn < line_end && (*fn == ' ' || *fn == '\t')) fn++;
        if (fn < line_end && *fn == '*') fn++;

        /* Copy basename (strip any leading path like "./" or "build/") */
        const char *base = fn;
        for (const char *q = fn; q < line_end; q++) {
            if (*q == '/' || *q == '\\') base = q + 1;
        }
        size_t base_len = (size_t)(line_end - base);
        if (base_len == 0 || base_len >= sizeof(target_u8)) continue;

        char fname_buf[MAX_PATH * 3];
        memcpy(fname_buf, base, base_len);
        fname_buf[base_len] = '\0';

        if (target_u8[0] && ascii_ieq(fname_buf, target_u8)) {
            memcpy(out_hex, candidate, 65);
            return true;
        }
    }

    if (standalone_count == 1 && fallback_hex[0]) {
        memcpy(out_hex, fallback_hex, 65);
        return true;
    }
    return false;
}
