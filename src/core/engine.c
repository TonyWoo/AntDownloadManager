#include "core/engine.h"
#include "core/http_client.h"
#include "core/storage.h"
#include "util/url_parser.h"
#include "util/i18n.h"

bool ant_engine_init(void) {
    return ant_http_global_init();
}

void ant_engine_shutdown(void) {
    ant_http_global_shutdown();
}

static void post_task_event(AntTask *task, WPARAM evt) {
    if (task && task->notify_hwnd && IsWindow(task->notify_hwnd)) {
        PostMessageW(task->notify_hwnd, WM_APP_TASK_EVENT, evt, (LPARAM)task->id);
    }
}

void ant_engine_init_segments(AntTask *task) {
    if (!task) return;
    task->segment_count = 0;

    if (!task->supports_range || task->total_size == 0) {
        /* Single stream segment */
        task->segment_count = 1;
        task->segments[0].id = 1;
        task->segments[0].start_offset = 0;
        task->segments[0].current_offset = 0;
        task->segments[0].end_offset = (task->total_size > 0) ? (task->total_size - 1) : UINT64_MAX;
        task->segments[0].state = SEG_PENDING;
        task->segments[0].owner_thread = -1;
        return;
    }

    int n = task->configured_threads;
    if (n < 1) n = 1;
    if (n > ANT_MAX_THREADS) n = ANT_MAX_THREADS;

    /* Avoid creating tiny segments smaller than ANT_MIN_SPLIT_SIZE */
    uint64_t max_useful = task->total_size / ANT_MIN_SPLIT_SIZE;
    if (max_useful < 1) max_useful = 1;
    if ((uint64_t)n > max_useful) n = (int)max_useful;

    uint64_t chunk = task->total_size / (uint64_t)n;
    uint64_t start = 0;
    for (int i = 0; i < n; i++) {
        uint64_t end = (i == n - 1) ? (task->total_size - 1) : (start + chunk - 1);
        AntSegment *s = &task->segments[i];
        s->id = (uint32_t)(i + 1);
        s->start_offset = start;
        s->current_offset = start;
        s->end_offset = end;
        s->state = SEG_PENDING;
        s->owner_thread = -1;
        start = end + 1;
    }
    task->segment_count = n;
}

/* Must be called with task->lock held */
int ant_engine_acquire_segment_locked(AntTask *task, int thread_idx, bool *out_stolen) {
    if (out_stolen) *out_stolen = false;

    /* 1. First claim any PENDING segment */
    for (int i = 0; i < task->segment_count; i++) {
        AntSegment *s = &task->segments[i];
        if (s->state == SEG_PENDING) {
            if (s->end_offset != UINT64_MAX && s->current_offset > s->end_offset) {
                s->state = SEG_DONE;
                continue;
            }
            s->state = SEG_ACTIVE;
            s->owner_thread = thread_idx;
            return i;
        }
    }

    /* 2. Dynamic Work Stealing: split the largest active segment in half */
    if (!task->supports_range || task->segment_count >= ANT_MAX_SEGMENTS) {
        return -1;
    }

    int best_idx = -1;
    uint64_t best_rem = 0;
    for (int i = 0; i < task->segment_count; i++) {
        AntSegment *s = &task->segments[i];
        if (s->state == SEG_ACTIVE && s->end_offset != UINT64_MAX && s->end_offset > s->current_offset) {
            uint64_t rem = (s->end_offset - s->current_offset) + 1;
            if (rem > best_rem) {
                best_rem = rem;
                best_idx = i;
            }
        }
    }

    if (best_idx >= 0 && best_rem >= 2ULL * ANT_MIN_SPLIT_SIZE) {
        AntSegment *victim = &task->segments[best_idx];
        uint64_t mid = victim->current_offset + (best_rem / 2ULL);
        uint64_t old_end = victim->end_offset;

        /* Shrink victim segment and create stolen tail segment */
        victim->end_offset = mid;

        int new_idx = task->segment_count++;
        AntSegment *ns = &task->segments[new_idx];
        ns->id = (uint32_t)(new_idx + 1);
        ns->start_offset = mid + 1;
        ns->current_offset = mid + 1;
        ns->end_offset = old_end;
        ns->state = SEG_ACTIVE;
        ns->owner_thread = thread_idx;

        if (out_stolen) *out_stolen = true;
        return new_idx;
    }

    return -1;
}

