#include "core/proto_hls.h"
#include "core/http_client.h"
#include "core/sidecar.h"
#include "core/storage.h"
#include "core/task.h"
#include "util/crc32.h"
#include "util/media_detect.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define HLS_MAX_KEY_CACHE 16
#define HLS_MAX_SEG_RETRIES 3

typedef struct {
    char    uri[ANT_MAX_URL];
    uint8_t key[16];
} HlsKeyCacheEntry;

typedef struct {
    CRITICAL_SECTION key_lock;
    HlsKeyCacheEntry key_cache[HLS_MAX_KEY_CACHE];
    int              key_cache_count;

    /* VOD concurrent download state */
    AntTask                 *task;
    const AntHlsMedia       *media;
    wchar_t                  work_dir[MAX_PATH];
    volatile LONG            next_seg_idx;
    volatile LONG            completed_segs;
    volatile LONG            failed_segs;
    int                      total_segs;
    int                      ui_bucket_count;
    bool                     has_error;
    wchar_t                  first_error[256];
} HlsRuntimeCtx;

static bool hls_fetch_text(const char *url_utf8, volatile LONG *cancel_flag,
                           char **out_text, wchar_t *err_out, size_t err_cap) {
    wchar_t wurl[ANT_MAX_URL];
    ant_utf8_to_wide(url_utf8, wurl, ANT_MAX_URL);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!ant_http_fetch_buffer(wurl, false, 0, 0, cancel_flag, &buf, &len,
                               NULL, NULL, 0, err_out, err_cap)) {
        return false;
    }
    *out_text = (char *)buf;
    return true;
}

bool ant_hls_probe_url(const wchar_t *url, volatile LONG *cancel_flag,
                       AntHlsProbeInfo *out, wchar_t *err_out, size_t err_cap) {
    if (!url || !out) return false;
    memset(out, 0, sizeof(*out));
    if (err_out && err_cap > 0) err_out[0] = L'\0';

    char url_u8[ANT_MAX_URL];
    ant_wide_to_utf8(url, url_u8, sizeof(url_u8));

    char *text = NULL;
    if (!hls_fetch_text(url_u8, cancel_flag, &text, err_out, err_cap)) {
        return false;
    }

    if (!ant_hls_is_master(text)) {
        AntHlsMedia media;
        if (!ant_hls_parse_media(text, url_u8, &media)) {
            free(text);
            if (err_out) ant_wstrcpy(err_out, err_cap, L"Invalid M3U8 playlist");
            return false;
        }
        free(text);
        out->is_master = false;
        out->is_live = !media.endlist;
        out->has_drm = media.has_drm;
        ant_strcpy(out->drm_info, sizeof(out->drm_info), media.drm_info);
        out->duration_secs = media.total_duration;
        out->segment_count = media.segment_count;
        ant_strcpy(out->direct_media_url, sizeof(out->direct_media_url), url_u8);
        ant_hls_media_free(&media);
        return true;
    }

    /* Master playlist */
    if (!ant_hls_parse_master(text, url_u8, &out->master)) {
        free(text);
        if (err_out) ant_wstrcpy(err_out, err_cap, L"M3U8 master playlist has no variants");
        return false;
    }
    free(text);
    out->is_master = true;
    out->has_drm = out->master.has_drm;
    ant_strcpy(out->drm_info, sizeof(out->drm_info), out->master.drm_info);

    /* Probe highest-quality variant media playlist for duration, live status, and DRM */
    if (out->master.variant_count > 0) {
        char *top_text = NULL;
        if (hls_fetch_text(out->master.variants[0].uri, cancel_flag, &top_text, err_out, err_cap)) {
            AntHlsMedia top_media;
            if (ant_hls_parse_media(top_text, out->master.variants[0].uri, &top_media)) {
                out->is_live = !top_media.endlist;
                out->duration_secs = top_media.total_duration;
                out->segment_count = top_media.segment_count;
                if (top_media.has_drm && !out->has_drm) {
                    out->has_drm = true;
                    ant_strcpy(out->drm_info, sizeof(out->drm_info), top_media.drm_info);
                }
                if (!out->is_live && top_media.total_duration > 0.0) {
                    ant_hls_estimate_variant_sizes(&out->master, top_media.total_duration);
                }
                ant_hls_media_free(&top_media);
            }
            free(top_text);
        }
    }

    return true;
}

