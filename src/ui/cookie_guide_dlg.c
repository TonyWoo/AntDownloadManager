#include "ui/cookie_guide_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "core/sidecar.h"
#include "util/cookie_util.h"
#include "util/media_detect.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_COOKIE_GUIDE_CLASS L"AntCookieGuideDialogClass"

#define URL_EDGE_COOKIE_EDITOR  L"https://microsoftedge.microsoft.com/addons/detail/cookie-editor/ajfboaconbpkglpfanbmlfgojgndmhmc"
#define URL_CHROME_GET_COOKIES  L"https://chromewebstore.google.com/detail/get-cookiestxt-locally/cclelndahbckbenkjhflpdbgdldlbecc"
#define URL_GITHUB_COOKIES      L"https://github.com/kairi003/Get-cookies.txt-LOCALLY"

typedef enum {
    ST_TONE_MUTED = 0,
    ST_TONE_OK    = 1,
    ST_TONE_WARN  = 2,
    ST_TONE_ERR   = 3
} StatusTone;

typedef struct {
    wchar_t context_url[ANT_MAX_URL];
    wchar_t site_name[64];
    bool    has_context_site;
    bool    context_site_covered;

    HWND hwndOpenSite;
    HWND hwndEdgeExt;
    HWND hwndChromeExt;
    HWND hwndGitHub;
    HWND hwndAutoFound;
    HWND hwndImportAuto;
    HWND hwndPaste;
    HWND hwndBrowse;
    HWND hwndRescan;
    HWND hwndMergeChk;
    HWND hwndFirefoxSt;
    HWND hwndFirefoxBtn;
    HWND hwndStatus;
    HWND hwndClear;
    HWND hwndOk;
    HWND hwndCancel;

    bool                merge_existing;
    bool                has_auto_file;
    wchar_t             auto_file_path[MAX_PATH];
    AntCookieInspection auto_info;
    uint64_t            auto_age_secs;
    bool                firefox_detected;
    bool                has_managed_file;
    StatusTone          status_tone;
    bool                changed;
    bool                done;
} CookieGuideState;

static COLORREF blend_color(COLORREF base, COLORREF tint, int alpha_255) {
    int inv = 255 - alpha_255;
    int r = (GetRValue(base) * inv + GetRValue(tint) * alpha_255) / 255;
    int g = (GetGValue(base) * inv + GetGValue(tint) * alpha_255) / 255;
    int b = (GetBValue(base) * inv + GetBValue(tint) * alpha_255) / 255;
    return RGB(r, g, b);
}

static bool inspection_covers_site(const AntCookieInspection *info, const AntMediaDetectInfo *di) {
    if (!info || !info->valid || !di || !di->site_name[0]) return false;
    if (di->is_youtube || _wcsicmp(di->site_name, L"YouTube") == 0) return info->has_youtube;
    if (di->is_bilibili || _wcsicmp(di->site_name, L"Bilibili") == 0) return info->has_bilibili;
    if (_wcsicmp(di->site_name, L"X") == 0) return info->has_x;
    if (_wcsicmp(di->site_name, L"Douyin") == 0) return info->has_douyin;
    if (_wcsicmp(di->site_name, L"TikTok") == 0) return info->has_tiktok;
    if (_wcsicmp(di->site_name, L"Instagram") == 0) return info->has_instagram;
    return false;
}

static void format_age_text(uint64_t age_secs, wchar_t *out, size_t cap) {
    if (age_secs < 60ULL) {
        ant_wstrcpy(out, cap, ant_tr(STR_CG_AGE_JUST_NOW));
    } else if (age_secs < 3600ULL) {
        swprintf(out, cap, ant_tr(STR_CG_AGE_MINS_FMT), (unsigned long long)(age_secs / 60ULL));
    } else if (age_secs < 86400ULL) {
        swprintf(out, cap, ant_tr(STR_CG_AGE_HOURS_FMT), (unsigned long long)(age_secs / 3600ULL));
    } else {
        swprintf(out, cap, ant_tr(STR_CG_AGE_DAYS_FMT), (unsigned long long)(age_secs / 86400ULL));
    }
}

