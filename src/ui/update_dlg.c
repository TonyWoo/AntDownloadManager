#include "ui/update_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define TIMER_UPD_ANIM 301

typedef enum {
    UPD_UI_CHECKING = 0,
    UPD_UI_UPTODATE,
    UPD_UI_AVAILABLE,
    UPD_UI_DOWNLOADING,
    UPD_UI_VERIFYING,
    UPD_UI_ERROR
} UpdUiMode;

typedef struct {
    HWND hwndDlg;
    HWND hwndNotes;
    HWND hwndBtnBrowser;
    HWND hwndBtnSkip;
    HWND hwndBtnSecondary;
    HWND hwndBtnPrimary;

    float scale;
    UpdUiMode mode;
    AntReleaseInfo info;
    wchar_t error_msg[512];

    uint64_t dl_bytes;
    uint64_t dl_total;
    double   dl_speed_bps;
    int      anim_tick;

    AntUpdateDownloadCtrl dl_ctrl;
    HANDLE hDlThread;
    bool   dl_active;

    HWND hover_btn;
    bool apply_launched;
    bool done;
} UpdateDlgState;

static int spx(float scale, float v) {
    return (int)(v * scale + 0.5f);
}

static LRESULT CALLBACK upd_btn_subproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                        UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    UpdateDlgState *st = (UpdateDlgState *)dwRefData;
    if (msg == WM_MOUSEMOVE) {
        if (st && st->hover_btn != hwnd) {
            st->hover_btn = hwnd;
            TRACKMOUSEEVENT tme;
            memset(&tme, 0, sizeof(tme));
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (st && st->hover_btn == hwnd) {
            st->hover_btn = NULL;
            InvalidateRect(hwnd, NULL, FALSE);
        }
    } else if (msg == WM_SETCURSOR) {
        SetCursor(LoadCursorW(NULL, IDC_HAND));
        return TRUE;
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, upd_btn_subproc, uIdSubclass);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

static void sync_controls_for_mode(UpdateDlgState *st) {
    if (!st || !st->hwndDlg) return;

    RECT cr;
    GetClientRect(st->hwndDlg, &cr);
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;
    float s = st->scale;

    int pad_x = spx(s, 22.0f);
    int footer_h = spx(s, 56.0f);
    int btn_h = spx(s, 30.0f);
    int btn_y = h - footer_h + (footer_h - btn_h) / 2;

    bool show_notes = (st->mode == UPD_UI_AVAILABLE);
    ShowWindow(st->hwndNotes, show_notes ? SW_SHOW : SW_HIDE);
    if (show_notes) {
        const wchar_t *notes = st->info.release_notes[0] ? st->info.release_notes : ant_tr(STR_UPD_NO_NOTES);
        SetWindowTextW(st->hwndNotes, notes);
    }

    int left_x = pad_x;
    int br_w = spx(s, (ant_i18n_get_lang() == ANT_LANG_EN_US) ? 112.0f : 96.0f);
    MoveWindow(st->hwndBtnBrowser, left_x, btn_y, br_w, btn_h, TRUE);
    SetWindowTextW(st->hwndBtnBrowser, ant_tr(STR_UPD_BTN_BROWSER));
    ShowWindow(st->hwndBtnBrowser, SW_SHOW);
    left_x += br_w + spx(s, 8.0f);

    if (st->mode == UPD_UI_AVAILABLE) {
        int sk_w = spx(s, (ant_i18n_get_lang() == ANT_LANG_EN_US) ? 98.0f : 90.0f);
        MoveWindow(st->hwndBtnSkip, left_x, btn_y, sk_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnSkip, ant_tr(STR_UPD_BTN_SKIP));
        ShowWindow(st->hwndBtnSkip, SW_SHOW);
    } else {
        ShowWindow(st->hwndBtnSkip, SW_HIDE);
    }

    int right_x = w - pad_x;
    int pri_w = spx(s, 96.0f);
    int sec_w = spx(s, 86.0f);

    if (st->mode == UPD_UI_AVAILABLE) {
        pri_w = spx(s, (ant_i18n_get_lang() == ANT_LANG_EN_US) ? 104.0f : 96.0f);
        MoveWindow(st->hwndBtnPrimary, right_x - pri_w, btn_y, pri_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnPrimary, ant_tr(STR_UPD_BTN_UPDATE));
        EnableWindow(st->hwndBtnPrimary, st->info.asset_url[0] ? TRUE : FALSE);
        ShowWindow(st->hwndBtnPrimary, SW_SHOW);

        MoveWindow(st->hwndBtnSecondary, right_x - pri_w - spx(s, 8.0f) - sec_w, btn_y, sec_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnSecondary, ant_tr(STR_UPD_BTN_LATER));
        ShowWindow(st->hwndBtnSecondary, SW_SHOW);
    } else if (st->mode == UPD_UI_ERROR) {
        MoveWindow(st->hwndBtnPrimary, right_x - pri_w, btn_y, pri_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnPrimary, ant_tr(STR_UPD_BTN_RETRY));
        EnableWindow(st->hwndBtnPrimary, TRUE);
        ShowWindow(st->hwndBtnPrimary, SW_SHOW);

        MoveWindow(st->hwndBtnSecondary, right_x - pri_w - spx(s, 8.0f) - sec_w, btn_y, sec_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnSecondary, ant_tr(STR_UPD_BTN_CLOSE));
        ShowWindow(st->hwndBtnSecondary, SW_SHOW);
    } else if (st->mode == UPD_UI_UPTODATE) {
        MoveWindow(st->hwndBtnPrimary, right_x - pri_w, btn_y, pri_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnPrimary, ant_tr(STR_UPD_BTN_CLOSE));
        EnableWindow(st->hwndBtnPrimary, TRUE);
        ShowWindow(st->hwndBtnPrimary, SW_SHOW);
        ShowWindow(st->hwndBtnSecondary, SW_HIDE);
    } else {
        /* UPD_UI_CHECKING, UPD_UI_DOWNLOADING, UPD_UI_VERIFYING */
        ShowWindow(st->hwndBtnPrimary, SW_HIDE);
        MoveWindow(st->hwndBtnSecondary, right_x - sec_w, btn_y, sec_w, btn_h, TRUE);
        SetWindowTextW(st->hwndBtnSecondary, ant_tr(STR_UPD_BTN_CANCEL));
        ShowWindow(st->hwndBtnSecondary, SW_SHOW);
    }

    if (st->mode == UPD_UI_CHECKING || st->mode == UPD_UI_VERIFYING ||
        (st->mode == UPD_UI_DOWNLOADING && st->dl_total == 0)) {
        SetTimer(st->hwndDlg, TIMER_UPD_ANIM, 40, NULL);
    } else {
        KillTimer(st->hwndDlg, TIMER_UPD_ANIM);
    }

    InvalidateRect(st->hwndDlg, NULL, FALSE);
}

typedef struct {
    HWND hwndDlg;
    AntReleaseInfo info;
    AntUpdateDownloadCtrl *ctrl;
} DownloadThreadArgs;

static void download_progress_cb(const AntUpdateProgress *prog, void *user) {
    HWND hwnd = (HWND)user;
    if (!prog || !IsWindow(hwnd)) return;
    AntUpdateProgress *copy = (AntUpdateProgress *)malloc(sizeof(AntUpdateProgress));
    if (!copy) return;
    *copy = *prog;
    if (!PostMessageW(hwnd, WM_APP_UPDATE_DL_PROGRESS, 0, (LPARAM)copy)) {
        free(copy);
    }
}

static unsigned __stdcall download_worker_thread(void *param) {
    DownloadThreadArgs *args = (DownloadThreadArgs *)param;
    wchar_t stage_path[MAX_PATH];
    ant_updater_get_stage_path(stage_path, MAX_PATH);

    AntUpdateDownloadResult *res = (AntUpdateDownloadResult *)calloc(1, sizeof(AntUpdateDownloadResult));
    if (res) {
        ant_updater_download_sync(&args->info, stage_path, args->ctrl,
                                  download_progress_cb, (void *)args->hwndDlg, res);
        if (!IsWindow(args->hwndDlg) || !PostMessageW(args->hwndDlg, WM_APP_UPDATE_DL_DONE, 0, (LPARAM)res)) {
            free(res);
        }
    }
    free(args);
    return 0;
}

static void start_download(UpdateDlgState *st) {
    if (!st || st->dl_active) return;

    if (st->hDlThread) {
        WaitForSingleObject(st->hDlThread, 5000);
        CloseHandle(st->hDlThread);
        st->hDlThread = NULL;
    }

    InterlockedExchange(&st->dl_ctrl.cancel_flag, 0);
    st->dl_bytes = 0;
    st->dl_total = st->info.asset_size;
    st->dl_speed_bps = 0.0;
    st->mode = UPD_UI_DOWNLOADING;
    st->dl_active = true;
    sync_controls_for_mode(st);

    DownloadThreadArgs *args = (DownloadThreadArgs *)calloc(1, sizeof(DownloadThreadArgs));
    if (!args) {
        st->dl_active = false;
        st->mode = UPD_UI_ERROR;
        ant_wstrcpy(st->error_msg, 512, ant_tr(STR_HTTP_ERR_OOM));
        sync_controls_for_mode(st);
        return;
    }
    args->hwndDlg = st->hwndDlg;
    args->info = st->info;
    args->ctrl = &st->dl_ctrl;

    uintptr_t th = _beginthreadex(NULL, 0, download_worker_thread, args, 0, NULL);
    if (!th) {
        free(args);
        st->dl_active = false;
        st->mode = UPD_UI_ERROR;
        ant_wstrcpy(st->error_msg, 512, ant_tr(STR_ENG_ERR_SPAWN_CTRL));
        sync_controls_for_mode(st);
        return;
    }
    st->hDlThread = (HANDLE)th;
}

static void start_check(UpdateDlgState *st) {
    if (!st) return;
    st->mode = UPD_UI_CHECKING;
    st->error_msg[0] = L'\0';
    sync_controls_for_mode(st);
    ant_updater_check_async(st->hwndDlg, NULL, false);
}

static void draw_indeterminate_bar(HDC hdc, RECT rc, float radius, int tick, const AntThemeColors *c) {
    ant_gfx_round_rect(hdc, rc, radius, c->progress_track, c->border, 1.0f);
    int w = rc.right - rc.left;
    int bar_w = w / 3;
    if (bar_w < 40) bar_w = 40;
    int span = w + bar_w;
    int offset = (tick * 6) % span - bar_w;
    RECT seg = { rc.left + offset, rc.top + 1, rc.left + offset + bar_w, rc.bottom - 1 };
    if (seg.left < rc.left + 1) seg.left = rc.left + 1;
    if (seg.right > rc.right - 1) seg.right = rc.right - 1;
    if (seg.right > seg.left + 2) {
        ant_gfx_gradient_round_rect(hdc, seg, radius,
                                    ant_argb(255, c->accent),
                                    ant_argb(255, c->progress_done_hi),
                                    true, 0, 0.0f);
    }
}

static void paint_update_dialog(HWND hwnd, UpdateDlgState *st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0 || !st) {
        EndPaint(hwnd, &ps);
        return;
    }

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP hBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    const AntThemeColors *c = ant_theme_colors();
    bool dark = ant_theme_is_dark();
    float s = st->scale;
    int pad_x = spx(s, 22.0f);
    int footer_h = spx(s, 56.0f);

    /* Body & footer backgrounds */
    RECT rcBody = { 0, 0, w, h - footer_h };
    HBRUSH brBody = CreateSolidBrush(c->bg_surface);
    FillRect(memDC, &rcBody, brBody);
    DeleteObject(brBody);

    RECT rcFooter = { 0, h - footer_h, w, h };
    HBRUSH brFooter = CreateSolidBrush(c->bg_toolbar);
    FillRect(memDC, &rcFooter, brFooter);
    DeleteObject(brFooter);
    ant_gfx_draw_line(memDC, 0.0f, (float)(h - footer_h), (float)w, (float)(h - footer_h), c->border, 1.0f);

    /* Header: Logo + Title + Version pill / metadata */
    float logo_sz = 46.0f * s;
    float logo_x = (float)pad_x;
    float logo_y = 20.0f * s;

    uint32_t glow_c = dark ? 0x3038BDF8U : 0x260EA5E9U;
    ant_gfx_fill_radial_glow(memDC, logo_x + logo_sz * 0.5f, logo_y + logo_sz * 0.5f,
                             logo_sz * 0.75f, logo_sz * 0.75f, glow_c, 0x00000000U);
    if (!ant_gfx_draw_app_logo(memDC, logo_x, logo_y, logo_sz, logo_sz) && g_app.hIconBig) {
        DrawIconEx(memDC, (int)logo_x, (int)logo_y, g_app.hIconBig, (int)logo_sz, (int)logo_sz, 0, NULL, DI_NORMAL);
    }

    int tx = (int)(logo_x + logo_sz + 16.0f * s);
    int tr = w - pad_x;

    const wchar_t *title_txt = ant_tr(STR_UPD_CHECKING_TITLE);
    COLORREF title_col = c->text_primary;
    switch (st->mode) {
        case UPD_UI_CHECKING:    title_txt = ant_tr(STR_UPD_CHECKING_TITLE); break;
        case UPD_UI_UPTODATE:    title_txt = ant_tr(STR_UPD_UPTODATE_TITLE); title_col = c->status_ok; break;
        case UPD_UI_AVAILABLE:   title_txt = ant_tr(STR_UPD_AVAIL_TITLE);    break;
        case UPD_UI_DOWNLOADING: title_txt = ant_tr(STR_UPD_DL_TITLE);       break;
        case UPD_UI_VERIFYING:   title_txt = ant_tr(STR_UPD_VERIFY_TITLE);   break;
        case UPD_UI_ERROR:       title_txt = ant_tr(STR_UPD_ERR_TITLE);      title_col = c->status_error; break;
    }

    RECT rcTitle = { tx, spx(s, 18.0f), tr, spx(s, 46.0f) };
    ant_gfx_draw_text(memDC, title_txt, rcTitle, L"Microsoft YaHei UI", 16.0f * s, true,
                      ant_argb(255, title_col), 0, 1);

    /* Subtitle / version pill row */
    int sub_y = spx(s, 48.0f);
    if (st->mode == UPD_UI_AVAILABLE || st->mode == UPD_UI_DOWNLOADING || st->mode == UPD_UI_VERIFYING) {
        wchar_t pill[128];
        swprintf(pill, 128, L"v%ls  \x2192  %ls", ANT_BRAND_VERSION, st->info.tag_name);
        int pill_w = spx(s, 148.0f);
        RECT rcPill = { tx, sub_y, tx + pill_w, sub_y + spx(s, 22.0f) };
        ant_gfx_round_rect_alpha(memDC, rcPill, 11.0f * s,
                                 dark ? ant_argb(44, c->accent) : ant_argb(26, c->accent),
                                 dark ? ant_argb(120, c->accent) : ant_argb(90, c->accent), 1.0f);
        ant_gfx_draw_text(memDC, pill, rcPill, L"Segoe UI", 11.0f * s, true,
                          ant_argb(255, c->accent), 1, 1);

        wchar_t meta[160] = {0};
        const wchar_t *date_str = st->info.published_at[0] ? st->info.published_at : L"-";
        if (st->info.asset_size > 0) {
            wchar_t sz_str[32];
            ant_format_bytes(st->info.asset_size, sz_str, 32);
            swprintf(meta, 160, ant_tr(STR_UPD_AVAIL_META), date_str, sz_str);
        } else {
            swprintf(meta, 160, ant_tr(STR_UPD_AVAIL_META_NOSIZE), date_str);
        }
        RECT rcMeta = { rcPill.right + spx(s, 10.0f), sub_y, tr, sub_y + spx(s, 22.0f) };
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, c->text_secondary);
        HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);
        DrawTextW(memDC, meta, -1, &rcMeta, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(memDC, of);
    } else {
        wchar_t cur_ver[128];
        swprintf(cur_ver, 128, L"%ls  v%ls  ·  GitHub Releases (%ls)",
                 ANT_BRAND_EN, ANT_BRAND_VERSION, ANT_BRAND_GITHUB_SLUG);
        RECT rcSub = { tx, sub_y, tr, sub_y + spx(s, 22.0f) };
        SetBkMode(memDC, TRANSPARENT);
        SetTextColor(memDC, c->text_secondary);
        HGDIOBJ of = SelectObject(memDC, g_app.hFontSmall);
        DrawTextW(memDC, cur_ver, -1, &rcSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(memDC, of);
    }

    int div_y = spx(s, 84.0f);
    ant_gfx_draw_line(memDC, (float)pad_x, (float)div_y, (float)(w - pad_x), (float)div_y, c->grid_line, 1.0f);

    /* Main content area */
    SetBkMode(memDC, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(memDC, g_app.hFontUI);

    if (st->mode == UPD_UI_AVAILABLE) {
        SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, c->text_primary);
        RECT rcLbl = { pad_x, div_y + spx(s, 10.0f), w - pad_x, div_y + spx(s, 30.0f) };
        DrawTextW(memDC, ant_tr(STR_UPD_NOTES_LABEL), -1, &rcLbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        /* Subtle border card around EDIT control */
        RECT rcEditBox = { pad_x, div_y + spx(s, 34.0f), w - pad_x, h - footer_h - spx(s, 16.0f) };
        ant_gfx_round_rect(memDC, rcEditBox, 6.0f * s, c->bg_window, c->border, 1.0f);
    } else if (st->mode == UPD_UI_CHECKING) {
        RECT rcCard = { pad_x, div_y + spx(s, 22.0f), w - pad_x, h - footer_h - spx(s, 22.0f) };
        ant_gfx_round_rect(memDC, rcCard, 8.0f * s, c->bg_window, c->border, 1.0f);

        int mid_y = (rcCard.top + rcCard.bottom) / 2;
        RECT rcTxt = { rcCard.left + spx(s, 24.0f), mid_y - spx(s, 36.0f), rcCard.right - spx(s, 24.0f), mid_y - spx(s, 8.0f) };
        SetTextColor(memDC, c->text_secondary);
        DrawTextW(memDC, ant_tr(STR_UPD_CHECKING_DESC), -1, &rcTxt, DT_CENTER | DT_VCENTER | DT_WORDBREAK | DT_NOPREFIX);

        RECT rcBar = { rcCard.left + spx(s, 48.0f), mid_y + spx(s, 6.0f), rcCard.right - spx(s, 48.0f), mid_y + spx(s, 18.0f) };
        draw_indeterminate_bar(memDC, rcBar, 6.0f * s, st->anim_tick, c);
    } else if (st->mode == UPD_UI_DOWNLOADING || st->mode == UPD_UI_VERIFYING) {
        RECT rcCard = { pad_x, div_y + spx(s, 22.0f), w - pad_x, h - footer_h - spx(s, 22.0f) };
        ant_gfx_round_rect(memDC, rcCard, 8.0f * s, c->bg_window, c->border, 1.0f);

        int mid_y = (rcCard.top + rcCard.bottom) / 2;
        RECT rcBar = { rcCard.left + spx(s, 32.0f), mid_y - spx(s, 14.0f), rcCard.right - spx(s, 32.0f), mid_y + spx(s, 4.0f) };

        if (st->mode == UPD_UI_VERIFYING || st->dl_total == 0) {
            draw_indeterminate_bar(memDC, rcBar, 8.0f * s, st->anim_tick, c);
        } else {
            ant_gfx_round_rect(memDC, rcBar, 8.0f * s, c->progress_track, c->border, 1.0f);
            double pct = (double)st->dl_bytes / (double)st->dl_total;
            if (pct < 0.0) pct = 0.0;
            if (pct > 1.0) pct = 1.0;
            int fill_w = (int)((double)(rcBar.right - rcBar.left - 2) * pct);
            if (fill_w > 2) {
                RECT fill_rc = { rcBar.left + 1, rcBar.top + 1, rcBar.left + 1 + fill_w, rcBar.bottom - 1 };
                ant_gfx_gradient_round_rect(memDC, fill_rc, 7.0f * s,
                                            ant_argb(255, c->accent),
                                            ant_argb(255, c->progress_done_hi),
                                            true, 0, 0.0f);
            }
        }

        wchar_t stat[256];
        if (st->mode == UPD_UI_VERIFYING) {
            ant_wstrcpy(stat, 256, ant_tr(STR_UPD_VERIFY_DESC));
        } else {
            wchar_t b_done[32], b_spd[32];
            ant_format_bytes(st->dl_bytes, b_done, 32);
            ant_format_speed(st->dl_speed_bps, b_spd, 32);
            if (st->dl_total > 0) {
                wchar_t b_tot[32];
                ant_format_bytes(st->dl_total, b_tot, 32);
                double pct = ((double)st->dl_bytes * 100.0) / (double)st->dl_total;
                if (pct > 100.0) pct = 100.0;
                swprintf(stat, 256, ant_tr(STR_UPD_DL_STATUS), b_done, b_tot, pct, b_spd);
            } else {
                swprintf(stat, 256, ant_tr(STR_UPD_DL_STATUS_NOSIZE), b_done, b_spd);
            }
        }

        RECT rcStat = { rcCard.left + spx(s, 24.0f), mid_y + spx(s, 18.0f), rcCard.right - spx(s, 24.0f), mid_y + spx(s, 48.0f) };
        SetTextColor(memDC, c->text_secondary);
        DrawTextW(memDC, stat, -1, &rcStat, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    } else if (st->mode == UPD_UI_UPTODATE) {
        RECT rcCard = { pad_x, div_y + spx(s, 22.0f), w - pad_x, h - footer_h - spx(s, 22.0f) };
        ant_gfx_round_rect(memDC, rcCard, 8.0f * s, c->bg_window, c->border, 1.0f);

        float cx = (float)(rcCard.left + rcCard.right) * 0.5f;
        float cy = (float)(rcCard.top + spx(s, 54.0f));
        ant_gfx_fill_circle_alpha(memDC, cx, cy, 22.0f * s, dark ? ant_argb(46, c->status_ok) : ant_argb(32, c->status_ok));
        ant_gfx_draw_circle(memDC, cx, cy, 22.0f * s, c->status_ok, 1.8f * s);
        /* Crisp checkmark */
        ant_gfx_draw_line(memDC, cx - 8.0f * s, cy + 0.5f * s, cx - 2.0f * s, cy + 6.5f * s, c->status_ok, 2.4f * s);
        ant_gfx_draw_line(memDC, cx - 2.0f * s, cy + 6.5f * s, cx + 9.0f * s, cy - 6.0f * s, c->status_ok, 2.4f * s);

        RECT rcDesc = { rcCard.left + spx(s, 28.0f), (int)(cy + 34.0f * s), rcCard.right - spx(s, 28.0f), rcCard.bottom - spx(s, 18.0f) };
        SetTextColor(memDC, c->text_primary);
        DrawTextW(memDC, ant_tr(STR_UPD_UPTODATE_DESC), -1, &rcDesc, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    } else if (st->mode == UPD_UI_ERROR) {
        RECT rcCard = { pad_x, div_y + spx(s, 22.0f), w - pad_x, h - footer_h - spx(s, 22.0f) };
        ant_gfx_round_rect(memDC, rcCard, 8.0f * s, c->bg_window, c->border, 1.0f);

        float cx = (float)(rcCard.left + rcCard.right) * 0.5f;
        float cy = (float)(rcCard.top + spx(s, 50.0f));
        ant_gfx_fill_circle_alpha(memDC, cx, cy, 20.0f * s, dark ? ant_argb(46, c->status_error) : ant_argb(28, c->status_error));
        ant_gfx_draw_circle(memDC, cx, cy, 20.0f * s, c->status_error, 1.8f * s);
        ant_gfx_draw_line(memDC, cx - 6.5f * s, cy - 6.5f * s, cx + 6.5f * s, cy + 6.5f * s, c->status_error, 2.2f * s);
        ant_gfx_draw_line(memDC, cx + 6.5f * s, cy - 6.5f * s, cx - 6.5f * s, cy + 6.5f * s, c->status_error, 2.2f * s);

        RECT rcErr = { rcCard.left + spx(s, 28.0f), (int)(cy + 30.0f * s), rcCard.right - spx(s, 28.0f), rcCard.bottom - spx(s, 16.0f) };
        SetTextColor(memDC, c->text_primary);
        DrawTextW(memDC, st->error_msg[0] ? st->error_msg : ant_tr(STR_UPD_ERR_NETWORK),
                  -1, &rcErr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }

    SelectObject(memDC, oldFont);

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK update_dlg_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    UpdateDlgState *st = (UpdateDlgState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (UpdateDlgState *)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            st->hwndDlg = hwnd;

            ant_theme_apply_titlebar(hwnd, ant_theme_is_dark());

            RECT cr;
            GetClientRect(hwnd, &cr);
            int w = cr.right - cr.left;
            int h = cr.bottom - cr.top;
            float s = st->scale;
            int pad_x = spx(s, 22.0f);
            int footer_h = spx(s, 56.0f);
            int div_y = spx(s, 84.0f);

            int notes_x = pad_x + spx(s, 8.0f);
            int notes_y = div_y + spx(s, 40.0f);
            int notes_w = w - 2 * pad_x - spx(s, 16.0f);
            int notes_h = (h - footer_h - spx(s, 22.0f)) - notes_y;

            st->hwndNotes = CreateWindowExW(0, L"EDIT", L"",
                                            WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                            notes_x, notes_y, notes_w, notes_h,
                                            hwnd, (HMENU)IDC_UPD_NOTES, g_app.hInstance, NULL);
            SendMessageW(st->hwndNotes, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndBtnBrowser = CreateWindowExW(0, L"BUTTON", ant_tr(STR_UPD_BTN_BROWSER),
                                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                 0, 0, 96, 30, hwnd, (HMENU)IDC_UPD_BTN_BROWSER, g_app.hInstance, NULL);
            st->hwndBtnSkip = CreateWindowExW(0, L"BUTTON", ant_tr(STR_UPD_BTN_SKIP),
                                              WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                              0, 0, 90, 30, hwnd, (HMENU)IDC_UPD_BTN_SKIP, g_app.hInstance, NULL);
            st->hwndBtnSecondary = CreateWindowExW(0, L"BUTTON", ant_tr(STR_UPD_BTN_LATER),
                                                   WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                   0, 0, 86, 30, hwnd, (HMENU)IDC_UPD_BTN_LATER, g_app.hInstance, NULL);
            st->hwndBtnPrimary = CreateWindowExW(0, L"BUTTON", ant_tr(STR_UPD_BTN_UPDATE),
                                                 WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                 0, 0, 96, 30, hwnd, (HMENU)IDC_UPD_BTN_UPDATE, g_app.hInstance, NULL);

            HWND btns[4] = { st->hwndBtnBrowser, st->hwndBtnSkip, st->hwndBtnSecondary, st->hwndBtnPrimary };
            for (int i = 0; i < 4; i++) {
                SendMessageW(btns[i], WM_SETFONT, (WPARAM)(i == 3 ? g_app.hFontBold : g_app.hFontUI), TRUE);
                SetWindowSubclass(btns[i], upd_btn_subproc, 1, (DWORD_PTR)st);
            }

            if (st->mode == UPD_UI_CHECKING) {
                start_check(st);
            } else {
                sync_controls_for_mode(st);
            }
            return 0;
        }
        case WM_TIMER:
            if (wParam == TIMER_UPD_ANIM && st) {
                st->anim_tick++;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_update_dialog(hwnd, st);
            return 0;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            if (st && (HWND)lParam == st->hwndNotes) {
                const AntThemeColors *c = ant_theme_colors();
                HDC hdc = (HDC)wParam;
                SetTextColor(hdc, c->text_primary);
                SetBkColor(hdc, c->bg_window);
                return (LRESULT)ant_theme_brush_window();
            }
            break;
        }
        case WM_DRAWITEM: {
            DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
            if (!dis || !st) break;
            const AntThemeColors *c = ant_theme_colors();
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool disabled = (dis->itemState & ODS_DISABLED) != 0;
            bool hover = (st->hover_btn == dis->hwndItem);
            bool primary = (dis->CtlID == IDC_UPD_BTN_UPDATE);

            HBRUSH brF = CreateSolidBrush(c->bg_toolbar);
            FillRect(dis->hDC, &dis->rcItem, brF);
            DeleteObject(brF);

            COLORREF bg, bd, fg;
            if (primary) {
                bg = disabled ? c->btn_bg : (pressed || hover ? c->accent_hover : c->accent);
                bd = disabled ? c->btn_border : bg;
                fg = disabled ? c->text_muted : c->accent_text;
            } else {
                bg = pressed ? c->btn_pressed : (hover ? c->btn_hover : c->btn_bg);
                bd = c->btn_border;
                fg = disabled ? c->text_muted : c->text_primary;
            }

            ant_gfx_round_rect(dis->hDC, dis->rcItem, 6.0f * st->scale, bg, bd, 1.0f);

            wchar_t txt[64] = {0};
            GetWindowTextW(dis->hwndItem, txt, 64);
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, fg);
            HGDIOBJ of = SelectObject(dis->hDC, primary ? g_app.hFontBold : g_app.hFontUI);
            DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, of);
            return TRUE;
        }
        case WM_APP_UPDATE_CHECK_DONE: {
            AntUpdateCheckResult *res = (AntUpdateCheckResult *)lParam;
            if (!res) return 0;
            if (st && st->mode == UPD_UI_CHECKING) {
                if (res->error != ANT_UPD_OK) {
                    st->mode = UPD_UI_ERROR;
                    ant_updater_format_error(res->error, res->http_status, res->win_error, st->error_msg, 512);
                } else if (res->has_update) {
                    st->info = res->info;
                    st->mode = UPD_UI_AVAILABLE;
                } else {
                    st->info = res->info;
                    st->mode = UPD_UI_UPTODATE;
                }
                sync_controls_for_mode(st);
            }
            free(res);
            return 0;
        }
        case WM_APP_UPDATE_DL_PROGRESS: {
            AntUpdateProgress *p = (AntUpdateProgress *)lParam;
            if (p && st && st->dl_active) {
                st->dl_bytes = p->downloaded;
                st->dl_total = p->total;
                st->dl_speed_bps = p->speed_bps;
                if (p->phase == ANT_UPD_PHASE_VERIFYING && st->mode != UPD_UI_VERIFYING) {
                    st->mode = UPD_UI_VERIFYING;
                    sync_controls_for_mode(st);
                } else {
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            free(p);
            return 0;
        }
        case WM_APP_UPDATE_DL_DONE: {
            AntUpdateDownloadResult *res = (AntUpdateDownloadResult *)lParam;
            if (!res) return 0;
            if (st) {
                st->dl_active = false;
                if (res->error == ANT_UPD_OK) {
                    /* Warn user if active downloads are running */
                    int active_cnt = 0;
                    ant_app_get_global_stats(NULL, &active_cnt, NULL);
                    if (active_cnt > 0) {
                        wchar_t q[512];
                        swprintf(q, 512, ant_tr(STR_UPD_CONFIRM_ACTIVE_MSG), active_cnt);
                        if (MessageBoxW(hwnd, q, ant_tr(STR_UPD_CONFIRM_ACTIVE_TITLE),
                                        MB_YESNO | MB_ICONQUESTION) != IDYES) {
                            st->mode = UPD_UI_AVAILABLE;
                            sync_controls_for_mode(st);
                            free(res);
                            return 0;
                        }
                    }

                    DWORD launch_err = 0;
                    wchar_t cur_gui[MAX_PATH] = {0};
                    GetModuleFileNameW(NULL, cur_gui, MAX_PATH);
                    if (ant_updater_launch_apply_ex(res->staged_path, cur_gui,
                                                    res->staged_cli_path, NULL, true, &launch_err)) {
                        st->apply_launched = true;
                        st->done = true;
                        DestroyWindow(hwnd);
                    } else {
                        st->mode = UPD_UI_ERROR;
                        swprintf(st->error_msg, 512, ant_tr(STR_UPD_ERR_LAUNCH), (unsigned long)launch_err);
                        sync_controls_for_mode(st);
                    }
                } else if (res->error == ANT_UPD_ERR_CANCELLED) {
                    st->mode = UPD_UI_AVAILABLE;
                    sync_controls_for_mode(st);
                } else {
                    st->mode = UPD_UI_ERROR;
                    ant_updater_format_error(res->error, res->http_status, res->win_error, st->error_msg, 512);
                    sync_controls_for_mode(st);
                }
            }
            free(res);
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            if (id == IDC_UPD_BTN_BROWSER) {
                const wchar_t *url = st->info.html_url[0] ? st->info.html_url : ANT_BRAND_RELEASES_PAGE;
                ShellExecuteW(hwnd, L"open", url, NULL, NULL, SW_SHOWNORMAL);
            } else if (id == IDC_UPD_BTN_SKIP) {
                if (st->info.tag_name[0]) {
                    ant_wstrcpy(g_app.skip_update_version, 64, st->info.tag_name);
                    ant_app_save_settings();
                }
                st->done = true;
                DestroyWindow(hwnd);
            } else if (id == IDC_UPD_BTN_UPDATE) {
                if (st->mode == UPD_UI_AVAILABLE) {
                    start_download(st);
                } else if (st->mode == UPD_UI_ERROR) {
                    if (st->info.tag_name[0] && st->info.asset_url[0]) {
                        start_download(st);
                    } else {
                        start_check(st);
                    }
                } else if (st->mode == UPD_UI_UPTODATE) {
                    st->done = true;
                    DestroyWindow(hwnd);
                }
            } else if (id == IDC_UPD_BTN_LATER || id == IDCANCEL) {
                if (st->dl_active) {
                    ant_updater_ctrl_cancel(&st->dl_ctrl);
                } else {
                    st->done = true;
                    DestroyWindow(hwnd);
                }
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                if (st->dl_active) {
                    ant_updater_ctrl_cancel(&st->dl_ctrl);
                }
                st->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UPD_ANIM);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool show_update_dialog_internal(HWND hwndParent, UpdUiMode initial_mode, const AntReleaseInfo *info) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = update_dlg_wndproc;
        wc.hInstance = g_app.hInstance;
        wc.hIcon = g_app.hIconBig;
        wc.hIconSm = g_app.hIconSmall;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_UPDATE_DLG_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    UpdateDlgState st;
    memset(&st, 0, sizeof(st));
    ant_updater_ctrl_init(&st.dl_ctrl);
    st.mode = initial_mode;
    if (info) st.info = *info;

    HDC screenDC = GetDC(NULL);
    int dpi = screenDC ? GetDeviceCaps(screenDC, LOGPIXELSY) : 96;
    if (screenDC) ReleaseDC(NULL, screenDC);
    if (dpi < 96) dpi = 96;
    st.scale = (float)dpi / 96.0f;

    int client_w = spx(st.scale, 540.0f);
    int client_h = spx(st.scale, 408.0f);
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
    HWND hwndDlg = CreateWindowExW(ex_style, ANT_UPDATE_DLG_CLASS, ant_tr(STR_UPD_TITLE),
                                   style, x, y, dlg_w, dlg_h,
                                   hwndParent, NULL, g_app.hInstance, &st);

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

    /* Guarantee download worker exits before stack-allocated state is destroyed */
    if (st.hDlThread) {
        ant_updater_ctrl_cancel(&st.dl_ctrl);
        WaitForSingleObject(st.hDlThread, INFINITE);
        CloseHandle(st.hDlThread);
        st.hDlThread = NULL;
    }
    ant_updater_ctrl_destroy(&st.dl_ctrl);

    if (hwndParent) {
        EnableWindow(hwndParent, TRUE);
        if (!st.apply_launched && IsWindowVisible(hwndParent) && !IsIconic(hwndParent)) {
            SetForegroundWindow(hwndParent);
        }
    }
    return st.apply_launched;
}

bool ant_show_update_dialog_check(HWND hwndParent) {
    return show_update_dialog_internal(hwndParent, UPD_UI_CHECKING, NULL);
}

bool ant_show_update_dialog_result(HWND hwndParent, const AntReleaseInfo *info) {
    if (!info) return false;
    return show_update_dialog_internal(hwndParent, UPD_UI_AVAILABLE, info);
}