static bool hls_get_aes_key(HlsRuntimeCtx *ctx, const char *key_uri, volatile LONG *cancel_flag,
                            uint8_t out_key[16], wchar_t *err_out, size_t err_cap) {
    EnterCriticalSection(&ctx->key_lock);
    for (int i = 0; i < ctx->key_cache_count; i++) {
        if (strcmp(ctx->key_cache[i].uri, key_uri) == 0) {
            memcpy(out_key, ctx->key_cache[i].key, 16);
            LeaveCriticalSection(&ctx->key_lock);
            return true;
        }
    }
    LeaveCriticalSection(&ctx->key_lock);

    wchar_t wuri[ANT_MAX_URL];
    ant_utf8_to_wide(key_uri, wuri, ANT_MAX_URL);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!ant_http_fetch_buffer(wuri, false, 0, 0, cancel_flag, &buf, &len,
                               NULL, NULL, 0, err_out, err_cap)) {
        return false;
    }
    if (len != 16) {
        free(buf);
        if (err_out) ant_wstrcpy(err_out, err_cap, L"Invalid AES-128 key length");
        return false;
    }
    memcpy(out_key, buf, 16);
    free(buf);

    EnterCriticalSection(&ctx->key_lock);
    if (ctx->key_cache_count < HLS_MAX_KEY_CACHE) {
        ant_strcpy(ctx->key_cache[ctx->key_cache_count].uri, ANT_MAX_URL, key_uri);
        memcpy(ctx->key_cache[ctx->key_cache_count].key, out_key, 16);
        ctx->key_cache_count++;
    }
    LeaveCriticalSection(&ctx->key_lock);
    return true;
}

static bool hls_download_and_decrypt_segment(HlsRuntimeCtx *ctx, const AntHlsSegment *seg,
                                             volatile LONG *cancel_flag,
                                             uint8_t **out_data, size_t *out_len,
                                             wchar_t *err_out, size_t err_cap) {
    wchar_t wuri[ANT_MAX_URL];
    ant_utf8_to_wide(seg->uri, wuri, ANT_MAX_URL);
    uint8_t *raw = NULL;
    size_t raw_len = 0;
    if (!ant_http_fetch_buffer(wuri, seg->has_byterange, seg->range_offset, seg->range_len,
                               cancel_flag, &raw, &raw_len, NULL, NULL, 0, err_out, err_cap)) {
        return false;
    }

    if (seg->key.active && seg->key.is_aes128) {
        uint8_t key[16];
        if (!hls_get_aes_key(ctx, seg->key.uri, cancel_flag, key, err_out, err_cap)) {
            free(raw);
            return false;
        }
        uint8_t iv[16];
        if (seg->key.has_iv) memcpy(iv, seg->key.iv, 16);
        else ant_hls_seq_to_iv(seg->seq, iv);

        uint8_t *plain = (uint8_t *)malloc(raw_len + 16);
        size_t plain_len = 0;
        if (!plain || !ant_hls_aes128_cbc_decrypt(key, iv, raw, raw_len, plain, &plain_len)) {
            free(plain);
            free(raw);
            if (err_out) ant_wstrcpy(err_out, err_cap, L"HLS AES-128 segment decryption failed");
            return false;
        }
        free(raw);
        *out_data = plain;
        *out_len = plain_len;
        return true;
    }

    *out_data = raw;
    *out_len = raw_len;
    return true;
}

static bool write_buffer_atomic(const wchar_t *path, const uint8_t *data, size_t len) {
    wchar_t tmp[MAX_PATH + 16];
    swprintf(tmp, MAX_PATH + 16, L"%ls.tmp", path);
    HANDLE h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    size_t off = 0;
    bool ok = true;
    while (off < len) {
        DWORD chunk = (len - off > 1048576U) ? 1048576U : (DWORD)(len - off);
        DWORD w = 0;
        if (!WriteFile(h, data + off, chunk, &w, NULL) || w != chunk) {
            ok = false;
            break;
        }
        off += w;
    }
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp);
        return false;
    }
    if (!MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp);
        return false;
    }
    return true;
}

