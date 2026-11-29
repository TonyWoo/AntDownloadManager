#include "ui/main_window.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "ui/sidebar_ctrl.h"
#include "app.h"
#include "resource.h"
#include "core/engine.h"
#include "core/storage.h"
#include "core/updater.h"
#include "ui/task_list.h"
#include "ui/block_map_ctrl.h"
#include "ui/thread_view_ctrl.h"
#include "ui/speed_graph_ctrl.h"
#include "ui/log_panel.h"
#include "ui/new_task_dlg.h"
#include "ui/settings_dlg.h"
#include "ui/cookie_guide_dlg.h"
#include "ui/about_dlg.h"
#include "ui/update_dlg.h"
#include "ui/tray_icon.h"
#include "ui/drop_basket.h"
#include "util/url_parser.h"
#include "util/media_detect.h"
#include "util/i18n.h"

#define TIMER_UI_REFRESH      101
#define TIMER_CLIPBOARD_CHECK 102
#define TIMER_AUTO_UPDATE     103
#define TOOLBAR_H        48
#define LEFT_SIDEBAR_W   178
#define SPLITTER_H       8
#define TABBAR_H         34
#define STATUSBAR_H      28
#define TB_BTN_COUNT     9

typedef struct {
    int id;
    AntStrId label_id;
    int width_zh;
    int width_en;
    bool is_primary;
    bool right_align;
    bool icon_only;
} ToolbarBtnDef;

static const ToolbarBtnDef g_tb_btns[TB_BTN_COUNT] = {
    { IDM_FILE_NEW,          STR_TB_NEW,       100, 104, true,  false, false },
    { IDM_TASK_START,        STR_TB_START,      66,  74, false, false, false },
    { IDM_TASK_PAUSE,        STR_TB_PAUSE,      66,  78, false, false, false },
    { IDM_TASK_PAUSE_ALL,    STR_TB_PAUSE_ALL,  84,  96, false, false, false },
    { IDM_TASK_DELETE,       STR_TB_DELETE,     66,  80, false, false, false },
    { IDM_TASK_OPEN_DIR,     STR_TB_OPEN_DIR,   84, 108, false, false, false },
    { IDM_VIEW_BASKET,       STR_TB_BASKET,     76,  82, false, false, false },
    { IDM_VIEW_THEME_TOGGLE, STR_COUNT,         34,  34, false, true,  true  },
    { IDM_VIEW_MENU_POPUP,   STR_COUNT,         34,  34, false, true,  true  }
};

static bool is_selected_task_recording(void) {
    AntTaskSnapshot snap;
    return (g_app.selected_task_id > 0) &&
           ant_tm_snapshot_task(&g_app.tm, g_app.selected_task_id, &snap) &&
           snap.status == TASK_RECORDING;
}

static int tb_btn_width(const ToolbarBtnDef *def) {
    if (!def) return 66;
    if (def->id == IDM_TASK_PAUSE && is_selected_task_recording()) {
        return (ant_i18n_get_lang() == ANT_LANG_EN_US) ? 108 : 102;
    }
    return (ant_i18n_get_lang() == ANT_LANG_EN_US) ? def->width_en : def->width_zh;
}

static const wchar_t *tb_btn_label(const ToolbarBtnDef *def) {
    if (!def || def->icon_only || def->label_id == STR_COUNT) return L"";
    if (def->id == IDM_TASK_PAUSE && is_selected_task_recording()) {
        return ant_tr(STR_TB_STOP_SAVE);
    }
    return ant_tr(def->label_id);
}

static const wchar_t *tb_btn_tooltip(int cmd_id) {
    switch (cmd_id) {
        case IDM_FILE_NEW:          return ant_tr(STR_TIP_NEW);
        case IDM_TASK_START:        return ant_tr(STR_TIP_START);
        case IDM_TASK_PAUSE:        return is_selected_task_recording() ? ant_tr(STR_TIP_STOP_SAVE) : ant_tr(STR_TIP_PAUSE);
        case IDM_TASK_PAUSE_ALL:    return ant_tr(STR_TIP_PAUSE_ALL);
        case IDM_TASK_DELETE:       return ant_tr(STR_TIP_DELETE);
        case IDM_TASK_OPEN_DIR:     return ant_tr(STR_TIP_OPEN_DIR);
        case IDM_VIEW_BASKET:       return ant_tr(STR_TIP_BASKET);
        case IDM_VIEW_THEME_TOGGLE: return ant_theme_is_dark() ? ant_tr(STR_TIP_THEME_TO_LIGHT) : ant_tr(STR_TIP_THEME_TO_DARK);
        case IDM_VIEW_MENU_POPUP:   return ant_tr(STR_TIP_MENU);
        default:                    return NULL;
    }
}

typedef struct {
    HWND hwndBtns[TB_BTN_COUNT];
    HWND hwndTooltip;
    HWND hwndSidebar;
    HWND hwndTaskList;
    HWND hwndBlockMap;
    HWND hwndThreadView;
    HWND hwndSpeedGraph;
    HWND hwndLogPanel;

    int active_tab;
    int hover_tab;
    bool tracking_mouse;
    RECT tab_rects[4];
    RECT tabbar_rc;
    RECT status_rc;

    double split_ratio;
    bool dragging_split;
    int split_y;
    int tick_counter;

    bool clipboard_listener_ok;
    bool modal_open;
    DWORD last_clip_seq;
    DWORD last_clip_tick;
    wchar_t last_clip_url[ANT_MAX_URL];
    wchar_t ignore_clip_url[ANT_MAX_URL];

    wchar_t sb_text[4][128];
} MainWinState;

static void draw_toolbar_icon(HDC hdc, int cmd_id, int cx, int cy, COLORREF col) {
    float x = (float)cx;
    float y = (float)cy;
    switch (cmd_id) {
        case IDM_TASK_START:
            ant_gfx_fill_triangle(hdc, x - 3.5f, y - 5.0f, x + 5.0f, y, x - 3.5f, y + 5.0f, col);
            break;
        case IDM_TASK_PAUSE:
            if (is_selected_task_recording()) {
                RECT sq = { cx - 4, cy - 4, cx + 5, cy + 5 };
                ant_gfx_round_rect(hdc, sq, 1.5f, col, col, 0.0f);
            } else {
                ant_gfx_draw_line(hdc, x - 2.5f, y - 4.8f, x - 2.5f, y + 4.8f, col, 2.0f);
                ant_gfx_draw_line(hdc, x + 2.5f, y - 4.8f, x + 2.5f, y + 4.8f, col, 2.0f);
            }
            break;
        case IDM_TASK_PAUSE_ALL:
            ant_gfx_draw_circle(hdc, x, y, 6.2f, col, 1.4f);
            ant_gfx_draw_line(hdc, x - 2.0f, y - 2.8f, x - 2.0f, y + 2.8f, col, 1.6f);
            ant_gfx_draw_line(hdc, x + 2.0f, y - 2.8f, x + 2.0f, y + 2.8f, col, 1.6f);
            break;
        case IDM_TASK_DELETE:
            ant_gfx_draw_line(hdc, x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, col, 1.7f);
            ant_gfx_draw_line(hdc, x + 4.5f, y - 4.5f, x - 4.5f, y + 4.5f, col, 1.7f);
            break;
        case IDM_TASK_OPEN_DIR:
            ant_gfx_draw_line(hdc, x - 6.0f, y - 4.2f, x - 1.5f, y - 4.2f, col, 1.5f);
            ant_gfx_draw_line(hdc, x - 1.5f, y - 4.2f, x + 0.5f, y - 2.2f, col, 1.5f);
            ant_gfx_draw_line(hdc, x + 0.5f, y - 2.2f, x + 6.0f, y - 2.2f, col, 1.5f);
            ant_gfx_draw_line(hdc, x + 6.0f, y - 2.2f, x + 6.0f, y + 4.5f, col, 1.5f);
            ant_gfx_draw_line(hdc, x + 6.0f, y + 4.5f, x - 6.0f, y + 4.5f, col, 1.5f);
            ant_gfx_draw_line(hdc, x - 6.0f, y + 4.5f, x - 6.0f, y - 4.2f, col, 1.5f);
            break;
        case IDM_VIEW_BASKET: {
            RECT bx = { cx - 6, cy - 3, cx + 6, cy + 5 };
            ant_gfx_round_rect_alpha(hdc, bx, 2.0f, 0, ant_argb(255, col), 1.5f);
            ant_gfx_draw_line(hdc, x - 3.0f, y - 3.0f, x, y - 6.2f, col, 1.5f);
            ant_gfx_draw_line(hdc, x, y - 6.2f, x + 3.0f, y - 3.0f, col, 1.5f);
            break;
        }
        case IDM_VIEW_THEME_TOGGLE:
            if (ant_theme_is_dark()) {
                ant_gfx_draw_sun_icon(hdc, x, y, 6.4f, col);
            } else {
                ant_gfx_draw_moon_icon(hdc, x, y, 6.4f, col);
            }
            break;
        case IDM_VIEW_MENU_POPUP:
            ant_gfx_draw_menu_icon(hdc, x, y, col);
            break;
    }
}

