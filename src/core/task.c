#include "core/task.h"
#include "util/url_parser.h"
#include "util/i18n.h"

void ant_task_rebuild_paths(AntTask *task) {
    if (!task) return;
    size_t dlen = wcslen(task->save_dir);
    while (dlen > 3 && (task->save_dir[dlen - 1] == L'\\' || task->save_dir[dlen - 1] == L'/')) {
        task->save_dir[--dlen] = L'\0';
    }
    if (dlen > 0 && task->save_dir[dlen - 1] == L'\\') {
        swprintf(task->full_path, MAX_PATH, L"%ls%ls", task->save_dir, task->filename);
    } else {
        swprintf(task->full_path, MAX_PATH, L"%ls\\%ls", task->save_dir, task->filename);
    }
    swprintf(task->part_path, MAX_PATH, L"%ls.antpart", task->full_path);
    swprintf(task->meta_path, MAX_PATH, L"%ls.antmeta", task->full_path);
}

AntTask *ant_task_create(uint32_t id, const wchar_t *url, const wchar_t *save_dir,
                         const wchar_t *filename, int threads, uint64_t speed_limit_bps,
                         HWND notify_hwnd) {
    AntTask *task = (AntTask *)calloc(1, sizeof(AntTask));
    if (!task) return NULL;

    wchar_t decoded_url[ANT_MAX_URL];
    if (ant_decode_download_url(url, decoded_url, ANT_MAX_URL)) {
        url = decoded_url;
    }

    task->id = id;
    ant_wstrcpy(task->url, ANT_MAX_URL, url);
    ant_wstrcpy(task->final_url, ANT_MAX_URL, url);
    ant_wstrcpy(task->save_dir, MAX_PATH, save_dir);

    AntUriInfo uri_info;
    if (ant_protocol_extract_uri_info(url, &uri_info)) {
        task->protocol = uri_info.protocol;
        if (uri_info.known_size > 0) {
            task->total_size = uri_info.known_size;
        }
        if (uri_info.content_hash_len > 0 && uri_info.content_hash_len <= sizeof(task->content_hash)) {
            memcpy(task->content_hash, uri_info.content_hash, uri_info.content_hash_len);
            task->content_hash_len = uri_info.content_hash_len;
        }
    } else {
        task->protocol = ANT_PROTO_HTTP;
    }

    if (filename && filename[0] != L'\0') {
        ant_wstrcpy(task->filename, MAX_PATH, filename);
        ant_sanitize_filename(task->filename);
        task->custom_filename = true;
    } else if (uri_info.filename[0] != L'\0') {
        ant_wstrcpy(task->filename, MAX_PATH, uri_info.filename);
        task->custom_filename = false;
    } else {
        ant_extract_filename_from_url(url, task->filename, MAX_PATH);
        task->custom_filename = false;
    }

    if (threads < 1) threads = 1;
    if (threads > ANT_MAX_THREADS) threads = ANT_MAX_THREADS;
    task->configured_threads = threads;
    task->speed_limit_bps = speed_limit_bps;
    task->status = TASK_PAUSED;
    task->notify_hwnd = notify_hwnd;
    task->created_time = (uint64_t)GetTickCount64();

    InitializeCriticalSection(&task->lock);
    ant_speed_meter_init(&task->total_speed);
    ant_log_init(&task->log);

    for (int i = 0; i < ANT_MAX_THREADS; i++) {
        task->threads[i].index = i;
        task->threads[i].active_seg_idx = -1;
        task->threads[i].state = THR_IDLE;
        ant_speed_meter_init(&task->threads[i].speed);
        ant_wstrcpy(task->threads[i].status_text, 96, ant_tr(STR_THR_ST_READY));
    }

    ant_task_rebuild_paths(task);
    return task;
}

void ant_task_destroy(AntTask *task) {
    if (!task) return;
    const AntProtocolHandler *h = ant_protocol_find_by_id(task->protocol);
    if (h && h->cleanup_task_state) {
        h->cleanup_task_state(task);
    }
    ant_log_destroy(&task->log);
    DeleteCriticalSection(&task->lock);
    free(task);
}

uint64_t ant_task_calc_downloaded_locked(const AntTask *task) {
    if (!task) return 0;
    if (task->status == TASK_COMPLETED && task->total_size > 0) {
        return task->total_size;
    }
    if (task->is_live && task->recorded_bytes > 0 && task->total_size == 0) {
        return task->recorded_bytes;
    }
    uint64_t sum = 0;
    for (int i = 0; i < task->segment_count; i++) {
        const AntSegment *s = &task->segments[i];
        if (s->current_offset > s->start_offset) {
            sum += (s->current_offset - s->start_offset);
        }
    }
    if (task->recorded_bytes > sum && task->segment_count == 0) {
        sum = task->recorded_bytes;
    }
    if (task->total_size > 0 && sum > task->total_size) {
        sum = task->total_size;
    }
    return sum;
}

