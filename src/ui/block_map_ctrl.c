#include "ui/block_map_ctrl.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "util/url_parser.h"
#include "util/i18n.h"

typedef struct {
    AntTaskSnapshot snap;
    bool has_task;
    HWND hwndTip;
    int grid_cols;
    int grid_rows;
    int cell_size;
    int cell_gap;
    int grid_left;
    int grid_top;
    int total_cells;
    int hover_cell;
    bool tracking_mouse;
    wchar_t tip_text[256];
} BlockMapState;

static void compute_grid_layout(BlockMapState *st, int width, int height) {
    const int pad_x = 18;
    const int header_h = 40;
    const int pad_bottom = 14;
    int avail_w = width - pad_x * 2;
    int avail_h = height - header_h - pad_bottom;
    if (avail_w < 40) avail_w = 40;
    if (avail_h < 30) avail_h = 30;

    st->cell_size = 16;
    st->cell_gap = 4;
    int step = st->cell_size + st->cell_gap;
    st->grid_cols = avail_w / step;
    st->grid_rows = avail_h / step;
    if (st->grid_cols < 1) st->grid_cols = 1;
    if (st->grid_rows < 1) st->grid_rows = 1;

    while (st->grid_cols * st->grid_rows > 320 && st->cell_size < 26) {
        st->cell_size += 2;
        step = st->cell_size + st->cell_gap;
        st->grid_cols = avail_w / step;
        st->grid_rows = avail_h / step;
        if (st->grid_cols < 1) st->grid_cols = 1;
        if (st->grid_rows < 1) st->grid_rows = 1;
    }

    st->total_cells = st->grid_cols * st->grid_rows;
    int used_w = st->grid_cols * step - st->cell_gap;
    int used_h = st->grid_rows * step - st->cell_gap;
    st->grid_left = (width - used_w) / 2;
    st->grid_top = header_h + (avail_h - used_h) / 2;
    if (st->grid_top < header_h) st->grid_top = header_h;
}

typedef struct {
    double ratio;
    bool has_active_head;
    bool has_error;
    int owner_thread;
} CellInfo;

static CellInfo evaluate_cell(const AntTaskSnapshot *snap, int cell_idx, int total_cells) {
    CellInfo ci = { 0.0, false, false, -1 };
    if (!snap || total_cells <= 0) return ci;
    if (snap->status == TASK_COMPLETED) {
        ci.ratio = 1.0;
        return ci;
    }
    if (snap->total_size == 0 || snap->segment_count == 0) return ci;

    uint64_t total = snap->total_size;
    uint64_t c_start = (uint64_t)(((double)cell_idx * (double)total) / (double)total_cells);
    uint64_t c_end = (uint64_t)(((double)(cell_idx + 1) * (double)total) / (double)total_cells);
    if (c_end > total) c_end = total;
    if (c_end <= c_start) c_end = c_start + 1;
    uint64_t c_len = c_end - c_start;

    uint64_t done_bytes = 0;
    for (int i = 0; i < snap->segment_count; i++) {
        const AntSegment *s = &snap->segments[i];
        uint64_t s_start = s->start_offset;
        uint64_t s_end_excl = (s->end_offset == UINT64_MAX) ? total : (s->end_offset + 1);
        if (s_end_excl <= c_start || s_start >= c_end) continue;

        uint64_t s_cur = s->current_offset;
        if (s_cur > s_end_excl) s_cur = s_end_excl;
        if (s_cur > s_start) {
            uint64_t ov_l = (s_start > c_start) ? s_start : c_start;
            uint64_t ov_r = (s_cur < c_end) ? s_cur : c_end;
            if (ov_r > ov_l) done_bytes += (ov_r - ov_l);
        }

        if (s->state == SEG_ACTIVE && s->current_offset >= c_start && s->current_offset < c_end) {
            ci.has_active_head = true;
            ci.owner_thread = s->owner_thread;
        } else if (ci.owner_thread < 0 && s->owner_thread >= 0) {
            ci.owner_thread = s->owner_thread;
        }
        if (s->state == SEG_ERROR) ci.has_error = true;
    }

    if (done_bytes > c_len) done_bytes = c_len;
    ci.ratio = (double)done_bytes / (double)c_len;
    return ci;
}

