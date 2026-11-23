#include "util/crc32.h"

static uint32_t g_crc_table[256];
static int g_crc_ready = 0;

static void crc32_init_table(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++) {
            c = (c & 1) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
        }
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

uint32_t ant_crc32_update(uint32_t crc, const void *data, size_t len) {
    if (!g_crc_ready) {
        crc32_init_table();
    }
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = ~crc;
    for (size_t i = 0; i < len; i++) {
        c = g_crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return ~c;
}

uint32_t ant_crc32(const void *data, size_t len) {
    return ant_crc32_update(0, data, len);
}
