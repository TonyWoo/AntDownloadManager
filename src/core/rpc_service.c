#include "core/rpc_service.h"
#include "core/updater.h"
#include "util/url_parser.h"
#include <ctype.h>

const char *ant_rpc_task_status_str(AntTaskStatus st) {
    switch (st) {
        case TASK_QUEUED:      return "queued";
        case TASK_PROBING:     return "probing";
        case TASK_DOWNLOADING: return "downloading";
        case TASK_PAUSING:     return "pausing";
        case TASK_PAUSED:      return "paused";
        case TASK_COMPLETED:   return "completed";
        case TASK_ERROR:       return "error";
        case TASK_RECORDING:   return "recording";
        default:               return "unknown";
    }
}

const char *ant_rpc_seg_state_str(AntSegState st) {
    switch (st) {
        case SEG_PENDING: return "pending";
        case SEG_ACTIVE:  return "active";
        case SEG_DONE:    return "done";
        case SEG_ERROR:   return "error";
        default:          return "unknown";
    }
}

const char *ant_rpc_thread_state_str(AntThreadState st) {
    switch (st) {
        case THR_IDLE:        return "idle";
        case THR_CONNECTING:  return "connecting";
        case THR_DOWNLOADING: return "downloading";
        case THR_RETRY_WAIT:  return "retry_wait";
        case THR_PAUSED:      return "paused";
        case THR_DONE:        return "done";
        case THR_ERROR:       return "error";
        default:              return "unknown";
    }
}

const char *ant_rpc_log_level_str(AntLogLevel lvl) {
    switch (lvl) {
        case ANT_LOG_INFO: return "info";
        case ANT_LOG_OK:   return "ok";
        case ANT_LOG_WARN: return "warn";
        case ANT_LOG_ERR:  return "error";
        default:           return "info";
    }
}

const char *ant_rpc_protocol_name(AntProtocolId id) {
    const AntProtocolHandler *h = ant_protocol_find_by_id(id);
    if (h && h->name) return h->name;
    switch (id) {
        case ANT_PROTO_HTTP: return "HTTP";
        case ANT_PROTO_ED2K: return "eD2k";
        case ANT_PROTO_BT:    return "BitTorrent";
        case ANT_PROTO_FTP:   return "FTP";
        case ANT_PROTO_HLS:   return "HLS";
        case ANT_PROTO_YTDLP: return "MediaSite";
        default:              return "Unknown";
    }
}

bool ant_rpc_parse_speed_limit(const char *text, uint64_t *out_bps) {
    if (!text || !out_bps) return false;
    while (*text == ' ' || *text == '\t') text++;
    if (!*text) return false;

    char *endp = NULL;
    double val = strtod(text, &endp);
    if (endp == text || val < 0.0) return false;

    while (*endp == ' ' || *endp == '\t') endp++;
    double mult = 1.0;
    if (*endp != '\0') {
        char u = (char)tolower((unsigned char)*endp);
        if (u == 'b') {
            mult = 1.0;
            endp++;
        } else if (u == 'k') {
            mult = 1024.0;
            endp++;
            if (tolower((unsigned char)*endp) == 'b') endp++;
        } else if (u == 'm') {
            mult = 1024.0 * 1024.0;
            endp++;
            if (tolower((unsigned char)*endp) == 'b') endp++;
        } else if (u == 'g') {
            mult = 1024.0 * 1024.0 * 1024.0;
            endp++;
            if (tolower((unsigned char)*endp) == 'b') endp++;
        } else {
            return false;
        }
        if (endp[0] == '/' && tolower((unsigned char)endp[1]) == 's') {
            endp += 2;
        }
        while (*endp == ' ' || *endp == '\t') endp++;
        if (*endp != '\0') return false;
    }

    *out_bps = (uint64_t)(val * mult + 0.5);
    return true;
}

bool ant_rpc_parse_category(const char *text, AntCategory *out_cat) {
    if (!out_cat) return false;
    if (!text || !text[0] || _stricmp(text, "all") == 0) {
        *out_cat = CAT_ALL;
        return true;
    }
    if (_stricmp(text, "downloading") == 0 || _stricmp(text, "active") == 0) {
        *out_cat = CAT_DOWNLOADING;
        return true;
    }
    if (_stricmp(text, "paused") == 0) {
        *out_cat = CAT_PAUSED;
        return true;
    }
    if (_stricmp(text, "completed") == 0 || _stricmp(text, "done") == 0) {
        *out_cat = CAT_COMPLETED;
        return true;
    }
    if (_stricmp(text, "error") == 0 || _stricmp(text, "failed") == 0) {
        *out_cat = CAT_ERROR;
        return true;
    }
    return false;
}