static void refresh_current_status(HWND hwnd, CookieGuideState *st, const wchar_t *override_msg, StatusTone override_tone) {
    wchar_t managed[MAX_PATH];
    ant_sidecar_get_cookies_path(managed, MAX_PATH);
    DWORD attr = GetFileAttributesW(managed);
    st->has_managed_file = (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));

    bool active_file_ok = false;
    AntCookieInspection active_info;
    memset(&active_info, 0, sizeof(active_info));

    const wchar_t *inspect_path = NULL;
    if (g_app.media_cfg.cookie_mode == ANT_COOKIE_FILE && g_app.media_cfg.cookie_file[0]) {
        inspect_path = g_app.media_cfg.cookie_file;
    } else if (st->has_managed_file) {
        inspect_path = managed;
    }

    if (inspect_path && ant_cookie_inspect_file(inspect_path, &active_info) && active_info.valid) {
        active_file_ok = true;
    }

    if (st->has_context_site) {
        AntMediaDetectInfo di;
        ant_media_detect(st->context_url, &di);
        st->context_site_covered = (g_app.media_cfg.cookie_mode == ANT_COOKIE_FILE &&
                                    inspection_covers_site(&active_info, &di));
    }

    if (override_msg && override_msg[0]) {
        st->status_tone = override_tone;
        SetWindowTextW(st->hwndStatus, override_msg);
    } else if (g_app.media_cfg.cookie_mode == ANT_COOKIE_FILE && active_file_ok) {
        wchar_t msg[256];
        if (active_info.active_entries > 0) {
            swprintf(msg, 256, ant_tr(STR_CG_ST_CURRENT_OK),
                     active_info.active_entries,
                     active_info.domains_summary[0] ? active_info.domains_summary : L"cookies.txt");
            st->status_tone = ST_TONE_OK;
        } else {
            swprintf(msg, 256, ant_tr(STR_CG_ST_CURRENT_EXPIRED), active_info.total_entries);
            st->status_tone = ST_TONE_WARN;
        }
        SetWindowTextW(st->hwndStatus, msg);
    } else if (g_app.media_cfg.cookie_mode == ANT_COOKIE_FIREFOX) {
        st->status_tone = st->firefox_detected ? ST_TONE_OK : ST_TONE_WARN;
        SetWindowTextW(st->hwndStatus, ant_tr(STR_CG_ST_CURRENT_FF));
    } else {
        st->status_tone = ST_TONE_MUTED;
        SetWindowTextW(st->hwndStatus, ant_tr(STR_CG_ST_CURRENT_NONE));
    }

    EnableWindow(st->hwndClear, st->has_managed_file ? TRUE : FALSE);
    InvalidateRect(st->hwndStatus, NULL, TRUE);
    InvalidateRect(st->hwndClear, NULL, FALSE);
    InvalidateRect(st->hwndOk, NULL, FALSE);
    InvalidateRect(hwnd, NULL, FALSE);
}

static void refresh_auto_scan(CookieGuideState *st) {
    st->has_auto_file = ant_cookie_find_recent_export(st->auto_file_path, MAX_PATH,
                                                      &st->auto_info, &st->auto_age_secs);
    if (st->has_auto_file) {
        const wchar_t *fname = wcsrchr(st->auto_file_path, L'\\');
        fname = fname ? (fname + 1) : st->auto_file_path;
        wchar_t age_s[32];
        format_age_text(st->auto_age_secs, age_s, 32);
        wchar_t txt[280];
        swprintf(txt, 280, ant_tr(STR_CG_AUTO_FOUND_FMT),
                 fname, age_s, st->auto_info.total_entries,
                 st->auto_info.domains_summary[0] ? st->auto_info.domains_summary : L"-");
        SetWindowTextW(st->hwndAutoFound, txt);
        MoveWindow(st->hwndAutoFound, 30, 316, 408, 20, TRUE);
        MoveWindow(st->hwndImportAuto, 444, 312, 116, 26, TRUE);
        ShowWindow(st->hwndImportAuto, SW_SHOW);
    } else {
        SetWindowTextW(st->hwndAutoFound, ant_tr(STR_CG_AUTO_NONE));
        MoveWindow(st->hwndAutoFound, 30, 316, 530, 20, TRUE);
        ShowWindow(st->hwndImportAuto, SW_HIDE);
    }
    InvalidateRect(st->hwndAutoFound, NULL, TRUE);
}

