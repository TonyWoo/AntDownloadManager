#include "app.h"
#include "core/engine.h"
#include "core/storage.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include "resource.h"

AntApp g_app;

static void get_app_settings_path(wchar_t *out, size_t cap) {
    wchar_t dir[MAX_PATH];
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    swprintf(out, cap, L"%ls\\settings.ini", dir);
}

void ant_app_load_settings(void) {
    wchar_t ini[MAX_PATH];
    get_app_settings_path(ini, MAX_PATH);

    wchar_t def_dir[MAX_PATH];
    ant_storage_get_default_download_dir(def_dir, MAX_PATH);
    GetPrivateProfileStringW(L"General", L"SaveDir", def_dir, g_app.last_save_dir, MAX_PATH, ini);
    if (g_app.last_save_dir[0] == L'\0') {
        ant_wstrcpy(g_app.last_save_dir, MAX_PATH, def_dir);
    }

    int threads = (int)GetPrivateProfileIntW(L"General", L"Threads", ANT_DEFAULT_THREADS, ini);
    if (threads < 1) threads = 1;
    if (threads > ANT_MAX_THREADS) threads = ANT_MAX_THREADS;
    g_app.last_thread_count = threads;

    g_app.basket_visible = GetPrivateProfileIntW(L"UI", L"BasketVisible", 1, ini) != 0;
    g_app.basket_topmost = GetPrivateProfileIntW(L"UI", L"BasketTopmost", 1, ini) != 0;
    g_app.show_splash = GetPrivateProfileIntW(L"UI", L"ShowSplash", 1, ini) != 0;

    wchar_t lang_buf[32];
    GetPrivateProfileStringW(L"UI", L"Language", L"__ANT_AUTO__", lang_buf, 32, ini);
    AntLang parsed_lang = ANT_LANG_ZH_CN;
    if (wcscmp(lang_buf, L"__ANT_AUTO__") != 0 && ant_i18n_parse_code(lang_buf, &parsed_lang)) {
        ant_i18n_set_lang(parsed_lang);
    } else {
        ant_i18n_init();
    }

    g_app.clipboard_monitor = GetPrivateProfileIntW(L"Clipboard", L"Enabled", 1, ini) != 0;
    g_app.clipboard_monitor_media = GetPrivateProfileIntW(L"Clipboard", L"MonitorMediaUrls", 1, ini) != 0;
    /* Sentinel detects whether key was ever stored (allowing intentional empty list) */
    wchar_t buf[512];
    GetPrivateProfileStringW(L"Clipboard", L"Extensions", L"__ANT_DEFAULT__", buf, 512, ini);
    if (wcscmp(buf, L"__ANT_DEFAULT__") == 0) {
        ant_wstrcpy(g_app.clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);
    } else {
        ant_wstrcpy(g_app.clipboard_exts, 512, buf);
    }

    memset(&g_app.media_cfg, 0, sizeof(g_app.media_cfg));
    GetPrivateProfileStringW(L"Media", L"YtDlpPath", L"", g_app.media_cfg.custom_paths[ANT_TOOL_YTDLP], MAX_PATH, ini);
    GetPrivateProfileStringW(L"Media", L"FfmpegPath", L"", g_app.media_cfg.custom_paths[ANT_TOOL_FFMPEG], MAX_PATH, ini);
    GetPrivateProfileStringW(L"Media", L"DenoPath", L"", g_app.media_cfg.custom_paths[ANT_TOOL_DENO], MAX_PATH, ini);
    int pmode = (int)GetPrivateProfileIntW(L"Media", L"ProxyMode", 0, ini);
    if (pmode < 0 || pmode > 2) pmode = 0;
    g_app.media_cfg.proxy_mode = (AntProxyMode)pmode;
    GetPrivateProfileStringW(L"Media", L"ProxyUrl", L"", g_app.media_cfg.proxy_url, 256, ini);
    int cmode = (int)GetPrivateProfileIntW(L"Media", L"CookieMode", 0, ini);
    if (cmode < 0 || cmode > 4) cmode = 0;
    g_app.media_cfg.cookie_mode = (AntCookieMode)cmode;
    GetPrivateProfileStringW(L"Media", L"CookieFile", L"", g_app.media_cfg.cookie_file, MAX_PATH, ini);
    ant_sidecar_configure(&g_app.media_cfg);
}

