#include "core/engine.h"
#include "core/protocol.h"
#include "core/storage.h"
#include "util/i18n.h"

bool ant_engine_init(void) {
    return ant_protocol_init_all();
}

void ant_engine_shutdown(void) {
    ant_protocol_shutdown_all();
}

static void post_task_event(AntTask *task, WPARAM evt) {
    if (task && task->notify_hwnd && IsWindow(task->notify_hwnd)) {
        PostMessageW(task->notify_hwnd, WM_APP_TASK_EVENT, evt, (LPARAM)task->id);
    }
}

static const AntEngineCallbacks g_engine_callbacks = {
    .post_event       = post_task_event,
    .save_meta        = ant_storage_save_meta,
    .check_part_valid = ant_storage_check_part_valid,
    .preallocate      = ant_storage_preallocate,
    .finalize         = ant_storage_finalize
};

void ant_engine_init_segments(AntTask *task) {
    if (!task) return;
    task->segment_count = 0;

    if (!task->supports_range || task->total_size == 0) {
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

static unsigned __stdcall coordinator_thread_proc(void *param) {
    AntTask *task = (AntTask *)param;

    const AntProtocolHandler *handler = ant_protocol_find_by_id(task->protocol);
    if (!handler) {
        handler = ant_protocol_find_for_uri(task->url);
        if (handler) {
            EnterCriticalSection(&task->lock);
            task->protocol = handler->id;
            LeaveCriticalSection(&task->lock);
        }
    }

    if (!handler || !handler->run_task) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"Unsupported download protocol");
        LeaveCriticalSection(&task->lock);
        ant_log_add(&task->log, -1, ANT_LOG_ERR, L"No protocol handler registered for URL: %ls", task->url);
        post_task_event(task, ANT_EVT_ERROR);
        return 0;
    }

    handler->run_task(task, &g_engine_callbacks);
    return 0;
}

bool ant_engine_start_task(AntTask *task) {
    if (!task) return false;

    EnterCriticalSection(&task->lock);
    if (task->status == TASK_DOWNLOADING || task->status == TASK_PROBING ||
        task->status == TASK_PAUSING || task->status == TASK_RECORDING) {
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
    InterlockedExchange(&task->stop_save_flag, 0);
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

    AntProtocolId proto = ANT_PROTO_UNKNOWN;
    EnterCriticalSection(&task->lock);
    if (task->status != TASK_DOWNLOADING && task->status != TASK_PROBING &&
        task->status != TASK_QUEUED && task->status != TASK_RECORDING) {
        LeaveCriticalSection(&task->lock);
        return;
    }
    task->status = TASK_PAUSING;
    InterlockedExchange(&task->cancel_flag, 1);
    proto = task->protocol;
    LeaveCriticalSection(&task->lock);

    /* Delegate instant I/O cancellation to the task's protocol plugin */
    const AntProtocolHandler *handler = ant_protocol_find_by_id(proto);
    if (handler && handler->abort_task) {
        handler->abort_task(task);
    }
    post_task_event(task, ANT_EVT_STATE_CHANGED);
}

bool ant_engine_stop_and_save_task(AntTask *task) {
    if (!task) return false;

    AntProtocolId proto = ANT_PROTO_UNKNOWN;
    EnterCriticalSection(&task->lock);
    if (task->status != TASK_RECORDING && !(task->is_live && task->status == TASK_DOWNLOADING)) {
        LeaveCriticalSection(&task->lock);
        return false;
    }
    InterlockedExchange(&task->stop_save_flag, 1);
    proto = task->protocol;
    LeaveCriticalSection(&task->lock);

    const AntProtocolHandler *handler = ant_protocol_find_by_id(proto);
    if (handler && handler->stop_and_save) {
        handler->stop_and_save(task);
    }
    post_task_event(task, ANT_EVT_STATE_CHANGED);
    return true;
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
