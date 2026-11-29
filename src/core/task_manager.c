#include "core/task_manager.h"
#include "core/engine.h"
#include "core/storage.h"
#include "core/http_client.h"
#include "util/url_parser.h"
#include "util/md4.h"

static void tm_get_settings_path(wchar_t *out, size_t cap) {
    wchar_t dir[MAX_PATH];
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    swprintf(out, cap, L"%ls\\settings.ini", dir);
}

static void tm_notify_change(AntTaskManager *mgr, uint32_t task_id) {
    if (mgr && mgr->on_change) {
        mgr->on_change(mgr->on_change_ctx, task_id);
    }
}

static AntTask *tm_find_locked(AntTaskManager *mgr, uint32_t id, int *out_idx) {
    for (int i = 0; i < mgr->task_count; i++) {
        if (mgr->tasks[i] && mgr->tasks[i]->id == id) {
            if (out_idx) *out_idx = i;
            return mgr->tasks[i];
        }
    }
    if (out_idx) *out_idx = -1;
    return NULL;
}

static bool tm_status_matches_category(AntTaskStatus st, AntCategory cat) {
    switch (cat) {
        case CAT_ALL:         return true;
        case CAT_DOWNLOADING: return (st == TASK_DOWNLOADING || st == TASK_PROBING ||
                                      st == TASK_QUEUED || st == TASK_RECORDING);
        case CAT_PAUSED:      return (st == TASK_PAUSED || st == TASK_PAUSING);
        case CAT_COMPLETED:   return (st == TASK_COMPLETED);
        case CAT_ERROR:       return (st == TASK_ERROR);
        default:              return true;
    }
}

void ant_tm_load_settings(AntSettings *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->default_threads = ANT_DEFAULT_THREADS;
    out->basket_visible = true;
    out->basket_topmost = true;
    out->clipboard_monitor = true;
    out->clipboard_monitor_media = true;
    out->show_splash = true;
    out->auto_check_update = true;
    out->skip_update_version[0] = L'\0';
    out->lang = ANT_LANG_ZH_CN;
    ant_wstrcpy(out->clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);

    wchar_t ini[MAX_PATH];
    tm_get_settings_path(ini, MAX_PATH);

    wchar_t def_dir[MAX_PATH];
    ant_storage_get_default_download_dir(def_dir, MAX_PATH);
    GetPrivateProfileStringW(L"General", L"SaveDir", def_dir, out->save_dir, MAX_PATH, ini);
    if (out->save_dir[0] == L'\0') {
        ant_wstrcpy(out->save_dir, MAX_PATH, def_dir);
    }

    int threads = (int)GetPrivateProfileIntW(L"General", L"Threads", ANT_DEFAULT_THREADS, ini);
    if (threads < 1) threads = 1;
    if (threads > ANT_MAX_THREADS) threads = ANT_MAX_THREADS;
    out->default_threads = threads;

    out->basket_visible = GetPrivateProfileIntW(L"UI", L"BasketVisible", 1, ini) != 0;
    out->basket_topmost = GetPrivateProfileIntW(L"UI", L"BasketTopmost", 1, ini) != 0;
    out->show_splash    = GetPrivateProfileIntW(L"UI", L"ShowSplash", 1, ini) != 0;

    wchar_t lang_buf[32];
    GetPrivateProfileStringW(L"UI", L"Language", L"__ANT_AUTO__", lang_buf, 32, ini);
    AntLang parsed_lang = ANT_LANG_ZH_CN;
    if (wcscmp(lang_buf, L"__ANT_AUTO__") != 0 && ant_i18n_parse_code(lang_buf, &parsed_lang)) {
        ant_i18n_set_lang(parsed_lang);
        out->lang = parsed_lang;
    } else {
        ant_i18n_init();
        out->lang = ant_i18n_get_lang();
    }

    out->clipboard_monitor = GetPrivateProfileIntW(L"Clipboard", L"Enabled", 1, ini) != 0;
    out->clipboard_monitor_media = GetPrivateProfileIntW(L"Clipboard", L"MonitorMediaUrls", 1, ini) != 0;
    wchar_t buf[512];
    GetPrivateProfileStringW(L"Clipboard", L"Extensions", L"__ANT_DEFAULT__", buf, 512, ini);
    if (wcscmp(buf, L"__ANT_DEFAULT__") == 0) {
        ant_wstrcpy(out->clipboard_exts, 512, ANT_DEFAULT_MONITOR_EXTS);
    } else {
        ant_wstrcpy(out->clipboard_exts, 512, buf);
    }

    GetPrivateProfileStringW(L"Media", L"YtDlpPath", L"", out->media_cfg.custom_paths[ANT_TOOL_YTDLP], MAX_PATH, ini);
    GetPrivateProfileStringW(L"Media", L"FfmpegPath", L"", out->media_cfg.custom_paths[ANT_TOOL_FFMPEG], MAX_PATH, ini);
    GetPrivateProfileStringW(L"Media", L"DenoPath", L"", out->media_cfg.custom_paths[ANT_TOOL_DENO], MAX_PATH, ini);
    int pmode = (int)GetPrivateProfileIntW(L"Media", L"ProxyMode", 0, ini);
    if (pmode < 0 || pmode > 2) pmode = 0;
    out->media_cfg.proxy_mode = (AntProxyMode)pmode;
    GetPrivateProfileStringW(L"Media", L"ProxyUrl", L"", out->media_cfg.proxy_url, 256, ini);
    int cmode = (int)GetPrivateProfileIntW(L"Media", L"CookieMode", 0, ini);
    if (cmode < 0 || cmode > 4) cmode = 0;
    out->media_cfg.cookie_mode = (AntCookieMode)cmode;
    GetPrivateProfileStringW(L"Media", L"CookieFile", L"", out->media_cfg.cookie_file, MAX_PATH, ini);
    ant_sidecar_configure(&out->media_cfg);

    out->auto_check_update = GetPrivateProfileIntW(L"Update", L"AutoCheck", 1, ini) != 0;
    GetPrivateProfileStringW(L"Update", L"SkipVersion", L"", out->skip_update_version, 64, ini);
}

