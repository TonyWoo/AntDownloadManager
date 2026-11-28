#include "ui/new_task_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_NEW_DLG_CLASS L"AntNewTaskDialogClass"

typedef struct {
    AntNewTaskParams *params;
    HWND hwndUrl;
    HWND hwndDir;
    HWND hwndFile;
    HWND hwndThreads;
    HWND hwndLimit;
    HWND hwndAuto;
    bool auto_start;
    bool user_edited_filename;
    bool done;
} NewDlgState;

static void read_clipboard_url(wchar_t *out, size_t cap) {
    out[0] = L'\0';
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    if (!OpenClipboard(NULL)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *txt = (const wchar_t *)GlobalLock(h);
        if (txt && ant_is_supported_url(txt)) {
            size_t i = 0;
            while (txt[i] && txt[i] != L'\r' && txt[i] != L'\n' && i + 1 < cap) {
                out[i] = txt[i];
                i++;
            }
            out[i] = L'\0';
        }
        if (txt) GlobalUnlock(h);
    }
    CloseClipboard();
}

static bool browse_folder(HWND owner, wchar_t *path_io, size_t cap) {
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = ant_tr(STR_NEW_BROWSE_TITLE);
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t chosen[MAX_PATH] = {0};
    bool ok = SHGetPathFromIDListW(pidl, chosen) != FALSE;
    CoTaskMemFree(pidl);
    if (ok && chosen[0]) {
        ant_wstrcpy(path_io, cap, chosen);
        return true;
    }
    return false;
}

