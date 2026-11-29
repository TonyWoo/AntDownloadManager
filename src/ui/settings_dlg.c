#include "ui/settings_dlg.h"
#include "ui/cookie_guide_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "core/sidecar.h"
#include "util/cookie_util.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_SETTINGS_DLG_CLASS L"AntSettingsDialogClass"
#define WM_APP_TOOL_PROGRESS   (WM_APP + 50)
#define WM_APP_TOOL_DONE       (WM_APP + 51)

typedef struct {
    int  active_tab;
    HWND hwndTabGen;
    HWND hwndTabMedia;

    /* Tab 0: General & Clipboard */
    HWND gen_ctrls[32];
    int  gen_count;
    HWND hwndClipEnable;
    HWND hwndClipMedia;
    HWND hwndClipExts;
    HWND hwndClipReset;
    HWND hwndSaveDir;
    HWND hwndThreads;
    HWND hwndLanguage;
    HWND hwndBasketShow;
    HWND hwndBasketTop;
    HWND hwndShowSplash;
    HWND hwndAutoUpdate;

    /* Tab 1: Media Tools & Proxy */
    HWND media_ctrls[48];
    int  media_count;
    HWND hwndToolEdit[ANT_TOOL_COUNT];
    HWND hwndToolBrowse[ANT_TOOL_COUNT];
    HWND hwndToolDl[ANT_TOOL_COUNT];
    HWND hwndToolSt[ANT_TOOL_COUNT];
    HWND hwndToolDlAll;
    HWND hwndToolOpenDir;
    HWND hwndToolProgress;
    HWND hwndProxyMode;
    HWND hwndProxyUrl;
    HWND hwndCookieMode;
    HWND hwndCookieFile;
    HWND hwndCookieBrowse;
    HWND hwndCookieGuide;
    HWND hwndCookieHint;
    int  cookie_hint_tone; /* 0=muted, 1=ok, 2=warn, 3=err */

    bool clip_enable;
    bool clip_media;
    bool show_splash;
    bool basket_show;
    bool basket_top;
    bool auto_update;

    /* Background tool installer state */
    HANDLE        hDlThread;
    volatile LONG dl_cancel;
    bool          dl_busy;
    int           dl_target; /* 0..2 single tool, -1 = all missing */
    wchar_t       dl_status_text[256];
    CRITICAL_SECTION dl_lock;
    bool saved;
    bool done;
} SettingsDlgState;

static void reg_gen(SettingsDlgState *st, HWND h) {
    if (h && st->gen_count < (int)(sizeof(st->gen_ctrls) / sizeof(st->gen_ctrls[0]))) {
        st->gen_ctrls[st->gen_count++] = h;
    }
}

static void reg_media(SettingsDlgState *st, HWND h) {
    if (h && st->media_count < (int)(sizeof(st->media_ctrls) / sizeof(st->media_ctrls[0]))) {
        st->media_ctrls[st->media_count++] = h;
    }
}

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

static bool browse_open_file(HWND owner, const wchar_t *filter, wchar_t *path_io, size_t cap) {
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    wchar_t buf[MAX_PATH] = {0};
    if (path_io && path_io[0]) ant_wstrcpy(buf, MAX_PATH, path_io);
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) {
        ant_wstrcpy(path_io, cap, buf);
        return true;
    }
    return false;
}

static void sync_clip_controls_enabled(SettingsDlgState *st) {
    EnableWindow(st->hwndClipMedia, st->clip_enable ? TRUE : FALSE);
    EnableWindow(st->hwndClipExts, st->clip_enable ? TRUE : FALSE);
    EnableWindow(st->hwndClipReset, st->clip_enable ? TRUE : FALSE);
}

static void refresh_cookie_hint(SettingsDlgState *st) {
    if (!st || !st->hwndCookieHint) return;
    int cm = (int)SendMessageW(st->hwndCookieMode, CB_GETCURSEL, 0, 0);
    wchar_t msg[320] = {0};

    if (cm == ANT_COOKIE_EDGE || cm == ANT_COOKIE_CHROME) {
        st->cookie_hint_tone = 2;
        ant_wstrcpy(msg, 320, ant_tr(STR_SET_COOKIE_WARN_CHROMIUM));
    } else if (cm == ANT_COOKIE_FILE) {
        wchar_t path[MAX_PATH] = {0};
        GetWindowTextW(st->hwndCookieFile, path, MAX_PATH);
        AntCookieInspection info;
        if (path[0] && ant_cookie_inspect_file(path, &info) && info.valid && info.active_entries > 0) {
            st->cookie_hint_tone = 1;
            swprintf(msg, 320, ant_tr(STR_SET_COOKIE_HINT_FILE_OK),
                     info.active_entries,
                     info.domains_summary[0] ? info.domains_summary : L"cookies.txt");
        } else {
            st->cookie_hint_tone = 2;
            ant_wstrcpy(msg, 320, ant_tr(STR_SET_COOKIE_HINT_FILE_MISSING));
        }
    } else if (cm == ANT_COOKIE_FIREFOX) {
        bool ff = ant_cookie_detect_firefox_profile();
        st->cookie_hint_tone = ff ? 1 : 2;
        ant_wstrcpy(msg, 320, ant_tr(ff ? STR_SET_COOKIE_HINT_FF_OK : STR_SET_COOKIE_HINT_FF_MISSING));
    } else {
        st->cookie_hint_tone = 0;
        ant_wstrcpy(msg, 320, ant_tr(STR_SET_COOKIE_HINT_NONE));
    }

    SetWindowTextW(st->hwndCookieHint, msg);
    InvalidateRect(st->hwndCookieHint, NULL, TRUE);
}