void ant_tm_save_settings(const AntSettings *s) {
    if (!s) return;
    wchar_t ini[MAX_PATH];
    tm_get_settings_path(ini, MAX_PATH);

    wchar_t num[32];
    WritePrivateProfileStringW(L"General", L"SaveDir", s->save_dir, ini);
    swprintf(num, 32, L"%d", s->default_threads);
    WritePrivateProfileStringW(L"General", L"Threads", num, ini);

    WritePrivateProfileStringW(L"UI", L"BasketVisible", s->basket_visible ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"BasketTopmost", s->basket_topmost ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"ShowSplash", s->show_splash ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"UI", L"Language", ant_i18n_lang_code(s->lang), ini);

    WritePrivateProfileStringW(L"Clipboard", L"Enabled", s->clipboard_monitor ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Clipboard", L"MonitorMediaUrls", s->clipboard_monitor_media ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Clipboard", L"Extensions", s->clipboard_exts, ini);

    WritePrivateProfileStringW(L"Media", L"YtDlpPath", s->media_cfg.custom_paths[ANT_TOOL_YTDLP], ini);
    WritePrivateProfileStringW(L"Media", L"FfmpegPath", s->media_cfg.custom_paths[ANT_TOOL_FFMPEG], ini);
    WritePrivateProfileStringW(L"Media", L"DenoPath", s->media_cfg.custom_paths[ANT_TOOL_DENO], ini);
    swprintf(num, 32, L"%d", (int)s->media_cfg.proxy_mode);
    WritePrivateProfileStringW(L"Media", L"ProxyMode", num, ini);
    WritePrivateProfileStringW(L"Media", L"ProxyUrl", s->media_cfg.proxy_url, ini);
    swprintf(num, 32, L"%d", (int)s->media_cfg.cookie_mode);
    WritePrivateProfileStringW(L"Media", L"CookieMode", num, ini);
    WritePrivateProfileStringW(L"Media", L"CookieFile", s->media_cfg.cookie_file, ini);
    ant_sidecar_configure(&s->media_cfg);

    WritePrivateProfileStringW(L"Update", L"AutoCheck", s->auto_check_update ? L"1" : L"0", ini);
    WritePrivateProfileStringW(L"Update", L"SkipVersion", s->skip_update_version, ini);
}

