#include "ui/about_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "util/i18n.h"

typedef struct {
    HWND hwndOk;
    float scale;
    bool ok_hover;
    bool done;
} AboutDlgState;

static int spx(float scale, float v) {
    return (int)(v * scale + 0.5f);
}

static LRESULT CALLBACK ok_btn_subproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    AboutDlgState *st = (AboutDlgState *)dwRefData;
    if (msg == WM_MOUSEMOVE) {
        if (st && !st->ok_hover) {
            st->ok_hover = true;
            TRACKMOUSEEVENT tme;
            memset(&tme, 0, sizeof(tme));
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (st && st->ok_hover) {
            st->ok_hover = false;
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, ok_btn_subproc, uIdSubclass);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK about_dlg_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AboutDlgState *st = (AboutDlgState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (AboutDlgState *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());

            RECT cr;
            GetClientRect(hwnd, &cr);
            int w = cr.right - cr.left;
            int h = cr.bottom - cr.top;
            float s = st->scale;

            int footer_h = spx(s, 54.0f);
            int btn_w = spx(s, 96.0f);
            int btn_h = spx(s, 32.0f);
            int btn_x = w - spx(s, 22.0f) - btn_w;
            int btn_y = h - footer_h + (footer_h - btn_h) / 2;

            const wchar_t *ok_label = (ant_i18n_get_lang() == ANT_LANG_EN_US) ? L"OK" : L"确定";
            st->hwndOk = CreateWindowExW(0, L"BUTTON", ok_label,
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         btn_x, btn_y, btn_w, btn_h,
                                         hwnd, (HMENU)IDOK, g_app.hInstance, NULL);
            SendMessageW(st->hwndOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SetWindowSubclass(st->hwndOk, ok_btn_subproc, 1, (DWORD_PTR)st);
            SetFocus(st->hwndOk);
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
                float s = st->scale;
                int footer_h = spx(s, 54.0f);

                /* Main body background */
                RECT rcBody = { 0, 0, w, h - footer_h };
                HBRUSH brBody = CreateSolidBrush(c->bg_surface);
                FillRect(memDC, &rcBody, brBody);
                DeleteObject(brBody);

                /* Footer strip */
                RECT rcFooter = { 0, h - footer_h, w, h };
                HBRUSH brFooter = CreateSolidBrush(c->bg_toolbar);
                FillRect(memDC, &rcFooter, brFooter);
                DeleteObject(brFooter);

                ant_gfx_draw_line(memDC, 0.0f, (float)(h - footer_h), (float)w, (float)(h - footer_h),
                                  c->border, 1.0f);

                /* Left column: Subtle glow + Large crisp App Logo (124px @ 96 DPI) */
                float logo_sz = 124.0f * s;
                float logo_x = 28.0f * s;
                float logo_y = ((float)(h - footer_h) - logo_sz) * 0.5f - 4.0f * s;
                if (logo_y < 22.0f * s) logo_y = 22.0f * s;

                uint32_t glow_center = dark ? 0x3838BDF8U : 0x320EA5E9U;
                ant_gfx_fill_radial_glow(memDC,
                                         logo_x + logo_sz * 0.5f,
                                         logo_y + logo_sz * 0.5f,
                                         logo_sz * 0.72f, logo_sz * 0.72f,
                                         glow_center, 0x00000000U);

                if (!ant_gfx_draw_app_logo(memDC, logo_x, logo_y, logo_sz, logo_sz) && g_app.hIconBig) {
                    DrawIconEx(memDC, (int)logo_x, (int)logo_y, g_app.hIconBig,
                               (int)logo_sz, (int)logo_sz, 0, NULL, DI_NORMAL);
                }

                /* Right column: App Title + Version Badge + Subtitle + Features */
                int text_x = (int)(logo_x + logo_sz + 24.0f * s);
                int text_r = w - spx(s, 24.0f);
                int cur_y = spx(s, 22.0f);

                RECT rcTitle = { text_x, cur_y, text_r, cur_y + spx(s, 30.0f) };
                ant_gfx_draw_text(memDC, L"AntDownloadManager", rcTitle,
                                  L"Segoe UI", 21.0f * s, true,
                                  ant_argb(255, c->text_primary), 0, 1);
                cur_y += spx(s, 34.0f);

                /* Version pill badge */
                RECT rcBadge = { text_x, cur_y, text_x + spx(s, 66.0f), cur_y + spx(s, 22.0f) };
                uint32_t badge_bg = dark ? ant_argb(44, c->accent) : ant_argb(28, c->accent);
                uint32_t badge_bd = dark ? ant_argb(120, c->accent) : ant_argb(90, c->accent);
                ant_gfx_round_rect_alpha(memDC, rcBadge, 11.0f * s, badge_bg, badge_bd, 1.0f);
                ant_gfx_draw_text(memDC, L"v1.3 Pro", rcBadge,
                                  L"Segoe UI", 11.5f * s, true,
                                  ant_argb(255, c->accent), 1, 1);

                /* Subtitle next to badge */
                RECT rcSub = { rcBadge.right + spx(s, 10.0f), cur_y, text_r, cur_y + spx(s, 22.0f) };
                ant_gfx_draw_text(memDC, ant_tr(STR_SPLASH_SUBTITLE), rcSub,
                                  L"Microsoft YaHei UI", 12.5f * s, false,
                                  ant_argb(255, c->text_secondary), 0, 1);
                cur_y += spx(s, 32.0f);

                /* Divider */
                ant_gfx_draw_line(memDC, (float)text_x, (float)cur_y, (float)text_r, (float)cur_y,
                                  c->grid_line, 1.0f);
                cur_y += spx(s, 12.0f);

                /* Feature bullet list (skip first header line in STR_ABOUT_BODY if separated by \n\n) */
                const wchar_t *body = ant_tr(STR_ABOUT_BODY);
                const wchar_t *sep = wcsstr(body, L"\n\n");
                if (sep) body = sep + 2;

                SetBkMode(memDC, TRANSPARENT);
                SetTextColor(memDC, c->text_secondary);
                HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontUI);
                RECT rcBodyTxt = { text_x, cur_y, text_r, h - footer_h - spx(s, 12.0f) };
                DrawTextW(memDC, body, -1, &rcBodyTxt, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);

                /* Footer left metadata text */
                SelectObject(memDC, g_app.hFontSmall);
                SetTextColor(memDC, c->text_muted);
                RECT rcMeta = { spx(s, 24.0f), h - footer_h, w - spx(s, 140.0f), h };
                DrawTextW(memDC, L"Pure C11  \x00B7  Native Win32  \x00B7  GDI+ Accelerated",
                          -1, &rcMeta, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                SelectObject(memDC, oldFont);

                BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
                SelectObject(memDC, oldBmp);
                DeleteObject(hBmp);
                DeleteDC(memDC);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (dis && dis->CtlID == IDOK && st) {
                const AntThemeColors *c = ant_theme_colors();
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                COLORREF bg = pressed ? c->accent_hover : (st->ok_hover ? c->accent_hover : c->accent);
                COLORREF bd = c->accent;

                /* Clear button corners to footer bg first */
                HBRUSH brF = CreateSolidBrush(c->bg_toolbar);
                FillRect(dis->hDC, &dis->rcItem, brF);
                DeleteObject(brF);

                ant_gfx_round_rect(dis->hDC, dis->rcItem, 6.0f * st->scale, bg, bd, 1.0f);

                wchar_t txt[32] = {0};
                GetWindowTextW(dis->hwndItem, txt, 32);
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, c->accent_text);
                HGDIOBJ oldF = SelectObject(dis->hDC, g_app.hFontBold);
                DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, oldF);
                return TRUE;
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDOK || id == IDCANCEL) {
                if (st) st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ant_show_about_dialog(HWND hwndParent) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = about_dlg_wndproc;
        wc.hInstance = g_app.hInstance;
        wc.hIcon = g_app.hIconBig;
        wc.hIconSm = g_app.hIconSmall;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_ABOUT_DLG_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    AboutDlgState st;
    memset(&st, 0, sizeof(st));

    HDC screenDC = GetDC(NULL);
    int dpi = screenDC ? GetDeviceCaps(screenDC, LOGPIXELSY) : 96;
    if (screenDC) ReleaseDC(NULL, screenDC);
    if (dpi < 96) dpi = 96;
    st.scale = (float)dpi / 96.0f;

    int client_w = spx(st.scale, 560.0f);
    int client_h = spx(st.scale, 268.0f);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    DWORD ex_style = WS_EX_DLGMODALFRAME;
    RECT wr = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&wr, style, FALSE, ex_style);
    int dlg_w = wr.right - wr.left;
    int dlg_h = wr.bottom - wr.top;

    int x, y;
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
    HWND hwndDlg = CreateWindowExW(ex_style, ANT_ABOUT_DLG_CLASS, ant_tr(STR_ABOUT_TITLE),
                                   style, x, y, dlg_w, dlg_h,
                                   hwndParent, NULL, g_app.hInstance, &st);

    MSG msg;
    while (!st.done && IsWindow(hwndDlg) && GetMessageW(&msg, NULL, 0, 0)) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN)) {
            SendMessageW(hwndDlg, WM_COMMAND, IDOK, 0);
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
}
