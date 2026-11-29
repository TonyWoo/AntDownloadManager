#include "app.h"
#include "core/rpc_service.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include "resource.h"

AntApp g_app;

static void copy_settings_to_app(const AntSettings *s) {
    ant_wstrcpy(g_app.last_save_dir, MAX_PATH, s->save_dir);
    g_app.last_thread_count     = s->default_threads;
    g_app.basket_visible        = s->basket_visible;
    g_app.basket_topmost        = s->basket_topmost;
    g_app.clipboard_monitor     = s->clipboard_monitor;
    g_app.clipboard_monitor_media = s->clipboard_monitor_media;
    ant_wstrcpy(g_app.clipboard_exts, 512, s->clipboard_exts);
    g_app.media_cfg             = s->media_cfg;
    g_app.show_splash           = s->show_splash;
    g_app.auto_check_update     = s->auto_check_update;
    ant_wstrcpy(g_app.skip_update_version, 64, s->skip_update_version);
    ant_sidecar_configure(&g_app.media_cfg);
}

static void copy_app_to_settings(AntSettings *s) {
    memset(s, 0, sizeof(*s));
    ant_wstrcpy(s->save_dir, MAX_PATH, g_app.last_save_dir);
    s->default_threads         = g_app.last_thread_count;
    s->basket_visible          = g_app.basket_visible;
    s->basket_topmost          = g_app.basket_topmost;
    s->clipboard_monitor       = g_app.clipboard_monitor;
    s->clipboard_monitor_media = g_app.clipboard_monitor_media;
    ant_wstrcpy(s->clipboard_exts, 512, g_app.clipboard_exts);
    s->media_cfg               = g_app.media_cfg;
    s->show_splash             = g_app.show_splash;
    s->auto_check_update       = g_app.auto_check_update;
    ant_wstrcpy(s->skip_update_version, 64, g_app.skip_update_version);
    s->lang                    = ant_i18n_get_lang();
}

static void on_tm_changed(void *ctx, uint32_t task_id) {
    (void)ctx;
    if (g_app.hwndMain && IsWindow(g_app.hwndMain)) {
        PostMessageW(g_app.hwndMain, WM_APP_IPC_SYNC, (WPARAM)task_id, 0);
    }
}

static char *on_ipc_request(void *ctx, const char *req_json, size_t req_len) {
    AntTaskManager *tm = (AntTaskManager *)ctx;
    return ant_rpc_dispatch(tm, req_json, req_len, "gui");
}

void ant_app_load_settings(void) {
    AntSettings s;
    ant_tm_load_settings(&s);
    copy_settings_to_app(&s);
    if (g_app.tm.initialized) {
        ant_tm_set_settings(&g_app.tm, &s, false);
    }
}

void ant_app_save_settings(void) {
    AntSettings s;
    copy_app_to_settings(&s);
    if (g_app.tm.initialized) {
        ant_tm_set_settings(&g_app.tm, &s, true);
    } else {
        ant_tm_save_settings(&s);
    }
}

void ant_app_sync_settings_from_tm(void) {
    if (!g_app.tm.initialized) return;
    AntSettings s;
    ant_tm_get_settings(&g_app.tm, &s);
    copy_settings_to_app(&s);
}

void ant_app_init(HINSTANCE hInst) {
    memset(&g_app, 0, sizeof(g_app));
    g_app.hInstance = hInst;
    g_app.last_thread_count = ANT_DEFAULT_THREADS;
    g_app.basket_visible = true;
    g_app.basket_topmost = true;
    g_app.clipboard_monitor = true;
    g_app.clipboard_monitor_media = true;
    g_app.show_splash = true;
    g_app.auto_check_update = true;
    g_app.current_category = CAT_ALL;
    ant_wstrcpy(g_app.clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);

    ant_tm_init(&g_app.tm, NULL, true);
    ant_app_sync_settings_from_tm();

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
}

void ant_app_load_saved_tasks(HWND notify_hwnd) {
    ant_tm_set_notify_hwnd(&g_app.tm, notify_hwnd);
    ant_tm_load_saved_tasks(&g_app.tm);
    g_app.selected_task_id = ant_tm_first_task_id(&g_app.tm);
}

void ant_app_start_ipc(HWND notify_hwnd) {
    ant_tm_set_notify_hwnd(&g_app.tm, notify_hwnd);
    ant_tm_set_change_callback(&g_app.tm, on_tm_changed, NULL);
    if (!g_app.ipc_server) {
        g_app.ipc_server = ant_ipc_server_start(NULL, on_ipc_request, &g_app.tm);
    }
}

void ant_app_shutdown(void) {
    g_app.exiting = true;

    /* Stop IPC first so no in-flight request accesses tm during shutdown */
    if (g_app.ipc_server) {
        ant_ipc_server_stop(g_app.ipc_server);
        g_app.ipc_server = NULL;
    }

    ant_tm_set_change_callback(&g_app.tm, NULL, NULL);

    AntSettings s;
    copy_app_to_settings(&s);
    if (g_app.tm.initialized) {
        ant_tm_set_settings(&g_app.tm, &s, false);
    }
    ant_tm_shutdown(&g_app.tm);

    ant_theme_shutdown();
    ant_gfx_shutdown();

    if (g_app.hFontUI) DeleteObject(g_app.hFontUI);
    if (g_app.hFontBold) DeleteObject(g_app.hFontBold);
    if (g_app.hFontSmall) DeleteObject(g_app.hFontSmall);
    if (g_app.hFontMono) DeleteObject(g_app.hFontMono);
    if (g_app.hIconBig) DestroyIcon(g_app.hIconBig);
    if (g_app.hIconSmall) DestroyIcon(g_app.hIconSmall);
}

uint32_t ant_app_add_media_task(const AntMediaTaskSpec *spec) {
    AntTaskSnapshot snap;
    if (!ant_tm_add_media_task(&g_app.tm, spec, &snap)) {
        return 0;
    }
    g_app.selected_task_id = snap.id;
    ant_app_sync_settings_from_tm();
    return snap.id;
}

uint32_t ant_app_add_task(const wchar_t *url, const wchar_t *save_dir,
                          const wchar_t *filename, int threads,
                          uint64_t speed_limit_bps, bool auto_start) {
    AntTaskSnapshot snap;
    if (!ant_tm_add_task(&g_app.tm, url, save_dir, filename, threads,
                         speed_limit_bps, auto_start, &snap)) {
        return 0;
    }
    g_app.selected_task_id = snap.id;
    ant_app_sync_settings_from_tm();
    return snap.id;
}

bool ant_app_remove_task(uint32_t id, bool delete_files) {
    bool ok = ant_tm_remove_task(&g_app.tm, id, delete_files);
    if (ok && g_app.selected_task_id == id) {
        g_app.selected_task_id = ant_tm_first_task_id(&g_app.tm);
    }
    return ok;
}

void ant_app_start_all(void) {
    ant_tm_start_all(&g_app.tm);
}

void ant_app_pause_all(void) {
    ant_tm_pause_all(&g_app.tm);
}

void ant_app_get_global_stats(double *out_total_bps, int *out_active_count, double *out_avg_progress) {
    AntGlobalStats gs;
    ant_tm_get_global_stats(&g_app.tm, &gs);
    if (out_total_bps)    *out_total_bps = gs.total_bps;
    if (out_active_count) *out_active_count = gs.active_count;
    if (out_avg_progress) *out_avg_progress = gs.avg_progress;
}