bool ant_tm_init(AntTaskManager *mgr, HWND notify_hwnd, bool persist_tasks) {
    if (!mgr) return false;
    memset(mgr, 0, sizeof(*mgr));
    InitializeCriticalSection(&mgr->lock);
    mgr->next_task_id = 1;
    mgr->notify_hwnd = notify_hwnd;
    mgr->persist_tasks = persist_tasks;
    ant_tm_load_settings(&mgr->settings);
    mgr->initialized = true;
    return ant_engine_init();
}

void ant_tm_set_notify_hwnd(AntTaskManager *mgr, HWND notify_hwnd) {
    if (!mgr || !mgr->initialized) return;
    EnterCriticalSection(&mgr->lock);
    mgr->notify_hwnd = notify_hwnd;
    for (int i = 0; i < mgr->task_count; i++) {
        if (mgr->tasks[i]) {
            EnterCriticalSection(&mgr->tasks[i]->lock);
            mgr->tasks[i]->notify_hwnd = notify_hwnd;
            LeaveCriticalSection(&mgr->tasks[i]->lock);
        }
    }
    LeaveCriticalSection(&mgr->lock);
}

void ant_tm_set_change_callback(AntTaskManager *mgr, AntTmChangeCallback cb, void *ctx) {
    if (!mgr || !mgr->initialized) return;
    EnterCriticalSection(&mgr->lock);
    mgr->on_change = cb;
    mgr->on_change_ctx = ctx;
    LeaveCriticalSection(&mgr->lock);
}

void ant_tm_load_saved_tasks(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized) return;
    EnterCriticalSection(&mgr->lock);
    mgr->task_count = ant_storage_load_task_list(mgr->tasks, ANT_MAX_TASKS,
                                                 mgr->notify_hwnd, &mgr->next_task_id);
    LeaveCriticalSection(&mgr->lock);
}

void ant_tm_save_tasks(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized || !mgr->persist_tasks) return;
    EnterCriticalSection(&mgr->lock);
    ant_storage_save_task_list(mgr->tasks, mgr->task_count);
    LeaveCriticalSection(&mgr->lock);
}

void ant_tm_shutdown(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized) return;

    AntTask *local_tasks[ANT_MAX_TASKS];
    int count = 0;

    /* Gracefully save active live recordings before pausing regular downloads */
    EnterCriticalSection(&mgr->lock);
    count = mgr->task_count;
    bool any_live = false;
    for (int i = 0; i < count; i++) {
        local_tasks[i] = mgr->tasks[i];
        if (local_tasks[i] && local_tasks[i]->status == TASK_RECORDING) {
            ant_engine_stop_and_save_task(local_tasks[i]);
            any_live = true;
        } else {
            ant_engine_pause_task(local_tasks[i]);
        }
    }
    LeaveCriticalSection(&mgr->lock);

    if (any_live) {
        for (int wait = 0; wait < 40; wait++) {
            bool still = false;
            for (int i = 0; i < count; i++) {
                if (local_tasks[i] && local_tasks[i]->status == TASK_RECORDING) {
                    still = true;
                    break;
                }
            }
            if (!still) break;
            Sleep(100);
        }
    }

    /* Wait for all coordinator/worker threads outside mgr->lock */
    for (int i = 0; i < count; i++) {
        ant_engine_stop_and_wait(local_tasks[i]);
    }

    EnterCriticalSection(&mgr->lock);
    if (mgr->persist_tasks) {
        ant_storage_save_task_list(mgr->tasks, mgr->task_count);
        mgr->settings.lang = ant_i18n_get_lang();
        ant_tm_save_settings(&mgr->settings);
    }
    for (int i = 0; i < mgr->task_count; i++) {
        mgr->tasks[i] = NULL;
    }
    mgr->task_count = 0;
    mgr->initialized = false;
    LeaveCriticalSection(&mgr->lock);

    for (int i = 0; i < count; i++) {
        ant_task_destroy(local_tasks[i]);
    }

    ant_engine_shutdown();
    DeleteCriticalSection(&mgr->lock);
}

void ant_tm_get_settings(AntTaskManager *mgr, AntSettings *out) {
    if (!mgr || !mgr->initialized || !out) return;
    EnterCriticalSection(&mgr->lock);
    *out = mgr->settings;
    out->lang = ant_i18n_get_lang();
    LeaveCriticalSection(&mgr->lock);
}