void ant_rpc_write_task_snapshot(AntJsonBuf *jb, const AntTaskSnapshot *s,
                                 bool include_segments, bool include_threads) {
    double pct = 0.0;
    if (s->status == TASK_COMPLETED) {
        pct = 100.0;
    } else if (s->total_size > 0) {
        pct = (double)s->downloaded_bytes * 100.0 / (double)s->total_size;
        if (pct > 100.0) pct = 100.0;
    }

    ant_jb_obj_begin(jb);
    ant_jb_kv_u64(jb, "id", s->id);
    ant_jb_kv_str(jb, "protocol", ant_rpc_protocol_name(s->protocol));
    ant_jb_kv_str(jb, "status", ant_rpc_task_status_str(s->status));
    ant_jb_kv_wstr(jb, "url", s->url);
    ant_jb_kv_wstr(jb, "save_dir", s->save_dir);
    ant_jb_kv_wstr(jb, "filename", s->filename);
    ant_jb_kv_wstr(jb, "full_path", s->full_path);
    ant_jb_kv_u64(jb, "total_size", s->total_size);
    ant_jb_kv_u64(jb, "downloaded_bytes", s->downloaded_bytes);
    ant_jb_kv_dbl(jb, "progress_percent", pct);
    ant_jb_kv_dbl(jb, "speed_bps", s->total_speed_bps);
    ant_jb_kv_dbl(jb, "peak_speed_bps", s->peak_speed_bps);
    ant_jb_kv_u64(jb, "eta_seconds", s->eta_seconds);
    ant_jb_kv_bool(jb, "supports_range", s->supports_range);
    ant_jb_kv_i64(jb, "configured_threads", s->configured_threads);
    ant_jb_kv_i64(jb, "active_threads", s->active_threads);
    ant_jb_kv_u64(jb, "speed_limit_bps", s->speed_limit_bps);
    ant_jb_kv_i64(jb, "segment_count", s->segment_count);
    ant_jb_kv_wstr(jb, "error", s->error_msg);

    if (include_segments) {
        ant_jb_key(jb, "segments");
        ant_jb_arr_begin(jb);
        for (int i = 0; i < s->segment_count && i < ANT_MAX_SEGMENTS; i++) {
            const AntSegment *seg = &s->segments[i];
            ant_jb_obj_begin(jb);
            ant_jb_kv_u64(jb, "id", seg->id);
            ant_jb_kv_u64(jb, "start_offset", seg->start_offset);
            ant_jb_kv_u64(jb, "current_offset", seg->current_offset);
            if (seg->end_offset == UINT64_MAX) ant_jb_kv_null(jb, "end_offset");
            else ant_jb_kv_u64(jb, "end_offset", seg->end_offset);
            ant_jb_kv_str(jb, "state", ant_rpc_seg_state_str(seg->state));
            ant_jb_kv_i64(jb, "owner_thread", seg->owner_thread);
            ant_jb_obj_end(jb);
        }
        ant_jb_arr_end(jb);
    }

    if (include_threads) {
        ant_jb_key(jb, "threads");
        ant_jb_arr_begin(jb);
        int tcnt = s->configured_threads;
        if (tcnt > ANT_MAX_THREADS) tcnt = ANT_MAX_THREADS;
        for (int i = 0; i < tcnt; i++) {
            const AntThreadSnapshot *ts = &s->threads[i];
            ant_jb_obj_begin(jb);
            ant_jb_kv_i64(jb, "index", ts->index);
            ant_jb_kv_str(jb, "state", ant_rpc_thread_state_str(ts->state));
            ant_jb_kv_i64(jb, "active_segment", ts->active_seg_idx);
            ant_jb_kv_u64(jb, "total_bytes", ts->total_bytes);
            ant_jb_kv_dbl(jb, "speed_bps", ts->speed_bps);
            ant_jb_kv_i64(jb, "retry_count", ts->retry_count);
            ant_jb_kv_i64(jb, "segments_completed", ts->segments_completed);
            ant_jb_kv_wstr(jb, "status_text", ts->status_text);
            ant_jb_obj_end(jb);
        }
        ant_jb_arr_end(jb);
    }

    ant_jb_obj_end(jb);
}