static void draw_owner_toolbar_button(DRAWITEMSTRUCT *dis) {
    const AntThemeColors *c = ant_theme_colors();
    bool dark = ant_theme_is_dark();
    int id = (int)dis->CtlID;
    const ToolbarBtnDef *def = NULL;
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (g_tb_btns[i].id == id) { def = &g_tb_btns[i]; break; }
    }
    bool primary = (def && def->is_primary);
    bool icon_only = (def && def->icon_only);
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    POINT pt;
    GetCursorPos(&pt);
    ScreenToClient(dis->hwndItem, &pt);
    bool hover = PtInRect(&dis->rcItem, pt) != FALSE;

    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    HBRUSH parBr = CreateSolidBrush(c->bg_toolbar);
    FillRect(hdc, &rc, parBr);
    DeleteObject(parBr);

    bool is_rec_stop = (id == IDM_TASK_PAUSE && is_selected_task_recording());
    COLORREF bg, bd, fg;
    float bw = 1.0f;
    if (is_rec_stop) {
        bg = pressed ? RGB(190, 38, 49) : (hover ? RGB(208, 44, 56) : RGB(224, 52, 65));
        bd = bg;
        fg = RGB(255, 255, 255);
        bw = 0.0f;
    } else if (primary) {
        bg = pressed ? c->accent_hover : (hover ? c->accent_hover : c->accent);
        bd = bg;
        fg = c->accent_text;
        bw = 0.0f;
    } else if (icon_only) {
        bg = pressed ? c->btn_pressed : (hover ? c->btn_hover : c->bg_toolbar);
        bd = (hover || pressed) ? c->btn_border : c->bg_toolbar;
        bw = (hover || pressed) ? 1.0f : 0.0f;
        fg = (hover || pressed) ? c->accent : c->text_primary;
    } else {
        bg = pressed ? c->btn_pressed : (hover ? c->btn_hover : (dark ? c->bg_toolbar : c->btn_bg));
        bd = (hover || !dark) ? c->btn_border : c->bg_toolbar;
        bw = (hover || !dark) ? 1.0f : 0.0f;
        fg = (id == IDM_VIEW_BASKET && g_app.basket_visible) ? c->accent : c->text_primary;
    }

    float radius = icon_only ? (dark ? 7.0f : 5.0f) : (dark ? 6.0f : 3.5f);
    ant_gfx_round_rect(hdc, rc, radius, bg, bd, bw);

    if (icon_only) {
        draw_toolbar_icon(hdc, id, (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2, fg);
        return;
    }

    const wchar_t *label = tb_btn_label(def);
    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ of = SelectObject(hdc, primary ? g_app.hFontBold : g_app.hFontUI);
    SetTextColor(hdc, fg);

    if (!primary) {
        draw_toolbar_icon(hdc, id, rc.left + 15, (rc.top + rc.bottom) / 2, fg);
        RECT tr = { rc.left + 25, rc.top, rc.right - 6, rc.bottom };
        DrawTextW(hdc, label, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        DrawTextW(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(hdc, of);
}

static LRESULT CALLBACK tb_btn_hover_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    (void)uIdSubclass;
    (void)dwRefData;
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&tme);
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static void update_all_tooltips(MainWinState *st) {
    if (!st || !st->hwndTooltip) return;
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (!st->hwndBtns[i]) continue;
        const wchar_t *tip = tb_btn_tooltip(g_tb_btns[i].id);
        if (!tip) continue;
        TTTOOLINFOW ti;
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = sizeof(ti);
        ti.hwnd = GetParent(st->hwndBtns[i]);
        ti.uFlags = TTF_IDISHWND;
        ti.uId = (UINT_PTR)st->hwndBtns[i];
        ti.lpszText = (LPWSTR)tip;
        SendMessageW(st->hwndTooltip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
    }
}

static void init_toolbar_tooltips(HWND hwnd, MainWinState *st) {
    st->hwndTooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                                      WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                      CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                      hwnd, NULL, g_app.hInstance, NULL);
    if (!st->hwndTooltip) return;

    SendMessageW(st->hwndTooltip, TTM_SETMAXTIPWIDTH, 0, 260);
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (!st->hwndBtns[i]) continue;
        const wchar_t *tip = tb_btn_tooltip(g_tb_btns[i].id);
        if (!tip) continue;
        TTTOOLINFOW ti;
        memset(&ti, 0, sizeof(ti));
        ti.cbSize = sizeof(ti);
        ti.hwnd = hwnd;
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.uId = (UINT_PTR)st->hwndBtns[i];
        ti.lpszText = (LPWSTR)tip;
        SendMessageW(st->hwndTooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
}

static void show_app_popup_menu(HWND hwnd, HWND hwndBtn) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AntTaskSnapshot sel_snap;
    bool has_sel = (g_app.selected_task_id > 0) && ant_tm_snapshot_task(&g_app.tm, g_app.selected_task_id, &sel_snap);
    bool recording = has_sel && (sel_snap.status == TASK_RECORDING);
    bool running = has_sel && (sel_snap.status == TASK_DOWNLOADING || sel_snap.status == TASK_PROBING || sel_snap.status == TASK_QUEUED || recording);
    bool done = has_sel && (sel_snap.status == TASK_COMPLETED);

    AppendMenuW(hMenu, MF_STRING, IDM_FILE_NEW, ant_tr(STR_MENU_NEW_TASK_ACCEL));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    HMENU hCurTask = CreatePopupMenu();
    if (recording) {
        AppendMenuW(hCurTask, MF_STRING, IDM_TASK_STOP_SAVE, ant_tr(STR_MENU_STOP_SAVE));
    }
    AppendMenuW(hCurTask, MF_STRING | ((!has_sel || running || done) ? MF_GRAYED : 0),
                IDM_TASK_START, ant_tr(STR_MENU_START_RESUME));
    AppendMenuW(hCurTask, MF_STRING | ((!has_sel || !running || recording) ? MF_GRAYED : 0),
                IDM_TASK_PAUSE, ant_tr(STR_MENU_PAUSE));
    AppendMenuW(hCurTask, MF_STRING | (!has_sel ? MF_GRAYED : 0),
                IDM_TASK_RESTART, ant_tr(STR_MENU_RESTART));
    AppendMenuW(hCurTask, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hCurTask, MF_STRING | (!done ? MF_GRAYED : 0),
                IDM_TASK_OPEN_FILE, ant_tr(STR_MENU_OPEN_DONE_FILE));
    AppendMenuW(hCurTask, MF_STRING | (!has_sel ? MF_GRAYED : 0),
                IDM_TASK_OPEN_DIR, ant_tr(STR_MENU_OPEN_FOLDER));
    AppendMenuW(hCurTask, MF_STRING | (!has_sel ? MF_GRAYED : 0),
                IDM_TASK_COPY_URL, ant_tr(STR_MENU_COPY_URL));
    AppendMenuW(hCurTask, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hCurTask, MF_STRING | (!has_sel ? MF_GRAYED : 0),
                IDM_TASK_DELETE, ant_tr(STR_MENU_REMOVE_TASK_ACCEL));
    AppendMenuW(hCurTask, MF_STRING | (!has_sel ? MF_GRAYED : 0),
                IDM_TASK_DELETE_FILE, ant_tr(STR_MENU_DELETE_WITH_FILE));
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hCurTask, ant_tr(STR_MENU_CUR_TASK));

    AppendMenuW(hMenu, MF_STRING, IDM_TASK_START_ALL, ant_tr(STR_MENU_START_ALL));
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_PAUSE_ALL, ant_tr(STR_MENU_PAUSE_ALL));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

    HMENU hView = CreatePopupMenu();
    bool dark = ant_theme_is_dark();
    AppendMenuW(hView, MF_STRING | (!dark ? MF_CHECKED : 0), IDM_VIEW_THEME_LIGHT, ant_tr(STR_MENU_THEME_LIGHT));
    AppendMenuW(hView, MF_STRING | (dark ? MF_CHECKED : 0),  IDM_VIEW_THEME_DARK,  ant_tr(STR_MENU_THEME_DARK));
    AppendMenuW(hView, MF_STRING, IDM_VIEW_THEME_TOGGLE, ant_tr(STR_MENU_THEME_TOGGLE_ACCEL));
    AppendMenuW(hView, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hView, MF_STRING | (g_app.basket_visible ? MF_CHECKED : 0), IDM_VIEW_BASKET, ant_tr(STR_MENU_SHOW_BASKET));
    AppendMenuW(hView, MF_STRING | (g_app.basket_topmost ? MF_CHECKED : 0), IDM_VIEW_TOPMOST_BASKET, ant_tr(STR_MENU_BASKET_TOPMOST));
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hView, ant_tr(STR_MENU_VIEW_THEME));

    HMENU hLang = CreatePopupMenu();
    AntLang cur_lang = ant_i18n_get_lang();
    AppendMenuW(hLang, MF_STRING | (cur_lang == ANT_LANG_ZH_CN ? MF_CHECKED : 0), IDM_VIEW_LANG_ZH, ant_tr(STR_MENU_LANG_ZH));
    AppendMenuW(hLang, MF_STRING | (cur_lang == ANT_LANG_EN_US ? MF_CHECKED : 0), IDM_VIEW_LANG_EN, ant_tr(STR_MENU_LANG_EN));
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hLang, ant_tr(STR_MENU_LANGUAGE));

    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (g_app.clipboard_monitor ? MF_CHECKED : 0),
                IDM_TOOLS_CLIPBOARD_MONITOR, ant_tr(STR_MENU_CLIPBOARD_MONITOR));
    AppendMenuW(hMenu, MF_STRING, IDM_TOOLS_COOKIE_GUIDE, ant_tr(STR_MENU_COOKIE_GUIDE));
    AppendMenuW(hMenu, MF_STRING, IDM_TOOLS_SETTINGS, ant_tr(STR_MENU_SETTINGS_ACCEL));

    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_HELP_CHECK_UPDATE, ant_tr(STR_MENU_CHECK_UPDATE));
    AppendMenuW(hMenu, MF_STRING, IDM_HELP_ABOUT, ant_tr(STR_MENU_ABOUT));
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_EXIT, ant_tr(STR_MENU_EXIT));

    RECT br;
    GetWindowRect(hwndBtn, &br);
    TrackPopupMenu(hMenu, TPM_RIGHTALIGN | TPM_TOPALIGN, br.right, br.bottom + 2, 0, hwnd, NULL);
    DestroyMenu(hMenu);
}

