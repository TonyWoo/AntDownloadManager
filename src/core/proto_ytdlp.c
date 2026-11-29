#include "core/proto_ytdlp.h"
#include "core/media_probe.h"
#include "core/sidecar.h"
#include "core/storage.h"
#include "core/task.h"
#include "util/crc32.h"
#include "util/media_detect.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include <ctype.h>

typedef struct {
    AntSidecarProc proc;
    bool           proc_active;
} YtdlpTaskCtx;

static bool parse_u64_field(const char *s, uint64_t *out) {
    if (!s || !s[0] || strcmp(s, "NA") == 0 || strcmp(s, "None") == 0) return false;
    char *endp = NULL;
    double v = strtod(s, &endp);
    if (endp == s || v < 0.0) return false;
    *out = (uint64_t)(v + 0.5);
    return true;
}

static bool parse_double_field(const char *s, double *out) {
    if (!s || !s[0] || strcmp(s, "NA") == 0 || strcmp(s, "None") == 0) return false;
    char *endp = NULL;
    double v = strtod(s, &endp);
    if (endp == s || v < 0.0) return false;
    *out = v;
    return true;
}

bool ant_ytdlp_parse_progress_line(const char *line, AntYtdlpProgress *out) {
    if (!line || !out) return false;
    const char *p = strstr(line, "ANTP|");
    if (!p) return false;
    p += 5;

    memset(out, 0, sizeof(*out));
    char copy[256];
    ant_strcpy(copy, sizeof(copy), p);
    char *nl = strpbrk(copy, "\r\n");
    if (nl) *nl = '\0';

    char *fields[6] = {0};
    int nf = 0;
    char *cur = copy;
    while (nf < 6 && cur) {
        fields[nf++] = cur;
        char *bar = strchr(cur, '|');
        if (bar) {
            *bar = '\0';
            cur = bar + 1;
        } else {
            cur = NULL;
        }
    }
    if (nf < 4) return false;

    out->has_downloaded = parse_u64_field(fields[0], &out->downloaded_bytes);
    if (parse_u64_field(fields[1], &out->total_bytes) && out->total_bytes > 0) {
        out->has_total = true;
    } else if (parse_u64_field(fields[2], &out->total_bytes) && out->total_bytes > 0) {
        out->has_total = true;
    }
    if (nf >= 4) out->has_speed = parse_double_field(fields[3], &out->speed_bps);
    if (nf >= 5) out->has_eta = parse_u64_field(fields[4], &out->eta_secs);
    return out->has_downloaded || out->has_total || out->has_speed;
}

bool ant_ytdlp_parse_final_path_line(const char *line, wchar_t *out_path, size_t cap) {
    if (!line || !out_path || cap == 0) return false;
    const char *p = strstr(line, "ANTF|");
    if (!p) return false;
    p += 5;
    char copy[MAX_PATH * 3];
    ant_strcpy(copy, sizeof(copy), p);
    char *nl = strpbrk(copy, "\r\n");
    if (nl) *nl = '\0';
    if (!copy[0]) return false;
    ant_utf8_to_wide(copy, out_path, cap);
    return out_path[0] != L'\0';
}

void ant_ytdlp_strip_media_ext(const wchar_t *filename, wchar_t *out_stem, size_t cap) {
    if (!out_stem || cap == 0) return;
    out_stem[0] = L'\0';
    if (!filename || !filename[0]) return;
    ant_wstrcpy(out_stem, cap, filename);
    wchar_t *dot = wcsrchr(out_stem, L'.');
    if (!dot || dot == out_stem) return;

    static const wchar_t *const media_exts[] = {
        L"mp4", L"m4a", L"mkv", L"webm", L"mp3", L"ts",
        L"flv", L"mov", L"aac", L"opus", L"wav", L"flac", L"ogg"
    };
    const wchar_t *ext = dot + 1;
    for (size_t i = 0; i < sizeof(media_exts) / sizeof(media_exts[0]); i++) {
        if (_wcsicmp(ext, media_exts[i]) == 0) {
            *dot = L'\0';
            break;
        }
    }
}

