#include "ui/task_list.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define TL_HDR_H  32
#define TL_ROW_H  40

typedef struct {
    AntTaskSnapshot rows[ANT_MAX_TASKS];
    int count;
    int hover_row;
    int scroll_y;
    bool tracking;
} TaskListState;

static bool task_matches_category(const AntTask *t, AntCategory cat) {
    if (!t) return false;
    switch (cat) {
        case CAT_ALL:         return true;
        case CAT_DOWNLOADING: return (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING ||
                                      t->status == TASK_QUEUED || t->status == TASK_RECORDING);
        case CAT_PAUSED:      return (t->status == TASK_PAUSED || t->status == TASK_PAUSING);
        case CAT_COMPLETED:   return (t->status == TASK_COMPLETED);
        case CAT_ERROR:       return (t->status == TASK_ERROR);
        default:              return true;
    }
}

static void draw_status_icon(HDC hdc, AntTaskStatus st, int cx, int cy, const AntThemeColors *c) {
    float x = (float)cx;
    float y = (float)cy;
    switch (st) {
        case TASK_DOWNLOADING:
        case TASK_PROBING:
        case TASK_QUEUED: {
            COLORREF col = c->accent;
            ant_gfx_draw_line(hdc, x, y - 6.0f, x, y + 2.5f, col, 1.8f);
            ant_gfx_draw_line(hdc, x - 3.6f, y - 1.0f, x, y + 3.0f, col, 1.8f);
            ant_gfx_draw_line(hdc, x + 3.6f, y - 1.0f, x, y + 3.0f, col, 1.8f);
            ant_gfx_draw_line(hdc, x - 5.5f, y + 5.5f, x + 5.5f, y + 5.5f, col, 1.7f);
            break;
        }
        case TASK_COMPLETED: {
            COLORREF col = c->progress_done;
            ant_gfx_fill_circle(hdc, x, y, 7.2f, col);
            ant_gfx_draw_line(hdc, x - 3.2f, y + 0.2f, x - 0.8f, y + 2.8f, RGB(255, 255, 255), 1.8f);
            ant_gfx_draw_line(hdc, x - 0.8f, y + 2.8f, x + 3.6f, y - 2.6f, RGB(255, 255, 255), 1.8f);
            break;
        }
        case TASK_PAUSED:
        case TASK_PAUSING: {
            COLORREF col = c->text_secondary;
            ant_gfx_draw_line(hdc, x - 2.6f, y - 5.0f, x - 2.6f, y + 5.0f, col, 2.2f);
            ant_gfx_draw_line(hdc, x + 2.6f, y - 5.0f, x + 2.6f, y + 5.0f, col, 2.2f);
            break;
        }
        case TASK_RECORDING: {
            /* Pulsing red live-recording dot with subtle outer ring */
            ant_gfx_fill_circle(hdc, x, y, 7.2f, RGB(230, 57, 70));
            ant_gfx_fill_circle(hdc, x, y, 3.2f, RGB(255, 255, 255));
            break;
        }
        case TASK_ERROR: {
            COLORREF col = c->status_error;
            ant_gfx_fill_circle(hdc, x, y, 7.2f, col);
            ant_gfx_draw_line(hdc, x - 2.8f, y - 2.8f, x + 2.8f, y + 2.8f, RGB(255, 255, 255), 1.8f);
            ant_gfx_draw_line(hdc, x + 2.8f, y - 2.8f, x - 2.8f, y + 2.8f, RGB(255, 255, 255), 1.8f);
            break;
        }
    }
}

static void clamp_scroll(HWND hwnd, TaskListState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int view_h = (rc.bottom - rc.top) - TL_HDR_H - 2;
    if (view_h < 1) view_h = 1;
    int total_h = st->count * TL_ROW_H;
    int max_scroll = total_h - view_h;
    if (max_scroll < 0) max_scroll = 0;
    if (st->scroll_y > max_scroll) st->scroll_y = max_scroll;
    if (st->scroll_y < 0) st->scroll_y = 0;
}

