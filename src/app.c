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
    /* Sentinel detects whether key was ever stored (allowing intentional empty list) */
    wchar_t buf[512];
    GetPrivateProfileStringW(L"Clipboard", L"Extensions", L"__ANT_DEFAULT__", buf, 512, ini);
    if (wcscmp(buf, L"__ANT_DEFAULT__") == 0) {
        ant_wstrcpy(g_app.clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);
    } else {
        ant_wstrcpy(g_app.clipboard_exts, 512, buf);
    }

    g_app.auto_check_update = GetPrivateProfileIntW(L"Update", L"AutoCheck", 1, ini) != 0;
    GetPrivateProfileStringW(L"Update", L"SkipVersion", L"", g_app.skip_update_version, 64, ini);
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
    WritePrivateProfileStringW(L"Clipboard", L"Extensions", g_app.clipboard_exts, ini);

    WritePrivateProfileStringW(L"Update", L"AutoCheck", g_app.auto_check_update ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Update", L"SkipVersion", g_app.skip_update_version, ini);
}

void ant_app_init(HINSTANCE hInst) {
    memset(&g_app, 0, sizeof(g_app));
    g_app.hInstance = hInst;
    g_app.next_task_id = 1;
    g_app.last_thread_count = ANT_DEFAULT_THREADS;
    g_app.basket_visible = true;
    g_app.basket_topmost = true;
    g_app.clipboard_monitor = true;
    g_app.show_splash = true;
    g_app.auto_check_update = true;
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
    /* Pause all active tasks simultaneously first for instant shutdown */
    for (int i = 0; i < g_app.task_count; i++) {
        ant_engine_pause_task(g_app.tasks[i]);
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

AntTask *ant_app_add_task(const wchar_t *url, const wchar_t *save_dir,
                          const wchar_t *filename, int threads,
                          uint64_t speed_limit_bps, bool auto_start) {
    if (g_app.task_count >= ANT_MAX_TASKS) return NULL;
    uint32_t id = g_app.next_task_id++;
    AntTask *t = ant_task_create(id, url, save_dir, filename, threads, speed_limit_bps, g_app.hwndMain);
    if (!t) return NULL;

    g_app.tasks[g_app.task_count++] = t;
    g_app.selected_task_id = t->id;
    ant_wstrcpy(g_app.last_save_dir, MAX_PATH, save_dir);
    g_app.last_thread_count = threads;

    ant_storage_save_task_list(g_app.tasks, g_app.task_count);
    if (auto_start) {
        ant_engine_start_task(t);
    }
    return t;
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
        if (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING) {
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