void ant_ytdlp_escape_output_template(const wchar_t *stem, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    if (!stem || !stem[0]) return;
    size_t o = 0;
    for (size_t i = 0; stem[i] && o + 1 < cap; i++) {
        wchar_t ch = stem[i];
        if (ch == L'%') {
            if (o + 2 >= cap) break;
            out[o++] = L'%';
            out[o++] = L'%';
        } else if (ch == L'"') {
            out[o++] = L'_';
        } else {
            out[o++] = ch;
        }
    }
    out[o] = L'\0';
}

static bool file_is_fresh_json(const wchar_t *path) {
    if (!path || !path[0]) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    if (fad.nFileSizeLow == 0 && fad.nFileSizeHigh == 0) return false;

    FILETIME now_ft;
    GetSystemTimeAsFileTime(&now_ft);
    ULARGE_INTEGER now_u, file_u;
    now_u.LowPart = now_ft.dwLowDateTime;
    now_u.HighPart = now_ft.dwHighDateTime;
    file_u.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    file_u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    if (now_u.QuadPart < file_u.QuadPart) return true;
    /* Valid for 30 minutes (1800 seconds * 10^7 ticks/sec) */
    return (now_u.QuadPart - file_u.QuadPart) < (1800ULL * 10000000ULL);
}

static void remove_tmp_dir_shallow(const wchar_t *dir) {
    wchar_t pat[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t f[MAX_PATH];
            swprintf(f, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
            DeleteFileW(f);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

static bool find_largest_media_in_dir(const wchar_t *dir, wchar_t *out_path, size_t cap, uint64_t *out_size) {
    if (out_path && cap > 0) out_path[0] = L'\0';
    if (out_size) *out_size = 0;
    wchar_t pat[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    uint64_t best_sz = 0;
    bool found = false;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        uint64_t sz = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (sz > best_sz) {
            best_sz = sz;
            swprintf(out_path, cap, L"%ls\\%ls", dir, fd.cFileName);
            found = true;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (out_size) *out_size = best_sz;
    return found;
}

static bool str_ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nlen) return true;
    }
    return false;
}

static void append_err_tail(char *tail, size_t cap, const char *line) {
    if (!tail || cap == 0 || !line || !line[0]) return;
    size_t cur = strlen(tail);
    size_t add = strlen(line);
    if (add >= cap - 1) {
        ant_strcpy(tail, cap, line + (add - (cap - 1)));
        return;
    }
    if (cur + add + 2 >= cap) {
        size_t drop = (cur + add + 2) - cap;
        if (drop >= cur) {
            cur = 0;
            tail[0] = '\0';
        } else {
            memmove(tail, tail + drop, cur - drop + 1);
            cur -= drop;
        }
    }
    if (cur > 0 && tail[cur - 1] != '\n') {
        tail[cur++] = '\n';
    }
    memcpy(tail + cur, line, add);
    tail[cur + add] = '\0';
}

static bool proto_ytdlp_can_handle_uri(const wchar_t *uri) {
    return ant_media_is_site_url(uri);
}

static bool proto_ytdlp_extract_uri_info(const wchar_t *uri, AntUriInfo *out_info) {
    if (!uri || !out_info || !ant_media_is_site_url(uri)) return false;
    memset(out_info, 0, sizeof(*out_info));
    out_info->protocol = ANT_PROTO_YTDLP;
    const wchar_t *site = ant_media_site_name_for_url(uri);
    swprintf(out_info->filename, MAX_PATH, L"%ls_video.mp4", site ? site : L"media");
    ant_sanitize_filename(out_info->filename);
    return true;
}

static bool proto_ytdlp_is_clipboard_downloadable(const wchar_t *uri, const wchar_t *ext_list) {
    (void)ext_list;
    return ant_media_is_site_url(uri);
}

static void proto_ytdlp_run_task(AntTask *task, const AntEngineCallbacks *cb) {
    wchar_t ytdlp[MAX_PATH] = {0};
    if (!ant_sidecar_find_tool(ANT_TOOL_YTDLP, ytdlp, MAX_PATH, NULL)) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        ant_wstrcpy(task->error_msg, 256,
            (ant_i18n_get_lang() == ANT_LANG_EN_US)
                ? L"yt-dlp.exe not found (install in Settings -> Media Tools)"
                : L"未找到 yt-dlp.exe（请到「偏好设置 → 媒体工具」一键安装）");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    AntSidecarConfig cfg;
    ant_sidecar_get_config(&cfg);
    wchar_t deno[MAX_PATH] = {0}, ffmpeg[MAX_PATH] = {0};
    bool has_deno = ant_sidecar_find_tool(ANT_TOOL_DENO, deno, MAX_PATH, NULL);
    bool has_ffmpeg = ant_sidecar_find_tool(ANT_TOOL_FFMPEG, ffmpeg, MAX_PATH, NULL);

    wchar_t canon_url[ANT_MAX_URL];
    ant_media_canonicalize_url(task->url, canon_url, ANT_MAX_URL);

    char url_u8[ANT_MAX_URL];
    ant_wide_to_utf8(canon_url, url_u8, sizeof(url_u8));
    uint32_t url_crc = ant_crc32(url_u8, strlen(url_u8)) ^ task->playlist_item;

    wchar_t tmp_dir[MAX_PATH];
    ant_storage_ensure_dir(task->save_dir);
    swprintf(tmp_dir, MAX_PATH, L"%ls\\.ant_ytdlp_%08X", task->save_dir, url_crc);
    ant_storage_ensure_dir(tmp_dir);

    /* Strip known container extension from custom filename and escape '%' for yt-dlp -o */
    wchar_t out_stem[MAX_PATH] = {0};
    wchar_t escaped_stem[MAX_PATH * 2] = {0};
    if (task->custom_filename && task->filename[0]) {
        ant_ytdlp_strip_media_ext(task->filename, out_stem, MAX_PATH);
        ant_ytdlp_escape_output_template(out_stem, escaped_stem, MAX_PATH * 2);
    }

    wchar_t cmd[ANT_MAX_URL + MAX_PATH * 6 + 1024];
    size_t cap = sizeof(cmd) / sizeof(cmd[0]);
    size_t pos = 0;

    pos += (size_t)swprintf(cmd + pos, cap - pos,
        L"\"%ls\" --encoding utf-8 --newline --no-color --no-warnings"
        L" --progress-template \"download:ANTP|%%(progress.downloaded_bytes)s|%%(progress.total_bytes)s|%%(progress.total_bytes_estimate)s|%%(progress.speed)s|%%(progress.eta)s\""
        L" --print \"after_move:ANTF|%%(filepath)s\"",
        ytdlp);

    if (has_deno) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --no-js-runtimes --js-runtimes \"deno:%ls\"", deno);
    }
    if (has_ffmpeg) {
        wchar_t ff_dir[MAX_PATH];
        ant_wstrcpy(ff_dir, MAX_PATH, ffmpeg);
        wchar_t *sl = wcsrchr(ff_dir, L'\\');
        if (sl) *sl = L'\0';
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --ffmpeg-location \"%ls\"", ff_dir);
    }
    if (cfg.proxy_mode == ANT_PROXY_MANUAL && cfg.proxy_url[0]) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --proxy \"%ls\"", cfg.proxy_url);
    } else if (cfg.proxy_mode == ANT_PROXY_DIRECT) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --proxy \"\"");
    }
    if (cfg.cookie_mode == ANT_COOKIE_FILE && cfg.cookie_file[0]) {
        DWORD attr = GetFileAttributesW(cfg.cookie_file);
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            pos += (size_t)swprintf(cmd + pos, cap - pos, L" --cookies \"%ls\"", cfg.cookie_file);
        } else {
            ant_log_add(&task->log, -1, ANT_LOG_WARN,
                        (ant_i18n_get_lang() == ANT_LANG_EN_US)
                            ? L"Configured cookies.txt file does not exist: %ls"
                            : L"已配置的 cookies.txt 文件不存在：%ls",
                        cfg.cookie_file);
        }
    } else if (cfg.cookie_mode == ANT_COOKIE_FIREFOX) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --cookies-from-browser firefox");
    } else if (cfg.cookie_mode == ANT_COOKIE_EDGE) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --cookies-from-browser edge");
    } else if (cfg.cookie_mode == ANT_COOKIE_CHROME) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --cookies-from-browser chrome");
    }

    if (task->format_selector[0]) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -f \"%ls\"", task->format_selector);
    } else if (task->audio_only) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -f \"ba/b\"");
    }

    if (task->audio_only && has_ffmpeg && !task->is_live) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -x --audio-format m4a");
    } else if (!task->audio_only && has_ffmpeg && !task->is_live) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --merge-output-format mp4");
    }

    int conc = task->configured_threads / 2;
    if (conc < 1) conc = 1;
    if (conc > 8) conc = 8;
    if (!task->is_live) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -N %d", conc);
    } else {
        /* Use MPEG-TS for live streams so premature stop never corrupts the container */
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --hls-use-mpegts --no-part");
    }

    if (task->speed_limit_bps > 0) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -r %llu", (unsigned long long)task->speed_limit_bps);
    }

    if (task->playlist_item > 0) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --playlist-items %u", task->playlist_item);
    } else {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --no-playlist");
    }

    pos += (size_t)swprintf(cmd + pos, cap - pos, L" -P \"temp:%ls\" -P \"home:%ls\"", tmp_dir, task->save_dir);
    if (escaped_stem[0]) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -o \"%ls.%%(ext)s\"", escaped_stem);
    } else {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" -o \"%%(title).120s.%%(ext)s\"");
    }

    if (!task->is_live && task->playlist_item == 0 && file_is_fresh_json(task->info_json_path)) {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" --load-info-json \"%ls\"", task->info_json_path);
    } else {
        pos += (size_t)swprintf(cmd + pos, cap - pos, L" \"%ls\"", canon_url);
    }

    YtdlpTaskCtx *ctx = (YtdlpTaskCtx *)calloc(1, sizeof(YtdlpTaskCtx));
    if (!ctx) return;

    EnterCriticalSection(&task->lock);
    if (task->proto_ctx) free(task->proto_ctx);
    task->proto_ctx = ctx;
    task->error_msg[0] = L'\0';
    task->status = task->is_live ? TASK_RECORDING : TASK_DOWNLOADING;
    task->segment_count = 1;
    task->segments[0].id = 1;
    task->segments[0].start_offset = 0;
    task->segments[0].current_offset = 0;
    task->segments[0].end_offset = (task->total_size > 0 && !task->is_live) ? (task->total_size - 1) : UINT64_MAX;
    task->segments[0].state = SEG_ACTIVE;
    task->segments[0].owner_thread = 0;
    task->active_threads = 1;
    task->recorded_secs = 0;
    task->recorded_bytes = 0;
    ant_speed_meter_reset(&task->total_speed);
    ant_speed_meter_reset(&task->threads[0].speed);
    task->threads[0].state = THR_DOWNLOADING;
    ant_wstrcpy(task->threads[0].status_text, 96, task->is_live ? L"Recording..." : L"yt-dlp...");
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_STATE_CHANGED);

    ant_log_add(&task->log, -1, ANT_LOG_INFO, L"Launching yt-dlp for %ls", canon_url);

    if (!ant_sidecar_spawn(cmd, task->save_dir, true, task->is_live, &ctx->proc)) {
        EnterCriticalSection(&task->lock);
        task->status = TASK_ERROR;
        task->active_threads = 0;
        ant_wstrcpy(task->error_msg, 256, L"Failed to launch yt-dlp process");
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_ERROR);
        return;
    }

    EnterCriticalSection(&task->lock);
    ctx->proc_active = true;
    LeaveCriticalSection(&task->lock);

    /* Non-blocking pipe polling loop so live stop_save_flag & max duration respond within 100ms */
    char line_buf[2048];
    size_t line_len = 0;
    char err_tail[2048] = {0};
    wchar_t final_path[MAX_PATH] = {0};
    uint64_t prev_dl = 0;
    ULONGLONG start_tick = GetTickCount64();
    ULONGLONG stop_sent_tick = 0;
    bool graceful_stop_requested = false;

    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(ctx->proc.hStdoutRead, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            char rbuf[1024];
            DWORD to_rd = (avail > sizeof(rbuf)) ? (DWORD)sizeof(rbuf) : avail;
            DWORD rd = 0;
            if (ReadFile(ctx->proc.hStdoutRead, rbuf, to_rd, &rd, NULL) && rd > 0) {
                for (DWORD i = 0; i < rd; i++) {
                    char ch = rbuf[i];
                    if (ch == '\n' || ch == '\r' || line_len + 1 >= sizeof(line_buf)) {
                        if (line_len > 0) {
                            line_buf[line_len] = '\0';
                            AntYtdlpProgress pr;
                            if (ant_ytdlp_parse_progress_line(line_buf, &pr)) {
                                uint64_t delta = (pr.has_downloaded && pr.downloaded_bytes > prev_dl)
                                    ? (pr.downloaded_bytes - prev_dl) : 0;
                                if (pr.has_downloaded) prev_dl = pr.downloaded_bytes;
                                EnterCriticalSection(&task->lock);
                                if (pr.has_total && !task->is_live) {
                                    task->total_size = pr.total_bytes;
                                    task->segments[0].end_offset = pr.total_bytes > 0 ? pr.total_bytes - 1 : UINT64_MAX;
                                }
                                if (pr.has_downloaded) {
                                    task->segments[0].current_offset = pr.downloaded_bytes;
                                    task->recorded_bytes = pr.downloaded_bytes;
                                    task->threads[0].total_bytes = pr.downloaded_bytes;
                                }
                                LeaveCriticalSection(&task->lock);
                                if (delta > 0) {
                                    ant_speed_meter_add_bytes(&task->total_speed, delta);
                                    ant_speed_meter_add_bytes(&task->threads[0].speed, delta);
                                }
                            } else if (ant_ytdlp_parse_final_path_line(line_buf, final_path, MAX_PATH)) {
                                ant_log_add(&task->log, -1, ANT_LOG_OK, L"Output file: %ls", final_path);
                            } else if (strstr(line_buf, "ERROR:") != NULL) {
                                append_err_tail(err_tail, sizeof(err_tail), line_buf);
                                wchar_t wline[512];
                                ant_utf8_to_wide(line_buf, wline, 512);
                                ant_log_add(&task->log, -1, ANT_LOG_ERR, L"%ls", wline);
                            } else if (strstr(line_buf, "WARNING:") != NULL &&
                                       (str_ci_has(line_buf, "cookie") || str_ci_has(line_buf, "dpapi") ||
                                        str_ci_has(line_buf, "bot"))) {
                                append_err_tail(err_tail, sizeof(err_tail), line_buf);
                                wchar_t wline[512];
                                ant_utf8_to_wide(line_buf, wline, 512);
                                ant_log_add(&task->log, -1, ANT_LOG_WARN, L"%ls", wline);
                            }
                            line_len = 0;
                        }
                    } else {
                        line_buf[line_len++] = ch;
                    }
                }
            }
            continue;
        }

        ULONGLONG elapsed_s = (GetTickCount64() - start_tick) / 1000ULL;
        EnterCriticalSection(&task->lock);
        if (task->is_live) {
            task->recorded_secs = elapsed_s;
            /* Also sample disk file size in temp dir for live recordings where ffmpeg omits progress */
            wchar_t tmp_f[MAX_PATH];
            uint64_t tmp_sz = 0;
            if (find_largest_media_in_dir(tmp_dir, tmp_f, MAX_PATH, &tmp_sz) && tmp_sz > task->recorded_bytes) {
                uint64_t d = tmp_sz - task->recorded_bytes;
                task->recorded_bytes = tmp_sz;
                task->segments[0].current_offset = tmp_sz;
                ant_speed_meter_add_bytes(&task->total_speed, d);
            }
        }
        ant_speed_meter_tick(&task->total_speed);
        ant_speed_meter_tick(&task->threads[0].speed);
        LeaveCriticalSection(&task->lock);

        if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
            ant_sidecar_terminate(&ctx->proc);
            break;
        }

        if (task->is_live && !graceful_stop_requested) {
            bool max_hit = (task->record_max_secs > 0 && elapsed_s >= (uint64_t)task->record_max_secs);
            if (InterlockedCompareExchange(&task->stop_save_flag, 0, 0) != 0 || max_hit) {
                graceful_stop_requested = true;
                stop_sent_tick = GetTickCount64();
                ant_log_add(&task->log, -1, ANT_LOG_INFO,
                            max_hit ? L"Max live recording limit reached, stopping and saving..."
                                    : L"Stopping live recording and saving...");
                ant_sidecar_send_ctrl_break(&ctx->proc);
            }
        }

        if (graceful_stop_requested && (GetTickCount64() - stop_sent_tick) >= 12000ULL) {
            ant_log_add(&task->log, -1, ANT_LOG_WARN, L"Live recorder finalizing timeout, salvaging recorded data...");
            ant_sidecar_terminate(&ctx->proc);
            break;
        }

        if (WaitForSingleObject(ctx->proc.hProcess, 100) == WAIT_OBJECT_0) {
            /* Drain any remaining bytes on next iteration if pipe still has data */
            DWORD rem = 0;
            if (!PeekNamedPipe(ctx->proc.hStdoutRead, NULL, 0, NULL, &rem, NULL) || rem == 0) {
                break;
            }
        }
    }

    DWORD exit_code = 1;
    GetExitCodeProcess(ctx->proc.hProcess, &exit_code);

    EnterCriticalSection(&task->lock);
    ctx->proc_active = false;
    task->active_threads = 0;
    task->threads[0].state = THR_DONE;
    LeaveCriticalSection(&task->lock);
    ant_sidecar_close(&ctx->proc);

    /* Handle user pause/cancel */
    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        if (task->is_live) remove_tmp_dir_shallow(tmp_dir);
        EnterCriticalSection(&task->lock);
        task->status = TASK_PAUSED;
        task->threads[0].state = THR_PAUSED;
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_STATE_CHANGED);
        return;
    }

    /* Live salvage fallback if graceful stop was requested and yt-dlp didn't move final file */
    if (task->is_live && graceful_stop_requested && (!final_path[0] || GetFileAttributesW(final_path) == INVALID_FILE_ATTRIBUTES)) {
        wchar_t raw_f[MAX_PATH] = {0};
        uint64_t raw_sz = 0;
        if (find_largest_media_in_dir(tmp_dir, raw_f, MAX_PATH, &raw_sz) && raw_sz > 0) {
            wchar_t remux_err[256] = {0};
            if (has_ffmpeg && ant_sidecar_ffmpeg_remux(raw_f, NULL, task->full_path, NULL, remux_err, 256)) {
                ant_wstrcpy(final_path, MAX_PATH, task->full_path);
                exit_code = 0;
            } else {
                wchar_t ts_out[MAX_PATH];
                ant_wstrcpy(ts_out, MAX_PATH, task->full_path);
                wchar_t *dot = wcsrchr(ts_out, L'.');
                if (dot) ant_wstrcpy(dot, (size_t)(MAX_PATH - (dot - ts_out)), L".ts");
                if (MoveFileExW(raw_f, ts_out, MOVEFILE_REPLACE_EXISTING)) {
                    ant_wstrcpy(final_path, MAX_PATH, ts_out);
                    exit_code = 0;
                }
            }
        }
    }

    if (exit_code == 0 || (final_path[0] && GetFileAttributesW(final_path) != INVALID_FILE_ATTRIBUTES)) {
        uint64_t final_sz = task->recorded_bytes;
        if (final_path[0]) {
            WIN32_FILE_ATTRIBUTE_DATA fad;
            if (GetFileAttributesExW(final_path, GetFileExInfoStandard, &fad)) {
                final_sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            }
            EnterCriticalSection(&task->lock);
            ant_wstrcpy(task->full_path, MAX_PATH, final_path);
            const wchar_t *sl = wcsrchr(final_path, L'\\');
            if (sl && sl[1]) ant_wstrcpy(task->filename, MAX_PATH, sl + 1);
            LeaveCriticalSection(&task->lock);
            cb->post_event(task, ANT_EVT_FILENAME_READY);
        }

        remove_tmp_dir_shallow(tmp_dir);
        if (task->info_json_path[0]) DeleteFileW(task->info_json_path);

        EnterCriticalSection(&task->lock);
        task->total_size = final_sz;
        task->recorded_bytes = final_sz;
        task->segments[0].current_offset = final_sz;
        task->segments[0].end_offset = final_sz > 0 ? final_sz - 1 : 0;
        task->segments[0].state = SEG_DONE;
        task->status = TASK_COMPLETED;
        LeaveCriticalSection(&task->lock);
        cb->post_event(task, ANT_EVT_COMPLETED);
        return;
    }

    AntMediaErrorCode mcode = ANT_MERR_UNKNOWN;
    wchar_t emsg[256] = {0};
    ant_media_classify_error(err_tail, &mcode, emsg, 256);
    if (emsg[0]) {
        ant_log_add(&task->log, -1, ANT_LOG_WARN, L"%ls", emsg);
    }
    if (mcode == ANT_MERR_COOKIE_BROWSER_FAIL || mcode == ANT_MERR_NEED_VERIFY || mcode == ANT_MERR_NEED_LOGIN) {
        ant_log_add(&task->log, -1, ANT_LOG_WARN,
                    (ant_i18n_get_lang() == ANT_LANG_EN_US)
                        ? L"Tip: Right-click this failed task and choose 'Setup Cookies Guide & Retry...'."
                        : L"提示：右键该失败任务并选择「配置 Cookies 引导并重试...」即可一步导入后重试。");
    }

    EnterCriticalSection(&task->lock);
    task->status = TASK_ERROR;
    task->segments[0].state = SEG_ERROR;
    task->threads[0].state = THR_ERROR;
    ant_wstrcpy(task->error_msg, 256, emsg[0] ? emsg : L"yt-dlp download failed");
    LeaveCriticalSection(&task->lock);
    cb->post_event(task, ANT_EVT_ERROR);
}