static void hls_remove_dir(const wchar_t *dir) {
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t full[MAX_PATH];
            swprintf(full, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
            DeleteFileW(full);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

typedef struct {
    HlsRuntimeCtx *ctx;
    int            thread_idx;
} HlsWorkerArgs;

static unsigned __stdcall hls_vod_worker_proc(void *param) {
    HlsWorkerArgs *wa = (HlsWorkerArgs *)param;
    HlsRuntimeCtx *ctx = wa->ctx;
    int tid = wa->thread_idx;
    AntTask *task = ctx->task;
    free(wa);

    while (InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0) {
        LONG idx = InterlockedIncrement(&ctx->next_seg_idx) - 1;
        if (idx >= ctx->total_segs) break;

        int bucket = (ctx->ui_bucket_count > 0)
            ? (int)(((uint64_t)idx * (uint64_t)ctx->ui_bucket_count) / (uint64_t)ctx->total_segs)
            : 0;
        if (bucket >= ctx->ui_bucket_count) bucket = ctx->ui_bucket_count - 1;

        wchar_t seg_path[MAX_PATH];
        swprintf(seg_path, MAX_PATH, L"%ls\\seg_%06ld.bin", ctx->work_dir, idx);

        /* Resume check: skip already-downloaded segment file */
        WIN32_FILE_ATTRIBUTE_DATA fad;
        if (GetFileAttributesExW(seg_path, GetFileExInfoStandard, &fad) &&
            !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            (fad.nFileSizeLow > 0 || fad.nFileSizeHigh > 0)) {
            uint64_t existing = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            InterlockedIncrement(&ctx->completed_segs);
            EnterCriticalSection(&task->lock);
            task->recorded_bytes += existing;
            task->threads[tid].segments_completed++;
            if (bucket >= 0 && bucket < task->segment_count) {
                task->segments[bucket].current_offset++;
                if (task->segments[bucket].current_offset > task->segments[bucket].end_offset) {
                    task->segments[bucket].state = SEG_DONE;
                }
            }
            LeaveCriticalSection(&task->lock);
            continue;
        }

        EnterCriticalSection(&task->lock);
        task->threads[tid].state = THR_DOWNLOADING;
        task->threads[tid].active_seg_idx = bucket;
        swprintf(task->threads[tid].status_text, 96, L"HLS #%ld/%d", idx + 1, ctx->total_segs);
        if (bucket >= 0 && bucket < task->segment_count && task->segments[bucket].state == SEG_PENDING) {
            task->segments[bucket].state = SEG_ACTIVE;
            task->segments[bucket].owner_thread = tid;
        }
        LeaveCriticalSection(&task->lock);

        bool seg_ok = false;
        wchar_t err[256] = {0};
        for (int attempt = 0; attempt < HLS_MAX_SEG_RETRIES; attempt++) {
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) break;
            uint8_t *data = NULL;
            size_t data_len = 0;
            if (hls_download_and_decrypt_segment(ctx, &ctx->media->segments[idx],
                                                 &task->cancel_flag, &data, &data_len, err, 256)) {
                if (write_buffer_atomic(seg_path, data, data_len)) {
                    seg_ok = true;
                    InterlockedIncrement(&ctx->completed_segs);
                    EnterCriticalSection(&task->lock);
                    task->recorded_bytes += (uint64_t)data_len;
                    task->threads[tid].total_bytes += (uint64_t)data_len;
                    task->threads[tid].segments_completed++;
                    if (bucket >= 0 && bucket < task->segment_count) {
                        task->segments[bucket].current_offset++;
                        if (task->segments[bucket].current_offset > task->segments[bucket].end_offset) {
                            task->segments[bucket].state = SEG_DONE;
                        }
                    }
                    LeaveCriticalSection(&task->lock);
                    ant_speed_meter_add_bytes(&task->threads[tid].speed, (uint64_t)data_len);
                    ant_speed_meter_add_bytes(&task->total_speed, (uint64_t)data_len);
                } else {
                    ant_wstrcpy(err, 256, L"Failed to write HLS segment to disk");
                }
                free(data);
                if (seg_ok) break;
            }
            if (attempt + 1 < HLS_MAX_SEG_RETRIES && InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0) {
                EnterCriticalSection(&task->lock);
                task->threads[tid].retry_count = attempt + 1;
                task->threads[tid].state = THR_RETRY_WAIT;
                LeaveCriticalSection(&task->lock);
                Sleep((DWORD)(500 * (attempt + 1)));
            }
        }

        if (!seg_ok && InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0) {
            InterlockedIncrement(&ctx->failed_segs);
            EnterCriticalSection(&task->lock);
            if (!ctx->has_error) {
                ctx->has_error = true;
                ant_wstrcpy(ctx->first_error, 256, err[0] ? err : L"HLS segment download failed");
            }
            if (bucket >= 0 && bucket < task->segment_count) {
                task->segments[bucket].state = SEG_ERROR;
            }
            LeaveCriticalSection(&task->lock);
            ant_log_add(&task->log, tid, ANT_LOG_ERR, L"HLS seg #%ld failed: %ls", idx + 1, err);
        }
    }

    EnterCriticalSection(&task->lock);
    task->threads[tid].active_seg_idx = -1;
    task->threads[tid].state = (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) ? THR_PAUSED : THR_DONE;
    if (task->active_threads > 0) task->active_threads--;
    LeaveCriticalSection(&task->lock);
    return 0;
}

static bool concat_hls_segments(const wchar_t *work_dir, int count,
                                const uint8_t *init_data, size_t init_len,
                                const wchar_t *out_path, uint64_t *out_bytes) {
    HANDLE hOut = CreateFileW(out_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hOut == INVALID_HANDLE_VALUE) return false;

    uint64_t total_w = 0;
    bool ok = true;
    if (init_data && init_len > 0) {
        DWORD w = 0;
        if (!WriteFile(hOut, init_data, (DWORD)init_len, &w, NULL) || w != init_len) ok = false;
        else total_w += w;
    }

    uint8_t *buf = (uint8_t *)malloc(262144);
    if (!buf) ok = false;

    for (int i = 0; ok && i < count; i++) {
        wchar_t sp[MAX_PATH];
        swprintf(sp, MAX_PATH, L"%ls\\seg_%06d.bin", work_dir, i);
        HANDLE hIn = CreateFileW(sp, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hIn == INVALID_HANDLE_VALUE) {
            ok = false;
            break;
        }
        for (;;) {
            DWORD rd = 0;
            if (!ReadFile(hIn, buf, 262144, &rd, NULL)) { ok = false; break; }
            if (rd == 0) break;
            DWORD wr = 0;
            if (!WriteFile(hOut, buf, rd, &wr, NULL) || wr != rd) { ok = false; break; }
            total_w += wr;
        }
        CloseHandle(hIn);
    }

    free(buf);
    if (ok) FlushFileBuffers(hOut);
    CloseHandle(hOut);
    if (!ok) DeleteFileW(out_path);
    if (out_bytes) *out_bytes = total_w;
    return ok;
}

static bool hls_download_media_to_raw(AntTask *task, const AntHlsMedia *media,
                                      const wchar_t *work_dir, const wchar_t *raw_out,
                                      bool update_ui, uint64_t *out_bytes,
                                      wchar_t *err_out, size_t err_cap) {
    ant_storage_ensure_dir(work_dir);

    /* Optional #EXT-X-MAP init segment */
    uint8_t *init_data = NULL;
    size_t init_len = 0;
    if (media->init_map.present && media->init_map.uri[0]) {
        wchar_t muri[ANT_MAX_URL];
        ant_utf8_to_wide(media->init_map.uri, muri, ANT_MAX_URL);
        if (!ant_http_fetch_buffer(muri, media->init_map.has_byterange,
                                   media->init_map.range_offset, media->init_map.range_len,
                                   &task->cancel_flag, &init_data, &init_len,
                                   NULL, NULL, 0, err_out, err_cap)) {
            return false;
        }
    }

    HlsRuntimeCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    InitializeCriticalSection(&ctx.key_lock);
    ctx.task = task;
    ctx.media = media;
    ant_wstrcpy(ctx.work_dir, MAX_PATH, work_dir);
    ctx.total_segs = media->segment_count;
    ctx.ui_bucket_count = (media->segment_count < ANT_MAX_SEGMENTS) ? media->segment_count : ANT_MAX_SEGMENTS;
    if (ctx.ui_bucket_count < 1) ctx.ui_bucket_count = 1;

    int workers = task->configured_threads;
    if (workers < 1) workers = 1;
    if (workers > ANT_MAX_THREADS) workers = ANT_MAX_THREADS;
    if (workers > media->segment_count) workers = media->segment_count;

    if (update_ui) {
        EnterCriticalSection(&task->lock);
        task->segment_count = ctx.ui_bucket_count;
        task->total_size = (uint64_t)media->segment_count;
        task->recorded_bytes = 0;
        for (int b = 0; b < ctx.ui_bucket_count; b++) {
            uint64_t s0 = ((uint64_t)b * (uint64_t)media->segment_count) / (uint64_t)ctx.ui_bucket_count;
            uint64_t s1 = (((uint64_t)(b + 1) * (uint64_t)media->segment_count) / (uint64_t)ctx.ui_bucket_count);
            if (s1 <= s0) s1 = s0 + 1;
            task->segments[b].id = (uint32_t)(b + 1);
            task->segments[b].start_offset = s0;
            task->segments[b].current_offset = s0;
            task->segments[b].end_offset = s1 - 1;
            task->segments[b].state = SEG_PENDING;
            task->segments[b].owner_thread = -1;
        }
        task->active_threads = 0;
        ant_speed_meter_reset(&task->total_speed);
        for (int i = 0; i < ANT_MAX_THREADS; i++) {
            ant_speed_meter_reset(&task->threads[i].speed);
            task->threads[i].total_bytes = 0;
            task->threads[i].segments_completed = 0;
            task->threads[i].state = (i < workers) ? THR_CONNECTING : THR_IDLE;
        }
        LeaveCriticalSection(&task->lock);
    }

    HANDLE handles[ANT_MAX_THREADS];
    int spawned = 0;
    for (int i = 0; i < workers; i++) {
        HlsWorkerArgs *wa = (HlsWorkerArgs *)malloc(sizeof(HlsWorkerArgs));
        if (!wa) continue;
        wa->ctx = &ctx;
        wa->thread_idx = i;
        uintptr_t ht = _beginthreadex(NULL, 0, hls_vod_worker_proc, wa, 0, NULL);
        if (ht) {
            handles[spawned++] = (HANDLE)ht;
            EnterCriticalSection(&task->lock);
            task->active_threads++;
            LeaveCriticalSection(&task->lock);
        } else {
            free(wa);
        }
    }

    while (spawned > 0) {
        DWORD wr = WaitForMultipleObjects((DWORD)spawned, handles, TRUE, 200);
        EnterCriticalSection(&task->lock);
        ant_speed_meter_tick(&task->total_speed);
        for (int i = 0; i < workers; i++) ant_speed_meter_tick(&task->threads[i].speed);
        LeaveCriticalSection(&task->lock);
        if (wr == WAIT_OBJECT_0) break;
    }
    for (int i = 0; i < spawned; i++) CloseHandle(handles[i]);

    bool ok = false;
    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        ok = false;
    } else if (ctx.failed_segs > 0) {
        if (err_out) ant_wstrcpy(err_out, err_cap, ctx.first_error[0] ? ctx.first_error : L"HLS segment download failed");
        ok = false;
    } else {
        ok = concat_hls_segments(work_dir, media->segment_count, init_data, init_len, raw_out, out_bytes);
        if (!ok && err_out) ant_wstrcpy(err_out, err_cap, L"Failed to concatenate HLS segments");
    }

    free(init_data);
    DeleteCriticalSection(&ctx.key_lock);
    return ok;
}