static void paint_task_list(HWND hwnd, TaskListState *st) {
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

    /* Card backdrop */
    HBRUSH winBr = CreateSolidBrush(c->bg_window);
    FillRect(memDC, &rc, winBr);
    DeleteObject(winBr);

    ant_gfx_round_rect(memDC, rc, dark ? 7.0f : 3.0f, c->bg_surface, c->border, 1.0f);

    /* Responsive column layout (never overflows horizontally -> zero ugly h-scrollbar!) */
    int pad_r = (st->count * TL_ROW_H > h - TL_HDR_H) ? 10 : 4;
    int cw_stat = 54;
    int cw_size = 86;
    int cw_prog = 166;
    int cw_spd  = 92;
    int cw_eta  = 78;
    int cw_thr  = 64;
    int cw_name = w - (cw_stat + cw_size + cw_prog + cw_spd + cw_eta + cw_thr + pad_r + 8);
    if (cw_name < 140) cw_name = 140;

    int x0 = 4;
    int x1 = x0 + cw_stat;
    int x2 = x1 + cw_name;
    int x3 = x2 + cw_size;
    int x4 = x3 + cw_prog;
    int x5 = x4 + cw_spd;
    int x6 = x5 + cw_eta;

    SetBkMode(memDC, TRANSPARENT);

    /* Clip rows below header */
    HRGN clipRgn = CreateRectRgn(1, TL_HDR_H, w - 1, h - 1);
    SelectClipRgn(memDC, clipRgn);

    if (st->count == 0) {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, c->text_muted);
        RECT er = { 0, TL_HDR_H, w, h };
        DrawTextW(memDC, ant_tr(STR_TL_EMPTY), -1,
                  &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    } else {
        HPEN divPen = CreatePen(PS_SOLID, 1, c->grid_line);

        for (int i = 0; i < st->count; i++) {
            int y = TL_HDR_H + i * TL_ROW_H - st->scroll_y;
            if (y + TL_ROW_H < TL_HDR_H || y > h) continue;

            const AntTaskSnapshot *s = &st->rows[i];
            bool selected = (s->id == g_app.selected_task_id);
            bool hovered = (i == st->hover_row);

            RECT rowRc = { 2, y + 1, w - pad_r - 2, y + TL_ROW_H - 1 };
            if (selected) {
                ant_gfx_round_rect(memDC, rowRc, dark ? 5.0f : 2.0f, c->bg_selected,
                                   dark ? ant_argb(0, 0) : c->bg_selected, 0.0f);
                /* Sleek left cyan indicator bar */
                RECT ind = { 4, y + 8, 7, y + TL_ROW_H - 8 };
                ant_gfx_round_rect(memDC, ind, 1.5f, c->accent, c->accent, 0.0f);
            } else if (hovered) {
                ant_gfx_round_rect(memDC, rowRc, dark ? 5.0f : 2.0f, c->bg_hover, c->bg_hover, 0.0f);
            } else if (i % 2 == 1 && !dark) {
                HBRUSH altBr = CreateSolidBrush(c->bg_surface_alt);
                FillRect(memDC, &rowRc, altBr);
                DeleteObject(altBr);
            }

            HGDIOBJ op = SelectObject(memDC, divPen);
            MoveToEx(memDC, 12, y + TL_ROW_H - 1, NULL);
            LineTo(memDC, w - pad_r - 12, y + TL_ROW_H - 1);
            SelectObject(memDC, op);

            /* Col 0: Crisp anti-aliased status icon */
            draw_status_icon(memDC, s->status, x0 + cw_stat / 2, y + TL_ROW_H / 2, c);

            /* Col 1: Filename */
            HGDIOBJ of = SelectObject(memDC, selected ? g_app.hFontBold : g_app.hFontUI);
            SetTextColor(memDC, c->text_primary);
            RECT r1 = { x1 + 4, y, x2 - 8, y + TL_ROW_H };
            DrawTextW(memDC, s->filename, -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            /* Col 2: Total Size (or recorded size for live streams) */
            SelectObject(memDC, g_app.hFontSmall);
            SetTextColor(memDC, c->text_secondary);
            wchar_t s_tot[32];
            if (s->status == TASK_RECORDING) {
                if (s->downloaded_bytes > 0) ant_format_bytes(s->downloaded_bytes, s_tot, 32);
                else ant_wstrcpy(s_tot, 32, ant_tr(STR_TL_LIVE_STREAM));
            } else if (s->total_size > 0) {
                ant_format_bytes(s->total_size, s_tot, 32);
            } else {
                ant_wstrcpy(s_tot, 32, ant_tr(STR_TL_UNKNOWN));
            }
            RECT r2 = { x2, y, x3 - 8, y + TL_ROW_H };
            DrawTextW(memDC, s_tot, -1, &r2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 3: Silky-smooth Anti-Aliased Progress Bar (or Live Recording Elapsed Bar) */
            RECT bar = { x3 + 8, y + 10, x4 - 8, y + TL_ROW_H - 10 };
            float brad = dark ? 5.0f : 2.5f;
            ant_gfx_round_rect(memDC, bar, brad, c->progress_track,
                               dark ? c->progress_track : c->border, dark ? 0.0f : 1.0f);

            if (s->status == TASK_RECORDING) {
                COLORREF rec_col = RGB(224, 52, 65);
                ant_gfx_round_rect(memDC, bar, brad, rec_col, rec_col, 0.0f);
                uint64_t rs = s->recorded_secs;
                uint64_t rh = rs / 3600ULL, rm = (rs % 3600ULL) / 60ULL, rsec = rs % 60ULL;
                wchar_t s_rec[48];
                if (rh > 0) swprintf(s_rec, 48, L"● %llu:%02llu:%02llu", (unsigned long long)rh, (unsigned long long)rm, (unsigned long long)rsec);
                else swprintf(s_rec, 48, L"● %02llu:%02llu", (unsigned long long)rm, (unsigned long long)rsec);
                SetTextColor(memDC, RGB(255, 255, 255));
                DrawTextW(memDC, s_rec, -1, &bar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                double pct = 0.0;
                if (s->status == TASK_COMPLETED) pct = 100.0;
                else if (s->total_size > 0) pct = (double)s->downloaded_bytes * 100.0 / (double)s->total_size;
                if (pct > 100.0) pct = 100.0;

                int bw = bar.right - bar.left;
                int fw = (int)((double)bw * pct / 100.0);
                if (fw > 0) {
                    if (fw < 10 && pct > 0.1) fw = 10;
                    if (fw > bw) fw = bw;
                    COLORREF fc = c->progress_done;
                    if (s->status == TASK_ERROR) fc = c->status_error;
                    else if (s->status == TASK_PAUSED || s->status == TASK_PAUSING) fc = c->progress_paused;
                    RECT fr = { bar.left, bar.top, bar.left + fw, bar.bottom };
                    ant_gfx_round_rect(memDC, fr, brad, fc, fc, 0.0f);
                }

                wchar_t s_pct[32];
                if (s->total_size > 0 || s->status == TASK_COMPLETED) swprintf(s_pct, 32, L"%.1f%%", pct);
                else ant_wstrcpy(s_pct, 32, ant_tr(STR_TL_DOWNLOADING_ELLIPSIS));
                SetTextColor(memDC, (dark || pct > 52.0) ? RGB(255, 255, 255) : c->text_primary);
                DrawTextW(memDC, s_pct, -1, &bar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }

            /* Col 4: Live Speed */
            wchar_t s_spd[32];
            ant_format_speed(s->total_speed_bps, s_spd, 32);
            SetTextColor(memDC, (s->total_speed_bps > 1.0) ? c->accent : c->text_muted);
            RECT r4 = { x4, y, x5 - 8, y + TL_ROW_H };
            DrawTextW(memDC, s_spd, -1, &r4, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            /* Col 5: ETA / Status text */
            wchar_t s_eta[32];
            if (s->status == TASK_COMPLETED) ant_wstrcpy(s_eta, 32, ant_tr(STR_TL_DONE));
            else if (s->status == TASK_ERROR) ant_wstrcpy(s_eta, 32, ant_tr(STR_TL_ERROR));
            else if (s->status == TASK_PAUSED) ant_wstrcpy(s_eta, 32, ant_tr(STR_TL_PAUSED));
            else if (s->status == TASK_RECORDING) ant_wstrcpy(s_eta, 32, ant_tr(STR_TASK_ST_RECORDING));
            else ant_format_eta(s->eta_seconds, s_eta, 32);
            SetTextColor(memDC, (s->status == TASK_COMPLETED) ? c->status_ok :
                                (s->status == TASK_ERROR ? c->status_error :
                                (s->status == TASK_RECORDING ? RGB(224, 52, 65) : c->text_secondary)));
            RECT r5 = { x5, y, x6, y + TL_ROW_H };
            DrawTextW(memDC, s_eta, -1, &r5, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            /* Col 6: Threads */
            wchar_t s_thr[24];
            swprintf(s_thr, 24, L"%d/%d", s->active_threads, s->configured_threads);
            SetTextColor(memDC, c->text_secondary);
            RECT r6 = { x6, y, w - pad_r, y + TL_ROW_H };
            DrawTextW(memDC, s_thr, -1, &r6, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            SelectObject(memDC, of);
        }

        DeleteObject(divPen);

        /* Sleek thin custom scrollbar when rows overflow */
        int total_h = st->count * TL_ROW_H;
        int view_h = h - TL_HDR_H - 4;
        if (total_h > view_h && view_h > 20) {
            int thumb_h = (view_h * view_h) / total_h;
            if (thumb_h < 24) thumb_h = 24;
            int thumb_y = TL_HDR_H + 2 + ((view_h - thumb_h) * st->scroll_y) / (total_h - view_h);
            RECT sb = { w - 7, thumb_y, w - 3, thumb_y + thumb_h };
            ant_gfx_round_rect(memDC, sb, 2.0f, c->border, c->border, 0.0f);
        }
    }

    SelectClipRgn(memDC, NULL);
    DeleteObject(clipRgn);

    /* Header row */
    RECT hdrBg = { 1, 1, w - 1, TL_HDR_H };
    HBRUSH hbr = CreateSolidBrush(c->bg_header);
    FillRect(memDC, &hdrBg, hbr);
    DeleteObject(hbr);

    HPEN bdPen = CreatePen(PS_SOLID, 1, c->border);
    HGDIOBJ op = SelectObject(memDC, bdPen);
    MoveToEx(memDC, 1, TL_HDR_H - 1, NULL);
    LineTo(memDC, w - 1, TL_HDR_H - 1);
    SelectObject(memDC, op);
    DeleteObject(bdPen);

    HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, c->text_secondary);
    RECT h0 = { x0,     0, x1,       TL_HDR_H };
    RECT h1 = { x1 + 4, 0, x2 - 8,   TL_HDR_H };
    RECT h2 = { x2,     0, x3 - 8,   TL_HDR_H };
    RECT h3 = { x3 + 8, 0, x4 - 8,   TL_HDR_H };
    RECT h4 = { x4,     0, x5 - 8,   TL_HDR_H };
    RECT h5 = { x5,     0, x6,       TL_HDR_H };
    RECT h6 = { x6,     0, w - pad_r, TL_HDR_H };
    DrawTextW(memDC, ant_tr(STR_TL_COL_STATUS),   -1, &h0, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_FILENAME), -1, &h1, DT_LEFT   | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_SIZE),     -1, &h2, DT_RIGHT  | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_PROGRESS), -1, &h3, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_SPEED),    -1, &h4, DT_RIGHT  | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_ETA),      -1, &h5, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(memDC, ant_tr(STR_TL_COL_THREADS),  -1, &h6, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDC, of);

    /* Re-stroke rounded outer card border cleanly on top */
    ant_gfx_round_rect_alpha(memDC, rc, dark ? 7.0f : 3.0f, 0, ant_argb(255, c->border), 1.0f);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static int hit_test_row(const TaskListState *st, int my) {
    if (my < TL_HDR_H) return -1;
    int idx = (my - TL_HDR_H + st->scroll_y) / TL_ROW_H;
    return (idx >= 0 && idx < st->count) ? idx : -1;
}

static LRESULT CALLBACK task_list_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TaskListState *st = (TaskListState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE:
            st = (TaskListState *)calloc(1, sizeof(TaskListState));
            st->hover_row = -1;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            return 0;
        case WM_SIZE:
            if (st) {
                clamp_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (st) {
                if (!st->tracking) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    st->tracking = true;
                }
                int r = hit_test_row(st, GET_Y_LPARAM(lParam));
                if (r != st->hover_row) {
                    st->hover_row = r;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking = false;
                if (st->hover_row != -1) {
                    st->hover_row = -1;
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            if (st) {
                int r = hit_test_row(st, GET_Y_LPARAM(lParam));
                if (r >= 0) {
                    uint32_t id = st->rows[r].id;
                    g_app.selected_task_id = id;
                    InvalidateRect(hwnd, NULL, FALSE);
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_SELECT, (WPARAM)id, 0);
                }
            }
            return 0;
        case WM_LBUTTONDBLCLK:
            if (st) {
                int r = hit_test_row(st, GET_Y_LPARAM(lParam));
                if (r >= 0) {
                    uint32_t id = st->rows[r].id;
                    g_app.selected_task_id = id;
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_DBLCLK, (WPARAM)id, 0);
                }
            }
            return 0;
        case WM_RBUTTONUP:
            if (st) {
                int r = hit_test_row(st, GET_Y_LPARAM(lParam));
                if (r >= 0) {
                    uint32_t id = st->rows[r].id;
                    g_app.selected_task_id = id;
                    InvalidateRect(hwnd, NULL, FALSE);
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_RCLICK, (WPARAM)id, 0);
                }
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (st) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                st->scroll_y -= (delta / WHEEL_DELTA) * TL_ROW_H;
                clamp_scroll(hwnd, st);
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (st && st->count > 0) {
                if (wParam == VK_DELETE) {
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_DELETE_KEY, 0, 0);
                    return 0;
                }
                int cur = -1;
                for (int i = 0; i < st->count; i++) {
                    if (st->rows[i].id == g_app.selected_task_id) { cur = i; break; }
                }
                if (wParam == VK_DOWN && cur + 1 < st->count) {
                    g_app.selected_task_id = st->rows[cur + 1].id;
                    InvalidateRect(hwnd, NULL, FALSE);
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_SELECT, (WPARAM)g_app.selected_task_id, 0);
                } else if (wParam == VK_UP && cur > 0) {
                    g_app.selected_task_id = st->rows[cur - 1].id;
                    InvalidateRect(hwnd, NULL, FALSE);
                    PostMessageW(GetParent(hwnd), WM_APP_TASK_SELECT, (WPARAM)g_app.selected_task_id, 0);
                }
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_task_list(hwnd, st);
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

bool ant_task_list_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = task_list_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_TASK_LIST_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_task_list_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(0, ANT_TASK_LIST_CLASS, L"",
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPCHILDREN,
                           0, 0, 400, 200, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_task_list_apply_theme(HWND hwndList) {
    if (hwndList) InvalidateRect(hwndList, NULL, FALSE);
}

void ant_task_list_sync(HWND hwndList, AntCategory cat) {
    if (!hwndList) return;
    TaskListState *st = (TaskListState *)GetWindowLongPtrW(hwndList, GWLP_USERDATA);
    if (!st) return;

    int n = 0;
    for (int i = 0; i < g_app.task_count && n < ANT_MAX_TASKS; i++) {
        if (task_matches_category(g_app.tasks[i], cat)) {
            ant_task_capture_snapshot(g_app.tasks[i], &st->rows[n++]);
        }
    }
    st->count = n;
    clamp_scroll(hwndList, st);
    InvalidateRect(hwndList, NULL, FALSE);
}

uint32_t ant_task_list_get_selected_id(HWND hwndList) {
    (void)hwndList;
    return g_app.selected_task_id;
}
