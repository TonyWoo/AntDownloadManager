#include "ui/main_window.h"
#include "app.h"
#include "resource.h"
#include "core/engine.h"
#include "core/storage.h"
#include "ui/task_list.h"
#include "ui/block_map_ctrl.h"
#include "ui/thread_view_ctrl.h"
#include "ui/speed_graph_ctrl.h"
#include "ui/log_panel.h"
#include "ui/new_task_dlg.h"
#include "ui/tray_icon.h"
#include "ui/drop_basket.h"
#include "util/url_parser.h"

#define TIMER_UI_REFRESH 101
#define TOOLBAR_H        36
#define LEFT_TREE_W      148
#define SPLITTER_H       6

typedef struct {
    HWND hwndToolbar;
    HWND hwndTree;
    HWND hwndTaskList;
    HWND hwndTab;
    HWND hwndBlockMap;
    HWND hwndThreadView;
    HWND hwndSpeedGraph;
    HWND hwndLogPanel;
    HWND hwndStatus;

    HTREEITEM hTreeItems[5];
    int active_tab;
    double split_ratio; /* top pane height fraction (0.25 .. 0.75) */
    bool dragging_split;
    int split_y;
    int tick_counter;
} MainWinState;

static HMENU create_main_menu(void) {
    HMENU hBar = CreateMenu();

    HMENU hFile = CreatePopupMenu();
    AppendMenuW(hFile, MF_STRING, IDM_FILE_NEW, L"新建下载任务(&N)...\tCtrl+N");
    AppendMenuW(hFile, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hFile, MF_STRING, IDM_FILE_EXIT, L"退出程序(&X)");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hFile, L"文件(&F)");

    HMENU hTask = CreatePopupMenu();
    AppendMenuW(hTask, MF_STRING, IDM_TASK_START, L"开始 / 续传(&S)");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_PAUSE, L"暂停(&P)");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_RESTART, L"重新下载(&R)");
    AppendMenuW(hTask, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hTask, MF_STRING, IDM_TASK_START_ALL, L"全部开始");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_PAUSE_ALL, L"全部暂停");
    AppendMenuW(hTask, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hTask, MF_STRING, IDM_TASK_OPEN_FILE, L"打开已下载文件");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_OPEN_DIR, L"打开所在文件夹");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_COPY_URL, L"复制下载链接");
    AppendMenuW(hTask, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hTask, MF_STRING, IDM_TASK_DELETE, L"移除任务(&D)\tDel");
    AppendMenuW(hTask, MF_STRING, IDM_TASK_DELETE_FILE, L"删除任务及本地文件");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hTask, L"任务(&T)");

    HMENU hView = CreatePopupMenu();
    AppendMenuW(hView, MF_STRING | MF_CHECKED, IDM_VIEW_BASKET, L"显示悬浮蚂蚁篮(&B)");
    AppendMenuW(hView, MF_STRING | MF_CHECKED, IDM_VIEW_TOPMOST_BASKET, L"悬浮蚂蚁篮始终置顶");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hView, L"视图(&V)");

    HMENU hHelp = CreatePopupMenu();
    AppendMenuW(hHelp, MF_STRING, IDM_HELP_ABOUT, L"关于网络蚂蚁(&A)...");
    AppendMenuW(hBar, MF_POPUP, (UINT_PTR)hHelp, L"帮助(&H)");

    return hBar;
}

