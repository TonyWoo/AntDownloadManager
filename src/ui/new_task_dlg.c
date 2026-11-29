#include "ui/new_task_dlg.h"
#include "ui/settings_dlg.h"
#include "ui/cookie_guide_dlg.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "core/media_probe.h"
#include "util/media_detect.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_NEW_DLG_CLASS    L"AntNewTaskDialogClass"
#define WM_APP_PROBE_DONE    (WM_APP + 60)
#define TIMER_AUTO_PROBE     101
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER      0x1501
#endif

typedef enum {
    PANEL_NONE = 0,
    PANEL_PROBING,
    PANEL_SINGLE,
    PANEL_LIVE,
    PANEL_PLAYLIST,
    PANEL_ERROR
} MediaPanelMode;

typedef struct {
    AntNewTaskBatch *batch;
    wchar_t initial_url[ANT_MAX_URL];
    wchar_t last_url[ANT_MAX_URL];
    wchar_t save_dir[MAX_PATH];
    int     default_threads;

    HWND hwndUrl;
    HWND hwndProbeBtn;
    HWND hwndSupportHint;
    HWND hwndSupportToggle;
    HWND hwndDir;
    HWND hwndFile;
    HWND hwndOrigNameBtn;
    HWND hwndThreads;
    HWND hwndLimit;
    HWND hwndAuto;
    HWND hwndOk;
    HWND hwndCancel;

    /* Dynamic media preview controls */
    HWND hwndMediaStatus;
    HWND hwndQualLbl;
    HWND hwndQuality;
    HWND hwndExpandList;
    HWND hwndCookieGuide;
    HWND hwndInstallTools;
    HWND hwndLiveMaxLbl;
    HWND hwndLiveMaxMin;
    HWND hwndSelectAll;
    HWND hwndSelectNone;
    HWND hwndEntriesList;

    bool auto_start;
    bool user_edited_filename;
    bool updating_filename;
    bool show_supported_details;
    bool done;
    int  support_card_y;
    int  media_divider_y;

    MediaPanelMode       panel_mode;
    AntMediaProbeResult  probe;
    bool                 has_probe;
    LONG                 probe_gen;
    volatile LONG        probe_cancel;
    HANDLE               hProbeThread;
    bool                 populating_list;
} NewDlgState;

void ant_new_task_batch_free(AntNewTaskBatch *batch) {
    if (!batch) return;
    free(batch->items);
    batch->items = NULL;
    batch->count = 0;
    batch->accepted = false;
}

static void format_duration_hms(double secs, wchar_t *out, size_t cap) {
    if (secs <= 0.0) {
        ant_wstrcpy(out, cap, L"--:--");
        return;
    }
    uint64_t s = (uint64_t)(secs + 0.5);
    uint64_t h = s / 3600ULL;
    uint64_t m = (s % 3600ULL) / 60ULL;
    uint64_t r = s % 60ULL;
    if (h > 0) swprintf(out, cap, L"%llu:%02llu:%02llu", (unsigned long long)h, (unsigned long long)m, (unsigned long long)r);
    else swprintf(out, cap, L"%02llu:%02llu", (unsigned long long)m, (unsigned long long)r);
}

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

static int count_checked_entries(NewDlgState *st) {
    if (!st->hwndEntriesList) return 0;
    int n = ListView_GetItemCount(st->hwndEntriesList);
    int checked = 0;
    for (int i = 0; i < n; i++) {
        if (ListView_GetCheckState(st->hwndEntriesList, i)) checked++;
    }
    return checked;
}

static void update_ok_button_label(NewDlgState *st) {
    if (!st || !st->hwndOk) return;
    if (st->panel_mode == PANEL_LIVE) {
        SetWindowTextW(st->hwndOk, ant_tr(STR_NEW_BTN_RECORD_LIVE));
    } else if (st->panel_mode == PANEL_PLAYLIST) {
        int sel = count_checked_entries(st);
        wchar_t buf[64];
        swprintf(buf, 64, ant_tr(STR_NEW_BTN_DL_SELECTED_FMT), sel);
        SetWindowTextW(st->hwndOk, buf);
    } else {
        SetWindowTextW(st->hwndOk, ant_tr(STR_NEW_BTN_START));
    }
    InvalidateRect(st->hwndOk, NULL, FALSE);
}

static void set_filename_programmatic(NewDlgState *st, const wchar_t *name) {
    if (!st || !st->hwndFile) return;
    st->updating_filename = true;
    SetWindowTextW(st->hwndFile, name ? name : L"");
    st->updating_filename = false;
}

static bool is_selected_quality_audio_only(const NewDlgState *st) {
    if (!st || !st->has_probe || !st->probe.ok || st->probe.quality_count <= 0) return false;
    int qsel = (int)SendMessageW(st->hwndQuality, CB_GETCURSEL, 0, 0);
    if (qsel < 0 || qsel >= st->probe.quality_count) qsel = 0;
    return st->probe.qualities[qsel].audio_only;
}

static void build_probe_filename_for_selected_quality(const NewDlgState *st, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    if (!st || !st->has_probe || !st->probe.ok) return;

    if (st->probe.suggested_filename[0]) {
        ant_wstrcpy(out, cap, st->probe.suggested_filename);
    } else if (st->probe.title[0]) {
        ant_media_build_suggested_filename(st->probe.title, NULL, L"mp4", out, cap);
    }
    if (!out[0]) return;

    if (is_selected_quality_audio_only(st)) {
        wchar_t *dot = wcsrchr(out, L'.');
        if (dot && _wcsicmp(dot, L".mp4") == 0) {
            ant_wstrcpy(dot, cap - (size_t)(dot - out), L".m4a");
        }
    }
}

static void sync_filename_ext_for_quality(NewDlgState *st) {
    if (!st || !st->hwndFile || !st->has_probe || !st->probe.ok) return;
    if (st->panel_mode == PANEL_PLAYLIST) return;

    wchar_t cur[MAX_PATH] = {0};
    GetWindowTextW(st->hwndFile, cur, MAX_PATH);
    if (!cur[0]) {
        if (!st->user_edited_filename) {
            wchar_t sug[MAX_PATH] = {0};
            build_probe_filename_for_selected_quality(st, sug, MAX_PATH);
            if (sug[0]) set_filename_programmatic(st, sug);
        }
        return;
    }

    bool audio = is_selected_quality_audio_only(st);
    wchar_t *dot = wcsrchr(cur, L'.');
    if (dot && audio && _wcsicmp(dot, L".mp4") == 0) {
        ant_wstrcpy(dot, (size_t)(MAX_PATH - (dot - cur)), L".m4a");
        set_filename_programmatic(st, cur);
    } else if (dot && !audio && _wcsicmp(dot, L".m4a") == 0) {
        ant_wstrcpy(dot, (size_t)(MAX_PATH - (dot - cur)), L".mp4");
        set_filename_programmatic(st, cur);
    }
}

static void resolve_effective_url(const wchar_t *raw, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!raw || !raw[0]) { out[0] = L'\0'; return; }
    if (!ant_decode_download_url(raw, out, cap)) {
        ant_wstrcpy(out, cap, raw);
    }
}

