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
void ant_gfx_gradient_round_rect(HDC hdc, RECT rc, float radius,
                                 uint32_t argb_start, uint32_t argb_end, bool horizontal,
                                 uint32_t argb_border, float border_w);
void ant_gfx_fill_radial_glow(HDC hdc, float cx, float cy, float rx, float ry,
                              uint32_t center_argb, uint32_t edge_argb);

void ant_gfx_draw_circle(HDC hdc, float cx, float cy, float radius, COLORREF col, float stroke_w);
void ant_gfx_fill_circle(HDC hdc, float cx, float cy, float radius, COLORREF col);
void ant_gfx_fill_circle_alpha(HDC hdc, float cx, float cy, float radius, uint32_t argb);
void ant_gfx_draw_line(HDC hdc, float x1, float y1, float x2, float y2, COLORREF col, float stroke_w);
void ant_gfx_draw_line_alpha(HDC hdc, float x1, float y1, float x2, float y2, uint32_t argb, float stroke_w);
void ant_gfx_fill_triangle(HDC hdc, float x1, float y1, float x2, float y2, float x3, float y3, COLORREF col);
void ant_gfx_draw_speed_area(HDC hdc, const POINT *pts, int count, int top_y, int bottom_y,
                             uint32_t top_argb, uint32_t bot_argb, COLORREF line_col, float line_w);

/* High-craft toolbar vector icons & custom controls */
void ant_gfx_draw_moon_icon(HDC hdc, float cx, float cy, float radius, COLORREF col);
void ant_gfx_draw_sun_icon(HDC hdc, float cx, float cy, float radius, COLORREF col);
void ant_gfx_draw_menu_icon(HDC hdc, float cx, float cy, COLORREF col);
void ant_gfx_draw_checkbox(HDC hdc, RECT rc, const wchar_t *label, bool checked, bool hover, HFONT hFont);

/* High-res embedded PNG app logo (bicubic anti-aliased at any size) */
bool ant_gfx_draw_app_logo(HDC hdc, float x, float y, float w, float h);

/* Anti-aliased GDI+ text rendering (alpha-safe for UpdateLayeredWindow DIBs) */
/* h_align / v_align: 0=near(left/top), 1=center, 2=far(right/bottom) */
void ant_gfx_draw_text(HDC hdc, const wchar_t *text, RECT rc,
                       const wchar_t *font_name, float font_px, bool bold,
                       uint32_t argb_color, int h_align, int v_align);

#endif /* ANT_GFX_H */
