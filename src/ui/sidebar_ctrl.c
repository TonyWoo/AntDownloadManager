#include "ui/sidebar_ctrl.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "util/i18n.h"

#define SB_ITEM_COUNT 5
#define SB_TOP_PAD    10
#define SB_ITEM_H     36
#define SB_ITEM_GAP   4

typedef struct {
    AntCategory selected;
    int hover_idx;
    int counts[SB_ITEM_COUNT];
    bool tracking;
} SidebarState;

static void draw_category_icon(HDC hdc, int idx, int cx, int cy, COLORREF col) {
    float x = (float)cx;
    float y = (float)cy;
    switch (idx) {
        case CAT_ALL:
            for (int r = -1; r <= 1; r++) {
                float yy = y + (float)(r * 4.5f);
                ant_gfx_fill_circle(hdc, x - 5.5f, yy, 1.3f, col);
                ant_gfx_draw_line(hdc, x - 2.0f, yy, x + 6.5f, yy, col, 1.7f);
            }
            break;
        case CAT_DOWNLOADING:
            ant_gfx_draw_line(hdc, x, y - 6.0f, x, y + 2.5f, col, 1.8f);
            ant_gfx_draw_line(hdc, x - 3.8f, y - 1.0f, x, y + 3.0f, col, 1.8f);
            ant_gfx_draw_line(hdc, x + 3.8f, y - 1.0f, x, y + 3.0f, col, 1.8f);
            ant_gfx_draw_line(hdc, x - 6.0f, y + 4.0f, x - 6.0f, y + 6.0f, col, 1.7f);
            ant_gfx_draw_line(hdc, x - 6.0f, y + 6.0f, x + 6.0f, y + 6.0f, col, 1.7f);
            ant_gfx_draw_line(hdc, x + 6.0f, y + 4.0f, x + 6.0f, y + 6.0f, col, 1.7f);
            break;
        case CAT_PAUSED:
            ant_gfx_draw_circle(hdc, x, y, 6.8f, col, 1.5f);
            ant_gfx_draw_line(hdc, x - 2.2f, y - 3.0f, x - 2.2f, y + 3.0f, col, 1.8f);
            ant_gfx_draw_line(hdc, x + 2.2f, y - 3.0f, x + 2.2f, y + 3.0f, col, 1.8f);
            break;
        case CAT_COMPLETED:
            ant_gfx_draw_circle(hdc, x, y, 6.8f, col, 1.5f);
            ant_gfx_draw_line(hdc, x - 3.5f, y + 0.2f, x - 1.0f, y + 2.8f, col, 1.8f);
            ant_gfx_draw_line(hdc, x - 1.0f, y + 2.8f, x + 4.0f, y - 2.6f, col, 1.8f);
            break;
        case CAT_ERROR:
            ant_gfx_draw_circle(hdc, x, y, 6.8f, col, 1.5f);
            ant_gfx_draw_line(hdc, x - 2.8f, y - 2.8f, x + 2.8f, y + 2.8f, col, 1.7f);
            ant_gfx_draw_line(hdc, x + 2.8f, y - 2.8f, x - 2.8f, y + 2.8f, col, 1.7f);
            break;
    }
}