void ant_tm_set_settings(AntTaskManager *mgr, const AntSettings *settings, bool persist) {
    if (!mgr || !mgr->initialized || !settings) return;
    AntSettings copy = *settings;
    if (copy.default_threads < 1) copy.default_threads = 1;
    if (copy.default_threads > ANT_MAX_THREADS) copy.default_threads = ANT_MAX_THREADS;

    EnterCriticalSection(&mgr->lock);
    mgr->settings = copy;
    ant_i18n_set_lang(copy.lang);
    ant_sidecar_configure(&copy.media_cfg);
    if (persist) {
        ant_tm_save_settings(&mgr->settings);
    }
    LeaveCriticalSection(&mgr->lock);
    tm_notify_change(mgr, 0);
}

bool ant_tm_add_media_task(AntTaskManager *mgr,
                           const AntMediaTaskSpec *spec,
                           AntTaskSnapshot *out_snap) {
    if (!mgr || !mgr->initialized || !spec || !spec->url[0]) return false;
    wchar_t eff_url[ANT_MAX_URL];
    if (!ant_decode_download_url(spec->url, eff_url, ANT_MAX_URL)) {
        ant_wstrcpy(eff_url, ANT_MAX_URL, spec->url);
    }
    if (spec->force_protocol == ANT_PROTO_UNKNOWN && !ant_protocol_is_supported_uri(eff_url)) {
        return false;
    }

    EnterCriticalSection(&mgr->lock);
    if (mgr->task_count >= ANT_MAX_TASKS) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }

    wchar_t eff_dir[MAX_PATH];
    if (spec->save_dir[0]) {
        ant_wstrcpy(eff_dir, MAX_PATH, spec->save_dir);
    } else if (mgr->settings.save_dir[0]) {
        ant_wstrcpy(eff_dir, MAX_PATH, mgr->settings.save_dir);
    } else {
        ant_storage_get_default_download_dir(eff_dir, MAX_PATH);
    }

    int eff_threads = (spec->threads > 0) ? spec->threads : mgr->settings.default_threads;
    if (eff_threads < 1) eff_threads = 1;
    if (eff_threads > ANT_MAX_THREADS) eff_threads = ANT_MAX_THREADS;

    uint32_t id = mgr->next_task_id++;
    AntTask *t = ant_task_create(id, eff_url, eff_dir,
                                 spec->filename[0] ? spec->filename : NULL,
                                 eff_threads, spec->speed_limit_bps, mgr->notify_hwnd);
    if (!t) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }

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

    mgr->tasks[mgr->task_count++] = t;
    if (mgr->persist_tasks) {
        ant_wstrcpy(mgr->settings.save_dir, MAX_PATH, eff_dir);
        mgr->settings.default_threads = eff_threads;
        ant_storage_save_task_list(mgr->tasks, mgr->task_count);
    }

    if (spec->auto_start) {
        ant_engine_start_task(t);
    }
    if (out_snap) {
        ant_task_capture_snapshot(t, out_snap);
    }
    LeaveCriticalSection(&mgr->lock);

    tm_notify_change(mgr, id);
    return true;
}

bool ant_tm_add_task(AntTaskManager *mgr,
                     const wchar_t *url,
                     const wchar_t *save_dir,
                     const wchar_t *filename,
                     int threads,
                     uint64_t speed_limit_bps,
                     bool auto_start,
                     AntTaskSnapshot *out_snap) {
    if (!url || !url[0]) return false;
    AntMediaTaskSpec spec;
    memset(&spec, 0, sizeof(spec));
    ant_wstrcpy(spec.url, ANT_MAX_URL, url);
    if (save_dir) ant_wstrcpy(spec.save_dir, MAX_PATH, save_dir);
    if (filename) ant_wstrcpy(spec.filename, MAX_PATH, filename);
    spec.threads = threads;
    spec.speed_limit_bps = speed_limit_bps;
    spec.auto_start = auto_start;
    return ant_tm_add_media_task(mgr, &spec, out_snap);
}

bool ant_tm_start_task(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool ok = false;
    if (t) {
        ok = true;
        if (t->status != TASK_DOWNLOADING && t->status != TASK_PROBING &&
            t->status != TASK_COMPLETED && t->status != TASK_RECORDING) {
            ant_engine_start_task(t);
        }
    }
    LeaveCriticalSection(&mgr->lock);
    if (ok) tm_notify_change(mgr, id);
    return ok;
}

