#include "ui/settings_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_SETTINGS_DLG_CLASS L"AntSettingsDialogClass"

typedef struct {
    HWND hwndClipEnable;
    HWND hwndClipExts;
    HWND hwndClipReset;
    HWND hwndSaveDir;
    HWND hwndThreads;
    HWND hwndLanguage;
    HWND hwndBasketShow;
    HWND hwndBasketTop;
    HWND hwndShowSplash;
    HWND hwndAutoUpdate;
    bool clip_enable;
    bool show_splash;
    bool basket_show;
    bool basket_top;
    bool auto_update;
    bool saved;
    bool done;
} SettingsDlgState;

static bool browse_settings_folder(HWND owner, wchar_t *path_io, size_t cap) {
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = ant_tr(STR_SET_BROWSE_TITLE);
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

static void sync_clip_controls_enabled(SettingsDlgState *st) {
    EnableWindow(st->hwndClipExts, st->clip_enable ? TRUE : FALSE);
    EnableWindow(st->hwndClipReset, st->clip_enable ? TRUE : FALSE);
}

static LRESULT CALLBACK settings_dlg_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsDlgState *st = (SettingsDlgState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (SettingsDlgState *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());

            HINSTANCE hi = g_app.hInstance;
            bool dark = ant_theme_is_dark();
            DWORD edit_ex = dark ? 0 : WS_EX_CLIENTEDGE;
            DWORD edit_st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (dark ? WS_BORDER : 0);
            DWORD multi_st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | (dark ? WS_BORDER : 0);

            int pad_x = 20;
            int content_w = 504;
            int y = 16;

            /* Section 1: Clipboard Monitor */
            HWND hSec1 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_CLIPBOARD),
                                         WS_CHILD | WS_VISIBLE,
                                         pad_x, y, 280, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec1, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            y += 26;

            st->clip_enable = g_app.clipboard_monitor;
            st->show_splash = g_app.show_splash;
            st->basket_show = g_app.basket_visible;
            st->basket_top  = g_app.basket_topmost;
            st->auto_update = g_app.auto_check_update;

            st->hwndClipEnable = CreateWindowExW(0, L"BUTTON",
                                                 ant_tr(STR_SET_CHK_CLIP_ENABLE),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, content_w - 8, 24,
                                                 hwnd, (HMENU)IDC_SET_CLIP_ENABLE, hi, NULL);
            SendMessageW(st->hwndClipEnable, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            y += 28;

            HWND hExtLbl = CreateWindowExW(0, L"STATIC",
                                           ant_tr(STR_SET_LBL_CLIP_EXTS),
                                           WS_CHILD | WS_VISIBLE,
                                           pad_x + 4, y, content_w - 104, 18, hwnd, NULL, hi, NULL);
            SendMessageW(hExtLbl, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndClipReset = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_BTN_CLIP_RESET),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + content_w - 94, y - 3, 94, 22,
                                                hwnd, (HMENU)IDC_SET_CLIP_RESET, hi, NULL);
            SendMessageW(st->hwndClipReset, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            y += 23;

            st->hwndClipExts = CreateWindowExW(edit_ex, L"EDIT", g_app.clipboard_exts, multi_st,
                                               pad_x + 4, y, content_w - 4, 62,
                                               hwnd, (HMENU)IDC_SET_CLIP_EXTS, hi, NULL);
            SendMessageW(st->hwndClipExts, WM_SETFONT, (WPARAM)g_app.hFontMono, TRUE);
            y += 76;

            /* Section 2: General Download Settings */
            HWND hSec2 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_GENERAL),
                                         WS_CHILD | WS_VISIBLE,
                                         pad_x, y, 280, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec2, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            y += 26;

            HWND hDirLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_SAVE_DIR),
                                           WS_CHILD | WS_VISIBLE | SS_LEFT,
                                           pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hDirLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndSaveDir = CreateWindowExW(edit_ex, L"EDIT", g_app.last_save_dir, edit_st,
                                              pad_x + 114, y, content_w - 198, 24,
                                              hwnd, (HMENU)IDC_SET_SAVE_DIR, hi, NULL);
            SendMessageW(st->hwndSaveDir, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            HWND hBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           pad_x + content_w - 76, y, 76, 24,
                                           hwnd, (HMENU)IDC_SET_BROWSE_DIR, hi, NULL);
            SendMessageW(hBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            y += 34;

            HWND hThrLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_THREADS),
                                           WS_CHILD | WS_VISIBLE | SS_LEFT,
                                           pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hThrLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndThreads = CreateWindowExW(0, L"COMBOBOX", NULL,
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                              pad_x + 114, y, 120, 260,
                                              hwnd, (HMENU)IDC_SET_THREADS, hi, NULL);
            SendMessageW(st->hwndThreads, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            for (int i = 1; i <= ANT_MAX_THREADS; i++) {
                wchar_t tb[32];
                swprintf(tb, 32, ant_tr(i == 1 ? STR_NEW_THREAD_ITEM_SINGULAR : STR_NEW_THREAD_ITEM_PLURAL), i);
                SendMessageW(st->hwndThreads, CB_ADDSTRING, 0, (LPARAM)tb);
            }
            int sel_thr = g_app.last_thread_count - 1;
            if (sel_thr < 0 || sel_thr >= ANT_MAX_THREADS) sel_thr = ANT_DEFAULT_THREADS - 1;
            SendMessageW(st->hwndThreads, CB_SETCURSEL, (WPARAM)sel_thr, 0);
            y += 40;

            /* Section 3: Interface & Startup */
            HWND hSec3 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_UI),
                                         WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                         pad_x, y, 280, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec3, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            y += 26;

            HWND hLangLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_LANGUAGE),
                                            WS_CHILD | WS_VISIBLE | SS_LEFT,
                                            pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hLangLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndLanguage = CreateWindowExW(0, L"COMBOBOX", NULL,
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                               pad_x + 114, y, 160, 120,
                                               hwnd, (HMENU)IDC_SET_LANGUAGE, hi, NULL);
            SendMessageW(st->hwndLanguage, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndLanguage, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_MENU_LANG_ZH));
            SendMessageW(st->hwndLanguage, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_MENU_LANG_EN));
            SendMessageW(st->hwndLanguage, CB_SETCURSEL,
                         (WPARAM)(ant_i18n_get_lang() == ANT_LANG_EN_US ? 1 : 0), 0);
            y += 34;

            st->hwndShowSplash = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_SPLASH),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 420, 24,
                                                 hwnd, (HMENU)IDC_SET_SHOW_SPLASH, hi, NULL);
            SendMessageW(st->hwndShowSplash, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            y += 28;

            st->hwndBasketShow = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_BASKET_SHOW),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 224, 24,
                                                 hwnd, (HMENU)IDC_SET_BASKET_SHOW, hi, NULL);
            SendMessageW(st->hwndBasketShow, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndBasketTop = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_BASKET_TOP),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + 236, y, 250, 24,
                                                hwnd, (HMENU)IDC_SET_BASKET_TOP, hi, NULL);
            SendMessageW(st->hwndBasketTop, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            y += 28;

            st->hwndAutoUpdate = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_AUTO_UPDATE),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 460, 24,
                                                 hwnd, (HMENU)IDC_SET_AUTO_UPDATE, hi, NULL);
            SendMessageW(st->hwndAutoUpdate, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            y += 38;

            /* Bottom OK / Cancel buttons */
            HWND hOk = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_BTN_SAVE),
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       pad_x + content_w - 190, y, 96, 30,
                                       hwnd, (HMENU)IDOK, hi, NULL);
            HWND hCancel = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_CANCEL),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           pad_x + content_w - 86, y, 86, 30,
                                           hwnd, (HMENU)IDCANCEL, hi, NULL);
            SendMessageW(hOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(hCancel, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            sync_clip_controls_enabled(st);
            return 0;
        }
        case WM_ERASEBKGND: {
            HDC hdc = (HDC)wParam;
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, ant_theme_brush_window());
            return 1;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            const AntThemeColors *c = ant_theme_colors();
            RECT rc;
            GetClientRect(hwnd, &rc);
            /* Subtle horizontal divider lines between sections */
            ant_gfx_draw_line(hdc, 20.0f, 162.0f, (float)(rc.right - 20), 162.0f, c->border, 1.0f);
            ant_gfx_draw_line(hdc, 20.0f, 263.0f, (float)(rc.right - 20), 263.0f, c->border, 1.0f);
            EndPaint(hwnd, &ps);
            return 0;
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
            if (st && (dis->CtlID == IDC_SET_CLIP_ENABLE || dis->CtlID == IDC_SET_SHOW_SPLASH ||
                       dis->CtlID == IDC_SET_BASKET_SHOW || dis->CtlID == IDC_SET_BASKET_TOP ||
                       dis->CtlID == IDC_SET_AUTO_UPDATE)) {
                bool checked = false;
                if (dis->CtlID == IDC_SET_CLIP_ENABLE) checked = st->clip_enable;
                else if (dis->CtlID == IDC_SET_SHOW_SPLASH) checked = st->show_splash;
                else if (dis->CtlID == IDC_SET_BASKET_SHOW) checked = st->basket_show;
                else if (dis->CtlID == IDC_SET_BASKET_TOP) checked = st->basket_top;
                else if (dis->CtlID == IDC_SET_AUTO_UPDATE) checked = st->auto_update;

                wchar_t txt[128] = {0};
                GetWindowTextW(dis->hwndItem, txt, 128);
                ant_gfx_draw_checkbox(dis->hDC, dis->rcItem, txt, checked, false, g_app.hFontUI);
                return TRUE;
            }
            const AntThemeColors *c = ant_theme_colors();
            bool dark = ant_theme_is_dark();
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool primary = (dis->CtlID == IDOK);

            COLORREF bg = primary ? (pressed ? c->accent_hover : c->accent)
                                  : (pressed ? c->btn_pressed : c->btn_bg);
            COLORREF bd = primary ? bg : c->btn_border;
            COLORREF fg = primary ? c->accent_text : (disabled ? c->text_muted : c->text_primary);

            ant_draw_round_rect(dis->hDC, dis->rcItem, dark ? 5 : 3, bg, bd, 1);
            wchar_t txt[64] = {0};
            GetWindowTextW(dis->hwndItem, txt, 64);
            SetBkMode(dis->hDC, TRANSPARENT);
            HFONT useFont = primary ? g_app.hFontBold
                                    : (dis->CtlID == IDC_SET_CLIP_RESET ? g_app.hFontSmall : g_app.hFontUI);
            HGDIOBJ of = SelectObject(dis->hDC, useFont);
            SetTextColor(dis->hDC, fg);
            DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, of);
            return TRUE;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            if (id == IDC_SET_CLIP_ENABLE) {
                st->clip_enable = !st->clip_enable;
                InvalidateRect(st->hwndClipEnable, NULL, FALSE);
                sync_clip_controls_enabled(st);
            } else if (id == IDC_SET_SHOW_SPLASH) {
                st->show_splash = !st->show_splash;
                InvalidateRect(st->hwndShowSplash, NULL, FALSE);
            } else if (id == IDC_SET_BASKET_SHOW) {
                st->basket_show = !st->basket_show;
                InvalidateRect(st->hwndBasketShow, NULL, FALSE);
            } else if (id == IDC_SET_BASKET_TOP) {
                st->basket_top = !st->basket_top;
                InvalidateRect(st->hwndBasketTop, NULL, FALSE);
            } else if (id == IDC_SET_AUTO_UPDATE) {
                st->auto_update = !st->auto_update;
                InvalidateRect(st->hwndAutoUpdate, NULL, FALSE);
            } else if (id == IDC_SET_CLIP_RESET) {
                SetWindowTextW(st->hwndClipExts, ANT_DEFAULT_MONITOR_EXTS);
            } else if (id == IDC_SET_BROWSE_DIR) {
                wchar_t dir[MAX_PATH] = {0};
                GetWindowTextW(st->hwndSaveDir, dir, MAX_PATH);
                if (browse_settings_folder(hwnd, dir, MAX_PATH)) {
                    SetWindowTextW(st->hwndSaveDir, dir);
                }
            } else if (id == IDOK) {
                wchar_t dir[MAX_PATH] = {0};
                GetWindowTextW(st->hwndSaveDir, dir, MAX_PATH);
                if (dir[0] == L'\0') {
                    MessageBoxW(hwnd, ant_tr(STR_SET_ERR_INVALID_DIR), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
                    SetFocus(st->hwndSaveDir);
                    return 0;
                }

                g_app.clipboard_monitor = st->clip_enable;
                GetWindowTextW(st->hwndClipExts, g_app.clipboard_exts, 512);
                /* Normalize any embedded CR/LF in extension list into commas */
                for (wchar_t *p = g_app.clipboard_exts; *p; p++) {
                    if (*p == L'\r' || *p == L'\n') *p = L',';
                }

                ant_wstrcpy(g_app.last_save_dir, MAX_PATH, dir);
                int sel = (int)SendMessageW(st->hwndThreads, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < ANT_MAX_THREADS) {
                    g_app.last_thread_count = sel + 1;
                }
                int lang_sel = (int)SendMessageW(st->hwndLanguage, CB_GETCURSEL, 0, 0);
                ant_i18n_set_lang(lang_sel == 1 ? ANT_LANG_EN_US : ANT_LANG_ZH_CN);

                g_app.show_splash = st->show_splash;
                g_app.basket_visible = st->basket_show;
                g_app.basket_topmost = st->basket_top;
                g_app.auto_check_update = st->auto_update;

                ant_app_save_settings();
                st->saved = true;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (id == IDCANCEL) {
                st->saved = false;
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                st->saved = false;
                st->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_show_settings_dialog(HWND hwndParent) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = settings_dlg_wndproc;
        wc.hInstance = g_app.hInstance;
        wc.hIcon = g_app.hIconBig;
        wc.hIconSm = g_app.hIconSmall;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_SETTINGS_DLG_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    SettingsDlgState st;
    memset(&st, 0, sizeof(st));

    int dlg_w = 560, dlg_h = 508;
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT;
    if (hwndParent && IsWindow(hwndParent) && IsWindowVisible(hwndParent)) {
        RECT pr;
        GetWindowRect(hwndParent, &pr);
        x = pr.left + ((pr.right - pr.left) - dlg_w) / 2;
        y = pr.top  + ((pr.bottom - pr.top) - dlg_h) / 2;
    } else {
        x = (GetSystemMetrics(SM_CXSCREEN) - dlg_w) / 2;
        y = (GetSystemMetrics(SM_CYSCREEN) - dlg_h) / 2;
    }

    if (hwndParent) EnableWindow(hwndParent, FALSE);
    HWND hwndDlg = CreateWindowExW(WS_EX_DLGMODALFRAME, ANT_SETTINGS_DLG_CLASS, ant_tr(STR_SET_TITLE),
                                   WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                   x, y, dlg_w, dlg_h, hwndParent, NULL, g_app.hInstance, &st);

    MSG msg;
    while (!st.done && IsWindow(hwndDlg) && GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(hwndDlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(hwndDlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (hwndParent) {
        EnableWindow(hwndParent, TRUE);
        if (IsWindowVisible(hwndParent) && !IsIconic(hwndParent)) {
            SetForegroundWindow(hwndParent);
        }
    }
    return st.saved;
}
