#include "ui/log_panel.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/i18n.h"

#define LP_BAR_H 34
#define LP_ROW_H 24

typedef struct {
    HWND hwndFilter;
    HWND hwndClear;
    uint32_t last_task_id;
    uint64_t last_seq;
    int filter_val;
    AntLogEntry entries[ANT_LOG_CAPACITY];
    int entry_count;
    int scroll_y;
} LogPanelState;

static void clamp_log_scroll(HWND hwnd, LogPanelState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int view_h = (rc.bottom - rc.top) - LP_BAR_H - 6;
    if (view_h < 1) view_h = 1;
    int total_h = st->entry_count * LP_ROW_H;
    int max_s = total_h - view_h;
    if (max_s < 0) max_s = 0;
    if (st->scroll_y > max_s) st->scroll_y = max_s;
    if (st->scroll_y < 0) st->scroll_y = 0;
}

static void reload_log_entries(HWND hwnd, LogPanelState *st, uint32_t task_id, bool scroll_bottom) {
    int count = 0;
    if (task_id > 0) {
        ant_tm_copy_task_logs(&g_app.tm, task_id, st->entries, ANT_LOG_CAPACITY, st->filter_val, &count);
    }
    st->entry_count = count;
    if (scroll_bottom) {
        st->scroll_y = st->entry_count * LP_ROW_H;
    }
    clamp_log_scroll(hwnd, st);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void paint_log_panel(HWND hwnd, LogPanelState *st) {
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
    bool dark = ant_theme_is_dark();

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    HBRUSH winBr = CreateSolidBrush(c->bg_window);
    FillRect(memDC, &rc, winBr);
    DeleteObject(winBr);

    ant_gfx_round_rect(memDC, rc, dark ? 7.0f : 3.0f, c->bg_surface, c->border, 1.0f);

    /* Top bar divider */
    HPEN sepPen = CreatePen(PS_SOLID, 1, c->border);
    HGDIOBJ op = SelectObject(memDC, sepPen);
    MoveToEx(memDC, 1, LP_BAR_H, NULL);
    LineTo(memDC, w - 1, LP_BAR_H);
    SelectObject(memDC, op);
    DeleteObject(sepPen);

    /* Log rows clipped below bar */
    HRGN clip = CreateRectRgn(2, LP_BAR_H + 1, w - 2, h - 2);
    SelectClipRgn(memDC, clip);
    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);

    if (st->entry_count == 0) {
        SetTextColor(memDC, c->text_muted);
        RECT er = { 0, LP_BAR_H, w, h };
        DrawTextW(memDC, ant_tr(STR_LP_EMPTY), -1, &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        for (int i = 0; i < st->entry_count; i++) {
            int y = LP_BAR_H + 2 + i * LP_ROW_H - st->scroll_y;
            if (y + LP_ROW_H < LP_BAR_H || y > h) continue;

            if (i % 2 == 1) {
                RECT rr = { 2, y, w - 10, y + LP_ROW_H };
                HBRUSH ab = CreateSolidBrush(c->bg_surface_alt);
                FillRect(memDC, &rr, ab);
                DeleteObject(ab);
            }

            const AntLogEntry *e = &st->entries[i];
            wchar_t tbuf[32], src[32];
            swprintf(tbuf, 32, L"%02u:%02u:%02u", e->ts.wHour, e->ts.wMinute, e->ts.wSecond);
            if (e->thread_idx < 0) ant_wstrcpy(src, 32, ant_tr(STR_LP_SRC_ENGINE));
            else swprintf(src, 32, L"Ant #%d", e->thread_idx + 1);

            SetTextColor(memDC, c->text_muted);
            RECT r0 = { 10, y, 76, y + LP_ROW_H };
            DrawTextW(memDC, tbuf, -1, &r0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            COLORREF src_col = (e->thread_idx >= 0) ? ant_thread_color(e->thread_idx) : c->accent;
            SetTextColor(memDC, src_col);
            RECT r1 = { 80, y, 168, y + LP_ROW_H };
            DrawTextW(memDC, src, -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            COLORREF msg_col = c->text_primary;
            if (e->level == ANT_LOG_OK) msg_col = c->status_ok;
            else if (e->level == ANT_LOG_WARN) msg_col = c->status_warn;
            else if (e->level == ANT_LOG_ERR) msg_col = c->status_error;
            SetTextColor(memDC, msg_col);
            RECT r2 = { 174, y, w - 14, y + LP_ROW_H };
            DrawTextW(memDC, e->msg, -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        int total_h = st->entry_count * LP_ROW_H;
        int view_h = h - LP_BAR_H - 6;
        if (total_h > view_h && view_h > 20) {
            int thumb_h = (view_h * view_h) / total_h;
            if (thumb_h < 22) thumb_h = 22;
            int thumb_y = LP_BAR_H + 3 + ((view_h - thumb_h) * st->scroll_y) / (total_h - view_h);
            RECT sb = { w - 7, thumb_y, w - 3, thumb_y + thumb_h };
            ant_gfx_round_rect(memDC, sb, 2.0f, c->border, c->border, 0.0f);
        }
    }

    SelectObject(memDC, of);
    SelectClipRgn(memDC, NULL);
    DeleteObject(clip);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static void populate_filter_combo(HWND hwndFilter, int cur_sel) {
    if (!hwndFilter) return;
    SendMessageW(hwndFilter, CB_RESETCONTENT, 0, 0);
    SendMessageW(hwndFilter, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_LP_FILTER_ALL));
    SendMessageW(hwndFilter, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_LP_FILTER_ENGINE));
    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        wchar_t lb[32];
        swprintf(lb, 32, ant_tr(STR_LP_FILTER_THREAD_FMT), i + 1);
        SendMessageW(hwndFilter, CB_ADDSTRING, 0, (LPARAM)lb);
    }
    if (cur_sel < 0 || cur_sel >= ANT_MAX_THREADS + 2) cur_sel = 0;
    SendMessageW(hwndFilter, CB_SETCURSEL, (WPARAM)cur_sel, 0);
}

static LRESULT CALLBACK log_panel_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    LogPanelState *st = (LogPanelState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            st = (LogPanelState *)calloc(1, sizeof(LogPanelState));
            st->filter_val = -2;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            st->hwndFilter = CreateWindowExW(0, L"COMBOBOX", NULL,
                                             WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                             10, 6, 152, 240, hwnd, (HMENU)IDC_LOG_FILTER, g_app.hInstance, NULL);
            SendMessageW(st->hwndFilter, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            populate_filter_combo(st->hwndFilter, 0);

            st->hwndClear = CreateWindowExW(0, L"BUTTON", ant_tr(STR_LP_BTN_CLEAR),
                                            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                            170, 6, 82, 22, hwnd, (HMENU)IDC_LOG_CLEAR, g_app.hInstance, NULL);
            return 0;
        }
        case WM_SIZE:
            if (st) {
                clamp_log_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (st) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                st->scroll_y -= (delta / WHEEL_DELTA) * LP_ROW_H * 3;
                clamp_log_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_log_panel(hwnd, st);
            return 0;
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis->CtlID == IDC_LOG_CLEAR) {
                const AntThemeColors *c = ant_theme_colors();
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                COLORREF bg = pressed ? c->btn_pressed : c->btn_bg;
                ant_gfx_round_rect(dis->hDC, dis->rcItem, ant_theme_is_dark() ? 4.0f : 2.0f, bg, c->btn_border, 1.0f);
                SetBkMode(dis->hDC, TRANSPARENT);
                HGDIOBJ of = SelectObject(dis->hDC, g_app.hFontSmall);
                SetTextColor(dis->hDC, c->text_primary);
                DrawTextW(dis->hDC, ant_tr(STR_LP_BTN_CLEAR), -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, of);
                return TRUE;
            }
            break;
        }
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLOREDIT: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, c->text_primary);
            SetBkColor(hdc, c->bg_surface);
            return (LRESULT)ant_theme_brush_surface();
        }
        case WM_COMMAND:
            if (st) {
                if (LOWORD(wParam) == IDC_LOG_FILTER && HIWORD(wParam) == CBN_SELCHANGE) {
                    int sel = (int)SendMessageW(st->hwndFilter, CB_GETCURSEL, 0, 0);
                    st->filter_val = sel - 2;
                    reload_log_entries(hwnd, st, g_app.selected_task_id, true);
                } else if (LOWORD(wParam) == IDC_LOG_CLEAR) {
                    if (g_app.selected_task_id > 0 && ant_tm_clear_task_logs(&g_app.tm, g_app.selected_task_id)) {
                        reload_log_entries(hwnd, st, g_app.selected_task_id, true);
                    }
                }
            }
            return 0;
        case WM_DESTROY:
            if (st) {
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_log_panel_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = log_panel_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_LOG_PANEL_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_log_panel_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(0, ANT_LOG_PANEL_CLASS, L"",
                           WS_CHILD | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_log_panel_apply_theme(HWND hwnd) {
    if (!hwnd) return;
    LogPanelState *st = (LogPanelState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (st && st->hwndClear) InvalidateRect(st->hwndClear, NULL, TRUE);
    InvalidateRect(hwnd, NULL, FALSE);
}

void ant_log_panel_refresh_language(HWND hwnd) {
    if (!hwnd) return;
    LogPanelState *st = (LogPanelState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    if (st->hwndFilter) {
        int cur_sel = (int)SendMessageW(st->hwndFilter, CB_GETCURSEL, 0, 0);
        populate_filter_combo(st->hwndFilter, cur_sel);
    }
    if (st->hwndClear) {
        SetWindowTextW(st->hwndClear, ant_tr(STR_LP_BTN_CLEAR));
        InvalidateRect(st->hwndClear, NULL, TRUE);
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

void ant_log_panel_refresh(HWND hwnd, uint32_t task_id, bool force) {
    if (!hwnd) return;
    LogPanelState *st = (LogPanelState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;

    uint64_t seq = (task_id > 0) ? ant_tm_task_latest_log_seq(&g_app.tm, task_id) : 0;
    if (!force && task_id == st->last_task_id && seq == st->last_seq) return;
    st->last_task_id = task_id;
    st->last_seq = seq;
    reload_log_entries(hwnd, st, task_id, true);
}