static LRESULT CALLBACK new_dlg_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    NewDlgState *st = (NewDlgState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (NewDlgState *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());

            HINSTANCE hi = g_app.hInstance;
            int y = 16;
            int lbl_w = 96;
            int edit_x = 114;
            int edit_w = 374;
            DWORD edit_ex = ant_theme_is_dark() ? 0 : WS_EX_CLIENTEDGE;
            DWORD edit_st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (ant_theme_is_dark() ? WS_BORDER : 0);

            #define ADD_LABEL(text, yy) do { \
                HWND hl = CreateWindowExW(0, L"STATIC", (text), WS_CHILD | WS_VISIBLE | SS_RIGHT, \
                                          10, (yy) + 3, lbl_w, 20, hwnd, NULL, hi, NULL); \
                SendMessageW(hl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE); \
            } while (0)

            ADD_LABEL(ant_tr(STR_NEW_LBL_URL), y);
            st->hwndUrl = CreateWindowExW(edit_ex, L"EDIT", st->params->url, edit_st,
                                          edit_x, y, edit_w, 24, hwnd, (HMENU)IDC_NEW_URL, hi, NULL);
            SendMessageW(st->hwndUrl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y += 34;
            ADD_LABEL(ant_tr(STR_NEW_LBL_DIR), y);
            st->hwndDir = CreateWindowExW(edit_ex, L"EDIT", st->params->save_dir, edit_st,
                                          edit_x, y, edit_w - 84, 24, hwnd, (HMENU)IDC_NEW_DIR, hi, NULL);
            SendMessageW(st->hwndDir, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            HWND hBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           edit_x + edit_w - 76, y, 76, 24, hwnd, (HMENU)IDC_NEW_BROWSE, hi, NULL);
            SendMessageW(hBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y += 34;
            ADD_LABEL(ant_tr(STR_NEW_LBL_FILENAME), y);
            st->hwndFile = CreateWindowExW(edit_ex, L"EDIT", st->params->filename, edit_st,
                                           edit_x, y, edit_w, 24, hwnd, (HMENU)IDC_NEW_FILENAME, hi, NULL);
            SendMessageW(st->hwndFile, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y += 34;
            ADD_LABEL(ant_tr(STR_NEW_LBL_THREADS), y);
            st->hwndThreads = CreateWindowExW(0, L"COMBOBOX", NULL,
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                              edit_x, y, 108, 260, hwnd, (HMENU)IDC_NEW_THREADS, hi, NULL);
            SendMessageW(st->hwndThreads, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            for (int i = 1; i <= ANT_MAX_THREADS; i++) {
                wchar_t tb[32];
                swprintf(tb, 32, ant_tr(i == 1 ? STR_NEW_THREAD_ITEM_SINGULAR : STR_NEW_THREAD_ITEM_PLURAL), i);
                SendMessageW(st->hwndThreads, CB_ADDSTRING, 0, (LPARAM)tb);
            }
            int def_idx = st->params->thread_count - 1;
            if (def_idx < 0 || def_idx >= ANT_MAX_THREADS) def_idx = ANT_DEFAULT_THREADS - 1;
            SendMessageW(st->hwndThreads, CB_SETCURSEL, (WPARAM)def_idx, 0);

            HWND hLimLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_NEW_LBL_LIMIT),
                                           WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                           edit_x + 114, y + 3, 144, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hLimLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndLimit = CreateWindowExW(edit_ex, L"EDIT", L"0", edit_st | ES_NUMBER,
                                            edit_x + 264, y, 110, 24, hwnd, (HMENU)IDC_NEW_LIMIT, hi, NULL);
            SendMessageW(st->hwndLimit, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y += 36;
            st->auto_start = true;
            st->hwndAuto = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_CHK_AUTOSTART),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           edit_x, y, 320, 24, hwnd, (HMENU)IDC_NEW_AUTOSTART, hi, NULL);
            SendMessageW(st->hwndAuto, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y += 38;
            HWND hOk = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_START),
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       edit_x + edit_w - 190, y, 96, 30, hwnd, (HMENU)IDOK, hi, NULL);
            HWND hCancel = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_CANCEL),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           edit_x + edit_w - 86, y, 86, 30, hwnd, (HMENU)IDCANCEL, hi, NULL);
            SendMessageW(hOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(hCancel, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            #undef ADD_LABEL

            SetFocus(st->hwndUrl);
            SendMessageW(st->hwndUrl, EM_SETSEL, 0, -1);
            return 0;
        }
        case WM_ERASEBKGND: {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, ant_theme_brush_window());
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, c->text_primary);
            SetBkColor(hdc, c->bg_window);
            return (LRESULT)ant_theme_brush_window();
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, c->text_primary);
            SetBkColor(hdc, c->bg_surface);
            return (LRESULT)ant_theme_brush_surface();
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (st && dis->CtlID == IDC_NEW_AUTOSTART) {
                wchar_t txt[128] = {0};
                GetWindowTextW(dis->hwndItem, txt, 128);
                ant_gfx_draw_checkbox(dis->hDC, dis->rcItem, txt, st->auto_start, false, g_app.hFontUI);
                return TRUE;
            }
            const AntThemeColors *c = ant_theme_colors();
            bool dark = ant_theme_is_dark();
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool primary = (dis->CtlID == IDOK);

            COLORREF bg = primary ? (pressed ? c->accent_hover : c->accent)
                                  : (pressed ? c->btn_pressed : c->btn_bg);
            COLORREF bd = primary ? bg : c->btn_border;
            COLORREF fg = primary ? c->accent_text : c->text_primary;

            ant_draw_round_rect(dis->hDC, dis->rcItem, dark ? 5 : 3, bg, bd, 1);
            wchar_t txt[64] = {0};
            GetWindowTextW(dis->hwndItem, txt, 64);
            SetBkMode(dis->hDC, TRANSPARENT);
            HGDIOBJ of = SelectObject(dis->hDC, primary ? g_app.hFontBold : g_app.hFontUI);
            SetTextColor(dis->hDC, fg);
            DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, of);
            return TRUE;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_NEW_URL && code == EN_CHANGE && !st->user_edited_filename) {
                wchar_t url[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                if (ant_is_supported_url(url)) {
                    wchar_t fname[MAX_PATH] = {0};
                    ant_extract_filename_from_url(url, fname, MAX_PATH);
                    SetWindowTextW(st->hwndFile, fname);
                }
            } else if (id == IDC_NEW_FILENAME && code == EN_CHANGE) {
                if (GetFocus() == st->hwndFile) st->user_edited_filename = true;
            } else if (id == IDC_NEW_AUTOSTART) {
                st->auto_start = !st->auto_start;
                InvalidateRect(st->hwndAuto, NULL, FALSE);
            } else if (id == IDC_NEW_BROWSE) {
                wchar_t dir[MAX_PATH] = {0};
                GetWindowTextW(st->hwndDir, dir, MAX_PATH);
                if (browse_folder(hwnd, dir, MAX_PATH)) SetWindowTextW(st->hwndDir, dir);
            } else if (id == IDOK) {
                wchar_t url[ANT_MAX_URL] = {0};
                wchar_t dir[MAX_PATH] = {0};
                wchar_t fname[MAX_PATH] = {0};
                wchar_t lim_txt[32] = {0};

                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                GetWindowTextW(st->hwndDir, dir, MAX_PATH);
                GetWindowTextW(st->hwndFile, fname, MAX_PATH);
                GetWindowTextW(st->hwndLimit, lim_txt, 32);

                if (!ant_is_supported_url(url)) {
                    MessageBoxW(hwnd, ant_tr(STR_NEW_ERR_INVALID_URL), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
                    SetFocus(st->hwndUrl);
                    return 0;
                }
                if (dir[0] == L'\0') {
                    MessageBoxW(hwnd, ant_tr(STR_NEW_ERR_INVALID_DIR), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
                    SetFocus(st->hwndDir);
                    return 0;
                }

                ant_wstrcpy(st->params->url, ANT_MAX_URL, url);
                ant_wstrcpy(st->params->save_dir, MAX_PATH, dir);
                ant_wstrcpy(st->params->filename, MAX_PATH, fname);
                int sel = (int)SendMessageW(st->hwndThreads, CB_GETCURSEL, 0, 0);
                st->params->thread_count = (sel >= 0 && sel < ANT_MAX_THREADS) ? (sel + 1) : ANT_DEFAULT_THREADS;
                uint64_t kbps = _wcstoui64(lim_txt, NULL, 10);
                st->params->speed_limit_bps = kbps * 1024ULL;
                st->params->auto_start = st->auto_start;
                st->params->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (id == IDCANCEL) {
                st->params->accepted = false;
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                st->params->accepted = false;
                st->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_show_new_task_dialog_ex(HWND hwndParent, const wchar_t *prefill_url, bool from_clipboard, AntNewTaskParams *out) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = new_dlg_wndproc;
        wc.hInstance = g_app.hInstance;
        wc.hIcon = g_app.hIconBig;
        wc.hIconSm = g_app.hIconSmall;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_NEW_DLG_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    memset(out, 0, sizeof(*out));
    ant_wstrcpy(out->save_dir, MAX_PATH, g_app.last_save_dir);
    out->thread_count = g_app.last_thread_count > 0 ? g_app.last_thread_count : ANT_DEFAULT_THREADS;
    out->auto_start = true;

    if (prefill_url && ant_is_supported_url(prefill_url)) ant_wstrcpy(out->url, ANT_MAX_URL, prefill_url);
    else read_clipboard_url(out->url, ANT_MAX_URL);
    if (out->url[0]) ant_extract_filename_from_url(out->url, out->filename, MAX_PATH);

    NewDlgState st;
    memset(&st, 0, sizeof(st));
    st.params = out;

    bool parent_active_visible = (hwndParent && IsWindow(hwndParent) && IsWindowVisible(hwndParent) && !IsIconic(hwndParent));
    int dlg_w = 522, dlg_h = 278;
    RECT pr;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (parent_active_visible && !from_clipboard) {
        GetWindowRect(hwndParent, &pr);
        x = pr.left + ((pr.right - pr.left) - dlg_w) / 2;
        y = pr.top + ((pr.bottom - pr.top) - dlg_h) / 2;
    } else {
        RECT wa;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        x = wa.left + ((wa.right - wa.left) - dlg_w) / 2;
        y = wa.top + ((wa.bottom - wa.top) - dlg_h) / 2;
    }

    HWND owner = (from_clipboard && !parent_active_visible) ? NULL : hwndParent;
    DWORD ex_style = WS_EX_DLGMODALFRAME | (from_clipboard ? WS_EX_TOPMOST : 0);
    const wchar_t *title = from_clipboard ? ant_tr(STR_NEW_TITLE_CLIPBOARD) : ant_tr(STR_NEW_TITLE);

    if (hwndParent && parent_active_visible) EnableWindow(hwndParent, FALSE);
    HWND hwndDlg = CreateWindowExW(ex_style, ANT_NEW_DLG_CLASS, title,
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                   x, y, dlg_w, dlg_h, owner, NULL, g_app.hInstance, &st);
    if (hwndDlg && from_clipboard) {
        SetWindowPos(hwndDlg, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(hwndDlg);
    }

    MSG msg;
    while (!st.done && IsWindow(hwndDlg) && GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(hwndDlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(hwndDlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (!IsDialogMessageW(hwndDlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (hwndParent && parent_active_visible) {
        EnableWindow(hwndParent, TRUE);
        SetForegroundWindow(hwndParent);
    }
    return out->accepted;
}

bool ant_show_new_task_dialog(HWND hwndParent, const wchar_t *prefill_url, AntNewTaskParams *out) {
    return ant_show_new_task_dialog_ex(hwndParent, prefill_url, false, out);
}