static void hls_finalize_output(AntTask *task, const AntEngineCallbacks *cb,
                                const wchar_t *raw_video, const wchar_t *raw_audio_opt,
                                const wchar_t *work_dir, uint64_t raw_bytes) {
    ant_storage_ensure_dir(task->save_dir);

    wchar_t remux_err[256] = {0};
    bool remuxed = false;
    if (ant_sidecar_find_tool(ANT_TOOL_FFMPEG, NULL, 0, NULL)) {
        wchar_t tmp_mp4[MAX_PATH + 16];
        swprintf(tmp_mp4, MAX_PATH + 16, L"%ls.remux.mp4", task->full_path);
        if (ant_sidecar_ffmpeg_remux(raw_video, raw_audio_opt, tmp_mp4, &task->cancel_flag, remux_err, 256)) {
            if (MoveFileExW(tmp_mp4, task->full_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                remuxed = true;
            } else {
                DeleteFileW(tmp_mp4);
            }
        }
    }

    if (!remuxed) {
        if (!MoveFileExW(raw_video, task->full_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, L"Failed to save finalized HLS file");
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }
    }

    WIN32_FILE_ATTRIBUTE_DATA fad;
    uint64_t final_bytes = raw_bytes;
    if (GetFileAttributesExW(task->full_path, GetFileExInfoStandard, &fad)) {
        final_bytes = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    }

    if (work_dir && work_dir[0]) hls_remove_dir(work_dir);

    EnterCriticalSection(&task->lock);
    task->total_size = final_bytes;
    task->recorded_bytes = final_bytes;
    task->status = TASK_COMPLETED;
    for (int i = 0; i < task->segment_count; i++) task->segments[i].state = SEG_DONE;
    LeaveCriticalSection(&task->lock);
    ant_log_add(&task->log, -1, ANT_LOG_OK, L"HLS download saved: %ls (%llu bytes%ls)",
                task->filename, (unsigned long long)final_bytes,
                remuxed ? L", remuxed MP4" : L", raw stream");
    cb->post_event(task, ANT_EVT_COMPLETED);
}

static void hls_run_live(AntTask *task, const AntEngineCallbacks *cb,
                         const char *media_url, const wchar_t *work_dir) {
    ant_storage_ensure_dir(work_dir);
    wchar_t raw_path[MAX_PATH];
    swprintf(raw_path, MAX_PATH, L"%ls\\live_raw.ts", work_dir);

    HANDLE hOut = CreateFileW(raw_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hOut == INVALID_HANDLE_VALUE) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"Failed to create live recording buffer");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    HlsRuntimeCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    InitializeCriticalSection(&ctx.key_lock);

    EnterCriticalSection(&task->lock);
    task->is_live = true;
    task->total_size = 0;
    task->recorded_bytes = 0;
    task->recorded_secs = 0;
    task->status = TASK_RECORDING;
    task->segment_count = 1;
    task->segments[0].id = 1;
    task->segments[0].start_offset = 0;
    task->segments[0].current_offset = 0;
    task->segments[0].end_offset = UINT64_MAX;
    task->segments[0].state = SEG_ACTIVE;
    task->active_threads = 1;
    ant_speed_meter_reset(&task->total_speed);
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);

    ant_log_add(&task->log, -1, ANT_LOG_INFO, L"Started HLS live recording: %hs", media_url);

    bool init_written = false;
    bool have_last_seq = false;
    uint64_t last_seq = 0;
    uint64_t total_written = 0;
    double recorded_dur = 0.0;
    ULONGLONG start_tick = GetTickCount64();
    int consecutive_empty = 0;
    bool save_recording = false;

    while (InterlockedCompareExchange(&task->cancel_flag, 0, 0) == 0 &&
           InterlockedCompareExchange(&task->stop_save_flag, 0, 0) == 0) {
        char *text = NULL;
        wchar_t err[256] = {0};
        if (!hls_fetch_text(media_url, &task->cancel_flag, &text, err, 256)) {
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) break;
            if (InterlockedCompareExchange(&task->stop_save_flag, 0, 0) != 0) {
                save_recording = (total_written > 0);
                break;
            }
            consecutive_empty++;
            if (consecutive_empty >= 5) {
                save_recording = (total_written > 0);
                break;
            }
            Sleep(1000);
            continue;
        }

        AntHlsMedia media;
        if (!ant_hls_parse_media(text, media_url, &media)) {
            free(text);
            consecutive_empty++;
            if (consecutive_empty >= 5) {
                save_recording = (total_written > 0);
                break;
            }
            Sleep(1000);
            continue;
        }
        free(text);

        if (media.has_drm) {
            ant_hls_media_free(&media);
            CloseHandle(hOut);
            hls_remove_dir(work_dir);
            DeleteCriticalSection(&ctx.key_lock);
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, L"DRM-protected HLS stream cannot be recorded");
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }

        if (!init_written && media.init_map.present && media.init_map.uri[0]) {
            wchar_t muri[ANT_MAX_URL];
            ant_utf8_to_wide(media.init_map.uri, muri, ANT_MAX_URL);
            uint8_t *ibuf = NULL;
            size_t ilen = 0;
            if (ant_http_fetch_buffer(muri, media.init_map.has_byterange,
                                      media.init_map.range_offset, media.init_map.range_len,
                                      &task->cancel_flag, &ibuf, &ilen, NULL, NULL, 0, err, 256)) {
                DWORD w = 0;
                WriteFile(hOut, ibuf, (DWORD)ilen, &w, NULL);
                total_written += w;
                init_written = true;
                free(ibuf);
            }
        }

        /* On first playlist fetch, start from last 3 segments (record from now) */
        int start_idx = 0;
        if (!have_last_seq && media.segment_count > 3) {
            start_idx = media.segment_count - 3;
        }

        int added = 0;
        for (int i = start_idx; i < media.segment_count; i++) {
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) break;
            /* Stop cleanly between complete segments */
            if (InterlockedCompareExchange(&task->stop_save_flag, 0, 0) != 0) {
                save_recording = true;
                break;
            }
            const AntHlsSegment *seg = &media.segments[i];
            if (have_last_seq && seg->seq <= last_seq) continue;

            uint8_t *data = NULL;
            size_t data_len = 0;
            if (hls_download_and_decrypt_segment(&ctx, seg, &task->cancel_flag, &data, &data_len, err, 256)) {
                DWORD w = 0;
                WriteFile(hOut, data, (DWORD)data_len, &w, NULL);
                FlushFileBuffers(hOut);
                free(data);

                total_written += w;
                recorded_dur += (seg->duration > 0.0) ? seg->duration : 2.0;
                last_seq = seg->seq;
                have_last_seq = true;
                added++;

                ULONGLONG elapsed_s = (GetTickCount64() - start_tick) / 1000ULL;
                uint64_t rec_s = ((uint64_t)recorded_dur > elapsed_s) ? (uint64_t)recorded_dur : (uint64_t)elapsed_s;

                EnterCriticalSection(&task->lock);
                task->recorded_bytes = total_written;
                task->recorded_secs = rec_s;
                task->segments[0].current_offset = total_written;
                LeaveCriticalSection(&task->lock);
                ant_speed_meter_add_bytes(&task->total_speed, w);
                ant_speed_meter_tick(&task->total_speed);

                if (task->record_max_secs > 0 && rec_s >= (uint64_t)task->record_max_secs) {
                    ant_log_add(&task->log, -1, ANT_LOG_INFO,
                                L"Reached max recording duration (%u s), stopping and saving",
                                task->record_max_secs);
                    save_recording = true;
                    break;
                }
            }
        }

        if (added > 0) consecutive_empty = 0;
        else consecutive_empty++;

        bool ended = media.endlist;
        double target = (media.target_duration > 0.5) ? media.target_duration : 2.0;
        ant_hls_media_free(&media);

        if (save_recording || ended) {
            save_recording = true;
            break;
        }
        if (InterlockedCompareExchange(&task->stop_save_flag, 0, 0) != 0) {
            save_recording = true;
            break;
        }

        int wait_ms = (int)(target * 500.0);
        if (wait_ms < 500) wait_ms = 500;
        if (wait_ms > 4000) wait_ms = 4000;
        for (int waited = 0; waited < wait_ms; waited += 200) {
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) break;
            if (InterlockedCompareExchange(&task->stop_save_flag, 0, 0) != 0) {
                save_recording = true;
                break;
            }
            EnterCriticalSection(&task->lock);
            task->recorded_secs = (GetTickCount64() - start_tick) / 1000ULL;
            ant_speed_meter_tick(&task->total_speed);
            LeaveCriticalSection(&task->lock);
            if (task->record_max_secs > 0 && task->recorded_secs >= (uint64_t)task->record_max_secs) {
                save_recording = true;
                break;
            }
            Sleep(200);
        }
        if (save_recording) break;
    }

    FlushFileBuffers(hOut);
    CloseHandle(hOut);
    DeleteCriticalSection(&ctx.key_lock);

    EnterCriticalSection(&task->lock);
    task->active_threads = 0;
    LeaveCriticalSection(&task->lock);

    if (save_recording && total_written > 0) {
        hls_finalize_output(task, cb, raw_path, NULL, work_dir, total_written);
        return;
    }

    hls_remove_dir(work_dir);
    EnterCriticalSection(&task->lock);
    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        task->status = TASK_PAUSED;
    } else {
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"No live stream data recorded");
    }
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, task->status == TASK_ERROR ? ANT_EVT_ERROR : ANT_EVT_STATE_CHANGED);
}