bool ant_tm_pause_task(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool ok = (t != NULL);
    if (t) {
        ant_engine_pause_task(t);
    }
    LeaveCriticalSection(&mgr->lock);
    if (ok) tm_notify_change(mgr, id);
    return ok;
}

bool ant_tm_stop_and_save_task(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool ok = (t != NULL && t->status == TASK_RECORDING);
    if (ok) {
        ant_engine_stop_and_save_task(t);
    }
    LeaveCriticalSection(&mgr->lock);
    if (ok) tm_notify_change(mgr, id);
    return ok;
}

bool ant_tm_restart_task(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized) return false;

    /* Step 1: trigger non-blocking pause while locked */
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    if (!t) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }
    ant_engine_pause_task(t);
    LeaveCriticalSection(&mgr->lock);

    /* Step 2: wait for coordinator thread to exit without holding mgr->lock */
    wchar_t part_path[MAX_PATH] = {0};
    wchar_t meta_path[MAX_PATH] = {0};
    bool ready = false;

    for (int iter = 0; iter < 500; iter++) {
        EnterCriticalSection(&mgr->lock);
        t = tm_find_locked(mgr, id, NULL);
        if (!t) {
            LeaveCriticalSection(&mgr->lock);
            return false; /* removed concurrently */
        }
        HANDLE hCtrl = t->hControlThread;
        if (!hCtrl || WaitForSingleObject(hCtrl, 0) == WAIT_OBJECT_0) {
            if (hCtrl) {
                CloseHandle(hCtrl);
                t->hControlThread = NULL;
            }
            EnterCriticalSection(&t->lock);
            ant_wstrcpy(part_path, MAX_PATH, t->part_path);
            ant_wstrcpy(meta_path, MAX_PATH, t->meta_path);
            t->probed = false;
            t->segment_count = 0;
            t->status = TASK_PAUSED;
            t->error_msg[0] = L'\0';
            for (int i = 0; i < ANT_MAX_THREADS; i++) {
                t->threads[i].total_bytes = 0;
                t->threads[i].segments_completed = 0;
            }
            LeaveCriticalSection(&t->lock);
            ready = true;
            LeaveCriticalSection(&mgr->lock);
            break;
        }
        LeaveCriticalSection(&mgr->lock);
        Sleep(10);
    }

    if (!ready) return false;

    /* Step 3: delete temp files outside mgr->lock */
    if (part_path[0]) DeleteFileW(part_path);
    if (meta_path[0]) DeleteFileW(meta_path);

    /* Step 4: re-find & start task */
    EnterCriticalSection(&mgr->lock);
    t = tm_find_locked(mgr, id, NULL);
    if (!t) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }
    ant_engine_start_task(t);
    if (mgr->persist_tasks) {
        ant_storage_save_task_list(mgr->tasks, mgr->task_count);
    }
    LeaveCriticalSection(&mgr->lock);

    tm_notify_change(mgr, id);
    return true;
}

bool ant_tm_remove_task(AntTaskManager *mgr, uint32_t id, bool delete_files) {
    if (!mgr || !mgr->initialized) return false;

    /* Unlink from task list under lock, then stop & destroy outside lock */
    EnterCriticalSection(&mgr->lock);
    int idx = -1;
    AntTask *t = tm_find_locked(mgr, id, &idx);
    if (!t || idx < 0) {
        LeaveCriticalSection(&mgr->lock);
        return false;
    }
    for (int i = idx; i < mgr->task_count - 1; i++) {
        mgr->tasks[i] = mgr->tasks[i + 1];
    }
    mgr->task_count--;
    mgr->tasks[mgr->task_count] = NULL;
    if (mgr->persist_tasks) {
        ant_storage_save_task_list(mgr->tasks, mgr->task_count);
    }
    LeaveCriticalSection(&mgr->lock);

    ant_engine_stop_and_wait(t);
    if (delete_files) {
        DeleteFileW(t->part_path);
        DeleteFileW(t->meta_path);
        DeleteFileW(t->full_path);
    } else if (t->status != TASK_COMPLETED) {
        DeleteFileW(t->part_path);
        DeleteFileW(t->meta_path);
    }
    ant_task_destroy(t);

    tm_notify_change(mgr, id);
    return true;
}