static void update_sidebar_counts(MainWinState *st) {
    AntGlobalStats gs;
    ant_tm_get_global_stats(&g_app.tm, &gs);
    ant_sidebar_set_counts(st->hwndSidebar, gs.total_count, gs.downloading_count,
                           gs.paused_count, gs.completed_count, gs.error_count);
}

static void switch_detail_tab(HWND hwnd, MainWinState *st, int tab_idx) {
    if (tab_idx < 0 || tab_idx > 3) return;
    st->active_tab = tab_idx;
    ShowWindow(st->hwndBlockMap,   tab_idx == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndThreadView, tab_idx == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndSpeedGraph, tab_idx == 2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndLogPanel,   tab_idx == 3 ? SW_SHOW : SW_HIDE);

    if (tab_idx == 3) ant_log_panel_refresh(st->hwndLogPanel, g_app.selected_task_id, true);
    InvalidateRect(hwnd, &st->tabbar_rc, FALSE);
}

static void layout_main_window(HWND hwnd, MainWinState *st);
static void refresh_all_views(HWND hwnd, MainWinState *st, bool force_log);

static void apply_theme_to_all(HWND hwnd, MainWinState *st) {
    ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());
    ant_task_list_apply_theme(st->hwndTaskList);
    ant_log_panel_apply_theme(st->hwndLogPanel);
    update_all_tooltips(st);

    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (st->hwndBtns[i]) InvalidateRect(st->hwndBtns[i], NULL, TRUE);
    }
    InvalidateRect(st->hwndSidebar, NULL, TRUE);
    InvalidateRect(st->hwndBlockMap, NULL, TRUE);
    InvalidateRect(st->hwndThreadView, NULL, TRUE);
    InvalidateRect(st->hwndSpeedGraph, NULL, TRUE);
    if (g_app.hwndBasket) InvalidateRect(g_app.hwndBasket, NULL, TRUE);
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void apply_language_to_all(HWND hwnd, MainWinState *st) {
    SetWindowTextW(hwnd, ant_tr(STR_APP_TITLE));
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (st->hwndBtns[i]) {
            SetWindowTextW(st->hwndBtns[i], tb_btn_label(&g_tb_btns[i]));
            InvalidateRect(st->hwndBtns[i], NULL, TRUE);
        }
    }
    update_all_tooltips(st);
    ant_log_panel_refresh_language(st->hwndLogPanel);
    if (g_app.hwndBasket) {
        SetWindowTextW(g_app.hwndBasket, ant_tr(STR_BASKET_WIN_TITLE));
        InvalidateRect(g_app.hwndBasket, NULL, TRUE);
    }
    layout_main_window(hwnd, st);
    st->tick_counter = 0;
    refresh_all_views(hwnd, st, true);
    RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static void layout_main_window(HWND hwnd, MainWinState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    int lx = 12;
    int rx_btn = w - 12;
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (!g_tb_btns[i].right_align) {
            int bw = tb_btn_width(&g_tb_btns[i]);
            MoveWindow(st->hwndBtns[i], lx, 9, bw, 30, TRUE);
            lx += bw + 6;
        }
    }
    for (int i = TB_BTN_COUNT - 1; i >= 0; i--) {
        if (g_tb_btns[i].right_align) {
            int bw = tb_btn_width(&g_tb_btns[i]);
            rx_btn -= bw;
            if (rx_btn < lx + 8) rx_btn = lx + 8;
            MoveWindow(st->hwndBtns[i], rx_btn, 9, bw, 30, TRUE);
            rx_btn -= 6;
        }
    }

    int body_top = TOOLBAR_H;
    int body_bottom = h - STATUSBAR_H;
    int body_h = body_bottom - body_top;
    if (body_h < 160) body_h = 160;

    SetRect(&st->status_rc, 0, body_bottom, w, h);

    MoveWindow(st->hwndSidebar, 0, body_top, LEFT_SIDEBAR_W, body_h, TRUE);

    int rx = LEFT_SIDEBAR_W + 12;
    int rw = w - rx - 12;
    if (rw < 220) rw = 220;

    int top_h = (int)((double)body_h * st->split_ratio);
    if (top_h < 108) top_h = 108;
    if (top_h > body_h - 170) top_h = body_h - 170;
    st->split_y = body_top + 10 + top_h;

    MoveWindow(st->hwndTaskList, rx, body_top + 10, rw, top_h, TRUE);

    int tab_top = st->split_y + SPLITTER_H;
    SetRect(&st->tabbar_rc, rx, tab_top, rx + rw, tab_top + TABBAR_H);

    int tab_w = (ant_i18n_get_lang() == ANT_LANG_EN_US) ? 114 : 104;
    for (int i = 0; i < 4; i++) {
        SetRect(&st->tab_rects[i], rx + i * tab_w, tab_top, rx + (i + 1) * tab_w, tab_top + TABBAR_H);
    }

    int content_top = tab_top + TABBAR_H + 4;
    int content_h = body_bottom - content_top - 10;
    if (content_h < 90) content_h = 90;

    MoveWindow(st->hwndBlockMap,   rx, content_top, rw, content_h, TRUE);
    MoveWindow(st->hwndThreadView, rx, content_top, rw, content_h, TRUE);
    MoveWindow(st->hwndSpeedGraph, rx, content_top, rw, content_h, TRUE);
    MoveWindow(st->hwndLogPanel,   rx, content_top, rw, content_h, TRUE);

    InvalidateRect(hwnd, NULL, FALSE);
}