static void do_import_text(HWND hwnd, CookieGuideState *st, const char *utf8, size_t len) {
    wchar_t managed[MAX_PATH];
    ant_sidecar_get_cookies_path(managed, MAX_PATH);
    AntCookieInspection after;
    wchar_t err[256] = {0};

    if (ant_cookie_import_text_to_file(utf8, len, managed, st->merge_existing, &after, err, 256)) {
        g_app.media_cfg.cookie_mode = ANT_COOKIE_FILE;
        ant_wstrcpy(g_app.media_cfg.cookie_file, MAX_PATH, managed);
        ant_app_save_settings();
        st->changed = true;

        wchar_t msg[256];
        swprintf(msg, 256, ant_tr(STR_CG_ST_IMPORT_OK),
                 after.active_entries > 0 ? after.active_entries : after.total_entries,
                 after.domains_summary[0] ? after.domains_summary : L"cookies.txt");
        refresh_current_status(hwnd, st, msg, after.active_entries > 0 ? ST_TONE_OK : ST_TONE_WARN);
    } else {
        wchar_t msg[300];
        swprintf(msg, 300, ant_tr(STR_CG_ST_IMPORT_ERR), err[0] ? err : L"Invalid format");
        refresh_current_status(hwnd, st, msg, ST_TONE_ERR);
    }
}

static void do_import_file(HWND hwnd, CookieGuideState *st, const wchar_t *src_path) {
    wchar_t managed[MAX_PATH];
    ant_sidecar_get_cookies_path(managed, MAX_PATH);
    AntCookieInspection after;
    wchar_t err[256] = {0};

    if (ant_cookie_import_file_to_file(src_path, managed, st->merge_existing, &after, err, 256)) {
        g_app.media_cfg.cookie_mode = ANT_COOKIE_FILE;
        ant_wstrcpy(g_app.media_cfg.cookie_file, MAX_PATH, managed);
        ant_app_save_settings();
        st->changed = true;

        wchar_t msg[256];
        swprintf(msg, 256, ant_tr(STR_CG_ST_IMPORT_OK),
                 after.active_entries > 0 ? after.active_entries : after.total_entries,
                 after.domains_summary[0] ? after.domains_summary : L"cookies.txt");
        refresh_current_status(hwnd, st, msg, after.active_entries > 0 ? ST_TONE_OK : ST_TONE_WARN);
    } else {
        wchar_t msg[300];
        swprintf(msg, 300, ant_tr(STR_CG_ST_IMPORT_ERR), err[0] ? err : L"Invalid file");
        refresh_current_status(hwnd, st, msg, ST_TONE_ERR);
    }
}

static void handle_paste_clipboard(HWND hwnd, CookieGuideState *st) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(hwnd)) {
        refresh_current_status(hwnd, st, ant_tr(STR_CG_ST_CLIP_EMPTY), ST_TONE_ERR);
        return;
    }

    char *u8 = NULL;
    int u8_len = 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t *wtxt = (const wchar_t *)GlobalLock(h);
        if (wtxt && wtxt[0]) {
            int need = WideCharToMultiByte(CP_UTF8, 0, wtxt, -1, NULL, 0, NULL, NULL);
            if (need > 1 && need < 4 * 1024 * 1024) {
                u8 = (char *)malloc((size_t)need);
                if (u8) {
                    int wrote = WideCharToMultiByte(CP_UTF8, 0, wtxt, -1, u8, need, NULL, NULL);
                    if (wrote > 1) u8_len = wrote - 1;
                }
            }
        }
        if (wtxt) GlobalUnlock(h);
    }
    CloseClipboard();

    if (!u8 || u8_len <= 0) {
        free(u8);
        refresh_current_status(hwnd, st, ant_tr(STR_CG_ST_CLIP_EMPTY), ST_TONE_ERR);
        return;
    }

    do_import_text(hwnd, st, u8, (size_t)u8_len);
    free(u8);
}