int ant_tm_start_all(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized) return 0;
    int started = 0;
    EnterCriticalSection(&mgr->lock);
    for (int i = 0; i < mgr->task_count; i++) {
        AntTask *t = mgr->tasks[i];
        if (t && (t->status == TASK_PAUSED || t->status == TASK_ERROR)) {
            if (ant_engine_start_task(t)) started++;
        }
    }
    LeaveCriticalSection(&mgr->lock);
    if (started > 0) tm_notify_change(mgr, 0);
    return started;
}

int ant_tm_pause_all(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized) return 0;
    int paused = 0;
    EnterCriticalSection(&mgr->lock);
    for (int i = 0; i < mgr->task_count; i++) {
        AntTask *t = mgr->tasks[i];
        if (t && (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING || t->status == TASK_QUEUED)) {
            ant_engine_pause_task(t);
            paused++;
        }
    }
    LeaveCriticalSection(&mgr->lock);
    if (paused > 0) tm_notify_change(mgr, 0);
    return paused;
}

bool ant_tm_snapshot_task(AntTaskManager *mgr, uint32_t id, AntTaskSnapshot *out_snap) {
    if (!mgr || !mgr->initialized || !out_snap) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool found = (t != NULL);
    if (t) {
        ant_task_capture_snapshot(t, out_snap);
    }
    LeaveCriticalSection(&mgr->lock);
    return found;
}

int ant_tm_snapshot_list(AntTaskManager *mgr, AntCategory cat_filter,
                         AntTaskSnapshot *out_snaps, int max_out) {
    if (!mgr || !mgr->initialized || !out_snaps || max_out <= 0) return 0;
    int count = 0;
    EnterCriticalSection(&mgr->lock);
    for (int i = 0; i < mgr->task_count && count < max_out; i++) {
        AntTask *t = mgr->tasks[i];
        if (!t) continue;
        AntTaskSnapshot snap;
        ant_task_capture_snapshot(t, &snap);
        if (tm_status_matches_category(snap.status, cat_filter)) {
            out_snaps[count++] = snap;
        }
    }
    LeaveCriticalSection(&mgr->lock);
    return count;
}

bool ant_tm_copy_task_logs(AntTaskManager *mgr, uint32_t id,
                           AntLogEntry *out_logs, int max_out,
                           int thread_filter, int *out_count) {
    if (out_count) *out_count = 0;
    if (!mgr || !mgr->initialized || !out_logs || max_out <= 0) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool found = (t != NULL);
    if (t) {
        int n = ant_log_copy(&t->log, out_logs, max_out, thread_filter);
        if (out_count) *out_count = n;
    }
    LeaveCriticalSection(&mgr->lock);
    return found;
}

uint64_t ant_tm_task_latest_log_seq(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized || id == 0) return 0;
    uint64_t seq = 0;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    if (t) seq = ant_log_latest_seq(&t->log);
    LeaveCriticalSection(&mgr->lock);
    return seq;
}

bool ant_tm_clear_task_logs(AntTaskManager *mgr, uint32_t id) {
    if (!mgr || !mgr->initialized) return false;
    EnterCriticalSection(&mgr->lock);
    AntTask *t = tm_find_locked(mgr, id, NULL);
    bool found = (t != NULL);
    if (t) {
        ant_log_clear(&t->log);
    }
    LeaveCriticalSection(&mgr->lock);
    return found;
}

uint32_t ant_tm_first_task_id(AntTaskManager *mgr) {
    if (!mgr || !mgr->initialized) return 0;
    uint32_t id = 0;
    EnterCriticalSection(&mgr->lock);
    if (mgr->task_count > 0 && mgr->tasks[0]) {
        id = mgr->tasks[0]->id;
    }
    LeaveCriticalSection(&mgr->lock);
    return id;
}