static void sync_net_controls_enabled(SettingsDlgState *st) {
    int pm = (int)SendMessageW(st->hwndProxyMode, CB_GETCURSEL, 0, 0);
    EnableWindow(st->hwndProxyUrl, pm == ANT_PROXY_MANUAL ? TRUE : FALSE);
    int cm = (int)SendMessageW(st->hwndCookieMode, CB_GETCURSEL, 0, 0);
    EnableWindow(st->hwndCookieFile, cm == ANT_COOKIE_FILE ? TRUE : FALSE);
    EnableWindow(st->hwndCookieBrowse, cm == ANT_COOKIE_FILE ? TRUE : FALSE);
    refresh_cookie_hint(st);
}

static void refresh_tool_statuses(SettingsDlgState *st) {
    /* Temporarily configure sidecar with current edit paths to reflect live detection */
    AntSidecarConfig tmp = g_app.media_cfg;
    for (int i = 0; i < ANT_TOOL_COUNT; i++) {
        GetWindowTextW(st->hwndToolEdit[i], tmp.custom_paths[i], MAX_PATH);
    }
    ant_sidecar_configure(&tmp);

    for (int i = 0; i < ANT_TOOL_COUNT; i++) {
        wchar_t found[MAX_PATH] = {0};
        AntToolSource src = ANT_TOOL_SRC_MISSING;
        bool ok = ant_sidecar_find_tool((AntSidecarTool)i, found, MAX_PATH, &src);
        wchar_t txt[160];
        if (ok) {
            const wchar_t *badge = ant_tr(STR_SET_TOOL_READY_PATH);
            if (src == ANT_TOOL_SRC_CUSTOM) badge = ant_tr(STR_SET_TOOL_READY_CUSTOM);
            else if (src == ANT_TOOL_SRC_LOCAL || src == ANT_TOOL_SRC_BUNDLED) badge = ant_tr(STR_SET_TOOL_READY_LOCAL);
            swprintf(txt, 160, L"● %ls", badge);
        } else {
            swprintf(txt, 160, L"○ %ls", ant_tr(STR_SET_TOOL_MISSING));
        }
        SetWindowTextW(st->hwndToolSt[i], txt);
        InvalidateRect(st->hwndToolSt[i], NULL, TRUE);
    }
}

