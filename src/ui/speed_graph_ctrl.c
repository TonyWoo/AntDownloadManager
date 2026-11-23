#include "ui/speed_graph_ctrl.h"
#include "app.h"
#include "util/url_parser.h"

typedef struct {
    AntTaskSnapshot snap;
    bool has_task;
} SpeedGraphState;

static void paint_speed_graph(HWND hwnd, SpeedGraphState *st) {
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

    HBRUSH bgBr = CreateSolidBrush(RGB(252, 253, 255));
    FillRect(memDC, &rc, bgBr);
    DeleteObject(bgBr);

    /* Header info bar */
    RECT hdrRc = { 0, 0, w, 26 };
    HBRUSH hdrBr = CreateSolidBrush(RGB(240, 243, 247));
    FillRect(memDC, &hdrRc, hdrBr);
    DeleteObject(hdrBr);

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, RGB(45, 58, 74));

    if (!st->has_task) {
        RECT mr = { 0, 28, w, h };
        DrawTextW(memDC, L"选择一个下载任务以查看最近 60 秒实时速度曲线。", -1,
                  &mr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        wchar_t s_cur[32], s_pk[32], s_eta[32], hdr_txt[192];
        ant_format_speed(st->snap.total_speed_bps, s_cur, 32);
        ant_format_speed(st->snap.peak_speed_bps, s_pk, 32);
        ant_format_eta(st->snap.eta_seconds, s_eta, 32);
        swprintf(hdr_txt, 192, L"当前速度: %ls    峰值速度: %ls    预计剩余: %ls    活动线程: %d / %d",
                 s_cur, s_pk, s_eta, st->snap.active_threads, st->snap.configured_threads);
        RECT tr = { 12, 3, w - 12, 24 };
        DrawTextW(memDC, hdr_txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        /* Chart area */
        int left = 68, top = 36, right = w - 16, bottom = h - 22;
        if (right > left + 40 && bottom > top + 30) {
            RECT plot = { left, top, right, bottom };
            HBRUSH plotBr = CreateSolidBrush(RGB(255, 255, 255));
            FillRect(memDC, &plot, plotBr);
            DeleteObject(plotBr);

            double max_val = 64.0 * 1024.0; /* minimum 64 KB/s scale */
            for (int i = 0; i < st->snap.speed_history_count; i++) {
                if (st->snap.speed_history[i] > max_val) max_val = st->snap.speed_history[i];
            }
            if (st->snap.total_speed_bps > max_val) max_val = st->snap.total_speed_bps;
            max_val *= 1.15;

            /* Horizontal gridlines + Y labels */
            HPEN gridPen = CreatePen(PS_DOT, 1, RGB(218, 224, 232));
            HGDIOBJ op = SelectObject(memDC, gridPen);
            for (int g = 0; g <= 4; g++) {
                int gy = top + (bottom - top) * g / 4;
                MoveToEx(memDC, left, gy, NULL);
                LineTo(memDC, right, gy);

                double val = max_val * (4 - g) / 4.0;
                wchar_t yl[32];
                ant_format_speed(val, yl, 32);
                SetTextColor(memDC, RGB(105, 118, 134));
                RECT yr = { 4, gy - 8, left - 6, gy + 8 };
                DrawTextW(memDC, yl, -1, &yr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            /* Vertical gridlines every 10s */
            for (int v = 1; v < 6; v++) {
                int gx = left + (right - left) * v / 6;
                MoveToEx(memDC, gx, top, NULL);
                LineTo(memDC, gx, bottom);
            }
            SelectObject(memDC, op);
            DeleteObject(gridPen);

            /* X-axis labels */
            SetTextColor(memDC, RGB(115, 128, 142));
            RECT xl1 = { left, bottom + 3, left + 60, h };
            RECT xl2 = { right - 60, bottom + 3, right, h };
            DrawTextW(memDC, L"-60s", -1, &xl1, DT_LEFT | DT_SINGLELINE);
            DrawTextW(memDC, L"现在", -1, &xl2, DT_RIGHT | DT_SINGLELINE);

            /* Plot polygon area + crisp stroke line */
            int n = st->snap.speed_history_count;
            if (n >= 2) {
                POINT pts[ANT_SPEED_HISTORY + 2];
                int plot_w = right - left;
                int plot_h = bottom - top;
                int start_slot = ANT_SPEED_HISTORY - n;

                for (int i = 0; i < n; i++) {
                    int slot = start_slot + i;
                    int px = left + (plot_w * slot) / (ANT_SPEED_HISTORY - 1);
                    double ratio = st->snap.speed_history[i] / max_val;
                    if (ratio < 0.0) ratio = 0.0;
                    if (ratio > 1.0) ratio = 1.0;
                    int py = bottom - (int)((double)plot_h * ratio);
                    pts[i].x = px;
                    pts[i].y = py;
                }
                pts[n].x = pts[n - 1].x;
                pts[n].y = bottom;
                pts[n + 1].x = pts[0].x;
                pts[n + 1].y = bottom;

                HBRUSH areaBr = CreateSolidBrush(RGB(210, 236, 220));
                HPEN nullPen = (HPEN)GetStockObject(NULL_PEN);
                HGDIOBJ ob = SelectObject(memDC, areaBr);
                op = SelectObject(memDC, nullPen);
                Polygon(memDC, pts, n + 2);
                SelectObject(memDC, ob);
                SelectObject(memDC, op);
                DeleteObject(areaBr);

                HPEN linePen = CreatePen(PS_SOLID, 2, RGB(34, 165, 82));
                op = SelectObject(memDC, linePen);
                Polyline(memDC, pts, n);
                SelectObject(memDC, op);
                DeleteObject(linePen);
            }

            /* Plot outer border */
            HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(180, 190, 202));
            op = SelectObject(memDC, borderPen);
            HGDIOBJ ob = SelectObject(memDC, GetStockObject(NULL_BRUSH));
            Rectangle(memDC, left, top, right, bottom);
            SelectObject(memDC, ob);
            SelectObject(memDC, op);
            DeleteObject(borderPen);
        }
    }

    SelectObject(memDC, oldFont);
    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK speed_graph_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SpeedGraphState *st = (SpeedGraphState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE:
            st = (SpeedGraphState *)calloc(1, sizeof(SpeedGraphState));
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_speed_graph(hwnd, st);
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

bool ant_speed_graph_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = speed_graph_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_SPEED_GRAPH_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_speed_graph_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, ANT_SPEED_GRAPH_CLASS, L"",
                           WS_CHILD | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_speed_graph_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task) {
    if (!hwnd) return;
    SpeedGraphState *st = (SpeedGraphState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    st->has_task = has_task;
    if (has_task && snap) st->snap = *snap;
    InvalidateRect(hwnd, NULL, FALSE);
}