void ant_app_save_settings(void) {
    wchar_t ini[MAX_PATH];
    get_app_settings_path(ini, MAX_PATH);

    wchar_t num[32];
    WritePrivateProfileStringW(L"General", L"SaveDir", g_app.last_save_dir, ini);
    swprintf(num, 32, L"%d", g_app.last_thread_count);
    WritePrivateProfileStringW(L"General", L"Threads", num, ini);

    WritePrivateProfileStringW(L"UI", L"BasketVisible", g_app.basket_visible ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"BasketTopmost", g_app.basket_topmost ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"ShowSplash", g_app.show_splash ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"Language", ant_i18n_lang_code(ant_i18n_get_lang()), ini);

    WritePrivateProfileStringW(L"Clipboard", L"Enabled", g_app.clipboard_monitor ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Clipboard", L"MonitorMediaUrls", g_app.clipboard_monitor_media ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Clipboard", L"Extensions", g_app.clipboard_exts, ini);

    WritePrivateProfileStringW(L"Media", L"YtDlpPath", g_app.media_cfg.custom_paths[ANT_TOOL_YTDLP], ini);
    WritePrivateProfileStringW(L"Media", L"FfmpegPath", g_app.media_cfg.custom_paths[ANT_TOOL_FFMPEG], ini);
    WritePrivateProfileStringW(L"Media", L"DenoPath", g_app.media_cfg.custom_paths[ANT_TOOL_DENO], ini);
    swprintf(num, 32, L"%d", (int)g_app.media_cfg.proxy_mode);
    WritePrivateProfileStringW(L"Media", L"ProxyMode", num, ini);
    WritePrivateProfileStringW(L"Media", L"ProxyUrl", g_app.media_cfg.proxy_url, ini);
    swprintf(num, 32, L"%d", (int)g_app.media_cfg.cookie_mode);
    WritePrivateProfileStringW(L"Media", L"CookieMode", num, ini);
    WritePrivateProfileStringW(L"Media", L"CookieFile", g_app.media_cfg.cookie_file, ini);
    ant_sidecar_configure(&g_app.media_cfg);
}

