#include "ui/block_map_ctrl.h"
#include "app.h"
#include "util/url_parser.h"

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
    const int pad_x = 12;
    const int header_h = 30;
    const int pad_bottom = 10;
    int avail_w = width - pad_x * 2;
    int avail_h = height - header_h - pad_bottom;
    if (avail_w < 32) avail_w = 32;
    if (avail_h < 24) avail_h = 24;

    st->cell_size = 12;
    st->cell_gap = 2;
    int step = st->cell_size + st->cell_gap;
    st->grid_cols = avail_w / step;
    st->grid_rows = avail_h / step;
    if (st->grid_cols < 1) st->grid_cols = 1;
    if (st->grid_rows < 1) st->grid_rows = 1;

    /* Cap total cells to keep grid crisp & fast */
    while (st->grid_cols * st->grid_rows > 720 && st->cell_size < 22) {
        st->cell_size += 2;
        step = st->cell_size + st->cell_gap;
        st->grid_cols = avail_w / step;
        st->grid_rows = avail_h / step;
        if (st->grid_cols < 1) st->grid_cols = 1;
        if (st->grid_rows < 1) st->grid_rows = 1;
    }

    st->total_cells = st->grid_cols * st->grid_rows;
    int used_w = st->grid_cols * step - st->cell_gap;
    st->grid_left = (width - used_w) / 2;
    st->grid_top = header_h;
}

typedef struct {
    double ratio;        /* 0.0 .. 1.0 done inside cell */
    bool has_active_head;
    bool has_error;
    int owner_thread;
} CellInfo;

static CellInfo evaluate_cell(const AntTaskSnapshot *snap, int cell_idx, int total_cells) {
    CellInfo ci;
    ci.ratio = 0.0;
    ci.has_active_head = false;
    ci.has_error = false;
    ci.owner_thread = -1;

    if (!snap || total_cells <= 0) return ci;
    if (snap->status == TASK_COMPLETED) {
        ci.ratio = 1.0;
        return ci;
    }
    if (snap->total_size == 0 || snap->segment_count == 0) {
        return ci;
    }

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

        /* Done interval of this segment: [s_start, s_cur) */
        uint64_t s_cur = s->current_offset;
        if (s_cur > s_end_excl) s_cur = s_end_excl;
        if (s_cur > s_start) {
            uint64_t ov_l = (s_start > c_start) ? s_start : c_start;
            uint64_t ov_r = (s_cur < c_end) ? s_cur : c_end;
            if (ov_r > ov_l) {
                done_bytes += (ov_r - ov_l);
            }
        }

        if (s->state == SEG_ACTIVE && s->current_offset >= c_start && s->current_offset < c_end) {
            ci.has_active_head = true;
            ci.owner_thread = s->owner_thread;
        } else if (ci.owner_thread < 0 && s->owner_thread >= 0) {
            ci.owner_thread = s->owner_thread;
        }

        if (s->state == SEG_ERROR) {
            ci.has_error = true;
        }
    }

    if (done_bytes > c_len) done_bytes = c_len;
    ci.ratio = (double)done_bytes / (double)c_len;
    return ci;
}

