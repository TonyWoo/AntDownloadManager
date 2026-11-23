#include "ui/speed_graph_ctrl.h"
#include "ui/theme.h"
#include "ui/gfx.h"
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

    const AntThemeColors *c = ant_theme_colors();
    bool dark = ant_theme_is_dark();

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    HBRUSH winBr = CreateSolidBrush(c->bg_window);
    FillRect(memDC, &rc, winBr);
    DeleteObject(winBr);

    ant_gfx_round_rect(memDC, rc, dark ? 7.0f : 3.0f, c->bg_panel, c->border, 1.0f);

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontSmall);

    if (!st->has_task) {
        SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, c->text_muted);
        RECT mr = { 0, 20, w, h };
        DrawTextW(memDC, L"选择一个下载任务以查看最近 60 秒实时速度曲线。", -1,
                  &mr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        wchar_t s_cur[32], s_pk[32], s_eta[32], hdr_txt[192];
        ant_format_speed(st->snap.total_speed_bps, s_cur, 32);
        ant_format_speed(st->snap.peak_speed_bps, s_pk, 32);
        ant_format_eta(st->snap.eta_seconds, s_eta, 32);
        swprintf(hdr_txt, 192, L"当前速度: %ls    ·    峰值速度: %ls    ·    预计剩余: %ls    ·    活动线程: %d / %d",
                 s_cur, s_pk, s_eta, st->snap.active_threads, st->snap.configured_threads);
        SetTextColor(memDC, c->text_primary);
        RECT tr = { 16, 8, w - 16, 28 };
        DrawTextW(memDC, hdr_txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int left = 74, top = 38, right = w - 18, bottom = h - 26;
        if (right > left + 40 && bottom > top + 30) {
            RECT plot = { left, top, right, bottom };
            ant_gfx_round_rect(memDC, plot, dark ? 5.0f : 2.0f, c->bg_surface, c->grid_line, 1.0f);

            double max_val = 64.0 * 1024.0;
            for (int i = 0; i < st->snap.speed_history_count; i++) {
                if (st->snap.speed_history[i] > max_val) max_val = st->snap.speed_history[i];
            }
            if (st->snap.total_speed_bps > max_val) max_val = st->snap.total_speed_bps;
            max_val *= 1.15;

            HPEN gridPen = CreatePen(PS_DOT, 1, c->grid_line);
            HGDIOBJ op = SelectObject(memDC, gridPen);
            for (int g = 0; g <= 4; g++) {
                int gy = top + (bottom - top) * g / 4;
                if (g > 0 && g < 4) {
                    MoveToEx(memDC, left + 2, gy, NULL);
                    LineTo(memDC, right - 2, gy);
                }
                double val = max_val * (4 - g) / 4.0;
                wchar_t yl[32];
                ant_format_speed(val, yl, 32);
                SetTextColor(memDC, c->text_muted);
                RECT yr = { 6, gy - 8, left - 10, gy + 8 };
                DrawTextW(memDC, yl, -1, &yr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            SelectObject(memDC, op);
            DeleteObject(gridPen);

            SetTextColor(memDC, c->text_muted);
            RECT xl1 = { left, bottom + 5, left + 60, h };
            RECT xlm = { (left + right) / 2 - 30, bottom + 5, (left + right) / 2 + 30, h };
            RECT xl2 = { right - 60, bottom + 5, right, h };
            DrawTextW(memDC, L"-60s", -1, &xl1, DT_LEFT | DT_SINGLELINE);
            DrawTextW(memDC, L"-30s", -1, &xlm, DT_CENTER | DT_SINGLELINE);
            DrawTextW(memDC, L"现在",  -1, &xl2, DT_RIGHT | DT_SINGLELINE);

            int n = st->snap.speed_history_count;
            if (n >= 2) {
                POINT pts[ANT_SPEED_HISTORY];
                int plot_w = right - left - 2;
                int plot_h = bottom - top - 4;
                int start_slot = ANT_SPEED_HISTORY - n;

                for (int i = 0; i < n; i++) {
                    int slot = start_slot + i;
                    int px = left + 1 + (plot_w * slot) / (ANT_SPEED_HISTORY - 1);
                    double ratio = st->snap.speed_history[i] / max_val;
                    if (ratio < 0.0) ratio = 0.0;
                    if (ratio > 1.0) ratio = 1.0;
                    int py = (bottom - 2) - (int)((double)plot_h * ratio);
                    pts[i].x = px;
                    pts[i].y = py;
                }

                uint32_t top_a = dark ? ant_argb(135, c->graph_line) : ant_argb(100, c->graph_line);
                uint32_t bot_a = ant_argb(10, c->graph_line);
                ant_gfx_draw_speed_area(memDC, pts, n, top, bottom - 1, top_a, bot_a, c->graph_line, 2.2f);
            }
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
    return CreateWindowExW(0, ANT_SPEED_GRAPH_CLASS, L"",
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
