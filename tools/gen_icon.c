#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static void set_px(uint8_t *rgba, int size, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || x >= size || y < 0 || y >= size) return;
    int idx = (y * size + x) * 4;
    rgba[idx + 0] = b;
    rgba[idx + 1] = g;
    rgba[idx + 2] = r;
    rgba[idx + 3] = a;
}

static void fill_circle(uint8_t *rgba, int size, double cx, double cy, double rad,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    double r2 = rad * rad;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            double dx = (x + 0.5) - cx;
            double dy = (y + 0.5) - cy;
            if (dx * dx + dy * dy <= r2) {
                set_px(rgba, size, x, y, r, g, b, a);
            }
        }
    }
}

static void draw_line(uint8_t *rgba, int size, double x0, double y0, double x1, double y1,
                      uint8_t r, uint8_t g, uint8_t b, double thick) {
    double dx = x1 - x0, dy = y1 - y0;
    int steps = (int)(fmax(fabs(dx), fabs(dy)) * 3.0) + 1;
    for (int i = 0; i <= steps; i++) {
        double t = (double)i / (double)steps;
        fill_circle(rgba, size, x0 + dx * t, y0 + dy * t, thick * 0.55, r, g, b, 255);
    }
}

static uint8_t *build_bmp_icon(int size, uint32_t *out_len) {
    uint8_t *rgba = (uint8_t *)calloc((size_t)(size * size * 4), 1);
    double s = (double)size / 32.0;

    /* Classic emblem badge */
    fill_circle(rgba, size, 16 * s, 16 * s, 15.0 * s, 40, 128, 185, 255);
    fill_circle(rgba, size, 16 * s, 16 * s, 13.6 * s, 240, 248, 255, 255);

    /* Legs & antennae */
    double tl = fmax(1.0, 1.3 * s);
    draw_line(rgba, size, 11 * s, 11 * s, 7 * s, 6 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 14 * s, 10 * s, 13 * s, 5 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 15 * s, 16 * s, 9 * s, 15 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 16 * s, 18 * s, 9 * s, 21 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 17 * s, 20 * s, 11 * s, 26 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 17 * s, 15 * s, 24 * s, 12 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 18 * s, 17 * s, 26 * s, 18 * s, 28, 42, 62, tl);
    draw_line(rgba, size, 19 * s, 19 * s, 25 * s, 25 * s, 28, 42, 62, tl);

    /* Classic red-orange Ant body */
    fill_circle(rgba, size, 12.0 * s, 12.2 * s, 3.2 * s, 214, 52, 46, 255);
    fill_circle(rgba, size, 16.2 * s, 16.5 * s, 3.0 * s, 196, 40, 38, 255);
    fill_circle(rgba, size, 21.0 * s, 21.6 * s, 4.4 * s, 224, 62, 52, 255);
    fill_circle(rgba, size, 19.8 * s, 20.2 * s, 1.3 * s, 255, 160, 145, 255);
    fill_circle(rgba, size, 11.2 * s, 11.4 * s, 0.9 * s, 255, 255, 255, 255);

    /* Green data block carried by the ant */
    int bx0 = (int)(17 * s), by0 = (int)(7 * s);
    int bx1 = (int)(24 * s), by1 = (int)(13 * s);
    for (int y = by0; y <= by1; y++) {
        for (int x = bx0; x <= bx1; x++) {
            if (x == bx0 || x == bx1 || y == by0 || y == by1)
                set_px(rgba, size, x, y, 24, 130, 60, 255);
            else
                set_px(rgba, size, x, y, 46, 196, 98, 255);
        }
    }

    uint32_t xor_size = (uint32_t)(size * size * 4);
    uint32_t and_stride = (uint32_t)(((size + 31) / 32) * 4);
    uint32_t and_size = and_stride * (uint32_t)size;
    uint32_t total = 40 + xor_size + and_size;
    uint8_t *buf = (uint8_t *)calloc(total, 1);

    /* BITMAPINFOHEADER */
    uint32_t *u32 = (uint32_t *)buf;
    uint16_t *u16 = (uint16_t *)buf;
    u32[0] = 40;
    u32[1] = (uint32_t)size;
    u32[2] = (uint32_t)(size * 2);
    u16[6] = 1;
    u16[7] = 32;
    u32[4] = 0;
    u32[5] = xor_size;

    uint8_t *dst = buf + 40;
    for (int y = size - 1; y >= 0; y--) {
        memcpy(dst, rgba + (y * size * 4), (size_t)(size * 4));
        dst += size * 4;
    }

    free(rgba);
    *out_len = total;
    return buf;
}

int main(void) {
    uint32_t len16 = 0, len32 = 0;
    uint8_t *img16 = build_bmp_icon(16, &len16);
    uint8_t *img32 = build_bmp_icon(32, &len32);

    FILE *f = fopen("res\\ant.ico", "wb");
    if (!f) {
        perror("fopen res\\ant.ico");
        return 1;
    }

    uint16_t hdr[3] = { 0, 1, 2 };
    fwrite(hdr, sizeof(hdr), 1, f);

    uint32_t off16 = 6 + 16 * 2;
    uint32_t off32 = off16 + len16;

    #pragma pack(push, 1)
    struct {
        uint8_t w, h, cols, res;
        uint16_t planes, bpp;
        uint32_t bytes, offset;
    } e16 = { 16, 16, 0, 0, 1, 32, len16, off16 },
      e32 = { 32, 32, 0, 0, 1, 32, len32, off32 };
    #pragma pack(pop)

    fwrite(&e16, sizeof(e16), 1, f);
    fwrite(&e32, sizeof(e32), 1, f);
    fwrite(img16, len16, 1, f);
    fwrite(img32, len32, 1, f);
    fclose(f);

    free(img16);
    free(img32);
    printf("Generated res\\ant.ico (%u bytes)\n", off32 + len32);
    return 0;
}