static void switch_settings_tab(HWND hwnd, SettingsDlgState *st, int tab) {
    st->active_tab = (tab == 1) ? 1 : 0;
    for (int i = 0; i < st->gen_count; i++) {
        ShowWindow(st->gen_ctrls[i], st->active_tab == 0 ? SW_SHOW : SW_HIDE);
    }
    for (int i = 0; i < st->media_count; i++) {
        ShowWindow(st->media_ctrls[i], st->active_tab == 1 ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(st->hwndTabGen, NULL, FALSE);
    InvalidateRect(st->hwndTabMedia, NULL, FALSE);
    InvalidateRect(hwnd, NULL, TRUE);
    if (st->active_tab == 1) {
        refresh_tool_statuses(st);
        sync_net_controls_enabled(st);
    }
}

static void set_dl_buttons_enabled(SettingsDlgState *st, bool enabled) {
    for (int i = 0; i < ANT_TOOL_COUNT; i++) {
        EnableWindow(st->hwndToolDl[i], enabled ? TRUE : FALSE);
    }
    EnableWindow(st->hwndToolDlAll, enabled ? TRUE : FALSE);
}

typedef struct {
    SettingsDlgState *st;
    HWND              hwnd;
    AntSidecarTool    cur_tool;
} ToolDlUiCtx;

static void on_tool_dl_progress(const wchar_t *stage, uint64_t done, uint64_t total, void *user) {
    ToolDlUiCtx *uc = (ToolDlUiCtx *)user;
    if (!uc || !uc->st) return;
    wchar_t msg[256];
    if (total > 0) {
        wchar_t s1[32], s2[32];
        ant_format_bytes(done, s1, 32);
        ant_format_bytes(total, s2, 32);
        double pct = (double)done * 100.0 / (double)total;
        swprintf(msg, 256, L"%ls: %ls %ls / %ls (%.0f%%)",
                 ant_sidecar_tool_name(uc->cur_tool), stage, s1, s2, pct);
    } else if (done > 0) {
        wchar_t s1[32];
        ant_format_bytes(done, s1, 32);
        swprintf(msg, 256, L"%ls: %ls %ls...", ant_sidecar_tool_name(uc->cur_tool), stage, s1);
    } else {
        swprintf(msg, 256, L"%ls: %ls...", ant_sidecar_tool_name(uc->cur_tool), stage);
    }
    EnterCriticalSection(&uc->st->dl_lock);
    ant_wstrcpy(uc->st->dl_status_text, 256, msg);
    LeaveCriticalSection(&uc->st->dl_lock);
    PostMessageW(uc->hwnd, WM_APP_TOOL_PROGRESS, 0, 0);
}

typedef struct {
    SettingsDlgState *st;
    HWND              hwnd;
    int               target; /* 0..2 or -1 */
} ToolDlThreadArgs;

static unsigned __stdcall tool_dl_thread_proc(void *param) {
    ToolDlThreadArgs *a = (ToolDlThreadArgs *)param;
    SettingsDlgState *st = a->st;
    HWND hwnd = a->hwnd;
    int target = a->target;
    free(a);

    /* Apply proxy from UI before downloading */
    AntSidecarConfig cfg = g_app.media_cfg;
    int pm = (int)SendMessageW(st->hwndProxyMode, CB_GETCURSEL, 0, 0);
    if (pm >= 0 && pm <= 2) cfg.proxy_mode = (AntProxyMode)pm;
    GetWindowTextW(st->hwndProxyUrl, cfg.proxy_url, 256);
    ant_sidecar_configure(&cfg);

    bool all_ok = true;
    wchar_t last_msg[256] = {0};

    int start_i = (target >= 0 && target < ANT_TOOL_COUNT) ? target : 0;
    int end_i = (target >= 0 && target < ANT_TOOL_COUNT) ? (target + 1) : ANT_TOOL_COUNT;

    for (int i = start_i; i < end_i; i++) {
        if (InterlockedCompareExchange(&st->dl_cancel, 0, 0) != 0) break;
        if (target < 0 && ant_sidecar_find_tool((AntSidecarTool)i, NULL, 0, NULL)) {
            continue;
        }
        ToolDlUiCtx uc = { .st = st, .hwnd = hwnd, .cur_tool = (AntSidecarTool)i };
        wchar_t err[256] = {0};
        on_tool_dl_progress(L"Connecting", 0, 0, &uc);
        if (ant_sidecar_download_tool((AntSidecarTool)i, &st->dl_cancel, on_tool_dl_progress, &uc, err, 256)) {
            swprintf(last_msg, 256, ant_tr(STR_SET_TOOL_DL_DONE), ant_sidecar_tool_exe((AntSidecarTool)i));
        } else {
            all_ok = false;
            swprintf(last_msg, 256, ant_tr(STR_SET_TOOL_DL_FAIL),
                     ant_sidecar_tool_exe((AntSidecarTool)i), err[0] ? err : L"error");
            break;
        }
    }

    if (!last_msg[0]) {
        ant_wstrcpy(last_msg, 256, (ant_i18n_get_lang() == ANT_LANG_EN_US)
                                       ? L"All tools are already installed."
                                       : L"所有工具均已安装就绪。");
    }

    EnterCriticalSection(&st->dl_lock);
    ant_wstrcpy(st->dl_status_text, 256, last_msg);
    LeaveCriticalSection(&st->dl_lock);
    PostMessageW(hwnd, WM_APP_TOOL_DONE, all_ok ? 1 : 0, 0);
    return 0;
}

static void start_tool_download(HWND hwnd, SettingsDlgState *st, int target) {
    if (st->dl_busy) return;
    st->dl_busy = true;
    st->dl_target = target;
    InterlockedExchange(&st->dl_cancel, 0);
    set_dl_buttons_enabled(st, false);

    ToolDlThreadArgs *args = (ToolDlThreadArgs *)malloc(sizeof(ToolDlThreadArgs));
    if (!args) {
        st->dl_busy = false;
        set_dl_buttons_enabled(st, true);
        return;
    }
    args->st = st;
    args->hwnd = hwnd;
    args->target = target;
    uintptr_t h = _beginthreadex(NULL, 0, tool_dl_thread_proc, args, 0, NULL);
    if (h) {
        st->hDlThread = (HANDLE)h;
    } else {
        free(args);
        st->dl_busy = false;
        set_dl_buttons_enabled(st, true);
    }
}

static void stop_tool_download_wait(SettingsDlgState *st) {
    if (st->hDlThread) {
        InterlockedExchange(&st->dl_cancel, 1);
        WaitForSingleObject(st->hDlThread, 5000);
        CloseHandle(st->hDlThread);
        st->hDlThread = NULL;
    }
    st->dl_busy = false;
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
            int content_w = 540;

            /* Top Tab Switcher */
            st->hwndTabGen = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_TAB_GENERAL),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             pad_x, 12, 160, 28, hwnd, (HMENU)IDC_SET_TAB_GENERAL, hi, NULL);
            st->hwndTabMedia = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_TAB_MEDIA),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                               pad_x + 168, 12, 176, 28, hwnd, (HMENU)IDC_SET_TAB_MEDIA, hi, NULL);
            SendMessageW(st->hwndTabGen, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(st->hwndTabMedia, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);

            /* ================= TAB 0: General & Clipboard ================= */
            int y = 58;
            HWND hSec1 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_CLIPBOARD),
                                         WS_CHILD | WS_VISIBLE, pad_x, y, 320, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec1, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_gen(st, hSec1);
            y += 24;

            st->clip_enable = g_app.clipboard_monitor;
            st->clip_media  = g_app.clipboard_monitor_media;
            st->show_splash = g_app.show_splash;
            st->basket_show = g_app.basket_visible;
            st->basket_top  = g_app.basket_topmost;
            st->auto_update = g_app.auto_check_update;

            st->hwndClipEnable = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_CLIP_ENABLE),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, content_w - 8, 22,
                                                 hwnd, (HMENU)IDC_SET_CLIP_ENABLE, hi, NULL);
            SendMessageW(st->hwndClipEnable, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndClipEnable);
            y += 26;

            st->hwndClipMedia = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_CLIP_MEDIA),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + 20, y, content_w - 24, 22,
                                                hwnd, (HMENU)IDC_SET_CLIP_MEDIA, hi, NULL);
            SendMessageW(st->hwndClipMedia, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndClipMedia);
            y += 28;

            HWND hExtLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_CLIP_EXTS),
                                           WS_CHILD | WS_VISIBLE,
                                           pad_x + 4, y, content_w - 104, 18, hwnd, NULL, hi, NULL);
            SendMessageW(hExtLbl, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            reg_gen(st, hExtLbl);

            st->hwndClipReset = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_BTN_CLIP_RESET),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + content_w - 94, y - 3, 94, 22,
                                                hwnd, (HMENU)IDC_SET_CLIP_RESET, hi, NULL);
            SendMessageW(st->hwndClipReset, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            reg_gen(st, st->hwndClipReset);
            y += 22;

            st->hwndClipExts = CreateWindowExW(edit_ex, L"EDIT", g_app.clipboard_exts, multi_st,
                                               pad_x + 4, y, content_w - 4, 52,
                                               hwnd, (HMENU)IDC_SET_CLIP_EXTS, hi, NULL);
            SendMessageW(st->hwndClipExts, WM_SETFONT, (WPARAM)g_app.hFontMono, TRUE);
            reg_gen(st, st->hwndClipExts);
            y += 68;

            /* Section 2: General Download Settings */
            HWND hSec2 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_GENERAL),
                                         WS_CHILD | WS_VISIBLE, pad_x, y, 280, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec2, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_gen(st, hSec2);
            y += 24;

            HWND hDirLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_SAVE_DIR),
                                           WS_CHILD | WS_VISIBLE | SS_LEFT,
                                           pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hDirLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, hDirLbl);

            st->hwndSaveDir = CreateWindowExW(edit_ex, L"EDIT", g_app.last_save_dir, edit_st,
                                              pad_x + 114, y, content_w - 198, 24,
                                              hwnd, (HMENU)IDC_SET_SAVE_DIR, hi, NULL);
            SendMessageW(st->hwndSaveDir, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndSaveDir);

            HWND hBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           pad_x + content_w - 76, y, 76, 24,
                                           hwnd, (HMENU)IDC_SET_BROWSE_DIR, hi, NULL);
            SendMessageW(hBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, hBrowse);
            y += 32;

            HWND hThrLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_THREADS),
                                           WS_CHILD | WS_VISIBLE | SS_LEFT,
                                           pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hThrLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, hThrLbl);

            st->hwndThreads = CreateWindowExW(0, L"COMBOBOX", NULL,
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                              pad_x + 114, y, 128, 260,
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
            reg_gen(st, st->hwndThreads);
            y += 38;

            /* Section 3: Interface & Startup */
            HWND hSec3 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_UI),
                                         WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                         pad_x, y, 280, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hSec3, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_gen(st, hSec3);
            y += 24;

            HWND hLangLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_LANGUAGE),
                                            WS_CHILD | WS_VISIBLE | SS_LEFT,
                                            pad_x + 4, y + 3, 108, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hLangLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, hLangLbl);

            st->hwndLanguage = CreateWindowExW(0, L"COMBOBOX", NULL,
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                               pad_x + 114, y, 160, 120,
                                               hwnd, (HMENU)IDC_SET_LANGUAGE, hi, NULL);
            SendMessageW(st->hwndLanguage, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndLanguage, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_MENU_LANG_ZH));
            SendMessageW(st->hwndLanguage, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_MENU_LANG_EN));
            SendMessageW(st->hwndLanguage, CB_SETCURSEL,
                         (WPARAM)(ant_i18n_get_lang() == ANT_LANG_EN_US ? 1 : 0), 0);
            reg_gen(st, st->hwndLanguage);
            y += 30;

            st->hwndShowSplash = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_SPLASH),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 420, 22,
                                                 hwnd, (HMENU)IDC_SET_SHOW_SPLASH, hi, NULL);
            SendMessageW(st->hwndShowSplash, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndShowSplash);
            y += 25;

            st->hwndBasketShow = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_BASKET_SHOW),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 224, 22,
                                                 hwnd, (HMENU)IDC_SET_BASKET_SHOW, hi, NULL);
            SendMessageW(st->hwndBasketShow, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndBasketShow);

            st->hwndBasketTop = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_BASKET_TOP),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + 236, y, 260, 22,
                                                hwnd, (HMENU)IDC_SET_BASKET_TOP, hi, NULL);
            SendMessageW(st->hwndBasketTop, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndBasketTop);
            y += 26;

            st->hwndAutoUpdate = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_CHK_AUTO_UPDATE),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 pad_x + 4, y, 460, 22,
                                                 hwnd, (HMENU)IDC_SET_AUTO_UPDATE, hi, NULL);
            SendMessageW(st->hwndAutoUpdate, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_gen(st, st->hwndAutoUpdate);

            /* ================= TAB 1: Media Tools & Proxy ================= */
            int my = 58;
            HWND hMSec1 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_TOOLS),
                                          WS_CHILD | WS_VISIBLE, pad_x, my, content_w, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hMSec1, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_media(st, hMSec1);
            my += 21;

            HWND hMHint = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_TOOLS_HINT),
                                          WS_CHILD | WS_VISIBLE, pad_x + 2, my, content_w, 18, hwnd, NULL, hi, NULL);
            SendMessageW(hMHint, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            reg_media(st, hMHint);
            my += 24;

            static const int edit_ids[ANT_TOOL_COUNT]   = { IDC_SET_TOOL_YTDLP_EDIT, IDC_SET_TOOL_FFMPEG_EDIT, IDC_SET_TOOL_DENO_EDIT };
            static const int browse_ids[ANT_TOOL_COUNT] = { IDC_SET_TOOL_YTDLP_BROWSE, IDC_SET_TOOL_FFMPEG_BROWSE, IDC_SET_TOOL_DENO_BROWSE };
            static const int dl_ids[ANT_TOOL_COUNT]     = { IDC_SET_TOOL_YTDLP_DL, IDC_SET_TOOL_FFMPEG_DL, IDC_SET_TOOL_DENO_DL };
            static const int st_ids[ANT_TOOL_COUNT]     = { IDC_SET_TOOL_YTDLP_ST, IDC_SET_TOOL_FFMPEG_ST, IDC_SET_TOOL_DENO_ST };

            for (int i = 0; i < ANT_TOOL_COUNT; i++) {
                HWND hName = CreateWindowExW(0, L"STATIC", ant_sidecar_tool_exe((AntSidecarTool)i),
                                             WS_CHILD | WS_VISIBLE, pad_x + 4, my, 120, 18, hwnd, NULL, hi, NULL);
                SendMessageW(hName, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
                reg_media(st, hName);

                st->hwndToolSt[i] = CreateWindowExW(0, L"STATIC", L"",
                                                    WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                                    pad_x + 130, my, content_w - 134, 18,
                                                    hwnd, (HMENU)(INT_PTR)st_ids[i], hi, NULL);
                SendMessageW(st->hwndToolSt[i], WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
                reg_media(st, st->hwndToolSt[i]);

                my += 20;
                st->hwndToolEdit[i] = CreateWindowExW(edit_ex, L"EDIT", g_app.media_cfg.custom_paths[i], edit_st,
                                                      pad_x + 4, my, content_w - 180, 24,
                                                      hwnd, (HMENU)(INT_PTR)edit_ids[i], hi, NULL);
                SendMessageW(st->hwndToolEdit[i], WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
                reg_media(st, st->hwndToolEdit[i]);

                st->hwndToolBrowse[i] = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                        pad_x + content_w - 170, my, 76, 24,
                                                        hwnd, (HMENU)(INT_PTR)browse_ids[i], hi, NULL);
                SendMessageW(st->hwndToolBrowse[i], WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
                reg_media(st, st->hwndToolBrowse[i]);

                st->hwndToolDl[i] = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_TOOL_BTN_DL),
                                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                    pad_x + content_w - 88, my, 88, 24,
                                                    hwnd, (HMENU)(INT_PTR)dl_ids[i], hi, NULL);
                SendMessageW(st->hwndToolDl[i], WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
                reg_media(st, st->hwndToolDl[i]);

                my += 32;
            }

            st->hwndToolDlAll = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_TOOL_BTN_DL_ALL),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                pad_x + 4, my + 2, 168, 26,
                                                hwnd, (HMENU)IDC_SET_TOOL_DL_ALL, hi, NULL);
            SendMessageW(st->hwndToolDlAll, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_media(st, st->hwndToolDlAll);

            st->hwndToolOpenDir = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_TOOL_BTN_OPEN_DIR),
                                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                  pad_x + 180, my + 2, 126, 26,
                                                  hwnd, (HMENU)IDC_SET_TOOL_OPEN_DIR, hi, NULL);
            SendMessageW(st->hwndToolOpenDir, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, st->hwndToolOpenDir);

            my += 34;
            st->hwndToolProgress = CreateWindowExW(0, L"STATIC", L"",
                                                   WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                                                   pad_x + 4, my, content_w - 8, 18,
                                                   hwnd, (HMENU)IDC_SET_TOOL_PROGRESS, hi, NULL);
            SendMessageW(st->hwndToolProgress, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            reg_media(st, st->hwndToolProgress);

            my += 30;
            HWND hMSec2 = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_SEC_NET_COOKIES),
                                          WS_CHILD | WS_VISIBLE, pad_x, my, content_w, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hMSec2, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            reg_media(st, hMSec2);
            my += 26;

            HWND hProxyLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_PROXY),
                                             WS_CHILD | WS_VISIBLE, pad_x + 4, my + 3, 74, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hProxyLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, hProxyLbl);

            st->hwndProxyMode = CreateWindowExW(0, L"COMBOBOX", NULL,
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                                pad_x + 82, my, 176, 140,
                                                hwnd, (HMENU)IDC_SET_PROXY_MODE, hi, NULL);
            SendMessageW(st->hwndProxyMode, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndProxyMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_PROXY_SYSTEM));
            SendMessageW(st->hwndProxyMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_PROXY_DIRECT));
            SendMessageW(st->hwndProxyMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_PROXY_MANUAL));
            SendMessageW(st->hwndProxyMode, CB_SETCURSEL, (WPARAM)g_app.media_cfg.proxy_mode, 0);
            reg_media(st, st->hwndProxyMode);

            st->hwndProxyUrl = CreateWindowExW(edit_ex, L"EDIT", g_app.media_cfg.proxy_url, edit_st,
                                               pad_x + 266, my, content_w - 266, 24,
                                               hwnd, (HMENU)IDC_SET_PROXY_URL, hi, NULL);
            SendMessageW(st->hwndProxyUrl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, st->hwndProxyUrl);
            my += 34;

            HWND hCookieLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_SET_LBL_COOKIES),
                                              WS_CHILD | WS_VISIBLE, pad_x + 4, my + 3, 74, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hCookieLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, hCookieLbl);

            st->hwndCookieMode = CreateWindowExW(0, L"COMBOBOX", NULL,
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                                 pad_x + 82, my, 176, 180,
                                                 hwnd, (HMENU)IDC_SET_COOKIE_MODE, hi, NULL);
            SendMessageW(st->hwndCookieMode, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndCookieMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_COOKIE_NONE));
            SendMessageW(st->hwndCookieMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_COOKIE_FILE));
            SendMessageW(st->hwndCookieMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_COOKIE_FIREFOX));
            SendMessageW(st->hwndCookieMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_COOKIE_EDGE));
            SendMessageW(st->hwndCookieMode, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_SET_COOKIE_CHROME));
            SendMessageW(st->hwndCookieMode, CB_SETCURSEL, (WPARAM)g_app.media_cfg.cookie_mode, 0);
            reg_media(st, st->hwndCookieMode);

            st->hwndCookieFile = CreateWindowExW(edit_ex, L"EDIT", g_app.media_cfg.cookie_file, edit_st,
                                                 pad_x + 266, my, content_w - 348, 24,
                                                 hwnd, (HMENU)IDC_SET_COOKIE_FILE, hi, NULL);
            SendMessageW(st->hwndCookieFile, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, st->hwndCookieFile);

            st->hwndCookieBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                   pad_x + content_w - 76, my, 76, 24,
                                                   hwnd, (HMENU)IDC_SET_COOKIE_BROWSE, hi, NULL);
            SendMessageW(st->hwndCookieBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, st->hwndCookieBrowse);
            my += 30;

            st->hwndCookieGuide = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_BTN_COOKIE_GUIDE),
                                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                  pad_x + 82, my, 188, 24,
                                                  hwnd, (HMENU)IDC_SET_COOKIE_GUIDE, hi, NULL);
            SendMessageW(st->hwndCookieGuide, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            reg_media(st, st->hwndCookieGuide);
            my += 28;

            st->hwndCookieHint = CreateWindowExW(0, L"STATIC", L"",
                                                 WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                                                 pad_x + 82, my, content_w - 82, 34,
                                                 hwnd, (HMENU)IDC_SET_COOKIE_HINT, hi, NULL);
            SendMessageW(st->hwndCookieHint, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            reg_media(st, st->hwndCookieHint);

            /* Bottom OK / Cancel buttons */
            int by = 500;
            HWND hOk = CreateWindowExW(0, L"BUTTON", ant_tr(STR_SET_BTN_SAVE),
                                       WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                       pad_x + content_w - 190, by, 96, 30,
                                       hwnd, (HMENU)IDOK, hi, NULL);
            HWND hCancel = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_CANCEL),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           pad_x + content_w - 86, by, 86, 30,
                                           hwnd, (HMENU)IDCANCEL, hi, NULL);
            SendMessageW(hOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(hCancel, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            sync_clip_controls_enabled(st);
            sync_net_controls_enabled(st);
            switch_settings_tab(hwnd, st, st->active_tab);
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
            ant_gfx_draw_line(hdc, 20.0f, 44.0f, (float)(rc.right - 20), 44.0f, c->border, 1.0f);
            if (st && st->active_tab == 0) {
                ant_gfx_draw_line(hdc, 20.0f, 218.0f, (float)(rc.right - 20), 218.0f, c->border, 1.0f);
                ant_gfx_draw_line(hdc, 20.0f, 313.0f, (float)(rc.right - 20), 313.0f, c->border, 1.0f);
            } else if (st && st->active_tab == 1) {
                ant_gfx_draw_line(hdc, 20.0f, 314.0f, (float)(rc.right - 20), 314.0f, c->border, 1.0f);
            }
            ant_gfx_draw_line(hdc, 20.0f, 488.0f, (float)(rc.right - 20), 488.0f, c->border, 1.0f);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            HWND hCtl = (HWND)lParam;
            COLORREF fg = c->text_primary;
            if (st) {
                for (int i = 0; i < ANT_TOOL_COUNT; i++) {
                    if (hCtl == st->hwndToolSt[i]) {
                        wchar_t t[32] = {0};
                        GetWindowTextW(hCtl, t, 32);
                        fg = (t[0] == L'●') ? c->status_ok : c->text_muted;
                        break;
                    }
                }
                if (hCtl == st->hwndToolProgress) fg = c->accent;
                if (hCtl == st->hwndCookieHint) {
                    if (st->cookie_hint_tone == 1) fg = c->status_ok;
                    else if (st->cookie_hint_tone == 2) fg = c->status_warn;
                    else if (st->cookie_hint_tone == 3) fg = c->status_error;
                    else fg = c->text_muted;
                }
            }
            SetTextColor(hdc, fg);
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
            const AntThemeColors *c = ant_theme_colors();
            bool dark = ant_theme_is_dark();

            if (st && (dis->CtlID == IDC_SET_TAB_GENERAL || dis->CtlID == IDC_SET_TAB_MEDIA)) {
                bool active = (dis->CtlID == IDC_SET_TAB_GENERAL && st->active_tab == 0) ||
                              (dis->CtlID == IDC_SET_TAB_MEDIA && st->active_tab == 1);
                COLORREF bg = active ? c->bg_surface : c->bg_window;
                COLORREF bd = active ? c->accent : c->border;
                ant_draw_round_rect(dis->hDC, dis->rcItem, dark ? 5 : 3, bg, bd, active ? 1 : 1);
                wchar_t txt[64] = {0};
                GetWindowTextW(dis->hwndItem, txt, 64);
                SetBkMode(dis->hDC, TRANSPARENT);
                HGDIOBJ of = SelectObject(dis->hDC, active ? g_app.hFontBold : g_app.hFontUI);
                SetTextColor(dis->hDC, active ? c->accent : c->text_secondary);
                DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, of);
                return TRUE;
            }

            if (st && (dis->CtlID == IDC_SET_CLIP_ENABLE || dis->CtlID == IDC_SET_CLIP_MEDIA ||
                       dis->CtlID == IDC_SET_SHOW_SPLASH || dis->CtlID == IDC_SET_BASKET_SHOW ||
                       dis->CtlID == IDC_SET_BASKET_TOP || dis->CtlID == IDC_SET_AUTO_UPDATE)) {
                bool checked = false;
                if (dis->CtlID == IDC_SET_CLIP_ENABLE) checked = st->clip_enable;
                else if (dis->CtlID == IDC_SET_CLIP_MEDIA) checked = st->clip_media;
                else if (dis->CtlID == IDC_SET_SHOW_SPLASH) checked = st->show_splash;
                else if (dis->CtlID == IDC_SET_BASKET_SHOW) checked = st->basket_show;
                else if (dis->CtlID == IDC_SET_BASKET_TOP) checked = st->basket_top;
                else if (dis->CtlID == IDC_SET_AUTO_UPDATE) checked = st->auto_update;

                wchar_t txt[160] = {0};
                GetWindowTextW(dis->hwndItem, txt, 160);
                ant_gfx_draw_checkbox(dis->hDC, dis->rcItem, txt, checked, false, g_app.hFontUI);
                return TRUE;
            }

            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool primary = (dis->CtlID == IDOK || dis->CtlID == IDC_SET_TOOL_DL_ALL);

            COLORREF bg = primary ? (pressed ? c->accent_hover : c->accent)
                                  : (pressed ? c->btn_pressed : c->btn_bg);
            if (disabled && primary) bg = c->btn_bg;
            COLORREF bd = (primary && !disabled) ? bg : c->btn_border;
            COLORREF fg = (primary && !disabled) ? c->accent_text : (disabled ? c->text_muted : c->text_primary);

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
        case WM_APP_TOOL_PROGRESS: {
            if (!st) return 0;
            wchar_t msg_txt[256];
            EnterCriticalSection(&st->dl_lock);
            ant_wstrcpy(msg_txt, 256, st->dl_status_text);
            LeaveCriticalSection(&st->dl_lock);
            SetWindowTextW(st->hwndToolProgress, msg_txt);
            return 0;
        }
        case WM_APP_TOOL_DONE: {
            if (!st) return 0;
            if (st->hDlThread) {
                WaitForSingleObject(st->hDlThread, 2000);
                CloseHandle(st->hDlThread);
                st->hDlThread = NULL;
            }
            st->dl_busy = false;
            set_dl_buttons_enabled(st, true);
            wchar_t msg_txt[256];
            EnterCriticalSection(&st->dl_lock);
            ant_wstrcpy(msg_txt, 256, st->dl_status_text);
            LeaveCriticalSection(&st->dl_lock);
            SetWindowTextW(st->hwndToolProgress, msg_txt);
            refresh_tool_statuses(st);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_SET_TAB_GENERAL) {
                switch_settings_tab(hwnd, st, 0);
            } else if (id == IDC_SET_TAB_MEDIA) {
                switch_settings_tab(hwnd, st, 1);
            } else if (id == IDC_SET_CLIP_ENABLE) {
                st->clip_enable = !st->clip_enable;
                InvalidateRect(st->hwndClipEnable, NULL, FALSE);
                sync_clip_controls_enabled(st);
            } else if (id == IDC_SET_CLIP_MEDIA) {
                st->clip_media = !st->clip_media;
                InvalidateRect(st->hwndClipMedia, NULL, FALSE);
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
                if (browse_settings_folder(hwnd, dir, MAX_PATH)) SetWindowTextW(st->hwndSaveDir, dir);
            } else if (id == IDC_SET_PROXY_MODE && code == CBN_SELCHANGE) {
                sync_net_controls_enabled(st);
            } else if (id == IDC_SET_COOKIE_MODE && code == CBN_SELCHANGE) {
                sync_net_controls_enabled(st);
            } else if (id == IDC_SET_COOKIE_BROWSE) {
                wchar_t f[MAX_PATH] = {0};
                GetWindowTextW(st->hwndCookieFile, f, MAX_PATH);
                if (browse_open_file(hwnd, L"Cookies (*.txt)\0*.txt\0All Files\0*.*\0", f, MAX_PATH)) {
                    SetWindowTextW(st->hwndCookieFile, f);
                    refresh_cookie_hint(st);
                }
            } else if (id == IDC_SET_COOKIE_FILE && code == EN_CHANGE) {
                refresh_cookie_hint(st);
            } else if (id == IDC_SET_COOKIE_GUIDE) {
                if (ant_show_cookie_guide_dialog(hwnd, NULL)) {
                    SendMessageW(st->hwndCookieMode, CB_SETCURSEL, (WPARAM)g_app.media_cfg.cookie_mode, 0);
                    SetWindowTextW(st->hwndCookieFile, g_app.media_cfg.cookie_file);
                    sync_net_controls_enabled(st);
                }
            } else if (id == IDC_SET_TOOL_YTDLP_BROWSE || id == IDC_SET_TOOL_FFMPEG_BROWSE || id == IDC_SET_TOOL_DENO_BROWSE) {
                int idx = (id == IDC_SET_TOOL_YTDLP_BROWSE) ? 0 : (id == IDC_SET_TOOL_FFMPEG_BROWSE ? 1 : 2);
                wchar_t f[MAX_PATH] = {0};
                GetWindowTextW(st->hwndToolEdit[idx], f, MAX_PATH);
                if (browse_open_file(hwnd, L"Executable (*.exe)\0*.exe\0All Files\0*.*\0", f, MAX_PATH)) {
                    SetWindowTextW(st->hwndToolEdit[idx], f);
                    refresh_tool_statuses(st);
                }
            } else if (id == IDC_SET_TOOL_YTDLP_DL || id == IDC_SET_TOOL_FFMPEG_DL || id == IDC_SET_TOOL_DENO_DL) {
                int idx = (id == IDC_SET_TOOL_YTDLP_DL) ? 0 : (id == IDC_SET_TOOL_FFMPEG_DL ? 1 : 2);
                start_tool_download(hwnd, st, idx);
            } else if (id == IDC_SET_TOOL_DL_ALL) {
                start_tool_download(hwnd, st, -1);
            } else if (id == IDC_SET_TOOL_OPEN_DIR) {
                wchar_t tdir[MAX_PATH];
                ant_sidecar_get_tools_dir(tdir, MAX_PATH);
                ShellExecuteW(hwnd, L"open", tdir, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDOK) {
                wchar_t dir[MAX_PATH] = {0};
                GetWindowTextW(st->hwndSaveDir, dir, MAX_PATH);
                if (dir[0] == L'\0') {
                    switch_settings_tab(hwnd, st, 0);
                    MessageBoxW(hwnd, ant_tr(STR_SET_ERR_INVALID_DIR), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
                    SetFocus(st->hwndSaveDir);
                    return 0;
                }
                stop_tool_download_wait(st);

                g_app.clipboard_monitor = st->clip_enable;
                g_app.clipboard_monitor_media = st->clip_media;
                GetWindowTextW(st->hwndClipExts, g_app.clipboard_exts, 512);
                for (wchar_t *p = g_app.clipboard_exts; *p; p++) {
                    if (*p == L'\r' || *p == L'\n') *p = L',';
                }

                ant_wstrcpy(g_app.last_save_dir, MAX_PATH, dir);
                int sel = (int)SendMessageW(st->hwndThreads, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < ANT_MAX_THREADS) g_app.last_thread_count = sel + 1;
                int lang_sel = (int)SendMessageW(st->hwndLanguage, CB_GETCURSEL, 0, 0);
                ant_i18n_set_lang(lang_sel == 1 ? ANT_LANG_EN_US : ANT_LANG_ZH_CN);

                g_app.show_splash = st->show_splash;
                g_app.basket_visible = st->basket_show;
                g_app.basket_topmost = st->basket_top;
                g_app.auto_check_update = st->auto_update;

                for (int i = 0; i < ANT_TOOL_COUNT; i++) {
                    GetWindowTextW(st->hwndToolEdit[i], g_app.media_cfg.custom_paths[i], MAX_PATH);
                }
                int pm = (int)SendMessageW(st->hwndProxyMode, CB_GETCURSEL, 0, 0);
                if (pm >= 0 && pm <= 2) g_app.media_cfg.proxy_mode = (AntProxyMode)pm;
                GetWindowTextW(st->hwndProxyUrl, g_app.media_cfg.proxy_url, 256);
                int cm = (int)SendMessageW(st->hwndCookieMode, CB_GETCURSEL, 0, 0);
                if (cm >= 0 && cm <= 4) g_app.media_cfg.cookie_mode = (AntCookieMode)cm;
                GetWindowTextW(st->hwndCookieFile, g_app.media_cfg.cookie_file, MAX_PATH);

                ant_app_save_settings();
                st->saved = true;
                st->done = true;
                DestroyWindow(hwnd);
            } else if (id == IDCANCEL) {
                stop_tool_download_wait(st);
                ant_sidecar_configure(&g_app.media_cfg);
                st->saved = false;
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                stop_tool_download_wait(st);
                ant_sidecar_configure(&g_app.media_cfg);
                st->saved = false;
                st->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_show_settings_dialog_tab(HWND hwndParent, int initial_tab) {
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
    st.active_tab = (initial_tab == 1) ? 1 : 0;
    InitializeCriticalSection(&st.dl_lock);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, 580, 544 };
    AdjustWindowRectEx(&wr, style, FALSE, WS_EX_DLGMODALFRAME);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;

    RECT pr;
    if (hwndParent && IsWindow(hwndParent)) GetWindowRect(hwndParent, &pr);
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;

    if (hwndParent && IsWindow(hwndParent)) EnableWindow(hwndParent, FALSE);

    HWND hDlg = CreateWindowExW(WS_EX_DLGMODALFRAME, ANT_SETTINGS_DLG_CLASS,
                                ant_tr(STR_SET_TITLE),
                                style | WS_VISIBLE,
                                x, y, w, h, hwndParent, NULL, g_app.hInstance, &st);
    if (!hDlg) {
        DeleteCriticalSection(&st.dl_lock);
        if (hwndParent && IsWindow(hwndParent)) EnableWindow(hwndParent, TRUE);
        return false;
    }

    MSG msg;
    while (!st.done && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(hDlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(hDlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    stop_tool_download_wait(&st);
    DeleteCriticalSection(&st.dl_lock);

    if (hwndParent && IsWindow(hwndParent)) {
        EnableWindow(hwndParent, TRUE);
        SetForegroundWindow(hwndParent);
    }
    return st.saved;
}

bool ant_show_settings_dialog(HWND hwndParent) {
    return ant_show_settings_dialog_tab(hwndParent, 0);
}