typedef struct {
    AntTask *task;
    int thread_idx;
} WorkerArgs;

static void cancelable_sleep_ms(AntTask *task, int total_ms) {
    int elapsed = 0;
    while (elapsed < total_ms) {
        if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) return;
        int step = (total_ms - elapsed > 100) ? 100 : (total_ms - elapsed);
        Sleep((DWORD)step);
        elapsed += step;
    }
}

static unsigned __stdcall worker_thread_proc(void *param) {
    WorkerArgs *wa = (WorkerArgs *)param;
    AntTask *task = wa->task;
    int tid = wa->thread_idx;
    free(wa);

    HANDLE hFile = CreateFileW(task->part_path, GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        EnterCriticalSection(&task->lock);
        task->threads[tid].state = THR_ERROR;
        swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_ERR_OPEN_TEMP), err);
        LeaveCriticalSection(&task->lock);
        ant_log_add(&task->log, tid, ANT_LOG_ERR, ant_tr(STR_ENG_LOG_OPEN_PART_FAIL), err);
        return 1;
    }

    while (InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0) {
        bool stolen = false;
        EnterCriticalSection(&task->lock);
        int seg_idx = ant_engine_acquire_segment_locked(task, tid, &stolen);
        if (seg_idx >= 0) {
            task->threads[tid].active_seg_idx = seg_idx;
            task->threads[tid].seg_start = task->segments[seg_idx].start_offset;
            task->threads[tid].seg_current = task->segments[seg_idx].current_offset;
            task->threads[tid].seg_end = task->segments[seg_idx].end_offset;
            task->threads[tid].retry_count = 0;
            task->threads[tid].state = THR_CONNECTING;
            if (stolen) {
                swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_STEAL_SEG), task->segments[seg_idx].id);
            } else {
                swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_CONNECT_SEG), task->segments[seg_idx].id);
            }
        }
        LeaveCriticalSection(&task->lock);

        if (seg_idx < 0) {
            EnterCriticalSection(&task->lock);
            task->threads[tid].active_seg_idx = -1;
            task->threads[tid].state = THR_DONE;
            ant_wstrcpy(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_ALL_DONE));
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, tid, ANT_LOG_OK, L"%ls", ant_tr(STR_ENG_LOG_NO_MORE_SEGS));
            break;
        }

        if (stolen) {
            ant_log_add(&task->log, tid, ANT_LOG_INFO,
                        ant_tr(STR_ENG_LOG_STOLEN_SEG),
                        task->segments[seg_idx].id,
                        (unsigned long long)task->segments[seg_idx].start_offset,
                        (unsigned long long)task->segments[seg_idx].end_offset);
            ant_storage_save_meta(task);
        }

        int retry = 0;
        bool seg_finished = false;
        bool fatal_abort = false;

        while (!seg_finished && InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0) {
            wchar_t err_msg[256] = {0};
            AntSegDlResult r = ant_http_download_segment(task, tid, seg_idx, hFile, err_msg, 256);

            if (r == SEG_DL_OK) {
                EnterCriticalSection(&task->lock);
                task->segments[seg_idx].state = SEG_DONE;
                task->threads[tid].seg_start = task->segments[seg_idx].start_offset;
                task->threads[tid].seg_current = task->segments[seg_idx].current_offset;
                task->threads[tid].seg_end = task->segments[seg_idx].end_offset;
                task->threads[tid].segments_completed++;
                LeaveCriticalSection(&task->lock);
                ant_log_add(&task->log, tid, ANT_LOG_OK, ant_tr(STR_ENG_LOG_SEG_DONE), task->segments[seg_idx].id);
                ant_storage_save_meta(task);
                seg_finished = true;
            } else if (r == SEG_DL_CANCELLED) {
                EnterCriticalSection(&task->lock);
                task->segments[seg_idx].state = SEG_PENDING;
                task->threads[tid].state = THR_PAUSED;
                ant_wstrcpy(task->threads[tid].status_text, 96, ant_tr(STR_THR_ST_PAUSED));
                LeaveCriticalSection(&task->lock);
                break;
            } else if (r == SEG_DL_RETRYABLE && retry < ANT_MAX_RETRIES) {
                retry++;
                int wait_sec = 1 << (retry - 1);
                if (wait_sec > 16) wait_sec = 16;
                EnterCriticalSection(&task->lock);
                task->threads[tid].retry_count = retry;
                task->threads[tid].state = THR_RETRY_WAIT;
                swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_RETRY_FMT), retry, ANT_MAX_RETRIES, wait_sec);
                LeaveCriticalSection(&task->lock);
                ant_log_add(&task->log, tid, ANT_LOG_WARN, ant_tr(STR_ENG_LOG_RETRY_FMT), err_msg, wait_sec, retry);
                cancelable_sleep_ms(task, wait_sec * 1000);
            } else {
                EnterCriticalSection(&task->lock);
                task->segments[seg_idx].state = SEG_ERROR;
                task->threads[tid].state = THR_ERROR;
                swprintf(task->threads[tid].status_text, 96, ant_tr(STR_ENG_THR_ERROR_FMT), err_msg);
                if (task->error_msg[0] == L'\0') {
                    ant_wstrcpy(task->error_msg, 256, err_msg);
                }
                LeaveCriticalSection(&task->lock);
                ant_log_add(&task->log, tid, ANT_LOG_ERR, ant_tr(STR_ENG_LOG_SEG_FAIL), task->segments[seg_idx].id, err_msg);
                fatal_abort = true;
                break;
            }
        }

        if (fatal_abort) break;
    }

    FlushFileBuffers(hFile);
    CloseHandle(hFile);

    EnterCriticalSection(&task->lock);
    if (task->active_threads > 0) task->active_threads--;
    LeaveCriticalSection(&task->lock);
    return 0;
}