static bool browse_cookie_file(HWND owner, wchar_t *out_path, size_t cap) {
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    wchar_t buf[MAX_PATH] = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Cookies (*.txt;*.json)\0*.txt;*.json\0All Files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn)) {
        ant_wstrcpy(out_path, cap, buf);
        return true;
    }
    return false;
}

static void draw_step_badge(HDC hdc, int x, int y, const wchar_t *num_txt, COLORREF fill, COLORREF fg) {
    RECT rc = { x, y, x + 20, y + 20 };
    ant_gfx_round_rect(hdc, rc, 10.0f, fill, fill, 0.0f);
    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ of = SelectObject(hdc, g_app.hFontBold);
    SetTextColor(hdc, fg);
    DrawTextW(hdc, num_txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(hdc, of);
}

static LRESULT CALLBACK cookie_guide_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    CookieGuideState *st = (CookieGuideState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (CookieGuideState *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());
            DragAcceptFiles(hwnd, TRUE);

            HINSTANCE hi = g_app.hInstance;
            st->merge_existing = true;
            st->firefox_detected = ant_cookie_detect_firefox_profile();

            st->hwndOpenSite = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_OPEN_SITE),
                                               WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                               426, 18, 134, 22, hwnd, (HMENU)IDC_CG_BTN_OPEN_SITE, hi, NULL);
            SendMessageW(st->hwndOpenSite, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            ShowWindow(st->hwndOpenSite, st->has_context_site ? SW_SHOW : SW_HIDE);

            /* Step 1 buttons (y = 152) */
            st->hwndEdgeExt = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_EDGE_EXT),
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                              30, 152, 182, 28, hwnd, (HMENU)IDC_CG_BTN_EDGE_EXT, hi, NULL);
            st->hwndChromeExt = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_CHROME_EXT),
                                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                220, 152, 192, 28, hwnd, (HMENU)IDC_CG_BTN_CHROME_EXT, hi, NULL);
            st->hwndGitHub = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_GITHUB),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             420, 152, 140, 28, hwnd, (HMENU)IDC_CG_BTN_GITHUB, hi, NULL);
            SendMessageW(st->hwndEdgeExt, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndChromeExt, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndGitHub, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            /* Step 3 controls (inside Card 3: y = 276..418) */
            st->hwndAutoFound = CreateWindowExW(0, L"STATIC", L"",
                                                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                                                30, 316, 398, 20, hwnd, (HMENU)IDC_CG_LBL_AUTO_FOUND, hi, NULL);
            SendMessageW(st->hwndAutoFound, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndImportAuto = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_IMPORT_AUTO),
                                                 WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                 434, 312, 126, 26, hwnd, (HMENU)IDC_CG_BTN_IMPORT_AUTO, hi, NULL);
            SendMessageW(st->hwndImportAuto, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndPaste = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_PASTE),
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                            30, 346, 180, 28, hwnd, (HMENU)IDC_CG_BTN_PASTE, hi, NULL);
            st->hwndBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_BROWSE),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             218, 346, 176, 28, hwnd, (HMENU)IDC_CG_BTN_BROWSE, hi, NULL);
            st->hwndRescan = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_RESCAN),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             402, 346, 158, 28, hwnd, (HMENU)IDC_CG_BTN_RESCAN, hi, NULL);
            SendMessageW(st->hwndPaste, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(st->hwndBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndRescan, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndMergeChk = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_CHK_MERGE),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                               30, 384, 528, 24, hwnd, (HMENU)IDC_CG_CHK_MERGE, hi, NULL);
            SendMessageW(st->hwndMergeChk, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            /* Card 4: Firefox fallback */
            wchar_t ff_line[200];
            swprintf(ff_line, 200, L"%ls %ls",
                     ant_tr(STR_CG_ALT_TITLE),
                     ant_tr(st->firefox_detected ? STR_CG_FF_DETECTED : STR_CG_FF_NOT_FOUND));
            st->hwndFirefoxSt = CreateWindowExW(0, L"STATIC", ff_line,
                                                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                                                30, 441, 356, 20, hwnd, (HMENU)IDC_CG_LBL_FIREFOX_ST, hi, NULL);
            SendMessageW(st->hwndFirefoxSt, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndFirefoxBtn = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_USE_FF),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 394, 437, 166, 26, hwnd, (HMENU)IDC_CG_BTN_FIREFOX, hi, NULL);
            SendMessageW(st->hwndFirefoxBtn, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            /* Bottom status & footer buttons */
            st->hwndStatus = CreateWindowExW(0, L"STATIC", L"",
                                             WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS,
                                             18, 484, 556, 22, hwnd, (HMENU)IDC_CG_LBL_STATUS, hi, NULL);
            SendMessageW(st->hwndStatus, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);

            st->hwndClear = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_CLEAR),
                                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                            18, 524, 116, 30, hwnd, (HMENU)IDC_CG_BTN_CLEAR, hi, NULL);
            st->hwndOk = CreateWindowExW(0, L"BUTTON",
                                         ant_tr(st->has_context_site ? STR_CG_BTN_DONE_RETRY : STR_CG_BTN_DONE),
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         358, 524, 122, 30, hwnd, (HMENU)IDOK, hi, NULL);
            st->hwndCancel = CreateWindowExW(0, L"BUTTON", ant_tr(STR_CG_BTN_CLOSE),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             488, 524, 86, 30, hwnd, (HMENU)IDCANCEL, hi, NULL);
            SendMessageW(st->hwndClear, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(st->hwndCancel, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            refresh_auto_scan(st);
            refresh_current_status(hwnd, st, NULL, ST_TONE_MUTED);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr;
            GetClientRect(hwnd, &cr);
            int w = cr.right - cr.left;
            int h = cr.bottom - cr.top;

            if (w > 0 && h > 0 && st) {
                HDC memDC = CreateCompatibleDC(hdc);
                HBITMAP hBmp = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

                const AntThemeColors *c = ant_theme_colors();
                bool dark = ant_theme_is_dark();
                float rad = dark ? 8.0f : 5.0f;

                FillRect(memDC, &cr, ant_theme_brush_window());

                /* Card 0: Amber explanation card */
                RECT rc0 = { 18, 12, w - 18, 106 };
                COLORREF warn_bg = blend_color(c->bg_window, c->status_warn, dark ? 28 : 22);
                COLORREF warn_bd = blend_color(c->bg_window, c->status_warn, dark ? 115 : 95);
                ant_gfx_round_rect(memDC, rc0, rad, warn_bg, warn_bd, 1.0f);

                SetBkMode(memDC, TRANSPARENT);
                HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
                SetTextColor(memDC, c->status_warn);
                RECT rc0_t = { 30, 19, st->has_context_site ? 420 : (w - 30), 39 };
                DrawTextW(memDC, ant_tr(STR_CG_WHY_TITLE), -1, &rc0_t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                SelectObject(memDC, g_app.hFontSmall);
                SetTextColor(memDC, c->text_primary);
                RECT rc0_b = { 30, 42, w - 30, st->has_context_site ? 78 : 98 };
                DrawTextW(memDC, ant_tr(STR_CG_WHY_BODY), -1, &rc0_b, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

                if (st->has_context_site) {
                    wchar_t site_msg[160];
                    swprintf(site_msg, 160,
                             ant_tr(st->context_site_covered ? STR_CG_SITE_MATCH_OK : STR_CG_SITE_MATCH_NEED),
                             st->site_name);
                    SetTextColor(memDC, st->context_site_covered ? c->status_ok : c->status_warn);
                    RECT rc0_s = { 30, 81, w - 30, 100 };
                    DrawTextW(memDC, site_msg, -1, &rc0_s, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                }

                /* Card 1: Step 1 */
                RECT rc1 = { 18, 114, w - 18, 190 };
                ant_gfx_round_rect(memDC, rc1, rad, c->bg_surface, c->border, 1.0f);
                draw_step_badge(memDC, 30, 123, L"1", c->accent, c->accent_text);
                SelectObject(memDC, g_app.hFontBold);
                SetTextColor(memDC, c->text_primary);
                RECT rc1_t = { 58, 123, w - 30, 143 };
                DrawTextW(memDC, ant_tr(STR_CG_STEP1_TITLE), -1, &rc1_t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                /* Card 2: Step 2 */
                RECT rc2 = { 18, 198, w - 18, 268 };
                ant_gfx_round_rect(memDC, rc2, rad, c->bg_surface, c->border, 1.0f);
                draw_step_badge(memDC, 30, 206, L"2", c->accent, c->accent_text);
                SelectObject(memDC, g_app.hFontBold);
                SetTextColor(memDC, c->text_primary);
                RECT rc2_t = { 58, 206, w - 30, 226 };
                DrawTextW(memDC, ant_tr(STR_CG_STEP2_TITLE), -1, &rc2_t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                SelectObject(memDC, g_app.hFontSmall);
                SetTextColor(memDC, c->text_secondary);
                RECT rc2_l1 = { 30, 229, w - 30, 246 };
                DrawTextW(memDC, ant_tr(STR_CG_STEP2_LINE1), -1, &rc2_l1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                RECT rc2_l2 = { 30, 247, w - 30, 264 };
                DrawTextW(memDC, ant_tr(STR_CG_STEP2_LINE2), -1, &rc2_l2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                /* Card 3: Step 3 */
                RECT rc3 = { 18, 276, w - 18, 418 };
                ant_gfx_round_rect(memDC, rc3, rad, c->bg_surface, c->border, 1.0f);
                draw_step_badge(memDC, 30, 285, L"3", c->accent, c->accent_text);
                SelectObject(memDC, g_app.hFontBold);
                SetTextColor(memDC, c->text_primary);
                RECT rc3_t = { 58, 285, w - 30, 305 };
                DrawTextW(memDC, ant_tr(STR_CG_STEP3_TITLE), -1, &rc3_t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                /* Card 4: Firefox Alternative */
                RECT rc4 = { 18, 426, w - 18, 474 };
                ant_gfx_round_rect(memDC, rc4, rad, c->bg_surface, c->border, 1.0f);

                /* Footer divider */
                ant_gfx_draw_line(memDC, 18.0f, 514.0f, (float)(w - 18), 514.0f, c->border, 1.0f);

                SelectObject(memDC, of);
                BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
                DeleteObject(hBmp);
                DeleteDC(memDC);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            HWND hCtl = (HWND)lParam;
            if (st && hCtl == st->hwndStatus) {
                COLORREF fg = c->text_secondary;
                if (st->status_tone == ST_TONE_OK) fg = c->status_ok;
                else if (st->status_tone == ST_TONE_WARN) fg = c->status_warn;
                else if (st->status_tone == ST_TONE_ERR) fg = c->status_error;
                SetTextColor(hdc, fg);
                SetBkColor(hdc, c->bg_window);
                return (LRESULT)ant_theme_brush_window();
            }
            if (st && hCtl == st->hwndAutoFound) {
                SetTextColor(hdc, st->has_auto_file ? c->status_ok : c->text_muted);
                SetBkColor(hdc, c->bg_surface);
                return (LRESULT)ant_theme_brush_surface();
            }
            if (st && hCtl == st->hwndFirefoxSt) {
                SetTextColor(hdc, st->firefox_detected ? c->text_primary : c->text_secondary);
                SetBkColor(hdc, c->bg_surface);
                return (LRESULT)ant_theme_brush_surface();
            }
            SetTextColor(hdc, c->text_primary);
            SetBkColor(hdc, c->bg_window);
            return (LRESULT)ant_theme_brush_window();
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            const AntThemeColors *c = ant_theme_colors();
            bool dark = ant_theme_is_dark();
            if (!dis || !st) break;

            if (dis->CtlID == IDC_CG_CHK_MERGE) {
                HBRUSH brS = CreateSolidBrush(c->bg_surface);
                FillRect(dis->hDC, &dis->rcItem, brS);
                DeleteObject(brS);

                int box_sz = 16;
                int by = dis->rcItem.top + ((dis->rcItem.bottom - dis->rcItem.top) - box_sz) / 2;
                RECT boxRc = { dis->rcItem.left + 1, by, dis->rcItem.left + 1 + box_sz, by + box_sz };
                if (st->merge_existing) {
                    ant_gfx_round_rect(dis->hDC, boxRc, 4.0f, c->accent, c->accent, 0.0f);
                    float bx = (float)boxRc.left, bty = (float)boxRc.top;
                    ant_gfx_draw_line(dis->hDC, bx + 4.0f, bty + 8.3f, bx + 6.8f, bty + 11.3f, c->accent_text, 2.0f);
                    ant_gfx_draw_line(dis->hDC, bx + 6.8f, bty + 11.3f, bx + 12.2f, bty + 5.0f, c->accent_text, 2.0f);
                } else {
                    ant_gfx_round_rect(dis->hDC, boxRc, 4.0f, c->bg_surface, c->btn_border, 1.4f);
                }
                wchar_t txt[160] = {0};
                GetWindowTextW(dis->hwndItem, txt, 160);
                SetBkMode(dis->hDC, TRANSPARENT);
                HGDIOBJ of = SelectObject(dis->hDC, g_app.hFontSmall);
                SetTextColor(dis->hDC, c->text_secondary);
                RECT txtRc = { boxRc.right + 8, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom };
                DrawTextW(dis->hDC, txt, -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(dis->hDC, of);
                return TRUE;
            }

            /* Clear rounded corners with parent background color */
            COLORREF corner_bg = c->bg_surface;
            if (dis->CtlID == IDC_CG_BTN_CLEAR || dis->CtlID == IDOK || dis->CtlID == IDCANCEL) {
                corner_bg = c->bg_window;
            } else if (dis->CtlID == IDC_CG_BTN_OPEN_SITE) {
                corner_bg = blend_color(c->bg_window, c->status_warn, dark ? 28 : 22);
            }
            HBRUSH brC = CreateSolidBrush(corner_bg);
            FillRect(dis->hDC, &dis->rcItem, brC);
            DeleteObject(brC);

            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool primary = (dis->CtlID == IDC_CG_BTN_PASTE ||
                            dis->CtlID == IDC_CG_BTN_IMPORT_AUTO ||
                            (dis->CtlID == IDOK && st->changed));

            COLORREF bg = primary ? (pressed ? c->accent_hover : c->accent)
                                  : (pressed ? c->btn_pressed : c->btn_bg);
            if (disabled) bg = c->btn_bg;
            COLORREF bd = (primary && !disabled) ? bg : c->btn_border;
            COLORREF fg = (primary && !disabled) ? c->accent_text : (disabled ? c->text_muted : c->text_primary);

            ant_gfx_round_rect(dis->hDC, dis->rcItem, dark ? 5.0f : 4.0f, bg, bd, 1.0f);

            wchar_t txt[96] = {0};
            GetWindowTextW(dis->hwndItem, txt, 96);
            SetBkMode(dis->hDC, TRANSPARENT);
            HFONT uf = (primary || dis->CtlID == IDOK) ? g_app.hFontBold
                       : ((dis->CtlID == IDC_CG_BTN_OPEN_SITE || dis->CtlID == IDC_CG_BTN_IMPORT_AUTO) ? g_app.hFontSmall : g_app.hFontUI);
            HGDIOBJ of = SelectObject(dis->hDC, uf);
            SetTextColor(dis->hDC, fg);
            DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dis->hDC, of);
            return TRUE;
        }
        case WM_DROPFILES: {
            if (!st) break;
            HDROP hDrop = (HDROP)wParam;
            wchar_t path[MAX_PATH] = {0};
            if (DragQueryFileW(hDrop, 0, path, MAX_PATH) > 0 && path[0]) {
                do_import_file(hwnd, st, path);
            }
            DragFinish(hDrop);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            if (id == IDC_CG_BTN_EDGE_EXT) {
                ShellExecuteW(hwnd, L"open", URL_EDGE_COOKIE_EDITOR, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDC_CG_BTN_CHROME_EXT) {
                ShellExecuteW(hwnd, L"open", URL_CHROME_GET_COOKIES, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDC_CG_BTN_GITHUB) {
                ShellExecuteW(hwnd, L"open", URL_GITHUB_COOKIES, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDC_CG_BTN_OPEN_SITE && st->context_url[0]) {
                ShellExecuteW(hwnd, L"open", st->context_url, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDC_CG_BTN_IMPORT_AUTO && st->has_auto_file) {
                do_import_file(hwnd, st, st->auto_file_path);
            } else if (id == IDC_CG_BTN_PASTE) {
                handle_paste_clipboard(hwnd, st);
            } else if (id == IDC_CG_BTN_BROWSE) {
                wchar_t f[MAX_PATH] = {0};
                if (browse_cookie_file(hwnd, f, MAX_PATH)) {
                    do_import_file(hwnd, st, f);
                }
            } else if (id == IDC_CG_BTN_RESCAN) {
                refresh_auto_scan(st);
            } else if (id == IDC_CG_CHK_MERGE) {
                st->merge_existing = !st->merge_existing;
                InvalidateRect(st->hwndMergeChk, NULL, FALSE);
            } else if (id == IDC_CG_BTN_FIREFOX) {
                g_app.media_cfg.cookie_mode = ANT_COOKIE_FIREFOX;
                ant_app_save_settings();
                st->changed = true;
                refresh_current_status(hwnd, st, ant_tr(STR_CG_ST_CURRENT_FF),
                                       st->firefox_detected ? ST_TONE_OK : ST_TONE_WARN);
            } else if (id == IDC_CG_BTN_CLEAR) {
                if (MessageBoxW(hwnd, ant_tr(STR_CG_CONFIRM_CLEAR), ant_tr(STR_HINT_TITLE),
                                MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    wchar_t managed[MAX_PATH];
                    ant_sidecar_get_cookies_path(managed, MAX_PATH);
                    DeleteFileW(managed);
                    if (g_app.media_cfg.cookie_mode == ANT_COOKIE_FILE &&
                        _wcsicmp(g_app.media_cfg.cookie_file, managed) == 0) {
                        g_app.media_cfg.cookie_mode = ANT_COOKIE_NONE;
                        g_app.media_cfg.cookie_file[0] = L'\0';
                        ant_app_save_settings();
                    }
                    st->changed = true;
                    refresh_current_status(hwnd, st, ant_tr(STR_CG_ST_CLEARED), ST_TONE_MUTED);
                }
            } else if (id == IDOK || id == IDCANCEL) {
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_show_cookie_guide_dialog(HWND hwndParent, const wchar_t *context_url) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = cookie_guide_wndproc;
        wc.hInstance = g_app.hInstance;
        wc.hIcon = g_app.hIconBig;
        wc.hIconSm = g_app.hIconSmall;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_COOKIE_GUIDE_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    CookieGuideState st;
    memset(&st, 0, sizeof(st));
    if (context_url && ant_is_http_url(context_url)) {
        ant_wstrcpy(st.context_url, ANT_MAX_URL, context_url);
        const wchar_t *sn = ant_media_site_name_for_url(context_url);
        if (sn && sn[0]) {
            ant_wstrcpy(st.site_name, 64, sn);
            st.has_context_site = true;
        }
    }

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    DWORD ex_style = WS_EX_DLGMODALFRAME;
    RECT wr = { 0, 0, 592, 566 };
    AdjustWindowRectEx(&wr, style, FALSE, ex_style);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;

    RECT pr;
    bool parent_usable = hwndParent && IsWindow(hwndParent) && IsWindowVisible(hwndParent) && !IsIconic(hwndParent);
    if (parent_usable) GetWindowRect(hwndParent, &pr);
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;
    if (y < 24) y = 24;

    if (parent_usable) EnableWindow(hwndParent, FALSE);

    HWND hDlg = CreateWindowExW(ex_style, ANT_COOKIE_GUIDE_CLASS, ant_tr(STR_CG_TITLE),
                                style | WS_VISIBLE,
                                x, y, w, h, parent_usable ? hwndParent : NULL,
                                NULL, g_app.hInstance, &st);
    if (!hDlg) {
        if (parent_usable) EnableWindow(hwndParent, TRUE);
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

    if (parent_usable) {
        EnableWindow(hwndParent, TRUE);
        SetForegroundWindow(hwndParent);
    }
    return st.changed;
}
