#ifndef ANT_APP_H
#define ANT_APP_H

#include "core/task.h"

typedef struct {
    HINSTANCE hInstance;
    HWND hwndMain;
    HWND hwndBasket;
    HICON hIconBig;
    HICON hIconSmall;
    HFONT hFontUI;
    HFONT hFontBold;
    HFONT hFontSmall;
    HFONT hFontMono;

    AntTask *tasks[ANT_MAX_TASKS];
    int task_count;
    uint32_t next_task_id;
    uint32_t selected_task_id;
    AntCategory current_category;

    wchar_t last_save_dir[MAX_PATH];
    int last_thread_count;
    bool basket_visible;
    bool basket_topmost;
    bool clipboard_monitor;
    wchar_t clipboard_exts[512];
    bool show_splash;
    bool auto_check_update;
    wchar_t skip_update_version[64];
    bool exiting;
} AntApp;

extern AntApp g_app;

void ant_app_init(HINSTANCE hInst);
void ant_app_load_settings(void);
void ant_app_save_settings(void);
void ant_app_load_saved_tasks(HWND notify_hwnd);
void ant_app_shutdown(void);

AntTask *ant_app_add_task(const wchar_t *url, const wchar_t *save_dir,
                          const wchar_t *filename, int threads,
                          uint64_t speed_limit_bps, bool auto_start);
AntTask *ant_app_find_task(uint32_t id);
bool ant_app_remove_task(uint32_t id, bool delete_files);
void ant_app_start_all(void);
void ant_app_pause_all(void);
void ant_app_get_global_stats(double *out_total_bps, int *out_active_count, double *out_avg_progress);

#endif /* ANT_APP_H */
