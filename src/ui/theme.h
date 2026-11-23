#ifndef ANT_THEME_H
#define ANT_THEME_H

#include "common.h"

typedef enum {
    THEME_LIGHT = 0,  /* Classic Windows Native Light NetAnts */
    THEME_DARK  = 1   /* Modern Dark Flat */
} AntThemeMode;

typedef struct {
    COLORREF bg_window;
    COLORREF bg_toolbar;
    COLORREF bg_sidebar;
    COLORREF bg_panel;
    COLORREF bg_surface;
    COLORREF bg_surface_alt;
    COLORREF bg_header;
    COLORREF bg_hover;
    COLORREF bg_selected;

    COLORREF border;
    COLORREF grid_line;

    COLORREF text_primary;
    COLORREF text_secondary;
    COLORREF text_muted;

    COLORREF accent;
    COLORREF accent_hover;
    COLORREF accent_text;

    COLORREF btn_bg;
    COLORREF btn_hover;
    COLORREF btn_pressed;
    COLORREF btn_border;

    COLORREF progress_done;
    COLORREF progress_done_border;
    COLORREF progress_done_hi;
    COLORREF progress_track;
    COLORREF progress_paused;
    COLORREF status_ok;
    COLORREF status_warn;
    COLORREF status_error;

    COLORREF graph_fill;
    COLORREF graph_line;

    COLORREF badge_bg;
    COLORREF badge_text;
    COLORREF badge_active_bg;
    COLORREF badge_active_text;

    COLORREF basket_bg;
    COLORREF basket_border;
    COLORREF basket_hover_bg;
} AntThemeColors;

void ant_theme_init(void);
void ant_theme_shutdown(void);

AntThemeMode ant_theme_get_mode(void);
bool ant_theme_is_dark(void);
void ant_theme_set_mode(AntThemeMode mode);
const AntThemeColors *ant_theme_colors(void);

HBRUSH ant_theme_brush_window(void);
HBRUSH ant_theme_brush_surface(void);
HBRUSH ant_theme_brush_toolbar(void);

/* Enable or disable Windows 10/11 native immersive dark title bar */
void ant_theme_apply_titlebar(HWND hwnd, bool dark);

/* Helper to draw crisp rounded rectangle with border & fill */
void ant_draw_round_rect(HDC hdc, RECT rc, int radius, COLORREF fill, COLORREF border, int border_w);

#endif /* ANT_THEME_H */