static void proto_ytdlp_abort_task(AntTask *task) {
    if (!task) return;
    InterlockedExchange(&task->cancel_flag, 1);
    HANDLE hJob = NULL;
    EnterCriticalSection(&task->lock);
    YtdlpTaskCtx *ctx = (YtdlpTaskCtx *)task->proto_ctx;
    if (ctx && ctx->proc_active && ctx->proc.hJob) {
        hJob = ctx->proc.hJob;
    }
    LeaveCriticalSection(&task->lock);
    if (hJob) {
        TerminateJobObject(hJob, 1);
    }
}

static bool proto_ytdlp_stop_and_save(AntTask *task) {
    if (!task) return false;
    InterlockedExchange(&task->stop_save_flag, 1);
    return true;
}

static void proto_ytdlp_cleanup_task_state(AntTask *task) {
    if (!task) return;
    if (task->proto_ctx) {
        free(task->proto_ctx);
        task->proto_ctx = NULL;
    }
}

static const AntProtocolHandler g_ytdlp_handler = {
    .id                        = ANT_PROTO_YTDLP,
    .name                      = "MediaSite",
    .display_name              = L"Media (yt-dlp)",
    .capabilities              = ANT_PROTO_CAP_LIVE_RECORD | ANT_PROTO_CAP_QUALITY_SELECT,
    .global_init               = NULL,
    .global_shutdown           = NULL,
    .can_handle_uri            = proto_ytdlp_can_handle_uri,
    .extract_uri_info          = proto_ytdlp_extract_uri_info,
    .is_clipboard_downloadable = proto_ytdlp_is_clipboard_downloadable,
    .run_task                  = proto_ytdlp_run_task,
    .abort_task                = proto_ytdlp_abort_task,
    .stop_and_save             = proto_ytdlp_stop_and_save,
    .cleanup_task_state        = proto_ytdlp_cleanup_task_state
};

const AntProtocolHandler *ant_proto_ytdlp_handler(void) {
    return &g_ytdlp_handler;
}