static HWND create_classic_toolbar(HWND parent, HINSTANCE hi) {
    HWND hBar = CreateWindowExW(0, L"STATIC", L"",
                                WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                0, 0, 800, TOOLBAR_H, parent, (HMENU)IDC_TOOLBAR, hi, NULL);

    static const struct { int id; const wchar_t *label; int w; } btns[] = {
        { IDM_FILE_NEW,       L"+ 新建下载",  88 },
        { IDM_TASK_START,     L"▶ 开始",      64 },
        { IDM_TASK_PAUSE,     L"⏸ 暂停",      64 },
        { IDM_TASK_START_ALL, L"全部开始",    74 },
        { IDM_TASK_PAUSE_ALL, L"全部暂停",    74 },
        { IDM_TASK_DELETE,    L"✕ 删除",      64 },
        { IDM_TASK_OPEN_DIR,  L"打开目录",    74 },
        { IDM_VIEW_BASKET,    L"蚂蚁篮",      66 }
    };

    int x = 8;
    for (int i = 0; i < (int)(sizeof(btns) / sizeof(btns[0])); i++) {
        HWND hb = CreateWindowExW(0, L"BUTTON", btns[i].label,
                                  WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  x, 5, btns[i].w, 26, parent, (HMENU)(INT_PTR)btns[i].id, hi, NULL);
        SendMessageW(hb, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
        x += btns[i].w + 6;
    }
    return hBar;
}

static void update_tree_counts(MainWinState *st) {
    int c_all = g_app.task_count, c_dl = 0, c_pause = 0, c_done = 0, c_err = 0;
    for (int i = 0; i < g_app.task_count; i++) {
        AntTask *t = g_app.tasks[i];
        if (!t) continue;
        switch (t->status) {
            case TASK_DOWNLOADING:
            case TASK_PROBING:
            case TASK_QUEUED:    c_dl++; break;
            case TASK_PAUSED:
            case TASK_PAUSING:   c_pause++; break;
            case TASK_COMPLETED: c_done++; break;
            case TASK_ERROR:     c_err++; break;
        }
    }
    wchar_t labels[5][64];
    swprintf(labels[0], 64, L"全部任务 (%d)", c_all);
    swprintf(labels[1], 64, L"正在下载 (%d)", c_dl);
    swprintf(labels[2], 64, L"已暂停 (%d)",   c_pause);
    swprintf(labels[3], 64, L"已完成 (%d)",   c_done);
    swprintf(labels[4], 64, L"下载出错 (%d)", c_err);

    for (int i = 0; i < 5; i++) {
        if (!st->hTreeItems[i]) continue;
        wchar_t cur[64] = {0};
        TVITEMW tvi = {0};
        tvi.mask = TVIF_TEXT | TVIF_HANDLE;
        tvi.hItem = st->hTreeItems[i];
        tvi.pszText = cur;
        tvi.cchTextMax = 64;
        TreeView_GetItem(st->hwndTree, &tvi);
        if (wcscmp(cur, labels[i]) != 0) {
            tvi.pszText = labels[i];
            TreeView_SetItem(st->hwndTree, &tvi);
        }
    }
}

static void switch_detail_tab(MainWinState *st, int tab_idx) {
    st->active_tab = tab_idx;
    ShowWindow(st->hwndBlockMap,   tab_idx == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndThreadView, tab_idx == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndSpeedGraph, tab_idx == 2 ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndLogPanel,   tab_idx == 3 ? SW_SHOW : SW_HIDE);

    AntTask *sel = ant_app_find_task(g_app.selected_task_id);
    if (tab_idx == 3) {
        ant_log_panel_refresh(st->hwndLogPanel, sel, true);
    }
}

static void layout_main_window(HWND hwnd, MainWinState *st) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    SendMessageW(st->hwndStatus, WM_SIZE, 0, 0);
    RECT sbRc;
    GetWindowRect(st->hwndStatus, &sbRc);
    int sb_h = sbRc.bottom - sbRc.top;

    int parts[4] = { 190, 320, w - 190, -1 };
    if (parts[2] < 380) parts[2] = 380;
    SendMessageW(st->hwndStatus, SB_SETPARTS, 4, (LPARAM)parts);

    MoveWindow(st->hwndToolbar, 0, 0, w, TOOLBAR_H, TRUE);

    int body_top = TOOLBAR_H + 2;
    int body_h = h - body_top - sb_h - 2;
    if (body_h < 120) body_h = 120;

    /* Left Category Tree */
    MoveWindow(st->hwndTree, 4, body_top, LEFT_TREE_W, body_h, TRUE);

    /* Right Split Panes */
    int rx = LEFT_TREE_W + 10;
    int rw = w - rx - 4;
    if (rw < 200) rw = 200;

    int top_h = (int)((double)body_h * st->split_ratio);
    if (top_h < 100) top_h = 100;
    if (top_h > body_h - 140) top_h = body_h - 140;
    st->split_y = body_top + top_h;

    MoveWindow(st->hwndTaskList, rx, body_top, rw, top_h, TRUE);

    int bot_top = st->split_y + SPLITTER_H;
    int bot_h = (body_top + body_h) - bot_top;
    if (bot_h < 100) bot_h = 100;

    MoveWindow(st->hwndTab, rx, bot_top, rw, bot_h, TRUE);

    /* Calculate TabControl display rect inside client coordinates */
    RECT tabRc = { rx, bot_top, rx + rw, bot_top + bot_h };
    TabCtrl_AdjustRect(st->hwndTab, FALSE, &tabRc);
    int cx = tabRc.left + 2;
    int cy = tabRc.top + 2;
    int cw = (tabRc.right - tabRc.left) - 4;
    int ch = (tabRc.bottom - tabRc.top) - 4;
    if (cw < 40) cw = 40;
    if (ch < 40) ch = 40;

    MoveWindow(st->hwndBlockMap,   cx, cy, cw, ch, TRUE);
    MoveWindow(st->hwndThreadView, cx, cy, cw, ch, TRUE);
    MoveWindow(st->hwndSpeedGraph, cx, cy, cw, ch, TRUE);
    MoveWindow(st->hwndLogPanel,   cx, cy, cw, ch, TRUE);
}