void ant_rpc_write_global_stats(AntJsonBuf *jb, const AntGlobalStats *st) {
    ant_jb_obj_begin(jb);
    ant_jb_kv_dbl(jb, "total_speed_bps", st->total_bps);
    ant_jb_kv_i64(jb, "total_count", st->total_count);
    ant_jb_kv_i64(jb, "active_count", st->active_count);
    ant_jb_kv_i64(jb, "downloading_count", st->downloading_count);
    ant_jb_kv_i64(jb, "paused_count", st->paused_count);
    ant_jb_kv_i64(jb, "completed_count", st->completed_count);
    ant_jb_kv_i64(jb, "error_count", st->error_count);
    ant_jb_kv_dbl(jb, "avg_progress", st->avg_progress);
    ant_jb_obj_end(jb);
}

static void write_settings_obj(AntJsonBuf *jb, const AntSettings *s) {
    ant_jb_obj_begin(jb);
    ant_jb_kv_wstr(jb, "save_dir", s->save_dir);
    ant_jb_kv_i64(jb, "threads", s->default_threads);
    ant_jb_kv_wstr(jb, "language", ant_i18n_lang_code(s->lang));
    ant_jb_kv_bool(jb, "clipboard_monitor", s->clipboard_monitor);
    ant_jb_kv_wstr(jb, "clipboard_exts", s->clipboard_exts);
    ant_jb_kv_bool(jb, "basket_visible", s->basket_visible);
    ant_jb_kv_bool(jb, "basket_topmost", s->basket_topmost);
    ant_jb_kv_bool(jb, "show_splash", s->show_splash);
    ant_jb_kv_bool(jb, "auto_check_update", s->auto_check_update);
    ant_jb_obj_end(jb);
}

static char *make_error_resp(int code, const char *kind, const char *msg) {
    AntJsonBuf jb;
    ant_jb_init(&jb, 256);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_bool(&jb, "ok", false);
    ant_jb_key(&jb, "error");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_i64(&jb, "code", code);
    ant_jb_kv_str(&jb, "kind", kind ? kind : "error");
    ant_jb_kv_str(&jb, "message", msg ? msg : "unknown error");
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    return ant_jb_detach(&jb, NULL);
}

static char *make_werror_resp(int code, const char *kind, const wchar_t *wmsg) {
    char utf8[512];
    ant_wide_to_utf8(wmsg ? wmsg : L"unknown error", utf8, sizeof(utf8));
    return make_error_resp(code, kind, utf8);
}