static unsigned __stdcall coordinator_thread_proc(void *param) {
    AntTask *task = (AntTask *)param;

    EnterCriticalSection(&task->lock);
    task->error_msg[0] = L'\0';
    bool can_resume = task->probed && task->segment_count > 0 && ant_storage_check_part_valid(task);
    if (can_resume) {
        /* Make sure any leftover active/error segments are marked PENDING */
        for (int i = 0; i < task->segment_count; i++) {
            if (task->segments[i].state != SEG_DONE) {
                task->segments[i].state = SEG_PENDING;
            }
        }
    }
    LeaveCriticalSection(&task->lock);

    if (!can_resume) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_PROBING;
        LeaveCriticalSection(&task->lock);
        post_task_event(task, ANT_EVT_STATE_CHANGED);

        AntProbeResult pr;
        if (!ant_http_probe(task, &pr)) {
            EnterCriticalSection(&task->lock);
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
                task->status = TASK_PAUSED;
            } else {
                task->status = TASK_ERROR;
                ant_wstrcpy(task->error_msg, 256, pr.error_text[0] ? pr.error_text : ant_tr(STR_ENG_ERR_PROBE_FAIL));
                ant_log_add(&task->log, -1, ANT_LOG_ERR, ant_tr(STR_ENG_LOG_PROBE_FAIL), task->error_msg);
            }
            LeaveCriticalSection(&task->lock);
            post_task_event(task, task->status == TASK_ERROR ? ANT_EVT_ERROR : ANT_EVT_STATE_CHANGED);
            return 0;
        }

        EnterCriticalSection(&task->lock);
        ant_wstrcpy(task->final_url, ANT_MAX_URL, pr.final_url);
        task->total_size = pr.has_content_length ? pr.content_length : 0;
        task->supports_range = pr.supports_range && pr.has_content_length;
        ant_strcpy(task->etag, sizeof(task->etag), pr.etag);
        ant_strcpy(task->last_modified, sizeof(task->last_modified), pr.last_modified);

        if (!task->custom_filename) {
            if (pr.suggested_filename[0]) {
                ant_wstrcpy(task->filename, MAX_PATH, pr.suggested_filename);
            } else {
                ant_extract_filename_from_url(task->final_url, task->filename, MAX_PATH);
            }
            ant_task_rebuild_paths(task);
        }

        ant_engine_init_segments(task);
        task->probed = true;
        LeaveCriticalSection(&task->lock);

        wchar_t sz_str[64];
        if (task->total_size > 0) {
            ant_format_bytes(task->total_size, sz_str, 64);
        } else {
            ant_wstrcpy(sz_str, 64, ant_tr(STR_ENG_UNKNOWN_SIZE));
        }
        ant_log_add(&task->log, -1, ANT_LOG_OK,
                    ant_tr(STR_ENG_LOG_PROBE_OK),
                    task->filename, sz_str,
                    task->supports_range ? ant_tr(STR_SB_RANGE_SUPPORTED) : ant_tr(STR_ENG_RANGE_NO_FALLBACK),
                    task->segment_count);

        post_task_event(task, ANT_EVT_FILENAME_READY);

        wchar_t alloc_err[256] = {0};
        if (!ant_storage_preallocate(task->part_path, task->total_size, alloc_err, 256)) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, alloc_err);
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, -1, ANT_LOG_ERR, L"%ls", alloc_err);
            post_task_event(task, ANT_EVT_ERROR);
            return 0;
        }
        ant_storage_save_meta(task);
    } else {
        ant_log_add(&task->log, -1, ANT_LOG_INFO, ant_tr(STR_ENG_LOG_RESUME_START), task->segment_count);
    }

    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        post_task_event(task, ANT_EVT_STATE_CHANGED);
        return 0;
    }

    /* Spawn worker threads */
    int num_workers = task->supports_range ? task->configured_threads : 1;
    if (num_workers > task->segment_count && task->segment_count > 0 && task->total_size < 2ULL * ANT_MIN_SPLIT_SIZE) {
        num_workers = task->segment_count;
    }
    if (num_workers < 1) num_workers = 1;
    if (num_workers > ANT_MAX_THREADS) num_workers = ANT_MAX_THREADS;

    HANDLE worker_handles[ANT_MAX_THREADS];
    int spawned = 0;

    EnterCriticalSection(&task->lock);
    task->status = TASK_DOWNLOADING;
    task->active_threads = 0;
    ant_speed_meter_reset(&task->total_speed);
    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        task->threads[i].hThread = NULL;
        task->threads[i].hRequest = NULL;
        task->threads[i].active_seg_idx = -1;
        ant_speed_meter_reset(&task->threads[i].speed);
        if (i < num_workers) {
            task->threads[i].state = THR_CONNECTING;
            ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_ENG_THR_STARTING));
        } else {
            task->threads[i].state = THR_IDLE;
            ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_ENG_THR_DISABLED));
        }
    }
    LeaveCriticalSection(&task->lock);
    post_task_event(task, ANT_EVT_STATE_CHANGED);

    for (int i = 0; i < num_workers; i++) {
        WorkerArgs *wa = (WorkerArgs *)malloc(sizeof(WorkerArgs));
        if (!wa) continue;
        wa->task = task;
        wa->thread_idx = i;
        uintptr_t ht = _beginthreadex(NULL, 0, worker_thread_proc, wa, 0, NULL);
        if (ht != 0) {
            worker_handles[spawned++] = (HANDLE)ht;
            EnterCriticalSection(&task->lock);
            task->threads[i].hThread = (HANDLE)ht;
            task->active_threads++;
            LeaveCriticalSection(&task->lock);
        } else {
            free(wa);
        }
    }

    /* Monitor workers, tick speed meters every 200ms, persist .antmeta every 2s */
    ULONGLONG last_save = GetTickCount64();
    while (spawned > 0) {
        DWORD wr = WaitForMultipleObjects((DWORD)spawned, worker_handles, TRUE, 200);

        EnterCriticalSection(&task->lock);
        ant_speed_meter_tick(&task->total_speed);
        for (int i = 0; i < num_workers; i++) {
            ant_speed_meter_tick(&task->threads[i].speed);
        }
        LeaveCriticalSection(&task->lock);

        ULONGLONG now = GetTickCount64();
        if (now - last_save >= 2000) {
            ant_storage_save_meta(task);
            last_save = now;
        }

        if (wr != WAIT_TIMEOUT) {
            break;
        }
    }

    for (int i = 0; i < spawned; i++) {
        CloseHandle(worker_handles[i]);
    }
    EnterCriticalSection(&task->lock);
    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        task->threads[i].hThread = NULL;
    }
    task->active_threads = 0;
    LeaveCriticalSection(&task->lock);

    /* Determine final task outcome */
    bool all_done = (task->segment_count > 0);
    bool has_error = false;
    EnterCriticalSection(&task->lock);
    for (int i = 0; i < task->segment_count; i++) {
        if (task->segments[i].state != SEG_DONE) all_done = false;
        if (task->segments[i].state == SEG_ERROR) has_error = true;
    }
    LeaveCriticalSection(&task->lock);

    if (all_done) {
        wchar_t fin_err[256] = {0};
        if (ant_storage_finalize(task, fin_err, 256)) {
            EnterCriticalSection(&task->lock);
            if (task->total_size == 0) {
                task->total_size = ant_task_calc_downloaded_locked(task);
            }
            task->status = TASK_COMPLETED;
            for (int i = 0; i < num_workers; i++) {
                task->threads[i].state = THR_DONE;
                ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_THR_ST_DONE));
            }
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, -1, ANT_LOG_OK, ant_tr(STR_ENG_LOG_COMPLETED), task->full_path);
            post_task_event(task, ANT_EVT_COMPLETED);
        } else {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, fin_err);
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, -1, ANT_LOG_ERR, L"%ls", fin_err);
            post_task_event(task, ANT_EVT_ERROR);
        }
    } else if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        ant_storage_save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        ant_log_add(&task->log, -1, ANT_LOG_INFO, L"%ls", ant_tr(STR_ENG_LOG_PAUSED_SAVED));
        post_task_event(task, ANT_EVT_STATE_CHANGED);
    } else if (has_error) {
        ant_storage_save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        if (task->error_msg[0] == L'\0') {
            ant_wstrcpy(task->error_msg, 256, ant_tr(STR_ENG_ERR_PARTIAL_FAIL));
        }
        LeaveCriticalSection(&task->lock);
        post_task_event(task, ANT_EVT_ERROR);
    } else {
        ant_storage_save_meta(task);
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        LeaveCriticalSection(&task->lock);
        post_task_event(task, ANT_EVT_STATE_CHANGED);
    }

    return 0;
}