static void refresh_all_views(HWND hwnd, MainWinState *st, bool force_log) {
    ant_task_list_sync(st->hwndTaskList, g_app.current_category);
    update_tree_counts(st);

    AntTask *sel = ant_app_find_task(g_app.selected_task_id);
    if (sel) {
        AntTaskSnapshot snap;
        ant_task_capture_snapshot(sel, &snap);
        ant_block_map_set_snapshot(st->hwndBlockMap, &snap, true);
        ant_thread_view_set_snapshot(st->hwndThreadView, &snap, true);
        ant_speed_graph_set_snapshot(st->hwndSpeedGraph, &snap, true);
        if (st->active_tab == 3 || force_log) {
            ant_log_panel_refresh(st->hwndLogPanel, sel, force_log);
        }

        wchar_t s_sel[128];
        swprintf(s_sel, 128, L"已选: %ls | 线程 %d/%d | %ls",
                 snap.filename, snap.active_threads, snap.configured_threads,
                 snap.supports_range ? L"支持断点续传" : L"单流模式");
        SendMessageW(st->hwndStatus, SB_SETTEXTW, 2, (LPARAM)s_sel);
    } else {
        ant_block_map_set_snapshot(st->hwndBlockMap, NULL, false);
        ant_thread_view_set_snapshot(st->hwndThreadView, NULL, false);
        ant_speed_graph_set_snapshot(st->hwndSpeedGraph, NULL, false);
        if (st->active_tab == 3 || force_log) {
            ant_log_panel_refresh(st->hwndLogPanel, NULL, force_log);
        }
        SendMessageW(st->hwndStatus, SB_SETTEXTW, 2, (LPARAM)L"未选中任务");
    }

    double total_bps = 0.0, avg_prog = 0.0;
    int active_cnt = 0;
    ant_app_get_global_stats(&total_bps, &active_cnt, &avg_prog);

    wchar_t spd[32], sb0[64], sb1[64];
    ant_format_speed(total_bps, spd, 32);
    swprintf(sb0, 64, L"全局速度: %ls", spd);
    swprintf(sb1, 64, L"活动任务: %d / %d", active_cnt, g_app.task_count);
    SendMessageW(st->hwndStatus, SB_SETTEXTW, 0, (LPARAM)sb0);
    SendMessageW(st->hwndStatus, SB_SETTEXTW, 1, (LPARAM)sb1);

    /* Refresh disk free space & tray tooltip every ~1.5s */
    if ((st->tick_counter % 10) == 0) {
        ULARGE_INTEGER avail = {0};
        if (GetDiskFreeSpaceExW(g_app.last_save_dir, &avail, NULL, NULL)) {
            wchar_t fs[32], sb3[64];
            ant_format_bytes(avail.QuadPart, fs, 32);
            swprintf(sb3, 64, L"磁盘可用: %ls", fs);
            SendMessageW(st->hwndStatus, SB_SETTEXTW, 3, (LPARAM)sb3);
        }
        ant_tray_update_tip(hwnd, total_bps, active_cnt);
    }
    ant_basket_update(g_app.hwndBasket, total_bps, active_cnt, avg_prog);
    st->tick_counter++;
}