char *ant_rpc_dispatch(AntTaskManager *mgr,
                       const char *req_json,
                       size_t req_len,
                       const char *runtime_mode) {
    if (!mgr) return make_error_resp(ANT_RPC_ERR_INTERNAL, "internal", "Task manager not initialized");

    char parse_err[160] = {0};
    AntJsonVal *root = ant_json_parse(req_json, req_len, parse_err, sizeof(parse_err));
    if (!root) {
        return make_error_resp(ANT_RPC_ERR_PARSE, "parse_error", parse_err[0] ? parse_err : "Invalid JSON");
    }
    if (root->type != ANT_JSON_OBJECT) {
        ant_json_free(root);
        return make_error_resp(ANT_RPC_ERR_INVALID_REQ, "invalid_request", "Request must be a JSON object");
    }

    const char *method = ant_json_get_str(root, "method", NULL);
    const AntJsonVal *params = ant_json_obj_get(root, "params");
    if (!method || !method[0]) {
        ant_json_free(root);
        return make_error_resp(ANT_RPC_ERR_INVALID_REQ, "invalid_request", "Missing 'method' string");
    }
    if (params && params->type != ANT_JSON_OBJECT) {
        ant_json_free(root);
        return make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "'params' must be a JSON object");
    }

    const char *mode_str = (runtime_mode && runtime_mode[0]) ? runtime_mode : "standalone";
    char *reply = NULL;

    if (strcmp(method, "ping") == 0) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 256);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", true);
        ant_jb_key(&jb, "result");
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "pong", true);
        ant_jb_kv_str(&jb, "app", ANT_BRAND_EN_A);
        ant_jb_kv_str(&jb, "version", ANT_BRAND_VERSION_A);
        ant_jb_kv_u64(&jb, "pid", (uint64_t)GetCurrentProcessId());
        ant_jb_kv_str(&jb, "mode", mode_str);
        ant_jb_obj_end(&jb);
        ant_jb_obj_end(&jb);
        reply = ant_jb_detach(&jb, NULL);
    } else if (strcmp(method, "url.probe") == 0) {
        wchar_t url[ANT_MAX_URL] = {0};
        if (!params || !ant_json_get_wstr(params, "url", url, ANT_MAX_URL) || !url[0]) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: url");
        } else if (!ant_protocol_is_supported_uri(url)) {
            reply = make_error_resp(ANT_RPC_ERR_UNSUPPORTED_URL, "unsupported_url", "Unsupported URL protocol (supported: http, https, ed2k)");
        } else {
            AntUrlProbeInfo info;
            if (!ant_tm_probe_url(url, &info)) {
                reply = make_werror_resp(ANT_RPC_ERR_PROBE_FAILED, "probe_failed", info.error_msg);
            } else {
                AntJsonBuf jb;
                ant_jb_init(&jb, 512);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                ant_jb_obj_begin(&jb);
                ant_jb_kv_str(&jb, "protocol", ant_rpc_protocol_name(info.protocol));
                ant_jb_kv_wstr(&jb, "url", info.url);
                ant_jb_kv_wstr(&jb, "final_url", info.final_url);
                ant_jb_kv_wstr(&jb, "filename", info.filename);
                ant_jb_kv_u64(&jb, "total_size", info.total_size);
                ant_jb_kv_bool(&jb, "has_size", info.has_size);
                ant_jb_kv_bool(&jb, "supports_range", info.supports_range);
                ant_jb_kv_u64(&jb, "http_status", info.http_status);
                ant_jb_kv_str(&jb, "etag", info.etag);
                ant_jb_kv_str(&jb, "last_modified", info.last_modified);
                ant_jb_kv_wstr(&jb, "content_hash", info.content_hash_hex);
                ant_jb_obj_end(&jb);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
            }
        }
    } else if (strcmp(method, "task.add") == 0) {
        wchar_t url[ANT_MAX_URL] = {0};
        wchar_t save_dir[MAX_PATH] = {0};
        wchar_t filename[MAX_PATH] = {0};
        int64_t threads = 0;
        uint64_t speed_limit = 0;
        bool auto_start = true;

        if (!params || !ant_json_get_wstr(params, "url", url, ANT_MAX_URL) || !url[0]) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: url");
        } else if (!ant_protocol_is_supported_uri(url)) {
            reply = make_error_resp(ANT_RPC_ERR_UNSUPPORTED_URL, "unsupported_url", "Unsupported URL protocol (supported: http, https, ed2k)");
        } else {
            ant_json_get_wstr(params, "save_dir", save_dir, MAX_PATH);
            ant_json_get_wstr(params, "filename", filename, MAX_PATH);
            ant_json_get_i64(params, "threads", &threads);
            if (!ant_json_get_u64(params, "speed_limit_bps", &speed_limit)) {
                const char *lim_str = ant_json_get_str(params, "speed_limit", NULL);
                if (lim_str) ant_rpc_parse_speed_limit(lim_str, &speed_limit);
            }
            ant_json_get_bool(params, "auto_start", &auto_start);

            AntTaskSnapshot snap;
            if (!ant_tm_add_task(mgr, url,
                                 save_dir[0] ? save_dir : NULL,
                                 filename[0] ? filename : NULL,
                                 (int)threads, speed_limit, auto_start, &snap)) {
                reply = make_error_resp(ANT_RPC_ERR_MAX_TASKS, "max_tasks", "Failed to add task (max task limit reached or invalid input)");
            } else {
                AntJsonBuf jb;
                ant_jb_init(&jb, 1024);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                ant_rpc_write_task_snapshot(&jb, &snap, false, false);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
            }
        }
    } else if (strcmp(method, "task.list") == 0) {
        const char *st_str = params ? ant_json_get_str(params, "status", "all") : "all";
        AntCategory cat = CAT_ALL;
        if (!ant_rpc_parse_category(st_str, &cat)) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Invalid status filter");
        } else {
            AntTaskSnapshot *snaps = (AntTaskSnapshot *)calloc(ANT_MAX_TASKS, sizeof(AntTaskSnapshot));
            if (!snaps) {
                reply = make_error_resp(ANT_RPC_ERR_INTERNAL, "oom", "Out of memory");
            } else {
                int count = ant_tm_snapshot_list(mgr, cat, snaps, ANT_MAX_TASKS);
                AntGlobalStats stats;
                ant_tm_get_global_stats(mgr, &stats);

                AntJsonBuf jb;
                ant_jb_init(&jb, 2048);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                ant_jb_obj_begin(&jb);
                ant_jb_kv_i64(&jb, "count", count);
                ant_jb_key(&jb, "stats");
                ant_rpc_write_global_stats(&jb, &stats);
                ant_jb_key(&jb, "tasks");
                ant_jb_arr_begin(&jb);
                for (int i = 0; i < count; i++) {
                    ant_rpc_write_task_snapshot(&jb, &snaps[i], false, false);
                }
                ant_jb_arr_end(&jb);
                ant_jb_obj_end(&jb);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
                free(snaps);
            }
        }
    } else if (strcmp(method, "task.get") == 0) {
        uint64_t tid = 0;
        bool inc_seg = false, inc_thr = false;
        if (!params || !ant_json_get_u64(params, "task_id", &tid) || tid == 0) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: task_id");
        } else {
            ant_json_get_bool(params, "include_segments", &inc_seg);
            ant_json_get_bool(params, "include_threads", &inc_thr);
            AntTaskSnapshot snap;
            if (!ant_tm_snapshot_task(mgr, (uint32_t)tid, &snap)) {
                reply = make_error_resp(ANT_RPC_ERR_NOT_FOUND, "not_found", "Task not found");
            } else {
                AntJsonBuf jb;
                ant_jb_init(&jb, 2048);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                ant_rpc_write_task_snapshot(&jb, &snap, inc_seg, inc_thr);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
            }
        }
    } else if (strcmp(method, "task.control") == 0) {
        const char *action = params ? ant_json_get_str(params, "action", NULL) : NULL;
        uint64_t tid = 0;
        if (!action || !action[0]) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: action");
        } else if (strcmp(action, "start_all") == 0) {
            int n = ant_tm_start_all(mgr);
            AntJsonBuf jb;
            ant_jb_init(&jb, 256);
            ant_jb_obj_begin(&jb);
            ant_jb_kv_bool(&jb, "ok", true);
            ant_jb_key(&jb, "result");
            ant_jb_obj_begin(&jb);
            ant_jb_kv_str(&jb, "action", action);
            ant_jb_kv_i64(&jb, "affected", n);
            ant_jb_obj_end(&jb);
            ant_jb_obj_end(&jb);
            reply = ant_jb_detach(&jb, NULL);
        } else if (strcmp(action, "pause_all") == 0) {
            int n = ant_tm_pause_all(mgr);
            AntJsonBuf jb;
            ant_jb_init(&jb, 256);
            ant_jb_obj_begin(&jb);
            ant_jb_kv_bool(&jb, "ok", true);
            ant_jb_key(&jb, "result");
            ant_jb_obj_begin(&jb);
            ant_jb_kv_str(&jb, "action", action);
            ant_jb_kv_i64(&jb, "affected", n);
            ant_jb_obj_end(&jb);
            ant_jb_obj_end(&jb);
            reply = ant_jb_detach(&jb, NULL);
        } else if (strcmp(action, "start") == 0 || strcmp(action, "resume") == 0 ||
                   strcmp(action, "pause") == 0 || strcmp(action, "restart") == 0) {
            if (!ant_json_get_u64(params, "task_id", &tid) || tid == 0) {
                reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: task_id");
            } else {
                bool ok = false;
                if (strcmp(action, "pause") == 0)        ok = ant_tm_pause_task(mgr, (uint32_t)tid);
                else if (strcmp(action, "restart") == 0) ok = ant_tm_restart_task(mgr, (uint32_t)tid);
                else                                     ok = ant_tm_start_task(mgr, (uint32_t)tid);

                if (!ok) {
                    reply = make_error_resp(ANT_RPC_ERR_NOT_FOUND, "not_found", "Task not found");
                } else {
                    AntTaskSnapshot snap;
                    bool has_snap = ant_tm_snapshot_task(mgr, (uint32_t)tid, &snap);
                    AntJsonBuf jb;
                    ant_jb_init(&jb, 1024);
                    ant_jb_obj_begin(&jb);
                    ant_jb_kv_bool(&jb, "ok", true);
                    ant_jb_key(&jb, "result");
                    ant_jb_obj_begin(&jb);
                    ant_jb_kv_str(&jb, "action", action);
                    ant_jb_kv_u64(&jb, "task_id", tid);
                    if (has_snap) {
                        ant_jb_key(&jb, "task");
                        ant_rpc_write_task_snapshot(&jb, &snap, false, false);
                    }
                    ant_jb_obj_end(&jb);
                    ant_jb_obj_end(&jb);
                    reply = ant_jb_detach(&jb, NULL);
                }
            }
        } else {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params",
                                    "Unknown action (expected: start, pause, restart, start_all, pause_all)");
        }
    } else if (strcmp(method, "task.remove") == 0) {
        uint64_t tid = 0;
        bool delete_files = false;
        if (!params || !ant_json_get_u64(params, "task_id", &tid) || tid == 0) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: task_id");
        } else {
            ant_json_get_bool(params, "delete_files", &delete_files);
            if (!ant_tm_remove_task(mgr, (uint32_t)tid, delete_files)) {
                reply = make_error_resp(ANT_RPC_ERR_NOT_FOUND, "not_found", "Task not found");
            } else {
                AntJsonBuf jb;
                ant_jb_init(&jb, 256);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                ant_jb_obj_begin(&jb);
                ant_jb_kv_u64(&jb, "task_id", tid);
                ant_jb_kv_bool(&jb, "removed", true);
                ant_jb_kv_bool(&jb, "deleted_files", delete_files);
                ant_jb_obj_end(&jb);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
            }
        }
    } else if (strcmp(method, "task.logs") == 0) {
        uint64_t tid = 0;
        int64_t limit = 50;
        int64_t thr_filter = -2; /* -2 = all, -1 = engine, 0..15 = thread */
        if (!params || !ant_json_get_u64(params, "task_id", &tid) || tid == 0) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing required parameter: task_id");
        } else {
            ant_json_get_i64(params, "limit", &limit);
            ant_json_get_i64(params, "thread_index", &thr_filter);
            if (limit < 1) limit = 1;
            if (limit > ANT_LOG_CAPACITY) limit = ANT_LOG_CAPACITY;

            AntLogEntry *entries = (AntLogEntry *)calloc(ANT_LOG_CAPACITY, sizeof(AntLogEntry));
            if (!entries) {
                reply = make_error_resp(ANT_RPC_ERR_INTERNAL, "oom", "Out of memory");
            } else {
                int total = 0;
                if (!ant_tm_copy_task_logs(mgr, (uint32_t)tid, entries, ANT_LOG_CAPACITY, (int)thr_filter, &total)) {
                    reply = make_error_resp(ANT_RPC_ERR_NOT_FOUND, "not_found", "Task not found");
                } else {
                    int start = (total > (int)limit) ? (total - (int)limit) : 0;
                    AntJsonBuf jb;
                    ant_jb_init(&jb, 2048);
                    ant_jb_obj_begin(&jb);
                    ant_jb_kv_bool(&jb, "ok", true);
                    ant_jb_key(&jb, "result");
                    ant_jb_obj_begin(&jb);
                    ant_jb_kv_u64(&jb, "task_id", tid);
                    ant_jb_kv_i64(&jb, "count", total - start);
                    ant_jb_key(&jb, "logs");
                    ant_jb_arr_begin(&jb);
                    for (int i = start; i < total; i++) {
                        const AntLogEntry *e = &entries[i];
                        char ts[32];
                        snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u:%02u.%03u",
                                 e->ts.wYear, e->ts.wMonth, e->ts.wDay,
                                 e->ts.wHour, e->ts.wMinute, e->ts.wSecond, e->ts.wMilliseconds);
                        ant_jb_obj_begin(&jb);
                        ant_jb_kv_u64(&jb, "seq", e->seq);
                        ant_jb_kv_str(&jb, "timestamp", ts);
                        ant_jb_kv_i64(&jb, "thread_index", e->thread_idx);
                        ant_jb_kv_str(&jb, "level", ant_rpc_log_level_str(e->level));
                        ant_jb_kv_wstr(&jb, "message", e->msg);
                        ant_jb_obj_end(&jb);
                    }
                    ant_jb_arr_end(&jb);
                    ant_jb_obj_end(&jb);
                    ant_jb_obj_end(&jb);
                    reply = ant_jb_detach(&jb, NULL);
                }
                free(entries);
            }
        }
    } else if (strcmp(method, "stats.get") == 0) {
        AntGlobalStats st;
        AntSettings cfg;
        ant_tm_get_global_stats(mgr, &st);
        ant_tm_get_settings(mgr, &cfg);

        AntJsonBuf jb;
        ant_jb_init(&jb, 1024);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", true);
        ant_jb_key(&jb, "result");
        ant_jb_obj_begin(&jb);
        ant_jb_kv_str(&jb, "app", ANT_BRAND_EN_A);
        ant_jb_kv_str(&jb, "version", ANT_BRAND_VERSION_A);
        ant_jb_kv_str(&jb, "mode", mode_str);
        ant_jb_kv_wstr(&jb, "default_save_dir", cfg.save_dir);
        ant_jb_kv_i64(&jb, "default_threads", cfg.default_threads);
        ant_jb_kv_dbl(&jb, "total_speed_bps", st.total_bps);
        ant_jb_kv_i64(&jb, "total_count", st.total_count);
        ant_jb_kv_i64(&jb, "active_count", st.active_count);
        ant_jb_kv_i64(&jb, "downloading_count", st.downloading_count);
        ant_jb_kv_i64(&jb, "paused_count", st.paused_count);
        ant_jb_kv_i64(&jb, "completed_count", st.completed_count);
        ant_jb_kv_i64(&jb, "error_count", st.error_count);
        ant_jb_kv_dbl(&jb, "avg_progress", st.avg_progress);

        ant_jb_key(&jb, "protocols");
        ant_jb_arr_begin(&jb);
        int pcnt = ant_protocol_count();
        for (int i = 0; i < pcnt; i++) {
            const AntProtocolHandler *h = ant_protocol_get_at(i);
            if (h && h->name) ant_jb_str(&jb, h->name);
        }
        ant_jb_arr_end(&jb);
        ant_jb_obj_end(&jb);
        ant_jb_obj_end(&jb);
        reply = ant_jb_detach(&jb, NULL);
    } else if (strcmp(method, "config.get") == 0) {
        AntSettings cfg;
        ant_tm_get_settings(mgr, &cfg);
        AntJsonBuf jb;
        ant_jb_init(&jb, 512);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", true);
        ant_jb_key(&jb, "result");
        write_settings_obj(&jb, &cfg);
        ant_jb_obj_end(&jb);
        reply = ant_jb_detach(&jb, NULL);
    } else if (strcmp(method, "config.set") == 0) {
        if (!params) {
            reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", "Missing params object");
        } else {
            AntSettings cfg;
            ant_tm_get_settings(mgr, &cfg);
            bool valid = true;
            char err_msg[128] = {0};

            wchar_t wtmp[512];
            int64_t itmp = 0;
            bool btmp = false;

            if (ant_json_get_wstr(params, "save_dir", wtmp, MAX_PATH)) {
                if (wtmp[0] == L'\0') {
                    valid = false;
                    ant_strcpy(err_msg, sizeof(err_msg), "save_dir cannot be empty");
                } else {
                    ant_wstrcpy(cfg.save_dir, MAX_PATH, wtmp);
                }
            }
            if (valid && ant_json_get_i64(params, "threads", &itmp)) {
                if (itmp < 1 || itmp > ANT_MAX_THREADS) {
                    valid = false;
                    ant_strcpy(err_msg, sizeof(err_msg), "threads must be between 1 and 16");
                } else {
                    cfg.default_threads = (int)itmp;
                }
            }
            if (valid && ant_json_get_wstr(params, "language", wtmp, 32)) {
                AntLang lang = cfg.lang;
                if (!ant_i18n_parse_code(wtmp, &lang)) {
                    valid = false;
                    ant_strcpy(err_msg, sizeof(err_msg), "unsupported language (use zh-CN or en-US)");
                } else {
                    cfg.lang = lang;
                }
            }
            if (valid && ant_json_get_bool(params, "clipboard_monitor", &btmp)) {
                cfg.clipboard_monitor = btmp;
            }
            if (valid && ant_json_get_wstr(params, "clipboard_exts", wtmp, 512)) {
                ant_wstrcpy(cfg.clipboard_exts, 512, wtmp);
            }
            if (valid && ant_json_get_bool(params, "basket_visible", &btmp)) {
                cfg.basket_visible = btmp;
            }
            if (valid && ant_json_get_bool(params, "basket_topmost", &btmp)) {
                cfg.basket_topmost = btmp;
            }
            if (valid && ant_json_get_bool(params, "show_splash", &btmp)) {
                cfg.show_splash = btmp;
            }
            if (valid && ant_json_get_bool(params, "auto_check_update", &btmp)) {
                cfg.auto_check_update = btmp;
            }

            if (!valid) {
                reply = make_error_resp(ANT_RPC_ERR_INVALID_PARAMS, "invalid_params", err_msg);
            } else {
                ant_tm_set_settings(mgr, &cfg, mgr->persist_tasks);
                AntJsonBuf jb;
                ant_jb_init(&jb, 512);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_bool(&jb, "ok", true);
                ant_jb_key(&jb, "result");
                write_settings_obj(&jb, &cfg);
                ant_jb_obj_end(&jb);
                reply = ant_jb_detach(&jb, NULL);
            }
        }
    } else if (strcmp(method, "update.check") == 0) {
        wchar_t api_url[ANT_MAX_URL] = {0};
        wchar_t cur_ver[64] = {0};
        if (params) {
            ant_json_get_wstr(params, "api_url", api_url, ANT_MAX_URL);
            ant_json_get_wstr(params, "current_version", cur_ver, 64);
        }

        AntUpdateCheckResult chk;
        if (!ant_updater_check_sync(api_url[0] ? api_url : NULL,
                                    cur_ver[0] ? cur_ver : ANT_BRAND_VERSION, &chk)) {
            wchar_t werr[256] = {0};
            ant_updater_format_error(chk.error, chk.http_status, chk.win_error, werr, 256);
            reply = make_werror_resp(ANT_RPC_ERR_INTERNAL, "update_check_failed",
                                     werr[0] ? werr : L"Update check failed");
        } else {
            AntJsonBuf jb;
            ant_jb_init(&jb, 1024);
            ant_jb_obj_begin(&jb);
            ant_jb_kv_bool(&jb, "ok", true);
            ant_jb_key(&jb, "result");
            ant_jb_obj_begin(&jb);
            ant_jb_kv_wstr(&jb, "current_version", cur_ver[0] ? cur_ver : ANT_BRAND_VERSION);
            ant_jb_kv_bool(&jb, "has_update", chk.has_update);
            ant_jb_kv_wstr(&jb, "tag_name", chk.info.tag_name);
            ant_jb_kv_wstr(&jb, "release_name", chk.info.release_name);
            ant_jb_kv_wstr(&jb, "published_at", chk.info.published_at);
            ant_jb_kv_wstr(&jb, "html_url", chk.info.html_url);
            ant_jb_kv_wstr(&jb, "release_notes", chk.info.release_notes);

            ant_jb_key(&jb, "gui_asset");
            if (chk.info.asset_url[0]) {
                ant_jb_obj_begin(&jb);
                ant_jb_kv_wstr(&jb, "name", chk.info.asset_name);
                ant_jb_kv_wstr(&jb, "url", chk.info.asset_url);
                ant_jb_kv_u64(&jb, "size", chk.info.asset_size);
                ant_jb_kv_str(&jb, "sha256", chk.info.asset_sha256);
                ant_jb_obj_end(&jb);
            } else {
                ant_jb_null(&jb);
            }

            ant_jb_key(&jb, "cli_asset");
            if (chk.info.cli_asset_url[0]) {
                ant_jb_obj_begin(&jb);
                ant_jb_kv_wstr(&jb, "name", chk.info.cli_asset_name);
                ant_jb_kv_wstr(&jb, "url", chk.info.cli_asset_url);
                ant_jb_kv_u64(&jb, "size", chk.info.cli_asset_size);
                ant_jb_kv_str(&jb, "sha256", chk.info.cli_asset_sha256);
                ant_jb_obj_end(&jb);
            } else {
                ant_jb_null(&jb);
            }

            ant_jb_kv_wstr(&jb, "checksum_asset", chk.info.checksum_asset_name);
            ant_jb_obj_end(&jb);
            ant_jb_obj_end(&jb);
            reply = ant_jb_detach(&jb, NULL);
        }
    } else {
        reply = make_error_resp(ANT_RPC_ERR_METHOD_NOT_FOUND, "method_not_found", "Unknown RPC method");
    }

    ant_json_free(root);
    return reply ? reply : make_error_resp(ANT_RPC_ERR_INTERNAL, "oom", "Out of memory");
}
