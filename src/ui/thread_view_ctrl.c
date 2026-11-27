#include "ui/thread_view_ctrl.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define TV_HEADER_H 32
#define TV_ROW_H    34

typedef struct {
    AntTaskSnapshot snap;
    bool has_task;
    int scroll_y;
} ThreadViewState;

static void clamp_tv_scroll(HWND hwnd, ThreadViewState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int view_h = (rc.bottom - rc.top) - TV_HEADER_H - 4;
    if (view_h < 1) view_h = 1;
    int rows = st->has_task ? st->snap.configured_threads : 0;
    int content_h = rows * TV_ROW_H;
    int max_s = content_h - view_h;
    if (max_s < 0) max_s = 0;
    if (st->scroll_y > max_s) st->scroll_y = max_s;
    if (st->scroll_y < 0) st->scroll_y = 0;
}

static void paint_thread_view(HWND hwnd, ThreadViewState *st) {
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

    int pad_r = (st->has_task && st->snap.configured_threads * TV_ROW_H > h - TV_HEADER_H) ? 12 : 6;
    int col_ant_w   = 90;
    int col_range_w = 156;
    int col_speed_w = 90;
    int col_moved_w = 92;
    int col_stat_w  = 146;
    int col_prog_w  = w - (col_ant_w + col_range_w + col_speed_w + col_moved_w + col_stat_w + pad_r + 6);
    if (col_prog_w < 120) col_prog_w = 120;

    int x0 = 4;
    int x1 = x0 + col_ant_w;
    int x2 = x1 + col_range_w;
    int x3 = x2 + col_prog_w;
    int x4 = x3 + col_speed_w;
    int x5 = x4 + col_moved_w;

    SetBkMode(memDC, TRANSPARENT);

    HRGN clip = CreateRectRgn(1, TV_HEADER_H, w - 1, h - 1);
    SelectClipRgn(memDC, clip);

    if (!st->has_task || st->snap.configured_threads <= 0) {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, c->text_muted);
        RECT mr = { 0, TV_HEADER_H, w, h };
        DrawTextW(memDC, ant_tr(STR_TV_EMPTY), -1,
                  &mr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    } else {
        HPEN gridPen = CreatePen(PS_SOLID, 1, c->grid_line);

        for (int i = 0; i < st->snap.configured_threads; i++) {
            int y = TV_HEADER_H + i * TV_ROW_H - st->scroll_y;
            if (y + TV_ROW_H < TV_HEADER_H || y > h) continue;

            const AntThreadSnapshot *ts = &st->snap.threads[i];
            if (i % 2 == 1) {
                RECT rr = { 2, y, w - pad_r, y + TV_ROW_H };
                HBRUSH altBr = CreateSolidBrush(c->bg_surface_alt);
                FillRect(memDC, &rr, altBr);
                DeleteObject(altBr);
            }

            HGDIOBJ op = SelectObject(memDC, gridPen);
            MoveToEx(memDC, 12, y + TV_ROW_H - 1, NULL);
            LineTo(memDC, w - pad_r - 8, y + TV_ROW_H - 1);
            SelectObject(memDC, op);

            /* Col 0: Smooth rounded color badge + Ant #N */
            COLORREF tc = ant_thread_color(i);
            RECT dotRc = { x0 + 10, y + 10, x0 + 24, y + 24 };
            ant_gfx_round_rect(memDC, dotRc, 3.5f, tc, tc, 0.0f);

            HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
            SetTextColor(memDC, c->text_primary);
            wchar_t ant_lbl[32];
            swprintf(ant_lbl, 32, L"Ant #%d", i + 1);
            RECT r0 = { x0 + 30, y, x1 - 4, y + TV_ROW_H };
            DrawTextW(memDC, ant_lbl, -1, &r0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            /* Col 1: Byte range */
            SelectObject(memDC, g_app.hFontSmall);
            SetTextColor(memDC, c->text_secondary);
            wchar_t rng_txt[64];
            if (ts->seg_end == UINT64_MAX) {
                ant_wstrcpy(rng_txt, 64, ant_tr(STR_TV_RANGE_UNKNOWN));
            } else if (ts->seg_end >= ts->seg_start && (ts->seg_end > 0 || ts->seg_current > 0)) {
                wchar_t b1[28], b2[28];
                ant_format_bytes(ts->seg_start, b1, 28);
                ant_format_bytes(ts->seg_end + 1, b2, 28);
                swprintf(rng_txt, 64, L"%ls - %ls", b1, b2);
            } else {
                ant_wstrcpy(rng_txt, 64, L"--");
            }
            RECT r1 = { x1 + 6, y, x2 - 4, y + TV_ROW_H };
            DrawTextW(memDC, rng_txt, -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            /* Col 2: Silky-smooth anti-aliased progress bar */
            double pct = 0.0;
            if (st->snap.status == TASK_COMPLETED || ts->state == THR_DONE) {
                pct = 100.0;
            } else if (ts->seg_end != UINT64_MAX && ts->seg_end >= ts->seg_start) {
                uint64_t seg_len = (ts->seg_end - ts->seg_start) + 1;
                uint64_t seg_done = (ts->seg_current > ts->seg_start) ? (ts->seg_current - ts->seg_start) : 0;
                if (seg_done > seg_len) seg_done = seg_len;
                pct = (seg_len > 0) ? ((double)seg_done * 100.0 / (double)seg_len) : 0.0;
            }

            RECT barRc = { x2 + 8, y + 8, x3 - 8, y + TV_ROW_H - 8 };
            if (barRc.right > barRc.left + 12) {
                float brad = dark ? 6.0f : 3.0f;
                ant_gfx_round_rect(memDC, barRc, brad, c->progress_track,
                                   dark ? c->progress_track : c->border, dark ? 0.0f : 1.0f);

                int bw = barRc.right - barRc.left;
                int fw = (int)((double)bw * pct / 100.0);
                if (fw > 0) {
                    if (fw < 10 && pct > 0.1) fw = 10;
                    if (fw > bw) fw = bw;
                    COLORREF bar_col = tc;
                    if (ts->state == THR_DONE || st->snap.status == TASK_COMPLETED) bar_col = c->progress_done;
                    else if (ts->state == THR_ERROR) bar_col = c->status_error;
                    else if (ts->state == THR_RETRY_WAIT) bar_col = c->status_warn;
                    else if (ts->state == THR_PAUSED || ts->state == THR_IDLE) bar_col = c->progress_paused;

                    RECT fr = { barRc.left, barRc.top, barRc.left + fw, barRc.bottom };
                    ant_gfx_round_rect(memDC, fr, brad, bar_col, bar_col, 0.0f);
                }

                wchar_t pct_txt[32];
                swprintf(pct_txt, 32, L"%.1f%%", pct);
                SetTextColor(memDC, (dark || pct > 52.0) ? RGB(255, 255, 255) : c->text_primary);
                DrawTextW(memDC, pct_txt, -1, &barRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            /* Col 3: Speed */
            wchar_t spd_txt[32];
            ant_format_speed(ts->speed_bps, spd_txt, 32);
            SetTextColor(memDC, (ts->speed_bps > 1.0) ? c->accent : c->text_muted);
            RECT r3 = { x3 + 4, y, x4 - 6, y + TV_ROW_H };
            DrawTextW(memDC, spd_txt, -1, &r3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 4: Cumulative transferred */
            wchar_t mv_txt[32];
            ant_format_bytes(ts->total_bytes, mv_txt, 32);
            SetTextColor(memDC, c->text_secondary);
            RECT r4 = { x4 + 4, y, x5 - 6, y + TV_ROW_H };
            DrawTextW(memDC, mv_txt, -1, &r4, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 5: Status Pill */
            COLORREF pill_bg = c->badge_bg;
            COLORREF pill_fg = c->text_secondary;
            if (dark) {
                if (ts->state == THR_DONE) { pill_bg = RGB(20, 83, 45); pill_fg = RGB(134, 239, 172); }
                else if (ts->state == THR_DOWNLOADING) {
                    if (wcsstr(ts->status_text, L"窃取") != NULL || wcsstr(ts->status_text, L"Steal") != NULL) { pill_bg = RGB(88, 28, 135); pill_fg = RGB(233, 213, 255); }
                    else { pill_bg = RGB(12, 74, 110); pill_fg = RGB(125, 211, 252); }
                } else if (ts->state == THR_RETRY_WAIT) { pill_bg = RGB(113, 63, 18); pill_fg = RGB(253, 224, 71); }
                else if (ts->state == THR_ERROR) { pill_bg = RGB(127, 29, 29); pill_fg = RGB(252, 165, 165); }
                RECT pillRc = { x5 + 10, y + 6, w - pad_r - 8, y + TV_ROW_H - 6 };
                ant_gfx_round_rect(memDC, pillRc, 6.0f, pill_bg, pill_bg, 0.0f);
                SetTextColor(memDC, pill_fg);
                DrawTextW(memDC, ts->status_text, -1, &pillRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            } else {
                if (ts->state == THR_ERROR) SetTextColor(memDC, c->status_error);
                else if (ts->state == THR_RETRY_WAIT) SetTextColor(memDC, c->status_warn);
                else if (ts->state == THR_DONE) SetTextColor(memDC, c->status_ok);
                else if (ts->state == THR_DOWNLOADING) SetTextColor(memDC, c->accent);
                else SetTextColor(memDC, c->text_secondary);
                RECT r5 = { x5 + 8, y, w - pad_r - 4, y + TV_ROW_H };
                DrawTextW(memDC, ts->status_text, -1, &r5, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            }

            SelectObject(memDC, of);
        }

        DeleteObject(gridPen);

        /* Sleek thin custom scrollbar */
        int total_h = st->snap.configured_threads * TV_ROW_H;
        int view_h = h - TV_HEADER_H - 6;
        if (total_h > view_h && view_h > 20) {
            int thumb_h = (view_h * view_h) / total_h;
            if (thumb_h < 24) thumb_h = 24;
            int thumb_y = TV_HEADER_H + 3 + ((view_h - thumb_h) * st->scroll_y) / (total_h - view_h);
            RECT sb = { w - 7, thumb_y, w - 3, thumb_y + thumb_h };
            ant_gfx_round_rect(memDC, sb, 2.0f, c->border, c->border, 0.0f);
        }
    }

    SelectClipRgn(memDC, NULL);
    DeleteObject(clip);

    /* Header row */
    RECT hdrRc = { 1, 1, w - 1, TV_HEADER_H };
    HBRUSH hdrBr = CreateSolidBrush(c->bg_header);
    FillRect(memDC, &hdrRc, hdrBr);
    DeleteObject(hdrBr);

    HPEN hPen = CreatePen(PS_SOLID, 1, c->border);
    HGDIOBJ op = SelectObject(memDC, hPen);
    MoveToEx(memDC, 1, TV_HEADER_H - 1, NULL);
    LineTo(memDC, w - 1, TV_HEADER_H - 1);
    SelectObject(memDC, op);
    DeleteObject(hPen);

    HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, c->text_secondary);
    RECT h0 = { x0 + 10, 0, x1 - 4, TV_HEADER_H };
    RECT h1 = { x1 + 6,  0, x2 - 4, TV_HEADER_H };
    RECT h2 = { x2 + 8,  0, x3 - 8, TV_HEADER_H };
    RECT h3 = { x3 + 4,  0, x4 - 6, TV_HEADER_H };
    RECT h4 = { x4 + 4,  0, x5 - 6, TV_HEADER_H };
    RECT h5 = { x5 + 10, 0, w - pad_r - 6, TV_HEADER_H };
    DrawTextW(memDC, ant_tr(STR_TV_COL_THREAD),      -1, &h0, DT_LEFT   | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TV_COL_RANGE),       -1, &h1, DT_LEFT   | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TV_COL_PROGRESS),    -1, &h2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TV_COL_SPEED),       -1, &h3, DT_RIGHT  | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TV_COL_TRANSFERRED), -1, &h4, DT_RIGHT  | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TV_COL_STATUS),      -1, &h5, dark ? (DT_CENTER | DT_VCENTER | DT_SINGLELINE)
                                                                   : (DT_LEFT | DT_VCENTER | DT_SINGLELINE));
    SelectObject(memDC, of);

    ant_gfx_round_rect_alpha(memDC, rc, dark ? 7.0f : 3.0f, 0, ant_argb(255, c->border), 1.0f);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK thread_view_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    ThreadViewState *st = (ThreadViewState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE:
            st = (ThreadViewState *)calloc(1, sizeof(ThreadViewState));
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            return 0;
        case WM_SIZE:
            if (st) {
                clamp_tv_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (st) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                st->scroll_y -= (delta / WHEEL_DELTA) * TV_ROW_H * 2;
                clamp_tv_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_thread_view(hwnd, st);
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

bool ant_thread_view_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = thread_view_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_THREAD_VIEW_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_thread_view_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(0, ANT_THREAD_VIEW_CLASS, L"",
                           WS_CHILD | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_thread_view_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task) {
    if (!hwnd) return;
    ThreadViewState *st = (ThreadViewState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    st->has_task = has_task;
    if (has_task && snap) st->snap = *snap;
    clamp_tv_scroll(hwnd, st);
    InvalidateRect(hwnd, NULL, FALSE);
}