static void draw_legend_item(HDC hdc, int *x, int y, COLORREF fill, COLORREF border, const wchar_t *label) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ oldB = SelectObject(hdc, br);
    HGDIOBJ oldP = SelectObject(hdc, pen);
    Rectangle(hdc, *x, y + 3, *x + 11, y + 14);
    SelectObject(hdc, oldB);
    SelectObject(hdc, oldP);
    DeleteObject(br);
    DeleteObject(pen);

    *x += 15;
    RECT tr = { *x, y, *x + 160, y + 18 };
    DrawTextW(hdc, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_CALCRECT);
    DrawTextW(hdc, label, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    *x = tr.right + 12;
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

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    /* Classic Windows light panel background */
    HBRUSH bgBr = CreateSolidBrush(RGB(250, 251, 253));
    FillRect(memDC, &rc, bgBr);
    DeleteObject(bgBr);

    /* Top header strip */
    RECT hdrRc = { 0, 0, w, 26 };
    HBRUSH hdrBr = CreateSolidBrush(RGB(240, 243, 247));
    FillRect(memDC, &hdrRc, hdrBr);
    DeleteObject(hdrBr);

    HPEN sepPen = CreatePen(PS_SOLID, 1, RGB(212, 218, 226));
    HGDIOBJ oldPen = SelectObject(memDC, sepPen);
    MoveToEx(memDC, 0, 25, NULL);
    LineTo(memDC, w, 25);
    SelectObject(memDC, oldPen);
    DeleteObject(sepPen);

    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontSmall);
    SetTextColor(memDC, RGB(45, 55, 68));

    int lx = 12;
    draw_legend_item(memDC, &lx, 4, RGB(46, 184, 92), RGB(30, 138, 66), L"已完成");
    draw_legend_item(memDC, &lx, 4, RGB(0, 120, 215), RGB(0, 82, 155), L"蚂蚁下载中(按线程着色)");
    draw_legend_item(memDC, &lx, 4, RGB(232, 236, 240), RGB(196, 204, 214), L"未下载");
    draw_legend_item(memDC, &lx, 4, RGB(229, 83, 83), RGB(180, 45, 45), L"出错/重试");

    if (!st->has_task) {
        SelectObject(memDC, g_app.hFontUI);
        SetTextColor(memDC, RGB(120, 130, 145));
        RECT msgRc = { 0, 30, w, h };
        DrawTextW(memDC, L"请在上方任务列表中选择一个下载任务，或点击「新建下载」开始。", -1,
                  &msgRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        /* Right-aligned task stats in header */
        wchar_t s_done[48], s_tot[48], info[192];
        ant_format_bytes(st->snap.downloaded_bytes, s_done, 48);
        if (st->snap.total_size > 0) {
            ant_format_bytes(st->snap.total_size, s_tot, 48);
            double pct = (double)st->snap.downloaded_bytes * 100.0 / (double)st->snap.total_size;
            if (pct > 100.0) pct = 100.0;
            swprintf(info, 192, L"分片: %d | 进度: %ls / %ls (%.1f%%)",
                     st->snap.segment_count, s_done, s_tot, pct);
        } else {
            swprintf(info, 192, L"单流模式 | 已下载: %ls", s_done);
        }
        RECT infoRc = { lx + 8, 3, w - 12, 23 };
        if (infoRc.right > infoRc.left + 40) {
            DrawTextW(memDC, info, -1, &infoRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        compute_grid_layout(st, w, h);

        if (st->snap.total_size == 0 && st->snap.status != TASK_COMPLETED) {
            SelectObject(memDC, g_app.hFontUI);
            SetTextColor(memDC, RGB(95, 110, 128));
            RECT msgRc = { 16, 36, w - 16, h - 12 };
            const wchar_t *msg = (st->snap.status == TASK_PROBING)
                ? L"正在连接服务器探测文件大小与断点续传支持..."
                : L"该任务暂无文件大小信息（或服务器未返回 Content-Length），正在以流式方式下载。";
            DrawTextW(memDC, msg, -1, &msgRc, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
        } else {
            HBRUSH emptyBr = CreateSolidBrush(RGB(233, 237, 242));
            HBRUSH doneBr  = CreateSolidBrush(RGB(46, 184, 92));
            HBRUSH errBr   = CreateSolidBrush(RGB(235, 92, 92));
            HPEN emptyPen  = CreatePen(PS_SOLID, 1, RGB(202, 210, 220));
            HPEN donePen   = CreatePen(PS_SOLID, 1, RGB(32, 142, 69));
            HPEN hiLight   = CreatePen(PS_SOLID, 1, RGB(96, 216, 134));
            HPEN hoverPen  = CreatePen(PS_SOLID, 2, RGB(30, 30, 30));

            int step = st->cell_size + st->cell_gap;
            for (int r = 0; r < st->grid_rows; r++) {
                for (int c = 0; c < st->grid_cols; c++) {
                    int idx = r * st->grid_cols + c;
                    int x0 = st->grid_left + c * step;
                    int y0 = st->grid_top + r * step;
                    int x1 = x0 + st->cell_size;
                    int y1 = y0 + st->cell_size;

                    CellInfo ci = evaluate_cell(&st->snap, idx, st->total_cells);

                    if (ci.ratio >= 0.999) {
                        SelectObject(memDC, doneBr);
                        SelectObject(memDC, donePen);
                        Rectangle(memDC, x0, y0, x1, y1);
                        /* Subtle classic 3D inner highlight */
                        SelectObject(memDC, hiLight);
                        MoveToEx(memDC, x0 + 1, y1 - 2, NULL);
                        LineTo(memDC, x0 + 1, y0 + 1);
                        LineTo(memDC, x1 - 1, y0 + 1);
                    } else if (ci.has_active_head) {
                        COLORREF tc = ant_thread_color(ci.owner_thread);
                        HBRUSH tBr = CreateSolidBrush(tc);
                        HPEN tPen = CreatePen(PS_SOLID, 1, RGB(20, 40, 75));
                        SelectObject(memDC, emptyBr);
                        SelectObject(memDC, tPen);
                        Rectangle(memDC, x0, y0, x1, y1);

                        int fill_w = (int)((double)(st->cell_size - 2) * ci.ratio);
                        if (fill_w < 3) fill_w = 3;
                        if (fill_w > st->cell_size - 2) fill_w = st->cell_size - 2;
                        RECT fr = { x0 + 1, y0 + 1, x0 + 1 + fill_w, y1 - 1 };
                        FillRect(memDC, &fr, tBr);

                        /* Bright yellow/white ant-head pip */
                        RECT pip = { x0 + fill_w - 1, y0 + 2, x0 + fill_w + 1, y1 - 2 };
                        if (pip.right < x1) {
                            HBRUSH pipBr = CreateSolidBrush(RGB(255, 240, 120));
                            FillRect(memDC, &pip, pipBr);
                            DeleteObject(pipBr);
                        }
                        DeleteObject(tBr);
                        DeleteObject(tPen);
                    } else if (ci.has_error) {
                        SelectObject(memDC, errBr);
                        SelectObject(memDC, emptyPen);
                        Rectangle(memDC, x0, y0, x1, y1);
                    } else if (ci.ratio > 0.005) {
                        /* Partially downloaded (e.g. paused) */
                        SelectObject(memDC, emptyBr);
                        SelectObject(memDC, emptyPen);
                        Rectangle(memDC, x0, y0, x1, y1);

                        int fill_w = (int)((double)(st->cell_size - 2) * ci.ratio);
                        if (fill_w < 1) fill_w = 1;
                        RECT fr = { x0 + 1, y0 + 1, x0 + 1 + fill_w, y1 - 1 };
                        COLORREF fc = (ci.owner_thread >= 0) ? ant_thread_color(ci.owner_thread) : RGB(46, 184, 92);
                        HBRUSH pBr = CreateSolidBrush(fc);
                        FillRect(memDC, &fr, pBr);
                        DeleteObject(pBr);
                    } else {
                        SelectObject(memDC, emptyBr);
                        SelectObject(memDC, emptyPen);
                        Rectangle(memDC, x0, y0, x1, y1);
                    }

                    if (idx == st->hover_cell) {
                        SelectObject(memDC, GetStockObject(NULL_BRUSH));
                        SelectObject(memDC, hoverPen);
                        Rectangle(memDC, x0, y0, x1, y1);
                    }
                }
            }

            DeleteObject(emptyBr);
            DeleteObject(doneBr);
            DeleteObject(errBr);
            DeleteObject(emptyPen);
            DeleteObject(donePen);
            DeleteObject(hiLight);
            DeleteObject(hoverPen);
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
        swprintf(st->tip_text, 256, L"区块 #%d (%ls - %ls) | 完成 %.1f%% | 线程 Ant #%d",
                 cell + 1, s1, s2, ci.ratio * 100.0, ci.owner_thread + 1);
    } else {
        swprintf(st->tip_text, 256, L"区块 #%d (%ls - %ls) | 完成 %.1f%%",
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
        case WM_SIZE: {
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
        }
        case WM_MOUSEMOVE: {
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
        }
        case WM_MOUSELEAVE: {
            if (st) {
                st->tracking_mouse = false;
                if (st->hover_cell != -1) {
                    st->hover_cell = -1;
                    update_tooltip_for_cell(hwnd, st, -1);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        }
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
    return CreateWindowExW(WS_EX_CLIENTEDGE, ANT_BLOCK_MAP_CLASS, L"",
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_block_map_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task) {
    if (!hwnd) return;
    BlockMapState *st = (BlockMapState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;
    st->has_task = has_task;
    if (has_task && snap) {
        st->snap = *snap;
    }
    InvalidateRect(hwnd, NULL, FALSE);
}