static bool proto_hls_can_handle_uri(const wchar_t *uri) {
    return ant_media_is_hls_url(uri);
}

static bool proto_hls_extract_uri_info(const wchar_t *uri, AntUriInfo *out_info) {
    if (!uri || !out_info || !ant_media_is_hls_url(uri)) return false;
    memset(out_info, 0, sizeof(*out_info));
    out_info->protocol = ANT_PROTO_HLS;

    wchar_t base[MAX_PATH];
    ant_extract_filename_from_url(uri, base, MAX_PATH);
    wchar_t *dot = wcsrchr(base, L'.');
    if (dot && (_wcsicmp(dot, L".m3u8") == 0 || _wcsicmp(dot, L".m3u") == 0)) {
        *dot = L'\0';
    }
    if (!base[0]) ant_wstrcpy(base, MAX_PATH, L"stream");
    swprintf(out_info->filename, MAX_PATH, L"%ls.mp4", base);
    ant_sanitize_filename(out_info->filename);
    return true;
}

static bool proto_hls_is_clipboard_downloadable(const wchar_t *uri, const wchar_t *ext_list) {
    (void)ext_list;
    return ant_media_is_hls_url(uri);
}

static void proto_hls_run_task(AntTask *task, const AntEngineCallbacks *cb) {
    EnterCriticalSection(&task->lock);
    task->status = TASK_PROBING;
    task->error_msg[0] = L'\0';
    wchar_t target_url[ANT_MAX_URL];
    wchar_t audio_url[ANT_MAX_URL];
    ant_wstrcpy(target_url, ANT_MAX_URL, task->hls_variant_url[0] ? task->hls_variant_url : task->url);
    ant_wstrcpy(audio_url, ANT_MAX_URL, task->hls_audio_url);
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);

    char target_u8[ANT_MAX_URL];
    ant_wide_to_utf8(target_url, target_u8, sizeof(target_u8));
    char audio_u8[ANT_MAX_URL] = {0};
    if (audio_url[0]) ant_wide_to_utf8(audio_url, audio_u8, sizeof(audio_u8));

    wchar_t err[256] = {0};
    char *text = NULL;
    if (!hls_fetch_text(target_u8, &task->cancel_flag, &text, err, 256)) {
        EnterCriticalSection(&task->lock);
        task->status = (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) ? TASK_PAUSED : TASK_ERROR;
        if (task->status == TASK_ERROR) ant_wstrcpy(task->error_msg, 256, err[0] ? err : L"Failed to fetch M3U8");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, task->status == TASK_ERROR ? ANT_EVT_ERROR : ANT_EVT_STATE_CHANGED);
        return;
    }

    /* If target is a Master Playlist, pick highest variant automatically */
    if (ant_hls_is_master(text)) {
        AntHlsMaster master;
        if (!ant_hls_parse_master(text, target_u8, &master) || master.variant_count == 0) {
            free(text);
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, L"M3U8 master playlist has no playable variants");
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }
        free(text);
        if (master.has_drm) {
            EnterCriticalSection(&task->lock);
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, L"DRM-protected HLS stream cannot be downloaded");
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_ERROR);
            return;
        }
        ant_strcpy(target_u8, sizeof(target_u8), master.variants[0].uri);
        if (!audio_u8[0] && master.variants[0].has_separate_audio) {
            ant_strcpy(audio_u8, sizeof(audio_u8), master.variants[0].audio_uri);
        }
        if (!hls_fetch_text(target_u8, &task->cancel_flag, &text, err, 256)) {
            EnterCriticalSection(&task->lock);
            task->status = (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) ? TASK_PAUSED : TASK_ERROR;
            if (task->status == TASK_ERROR) ant_wstrcpy(task->error_msg, 256, err);
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, task->status == TASK_ERROR ? ANT_EVT_ERROR : ANT_EVT_STATE_CHANGED);
            return;
        }
    }

    AntHlsMedia media;
    if (!ant_hls_parse_media(text, target_u8, &media)) {
        free(text);
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"Invalid M3U8 media playlist");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }
    free(text);

    if (media.has_drm) {
        ant_hls_media_free(&media);
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"DRM-protected HLS stream cannot be downloaded");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    uint32_t url_crc = ant_crc32(target_u8, strlen(target_u8));
    wchar_t work_dir[MAX_PATH];
    swprintf(work_dir, MAX_PATH, L"%ls\\.ant_hls_%08X", task->save_dir, url_crc);

    if (!media.endlist || task->is_live) {
        ant_hls_media_free(&media);
        hls_run_live(task, cb, target_u8, work_dir);
        return;
    }

    if (media.segment_count == 0) {
        ant_hls_media_free(&media);
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256, L"HLS playlist contains 0 segments");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    EnterCriticalSection(&task->lock);
    task->status = TASK_DOWNLOADING;
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);
    ant_log_add(&task->log, -1, ANT_LOG_INFO, L"HLS VOD: %d segments (%.1f s)",
                media.segment_count, media.total_duration);

    wchar_t raw_video[MAX_PATH];
    swprintf(raw_video, MAX_PATH, L"%ls\\video_raw.bin", work_dir);
    uint64_t video_bytes = 0;
    bool ok = hls_download_media_to_raw(task, &media, work_dir, raw_video, true, &video_bytes, err, 256);
    ant_hls_media_free(&media);

    if (!ok) {
        EnterCriticalSection(&task->lock);
        if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
            task->status = TASK_PAUSED;
        } else {
            task->status = TASK_ERROR;
            ant_wstrcpy(task->error_msg, 256, err[0] ? err : L"HLS download failed");
        }
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, task->status == TASK_ERROR ? ANT_EVT_ERROR : ANT_EVT_STATE_CHANGED);
        return;
    }

    wchar_t raw_audio[MAX_PATH] = {0};
    if (audio_u8[0]) {
        char *atext = NULL;
        if (hls_fetch_text(audio_u8, &task->cancel_flag, &atext, err, 256)) {
            AntHlsMedia amedia;
            if (ant_hls_parse_media(atext, audio_u8, &amedia) && amedia.segment_count > 0) {
                wchar_t audio_dir[MAX_PATH];
                swprintf(audio_dir, MAX_PATH, L"%ls\\audio", work_dir);
                swprintf(raw_audio, MAX_PATH, L"%ls\\audio_raw.bin", work_dir);
                uint64_t abytes = 0;
                if (!hls_download_media_to_raw(task, &amedia, audio_dir, raw_audio, false, &abytes, err, 256)) {
                    raw_audio[0] = L'\0';
                }
                hls_remove_dir(audio_dir);
                ant_hls_media_free(&amedia);
            }
            free(atext);
        }
    }

    hls_finalize_output(task, cb, raw_video, raw_audio[0] ? raw_audio : NULL, work_dir, video_bytes);
}

static void proto_hls_abort_task(AntTask *task) {
    if (!task) return;
    InterlockedExchange(&task->cancel_flag, 1);
}

static bool proto_hls_stop_and_save(AntTask *task) {
    if (!task) return false;
    InterlockedExchange(&task->stop_save_flag, 1);
    return true;
}

static const AntProtocolHandler g_hls_handler = {
    .id                        = ANT_PROTO_HLS,
    .name                      = "HLS",
    .display_name              = L"HLS (M3U8)",
    .capabilities              = ANT_PROTO_CAP_RANGE | ANT_PROTO_CAP_LIVE_RECORD | ANT_PROTO_CAP_QUALITY_SELECT,
    .global_init               = ant_http_global_init,
    .global_shutdown           = NULL,
    .can_handle_uri            = proto_hls_can_handle_uri,
    .extract_uri_info          = proto_hls_extract_uri_info,
    .is_clipboard_downloadable = proto_hls_is_clipboard_downloadable,
    .run_task                  = proto_hls_run_task,
    .abort_task                = proto_hls_abort_task,
    .stop_and_save             = proto_hls_stop_and_save,
    .cleanup_task_state        = NULL
};

const AntProtocolHandler *ant_proto_hls_handler(void) {
    return &g_hls_handler;
}
