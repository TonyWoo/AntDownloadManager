#include "ui/task_list.h"
#include "app.h"
#include "util/url_parser.h"

static bool task_matches_category(const AntTask *t, AntCategory cat) {
    if (!t) return false;
    switch (cat) {
        case CAT_ALL:         return true;
        case CAT_DOWNLOADING: return (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING || t->status == TASK_QUEUED);
        case CAT_PAUSED:      return (t->status == TASK_PAUSED || t->status == TASK_PAUSING);
        case CAT_COMPLETED:   return (t->status == TASK_COMPLETED);
        case CAT_ERROR:       return (t->status == TASK_ERROR);
        default:              return true;
    }
}

HWND ant_task_list_create(HWND parent, HINSTANCE hInst, int id) {
    HWND hwnd = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                0, 0, 300, 200, parent, (HMENU)(INT_PTR)id, hInst, NULL);
    SendMessageW(hwnd, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
    ListView_SetExtendedListViewStyle(hwnd,
                                      LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);

    static const struct { const wchar_t *title; int width; int fmt; } cols[] = {
        { L"状态",     76,  LVCFMT_CENTER },
        { L"文件名",   240, LVCFMT_LEFT   },
        { L"总大小",   86,  LVCFMT_RIGHT  },
        { L"已下载",   86,  LVCFMT_RIGHT  },
        { L"总进度",   150, LVCFMT_CENTER },
        { L"当前速度", 92,  LVCFMT_RIGHT  },
        { L"剩余时间", 76,  LVCFMT_CENTER },
        { L"线程",     58,  LVCFMT_CENTER },
        { L"断点",     52,  LVCFMT_CENTER }
    };

    LVCOLUMNW col;
    memset(&col, 0, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    for (int i = 0; i < (int)(sizeof(cols) / sizeof(cols[0])); i++) {
        col.pszText = (LPWSTR)cols[i].title;
        col.cx = cols[i].width;
        col.fmt = cols[i].fmt;
        ListView_InsertColumn(hwnd, i, &col);
    }
    return hwnd;
}

static void set_item_text_if_changed(HWND hwndList, int row, int col, const wchar_t *text) {
    wchar_t cur[260] = {0};
    ListView_GetItemText(hwndList, row, col, cur, 260);
    if (wcscmp(cur, text) != 0) {
        ListView_SetItemText(hwndList, row, col, (LPWSTR)text);
    }
}

void ant_task_list_sync(HWND hwndList, AntCategory cat) {
    if (!hwndList) return;

    /* Collect visible task IDs */
    AntTask *visible[ANT_MAX_TASKS];
    int vis_count = 0;
    for (int i = 0; i < g_app.task_count; i++) {
        if (task_matches_category(g_app.tasks[i], cat)) {
            visible[vis_count++] = g_app.tasks[i];
        }
    }

    int existing = ListView_GetItemCount(hwndList);
    bool structure_changed = (existing != vis_count);
    if (!structure_changed) {
        for (int i = 0; i < vis_count; i++) {
            LVITEMW it = {0};
            it.mask = LVIF_PARAM;
            it.iItem = i;
            ListView_GetItem(hwndList, &it);
            if ((uint32_t)it.lParam != visible[i]->id) {
                structure_changed = true;
                break;
            }
        }
    }

    if (structure_changed) {
        SendMessageW(hwndList, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(hwndList);
        for (int i = 0; i < vis_count; i++) {
            LVITEMW it = {0};
            it.mask = LVIF_TEXT | LVIF_PARAM;
            it.iItem = i;
            it.lParam = (LPARAM)visible[i]->id;
            it.pszText = (LPWSTR)ant_task_status_text(visible[i]->status);
            ListView_InsertItem(hwndList, &it);
            if (visible[i]->id == g_app.selected_task_id) {
                ListView_SetItemState(hwndList, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            }
        }
        SendMessageW(hwndList, WM_SETREDRAW, TRUE, 0);
    }

    /* Update cell texts in-place without flicker */
    AntTaskSnapshot snap;
    for (int i = 0; i < vis_count; i++) {
        ant_task_capture_snapshot(visible[i], &snap);

        wchar_t s_tot[32], s_done[32], s_pct[32], s_spd[32], s_eta[32], s_thr[32];
        if (snap.total_size > 0) {
            ant_format_bytes(snap.total_size, s_tot, 32);
            double pct = (double)snap.downloaded_bytes * 100.0 / (double)snap.total_size;
            if (pct > 100.0) pct = 100.0;
            swprintf(s_pct, 32, L"%.1f%%", pct);
        } else {
            ant_wstrcpy(s_tot, 32, L"未知");
            ant_wstrcpy(s_pct, 32, (snap.status == TASK_COMPLETED) ? L"100.0%" : L"--");
        }
        ant_format_bytes(snap.downloaded_bytes, s_done, 32);
        ant_format_speed(snap.total_speed_bps, s_spd, 32);
        ant_format_eta(snap.eta_seconds, s_eta, 32);
        swprintf(s_thr, 32, L"%d/%d", snap.active_threads, snap.configured_threads);

        set_item_text_if_changed(hwndList, i, 0, ant_task_status_text(snap.status));
        set_item_text_if_changed(hwndList, i, 1, snap.filename);
        set_item_text_if_changed(hwndList, i, 2, s_tot);
        set_item_text_if_changed(hwndList, i, 3, s_done);
        set_item_text_if_changed(hwndList, i, 4, s_pct);
        set_item_text_if_changed(hwndList, i, 5, s_spd);
        set_item_text_if_changed(hwndList, i, 6, s_eta);
        set_item_text_if_changed(hwndList, i, 7, s_thr);
        set_item_text_if_changed(hwndList, i, 8, snap.supports_range ? L"支持" : L"单流");

        /* Invalidate only the progress bar cell so custom draw smoothly animates */
        if (snap.status == TASK_DOWNLOADING || snap.status == TASK_PROBING) {
            RECT subRc;
            if (ListView_GetSubItemRect(hwndList, i, 4, LVIR_BOUNDS, &subRc)) {
                InvalidateRect(hwndList, &subRc, FALSE);
            }
        }
    }
}

uint32_t ant_task_list_get_selected_id(HWND hwndList) {
    int sel = ListView_GetNextItem(hwndList, -1, LVNI_SELECTED);
    if (sel < 0) return 0;
    LVITEMW it = {0};
    it.mask = LVIF_PARAM;
    it.iItem = sel;
    if (ListView_GetItem(hwndList, &it)) {
        return (uint32_t)it.lParam;
    }
    return 0;
}

LRESULT ant_task_list_custom_draw(HWND hwndList, NMLVCUSTOMDRAW *cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
            int row = (int)cd->nmcd.dwItemSpec;
            int col = cd->iSubItem;
            LVITEMW it = {0};
            it.mask = LVIF_PARAM;
            it.iItem = row;
            if (!ListView_GetItem(hwndList, &it)) return CDRF_DODEFAULT;
            AntTask *t = ant_app_find_task((uint32_t)it.lParam);
            if (!t) return CDRF_DODEFAULT;

            if (col == 0) {
                switch (t->status) {
                    case TASK_DOWNLOADING: cd->clrText = RGB(0, 110, 200); break;
                    case TASK_COMPLETED:   cd->clrText = RGB(28, 145, 68); break;
                    case TASK_ERROR:       cd->clrText = RGB(205, 42, 42); break;
                    case TASK_PAUSED:      cd->clrText = RGB(120, 128, 138); break;
                    default:               cd->clrText = RGB(50, 60, 72); break;
                }
                return CDRF_NEWFONT;
            }

            /* Column 4: Owner-draw crisp NetAnts progress bar */
            if (col == 4) {
                RECT rc;
                if (!ListView_GetSubItemRect(hwndList, row, col, LVIR_BOUNDS, &rc)) {
                    return CDRF_DODEFAULT;
                }
                HDC hdc = cd->nmcd.hdc;
                bool selected = (ListView_GetItemState(hwndList, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;
                HBRUSH cellBg = CreateSolidBrush(selected ? GetSysColor(COLOR_HIGHLIGHT) : GetSysColor(COLOR_WINDOW));
                FillRect(hdc, &rc, cellBg);
                DeleteObject(cellBg);

                RECT bar = { rc.left + 4, rc.top + 3, rc.right - 4, rc.bottom - 3 };
                if (bar.right > bar.left + 8 && bar.bottom > bar.top + 4) {
                    HBRUSH bgBr = CreateSolidBrush(RGB(234, 238, 244));
                    HPEN bPen = CreatePen(PS_SOLID, 1, RGB(170, 182, 196));
                    HGDIOBJ ob = SelectObject(hdc, bgBr);
                    HGDIOBJ op = SelectObject(hdc, bPen);
                    Rectangle(hdc, bar.left, bar.top, bar.right, bar.bottom);
                    SelectObject(hdc, ob);
                    SelectObject(hdc, op);
                    DeleteObject(bgBr);
                    DeleteObject(bPen);

                    double pct = 0.0;
                    EnterCriticalSection(&t->lock);
                    uint64_t done = ant_task_calc_downloaded_locked(t);
                    uint64_t tot = t->total_size;
                    AntTaskStatus st = t->status;
                    LeaveCriticalSection(&t->lock);

                    if (st == TASK_COMPLETED) pct = 100.0;
                    else if (tot > 0) pct = (double)done * 100.0 / (double)tot;
                    if (pct > 100.0) pct = 100.0;

                    int iw = (bar.right - bar.left) - 2;
                    int fw = (int)((double)iw * pct / 100.0);
                    if (fw > 0) {
                        COLORREF fc = RGB(46, 184, 92);
                        if (st == TASK_DOWNLOADING || st == TASK_PROBING) fc = RGB(38, 168, 86);
                        else if (st == TASK_ERROR) fc = RGB(220, 72, 72);
                        else if (st == TASK_PAUSED) fc = RGB(145, 162, 180);
                        HBRUSH fBr = CreateSolidBrush(fc);
                        RECT fr = { bar.left + 1, bar.top + 1, bar.left + 1 + fw, bar.bottom - 1 };
                        FillRect(hdc, &fr, fBr);
                        DeleteObject(fBr);
                    }

                    wchar_t txt[32];
                    if (tot > 0 || st == TASK_COMPLETED) swprintf(txt, 32, L"%.1f%%", pct);
                    else ant_wstrcpy(txt, 32, L"下载中...");

                    SetBkMode(hdc, TRANSPARENT);
                    HGDIOBJ of = SelectObject(hdc, g_app.hFontSmall);
                    SetTextColor(hdc, (pct > 55.0) ? RGB(255, 255, 255) : RGB(35, 45, 58));
                    DrawTextW(hdc, txt, -1, &bar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    SelectObject(hdc, of);
                }
                return CDRF_SKIPDEFAULT;
            }
            return CDRF_DODEFAULT;
        }
        default:
            return CDRF_DODEFAULT;
    }
}