static void draw_legend_item(HDC hdc, int *x, int y, COLORREF fill, COLORREF border,
                             bool rounded, const wchar_t *label) {
    RECT sq = { *x, y + 4, *x + 12, y + 16 };
    ant_gfx_round_rect(hdc, sq, rounded ? 3.0f : 1.0f, fill, border, 1.0f);

    *x += 17;
    RECT tr = { *x, y, *x + 170, y + 20 };
    DrawTextW(hdc, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_CALCRECT);
    DrawTextW(hdc, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    *x = tr.right + 14;
}

static void paint_block_map(HWND hwnd, BlockMapState *st) {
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

    ant_gfx_round_rect(memDC, rc, dark ? 7.0f : 3.0f, c->bg_panel, c->border, 1.0f);

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, c->text_secondary);

    int lx = 16;
    draw_legend_item(memDC, &lx, 9, c->progress_done, c->progress_done_border, dark, ant_tr(STR_BM_LEGEND_DONE));
    draw_legend_item(memDC, &lx, 9, c->accent, c->accent, dark, ant_tr(STR_BM_LEGEND_ACTIVE));
    draw_legend_item(memDC, &lx, 9, c->progress_track, c->border, dark, ant_tr(STR_BM_LEGEND_PENDING));
    draw_legend_item(memDC, &lx, 9, c->status_error, c->status_error, dark, ant_tr(STR_BM_LEGEND_ERROR));

    if (!st->has_task) {
        SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, c->text_muted);
        RECT msgRc = { 0, 36, w, h };
        DrawTextW(memDC, ant_tr(STR_BM_EMPTY), -1,
                  &msgRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        wchar_t s_done[48], s_tot[48], info[192];
        ant_format_bytes(st->snap.downloaded_bytes, s_done, 48);
        if (st->snap.total_size > 0) {
            ant_format_bytes(st->snap.total_size, s_tot, 48);
            double pct = (double)st->snap.downloaded_bytes * 100.0 / (double)st->snap.total_size;
            if (pct > 100.0) pct = 100.0;
            swprintf(info, 192, ant_tr(STR_BM_INFO_SEGMENTS),
                     st->snap.segment_count, s_done, s_tot, pct);
        } else {
            swprintf(info, 192, ant_tr(STR_BM_INFO_SINGLE), s_done);
        }
        RECT infoRc = { lx + 8, 9, w - 16, 29 };
        if (infoRc.right > infoRc.left + 40) {
            DrawTextW(memDC, info, -1, &infoRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        compute_grid_layout(st, w, h);

        if (st->snap.total_size == 0 && st->snap.status != TASK_COMPLETED) {
            SelectObject(memDC, g_app.hFontUI);
            SetTextColor(memDC, c->text_muted);
            RECT msgRc = { 16, 40, w - 16, h - 12 };
            const wchar_t *msg = (st->snap.status == TASK_PROBING)
                ? ant_tr(STR_BM_PROBING)
                : ant_tr(STR_BM_UNKNOWN_SIZE_STREAM);
            DrawTextW(memDC, msg, -1, &msgRc, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        } else {
            float rad = dark ? 3.5f : 1.5f;
            int step = st->cell_size + st->cell_gap;

            for (int r = 0; r < st->grid_rows; r++) {
                for (int col = 0; col < st->grid_cols; col++) {
                    int idx = r * st->grid_cols + col;
                    int x0 = st->grid_left + col * step;
                    int y0 = st->grid_top + r * step;
                    RECT cell = { x0, y0, x0 + st->cell_size, y0 + st->cell_size };

                    CellInfo ci = evaluate_cell(&st->snap, idx, st->total_cells);

                    if (ci.ratio >= 0.995) {
                        ant_gfx_round_rect(memDC, cell, rad, c->progress_done, c->progress_done_border, 1.0f);
                    } else if (ci.has_active_head) {
                        COLORREF tc = ant_thread_color(ci.owner_thread);
                        /* Subtle bright glowing halo + vibrant thread-colored block */
                        RECT glow = { x0 - 1, y0 - 1, x0 + st->cell_size + 1, y0 + st->cell_size + 1 };
                        ant_gfx_round_rect_alpha(memDC, glow, rad + 1.0f, ant_argb(85, tc), 0, 0.0f);
                        ant_gfx_round_rect(memDC, cell, rad, tc, RGB(240, 250, 255), 1.2f);
                        /* Tiny bright center spark */
                        ant_gfx_fill_circle(memDC, (float)(x0 + st->cell_size / 2.0f),
                                            (float)(y0 + st->cell_size / 2.0f), 2.2f, RGB(255, 255, 230));
                    } else if (ci.has_error) {
                        ant_gfx_round_rect(memDC, cell, rad, c->status_error, c->status_error, 1.0f);
                    } else if (ci.ratio >= 0.50) {
                        /* Half-or-more downloaded (paused boundary): soft emerald tint */
                        COLORREF fc = (ci.owner_thread >= 0) ? ant_thread_color(ci.owner_thread) : c->progress_done;
                        ant_gfx_round_rect_alpha(memDC, cell, rad, ant_argb(185, fc), ant_argb(255, fc), 1.0f);
                    } else if (ci.ratio > 0.02) {
                        /* Partially started boundary: clean soft translucent tint, no ugly 1px vertical slivers */
                        COLORREF fc = (ci.owner_thread >= 0) ? ant_thread_color(ci.owner_thread) : c->progress_done;
                        ant_gfx_round_rect(memDC, cell, rad, c->progress_track, c->border, 1.0f);
                        ant_gfx_round_rect_alpha(memDC, cell, rad, ant_argb(115, fc), ant_argb(200, fc), 1.0f);
                    } else {
                        ant_gfx_round_rect(memDC, cell, rad, c->progress_track,
                                           dark ? RGB(42, 52, 70) : c->border, 1.0f);
                    }

                    if (idx == st->hover_cell) {
                        ant_gfx_round_rect_alpha(memDC, cell, rad, 0, ant_argb(255, c->text_primary), 1.8f);
                    }
                }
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

static int hit_test_cell(const BlockMapState *st, int mx, int my) {
    if (!st->has_task || st->snap.total_size == 0 || st->total_cells <= 0) return -1;
    int step = st->cell_size + st->cell_gap;
    if (mx < st->grid_left || my < st->grid_top) return -1;
    int col = (mx - st->grid_left) / step;
    int row = (my - st->grid_top) / step;
    if (col < 0 || col >= st->grid_cols || row < 0 || row >= st->grid_rows) return -1;
    return row * st->grid_cols + col;
}

static void update_tooltip_for_cell(HWND hwnd, BlockMapState *st, int cell) {
    if (!st->hwndTip) return;
    TOOLINFOW ti;
    memset(&ti, 0, sizeof(ti));
    ti.cbSize = sizeof(ti);
    ti.hwnd = hwnd;
    ti.uId = 1;

    if (cell < 0 || !st->has_task || st->snap.total_size == 0 || st->total_cells <= 0) {
        st->tip_text[0] = L'\0';
        ti.lpszText = st->tip_text;
        SendMessageW(st->hwndTip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
        return;
    }

    uint64_t total = st->snap.total_size;
    uint64_t c_start = (uint64_t)(((double)cell * (double)total) / (double)st->total_cells);
    uint64_t c_end = (uint64_t)(((double)(cell + 1) * (double)total) / (double)st->total_cells);
    CellInfo ci = evaluate_cell(&st->snap, cell, st->total_cells);

    wchar_t s1[48], s2[48];
    ant_format_bytes(c_start, s1, 48);
    ant_format_bytes(c_end, s2, 48);

    if (ci.owner_thread >= 0) {
        swprintf(st->tip_text, 256, ant_tr(STR_BM_TIP_WITH_THREAD),
                 cell + 1, s1, s2, ci.ratio * 100.0, ci.owner_thread + 1);
    } else {
        swprintf(st->tip_text, 256, ant_tr(STR_BM_TIP_NO_THREAD),
                 cell + 1, s1, s2, ci.ratio * 100.0);
    }

    ti.lpszText = st->tip_text;
    SendMessageW(st->hwndTip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

static LRESULT CALLBACK block_map_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    BlockMapState *st = (BlockMapState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            st = (BlockMapState *)calloc(1, sizeof(BlockMapState));
            st->hover_cell = -1;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            st->hwndTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL,
                                          WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                          CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                          hwnd, NULL, g_app.hInstance, NULL);
            if (st->hwndTip) {
                TOOLINFOW ti;
                memset(&ti, 0, sizeof(ti));
                ti.cbSize = sizeof(ti);
                ti.uFlags = TTF_SUBCLASS;
                ti.hwnd = hwnd;
                ti.uId = 1;
                ti.lpszText = L"";
                GetClientRect(hwnd, &ti.rect);
                SendMessageW(st->hwndTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
                SendMessageW(st->hwndTip, TTM_SETMAXTIPWIDTH, 0, 420);
            }
            return 0;
        }
        case WM_SIZE:
            if (st && st->hwndTip) {
                TOOLINFOW ti;
                memset(&ti, 0, sizeof(ti));
                ti.cbSize = sizeof(ti);
                ti.hwnd = hwnd;
                ti.uId = 1;
                GetClientRect(hwnd, &ti.rect);
                SendMessageW(st->hwndTip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (st) {
                if (!st->tracking_mouse) {
                    TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
                    TrackMouseEvent(&tme);
                    st->tracking_mouse = true;
                }
                int cell = hit_test_cell(st, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                if (cell != st->hover_cell) {
                    st->hover_cell = cell;
                    update_tooltip_for_cell(hwnd, st, cell);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking_mouse = false;
                if (st->hover_cell != -1) {
                    st->hover_cell = -1;
                    update_tooltip_for_cell(hwnd, st, -1);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_block_map(hwnd, st);
            return 0;
        case WM_DESTROY:
            if (st) {
                if (st->hwndTip) DestroyWindow(st->hwndTip);
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_block_map_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = block_map_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = ANT_BLOCK_MAP_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_block_map_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(0, ANT_BLOCK_MAP_CLASS, L"",
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_block_map_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task) {
    if (!hwnd) return;
    BlockMapState *st = (BlockMapState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    st->has_task = has_task;
    if (has_task && snap) st->snap = *snap;
    InvalidateRect(hwnd, NULL, FALSE);
}
