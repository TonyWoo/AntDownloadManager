#include "ui/theme.h"
#include "ui/gfx.h"
#include "core/storage.h"

static AntThemeMode g_theme_mode = THEME_LIGHT;
static HBRUSH g_br_window = NULL;
static HBRUSH g_br_surface = NULL;
static HBRUSH g_br_toolbar = NULL;

static const AntThemeColors g_light_colors = {
    .bg_window           = RGB(240, 242, 246),
    .bg_toolbar          = RGB(245, 247, 250),
    .bg_sidebar          = RGB(246, 248, 251),
    .bg_panel            = RGB(250, 251, 253),
    .bg_surface          = RGB(255, 255, 255),
    .bg_surface_alt      = RGB(248, 250, 252),
    .bg_header           = RGB(238, 241, 246),
    .bg_hover            = RGB(232, 239, 248),
    .bg_selected         = RGB(218, 235, 252),

    .border              = RGB(204, 212, 222),
    .grid_line           = RGB(232, 236, 242),

    .text_primary        = RGB(35, 45, 58),
    .text_secondary      = RGB(90, 102, 118),
    .text_muted          = RGB(136, 146, 160),

    .accent              = RGB(0, 120, 215),
    .accent_hover        = RGB(0, 102, 190),
    .accent_text         = RGB(255, 255, 255),

    .btn_bg              = RGB(255, 255, 255),
    .btn_hover           = RGB(236, 243, 251),
    .btn_pressed         = RGB(220, 232, 246),
    .btn_border          = RGB(196, 206, 218),

    .progress_done       = RGB(46, 184, 92),
    .progress_done_border= RGB(32, 142, 69),
    .progress_done_hi    = RGB(96, 216, 134),
    .progress_track      = RGB(233, 237, 242),
    .progress_paused     = RGB(145, 162, 180),
    .status_ok           = RGB(24, 136, 64),
    .status_warn         = RGB(200, 115, 0),
    .status_error        = RGB(212, 46, 46),

    .graph_fill          = RGB(210, 236, 220),
    .graph_line          = RGB(34, 165, 82),

    .badge_bg            = RGB(226, 232, 240),
    .badge_text          = RGB(68, 80, 96),
    .badge_active_bg     = RGB(0, 120, 215),
    .badge_active_text   = RGB(255, 255, 255),

    .basket_bg           = RGB(246, 248, 251),
    .basket_border       = RGB(155, 168, 184),
    .basket_hover_bg     = RGB(232, 245, 255)
};

static const AntThemeColors g_dark_colors = {
    .bg_window           = RGB(17, 20, 27),    /* #11141B */
    .bg_toolbar          = RGB(20, 24, 33),    /* #141821 */
    .bg_sidebar          = RGB(18, 22, 30),    /* #12161E */
    .bg_panel            = RGB(24, 29, 39),    /* #181D27 */
    .bg_surface          = RGB(24, 29, 39),    /* #181D27 */
    .bg_surface_alt      = RGB(29, 36, 49),    /* #1D2431 */
    .bg_header           = RGB(21, 26, 36),    /* #151A24 */
    .bg_hover            = RGB(33, 41, 56),    /* #212938 */
    .bg_selected         = RGB(28, 48, 71),    /* #1C3047 */

    .border              = RGB(40, 49, 66),    /* #283142 */
    .grid_line           = RGB(34, 42, 56),    /* #222A38 */

    .text_primary        = RGB(229, 236, 246), /* #E5ECF6 */
    .text_secondary      = RGB(144, 160, 184), /* #90A0B8 */
    .text_muted          = RGB(100, 116, 139), /* #64748B */

    .accent              = RGB(56, 189, 248),  /* #38BDF8 */
    .accent_hover        = RGB(96, 205, 252),  /* #60CDFC */
    .accent_text         = RGB(12, 18, 28),

    .btn_bg              = RGB(28, 35, 48),    /* #1C2330 */
    .btn_hover           = RGB(39, 48, 66),    /* #273042 */
    .btn_pressed         = RGB(24, 30, 42),
    .btn_border          = RGB(48, 60, 82),    /* #303C52 */

    .progress_done       = RGB(34, 197, 94),   /* #22C55E */
    .progress_done_border= RGB(22, 163, 74),   /* #16A34A */
    .progress_done_hi    = RGB(74, 222, 128),  /* #4ADE80 */
    .progress_track      = RGB(34, 42, 56),    /* #222A38 */
    .progress_paused     = RGB(82, 98, 122),
    .status_ok           = RGB(52, 211, 153),
    .status_warn         = RGB(251, 191, 36),
    .status_error        = RGB(248, 113, 113),

    .graph_fill          = RGB(20, 62, 46),
    .graph_line          = RGB(34, 197, 94),

    .badge_bg            = RGB(35, 44, 61),
    .badge_text          = RGB(168, 184, 206),
    .badge_active_bg     = RGB(56, 189, 248),
    .badge_active_text   = RGB(12, 18, 28),

    .basket_bg           = RGB(22, 27, 37),
    .basket_border       = RGB(56, 189, 248),
    .basket_hover_bg     = RGB(26, 44, 66)
};

