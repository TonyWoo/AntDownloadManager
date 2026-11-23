#include "ui/log_panel.h"
#include "app.h"
#include "resource.h"

typedef struct {
    HWND hwndFilter;
    HWND hwndClear;
    HWND hwndList;
    uint32_t last_task_id;
    uint64_t last_seq;
    int filter_val; /* -2=all, -1=engine, 0..15=thread */
    AntLogLevel row_levels[ANT_LOG_CAPACITY];
} LogPanelState;

static void layout_log_panel(HWND hwnd, LogPanelState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int bar_h = 28;

    MoveWindow(st->hwndFilter, 6, 3, 140, 240, TRUE);
    MoveWindow(st->hwndClear, 154, 3, 76, 22, TRUE);
    MoveWindow(st->hwndList, 0, bar_h, w, (h > bar_h) ? (h - bar_h) : 1, TRUE);

    int col2_w = w - 210;
    if (col2_w < 180) col2_w = 180;
    ListView_SetColumnWidth(st->hwndList, 2, col2_w);
}

static void populate_log_list(LogPanelState *st, AntTask *task) {
    SendMessageW(st->hwndList, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(st->hwndList);

    if (task) {
        AntLogEntry *entries = (AntLogEntry *)malloc(sizeof(AntLogEntry) * ANT_LOG_CAPACITY);
        if (entries) {
            int n = ant_log_copy(&task->log, entries, ANT_LOG_CAPACITY, st->filter_val);
            for (int i = 0; i < n; i++) {
                const AntLogEntry *e = &entries[i];
                wchar_t tbuf[32], src[32];
                swprintf(tbuf, 32, L"%02u:%02u:%02u", e->ts.wHour, e->ts.wMinute, e->ts.wSecond);
                if (e->thread_idx < 0) {
                    ant_wstrcpy(src, 32, L"引擎/探测");
                } else {
                    swprintf(src, 32, L"Ant #%d", e->thread_idx + 1);
                }

                LVITEMW lvi;
                memset(&lvi, 0, sizeof(lvi));
                lvi.mask = LVIF_TEXT;
                lvi.iItem = i;
                lvi.pszText = tbuf;
                ListView_InsertItem(st->hwndList, &lvi);
                ListView_SetItemText(st->hwndList, i, 1, src);
                ListView_SetItemText(st->hwndList, i, 2, (LPWSTR)e->msg);
                st->row_levels[i] = e->level;
            }
            if (n > 0) {
                ListView_EnsureVisible(st->hwndList, n - 1, FALSE);
            }
            free(entries);
        }
    }

    SendMessageW(st->hwndList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(st->hwndList, NULL, FALSE);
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
                                             6, 3, 140, 240, hwnd, (HMENU)IDC_LOG_FILTER, g_app.hInstance, NULL);
            SendMessageW(st->hwndFilter, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            SendMessageW(st->hwndFilter, CB_ADDSTRING, 0, (LPARAM)L"全部线程日志");
            SendMessageW(st->hwndFilter, CB_ADDSTRING, 0, (LPARAM)L"仅引擎 / 探测");
            for (int i = 0; i < ANT_MAX_THREADS; i++) {
                wchar_t lb[32];
                swprintf(lb, 32, L"仅 Ant #%d", i + 1);
                SendMessageW(st->hwndFilter, CB_ADDSTRING, 0, (LPARAM)lb);
            }
            SendMessageW(st->hwndFilter, CB_SETCURSEL, 0, 0);

            st->hwndClear = CreateWindowExW(0, L"BUTTON", L"清空日志",
                                            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                            154, 3, 76, 22, hwnd, (HMENU)IDC_LOG_CLEAR, g_app.hInstance, NULL);
            SendMessageW(st->hwndClear, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndList = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                           WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                           0, 28, 200, 100, hwnd, (HMENU)IDC_LOG_LIST, g_app.hInstance, NULL);
            SendMessageW(st->hwndList, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            ListView_SetExtendedListViewStyle(st->hwndList,
                                              LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

            LVCOLUMNW col;
            memset(&col, 0, sizeof(col));
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.pszText = L"时间"; col.cx = 76;  ListView_InsertColumn(st->hwndList, 0, &col);
            col.pszText = L"来源"; col.cx = 90;  ListView_InsertColumn(st->hwndList, 1, &col);
            col.pszText = L"通信 / 引擎日志"; col.cx = 420; ListView_InsertColumn(st->hwndList, 2, &col);
            return 0;
        }
        case WM_SIZE:
            if (st) layout_log_panel(hwnd, st);
            return 0;
        case WM_COMMAND:
            if (st) {
                if (LOWORD(wParam) == IDC_LOG_FILTER && HIWORD(wParam) == CBN_SELCHANGE) {
                    int sel = (int)SendMessageW(st->hwndFilter, CB_GETCURSEL, 0, 0);
                    st->filter_val = sel - 2;
                    AntTask *t = ant_app_find_task(g_app.selected_task_id);
                    populate_log_list(st, t);
                } else if (LOWORD(wParam) == IDC_LOG_CLEAR) {
                    AntTask *t = ant_app_find_task(g_app.selected_task_id);
                    if (t) {
                        ant_log_clear(&t->log);
                        populate_log_list(st, t);
                    }
                }
            }
            return 0;
        case WM_NOTIFY: {
            NMHDR *nm = (NMHDR *)lParam;
            if (st && nm->idFrom == IDC_LOG_LIST && nm->code == NM_CUSTOMDRAW) {
                NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lParam;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                    return CDRF_NOTIFYITEMDRAW;
                }
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    int row = (int)cd->nmcd.dwItemSpec;
                    if (row >= 0 && row < ANT_LOG_CAPACITY) {
                        switch (st->row_levels[row]) {
                            case ANT_LOG_OK:   cd->clrText = RGB(24, 132, 62); break;
                            case ANT_LOG_WARN: cd->clrText = RGB(196, 108, 0); break;
                            case ANT_LOG_ERR:  cd->clrText = RGB(204, 38, 38); break;
                            default:           cd->clrText = RGB(45, 55, 68);  break;
                        }
                    }
                    return CDRF_NEWFONT;
                }
            }
            break;
        }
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
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = ANT_LOG_PANEL_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_log_panel_create(HWND parent, HINSTANCE hInst, int id) {
    return CreateWindowExW(WS_EX_CLIENTEDGE, ANT_LOG_PANEL_CLASS, L"",
                           WS_CHILD | WS_CLIPCHILDREN,
                           0, 0, 100, 100, parent, (HMENU)(INT_PTR)id, hInst, NULL);
}

void ant_log_panel_refresh(HWND hwnd, AntTask *task, bool force) {
    if (!hwnd) return;
    LogPanelState *st = (LogPanelState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!st) return;

    uint32_t tid = task ? task->id : 0;
    uint64_t seq = task ? ant_log_latest_seq(&task->log) : 0;
    if (!force && tid == st->last_task_id && seq == st->last_seq) {
        return;
    }
    st->last_task_id = tid;
    st->last_seq = seq;
    populate_log_list(st, task);
}