static void update_filename_for_url(NewDlgState *st, const wchar_t *url) {
    if (!st || !st->hwndFile) return;
    if (!url || !url[0]) {
        if (!st->user_edited_filename) set_filename_programmatic(st, L"");
        SendMessageW(st->hwndFile, EM_SETCUEBANNER, TRUE, (LPARAM)L"");
        return;
    }

    wchar_t eff[ANT_MAX_URL];
    resolve_effective_url(url, eff, ANT_MAX_URL);

    if (ant_media_is_site_url(eff) || ant_media_is_hls_url(eff)) {
        if (!st->user_edited_filename) set_filename_programmatic(st, L"");
        SendMessageW(st->hwndFile, EM_SETCUEBANNER, TRUE, (LPARAM)ant_tr(STR_NEW_FILENAME_PLACEHOLDER_MEDIA));
    } else {
        SendMessageW(st->hwndFile, EM_SETCUEBANNER, TRUE, (LPARAM)L"");
        if (!st->user_edited_filename && ant_is_supported_url(eff)) {
            wchar_t fname[MAX_PATH] = {0};
            ant_extract_filename_from_url(eff, fname, MAX_PATH);
            set_filename_programmatic(st, fname);
        }
    }
}

static void layout_media_panel(HWND hwnd, NewDlgState *st) {
    int client_w = 576;
    int edit_x = 114;
    int edit_w = 442;

    bool show_orig_btn = (st->has_probe && st->probe.ok &&
                          st->probe.suggested_filename[0] &&
                          st->panel_mode != PANEL_PLAYLIST);
    ShowWindow(st->hwndOrigNameBtn, show_orig_btn ? SW_SHOW : SW_HIDE);
    MoveWindow(st->hwndFile, edit_x, 100, show_orig_btn ? (edit_w - 84) : edit_w, 24, TRUE);
    if (show_orig_btn) {
        MoveWindow(st->hwndOrigNameBtn, edit_x + edit_w - 76, 100, 76, 24, TRUE);
    }

    SetWindowTextW(st->hwndSupportToggle,
                   ant_tr(st->show_supported_details ? STR_NEW_SUPPORT_BTN_LESS : STR_NEW_SUPPORT_BTN_MORE));

    int cur_y = 204;
    st->support_card_y = -1;
    st->media_divider_y = -1;
    if (st->show_supported_details) {
        st->support_card_y = cur_y;
        cur_y += 164;
    }

    bool show_status       = false;
    bool show_qual         = false;
    bool show_expand       = false;
    bool show_cookie_guide = false;
    bool show_install      = false;
    bool show_live_max     = false;
    bool show_entries      = false;

    int media_top = cur_y + 10;
    if (st->panel_mode != PANEL_NONE) {
        st->media_divider_y = cur_y;
    }

    if (st->panel_mode == PANEL_PROBING) {
        show_status = true;
        cur_y = media_top + 32;
    } else if (st->panel_mode == PANEL_ERROR) {
        show_status = true;
        if (st->has_probe) {
            AntMediaErrorCode ec = st->probe.err_code;
            if (ec == ANT_MERR_NEED_TOOL) {
                show_install = true;
                SetWindowTextW(st->hwndInstallTools, ant_tr(STR_NEW_BTN_INSTALL_TOOLS));
            } else if (ec == ANT_MERR_NEED_LOGIN || ec == ANT_MERR_NEED_VERIFY ||
                       ec == ANT_MERR_COOKIE_BROWSER_FAIL) {
                show_cookie_guide = true;
                show_install = true;
                SetWindowTextW(st->hwndCookieGuide, ant_tr(STR_NEW_BTN_COOKIE_GUIDE));
                SetWindowTextW(st->hwndInstallTools, ant_tr(STR_NEW_BTN_PROXY_SETTINGS));
            } else if (ec == ANT_MERR_GEO) {
                show_install = true;
                SetWindowTextW(st->hwndInstallTools, ant_tr(STR_NEW_BTN_CONFIG_MEDIA));
            }
        }
        cur_y = media_top + ((show_cookie_guide || show_install) ? 78 : 44);
    } else if (st->panel_mode == PANEL_SINGLE) {
        show_status = true;
        show_qual = true;
        show_expand = (st->has_probe && st->probe.has_playlist_ref);
        cur_y = media_top + 64;
    } else if (st->panel_mode == PANEL_LIVE) {
        show_status = true;
        show_qual = (st->has_probe && st->probe.quality_count > 0);
        show_live_max = true;
        cur_y = media_top + 64;
    } else if (st->panel_mode == PANEL_PLAYLIST) {
        show_status = true;
        show_qual = true;
        show_entries = true;
        cur_y = media_top + 232;
    }

    int ok_y = cur_y + 6;
    int client_h = ok_y + 30 + 14;

    DWORD st_style = (DWORD)GetWindowLongPtrW(st->hwndMediaStatus, GWL_STYLE);
    if (st->panel_mode == PANEL_ERROR) {
        st_style &= ~(DWORD)SS_ENDELLIPSIS;
        SetWindowLongPtrW(st->hwndMediaStatus, GWL_STYLE, (LONG_PTR)st_style);
        MoveWindow(st->hwndMediaStatus, 20, media_top, 536, 36, TRUE);
    } else {
        st_style |= SS_ENDELLIPSIS;
        SetWindowLongPtrW(st->hwndMediaStatus, GWL_STYLE, (LONG_PTR)st_style);
        MoveWindow(st->hwndMediaStatus, 20, media_top, 536, 20, TRUE);
    }

    ShowWindow(st->hwndMediaStatus,  show_status ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndQualLbl,      show_qual ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndQuality,      show_qual ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndExpandList,   show_expand ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndCookieGuide,  show_cookie_guide ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndInstallTools, show_install ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndLiveMaxLbl,   show_live_max ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndLiveMaxMin,   show_live_max ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndSelectAll,    show_entries ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndSelectNone,   show_entries ? SW_SHOW : SW_HIDE);
    ShowWindow(st->hwndEntriesList,  show_entries ? SW_SHOW : SW_HIDE);

    /* Position quality combobox nicely depending on mode */
    if (st->panel_mode == PANEL_PLAYLIST) {
        SetWindowTextW(st->hwndQualLbl, ant_tr(STR_NEW_LBL_BATCH_QUALITY));
        MoveWindow(st->hwndSelectAll,   20, media_top + 28, 66, 24, TRUE);
        MoveWindow(st->hwndSelectNone,  92, media_top + 28, 66, 24, TRUE);
        MoveWindow(st->hwndQualLbl,    276, media_top + 31, 80, 20, TRUE);
        MoveWindow(st->hwndQuality,    360, media_top + 28, 196, 200, TRUE);
        MoveWindow(st->hwndEntriesList, 20, media_top + 60, 536, 162, TRUE);
    } else if (st->panel_mode == PANEL_LIVE) {
        SetWindowTextW(st->hwndQualLbl, ant_tr(STR_NEW_LBL_QUALITY));
        if (show_qual) {
            MoveWindow(st->hwndQualLbl,    10, media_top + 31, 96, 20, TRUE);
            MoveWindow(st->hwndQuality,   114, media_top + 28, 194, 200, TRUE);
            MoveWindow(st->hwndLiveMaxLbl, 314, media_top + 31, 174, 20, TRUE);
            MoveWindow(st->hwndLiveMaxMin, 492, media_top + 28, 64, 24, TRUE);
        } else {
            MoveWindow(st->hwndLiveMaxLbl, 114, media_top + 31, 210, 20, TRUE);
            MoveWindow(st->hwndLiveMaxMin, 328, media_top + 28, 80, 24, TRUE);
        }
    } else {
        SetWindowTextW(st->hwndQualLbl, ant_tr(STR_NEW_LBL_QUALITY));
        MoveWindow(st->hwndQualLbl, 10, media_top + 31, 96, 20, TRUE);
        MoveWindow(st->hwndQuality, 114, media_top + 28, show_expand ? 296 : edit_w, 220, TRUE);
        if (show_expand) {
            MoveWindow(st->hwndExpandList, 416, media_top + 28, 140, 24, TRUE);
        }
    }

    if (show_cookie_guide) {
        MoveWindow(st->hwndCookieGuide, 114, media_top + 42, 196, 26, TRUE);
        if (show_install) {
            MoveWindow(st->hwndInstallTools, 318, media_top + 42, 156, 26, TRUE);
        }
    } else if (show_install) {
        MoveWindow(st->hwndInstallTools, 114, media_top + 42, 196, 26, TRUE);
    }

    int ok_w = (st->panel_mode == PANEL_LIVE || st->panel_mode == PANEL_PLAYLIST) ? 132 : 98;
    MoveWindow(st->hwndOk, client_w - 20 - 86 - 10 - ok_w, ok_y, ok_w, 30, TRUE);
    MoveWindow(st->hwndCancel, client_w - 20 - 86, ok_y, 86, 30, TRUE);

    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
    DWORD exstyle = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    RECT wr = { 0, 0, client_w, client_h };
    AdjustWindowRectEx(&wr, style, FALSE, exstyle);
    RECT cur;
    GetWindowRect(hwnd, &cur);
    SetWindowPos(hwnd, NULL, cur.left, cur.top, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    update_ok_button_label(st);
    InvalidateRect(hwnd, NULL, TRUE);
}

typedef struct {
    HWND    hwnd;
    LONG    gen;
    wchar_t url[ANT_MAX_URL];
    bool    expand_playlist;
    volatile LONG *cancel_ptr;
} ProbeThreadArgs;

static unsigned __stdcall probe_thread_proc(void *param) {
    ProbeThreadArgs *a = (ProbeThreadArgs *)param;
    AntMediaProbeResult *res = (AntMediaProbeResult *)calloc(1, sizeof(AntMediaProbeResult));
    if (res) {
        ant_media_probe(a->url, a->expand_playlist, a->cancel_ptr, res);
    }
    if (!PostMessageW(a->hwnd, WM_APP_PROBE_DONE, (WPARAM)a->gen, (LPARAM)res)) {
        if (res) {
            ant_media_probe_free(res);
            free(res);
        }
    }
    free(a);
    return 0;
}

static void cancel_active_probe(NewDlgState *st) {
    InterlockedExchange(&st->probe_cancel, 1);
    if (st->hProbeThread) {
        WaitForSingleObject(st->hProbeThread, 4000);
        CloseHandle(st->hProbeThread);
        st->hProbeThread = NULL;
    }
}

static void start_async_probe(HWND hwnd, NewDlgState *st, const wchar_t *url, bool expand_playlist) {
    wchar_t eff[ANT_MAX_URL];
    resolve_effective_url(url, eff, ANT_MAX_URL);
    if (!eff[0] || !ant_is_http_url(eff)) return;

    cancel_active_probe(st);
    InterlockedExchange(&st->probe_cancel, 0);
    st->probe_gen++;

    st->panel_mode = PANEL_PROBING;
    SetWindowTextW(st->hwndMediaStatus, ant_tr(STR_NEW_PROBING));
    layout_media_panel(hwnd, st);

    ProbeThreadArgs *args = (ProbeThreadArgs *)calloc(1, sizeof(ProbeThreadArgs));
    if (!args) return;
    args->hwnd = hwnd;
    args->gen = st->probe_gen;
    ant_wstrcpy(args->url, ANT_MAX_URL, eff);
    args->expand_playlist = expand_playlist;
    args->cancel_ptr = &st->probe_cancel;

    uintptr_t h = _beginthreadex(NULL, 0, probe_thread_proc, args, 0, NULL);
    if (h) {
        st->hProbeThread = (HANDLE)h;
    } else {
        free(args);
    }
}

static void populate_probe_result(HWND hwnd, NewDlgState *st, AntMediaProbeResult *res) {
    if (st->has_probe) {
        ant_media_probe_free(&st->probe);
    }
    st->probe = *res;
    st->has_probe = true;
    /* Ownership of res->entries moved to st->probe */
    res->entries = NULL;
    res->entry_count = 0;

    if (!st->probe.ok) {
        if (st->probe.err_code == ANT_MERR_CANCELLED) {
            st->panel_mode = PANEL_NONE;
        } else {
            st->panel_mode = PANEL_ERROR;
            SetWindowTextW(st->hwndMediaStatus, st->probe.err_msg[0] ? st->probe.err_msg : L"Probe failed");
        }
        layout_media_panel(hwnd, st);
        return;
    }

    if (st->probe.kind == ANT_PROBE_DIRECT && !st->probe.is_live) {
        EnableWindow(st->hwndFile, TRUE);
        wchar_t cur_fn[MAX_PATH] = {0};
        GetWindowTextW(st->hwndFile, cur_fn, MAX_PATH);
        if (st->probe.suggested_filename[0] && (!st->user_edited_filename || !cur_fn[0])) {
            set_filename_programmatic(st, st->probe.suggested_filename);
        }
        if (st->probe.direct_size > 0) {
            wchar_t sz[32], info_txt[160];
            ant_format_bytes(st->probe.direct_size, sz, 32);
            swprintf(info_txt, 160, L"%ls  ·  %ls", st->probe.suggested_filename, sz);
            SetWindowTextW(st->hwndMediaStatus, info_txt);
            st->panel_mode = PANEL_PROBING; /* compact single status line */
        } else {
            st->panel_mode = PANEL_NONE;
        }
        layout_media_panel(hwnd, st);
        return;
    }

    /* Playlist / Multi-video / Bilibili multi-P */
    if (st->probe.kind == ANT_PROBE_PLAYLIST && st->probe.entry_count > 0) {
        st->panel_mode = PANEL_PLAYLIST;
        EnableWindow(st->hwndFile, FALSE);
        set_filename_programmatic(st, ant_tr(STR_NEW_FILENAME_PLAYLIST_HINT));
        wchar_t hdr[320];
        swprintf(hdr, 320, L"[%ls] %ls (%d)",
                 st->probe.site_name[0] ? st->probe.site_name : L"Playlist",
                 st->probe.title[0] ? st->probe.title : L"Playlist",
                 st->probe.entry_count);
        SetWindowTextW(st->hwndMediaStatus, hdr);

        SendMessageW(st->hwndQuality, CB_RESETCONTENT, 0, 0);
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_NEW_QUAL_BEST));
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)L"2160p (4K)");
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)L"1080p");
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)L"720p");
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)L"480p");
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)ant_tr(STR_NEW_QUAL_AUDIO_ONLY));
        SendMessageW(st->hwndQuality, CB_SETCURSEL, 0, 0);

        st->populating_list = true;
        ListView_DeleteAllItems(st->hwndEntriesList);
        for (int i = 0; i < st->probe.entry_count; i++) {
            const AntProbeEntry *e = &st->probe.entries[i];
            wchar_t idx_s[16], dur_s[32];
            swprintf(idx_s, 16, L"%u", e->index);
            format_duration_hms(e->duration_secs, dur_s, 32);

            LVITEMW lvi;
            memset(&lvi, 0, sizeof(lvi));
            lvi.mask = LVIF_TEXT;
            lvi.iItem = i;
            lvi.pszText = idx_s;
            ListView_InsertItem(st->hwndEntriesList, &lvi);
            ListView_SetItemText(st->hwndEntriesList, i, 1, (LPWSTR)e->title);
            ListView_SetItemText(st->hwndEntriesList, i, 2, dur_s);
            ListView_SetCheckState(st->hwndEntriesList, i, TRUE);
        }
        st->populating_list = false;
        layout_media_panel(hwnd, st);
        return;
    }

    /* Live stream (yt-dlp live, HLS without ENDLIST, or radio stream) */
    if (st->probe.is_live) {
        st->panel_mode = PANEL_LIVE;
        EnableWindow(st->hwndFile, TRUE);
        SetWindowTextW(st->hwndMediaStatus, ant_tr(STR_NEW_LIVE_BANNER));
        SendMessageW(st->hwndQuality, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < st->probe.quality_count; i++) {
            wchar_t item[128];
            swprintf(item, 128, L"%ls  ·  %ls", st->probe.qualities[i].label, ant_tr(STR_TL_LIVE_STREAM));
            SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)item);
        }
        if (st->probe.quality_count > 0) SendMessageW(st->hwndQuality, CB_SETCURSEL, 0, 0);
        wchar_t cur_fn[MAX_PATH] = {0};
        GetWindowTextW(st->hwndFile, cur_fn, MAX_PATH);
        if (!st->user_edited_filename || !cur_fn[0]) {
            wchar_t sug[MAX_PATH] = {0};
            build_probe_filename_for_selected_quality(st, sug, MAX_PATH);
            if (sug[0]) set_filename_programmatic(st, sug);
        }
        layout_media_panel(hwnd, st);
        return;
    }

    /* Single Video / HLS VOD */
    st->panel_mode = PANEL_SINGLE;
    EnableWindow(st->hwndFile, TRUE);
    wchar_t dur_s[32], info_line[340];
    format_duration_hms(st->probe.duration_secs, dur_s, 32);
    if (st->probe.duration_secs > 0.0) {
        swprintf(info_line, 340, L"[%ls] %ls  (%ls)",
                 st->probe.site_name[0] ? st->probe.site_name : L"Media",
                 st->probe.title[0] ? st->probe.title : st->probe.suggested_filename,
                 dur_s);
    } else {
        swprintf(info_line, 340, L"[%ls] %ls",
                 st->probe.site_name[0] ? st->probe.site_name : L"Media",
                 st->probe.title[0] ? st->probe.title : st->probe.suggested_filename);
    }
    SetWindowTextW(st->hwndMediaStatus, info_line);

    SendMessageW(st->hwndQuality, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < st->probe.quality_count; i++) {
        const AntProbeQuality *q = &st->probe.qualities[i];
        wchar_t item[160];
        if (q->est_bytes > 0) {
            wchar_t sz[32];
            ant_format_bytes(q->est_bytes, sz, 32);
            swprintf(item, 160, (ant_i18n_get_lang() == ANT_LANG_EN_US) ? L"%ls  ·  ~%ls" : L"%ls  ·  约 %ls",
                     q->label, sz);
        } else {
            ant_wstrcpy(item, 160, q->label);
        }
        SendMessageW(st->hwndQuality, CB_ADDSTRING, 0, (LPARAM)item);
    }
    if (st->probe.quality_count > 0) SendMessageW(st->hwndQuality, CB_SETCURSEL, 0, 0);

    wchar_t cur_fn[MAX_PATH] = {0};
    GetWindowTextW(st->hwndFile, cur_fn, MAX_PATH);
    if (!st->user_edited_filename || !cur_fn[0]) {
        wchar_t sug[MAX_PATH] = {0};
        build_probe_filename_for_selected_quality(st, sug, MAX_PATH);
        if (sug[0]) set_filename_programmatic(st, sug);
    }

    if (st->probe.has_playlist_ref) {
        if (st->probe.part_index > 0 && st->probe.part_total > 1) {
            wchar_t ptxt[64];
            swprintf(ptxt, 64, ant_tr(STR_NEW_PART_INFO_FMT), st->probe.part_index, st->probe.part_total);
            SetWindowTextW(st->hwndExpandList, ptxt);
        } else {
            SetWindowTextW(st->hwndExpandList, ant_tr(STR_NEW_BTN_EXPAND_LIST));
        }
    }

    layout_media_panel(hwnd, st);
}