void ant_task_capture_snapshot(AntTask *task, AntTaskSnapshot *out) {
    if (!task || !out) return;
    memset(out, 0, sizeof(*out));

    EnterCriticalSection(&task->lock);
    out->id = task->id;
    out->protocol = task->protocol;
    ant_wstrcpy(out->url, ANT_MAX_URL, task->url);
    ant_wstrcpy(out->save_dir, MAX_PATH, task->save_dir);
    ant_wstrcpy(out->filename, MAX_PATH, task->filename);
    ant_wstrcpy(out->full_path, MAX_PATH, task->full_path);
    ant_wstrcpy(out->error_msg, 256, task->error_msg);

    out->total_size = task->total_size;
    out->downloaded_bytes = ant_task_calc_downloaded_locked(task);
    out->supports_range = task->supports_range;
    out->configured_threads = task->configured_threads;
    out->active_threads = task->active_threads;
    out->speed_limit_bps = task->speed_limit_bps;
    out->status = task->status;
    out->is_live = task->is_live;
    out->record_max_secs = task->record_max_secs;
    out->recorded_secs = task->recorded_secs;

    out->total_speed_bps = (task->status == TASK_DOWNLOADING || task->status == TASK_RECORDING)
        ? ant_speed_meter_get_bps(&task->total_speed) : 0.0;
    ant_speed_meter_copy_history(&task->total_speed, out->speed_history,
                                 ANT_SPEED_HISTORY, &out->speed_history_count,
                                 &out->peak_speed_bps);

    if (out->status == TASK_DOWNLOADING && out->total_size > out->downloaded_bytes && out->total_speed_bps > 1.0) {
        out->eta_seconds = (uint64_t)((double)(out->total_size - out->downloaded_bytes) / out->total_speed_bps);
    } else {
        out->eta_seconds = 0;
    }

    out->segment_count = task->segment_count;
    if (out->segment_count > ANT_MAX_SEGMENTS) out->segment_count = ANT_MAX_SEGMENTS;
    if (out->segment_count > 0) {
        memcpy(out->segments, task->segments, sizeof(AntSegment) * (size_t)out->segment_count);
    }

    for (int i = 0; i < task->configured_threads && i < ANT_MAX_THREADS; i++) {
        const AntThreadRuntime *tr = &task->threads[i];
        AntThreadSnapshot *ts = &out->threads[i];
        ts->index = tr->index;
        ts->active_seg_idx = tr->active_seg_idx;
        if (tr->active_seg_idx >= 0 && tr->active_seg_idx < task->segment_count) {
            const AntSegment *seg = &task->segments[tr->active_seg_idx];
            ts->seg_start = seg->start_offset;
            ts->seg_current = seg->current_offset;
            ts->seg_end = seg->end_offset;
        } else {
            ts->seg_start = tr->seg_start;
            ts->seg_current = tr->seg_current;
            ts->seg_end = tr->seg_end;
        }
        ts->total_bytes = tr->total_bytes;
        ts->speed_bps = (tr->state == THR_DOWNLOADING) ? ant_speed_meter_get_bps(&tr->speed) : 0.0;
        ts->state = tr->state;
        ts->retry_count = tr->retry_count;
        ts->segments_completed = tr->segments_completed;
        ant_wstrcpy(ts->status_text, 96, tr->status_text);
    }

    LeaveCriticalSection(&task->lock);
}

const wchar_t *ant_task_status_text(AntTaskStatus st) {
    switch (st) {
        case TASK_QUEUED:      return ant_tr(STR_TASK_ST_QUEUED);
        case TASK_PROBING:     return ant_tr(STR_TASK_ST_PROBING);
        case TASK_DOWNLOADING: return ant_tr(STR_TASK_ST_DOWNLOADING);
        case TASK_PAUSING:     return ant_tr(STR_TASK_ST_PAUSING);
        case TASK_PAUSED:      return ant_tr(STR_TASK_ST_PAUSED);
        case TASK_COMPLETED:   return ant_tr(STR_TASK_ST_COMPLETED);
        case TASK_ERROR:       return ant_tr(STR_TASK_ST_ERROR);
        case TASK_RECORDING:   return ant_tr(STR_TASK_ST_RECORDING);
        default:               return ant_tr(STR_TASK_ST_UNKNOWN);
    }
}

const wchar_t *ant_thread_state_text(AntThreadState st) {
    switch (st) {
        case THR_IDLE:        return ant_tr(STR_THR_ST_IDLE);
        case THR_CONNECTING:  return ant_tr(STR_THR_ST_CONNECTING);
        case THR_DOWNLOADING: return ant_tr(STR_THR_ST_DOWNLOADING);
        case THR_RETRY_WAIT:  return ant_tr(STR_THR_ST_RETRY_WAIT);
        case THR_PAUSED:      return ant_tr(STR_THR_ST_PAUSED);
        case THR_DONE:        return ant_tr(STR_THR_ST_DONE);
        case THR_ERROR:       return ant_tr(STR_THR_ST_ERROR);
        default:              return L"-";
    }
}