void ant_app_init(HINSTANCE hInst) {
    memset(&g_app, 0, sizeof(g_app));
    g_app.hInstance = hInst;
    g_app.next_task_id = 1;
    g_app.last_thread_count = ANT_DEFAULT_THREADS;
    g_app.basket_visible = true;
    g_app.basket_topmost = true;
    g_app.clipboard_monitor = true;
    g_app.clipboard_monitor_media = true;
    g_app.show_splash = true;
    g_app.current_category = CAT_ALL;
    ant_wstrcpy(g_app.clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);

    ant_app_load_settings();

    int big_cx = GetSystemMetrics(SM_CXICON);
    int big_cy = GetSystemMetrics(SM_CYICON);
    int sm_cx  = GetSystemMetrics(SM_CXSMICON);
    int sm_cy  = GetSystemMetrics(SM_CYSMICON);
    if (big_cx <= 0) big_cx = 32;
    if (big_cy <= 0) big_cy = 32;
    if (sm_cx  <= 0) sm_cx  = 16;
    if (sm_cy  <= 0) sm_cy  = 16;

    g_app.hIconBig = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, big_cx, big_cy, LR_DEFAULTCOLOR);
    g_app.hIconSmall = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, sm_cx, sm_cy, LR_DEFAULTCOLOR);

    HDC hdc = GetDC(NULL);
    int logpy = GetDeviceCaps(hdc, LOGPIXELSY);
    ReleaseDC(NULL, hdc);

    g_app.hFontUI = CreateFontW(-MulDiv(9, logpy, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    g_app.hFontBold = CreateFontW(-MulDiv(9, logpy, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    g_app.hFontSmall = CreateFontW(-MulDiv(8, logpy, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    g_app.hFontMono = CreateFontW(-MulDiv(9, logpy, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    ant_gfx_init();
    ant_theme_init();
    ant_engine_init();
}

void ant_app_load_saved_tasks(HWND notify_hwnd) {
    g_app.task_count = ant_storage_load_task_list(g_app.tasks, ANT_MAX_TASKS, notify_hwnd, &g_app.next_task_id);
    if (g_app.task_count > 0) {
        g_app.selected_task_id = g_app.tasks[0]->id;
    }
}

void ant_app_shutdown(void) {
    g_app.exiting = true;
    /* Gracefully save active live recordings before pausing regular downloads */
    bool any_live = false;
    for (int i = 0; i < g_app.task_count; i++) {
        if (g_app.tasks[i] && g_app.tasks[i]->status == TASK_RECORDING) {
            ant_engine_stop_and_save_task(g_app.tasks[i]);
            any_live = true;
        } else {
            ant_engine_pause_task(g_app.tasks[i]);
        }
    }
    if (any_live) {
        /* Give live recorders up to 4 seconds to finalize their container cleanly */
        for (int wait = 0; wait < 40; wait++) {
            bool still = false;
            for (int i = 0; i < g_app.task_count; i++) {
                if (g_app.tasks[i] && g_app.tasks[i]->status == TASK_RECORDING) {
                    still = true;
                    break;
                }
            }
            if (!still) break;
            Sleep(100);
        }
    }
    for (int i = 0; i < g_app.task_count; i++) {
        ant_engine_stop_and_wait(g_app.tasks[i]);
    }

    ant_storage_save_task_list(g_app.tasks, g_app.task_count);
    ant_app_save_settings();

    for (int i = 0; i < g_app.task_count; i++) {
        ant_task_destroy(g_app.tasks[i]);
        g_app.tasks[i] = NULL;
    }
    g_app.task_count = 0;

    ant_engine_shutdown();
    ant_theme_shutdown();
    ant_gfx_shutdown();

    if (g_app.hFontUI) DeleteObject(g_app.hFontUI);
    if (g_app.hFontBold) DeleteObject(g_app.hFontBold);
    if (g_app.hFontSmall) DeleteObject(g_app.hFontSmall);
    if (g_app.hFontMono) DeleteObject(g_app.hFontMono);
    if (g_app.hIconBig) DestroyIcon(g_app.hIconBig);
    if (g_app.hIconSmall) DestroyIcon(g_app.hIconSmall);
}

AntTask *ant_app_add_media_task(const AntMediaTaskSpec *spec) {
    if (!spec || g_app.task_count >= ANT_MAX_TASKS) return NULL;
    uint32_t id = g_app.next_task_id++;
    AntTask *t = ant_task_create(id, spec->url, spec->save_dir, spec->filename,
                                 spec->threads, spec->speed_limit_bps, g_app.hwndMain);
    if (!t) return NULL;

    if (spec->force_protocol != ANT_PROTO_UNKNOWN) {
        t->protocol = spec->force_protocol;
    }
    ant_wstrcpy(t->format_selector, 128, spec->format_selector);
    t->audio_only = spec->audio_only;
    ant_wstrcpy(t->hls_variant_url, ANT_MAX_URL, spec->hls_variant_url);
    ant_wstrcpy(t->hls_audio_url, ANT_MAX_URL, spec->hls_audio_url);
    t->playlist_item = spec->playlist_item;
    t->is_live = spec->is_live;
    t->record_max_secs = spec->record_max_secs;
    if (spec->est_total_size > 0 && !spec->is_live) {
        t->total_size = spec->est_total_size;
    }
    ant_wstrcpy(t->info_json_path, MAX_PATH, spec->info_json_path);

    g_app.tasks[g_app.task_count++] = t;
    g_app.selected_task_id = t->id;
    ant_wstrcpy(g_app.last_save_dir, MAX_PATH, spec->save_dir);
    g_app.last_thread_count = spec->threads;

    ant_storage_save_task_list(g_app.tasks, g_app.task_count);
    if (spec->auto_start) {
        ant_engine_start_task(t);
    }
    return t;
}

AntTask *ant_app_add_task(const wchar_t *url, const wchar_t *save_dir,
                          const wchar_t *filename, int threads,
                          uint64_t speed_limit_bps, bool auto_start) {
    AntMediaTaskSpec spec;
    memset(&spec, 0, sizeof(spec));
    ant_wstrcpy(spec.url, ANT_MAX_URL, url);
    ant_wstrcpy(spec.save_dir, MAX_PATH, save_dir);
    if (filename) ant_wstrcpy(spec.filename, MAX_PATH, filename);
    spec.threads = threads;
    spec.speed_limit_bps = speed_limit_bps;
    spec.auto_start = auto_start;
    return ant_app_add_media_task(&spec);
}

AntTask *ant_app_find_task(uint32_t id) {
    for (int i = 0; i < g_app.task_count; i++) {
        if (g_app.tasks[i] && g_app.tasks[i]->id == id) {
            return g_app.tasks[i];
        }
    }
    return NULL;
}

bool ant_app_remove_task(uint32_t id, bool delete_files) {
    int idx = -1;
    for (int i = 0; i < g_app.task_count; i++) {
        if (g_app.tasks[i] && g_app.tasks[i]->id == id) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return false;

    AntTask *t = g_app.tasks[idx];
    ant_engine_stop_and_wait(t);

    if (delete_files) {
        DeleteFileW(t->part_path);
        DeleteFileW(t->meta_path);
        DeleteFileW(t->full_path);
    } else {
        /* Always remove unfinished temp files if task is deleted? Keep completed file, remove .antpart/.antmeta */
        if (t->status != TASK_COMPLETED) {
            DeleteFileW(t->part_path);
            DeleteFileW(t->meta_path);
        }
    }

    ant_task_destroy(t);
    for (int i = idx; i < g_app.task_count - 1; i++) {
        g_app.tasks[i] = g_app.tasks[i + 1];
    }
    g_app.task_count--;
    g_app.tasks[g_app.task_count] = NULL;

    if (g_app.selected_task_id == id) {
        g_app.selected_task_id = (g_app.task_count > 0) ? g_app.tasks[0]->id : 0;
    }

    ant_storage_save_task_list(g_app.tasks, g_app.task_count);
    return true;
}

void ant_app_start_all(void) {
    for (int i = 0; i < g_app.task_count; i++) {
        AntTask *t = g_app.tasks[i];
        if (t && (t->status == TASK_PAUSED || t->status == TASK_ERROR)) {
            ant_engine_start_task(t);
        }
    }
}

void ant_app_pause_all(void) {
    for (int i = 0; i < g_app.task_count; i++) {
        ant_engine_pause_task(g_app.tasks[i]);
    }
}

void ant_app_get_global_stats(double *out_total_bps, int *out_active_count, double *out_avg_progress) {
    double total_bps = 0.0;
    int active = 0;
    uint64_t active_done = 0, active_total = 0;

    for (int i = 0; i < g_app.task_count; i++) {
        AntTask *t = g_app.tasks[i];
        if (!t) continue;
        EnterCriticalSection(&t->lock);
        if (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING || t->status == TASK_RECORDING) {
            active++;
            total_bps += ant_speed_meter_get_bps(&t->total_speed);
            active_done += ant_task_calc_downloaded_locked(t);
            active_total += t->total_size;
        }
        LeaveCriticalSection(&t->lock);
    }

    if (out_total_bps) *out_total_bps = total_bps;
    if (out_active_count) *out_active_count = active;
    if (out_avg_progress) {
        *out_avg_progress = (active_total > 0) ? ((double)active_done * 100.0 / (double)active_total) : 0.0;
    }
}