static void open_new_task_flow(HWND hwnd, MainWinState *st, const wchar_t *prefill_url) {
    AntNewTaskParams p;
    if (ant_show_new_task_dialog(hwnd, prefill_url, &p)) {
        AntTask *t = ant_app_add_task(p.url, p.save_dir, p.filename,
                                      p.thread_count, p.speed_limit_bps, p.auto_start);
        if (t) {
            g_app.selected_task_id = t->id;
            refresh_all_views(hwnd, st, true);
        } else {
            MessageBoxW(hwnd, L"无法创建更多任务（已达上限）。", L"错误", MB_ICONERROR);
        }
    }
}

static void show_task_context_menu(HWND hwnd, AntTask *t) {
    if (!t) return;
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    bool running = (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING || t->status == TASK_QUEUED);
    AppendMenuW(hMenu, MF_STRING | (running || t->status == TASK_COMPLETED ? MF_GRAYED : 0),
                IDM_TASK_START, L"开始 / 断点续传");
    AppendMenuW(hMenu, MF_STRING | (!running ? MF_GRAYED : 0),
                IDM_TASK_PAUSE, L"暂停下载");
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_RESTART, L"重新下载");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (t->status != TASK_COMPLETED ? MF_GRAYED : 0),
                IDM_TASK_OPEN_FILE, L"打开文件");
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_OPEN_DIR, L"打开所在文件夹");
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_COPY_URL, L"复制下载链接");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_DELETE, L"移除任务");
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_DELETE_FILE, L"删除任务及本地文件");

    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(hMenu);
}

static void copy_text_to_clipboard(HWND hwnd, const wchar_t *text) {
    if (!text) return;
    size_t bytes = (wcslen(text) + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return;
    memcpy(GlobalLock(hMem), text, bytes);
    GlobalUnlock(hMem);
    if (OpenClipboard(hwnd)) {
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, hMem);
        CloseClipboard();
    } else {
        GlobalFree(hMem);
    }
}