static void paint_main_chrome(HWND hwnd, MainWinState *st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        EndPaint(hwnd, &ps);
        return;
    }

    const AntThemeColors *c = ant_theme_colors();
    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    HBRUSH winBr = CreateSolidBrush(c->bg_window);
    FillRect(memDC, &rc, winBr);
    DeleteObject(winBr);

    /* Top Toolbar background */
    RECT tbRc = { 0, 0, w, TOOLBAR_H };
    HBRUSH tbBr = CreateSolidBrush(c->bg_toolbar);
    FillRect(memDC, &tbRc, tbBr);
    DeleteObject(tbBr);

    HPEN bdPen = CreatePen(PS_SOLID, 1, c->border);
    HGDIOBJ op = SelectObject(memDC, bdPen);
    MoveToEx(memDC, 0, TOOLBAR_H - 1, NULL);
    LineTo(memDC, w, TOOLBAR_H - 1);

    /* Subtle splitter grip bar */
    int sp_mid = st->split_y + SPLITTER_H / 2;
    int gx = (st->tabbar_rc.left + st->tabbar_rc.right) / 2;
    ant_gfx_draw_line(memDC, (float)(gx - 22), (float)sp_mid, (float)(gx + 22), (float)sp_mid, c->border, 2.0f);

    /* Detail Underline Tab Strip */
    const wchar_t *tab_titles[4] = {
        ant_tr(STR_TAB_BLOCK_MAP),
        ant_tr(STR_TAB_THREAD_VIEW),
        ant_tr(STR_TAB_SPEED_GRAPH),
        ant_tr(STR_TAB_LOG_PANEL)
    };
    MoveToEx(memDC, st->tabbar_rc.left, st->tabbar_rc.bottom - 1, NULL);
    LineTo(memDC, st->tabbar_rc.right, st->tabbar_rc.bottom - 1);

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontUI);

    for (int i = 0; i < 4; i++) {
        RECT tr = st->tab_rects[i];
        bool active = (i == st->active_tab);
        bool hover = (i == st->hover_tab && !active);
        if (hover) {
            RECT hrc = { tr.left + 6, tr.top + 4, tr.right - 6, tr.bottom - 4 };
            ant_gfx_round_rect(memDC, hrc, 5.0f, c->bg_hover, c->bg_hover, 0.0f);
        }
        SelectObject(memDC, active ? g_app.hFontBold : g_app.hFontUI);
        SetTextColor(memDC, active ? c->text_primary : c->text_secondary);
        DrawTextW(memDC, tab_titles[i], -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (active) {
            RECT ul = { tr.left + 12, tr.bottom - 3, tr.right - 12, tr.bottom };
            ant_gfx_round_rect(memDC, ul, 1.5f, c->accent, c->accent, 0.0f);
        }
    }

    /* Bottom Custom Flat Status Bar */
    HBRUSH sbBr = CreateSolidBrush(c->bg_toolbar);
    FillRect(memDC, &st->status_rc, sbBr);
    DeleteObject(sbBr);

    MoveToEx(memDC, 0, st->status_rc.top, NULL);
    LineTo(memDC, w, st->status_rc.top);

    SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, c->text_secondary);
    int s_x[5] = { 12, 180, 380, w - 180, w - 12 };
    if (s_x[3] < 460) s_x[3] = 460;
    for (int i = 0; i < 4; i++) {
        RECT sr = { s_x[i] + 4, st->status_rc.top + 2, s_x[i + 1] - 6, st->status_rc.bottom };
        UINT align = (i == 3) ? DT_RIGHT : DT_LEFT;
        DrawTextW(memDC, st->sb_text[i], -1, &sr, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (i < 3) {
            MoveToEx(memDC, s_x[i + 1], st->status_rc.top + 7, NULL);
            LineTo(memDC, s_x[i + 1], st->status_rc.bottom - 7);
        }
    }

    SelectObject(memDC, oldFont);
    SelectObject(memDC, op);
    DeleteObject(bdPen);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static void refresh_all_views(HWND hwnd, MainWinState *st, bool force_log) {
    ant_task_list_sync(st->hwndTaskList, g_app.current_category);
    update_sidebar_counts(st);

    AntTaskSnapshot snap;
    bool has_sel = (g_app.selected_task_id > 0) && ant_tm_snapshot_task(&g_app.tm, g_app.selected_task_id, &snap);
    if (has_sel) {
        ant_block_map_set_snapshot(st->hwndBlockMap, &snap, true);
        ant_thread_view_set_snapshot(st->hwndThreadView, &snap, true);
        ant_speed_graph_set_snapshot(st->hwndSpeedGraph, &snap, true);
        if (st->active_tab == 3 || force_log) {
            ant_log_panel_refresh(st->hwndLogPanel, snap.id, force_log);
        }
        swprintf(st->sb_text[2], 128, ant_tr(STR_SB_SELECTED_TASK),
                 snap.filename, snap.active_threads, snap.configured_threads,
                 snap.supports_range ? ant_tr(STR_SB_RANGE_SUPPORTED) : ant_tr(STR_SB_SINGLE_STREAM));
    } else {
        ant_block_map_set_snapshot(st->hwndBlockMap, NULL, false);
        ant_thread_view_set_snapshot(st->hwndThreadView, NULL, false);
        ant_speed_graph_set_snapshot(st->hwndSpeedGraph, NULL, false);
        if (st->active_tab == 3 || force_log) {
            ant_log_panel_refresh(st->hwndLogPanel, 0, force_log);
        }
        ant_wstrcpy(st->sb_text[2], 128, ant_tr(STR_SB_NO_SELECTION));
    }

    AntGlobalStats gs;
    ant_tm_get_global_stats(&g_app.tm, &gs);

    wchar_t spd[32];
    ant_format_speed(gs.total_bps, spd, 32);
    swprintf(st->sb_text[0], 128, ant_tr(STR_SB_GLOBAL_SPEED), spd);
    swprintf(st->sb_text[1], 128, ant_tr(STR_SB_ACTIVE_CLIP),
             gs.active_count, gs.total_count, g_app.clipboard_monitor ? ant_tr(STR_SB_ON) : ant_tr(STR_SB_OFF));

    if ((st->tick_counter % 10) == 0) {
        ULARGE_INTEGER avail = {0};
        if (GetDiskFreeSpaceExW(g_app.last_save_dir, &avail, NULL, NULL)) {
            wchar_t fs[32];
            ant_format_bytes(avail.QuadPart, fs, 32);
            swprintf(st->sb_text[3], 128, ant_tr(STR_SB_DISK_FREE), fs);
        }
        ant_tray_update_tip(hwnd, gs.total_bps, gs.active_count);
    }

    InvalidateRect(hwnd, &st->status_rc, FALSE);
    ant_basket_update(g_app.hwndBasket, gs.total_bps, gs.active_count, gs.avg_progress);

    /* Keep dynamic Stop & Save toolbar button in sync with selected task state */
    static bool s_last_rec_btn = false;
    bool cur_rec_btn = is_selected_task_recording();
    if (cur_rec_btn != s_last_rec_btn) {
        s_last_rec_btn = cur_rec_btn;
        for (int i = 0; i < TB_BTN_COUNT; i++) {
            if (g_tb_btns[i].id == IDM_TASK_PAUSE && st->hwndBtns[i]) {
                SetWindowTextW(st->hwndBtns[i], tb_btn_label(&g_tb_btns[i]));
                InvalidateRect(st->hwndBtns[i], NULL, TRUE);
            }
        }
        update_all_tooltips(st);
        layout_main_window(hwnd, st);
    }

    st->tick_counter++;
}

static void open_new_task_flow_ex(HWND hwnd, MainWinState *st, const wchar_t *prefill_url, bool from_clipboard) {
    if (!st || st->modal_open) return;
    st->modal_open = true;
    AntNewTaskBatch batch;
    bool accepted = ant_show_new_task_dialog_batch(hwnd, prefill_url, from_clipboard, &batch);
    st->modal_open = false;
    st->last_clip_seq = GetClipboardSequenceNumber();

    if (accepted && batch.count > 0) {
        uint32_t last_added_id = 0;
        bool hit_max = false;
        for (int i = 0; i < batch.count; i++) {
            uint32_t tid = ant_app_add_media_task(&batch.items[i]);
            if (tid > 0) last_added_id = tid;
            else hit_max = true;
        }
        if (last_added_id > 0) {
            g_app.selected_task_id = last_added_id;
            refresh_all_views(hwnd, st, true);
        }
        if (hit_max) {
            MessageBoxW(hwnd, ant_tr(STR_ERR_MAX_TASKS), ant_tr(STR_ERR_TITLE), MB_ICONERROR);
        }
    }
    ant_new_task_batch_free(&batch);
}

static void open_new_task_flow(HWND hwnd, MainWinState *st, const wchar_t *prefill_url) {
    open_new_task_flow_ex(hwnd, st, prefill_url, false);
}

static bool read_clipboard_url_text(HWND hwnd, wchar_t *out_url, size_t cap) {
    if (!out_url || cap == 0) return false;
    out_url[0] = L'\0';
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
    if (!OpenClipboard(hwnd)) return false;
    bool ok = false;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *txt = (const wchar_t *)GlobalLock(h);
        if (txt) {
            ok = ant_extract_clipboard_url(txt, out_url, cap);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return ok;
}

static void handle_clipboard_check(HWND hwnd, MainWinState *st) {
    if (!st || g_app.exiting) return;
    DWORD seq = GetClipboardSequenceNumber();
    if (!g_app.clipboard_monitor || st->modal_open) {
        st->last_clip_seq = seq;
        return;
    }
    if (seq == st->last_clip_seq) return;
    st->last_clip_seq = seq;

    wchar_t url[ANT_MAX_URL];
    if (!read_clipboard_url_text(hwnd, url, ANT_MAX_URL)) return;

    /* Ignore URLs copied from inside this application itself */
    if (st->ignore_clip_url[0] && wcscmp(url, st->ignore_clip_url) == 0) {
        st->ignore_clip_url[0] = L'\0';
        return;
    }

    /* Deduplicate rapid duplicate clipboard writes from browsers */
    DWORD now = GetTickCount();
    if (wcscmp(url, st->last_clip_url) == 0 && (now - st->last_clip_tick) < 3000) {
        return;
    }

    bool matched = ant_is_downloadable_url(url, g_app.clipboard_exts) ||
                   (g_app.clipboard_monitor_media && ant_media_is_monitorable_url(url));
    if (matched) {
        ant_wstrcpy(st->last_clip_url, ANT_MAX_URL, url);
        st->last_clip_tick = now;
        open_new_task_flow_ex(hwnd, st, url, true);
    }
}

static void show_task_context_menu(HWND hwnd, uint32_t task_id) {
    AntTaskSnapshot snap;
    if (task_id == 0 || !ant_tm_snapshot_task(&g_app.tm, task_id, &snap)) return;
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    bool recording = (snap.status == TASK_RECORDING);
    bool running = (snap.status == TASK_DOWNLOADING || snap.status == TASK_PROBING || snap.status == TASK_QUEUED || recording);
    if (recording) {
        AppendMenuW(hMenu, MF_STRING, IDM_TASK_STOP_SAVE, ant_tr(STR_MENU_STOP_SAVE));
        SetMenuDefaultItem(hMenu, IDM_TASK_STOP_SAVE, FALSE);
        AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    } else if (snap.status == TASK_ERROR && snap.protocol == ANT_PROTO_YTDLP) {
        AppendMenuW(hMenu, MF_STRING, IDM_TASK_COOKIE_RETRY, ant_tr(STR_MENU_TASK_COOKIE_RETRY));
        SetMenuDefaultItem(hMenu, IDM_TASK_COOKIE_RETRY, FALSE);
        AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(hMenu, MF_STRING | (running || snap.status == TASK_COMPLETED ? MF_GRAYED : 0),
                IDM_TASK_START, ant_tr(STR_MENU_START_RESUME));
    AppendMenuW(hMenu, MF_STRING | (!running || recording ? MF_GRAYED : 0),
                IDM_TASK_PAUSE, ant_tr(STR_MENU_PAUSE));
    AppendMenuW(hMenu, MF_STRING | (recording ? MF_GRAYED : 0), IDM_TASK_RESTART, ant_tr(STR_MENU_RESTART));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (snap.status != TASK_COMPLETED ? MF_GRAYED : 0),
                IDM_TASK_OPEN_FILE, ant_tr(STR_MENU_OPEN_FILE));
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_OPEN_DIR, ant_tr(STR_MENU_OPEN_FOLDER));
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_COPY_URL, ant_tr(STR_MENU_COPY_URL));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    if (recording) {
        AppendMenuW(hMenu, MF_STRING, IDM_TASK_DELETE_FILE, ant_tr(STR_MENU_CANCEL_RECORD));
    } else {
        AppendMenuW(hMenu, MF_STRING, IDM_TASK_DELETE, ant_tr(STR_MENU_REMOVE_TASK));
        AppendMenuW(hMenu, MF_STRING, IDM_TASK_DELETE_FILE, ant_tr(STR_MENU_DELETE_WITH_FILE));
    }

    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(hMenu);
}