void ant_tm_get_global_stats(AntTaskManager *mgr, AntGlobalStats *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!mgr || !mgr->initialized) return;

    uint64_t active_done = 0, active_total = 0;
    EnterCriticalSection(&mgr->lock);
    out->total_count = mgr->task_count;
    for (int i = 0; i < mgr->task_count; i++) {
        AntTask *t = mgr->tasks[i];
        if (!t) continue;
        EnterCriticalSection(&t->lock);
        AntTaskStatus st = t->status;
        if (st == TASK_DOWNLOADING || st == TASK_PROBING || st == TASK_QUEUED || st == TASK_RECORDING) {
            out->downloading_count++;
            if (st == TASK_DOWNLOADING || st == TASK_PROBING || st == TASK_RECORDING) {
                out->active_count++;
                out->total_bps += ant_speed_meter_get_bps(&t->total_speed);
                active_done += (st == TASK_RECORDING && t->recorded_bytes > 0)
                                   ? t->recorded_bytes
                                   : ant_task_calc_downloaded_locked(t);
                active_total += t->total_size;
            }
        } else if (st == TASK_PAUSED || st == TASK_PAUSING) {
            out->paused_count++;
        } else if (st == TASK_COMPLETED) {
            out->completed_count++;
        } else if (st == TASK_ERROR) {
            out->error_count++;
        }
        LeaveCriticalSection(&t->lock);
    }
    LeaveCriticalSection(&mgr->lock);

    out->avg_progress = (active_total > 0)
        ? ((double)active_done * 100.0 / (double)active_total)
        : 0.0;
}

bool ant_tm_probe_url(const wchar_t *url, AntUrlProbeInfo *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!url || !url[0]) {
        ant_wstrcpy(out->error_msg, 256, L"Empty URL");
        return false;
    }
    wchar_t eff_url[ANT_MAX_URL];
    if (!ant_decode_download_url(url, eff_url, ANT_MAX_URL)) {
        ant_wstrcpy(eff_url, ANT_MAX_URL, url);
    }
    ant_wstrcpy(out->url, ANT_MAX_URL, eff_url);
    ant_wstrcpy(out->final_url, ANT_MAX_URL, eff_url);

    const AntProtocolHandler *handler = ant_protocol_find_for_uri(eff_url);
    if (!handler) {
        ant_wstrcpy(out->error_msg, 256, L"Unsupported URL protocol");
        return false;
    }

    AntUriInfo uinfo;
    memset(&uinfo, 0, sizeof(uinfo));
    ant_protocol_extract_uri_info(eff_url, &uinfo);
    out->protocol = handler->id;
    if (uinfo.filename[0]) {
        ant_wstrcpy(out->filename, MAX_PATH, uinfo.filename);
    }
    if (uinfo.content_hash_len > 0 && uinfo.content_hash_len <= 32) {
        ant_hex_encode(uinfo.content_hash, uinfo.content_hash_len,
                       out->content_hash_hex, sizeof(out->content_hash_hex) / sizeof(wchar_t));
    }

    if (handler->id == ANT_PROTO_HTTP) {
        ant_engine_init();
        wchar_t tmp_dir[MAX_PATH] = L".";
        AntTask *tmp = ant_task_create(0, eff_url, tmp_dir, NULL, 1, 0, NULL);
        if (!tmp) {
            ant_wstrcpy(out->error_msg, 256, L"Out of memory");
            return false;
        }
        AntProbeResult pr;
        bool ok = ant_http_probe(tmp, &pr);
        out->http_status = pr.status_code;
        if (pr.final_url[0]) ant_wstrcpy(out->final_url, ANT_MAX_URL, pr.final_url);
        if (pr.suggested_filename[0]) ant_wstrcpy(out->filename, MAX_PATH, pr.suggested_filename);
        else if (!out->filename[0]) ant_wstrcpy(out->filename, MAX_PATH, tmp->filename);
        out->total_size = pr.content_length;
        out->has_size = pr.has_content_length;
        out->supports_range = pr.supports_range;
        ant_strcpy(out->etag, sizeof(out->etag), pr.etag);
        ant_strcpy(out->last_modified, sizeof(out->last_modified), pr.last_modified);
        if (!ok) {
            ant_wstrcpy(out->error_msg, 256, pr.error_text[0] ? pr.error_text : L"HTTP probe failed");
        }
        ant_task_destroy(tmp);
        out->ok = ok;
        return ok;
    }

    /* Non-HTTP protocols (e.g. eD2k): metadata comes directly from URI */
    out->total_size = uinfo.known_size;
    out->has_size = (uinfo.known_size > 0);
    out->supports_range = (handler->capabilities & ANT_PROTO_CAP_RANGE) != 0;
    out->ok = true;
    return true;
}