static void paint_sidebar(HWND hwnd, SidebarState *st) {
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

    /* Background */
    HBRUSH bgBr = CreateSolidBrush(c->bg_sidebar);
    FillRect(memDC, &rc, bgBr);
    DeleteObject(bgBr);

    /* Right subtle divider line */
    HPEN divPen = CreatePen(PS_SOLID, 1, c->border);
    HGDIOBJ op = SelectObject(memDC, divPen);
    MoveToEx(memDC, w - 1, 0, NULL);
    LineTo(memDC, w - 1, h);
    SelectObject(memDC, op);
    DeleteObject(divPen);

    const wchar_t *labels[SB_ITEM_COUNT] = {
        ant_tr(STR_CAT_ALL),
        ant_tr(STR_CAT_DOWNLOADING),
        ant_tr(STR_CAT_PAUSED),
        ant_tr(STR_CAT_COMPLETED),
        ant_tr(STR_CAT_ERROR)
    };

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontUI);

    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        int y = SB_TOP_PAD + i * (SB_ITEM_H + SB_ITEM_GAP);
        RECT itemRc = { 8, y, w - 9, y + SB_ITEM_H };
        bool is_sel = ((int)st->selected == i);
        bool is_hov = (st->hover_idx == i);

        if (is_sel) {
            ant_draw_round_rect(memDC, itemRc, 6, c->bg_selected, c->bg_selected, 0);
            /* Crisp left accent pill bar */
            RECT bar = { itemRc.left + 2, itemRc.top + 8, itemRc.left + 5, itemRc.bottom - 8 };
            ant_draw_round_rect(memDC, bar, 2, c->accent, c->accent, 0);
        } else if (is_hov) {
            ant_draw_round_rect(memDC, itemRc, 6, c->bg_hover, c->bg_hover, 0);
        }

        /* Distinct icon color per category */
        COLORREF icon_col = c->text_secondary;
        if (i == CAT_ALL)         icon_col = is_sel ? c->accent : c->text_secondary;
        else if (i == CAT_DOWNLOADING) icon_col = c->accent;
        else if (i == CAT_PAUSED) icon_col = is_sel ? c->status_warn : c->text_secondary;
        else if (i == CAT_COMPLETED) icon_col = c->progress_done;
        else if (i == CAT_ERROR)  icon_col = (st->counts[i] > 0 || is_sel) ? c->status_error : c->text_secondary;

        draw_category_icon(memDC, i, itemRc.left + 20, (itemRc.top + itemRc.bottom) / 2, icon_col);

        /* Label */
        SelectObject(memDC, is_sel ? g_app.hFontBold : g_app.hFontUI);
        SetTextColor(memDC, is_sel ? c->text_primary : c->text_secondary);
        RECT txtRc = { itemRc.left + 36, itemRc.top, itemRc.right - 34, itemRc.bottom };
        DrawTextW(memDC, labels[i], -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        /* Right count pill badge */
        wchar_t cnt_str[16];
        swprintf(cnt_str, 16, L"%d", st->counts[i]);
        RECT badgeRc = { itemRc.right - 30, itemRc.top + 9, itemRc.right - 8, itemRc.bottom - 9 };
        COLORREF bbg = is_sel ? c->badge_active_bg : c->badge_bg;
        COLORREF bfg = is_sel ? c->badge_active_text : c->badge_text;
        ant_draw_round_rect(memDC, badgeRc, 8, bbg, bbg, 0);

        SelectObject(memDC, g_app.hFontSmall);
        SetTextColor(memDC, bfg);
        DrawTextW(memDC, cnt_str, -1, &badgeRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(memDC, oldFont);
    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static int hit_test_item(int my) {
    if (my < SB_TOP_PAD) return -1;
    int step = SB_ITEM_H + SB_ITEM_GAP;
    int idx = (my - SB_TOP_PAD) / step;
    int rem = (my - SB_TOP_PAD) % step;
    if (idx >= 0 && idx < SB_ITEM_COUNT && rem <= SB_ITEM_H) {
        return idx;
    }
    return -1;
}

static LRESULT CALLBACK sidebar_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SidebarState *st = (SidebarState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE:
            st = (SidebarState *)calloc(1, sizeof(SidebarState));
            st->hover_idx = -1;
            st->selected = CAT_ALL;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            return 0;
        case WM_MOUSEMOVE:
            if (st) {
                if (!st->tracking) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    st->tracking = true;
                }
                int idx = hit_test_item(GET_Y_LPARAM(lParam));
                if (idx != st->hover_idx) {
                    st->hover_idx = idx;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking = false;
                if (st->hover_idx != -1) {
                    st->hover_idx = -1;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (st) {
                int idx = hit_test_item(GET_Y_LPARAM(lParam));
                if (idx >= 0 && idx < SB_ITEM_COUNT && (int)st->selected != idx) {
                    st->selected = (AntCategory)idx;
                    InvalidateRect(hwnd, NULL, FALSE);
                    HWND parent = GetParent(hwnd);
                    if (parent) {
                        PostMessageW(parent, WM_APP_SIDEBAR_SELECT, (WPARAM)idx, 0);
                    }
                }
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_sidebar(hwnd, st);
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

bool ant_sidebar_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = sidebar_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = ANT_SIDEBAR_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_sidebar_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(0, ANT_SIDEBAR_CLASS, L"",
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                           0, 0, 160, 300, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_sidebar_set_counts(HWND hwnd, int c_all, int c_dl, int c_pause, int c_done, int c_err) {
    if (!hwnd) return;
    SidebarState *st = (SidebarState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    int next[SB_ITEM_COUNT] = { c_all, c_dl, c_pause, c_done, c_err };
    if (memcmp(st->counts, next, sizeof(next)) != 0) {
        memcpy(st->counts, next, sizeof(next));
        InvalidateRect(hwnd, NULL, FALSE);
    }
}

void ant_sidebar_set_selected(HWND hwnd, AntCategory cat) {
    if (!hwnd) return;
    SidebarState *st = (SidebarState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    if (st->selected != cat) {
        st->selected = cat;
        InvalidateRect(hwnd, NULL, FALSE);
    }
}