static void copy_text_to_clipboard(HWND hwnd, MainWinState *st, const wchar_t *text) {
    if (!text) return;
    if (st) ant_wstrcpy(st->ignore_clip_url, ANT_MAX_URL, text);
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return;
    memcpy(GlobalLock(hMem), text, bytes);
    GlobalUnlock(hMem);
    if (OpenClipboard(hwnd)) {
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, hMem);
        CloseClipboard();
    } else {
        GlobalFree(hMem);
    }
}

static int hit_test_tab(const MainWinState *st, int mx, int my) {
    POINT pt = { mx, my };
    for (int i = 0; i < 4; i++) {
        if (PtInRect(&st->tab_rects[i], pt)) return i;
    }
    return -1;
}

static LRESULT CALLBACK main_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWinState *st = (MainWinState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            st = (MainWinState *)calloc(1, sizeof(MainWinState));
            st->split_ratio = 0.42;
            st->active_tab = 0;
            st->hover_tab = -1;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            g_app.hwndMain = hwnd;

            HINSTANCE hi = g_app.hInstance;

            for (int i = 0; i < TB_BTN_COUNT; i++) {
                st->hwndBtns[i] = CreateWindowExW(0, L"BUTTON", tb_btn_label(&g_tb_btns[i]),
                                                  WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                                  0, 0, tb_btn_width(&g_tb_btns[i]), 30,
                                                  hwnd, (HMENU)(INT_PTR)g_tb_btns[i].id, hi, NULL);
                SetWindowSubclass(st->hwndBtns[i], tb_btn_hover_proc, 1, 0);
            }
            init_toolbar_tooltips(hwnd, st);

            st->hwndSidebar    = ant_sidebar_create(hwnd, hi, IDC_SIDEBAR);
            st->hwndTaskList   = ant_task_list_create(hwnd, hi, IDC_TASK_LIST);
            st->hwndBlockMap   = ant_block_map_create(hwnd, hi, IDC_BLOCK_MAP);
            st->hwndThreadView = ant_thread_view_create(hwnd, hi, IDC_THREAD_VIEW);
            st->hwndSpeedGraph = ant_speed_graph_create(hwnd, hi, IDC_SPEED_GRAPH);
            st->hwndLogPanel   = ant_log_panel_create(hwnd, hi, IDC_LOG_PANEL);
            switch_detail_tab(hwnd, st, 0);

            ant_tray_add(hwnd, g_app.hIconSmall);
            g_app.hwndBasket = ant_basket_create(hwnd, hi);

            apply_theme_to_all(hwnd, st);

            ant_app_load_saved_tasks(hwnd);
            ant_app_start_ipc(hwnd);
            refresh_all_views(hwnd, st, true);

            /* Snapshot pre-existing clipboard so startup never triggers a stale popup */
            st->last_clip_seq = GetClipboardSequenceNumber();
            read_clipboard_url_text(hwnd, st->last_clip_url, ANT_MAX_URL);
            st->last_clip_tick = GetTickCount();
            st->clipboard_listener_ok = AddClipboardFormatListener(hwnd) != FALSE;

            /* Allow WM_COPYDATA from standard-integrity browsers if AntGet runs elevated */
            ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, NULL);

            SetTimer(hwnd, TIMER_UI_REFRESH, ANT_UI_TIMER_MS, NULL);
            if (g_app.auto_check_update) {
                SetTimer(hwnd, TIMER_AUTO_UPDATE, 3500, NULL);
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lParam;
            mmi->ptMinTrackSize.x = 840;
            mmi->ptMinTrackSize.y = 520;
            return 0;
        }
        case WM_SIZE:
            if (st) layout_main_window(hwnd, st);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_main_chrome(hwnd, st);
            return 0;
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis->CtlType == ODT_BUTTON) {
                draw_owner_toolbar_button(dis);
                return TRUE;
            }
            break;
        }
        case WM_SETCURSOR:
            if (st && LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                if (pt.x > LEFT_SIDEBAR_W + 4 && pt.y >= st->split_y - 2 && pt.y <= st->split_y + SPLITTER_H + 2) {
                    SetCursor(LoadCursorW(NULL, IDC_SIZENS));
                    return TRUE;
                }
                if (hit_test_tab(st, pt.x, pt.y) >= 0) {
                    SetCursor(LoadCursorW(NULL, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN:
            if (st) {
                int mx = GET_X_LPARAM(lParam);
                int my = GET_Y_LPARAM(lParam);
                int tab = hit_test_tab(st, mx, my);
                if (tab >= 0) {
                    switch_detail_tab(hwnd, st, tab);
                    return 0;
                }
                if (mx > LEFT_SIDEBAR_W + 4 && my >= st->split_y - 2 && my <= st->split_y + SPLITTER_H + 2) {
                    st->dragging_split = true;
                    SetCapture(hwnd);
                    return 0;
                }
            }
            break;
        case WM_MOUSEMOVE:
            if (st) {
                if (!st->tracking_mouse) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    st->tracking_mouse = true;
                }
                int mx = GET_X_LPARAM(lParam);
                int my = GET_Y_LPARAM(lParam);
                if (st->dragging_split) {
                    RECT rc;
                    GetClientRect(hwnd, &rc);
                    int body_top = TOOLBAR_H;
                    int body_h = (rc.bottom - rc.top) - body_top - STATUSBAR_H;
                    if (body_h > 200) {
                        double ratio = (double)(my - body_top - 10) / (double)body_h;
                        if (ratio < 0.22) ratio = 0.22;
                        if (ratio > 0.74) ratio = 0.74;
                        st->split_ratio = ratio;
                        layout_main_window(hwnd, st);
                    }
                    return 0;
                }
                int ht = hit_test_tab(st, mx, my);
                if (ht != st->hover_tab) {
                    st->hover_tab = ht;
                    InvalidateRect(hwnd, &st->tabbar_rc, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking_mouse = false;
                if (st->hover_tab != -1) {
                    st->hover_tab = -1;
                    InvalidateRect(hwnd, &st->tabbar_rc, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (st && st->dragging_split) {
                st->dragging_split = false;
                ReleaseCapture();
                return 0;
            }
            break;
        case WM_APP_SIDEBAR_SELECT:
            if (st) {
                g_app.current_category = (AntCategory)wParam;
                refresh_all_views(hwnd, st, true);
            }
            return 0;
        case WM_APP_TASK_SELECT:
            if (st) {
                g_app.selected_task_id = (uint32_t)wParam;
                refresh_all_views(hwnd, st, true);
            }
            return 0;
        case WM_APP_TASK_DBLCLK: {
            AntTaskSnapshot snap;
            if (ant_tm_snapshot_task(&g_app.tm, (uint32_t)wParam, &snap)) {
                if (snap.status == TASK_COMPLETED) SendMessageW(hwnd, WM_COMMAND, IDM_TASK_OPEN_FILE, 0);
                else if (snap.status == TASK_DOWNLOADING) SendMessageW(hwnd, WM_COMMAND, IDM_TASK_PAUSE, 0);
                else SendMessageW(hwnd, WM_COMMAND, IDM_TASK_START, 0);
            }
            return 0;
        }
        case WM_APP_TASK_RCLICK:
            show_task_context_menu(hwnd, (uint32_t)wParam);
            return 0;
        case WM_APP_TASK_DELETE_KEY:
            SendMessageW(hwnd, WM_COMMAND, IDM_TASK_DELETE, 0);
            return 0;
        case WM_CLIPBOARDUPDATE:
            if (st && g_app.clipboard_monitor && !st->modal_open) {
                SetTimer(hwnd, TIMER_CLIPBOARD_CHECK, 120, NULL);
            }
            return 0;
        case WM_TIMER:
            if (wParam == TIMER_UI_REFRESH && st) {
                refresh_all_views(hwnd, st, false);
            } else if (wParam == TIMER_CLIPBOARD_CHECK && st) {
                KillTimer(hwnd, TIMER_CLIPBOARD_CHECK);
                handle_clipboard_check(hwnd, st);
            } else if (wParam == TIMER_AUTO_UPDATE && st) {
                KillTimer(hwnd, TIMER_AUTO_UPDATE);
                if (g_app.auto_check_update && !g_app.exiting) {
                    ant_updater_check_async(hwnd, NULL, true);
                }
            }
            return 0;
        case WM_APP_UPDATE_CHECK_DONE: {
            bool silent = (wParam != 0);
            AntUpdateCheckResult *res = (AntUpdateCheckResult *)lParam;
            if (res && silent && st && !g_app.exiting && !st->modal_open &&
                res->error == ANT_UPD_OK && res->has_update) {
                bool skipped = (g_app.skip_update_version[0] != L'\0' &&
                                _wcsicmp(g_app.skip_update_version, res->info.tag_name) == 0);
                if (!skipped) {
                    st->modal_open = true;
                    bool apply_started = ant_show_update_dialog_result(hwnd, &res->info);
                    st->modal_open = false;
                    st->last_clip_seq = GetClipboardSequenceNumber();
                    if (apply_started) {
                        g_app.exiting = true;
                        DestroyWindow(hwnd);
                    }
                }
            }
            free(res);
            return 0;
        }
        case WM_APP_TASK_EVENT: {
            if (!st) return 0;
            uint32_t tid = (uint32_t)lParam;
            ant_tm_save_tasks(&g_app.tm);
            if (wParam == ANT_EVT_COMPLETED) {
                AntTaskSnapshot snap;
                if (ant_tm_snapshot_task(&g_app.tm, tid, &snap)) {
                    wchar_t msg_txt[320];
                    swprintf(msg_txt, 320, ant_tr(STR_NOTIFY_DONE_MSG), snap.filename);
                    ant_tray_notify(hwnd, ant_tr(STR_NOTIFY_DONE_TITLE), msg_txt, NIIF_INFO);
                }
            }
            refresh_all_views(hwnd, st, true);
            return 0;
        }
        case WM_APP_IPC_SYNC: {
            if (!st) return 0;
            uint32_t changed_id = (uint32_t)wParam;
            ant_app_sync_settings_from_tm();
            if (g_app.hwndBasket) {
                ant_basket_set_visible(g_app.hwndBasket, g_app.basket_visible);
                ant_basket_set_topmost(g_app.hwndBasket, g_app.basket_topmost);
            }
            AntTaskSnapshot check_snap;
            if (g_app.selected_task_id == 0 && changed_id > 0 &&
                ant_tm_snapshot_task(&g_app.tm, changed_id, &check_snap)) {
                g_app.selected_task_id = changed_id;
            } else if (g_app.selected_task_id > 0 &&
                       !ant_tm_snapshot_task(&g_app.tm, g_app.selected_task_id, &check_snap)) {
                g_app.selected_task_id = ant_tm_first_task_id(&g_app.tm);
            }
            refresh_all_views(hwnd, st, true);
            return 0;
        }
        case WM_APP_TRAY_ICON:
            if (lParam == WM_LBUTTONDBLCLK) {
                ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
            } else if (lParam == WM_RBUTTONUP) {
                ant_tray_show_context_menu(hwnd);
            }
            return 0;
        case WM_COPYDATA: {
            const COPYDATASTRUCT *cds = (const COPYDATASTRUCT *)lParam;
            if (!cds || cds->dwData != ANT_COPYDATA_OPEN_URL ||
                !cds->lpData || cds->cbData < sizeof(wchar_t) ||
                cds->cbData > ANT_MAX_URL * sizeof(wchar_t) ||
                (cds->cbData % sizeof(wchar_t)) != 0) {
                return FALSE;
            }
            wchar_t raw[ANT_MAX_URL];
            size_t wchars = cds->cbData / sizeof(wchar_t);
            if (wchars >= ANT_MAX_URL) wchars = ANT_MAX_URL - 1;
            memcpy(raw, cds->lpData, wchars * sizeof(wchar_t));
            raw[wchars] = L'\0';

            wchar_t norm[ANT_MAX_URL];
            if (!ant_normalize_launch_url(raw, norm, ANT_MAX_URL)) {
                return FALSE;
            }
            size_t len = wcslen(norm) + 1;
            wchar_t *copy = (wchar_t *)malloc(len * sizeof(wchar_t));
            if (!copy) return FALSE;
            memcpy(copy, norm, len * sizeof(wchar_t));
            if (!PostMessageW(hwnd, WM_APP_OPEN_URL, 0, (LPARAM)copy)) {
                free(copy);
                return FALSE;
            }
            return TRUE;
        }
        case WM_APP_OPEN_URL: {
            wchar_t *launch_url = (wchar_t *)lParam;
            if (launch_url) {
                ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
                SetForegroundWindow(hwnd);
                open_new_task_flow(hwnd, st, launch_url);
                free(launch_url);
            }
            return 0;
        }
        case WM_APP_SHOW_MAIN:
            ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
            SetForegroundWindow(hwnd);
            return 0;
        case WM_APP_BASKET_DROP: {
            wchar_t *dropped_url = (wchar_t *)lParam;
            if (dropped_url) {
                ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
                SetForegroundWindow(hwnd);
                open_new_task_flow(hwnd, st, dropped_url);
                free(dropped_url);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            uint32_t sel_id = g_app.selected_task_id;
            AntTaskSnapshot sel_snap;
            bool has_sel = (sel_id > 0) && ant_tm_snapshot_task(&g_app.tm, sel_id, &sel_snap);
            switch (id) {
                case IDM_FILE_NEW:
                    open_new_task_flow(hwnd, st, NULL);
                    break;
                case IDM_FILE_EXIT:
                    g_app.exiting = true;
                    DestroyWindow(hwnd);
                    break;
                case IDM_TASK_START:
                    if (has_sel) {
                        ant_tm_start_task(&g_app.tm, sel_id);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_PAUSE:
                    if (has_sel) {
                        if (sel_snap.status == TASK_RECORDING) {
                            ant_tm_stop_and_save_task(&g_app.tm, sel_id);
                        } else {
                            ant_tm_pause_task(&g_app.tm, sel_id);
                        }
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_STOP_SAVE:
                    if (has_sel && sel_snap.status == TASK_RECORDING) {
                        ant_tm_stop_and_save_task(&g_app.tm, sel_id);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_COOKIE_RETRY:
                    if (has_sel && !st->modal_open) {
                        st->modal_open = true;
                        bool updated = ant_show_cookie_guide_dialog(hwnd, sel_snap.url);
                        st->modal_open = false;
                        st->last_clip_seq = GetClipboardSequenceNumber();
                        if (updated) {
                            ant_tm_start_task(&g_app.tm, sel_id);
                            refresh_all_views(hwnd, st, true);
                        }
                    }
                    break;
                case IDM_TASK_RESTART:
                    if (has_sel) {
                        ant_tm_restart_task(&g_app.tm, sel_id);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_START_ALL:
                    ant_app_start_all();
                    refresh_all_views(hwnd, st, true);
                    break;
                case IDM_TASK_PAUSE_ALL:
                    ant_app_pause_all();
                    refresh_all_views(hwnd, st, true);
                    break;
                case IDM_TASK_DELETE:
                    if (has_sel) {
                        if (sel_snap.status == TASK_RECORDING) {
                            if (MessageBoxW(hwnd, ant_tr(STR_CONFIRM_CANCEL_REC_MSG),
                                            ant_tr(STR_CONFIRM_DEL_TITLE), MB_YESNO | MB_ICONWARNING) != IDYES) {
                                break;
                            }
                        }
                        ant_app_remove_task(sel_id, false);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_DELETE_FILE:
                    if (has_sel) {
                        const wchar_t *msg_ptr = NULL;
                        wchar_t q[384];
                        if (sel_snap.status == TASK_RECORDING) {
                            msg_ptr = ant_tr(STR_CONFIRM_CANCEL_REC_MSG);
                        } else {
                            swprintf(q, 384, ant_tr(STR_CONFIRM_DEL_MSG), sel_snap.filename);
                            msg_ptr = q;
                        }
                        if (MessageBoxW(hwnd, msg_ptr, ant_tr(STR_CONFIRM_DEL_TITLE), MB_YESNO | MB_ICONQUESTION) == IDYES) {
                            ant_app_remove_task(sel_id, true);
                            refresh_all_views(hwnd, st, true);
                        }
                    }
                    break;
                case IDM_TASK_OPEN_DIR:
                    if (has_sel) {
                        if (GetFileAttributesW(sel_snap.full_path) != INVALID_FILE_ATTRIBUTES) {
                            wchar_t arg[MAX_PATH + 32];
                            swprintf(arg, MAX_PATH + 32, L"/select,\"%ls\"", sel_snap.full_path);
                            ShellExecuteW(hwnd, L"open", L"explorer.exe", arg, NULL, SW_SHOWNORMAL);
                        } else {
                            ShellExecuteW(hwnd, L"open", sel_snap.save_dir, NULL, NULL, SW_SHOWNORMAL);
                        }
                    }
                    break;
                case IDM_TASK_OPEN_FILE:
                    if (has_sel && sel_snap.status == TASK_COMPLETED) {
                        ShellExecuteW(hwnd, L"open", sel_snap.full_path, NULL, NULL, SW_SHOWNORMAL);
                    }
                    break;
                case IDM_TASK_COPY_URL:
                    if (has_sel) copy_text_to_clipboard(hwnd, st, sel_snap.url);
                    break;
                case IDM_VIEW_THEME_LIGHT:
                    ant_theme_set_mode(THEME_LIGHT);
                    apply_theme_to_all(hwnd, st);
                    break;
                case IDM_VIEW_THEME_DARK:
                    ant_theme_set_mode(THEME_DARK);
                    apply_theme_to_all(hwnd, st);
                    break;
                case IDM_VIEW_THEME_TOGGLE:
                    ant_theme_set_mode(ant_theme_is_dark() ? THEME_LIGHT : THEME_DARK);
                    apply_theme_to_all(hwnd, st);
                    break;
                case IDM_VIEW_LANG_ZH:
                    ant_i18n_set_lang(ANT_LANG_ZH_CN);
                    ant_app_save_settings();
                    apply_language_to_all(hwnd, st);
                    break;
                case IDM_VIEW_LANG_EN:
                    ant_i18n_set_lang(ANT_LANG_EN_US);
                    ant_app_save_settings();
                    apply_language_to_all(hwnd, st);
                    break;
                case IDM_VIEW_MENU_POPUP:
                    for (int i = 0; i < TB_BTN_COUNT; i++) {
                        if (g_tb_btns[i].id == IDM_VIEW_MENU_POPUP) {
                            show_app_popup_menu(hwnd, st->hwndBtns[i]);
                            break;
                        }
                    }
                    break;
                case IDM_VIEW_BASKET:
                    ant_basket_set_visible(g_app.hwndBasket, !g_app.basket_visible);
                    ant_app_save_settings();
                    for (int i = 0; i < TB_BTN_COUNT; i++) {
                        if (g_tb_btns[i].id == IDM_VIEW_BASKET) InvalidateRect(st->hwndBtns[i], NULL, FALSE);
                    }
                    break;
                case IDM_VIEW_TOPMOST_BASKET:
                    ant_basket_set_topmost(g_app.hwndBasket, !g_app.basket_topmost);
                    ant_app_save_settings();
                    break;
                case IDM_TOOLS_CLIPBOARD_MONITOR:
                    g_app.clipboard_monitor = !g_app.clipboard_monitor;
                    st->last_clip_seq = GetClipboardSequenceNumber();
                    ant_app_save_settings();
                    refresh_all_views(hwnd, st, false);
                    break;
                case IDM_TOOLS_COOKIE_GUIDE:
                    if (!st->modal_open) {
                        st->modal_open = true;
                        ant_show_cookie_guide_dialog(hwnd, NULL);
                        st->modal_open = false;
                        st->last_clip_seq = GetClipboardSequenceNumber();
                    }
                    break;
                case IDM_TOOLS_SETTINGS:
                    if (!st->modal_open) {
                        st->modal_open = true;
                        bool saved = ant_show_settings_dialog(hwnd);
                        st->modal_open = false;
                        st->last_clip_seq = GetClipboardSequenceNumber();
                        if (saved) {
                            ant_basket_set_visible(g_app.hwndBasket, g_app.basket_visible);
                            ant_basket_set_topmost(g_app.hwndBasket, g_app.basket_topmost);
                            apply_language_to_all(hwnd, st);
                        }
                    }
                    break;
                case IDM_VIEW_SHOW_MAIN:
                    ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
                    SetForegroundWindow(hwnd);
                    break;
                case IDM_HELP_CHECK_UPDATE:
                    if (!st->modal_open) {
                        st->modal_open = true;
                        bool apply_started = ant_show_update_dialog_check(hwnd);
                        st->modal_open = false;
                        st->last_clip_seq = GetClipboardSequenceNumber();
                        if (apply_started) {
                            g_app.exiting = true;
                            DestroyWindow(hwnd);
                        }
                    }
                    break;
                case IDM_HELP_ABOUT:
                    if (!st->modal_open) {
                        st->modal_open = true;
                        ant_show_about_dialog(hwnd);
                        st->modal_open = false;
                        st->last_clip_seq = GetClipboardSequenceNumber();
                    }
                    break;
            }
            return 0;
        }
        case WM_CLOSE: {
            if (!g_app.exiting) {
                double bps = 0.0;
                int active = 0;
                ant_app_get_global_stats(&bps, &active, NULL);
                if (active > 0) {
                    ShowWindow(hwnd, SW_HIDE);
                    ant_tray_notify(hwnd, ant_tr(STR_NOTIFY_BG_TITLE),
                                    ant_tr(STR_NOTIFY_BG_MSG),
                                    NIIF_INFO);
                    return 0;
                }
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_REFRESH);
            KillTimer(hwnd, TIMER_CLIPBOARD_CHECK);
            KillTimer(hwnd, TIMER_AUTO_UPDATE);
            if (st && st->clipboard_listener_ok) {
                RemoveClipboardFormatListener(hwnd);
                st->clipboard_listener_ok = false;
            }
            if (st && st->hwndTooltip) {
                DestroyWindow(st->hwndTooltip);
                st->hwndTooltip = NULL;
            }
            ant_tray_remove(hwnd);
            if (g_app.hwndBasket) {
                DestroyWindow(g_app.hwndBasket);
                g_app.hwndBasket = NULL;
            }
            if (st) {
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_main_window_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_wndproc;
    wc.hInstance = hInst;
    wc.hIcon = g_app.hIconBig;
    wc.hIconSm = g_app.hIconSmall;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_MAIN_WND_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_main_window_create(HINSTANCE hInst) {
    int w = 1100, h = 700;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    if (x < 20) x = 20;
    if (y < 20) y = 20;

    /* No legacy white Win32 menu bar; menu lives cleanly in the dark/light toolbar */
    return CreateWindowExW(0, ANT_MAIN_WND_CLASS, ant_tr(STR_APP_TITLE),
                           WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           x, y, w, h, NULL, NULL, hInst, NULL);
}