static void rebuild_brushes(void) {
    if (g_br_window) DeleteObject(g_br_window);
    if (g_br_surface) DeleteObject(g_br_surface);
    if (g_br_toolbar) DeleteObject(g_br_toolbar);

    const AntThemeColors *c = ant_theme_colors();
    g_br_window = CreateSolidBrush(c->bg_window);
    g_br_surface = CreateSolidBrush(c->bg_surface);
    g_br_toolbar = CreateSolidBrush(c->bg_toolbar);
}

static void get_settings_path(wchar_t *out, size_t cap) {
    wchar_t dir[MAX_PATH];
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    swprintf(out, cap, L"%ls\\settings.ini", dir);
}

void ant_theme_init(void) {
    wchar_t ini[MAX_PATH];
    get_settings_path(ini, MAX_PATH);
    UINT saved = GetPrivateProfileIntW(L"UI", L"ThemeMode", (INT)THEME_LIGHT, ini);
    g_theme_mode = (saved == (UINT)THEME_DARK) ? THEME_DARK : THEME_LIGHT;
    rebuild_brushes();
}

void ant_theme_shutdown(void) {
    if (g_br_window) { DeleteObject(g_br_window); g_br_window = NULL; }
    if (g_br_surface) { DeleteObject(g_br_surface); g_br_surface = NULL; }
    if (g_br_toolbar) { DeleteObject(g_br_toolbar); g_br_toolbar = NULL; }
}

AntThemeMode ant_theme_get_mode(void) {
    return g_theme_mode;
}

bool ant_theme_is_dark(void) {
    return g_theme_mode == THEME_DARK;
}

void ant_theme_set_mode(AntThemeMode mode) {
    g_theme_mode = (mode == THEME_DARK) ? THEME_DARK : THEME_LIGHT;
    rebuild_brushes();

    wchar_t ini[MAX_PATH];
    get_settings_path(ini, MAX_PATH);
    WritePrivateProfileStringW(L"UI", L"ThemeMode",
                               (g_theme_mode == THEME_DARK) ? L"1" : L"0", ini);
}

const AntThemeColors *ant_theme_colors(void) {
    return (g_theme_mode == THEME_DARK) ? &g_dark_colors : &g_light_colors;
}

HBRUSH ant_theme_brush_window(void) {
    if (!g_br_window) rebuild_brushes();
    return g_br_window;
}

HBRUSH ant_theme_brush_surface(void) {
    if (!g_br_surface) rebuild_brushes();
    return g_br_surface;
}

HBRUSH ant_theme_brush_toolbar(void) {
    if (!g_br_toolbar) rebuild_brushes();
    return g_br_toolbar;
}

void ant_theme_apply_titlebar(HWND hwnd, bool dark) {
    if (!hwnd || !IsWindow(hwnd)) return;
    HMODULE hDwm = LoadLibraryW(L"dwmapi.dll");
    if (!hDwm) return;

    typedef HRESULT (WINAPI *PFN_DwmSetWindowAttribute)(HWND, DWORD, LPCVOID, DWORD);
    PFN_DwmSetWindowAttribute pfn = (PFN_DwmSetWindowAttribute)(void *)GetProcAddress(hDwm, "DwmSetWindowAttribute");
    if (pfn) {
        BOOL val = dark ? TRUE : FALSE;
        /* 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win10 20H1+/Win11), 19 = older Win10 1903/1909 */
        if (FAILED(pfn(hwnd, 20, &val, sizeof(val)))) {
            pfn(hwnd, 19, &val, sizeof(val));
        }
        /* Optional Win11 caption color tint matching dark/light theme */
        if (dark) {
            COLORREF cap = RGB(17, 20, 27);
            pfn(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &cap, sizeof(cap));
        } else {
            COLORREF def = 0xFFFFFFFFU; /* DWMWA_COLOR_DEFAULT */
            pfn(hwnd, 35, &def, sizeof(def));
        }
    }
    FreeLibrary(hDwm);
}

void ant_draw_round_rect(HDC hdc, RECT rc, int radius, COLORREF fill, COLORREF border, int border_w) {
    ant_gfx_round_rect(hdc, rc, (float)radius, fill, border, (float)border_w);
}