static void update_view_menu_checks(HWND hwnd) {
    HMENU hBar = GetMenu(hwnd);
    if (!hBar) return;
    CheckMenuItem(hBar, IDM_VIEW_BASKET, MF_BYCOMMAND | (g_app.basket_visible ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(hBar, IDM_VIEW_TOPMOST_BASKET, MF_BYCOMMAND | (g_app.basket_topmost ? MF_CHECKED : MF_UNCHECKED));
}

static LRESULT CALLBACK main_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWinState *st = (MainWinState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            st = (MainWinState *)calloc(1, sizeof(MainWinState));
            st->split_ratio = 0.44;
            st->active_tab = 0;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            g_app.hwndMain = hwnd;

            HINSTANCE hi = g_app.hInstance;
            st->hwndToolbar = create_classic_toolbar(hwnd, hi);

            /* Left Category TreeView */
            st->hwndTree = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
                                           WS_CHILD | WS_VISIBLE | TVS_SHOWSELALWAYS | TVS_FULLROWSELECT,
                                           0, 0, LEFT_TREE_W, 300, hwnd, (HMENU)IDC_CAT_TREE, hi, NULL);
            SendMessageW(st->hwndTree, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            static const wchar_t *cat_names[5] = {
                L"全部任务 (0)", L"正在下载 (0)", L"已暂停 (0)", L"已完成 (0)", L"下载出错 (0)"
            };
            for (int i = 0; i < 5; i++) {
                TVINSERTSTRUCTW tvis = {0};
                tvis.hParent = TVI_ROOT;
                tvis.hInsertAfter = TVI_LAST;
                tvis.item.mask = TVIF_TEXT | TVIF_PARAM;
                tvis.item.pszText = (LPWSTR)cat_names[i];
                tvis.item.lParam = (LPARAM)i;
                st->hTreeItems[i] = TreeView_InsertItem(st->hwndTree, &tvis);
            }
            TreeView_SelectItem(st->hwndTree, st->hTreeItems[0]);

            /* Right-Top Task ListView */
            st->hwndTaskList = ant_task_list_create(hwnd, hi, IDC_TASK_LIST);

            /* Right-Bottom TabControl */
            st->hwndTab = CreateWindowExW(0, WC_TABCONTROLW, L"",
                                          WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                          0, 0, 400, 200, hwnd, (HMENU)IDC_DETAIL_TAB, hi, NULL);
            SendMessageW(st->hwndTab, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            static const wchar_t *tab_titles[4] = {
                L"蚂蚁区块图", L"单线程进度", L"速度曲线", L"线程日志"
            };
            for (int i = 0; i < 4; i++) {
                TCITEMW ti = {0};
                ti.mask = TCIF_TEXT;
                ti.pszText = (LPWSTR)tab_titles[i];
                TabCtrl_InsertItem(st->hwndTab, i, &ti);
            }

            st->hwndBlockMap   = ant_block_map_create(hwnd, hi, IDC_BLOCK_MAP);
            st->hwndThreadView = ant_thread_view_create(hwnd, hi, IDC_THREAD_VIEW);
            st->hwndSpeedGraph = ant_speed_graph_create(hwnd, hi, IDC_SPEED_GRAPH);
            st->hwndLogPanel   = ant_log_panel_create(hwnd, hi, IDC_LOG_PANEL);
            switch_detail_tab(st, 0);

            /* Bottom StatusBar */
            st->hwndStatus = CreateWindowExW(0, STATUSCLASSNAMEW, NULL,
                                             WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                             0, 0, 0, 0, hwnd, (HMENU)IDC_STATUSBAR, hi, NULL);
            SendMessageW(st->hwndStatus, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            /* Tray Icon & Floating Ant Basket */
            ant_tray_add(hwnd, g_app.hIconSmall);
            g_app.hwndBasket = ant_basket_create(hwnd, hi);

            /* Restore saved tasks from previous session */
            ant_app_load_saved_tasks(hwnd);
            refresh_all_views(hwnd, st, true);

            SetTimer(hwnd, TIMER_UI_REFRESH, ANT_UI_TIMER_MS, NULL);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO *mmi = (MINMAXINFO *)lParam;
            mmi->ptMinTrackSize.x = 760;
            mmi->ptMinTrackSize.y = 480;
            return 0;
        }
        case WM_SIZE:
            if (st) layout_main_window(hwnd, st);
            return 0;
        case WM_SETCURSOR:
            if (st && LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                if (pt.x > LEFT_TREE_W + 6 && pt.y >= st->split_y - 2 && pt.y <= st->split_y + SPLITTER_H + 2) {
                    SetCursor(LoadCursorW(NULL, IDC_SIZENS));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN:
            if (st) {
                int mx = GET_X_LPARAM(lParam);
                int my = GET_Y_LPARAM(lParam);
                if (mx > LEFT_TREE_W + 6 && my >= st->split_y - 2 && my <= st->split_y + SPLITTER_H + 2) {
                    st->dragging_split = true;
                    SetCapture(hwnd);
                    return 0;
                }
            }
            break;
        case WM_MOUSEMOVE:
            if (st && st->dragging_split) {
                RECT rc, sbRc;
                GetClientRect(hwnd, &rc);
                GetWindowRect(st->hwndStatus, &sbRc);
                int body_top = TOOLBAR_H + 2;
                int body_h = (rc.bottom - rc.top) - body_top - (sbRc.bottom - sbRc.top) - 2;
                int my = GET_Y_LPARAM(lParam);
                if (body_h > 200) {
                    double ratio = (double)(my - body_top) / (double)body_h;
                    if (ratio < 0.22) ratio = 0.22;
                    if (ratio > 0.78) ratio = 0.78;
                    st->split_ratio = ratio;
                    layout_main_window(hwnd, st);
                }
                return 0;
            }
            break;
        case WM_LBUTTONUP:
            if (st && st->dragging_split) {
                st->dragging_split = false;
                ReleaseCapture();
                return 0;
            }
            break;
        case WM_TIMER:
            if (wParam == TIMER_UI_REFRESH && st) {
                refresh_all_views(hwnd, st, false);
            }
            return 0;
        case WM_APP_TASK_EVENT: {
            if (!st) return 0;
            uint32_t tid = (uint32_t)lParam;
            AntTask *t = ant_app_find_task(tid);
            ant_storage_save_task_list(g_app.tasks, g_app.task_count);
            if (wParam == ANT_EVT_COMPLETED && t) {
                wchar_t msg_txt[320];
                swprintf(msg_txt, 320, L"%ls 已下载完成！", t->filename);
                ant_tray_notify(hwnd, L"网络蚂蚁 - 下载完成", msg_txt, NIIF_INFO);
            }
            refresh_all_views(hwnd, st, true);
            return 0;
        }
        case WM_APP_TRAY_ICON:
            if (lParam == WM_LBUTTONDBLCLK) {
                ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
            } else if (lParam == WM_RBUTTONUP) {
                ant_tray_show_context_menu(hwnd);
            }
            return 0;
        case WM_APP_SHOW_MAIN:
            ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
            SetForegroundWindow(hwnd);
            return 0;
        case WM_APP_BASKET_DROP: {
            wchar_t *dropped_url = (wchar_t *)lParam;
            if (dropped_url) {
                ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
                SetForegroundWindow(hwnd);
                open_new_task_flow(hwnd, st, dropped_url);
                free(dropped_url);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            AntTask *sel = ant_app_find_task(g_app.selected_task_id);
            switch (id) {
                case IDM_FILE_NEW:
                    open_new_task_flow(hwnd, st, NULL);
                    break;
                case IDM_FILE_EXIT:
                    g_app.exiting = true;
                    DestroyWindow(hwnd);
                    break;
                case IDM_TASK_START:
                    if (sel) {
                        ant_engine_start_task(sel);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_PAUSE:
                    if (sel) {
                        ant_engine_pause_task(sel);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_RESTART:
                    if (sel) {
                        ant_engine_stop_and_wait(sel);
                        DeleteFileW(sel->part_path);
                        DeleteFileW(sel->meta_path);
                        EnterCriticalSection(&sel->lock);
                        sel->probed = false;
                        sel->segment_count = 0;
                        sel->status = TASK_PAUSED;
                        for (int i = 0; i < ANT_MAX_THREADS; i++) {
                            sel->threads[i].total_bytes = 0;
                            sel->threads[i].segments_completed = 0;
                        }
                        LeaveCriticalSection(&sel->lock);
                        ant_engine_start_task(sel);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_START_ALL:
                    ant_app_start_all();
                    refresh_all_views(hwnd, st, true);
                    break;
                case IDM_TASK_PAUSE_ALL:
                    ant_app_pause_all();
                    refresh_all_views(hwnd, st, true);
                    break;
                case IDM_TASK_DELETE:
                    if (sel) {
                        ant_app_remove_task(sel->id, false);
                        refresh_all_views(hwnd, st, true);
                    }
                    break;
                case IDM_TASK_DELETE_FILE:
                    if (sel) {
                        wchar_t q[384];
                        swprintf(q, 384, L"确定删除任务「%ls」并同时删除本地磁盘文件吗？", sel->filename);
                        if (MessageBoxW(hwnd, q, L"确认删除", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                            ant_app_remove_task(sel->id, true);
                            refresh_all_views(hwnd, st, true);
                        }
                    }
                    break;
                case IDM_TASK_OPEN_DIR:
                    if (sel) {
                        if (GetFileAttributesW(sel->full_path) != INVALID_FILE_ATTRIBUTES) {
                            wchar_t arg[MAX_PATH + 32];
                            swprintf(arg, MAX_PATH + 32, L"/select,\"%ls\"", sel->full_path);
                            ShellExecuteW(hwnd, L"open", L"explorer.exe", arg, NULL, SW_SHOWNORMAL);
                        } else {
                            ShellExecuteW(hwnd, L"open", sel->save_dir, NULL, NULL, SW_SHOWNORMAL);
                        }
                    }
                    break;
                case IDM_TASK_OPEN_FILE:
                    if (sel && sel->status == TASK_COMPLETED) {
                        ShellExecuteW(hwnd, L"open", sel->full_path, NULL, NULL, SW_SHOWNORMAL);
                    }
                    break;
                case IDM_TASK_COPY_URL:
                    if (sel) copy_text_to_clipboard(hwnd, sel->url);
                    break;
                case IDM_VIEW_BASKET:
                    ant_basket_set_visible(g_app.hwndBasket, !g_app.basket_visible);
                    update_view_menu_checks(hwnd);
                    break;
                case IDM_VIEW_TOPMOST_BASKET:
                    ant_basket_set_topmost(g_app.hwndBasket, !g_app.basket_topmost);
                    update_view_menu_checks(hwnd);
                    break;
                case IDM_VIEW_SHOW_MAIN:
                    ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
                    SetForegroundWindow(hwnd);
                    break;
                case IDM_HELP_ABOUT:
                    MessageBoxW(hwnd,
                                L"AntDownloadManager (仿网络蚂蚁多线程下载器) v1.0\n\n"
                                L"• 纯 C (C11) + 原生 Win32 API + WinHTTP 零第三方依赖构建\n"
                                L"• 支持 1~16 线程 HTTP/HTTPS 断点续传与动态分片窃取\n"
                                L"• 双缓冲 GDI 实时渲染蚂蚁区块图、单线程进度与速度曲线\n"
                                L"• 支持悬浮蚂蚁篮拖放链接与系统托盘通知",
                                L"关于网络蚂蚁", MB_OK | MB_ICONINFORMATION);
                    break;
            }
            return 0;
        }
        case WM_NOTIFY: {
            if (!st) break;
            NMHDR *nm = (NMHDR *)lParam;
            if (nm->idFrom == IDC_TASK_LIST) {
                if (nm->code == NM_CUSTOMDRAW) {
                    return ant_task_list_custom_draw(st->hwndTaskList, (NMLVCUSTOMDRAW *)lParam);
                } else if (nm->code == LVN_ITEMCHANGED) {
                    NMLISTVIEW *lv = (NMLISTVIEW *)lParam;
                    if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                        uint32_t id = ant_task_list_get_selected_id(st->hwndTaskList);
                        if (id != 0 && id != g_app.selected_task_id) {
                            g_app.selected_task_id = id;
                            refresh_all_views(hwnd, st, true);
                        }
                    }
                } else if (nm->code == NM_RCLICK) {
                    uint32_t id = ant_task_list_get_selected_id(st->hwndTaskList);
                    if (id != 0) {
                        g_app.selected_task_id = id;
                        show_task_context_menu(hwnd, ant_app_find_task(id));
                    }
                } else if (nm->code == NM_DBLCLK) {
                    AntTask *sel = ant_app_find_task(g_app.selected_task_id);
                    if (sel) {
                        if (sel->status == TASK_COMPLETED) {
                            SendMessageW(hwnd, WM_COMMAND, IDM_TASK_OPEN_FILE, 0);
                        } else if (sel->status == TASK_DOWNLOADING) {
                            SendMessageW(hwnd, WM_COMMAND, IDM_TASK_PAUSE, 0);
                        } else {
                            SendMessageW(hwnd, WM_COMMAND, IDM_TASK_START, 0);
                        }
                    }
                } else if (nm->code == LVN_KEYDOWN) {
                    NMLVKEYDOWN *kd = (NMLVKEYDOWN *)lParam;
                    if (kd->wVKey == VK_DELETE) {
                        SendMessageW(hwnd, WM_COMMAND, IDM_TASK_DELETE, 0);
                    }
                }
            } else if (nm->idFrom == IDC_DETAIL_TAB && nm->code == TCN_SELCHANGE) {
                int sel_tab = TabCtrl_GetCurSel(st->hwndTab);
                switch_detail_tab(st, sel_tab);
            } else if (nm->idFrom == IDC_CAT_TREE && nm->code == TVN_SELCHANGEDW) {
                NMTREEVIEWW *tv = (NMTREEVIEWW *)lParam;
                g_app.current_category = (AntCategory)tv->itemNew.lParam;
                refresh_all_views(hwnd, st, true);
            }
            break;
        }
        case WM_CLOSE: {
            if (!g_app.exiting) {
                double bps = 0.0;
                int active = 0;
                ant_app_get_global_stats(&bps, &active, NULL);
                if (active > 0) {
                    /* Minimize to tray while active downloads continue */
                    ShowWindow(hwnd, SW_HIDE);
                    ant_tray_notify(hwnd, L"网络蚂蚁仍在后台下载",
                                    L"程序已最小化到系统托盘，双击托盘图标或蚂蚁篮可恢复主窗口。",
                                    NIIF_INFO);
                    return 0;
                }
            }
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_REFRESH);
            ant_tray_remove(hwnd);
            if (g_app.hwndBasket) {
                DestroyWindow(g_app.hwndBasket);
                g_app.hwndBasket = NULL;
            }
            if (st) {
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_main_window_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_wndproc;
    wc.hInstance = hInst;
    wc.hIcon = g_app.hIconBig;
    wc.hIconSm = g_app.hIconSmall;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = ANT_MAIN_WND_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_main_window_create(HINSTANCE hInst) {
    int w = 1040, h = 680;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    if (x < 20) x = 20;
    if (y < 20) y = 20;

    HMENU hMenu = create_main_menu();
    HWND hwnd = CreateWindowExW(0, ANT_MAIN_WND_CLASS, ANT_APP_NAME,
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, h, NULL, hMenu, hInst, NULL);
    return hwnd;
}