bool ant_engine_start_task(AntTask *task) {
    if (!task) return false;

    EnterCriticalSection(&task->lock);
    if (task->status == TASK_DOWNLOADING || task->status == TASK_PROBING || task->status == TASK_PAUSING) {
        LeaveCriticalSection(&task->lock);
        return false;
    }
    if (task->hControlThread) {
        HANDLE old = task->hControlThread;
        task->hControlThread = NULL;
        LeaveCriticalSection(&task->lock);
        WaitForSingleObject(old, INFINITE);
        CloseHandle(old);
        EnterCriticalSection(&task->lock);
    }

    InterlockedExchange(&task->cancel_flag, 0);
    task->status = TASK_QUEUED;
    uintptr_t h = _beginthreadex(NULL, 0, coordinator_thread_proc, task, 0, NULL);
    if (h == 0) {
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, ant_tr(STR_ENG_ERR_SPAWN_CTRL));
        LeaveCriticalSection(&task->lock);
        return false;
    }
    task->hControlThread = (HANDLE)h;
    LeaveCriticalSection(&task->lock);
    return true;
}

void ant_engine_pause_task(AntTask *task) {
    if (!task) return;
    HINTERNET handles[ANT_MAX_THREADS + 1];
    int count = 0;

    EnterCriticalSection(&task->lock);
    if (task->status != TASK_DOWNLOADING && task->status != TASK_PROBING && task->status != TASK_QUEUED) {
        LeaveCriticalSection(&task->lock);
        return;
    }
    task->status = TASK_PAUSING;
    InterlockedExchange(&task->cancel_flag, 1);
    if (task->hProbeRequest) {
        handles[count++] = task->hProbeRequest;
        task->hProbeRequest = NULL;
    }
    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        if (task->threads[i].hRequest) {
            handles[count++] = task->threads[i].hRequest;
            task->threads[i].hRequest = NULL;
        }
    }
    LeaveCriticalSection(&task->lock);

    /* Closing active WinHTTP handles unblocks worker threads instantaneously */
    for (int i = 0; i < count; i++) {
        WinHttpCloseHandle(handles[i]);
    }
    post_task_event(task, ANT_EVT_STATE_CHANGED);
}

void ant_engine_stop_and_wait(AntTask *task) {
    if (!task) return;
    ant_engine_pause_task(task);

    HANDLE hCtrl = NULL;
    EnterCriticalSection(&task->lock);
    hCtrl = task->hControlThread;
    task->hControlThread = NULL;
    LeaveCriticalSection(&task->lock);

    if (hCtrl) {
        WaitForSingleObject(hCtrl, 10000);
        CloseHandle(hCtrl);
    }
}
