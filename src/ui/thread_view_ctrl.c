#include "ui/thread_view_ctrl.h"
#include "app.h"
#include "util/url_parser.h"

#define TV_HEADER_H 24
#define TV_ROW_H    28

typedef struct {
    AntTaskSnapshot snap;
    bool has_task;
    int scroll_y;
} ThreadViewState;

static void update_scrollbar(HWND hwnd, ThreadViewState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int view_h = (rc.bottom - rc.top) - TV_HEADER_H;
    if (view_h < 1) view_h = 1;

    int rows = (st->has_task) ? st->snap.configured_threads : 0;
    int content_h = rows * TV_ROW_H + 6;
    if (content_h < view_h) content_h = view_h;

    if (st->scroll_y > content_h - view_h) {
        st->scroll_y = content_h - view_h;
    }
    if (st->scroll_y < 0) st->scroll_y = 0;

    SCROLLINFO si;
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = content_h - 1;
    si.nPage = (UINT)view_h;
    si.nPos = st->scroll_y;
    SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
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

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    HBRUSH bgBr = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(memDC, &rc, bgBr);
    DeleteObject(bgBr);

    /* Column X layout */
    int col_ant_w   = 82;
    int col_range_w = 152;
    int col_speed_w = 88;
    int col_moved_w = 84;
    int col_stat_w  = 155;
    int col_prog_w  = w - (col_ant_w + col_range_w + col_speed_w + col_moved_w + col_stat_w);
    if (col_prog_w < 120) col_prog_w = 120;

    int x0 = 0;
    int x1 = x0 + col_ant_w;
    int x2 = x1 + col_range_w;
    int x3 = x2 + col_prog_w;
    int x4 = x3 + col_speed_w;
    int x5 = x4 + col_moved_w;

    SetBkMode(memDC, TRANSPARENT);

    /* Draw rows first (clipped below header) */
    if (!st->has_task || st->snap.configured_threads <= 0) {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, RGB(125, 135, 148));
        RECT mr = { 0, TV_HEADER_H, w, h };
        DrawTextW(memDC, L"选择下载任务后，这里将实时展示每一个蚂蚁线程的独立进度、区间与速度。", -1,
                  &mr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    } else {
        HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(234, 238, 243));
        HPEN barBorder = CreatePen(PS_SOLID, 1, RGB(178, 188, 200));
        HBRUSH altBr = CreateSolidBrush(RGB(248, 250, 252));
        HBRUSH barBg = CreateSolidBrush(RGB(235, 239, 244));

        for (int i = 0; i < st->snap.configured_threads; i++) {
            int y = TV_HEADER_H + i * TV_ROW_H - st->scroll_y;
            if (y + TV_ROW_H < TV_HEADER_H || y > h) continue;

            const AntThreadSnapshot *ts = &st->snap.threads[i];
            if (i % 2 == 1) {
                RECT rr = { 0, y, w, y + TV_ROW_H };
                FillRect(memDC, &rr, altBr);
            }

            /* Bottom divider */
            HGDIOBJ op = SelectObject(memDC, gridPen);
            MoveToEx(memDC, 0, y + TV_ROW_H - 1, NULL);
            LineTo(memDC, w, y + TV_ROW_H - 1);
            SelectObject(memDC, op);

            /* Col 0: Colored badge + Ant #N */
            COLORREF tc = ant_thread_color(i);
            HBRUSH dotBr = CreateSolidBrush(tc);
            RECT dotRc = { x0 + 10, y + 8, x0 + 21, y + 19 };
            FillRect(memDC, &dotRc, dotBr);
            DeleteObject(dotBr);

            HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
            SetTextColor(memDC, RGB(35, 45, 58));
            wchar_t ant_lbl[32];
            swprintf(ant_lbl, 32, L"Ant #%d", i + 1);
            RECT r0 = { x0 + 26, y, x1 - 4, y + TV_ROW_H };
            DrawTextW(memDC, ant_lbl, -1, &r0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            /* Col 1: Segment byte range */
            SelectObject(memDC, g_app.hFontSmall);
            SetTextColor(memDC, RGB(75, 88, 102));
            wchar_t rng_txt[64];
            if (ts->seg_end == UINT64_MAX) {
                ant_wstrcpy(rng_txt, 64, L"0 B - 未知");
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

            /* Col 2: Individual Thread Progress Bar */
            double pct = 0.0;
            if (st->snap.status == TASK_COMPLETED || ts->state == THR_DONE) {
                pct = 100.0;
            } else if (ts->seg_end != UINT64_MAX && ts->seg_end >= ts->seg_start) {
                uint64_t seg_len = (ts->seg_end - ts->seg_start) + 1;
                uint64_t seg_done = (ts->seg_current > ts->seg_start) ? (ts->seg_current - ts->seg_start) : 0;
                if (seg_done > seg_len) seg_done = seg_len;
                pct = (seg_len > 0) ? ((double)seg_done * 100.0 / (double)seg_len) : 0.0;
            }

            RECT barRc = { x2 + 6, y + 5, x3 - 8, y + TV_ROW_H - 5 };
            if (barRc.right > barRc.left + 10) {
                HGDIOBJ ob = SelectObject(memDC, barBg);
                op = SelectObject(memDC, barBorder);
                Rectangle(memDC, barRc.left, barRc.top, barRc.right, barRc.bottom);
                SelectObject(memDC, ob);
                SelectObject(memDC, op);

                int inner_w = (barRc.right - barRc.left) - 2;
                int fill_w = (int)((double)inner_w * pct / 100.0);
                if (fill_w > 0) {
                    COLORREF bar_col = tc;
                    if (ts->state == THR_DONE || st->snap.status == TASK_COMPLETED) {
                        bar_col = RGB(46, 184, 92);
                    } else if (ts->state == THR_ERROR) {
                        bar_col = RGB(220, 68, 68);
                    } else if (ts->state == THR_RETRY_WAIT) {
                        bar_col = RGB(230, 155, 40);
                    } else if (ts->state == THR_PAUSED || ts->state == THR_IDLE) {
                        bar_col = RGB(150, 165, 180);
                    }
                    HBRUSH fillBr = CreateSolidBrush(bar_col);
                    RECT fr = { barRc.left + 1, barRc.top + 1, barRc.left + 1 + fill_w, barRc.bottom - 1 };
                    FillRect(memDC, &fr, fillBr);
                    DeleteObject(fillBr);
                }

                wchar_t pct_txt[32];
                swprintf(pct_txt, 32, L"%.1f%%", pct);
                SetTextColor(memDC, (pct > 55.0) ? RGB(255, 255, 255) : RGB(35, 45, 58));
                DrawTextW(memDC, pct_txt, -1, &barRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            /* Col 3: Thread instant speed */
            wchar_t spd_txt[32];
            ant_format_speed(ts->speed_bps, spd_txt, 32);
            SetTextColor(memDC, (ts->speed_bps > 1.0) ? RGB(0, 105, 192) : RGB(130, 140, 150));
            RECT r3 = { x3 + 4, y, x4 - 6, y + TV_ROW_H };
            DrawTextW(memDC, spd_txt, -1, &r3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 4: Cumulative transferred by this thread */
            wchar_t mv_txt[32];
            ant_format_bytes(ts->total_bytes, mv_txt, 32);
            SetTextColor(memDC, RGB(60, 70, 82));
            RECT r4 = { x4 + 4, y, x5 - 6, y + TV_ROW_H };
            DrawTextW(memDC, mv_txt, -1, &r4, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 5: Status text */
            if (ts->state == THR_ERROR) SetTextColor(memDC, RGB(205, 45, 45));
            else if (ts->state == THR_RETRY_WAIT) SetTextColor(memDC, RGB(200, 115, 0));
            else if (ts->state == THR_DONE) SetTextColor(memDC, RGB(30, 140, 65));
            else if (ts->state == THR_DOWNLOADING) SetTextColor(memDC, RGB(0, 105, 192));
            else SetTextColor(memDC, RGB(100, 110, 125));

            RECT r5 = { x5 + 8, y, w - 6, y + TV_ROW_H };
            DrawTextW(memDC, ts->status_text, -1, &r5, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(memDC, of);
        }

        DeleteObject(gridPen);
        DeleteObject(barBorder);
        DeleteObject(altBr);
        DeleteObject(barBg);
    }

    /* Draw sticky table header on top */
    RECT hdrRc = { 0, 0, w, TV_HEADER_H };
    HBRUSH hdrBr = CreateSolidBrush(RGB(238, 241, 246));
    FillRect(memDC, &hdrRc, hdrBr);
    DeleteObject(hdrBr);

    HPEN hPen = CreatePen(PS_SOLID, 1, RGB(204, 212, 222));
    HGDIOBJ op = SelectObject(memDC, hPen);
    MoveToEx(memDC, 0, TV_HEADER_H - 1, NULL);
    LineTo(memDC, w, TV_HEADER_H - 1);
    int sep_x[] = { x1, x2, x3, x4, x5 };
    for (int k = 0; k < 5; k++) {
        MoveToEx(memDC, sep_x[k], 3, NULL);
        LineTo(memDC, sep_x[k], TV_HEADER_H - 4);
    }
    SelectObject(memDC, op);
    DeleteObject(hPen);

    HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, RGB(48, 58, 72));
    RECT h0 = { x0 + 10, 0, x1 - 4, TV_HEADER_H };
    RECT h1 = { x1 + 6,  0, x2 - 4, TV_HEADER_H };
    RECT h2 = { x2 + 6,  0, x3 - 6, TV_HEADER_H };
    RECT h3 = { x3 + 4,  0, x4 - 6, TV_HEADER_H };
    RECT h4 = { x4 + 4,  0, x5 - 6, TV_HEADER_H };
    RECT h5 = { x5 + 8,  0, w - 6,  TV_HEADER_H };
    DrawTextW(memDC, L"线程",     -1, &h0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, L"负责区间", -1, &h1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, L"单线程进度", -1, &h2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, L"线程速度", -1, &h3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, L"累计搬运", -1, &h4, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, L"当前状态", -1, &h5, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDC, of);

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
                update_scrollbar(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_VSCROLL:
            if (st) {
                SCROLLINFO si;
                memset(&si, 0, sizeof(si));
                si.cbSize = sizeof(si);
                si.fMask = SIF_ALL;
                GetScrollInfo(hwnd, SB_VERT, &si);
                int pos = si.nPos;
                switch (LOWORD(wParam)) {
                    case SB_LINEUP:        pos -= TV_ROW_H; break;
                    case SB_LINEDOWN:      pos += TV_ROW_H; break;
                    case SB_PAGEUP:        pos -= (int)si.nPage; break;
                    case SB_PAGEDOWN:      pos += (int)si.nPage; break;
                    case SB_THUMBTRACK:    pos = si.nTrackPos; break;
                    default: break;
                }
                st->scroll_y = pos;
                update_scrollbar(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (st) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                st->scroll_y -= (delta / WHEEL_DELTA) * TV_ROW_H * 2;
                update_scrollbar(hwnd, st);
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
    return CreateWindowExW(WS_EX_CLIENTEDGE, ANT_THREAD_VIEW_CLASS, L"",
                           WS_CHILD | WS_VSCROLL | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_thread_view_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task) {
    if (!hwnd) return;
    ThreadViewState *st = (ThreadViewState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    bool count_changed = (!st->has_task != !has_task) ||
                         (has_task && snap && st->snap.configured_threads != snap->configured_threads);
    st->has_task = has_task;
    if (has_task && snap) {
        st->snap = *snap;
    }
    if (count_changed) {
        update_scrollbar(hwnd, st);
    }
    InvalidateRect(hwnd, NULL, FALSE);
}