static void accept_dialog(HWND hwnd, NewDlgState *st) {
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
        return;
    }
    if (dir[0] == L'\0') {
        MessageBoxW(hwnd, ant_tr(STR_NEW_ERR_INVALID_DIR), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
        SetFocus(st->hwndDir);
        return;
    }

    int sel_thr = (int)SendMessageW(st->hwndThreads, CB_GETCURSEL, 0, 0);
    int threads = (sel_thr >= 0 && sel_thr < ANT_MAX_THREADS) ? (sel_thr + 1) : ANT_DEFAULT_THREADS;
    uint64_t speed_limit = _wcstoui64(lim_txt, NULL, 10) * 1024ULL;

    /* Batch playlist / multi-P submission */
    if (st->panel_mode == PANEL_PLAYLIST && st->has_probe && st->probe.entry_count > 0) {
        int checked = count_checked_entries(st);
        if (checked <= 0) {
            MessageBoxW(hwnd, ant_tr(STR_NEW_ERR_NO_ENTRY_SEL), ant_tr(STR_HINT_TITLE), MB_ICONWARNING);
            return;
        }
        int qsel = (int)SendMessageW(st->hwndQuality, CB_GETCURSEL, 0, 0);
        const wchar_t *batch_fmt = L"bv*+ba/b";
        bool batch_audio = false;
        if (qsel == 1) batch_fmt = L"bv*[height<=2160]+ba/b[height<=2160]/bv*+ba/b";
        else if (qsel == 2) batch_fmt = L"bv*[height<=1080]+ba/b[height<=1080]/bv*+ba/b";
        else if (qsel == 3) batch_fmt = L"bv*[height<=720]+ba/b[height<=720]/bv*+ba/b";
        else if (qsel == 4) batch_fmt = L"bv*[height<=480]+ba/b[height<=480]/bv*+ba/b";
        else if (qsel == 5) { batch_fmt = L"ba/b"; batch_audio = true; }

        st->batch->items = (AntMediaTaskSpec *)calloc((size_t)checked, sizeof(AntMediaTaskSpec));
        if (!st->batch->items) return;
        int out_n = 0;
        int total_rows = ListView_GetItemCount(st->hwndEntriesList);
        for (int i = 0; i < total_rows && i < st->probe.entry_count && out_n < checked; i++) {
            if (!ListView_GetCheckState(st->hwndEntriesList, i)) continue;
            const AntProbeEntry *e = &st->probe.entries[i];
            AntMediaTaskSpec *sp = &st->batch->items[out_n++];
            ant_wstrcpy(sp->url, ANT_MAX_URL, e->url[0] ? e->url : url);
            ant_wstrcpy(sp->save_dir, MAX_PATH, dir);
            wchar_t clean_fn[200];
            ant_media_build_suggested_filename(e->title, NULL, batch_audio ? L"m4a" : L"mp4", clean_fn, 200);
            swprintf(sp->filename, MAX_PATH, L"%02u_%ls", e->index, clean_fn);
            sp->threads = threads;
            sp->speed_limit_bps = speed_limit;
            sp->auto_start = st->auto_start;
            sp->force_protocol = ANT_PROTO_YTDLP;
            ant_wstrcpy(sp->format_selector, 128, batch_fmt);
            sp->audio_only = batch_audio;
            if (wcscmp(sp->url, url) == 0 || wcscmp(sp->url, st->probe.canonical_url) == 0) {
                sp->playlist_item = e->index;
            }
        }
        st->batch->count = out_n;
        st->batch->accepted = (out_n > 0);
        st->done = true;
        DestroyWindow(hwnd);
        return;
    }

    /* Single task submission (Direct / eD2k / HLS / yt-dlp / Live) */
    st->batch->items = (AntMediaTaskSpec *)calloc(1, sizeof(AntMediaTaskSpec));
    if (!st->batch->items) return;
    AntMediaTaskSpec *sp = &st->batch->items[0];
    wchar_t eff_url[ANT_MAX_URL];
    resolve_effective_url(url, eff_url, ANT_MAX_URL);
    ant_wstrcpy(sp->url, ANT_MAX_URL, (st->has_probe && st->probe.canonical_url[0]) ? st->probe.canonical_url : eff_url);
    ant_wstrcpy(sp->save_dir, MAX_PATH, dir);
    if (fname[0]) {
        ant_wstrcpy(sp->filename, MAX_PATH, fname);
    } else if (st->has_probe && st->probe.ok) {
        build_probe_filename_for_selected_quality(st, sp->filename, MAX_PATH);
    }
    sp->threads = threads;
    sp->speed_limit_bps = speed_limit;
    sp->auto_start = st->auto_start;

    if (st->has_probe && st->probe.ok) {
        sp->force_protocol = st->probe.protocol;
        sp->is_live = st->probe.is_live;
        if (st->probe.info_json_path[0] && !st->probe.is_live) {
            ant_wstrcpy(sp->info_json_path, MAX_PATH, st->probe.info_json_path);
        }
        if (st->probe.is_live) {
            wchar_t min_txt[32] = {0};
            GetWindowTextW(st->hwndLiveMaxMin, min_txt, 32);
            unsigned long mins = wcstoul(min_txt, NULL, 10);
            sp->record_max_secs = (uint32_t)(mins * 60UL);
        }
        if (st->probe.quality_count > 0) {
            int qsel = (int)SendMessageW(st->hwndQuality, CB_GETCURSEL, 0, 0);
            if (qsel < 0 || qsel >= st->probe.quality_count) qsel = 0;
            const AntProbeQuality *q = &st->probe.qualities[qsel];
            ant_wstrcpy(sp->format_selector, 128, q->format_selector);
            sp->audio_only = q->audio_only;
            ant_wstrcpy(sp->hls_variant_url, ANT_MAX_URL, q->hls_uri);
            ant_wstrcpy(sp->hls_audio_url, ANT_MAX_URL, q->hls_audio_uri);
            sp->est_total_size = q->est_bytes;
            if (q->audio_only && sp->filename[0]) {
                wchar_t *dot = wcsrchr(sp->filename, L'.');
                if (dot && _wcsicmp(dot, L".mp4") == 0) {
                    ant_wstrcpy(dot, (size_t)(MAX_PATH - (dot - sp->filename)), L".m4a");
                }
            }
        }
    }

    st->batch->count = 1;
    st->batch->accepted = true;
    st->done = true;
    DestroyWindow(hwnd);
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
            bool dark = ant_theme_is_dark();
            const AntThemeColors *c = ant_theme_colors();
            int y = 14;
            int lbl_w = 96;
            int edit_x = 114;
            int edit_w = 442;
            DWORD edit_ex = dark ? 0 : WS_EX_CLIENTEDGE;
            DWORD edit_st = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (dark ? WS_BORDER : 0);

            #define ADD_LABEL(text, yy) do { \
                HWND hl = CreateWindowExW(0, L"STATIC", (text), WS_CHILD | WS_VISIBLE | SS_RIGHT, \
                                          10, (yy) + 3, lbl_w, 20, hwnd, NULL, hi, NULL); \
                SendMessageW(hl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE); \
            } while (0)

            ADD_LABEL(ant_tr(STR_NEW_LBL_URL), y);
            st->hwndUrl = CreateWindowExW(edit_ex, L"EDIT", st->initial_url, edit_st,
                                          edit_x, y, edit_w - 72, 24, hwnd, (HMENU)IDC_NEW_URL, hi, NULL);
            SendMessageW(st->hwndUrl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            SendMessageW(st->hwndUrl, EM_SETCUEBANNER, TRUE, (LPARAM)ant_tr(STR_NEW_URL_PLACEHOLDER));

            st->hwndProbeBtn = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_PROBE),
                                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                               edit_x + edit_w - 64, y, 64, 24,
                                               hwnd, (HMENU)IDC_NEW_BTN_PROBE, hi, NULL);
            SendMessageW(st->hwndProbeBtn, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndSupportHint = CreateWindowExW(0, L"STATIC", ant_tr(STR_NEW_SUPPORT_SUMMARY),
                                                  WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS,
                                                  edit_x, 43, edit_w - 72, 18,
                                                  hwnd, (HMENU)IDC_NEW_SUPPORT_HINT, hi, NULL);
            SendMessageW(st->hwndSupportHint, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndSupportToggle = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_SUPPORT_BTN_MORE),
                                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                                    edit_x + edit_w - 64, 40, 64, 20,
                                                    hwnd, (HMENU)IDC_NEW_SUPPORT_TOGGLE, hi, NULL);
            SendMessageW(st->hwndSupportToggle, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            y = 66;
            ADD_LABEL(ant_tr(STR_NEW_LBL_DIR), y);
            st->hwndDir = CreateWindowExW(edit_ex, L"EDIT", st->save_dir, edit_st,
                                          edit_x, y, edit_w - 84, 24, hwnd, (HMENU)IDC_NEW_DIR, hi, NULL);
            SendMessageW(st->hwndDir, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            HWND hBrowse = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_BROWSE),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           edit_x + edit_w - 76, y, 76, 24, hwnd, (HMENU)IDC_NEW_BROWSE, hi, NULL);
            SendMessageW(hBrowse, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y = 100;
            ADD_LABEL(ant_tr(STR_NEW_LBL_FILENAME), y);
            st->hwndFile = CreateWindowExW(edit_ex, L"EDIT", L"", edit_st,
                                           edit_x, y, edit_w, 24, hwnd, (HMENU)IDC_NEW_FILENAME, hi, NULL);
            SendMessageW(st->hwndFile, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            st->hwndOrigNameBtn = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_USE_ORIG_NAME),
                                                  WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                  edit_x + edit_w - 76, y, 76, 24,
                                                  hwnd, (HMENU)IDC_NEW_BTN_ORIG_NAME, hi, NULL);
            SendMessageW(st->hwndOrigNameBtn, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            ant_wstrcpy(st->last_url, ANT_MAX_URL, st->initial_url);
            update_filename_for_url(st, st->initial_url);

            y = 134;
            ADD_LABEL(ant_tr(STR_NEW_LBL_THREADS), y);
            st->hwndThreads = CreateWindowExW(0, L"COMBOBOX", NULL,
                                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                              edit_x, y, 114, 260, hwnd, (HMENU)IDC_NEW_THREADS, hi, NULL);
            SendMessageW(st->hwndThreads, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            for (int i = 1; i <= ANT_MAX_THREADS; i++) {
                wchar_t tb[32];
                swprintf(tb, 32, ant_tr(i == 1 ? STR_NEW_THREAD_ITEM_SINGULAR : STR_NEW_THREAD_ITEM_PLURAL), i);
                SendMessageW(st->hwndThreads, CB_ADDSTRING, 0, (LPARAM)tb);
            }
            int def_idx = st->default_threads - 1;
            if (def_idx < 0 || def_idx >= ANT_MAX_THREADS) def_idx = ANT_DEFAULT_THREADS - 1;
            SendMessageW(st->hwndThreads, CB_SETCURSEL, (WPARAM)def_idx, 0);

            HWND hLimLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_NEW_LBL_LIMIT),
                                           WS_CHILD | WS_VISIBLE | SS_RIGHT,
                                           edit_x + 124, y + 3, 186, 20, hwnd, NULL, hi, NULL);
            SendMessageW(hLimLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndLimit = CreateWindowExW(edit_ex, L"EDIT", L"0", edit_st | ES_NUMBER,
                                            edit_x + 316, y, 126, 24, hwnd, (HMENU)IDC_NEW_LIMIT, hi, NULL);
            SendMessageW(st->hwndLimit, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            y = 168;
            st->auto_start = true;
            st->hwndAuto = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_CHK_AUTOSTART),
                                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                           edit_x, y, 360, 24, hwnd, (HMENU)IDC_NEW_AUTOSTART, hi, NULL);
            SendMessageW(st->hwndAuto, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            /* Dynamic Media Preview Controls (initially hidden) */
            st->hwndMediaStatus = CreateWindowExW(0, L"STATIC", L"",
                                                  WS_CHILD | SS_ENDELLIPSIS,
                                                  20, 220, 516, 20, hwnd, (HMENU)IDC_NEW_MEDIA_STATUS, hi, NULL);
            SendMessageW(st->hwndMediaStatus, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);

            st->hwndQualLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_NEW_LBL_QUALITY),
                                              WS_CHILD | SS_RIGHT,
                                              10, 251, 96, 20, hwnd, NULL, hi, NULL);
            SendMessageW(st->hwndQualLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndQuality = CreateWindowExW(0, L"COMBOBOX", NULL,
                                              WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                              114, 248, 300, 220, hwnd, (HMENU)IDC_NEW_QUALITY, hi, NULL);
            SendMessageW(st->hwndQuality, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndExpandList = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_EXPAND_LIST),
                                                 WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                 396, 248, 140, 24, hwnd, (HMENU)IDC_NEW_EXPAND_LIST, hi, NULL);
            SendMessageW(st->hwndExpandList, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndCookieGuide = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_COOKIE_GUIDE),
                                                  WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                  114, 260, 196, 26, hwnd, (HMENU)IDC_NEW_COOKIE_GUIDE, hi, NULL);
            SendMessageW(st->hwndCookieGuide, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);

            st->hwndInstallTools = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_INSTALL_TOOLS),
                                                   WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                   318, 260, 156, 26, hwnd, (HMENU)IDC_NEW_OPEN_SETTINGS, hi, NULL);
            SendMessageW(st->hwndInstallTools, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);

            st->hwndLiveMaxLbl = CreateWindowExW(0, L"STATIC", ant_tr(STR_NEW_LIVE_MAX_MIN),
                                                 WS_CHILD | SS_RIGHT,
                                                 294, 251, 174, 20, hwnd, NULL, hi, NULL);
            SendMessageW(st->hwndLiveMaxLbl, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndLiveMaxMin = CreateWindowExW(edit_ex, L"EDIT", L"0",
                                                 WS_CHILD | WS_TABSTOP | ES_NUMBER | (dark ? WS_BORDER : 0),
                                                 472, 248, 64, 24, hwnd, (HMENU)IDC_NEW_LIVE_MAX_MIN, hi, NULL);
            SendMessageW(st->hwndLiveMaxMin, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            st->hwndSelectAll = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_SELECT_ALL),
                                                WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                20, 248, 66, 24, hwnd, (HMENU)IDC_NEW_SELECT_ALL, hi, NULL);
            st->hwndSelectNone = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_SELECT_NONE),
                                                 WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
                                                 92, 248, 66, 24, hwnd, (HMENU)IDC_NEW_SELECT_NONE, hi, NULL);
            SendMessageW(st->hwndSelectAll, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);
            SendMessageW(st->hwndSelectNone, WM_SETFONT, (WPARAM)g_app.hFontSmall, TRUE);

            st->hwndEntriesList = CreateWindowExW(dark ? 0 : WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                                  WS_CHILD | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | (dark ? WS_BORDER : 0),
                                                  20, 280, 516, 162, hwnd, (HMENU)IDC_NEW_ENTRIES_LIST, hi, NULL);
            SendMessageW(st->hwndEntriesList, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);
            ListView_SetExtendedListViewStyle(st->hwndEntriesList,
                                              LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(st->hwndEntriesList, c->bg_surface);
            ListView_SetTextBkColor(st->hwndEntriesList, c->bg_surface);
            ListView_SetTextColor(st->hwndEntriesList, c->text_primary);

            LVCOLUMNW col;
            memset(&col, 0, sizeof(col));
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
            col.fmt = LVCFMT_LEFT;
            col.cx = 58;
            col.pszText = L"#";
            ListView_InsertColumn(st->hwndEntriesList, 0, &col);
            col.cx = 368;
            col.pszText = (ant_i18n_get_lang() == ANT_LANG_EN_US) ? L"Title" : L"标题";
            ListView_InsertColumn(st->hwndEntriesList, 1, &col);
            col.fmt = LVCFMT_RIGHT;
            col.cx = 68;
            col.pszText = (ant_i18n_get_lang() == ANT_LANG_EN_US) ? L"Duration" : L"时长";
            ListView_InsertColumn(st->hwndEntriesList, 2, &col);

            st->hwndOk = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_START),
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         342, 220, 98, 30, hwnd, (HMENU)IDOK, hi, NULL);
            st->hwndCancel = CreateWindowExW(0, L"BUTTON", ant_tr(STR_NEW_BTN_CANCEL),
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             450, 220, 86, 30, hwnd, (HMENU)IDCANCEL, hi, NULL);
            SendMessageW(st->hwndOk, WM_SETFONT, (WPARAM)g_app.hFontBold, TRUE);
            SendMessageW(st->hwndCancel, WM_SETFONT, (WPARAM)g_app.hFontUI, TRUE);

            #undef ADD_LABEL

            layout_media_panel(hwnd, st);
            SetFocus(st->hwndUrl);
            SendMessageW(st->hwndUrl, EM_SETSEL, 0, -1);

            if (st->initial_url[0]) {
                wchar_t eff[ANT_MAX_URL];
                resolve_effective_url(st->initial_url, eff, ANT_MAX_URL);
                if (ant_media_is_monitorable_url(eff)) {
                    start_async_probe(hwnd, st, eff, false);
                }
            }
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
            if (st) {
                const AntThemeColors *c = ant_theme_colors();
                bool dark = ant_theme_is_dark();
                RECT rc;
                GetClientRect(hwnd, &rc);
                int w = rc.right - rc.left;

                if (st->show_supported_details && st->support_card_y >= 0) {
                    int cy = st->support_card_y;
                    RECT card = { 20, cy, w - 20, cy + 156 };
                    ant_gfx_round_rect(hdc, card, dark ? 7.0f : 5.0f, c->bg_surface, c->border, 1.0f);

                    SetBkMode(hdc, TRANSPARENT);
                    HGDIOBJ of = SelectObject(hdc, g_app.hFontBold);
                    SetTextColor(hdc, c->text_primary);
                    RECT r_title = { 32, cy + 8, w - 32, cy + 28 };
                    DrawTextW(hdc, ant_tr(STR_NEW_SUPPORT_CARD_TITLE), -1, &r_title,
                              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

                    SelectObject(hdc, g_app.hFontSmall);
                    SetTextColor(hdc, c->text_secondary);
                    static const AntStrId lines[4] = {
                        STR_NEW_SUPPORT_LINE_HTTP,
                        STR_NEW_SUPPORT_LINE_VIDEO,
                        STR_NEW_SUPPORT_LINE_HLS,
                        STR_NEW_SUPPORT_LINE_ED2K
                    };
                    int ly = cy + 31;
                    for (int i = 0; i < 4; i++) {
                        const wchar_t *txt = ant_tr(lines[i]);
                        RECT r_calc = { 32, ly, w - 32, ly + 40 };
                        int th = DrawTextW(hdc, txt, -1, &r_calc,
                                           DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
                        RECT r_line = { 32, ly, w - 32, ly + th };
                        DrawTextW(hdc, txt, -1, &r_line,
                                  DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
                        ly += (th > 0 ? th : 16) + 5;
                    }
                    SelectObject(hdc, of);
                }

                if (st->panel_mode != PANEL_NONE && st->media_divider_y >= 0) {
                    ant_gfx_draw_line(hdc, 20.0f, (float)st->media_divider_y,
                                      (float)(w - 20), (float)st->media_divider_y, c->border, 1.0f);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            const AntThemeColors *c = ant_theme_colors();
            HDC hdc = (HDC)wParam;
            HWND hCtl = (HWND)lParam;
            COLORREF fg = c->text_primary;
            if (st && hCtl == st->hwndSupportHint) {
                fg = c->text_secondary;
            } else if (st && hCtl == st->hwndMediaStatus) {
                if (st->panel_mode == PANEL_LIVE) fg = RGB(230, 57, 70);
                else if (st->panel_mode == PANEL_ERROR) fg = c->status_error;
                else if (st->panel_mode == PANEL_PROBING) fg = c->accent;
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
            if (st && dis->CtlID == IDC_NEW_AUTOSTART) {
                wchar_t txt[128] = {0};
                GetWindowTextW(dis->hwndItem, txt, 128);
                ant_gfx_draw_checkbox(dis->hDC, dis->rcItem, txt, st->auto_start, false, g_app.hFontUI);
                return TRUE;
            }
            const AntThemeColors *c = ant_theme_colors();
            bool dark = ant_theme_is_dark();
            bool pressed = (dis->itemState & ODS_SELECTED) != 0;
            bool guide_vis = (st && IsWindowVisible(st->hwndCookieGuide) != FALSE);
            bool primary = (dis->CtlID == IDOK ||
                            dis->CtlID == IDC_NEW_COOKIE_GUIDE ||
                            (dis->CtlID == IDC_NEW_OPEN_SETTINGS && !guide_vis));
            bool is_live_ok = (st && dis->CtlID == IDOK && st->panel_mode == PANEL_LIVE);

            COLORREF bg = is_live_ok ? (pressed ? RGB(195, 40, 52) : RGB(224, 52, 65))
                                     : (primary ? (pressed ? c->accent_hover : c->accent)
                                                : (pressed ? c->btn_pressed : c->btn_bg));
            COLORREF bd = (primary || is_live_ok) ? bg : c->btn_border;
            COLORREF fg = is_live_ok ? RGB(255, 255, 255)
                                     : (primary ? c->accent_text : c->text_primary);

            ant_draw_round_rect(dis->hDC, dis->rcItem, dark ? 5 : 3, bg, bd, 1);
            wchar_t txt[64] = {0};
            GetWindowTextW(dis->hwndItem, txt, 64);
            SetBkMode(dis->hDC, TRANSPARENT);
            HFONT uf = primary ? g_app.hFontBold : g_app.hFontUI;
            if (dis->CtlID == IDC_NEW_SELECT_ALL || dis->CtlID == IDC_NEW_SELECT_NONE ||
                dis->CtlID == IDC_NEW_EXPAND_LIST || dis->CtlID == IDC_NEW_SUPPORT_TOGGLE ||
                dis->CtlID == IDC_NEW_BTN_ORIG_NAME) {
                uf = g_app.hFontSmall;
            }
            HGDIOBJ of = SelectObject(dis->hDC, uf);
            SetTextColor(dis->hDC, fg);
            DrawTextW(dis->hDC, txt, -1, &dis->rcItem, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, of);
            return TRUE;
        }
        case WM_NOTIFY: {
            NMHDR *nm = (NMHDR *)lParam;
            if (st && !st->populating_list && nm && nm->idFrom == IDC_NEW_ENTRIES_LIST &&
                nm->code == LVN_ITEMCHANGED) {
                update_ok_button_label(st);
            }
            break;
        }
        case WM_TIMER:
            if (st && wParam == TIMER_AUTO_PROBE) {
                KillTimer(hwnd, TIMER_AUTO_PROBE);
                wchar_t url[ANT_MAX_URL] = {0}, eff[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                resolve_effective_url(url, eff, ANT_MAX_URL);
                if (ant_media_is_monitorable_url(eff)) {
                    start_async_probe(hwnd, st, eff, false);
                }
            }
            return 0;
        case WM_APP_PROBE_DONE: {
            AntMediaProbeResult *res = (AntMediaProbeResult *)lParam;
            if (!st || (LONG)wParam != st->probe_gen) {
                if (res) { ant_media_probe_free(res); free(res); }
                return 0;
            }
            if (st->hProbeThread) {
                WaitForSingleObject(st->hProbeThread, 1000);
                CloseHandle(st->hProbeThread);
                st->hProbeThread = NULL;
            }
            if (res) {
                populate_probe_result(hwnd, st, res);
                free(res);
            }
            return 0;
        }
        case WM_COMMAND: {
            if (!st) break;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == IDC_NEW_URL && code == EN_CHANGE) {
                wchar_t url[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                if (wcscmp(url, st->last_url) != 0) {
                    ant_wstrcpy(st->last_url, ANT_MAX_URL, url);
                    st->user_edited_filename = false;
                    EnableWindow(st->hwndFile, TRUE);
                    if (st->has_probe) {
                        ant_media_probe_free(&st->probe);
                        memset(&st->probe, 0, sizeof(st->probe));
                        st->has_probe = false;
                    }
                    if (st->panel_mode != PANEL_NONE) {
                        st->panel_mode = PANEL_NONE;
                        layout_media_panel(hwnd, st);
                    }
                }
                update_filename_for_url(st, url);
                wchar_t eff[ANT_MAX_URL];
                resolve_effective_url(url, eff, ANT_MAX_URL);
                if (ant_media_is_monitorable_url(eff)) {
                    SetTimer(hwnd, TIMER_AUTO_PROBE, 250, NULL);
                } else {
                    KillTimer(hwnd, TIMER_AUTO_PROBE);
                }
            } else if (id == IDC_NEW_FILENAME && code == EN_CHANGE) {
                if (!st->updating_filename) {
                    wchar_t cur_fn[MAX_PATH] = {0};
                    GetWindowTextW(st->hwndFile, cur_fn, MAX_PATH);
                    if (cur_fn[0] == L'\0') {
                        st->user_edited_filename = false;
                    } else if (GetFocus() == st->hwndFile) {
                        st->user_edited_filename = true;
                    }
                }
            } else if (id == IDC_NEW_BTN_ORIG_NAME) {
                wchar_t sug[MAX_PATH] = {0};
                build_probe_filename_for_selected_quality(st, sug, MAX_PATH);
                if (sug[0]) {
                    set_filename_programmatic(st, sug);
                    st->user_edited_filename = false;
                    SetFocus(st->hwndFile);
                    SendMessageW(st->hwndFile, EM_SETSEL, 0, -1);
                }
            } else if (id == IDC_NEW_QUALITY && code == CBN_SELCHANGE) {
                sync_filename_ext_for_quality(st);
            } else if (id == IDC_NEW_SUPPORT_TOGGLE) {
                st->show_supported_details = !st->show_supported_details;
                layout_media_panel(hwnd, st);
            } else if (id == IDC_NEW_BTN_PROBE) {
                wchar_t url[ANT_MAX_URL] = {0}, eff[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                resolve_effective_url(url, eff, ANT_MAX_URL);
                if (ant_is_http_url(eff)) {
                    start_async_probe(hwnd, st, eff, false);
                }
            } else if (id == IDC_NEW_EXPAND_LIST) {
                if (st->has_probe && st->probe.playlist_url[0]) {
                    start_async_probe(hwnd, st, st->probe.playlist_url, true);
                }
            } else if (id == IDC_NEW_COOKIE_GUIDE) {
                wchar_t url[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                if (ant_show_cookie_guide_dialog(hwnd, url) && ant_is_http_url(url)) {
                    start_async_probe(hwnd, st, url, false);
                }
            } else if (id == IDC_NEW_OPEN_SETTINGS) {
                ant_show_settings_dialog_tab(hwnd, 1);
                wchar_t url[ANT_MAX_URL] = {0};
                GetWindowTextW(st->hwndUrl, url, ANT_MAX_URL);
                if (ant_is_http_url(url)) start_async_probe(hwnd, st, url, false);
            } else if (id == IDC_NEW_SELECT_ALL || id == IDC_NEW_SELECT_NONE) {
                BOOL chk = (id == IDC_NEW_SELECT_ALL) ? TRUE : FALSE;
                st->populating_list = true;
                int n = ListView_GetItemCount(st->hwndEntriesList);
                for (int i = 0; i < n; i++) ListView_SetCheckState(st->hwndEntriesList, i, chk);
                st->populating_list = false;
                update_ok_button_label(st);
            } else if (id == IDC_NEW_AUTOSTART) {
                st->auto_start = !st->auto_start;
                InvalidateRect(st->hwndAuto, NULL, FALSE);
            } else if (id == IDC_NEW_BROWSE) {
                wchar_t dir[MAX_PATH] = {0};
                GetWindowTextW(st->hwndDir, dir, MAX_PATH);
                if (browse_folder(hwnd, dir, MAX_PATH)) SetWindowTextW(st->hwndDir, dir);
            } else if (id == IDOK) {
                accept_dialog(hwnd, st);
            } else if (id == IDCANCEL) {
                cancel_active_probe(st);
                st->batch->accepted = false;
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) {
                cancel_active_probe(st);
                st->batch->accepted = false;
                st->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_show_new_task_dialog_batch(HWND hwndParent, const wchar_t *prefill_url,
                                    bool from_clipboard, AntNewTaskBatch *out_batch) {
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

    memset(out_batch, 0, sizeof(*out_batch));

    NewDlgState st;
    memset(&st, 0, sizeof(st));
    st.batch = out_batch;
    ant_wstrcpy(st.save_dir, MAX_PATH, g_app.last_save_dir);
    st.default_threads = g_app.last_thread_count > 0 ? g_app.last_thread_count : ANT_DEFAULT_THREADS;
    st.auto_start = true;

    if (prefill_url && ant_is_supported_url(prefill_url)) ant_wstrcpy(st.initial_url, ANT_MAX_URL, prefill_url);
    else read_clipboard_url(st.initial_url, ANT_MAX_URL);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    DWORD ex_style = WS_EX_DLGMODALFRAME;
    bool parent_usable = hwndParent && IsWindow(hwndParent) && IsWindowVisible(hwndParent) && !IsIconic(hwndParent);
    HWND owner = parent_usable ? hwndParent : NULL;
    if (from_clipboard && !parent_usable) {
        ex_style |= WS_EX_TOPMOST;
    }

    RECT wr = { 0, 0, 576, 254 };
    AdjustWindowRectEx(&wr, style, FALSE, ex_style);
    int w = wr.right - wr.left;
    int h = wr.bottom - wr.top;

    RECT pr;
    if (parent_usable) GetWindowRect(hwndParent, &pr);
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &pr, 0);
    int x = pr.left + ((pr.right - pr.left) - w) / 2;
    int y = pr.top + ((pr.bottom - pr.top) - h) / 2;
    if (y < 40) y = 40;

    if (parent_usable) EnableWindow(hwndParent, FALSE);

    const wchar_t *title = from_clipboard ? ant_tr(STR_NEW_TITLE_CLIPBOARD) : ant_tr(STR_NEW_TITLE);
    HWND hDlg = CreateWindowExW(ex_style, ANT_NEW_DLG_CLASS, title,
                                style | WS_VISIBLE,
                                x, y, w, h, owner, NULL, g_app.hInstance, &st);
    if (!hDlg) {
        if (parent_usable) EnableWindow(hwndParent, TRUE);
        return false;
    }
    if (from_clipboard && !parent_usable) {
        SetForegroundWindow(hDlg);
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

    cancel_active_probe(&st);
    if (st.has_probe) ant_media_probe_free(&st.probe);

    if (parent_usable) {
        EnableWindow(hwndParent, TRUE);
        SetForegroundWindow(hwndParent);
    }
    return out_batch->accepted;
}

bool ant_show_new_task_dialog_ex(HWND hwndParent, const wchar_t *prefill_url, bool from_clipboard, AntNewTaskParams *out) {
    memset(out, 0, sizeof(*out));
    AntNewTaskBatch batch;
    bool ok = ant_show_new_task_dialog_batch(hwndParent, prefill_url, from_clipboard, &batch);
    if (ok && batch.count > 0) {
        ant_wstrcpy(out->url, ANT_MAX_URL, batch.items[0].url);
        ant_wstrcpy(out->save_dir, MAX_PATH, batch.items[0].save_dir);
        ant_wstrcpy(out->filename, MAX_PATH, batch.items[0].filename);
        out->thread_count = batch.items[0].threads;
        out->speed_limit_bps = batch.items[0].speed_limit_bps;
        out->auto_start = batch.items[0].auto_start;
        out->accepted = true;
    }
    ant_new_task_batch_free(&batch);
    return ok;
}

bool ant_show_new_task_dialog(HWND hwndParent, const wchar_t *prefill_url, AntNewTaskParams *out) {
    return ant_show_new_task_dialog_ex(hwndParent, prefill_url, false, out);
}
