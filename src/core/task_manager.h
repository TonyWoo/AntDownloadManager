#ifndef ANT_TASK_MANAGER_H
#define ANT_TASK_MANAGER_H

#include "core/task.h"
#include "core/sidecar.h"
#include "util/i18n.h"

typedef struct {
    wchar_t          save_dir[MAX_PATH];
    int              default_threads;
    bool             basket_visible;
    bool             basket_topmost;
    bool             clipboard_monitor;
    bool             clipboard_monitor_media;
    wchar_t          clipboard_exts[512];
    AntSidecarConfig media_cfg;
    bool             show_splash;
    bool             auto_check_update;
    wchar_t          skip_update_version[64];
    AntLang          lang;
} AntSettings;

typedef struct {
    wchar_t       url[ANT_MAX_URL];
    wchar_t       save_dir[MAX_PATH];
    wchar_t       filename[MAX_PATH];
    int           threads;
    uint64_t      speed_limit_bps;
    bool          auto_start;

    /* Optional media / HLS / yt-dlp / live recording fields */
    AntProtocolId force_protocol;
    wchar_t       format_selector[128];
    bool          audio_only;
    wchar_t       hls_variant_url[ANT_MAX_URL];
    wchar_t       hls_audio_url[ANT_MAX_URL];
    uint32_t      playlist_item;
    bool          is_live;
    uint32_t      record_max_secs;
    uint64_t      est_total_size;
    wchar_t       info_json_path[MAX_PATH];
} AntMediaTaskSpec;

typedef struct {
    bool          ok;
    AntProtocolId protocol;
    wchar_t       url[ANT_MAX_URL];
    wchar_t       final_url[ANT_MAX_URL];
    wchar_t       filename[MAX_PATH];
    uint64_t      total_size;
    bool          has_size;
    bool          supports_range;
    DWORD         http_status;
    char          etag[128];
    char          last_modified[64];
    wchar_t       content_hash_hex[65];
    wchar_t       error_msg[256];
} AntUrlProbeInfo;

typedef struct {
    double total_bps;
    int    total_count;
    int    active_count;
    int    downloading_count;
    int    paused_count;
    int    completed_count;
    int    error_count;
    double avg_progress;
} AntGlobalStats;

typedef void (*AntTmChangeCallback)(void *ctx, uint32_t task_id);

typedef struct {
    CRITICAL_SECTION    lock;
    AntTask            *tasks[ANT_MAX_TASKS];
    int                 task_count;
    uint32_t            next_task_id;
    HWND                notify_hwnd;
    AntTmChangeCallback on_change;
    void               *on_change_ctx;
    bool                persist_tasks;
    bool                initialized;
    AntSettings         settings;
} AntTaskManager;

/* Lifecycle */
bool ant_tm_init(AntTaskManager *mgr, HWND notify_hwnd, bool persist_tasks);
void ant_tm_set_notify_hwnd(AntTaskManager *mgr, HWND notify_hwnd);
void ant_tm_set_change_callback(AntTaskManager *mgr, AntTmChangeCallback cb, void *ctx);
void ant_tm_load_saved_tasks(AntTaskManager *mgr);
void ant_tm_save_tasks(AntTaskManager *mgr);
void ant_tm_shutdown(AntTaskManager *mgr);

/* Settings persistence (settings.ini) */
void ant_tm_load_settings(AntSettings *out);
void ant_tm_save_settings(const AntSettings *settings);
void ant_tm_get_settings(AntTaskManager *mgr, AntSettings *out);
void ant_tm_set_settings(AntTaskManager *mgr, const AntSettings *settings, bool persist);

/* Task CRUD & lifecycle (thread-safe; never holds mgr->lock during blocking waits) */
bool ant_tm_add_task(AntTaskManager *mgr,
                     const wchar_t *url,
                     const wchar_t *save_dir,
                     const wchar_t *filename,
                     int threads,
                     uint64_t speed_limit_bps,
                     bool auto_start,
                     AntTaskSnapshot *out_snap);
bool ant_tm_add_media_task(AntTaskManager *mgr,
                           const AntMediaTaskSpec *spec,
                           AntTaskSnapshot *out_snap);

bool ant_tm_start_task(AntTaskManager *mgr, uint32_t id);
bool ant_tm_pause_task(AntTaskManager *mgr, uint32_t id);
bool ant_tm_stop_and_save_task(AntTaskManager *mgr, uint32_t id);
bool ant_tm_restart_task(AntTaskManager *mgr, uint32_t id);
bool ant_tm_remove_task(AntTaskManager *mgr, uint32_t id, bool delete_files);
int  ant_tm_start_all(AntTaskManager *mgr);
int  ant_tm_pause_all(AntTaskManager *mgr);

/* Lock-safe read helpers (copies snapshots/logs under mgr->lock) */
bool ant_tm_snapshot_task(AntTaskManager *mgr, uint32_t id, AntTaskSnapshot *out_snap);
int  ant_tm_snapshot_list(AntTaskManager *mgr, AntCategory cat_filter,
                          AntTaskSnapshot *out_snaps, int max_out);
bool ant_tm_copy_task_logs(AntTaskManager *mgr, uint32_t id,
                           AntLogEntry *out_logs, int max_out,
                           int thread_filter, int *out_count);
uint64_t ant_tm_task_latest_log_seq(AntTaskManager *mgr, uint32_t id);
bool ant_tm_clear_task_logs(AntTaskManager *mgr, uint32_t id);
uint32_t ant_tm_first_task_id(AntTaskManager *mgr);
void ant_tm_get_global_stats(AntTaskManager *mgr, AntGlobalStats *out);

/* URL probe (no task added to manager) */
bool ant_tm_probe_url(const wchar_t *url, AntUrlProbeInfo *out);

#endif /* ANT_TASK_MANAGER_H */
