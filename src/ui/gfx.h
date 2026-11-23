#ifndef ANT_GFX_H
#define ANT_GFX_H

#include "common.h"

/* Pure C wrapper around Windows native GDI+ Flat API for silky-smooth anti-aliased UI */
bool ant_gfx_init(void);
void ant_gfx_shutdown(void);

static inline uint32_t ant_argb(uint8_t a, COLORREF rgb) {
    return ((uint32_t)a << 24) |
           ((uint32_t)GetRValue(rgb) << 16) |
           ((uint32_t)GetGValue(rgb) << 8) |
           ((uint32_t)GetBValue(rgb));
}

void ant_gfx_round_rect(HDC hdc, RECT rc, float radius, COLORREF fill, COLORREF border, float border_w);
void ant_gfx_round_rect_alpha(HDC hdc, RECT rc, float radius, uint32_t argb_fill, uint32_t argb_border, float border_w);
void ant_gfx_draw_circle(HDC hdc, float cx, float cy, float radius, COLORREF col, float stroke_w);
void ant_gfx_fill_circle(HDC hdc, float cx, float cy, float radius, COLORREF col);
void ant_gfx_draw_line(HDC hdc, float x1, float y1, float x2, float y2, COLORREF col, float stroke_w);
void ant_gfx_fill_triangle(HDC hdc, float x1, float y1, float x2, float y2, float x3, float y3, COLORREF col);
void ant_gfx_draw_speed_area(HDC hdc, const POINT *pts, int count, int top_y, int bottom_y,
                             uint32_t top_argb, uint32_t bot_argb, COLORREF line_col, float line_w);

#endif /* ANT_GFX_H */
