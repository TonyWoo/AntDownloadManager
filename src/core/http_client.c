#include "core/http_client.h"
#include "util/url_parser.h"
#include "util/i18n.h"

static HINTERNET g_hSession = NULL;
static AntProxyMode g_proxy_mode = ANT_PROXY_SYSTEM;
static wchar_t g_proxy_url[256] = {0};

static HINTERNET open_session_with_proxy(AntProxyMode mode, const wchar_t *proxy_url) {
    HINTERNET h = NULL;
    if (mode == ANT_PROXY_DIRECT) {
        h = WinHttpOpen(ANT_USER_AGENT, WINHTTP_ACCESS_TYPE_NO_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    } else if (mode == ANT_PROXY_MANUAL && proxy_url && proxy_url[0]) {
        /* WinHTTP expects host:port or scheme=host:port; strip leading http:// if present */
        const wchar_t *p = proxy_url;
        if (_wcsnicmp(p, L"http://", 7) == 0) p += 7;
        else if (_wcsnicmp(p, L"https://", 8) == 0) p += 8;
        h = WinHttpOpen(ANT_USER_AGENT, WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                        p, L"<local>", 0);
    } else {
        h = WinHttpOpen(ANT_USER_AGENT, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!h) {
            h = WinHttpOpen(ANT_USER_AGENT, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }
    }
    if (!h) return NULL;

    WinHttpSetTimeouts(h, 10000, 15000, 15000, 30000);
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    return h;
}

bool ant_http_global_init(void) {
    if (g_hSession) return true;
    g_hSession = open_session_with_proxy(g_proxy_mode, g_proxy_url);
    return g_hSession != NULL;
}

void ant_http_set_proxy(AntProxyMode mode, const wchar_t *proxy_url) {
    g_proxy_mode = mode;
    if (proxy_url) ant_wstrcpy(g_proxy_url, 256, proxy_url);
    else g_proxy_url[0] = L'\0';
    if (g_hSession) {
        HINTERNET new_h = open_session_with_proxy(g_proxy_mode, g_proxy_url);
        if (new_h) {
            HINTERNET old = g_hSession;
            g_hSession = new_h;
            WinHttpCloseHandle(old);
        }
    }
}

void ant_http_global_shutdown(void) {
    if (g_hSession) {
        WinHttpCloseHandle(g_hSession);
        g_hSession = NULL;
    }
}

HINTERNET ant_http_get_session(void) {
    if (!g_hSession) ant_http_global_init();
    return g_hSession;
}

static bool query_header_wide(HINTERNET hReq, DWORD info_level, const wchar_t *name,
                              wchar_t *buf, DWORD buf_chars) {
    DWORD size = buf_chars * sizeof(wchar_t);
    buf[0] = L'\0';
    return WinHttpQueryHeaders(hReq, info_level, name, buf, &size, WINHTTP_NO_HEADER_INDEX) != FALSE;
}

/* Parse "bytes 0-0/123456" -> extracts 123456 */
static bool parse_content_range_total(const wchar_t *cr, uint64_t *out_total) {
    if (!cr) return false;
    const wchar_t *slash = wcschr(cr, L'/');
    if (!slash) return false;
    slash++;
    if (*slash == L'*') return false;
    uint64_t val = _wcstoui64(slash, NULL, 10);
    if (val > 0) {
        *out_total = val;
        return true;
    }
    return false;
}

static bool do_probe_request(AntTask *task, const wchar_t *method, bool with_range_zero,
                             AntProbeResult *res) {
    AntParsedUrl parsed;
    if (!ant_parse_url(task->url, &parsed)) {
        ant_wstrcpy(res->error_text, 256, ant_tr(STR_HTTP_ERR_INVALID_URL));
        return false;
    }

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) {
        ant_wstrcpy(res->error_text, 256, ant_tr(STR_HTTP_ERR_INIT_FAIL));
        return false;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        res->win_error = GetLastError();
        swprintf(res->error_text, 256, ant_tr(STR_HTTP_ERR_CONNECT_FAIL), res->win_error);
        return false;
    }

    DWORD req_flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, method, parsed.path,
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, req_flags);
    if (!hRequest) {
        res->win_error = GetLastError();
        WinHttpCloseHandle(hConnect);
        swprintf(res->error_text, 256, ant_tr(STR_HTTP_ERR_OPEN_REQ_FAIL), res->win_error);
        return false;
    }

    EnterCriticalSection(&task->lock);
    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        LeaveCriticalSection(&task->lock);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        ant_wstrcpy(res->error_text, 256, ant_tr(STR_HTTP_ERR_CANCELLED));
        return false;
    }
    task->hProbeRequest = hRequest;
    LeaveCriticalSection(&task->lock);

    if (with_range_zero) {
        WinHttpAddRequestHeaders(hRequest, L"Range: bytes=0-0\r\n", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) {
        ok = WinHttpReceiveResponse(hRequest, NULL);
    }

    DWORD err = ok ? 0 : GetLastError();
    if (ok) {
        DWORD status = 0, st_len = sizeof(status);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
        res->status_code = status;

        /* Capture final URL after redirects */
        DWORD url_bytes = sizeof(res->final_url);
        if (!WinHttpQueryOption(hRequest, WINHTTP_OPTION_URL, res->final_url, &url_bytes)) {
            ant_wstrcpy(res->final_url, ANT_MAX_URL, task->url);
        }

        wchar_t hdr[512];
        if (status == 206) {
            res->supports_range = true;
            if (query_header_wide(hRequest, WINHTTP_QUERY_CONTENT_RANGE, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
                uint64_t total = 0;
                if (parse_content_range_total(hdr, &total)) {
                    res->content_length = total;
                    res->has_content_length = true;
                }
            }
        } else if (status == 200) {
            if (query_header_wide(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
                res->content_length = _wcstoui64(hdr, NULL, 10);
                res->has_content_length = (res->content_length > 0);
            }
            if (!with_range_zero &&
                query_header_wide(hRequest, WINHTTP_QUERY_ACCEPT_RANGES, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
                if (_wcsicmp(hdr, L"bytes") == 0) {
                    res->supports_range = true;
                }
            }
        }

        if (query_header_wide(hRequest, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
            ant_wide_to_utf8(hdr, res->etag, sizeof(res->etag));
        }
        if (query_header_wide(hRequest, WINHTTP_QUERY_LAST_MODIFIED, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
            ant_wide_to_utf8(hdr, res->last_modified, sizeof(res->last_modified));
        }
        if (query_header_wide(hRequest, WINHTTP_QUERY_CUSTOM, L"Content-Disposition", hdr, 512)) {
            ant_parse_content_disposition(hdr, res->suggested_filename, MAX_PATH);
        }
    } else {
        res->win_error = err;
        swprintf(res->error_text, 256, ant_tr(STR_HTTP_ERR_PROBE_FAIL), err);
    }

    EnterCriticalSection(&task->lock);
    HINTERNET to_close = task->hProbeRequest;
    task->hProbeRequest = NULL;
    LeaveCriticalSection(&task->lock);

    if (to_close) WinHttpCloseHandle(to_close);
    WinHttpCloseHandle(hConnect);
    return ok != FALSE;
}

bool ant_http_probe(AntTask *task, AntProbeResult *res) {
    memset(res, 0, sizeof(*res));
    ant_wstrcpy(res->final_url, ANT_MAX_URL, task->url);

    ant_log_add(&task->log, -1, ANT_LOG_INFO, ant_tr(STR_HTTP_LOG_PROBE_HEAD), task->url);
    bool head_ok = do_probe_request(task, L"HEAD", false, res);

    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        return false;
    }

    /* Fallback to GET Range: bytes=0-0 if HEAD was rejected or didn't confirm Range/Length */
    if (!head_ok || res->status_code >= 400 || !res->has_content_length || !res->supports_range) {
        AntProbeResult range_res;
        memset(&range_res, 0, sizeof(range_res));
        ant_log_add(&task->log, -1, ANT_LOG_INFO, L"%ls", ant_tr(STR_HTTP_LOG_PROBE_RANGE));
        if (do_probe_request(task, L"GET", true, &range_res)) {
            if (range_res.status_code == 206 || range_res.status_code == 200) {
                *res = range_res;
                return true;
            }
            if (!head_ok || res->status_code >= 400) {
                *res = range_res;
            }
        }
    }

    if (res->status_code >= 200 && res->status_code < 300) {
        return true;
    }
    if (res->status_code > 0 && res->error_text[0] == L'\0') {
        swprintf(res->error_text, 256, ant_tr(STR_HTTP_ERR_STATUS), res->status_code);
    }
    return false;
}

static bool write_all_at_offset(HANDLE hFile, uint64_t offset, const uint8_t *buf, DWORD len) {
    if (len == 0) return true;
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)offset;
    if (!SetFilePointerEx(hFile, li, NULL, FILE_BEGIN)) {
        return false;
    }
    DWORD total_written = 0;
    while (total_written < len) {
        DWORD w = 0;
        if (!WriteFile(hFile, buf + total_written, len - total_written, &w, NULL) || w == 0) {
            return false;
        }
        total_written += w;
    }
    return true;
}

AntSegDlResult ant_http_download_segment(AntTask *task, int thread_idx, int seg_idx,
                                         HANDLE hFile, wchar_t *err_out, size_t err_cap) {
    AntParsedUrl parsed;
    wchar_t req_url[ANT_MAX_URL];
    uint64_t cur_off = 0, end_off = 0;
    bool supports_range = false;
    char etag[128] = {0}, last_mod[64] = {0};

    EnterCriticalSection(&task->lock);
    ant_wstrcpy(req_url, ANT_MAX_URL, task->final_url[0] ? task->final_url : task->url);
    cur_off = task->segments[seg_idx].current_offset;
    end_off = task->segments[seg_idx].end_offset;
    supports_range = task->supports_range;
    ant_strcpy(etag, sizeof(etag), task->etag);
    ant_strcpy(last_mod, sizeof(last_mod), task->last_modified);
    LeaveCriticalSection(&task->lock);

    if (supports_range && end_off != UINT64_MAX && cur_off > end_off) {
        return SEG_DL_OK;
    }

    if (!ant_parse_url(req_url, &parsed)) {
        ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_URL_PARSE));
        return SEG_DL_FATAL;
    }

    HINTERNET hSession = ant_http_get_session();
    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_CONN_SHORT), GetLastError());
        return SEG_DL_RETRYABLE;
    }

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", parsed.path,
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        DWORD e = GetLastError();
        WinHttpCloseHandle(hConnect);
        swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_REQ_SHORT), e);
        return SEG_DL_RETRYABLE;
    }

    /* Register handle under lock so pause/cancel can interrupt immediately */
    EnterCriticalSection(&task->lock);
    if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
        LeaveCriticalSection(&task->lock);
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        return SEG_DL_CANCELLED;
    }
    task->threads[thread_idx].hRequest = hRequest;
    task->threads[thread_idx].state = THR_CONNECTING;
    ant_wstrcpy(task->threads[thread_idx].status_text, 96, ant_tr(STR_HTTP_THR_CONNECTING));
    LeaveCriticalSection(&task->lock);

    if (supports_range && end_off != UINT64_MAX) {
        wchar_t range_hdr[128];
        swprintf(range_hdr, 128, L"Range: bytes=%llu-%llu\r\n",
                 (unsigned long long)cur_off, (unsigned long long)end_off);
        WinHttpAddRequestHeaders(hRequest, range_hdr, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);

        if (etag[0]) {
            wchar_t ifr[192], we[128];
            ant_utf8_to_wide(etag, we, 128);
            swprintf(ifr, 192, L"If-Range: %ls\r\n", we);
            WinHttpAddRequestHeaders(hRequest, ifr, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
        } else if (last_mod[0]) {
            wchar_t ifr[192], wm[64];
            ant_utf8_to_wide(last_mod, wm, 64);
            swprintf(ifr, 192, L"If-Range: %ls\r\n", wm);
            WinHttpAddRequestHeaders(hRequest, ifr, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
        }

        ant_log_add(&task->log, thread_idx, ANT_LOG_INFO,
                    ant_tr(STR_HTTP_LOG_SEG_RANGE),
                    task->segments[seg_idx].id,
                    (unsigned long long)cur_off, (unsigned long long)end_off);
    } else {
        ant_log_add(&task->log, thread_idx, ANT_LOG_INFO, L"%ls", ant_tr(STR_HTTP_LOG_SINGLE_GET));
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) {
        ok = WinHttpReceiveResponse(hRequest, NULL);
    }

    AntSegDlResult result = SEG_DL_OK;
    if (!ok) {
        DWORD e = GetLastError();
        if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
            result = SEG_DL_CANCELLED;
        } else {
            swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_REQ_RESP), e);
            result = SEG_DL_RETRYABLE;
        }
        goto cleanup;
    }

    DWORD status = 0, st_len = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);

    if (supports_range && status == 200 && cur_off > 0) {
        /* Server ignored Range or If-Range failed because remote file changed */
        ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_REMOTE_CHANGED));
        result = SEG_DL_REMOTE_CHANGED;
        goto cleanup;
    }
    if (status != 206 && status != 200) {
        swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_STATUS), status);
        result = (status >= 500 || status == 429 || status == 408) ? SEG_DL_RETRYABLE : SEG_DL_FATAL;
        goto cleanup;
    }

    ant_log_add(&task->log, thread_idx, ANT_LOG_OK, ant_tr(STR_HTTP_LOG_CONN_OK), status);

    EnterCriticalSection(&task->lock);
    task->threads[thread_idx].state = THR_DOWNLOADING;
    ant_wstrcpy(task->threads[thread_idx].status_text, 96, ant_tr(STR_THR_ST_DOWNLOADING));
    LeaveCriticalSection(&task->lock);

    uint8_t *wbuf = (uint8_t *)malloc(ANT_WRITE_BUF_SIZE);
    uint8_t *rbuf = (uint8_t *)malloc(16384);
    if (!wbuf || !rbuf) {
        free(wbuf);
        free(rbuf);
        ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_OOM));
        result = SEG_DL_FATAL;
        goto cleanup;
    }

    DWORD wbuf_used = 0;
    uint64_t flush_offset = cur_off;
    uint64_t write_cursor = cur_off;
    ULONGLONG rate_window_start = GetTickCount64();
    uint64_t rate_window_bytes = 0;

    while (true) {
        if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
            result = SEG_DL_CANCELLED;
            break;
        }

        /* Re-read dynamic end_offset in case another thread stole our tail! */
        EnterCriticalSection(&task->lock);
        uint64_t latest_end = task->segments[seg_idx].end_offset;
        uint64_t limit_bps = task->speed_limit_bps;
        int active_cnt = task->active_threads > 0 ? task->active_threads : 1;
        LeaveCriticalSection(&task->lock);

        uint64_t remaining = UINT64_MAX;
        if (supports_range && latest_end != UINT64_MAX) {
            if (write_cursor > latest_end) {
                /* Reached contracted end_offset cleanly */
                result = SEG_DL_OK;
                break;
            }
            remaining = (latest_end - write_cursor) + 1;
        }

        DWORD to_read = 16384;
        if (remaining < to_read) to_read = (DWORD)remaining;

        DWORD bytes_read = 0;
        if (!WinHttpReadData(hRequest, rbuf, to_read, &bytes_read)) {
            DWORD e = GetLastError();
            if (InterlockedCompareExchange(&task->cancel_flag, 0, 0) != 0) {
                result = SEG_DL_CANCELLED;
            } else {
                swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_READ_INTERRUPTED), e);
                result = SEG_DL_RETRYABLE;
            }
            break;
        }

        if (bytes_read == 0) {
            /* EOF from server */
            if (supports_range && latest_end != UINT64_MAX && write_cursor <= latest_end) {
                swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_EOF_EARLY),
                         (unsigned long long)(latest_end - write_cursor + 1));
                result = SEG_DL_RETRYABLE;
            } else {
                result = SEG_DL_OK;
            }
            break;
        }

        /* Clamp in case dynamic split shrunk end_offset while WinHttpReadData was blocked */
        EnterCriticalSection(&task->lock);
        latest_end = task->segments[seg_idx].end_offset;
        LeaveCriticalSection(&task->lock);
        if (supports_range && latest_end != UINT64_MAX) {
            if (write_cursor > latest_end) {
                result = SEG_DL_OK;
                break;
            }
            uint64_t max_accept = (latest_end - write_cursor) + 1;
            if ((uint64_t)bytes_read > max_accept) {
                bytes_read = (DWORD)max_accept;
            }
        }

        /* Buffer and flush to disk */
        DWORD off = 0;
        bool disk_err = false;
        while (off < bytes_read) {
            DWORD space = ANT_WRITE_BUF_SIZE - wbuf_used;
            DWORD copy_n = bytes_read - off;
            if (copy_n > space) copy_n = space;
            memcpy(wbuf + wbuf_used, rbuf + off, copy_n);
            wbuf_used += copy_n;
            off += copy_n;
            write_cursor += copy_n;

            if (wbuf_used >= ANT_WRITE_BUF_SIZE) {
                if (!write_all_at_offset(hFile, flush_offset, wbuf, wbuf_used)) {
                    swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_DISK_WRITE), GetLastError());
                    result = SEG_DL_FATAL;
                    disk_err = true;
                    break;
                }
                flush_offset += wbuf_used;
                DWORD flushed = wbuf_used;
                wbuf_used = 0;

                EnterCriticalSection(&task->lock);
                task->segments[seg_idx].current_offset = flush_offset;
                task->threads[thread_idx].total_bytes += flushed;
                LeaveCriticalSection(&task->lock);

                ant_speed_meter_add_bytes(&task->threads[thread_idx].speed, flushed);
                ant_speed_meter_add_bytes(&task->total_speed, flushed);
            }
        }
        if (disk_err) break;

        /* Speed limit pacing (proportional per active thread) */
        if (limit_bps > 0) {
            uint64_t per_thread_limit = limit_bps / (uint64_t)active_cnt;
            if (per_thread_limit < 4096) per_thread_limit = 4096;
            rate_window_bytes += bytes_read;
            ULONGLONG now = GetTickCount64();
            double expected_ms = ((double)rate_window_bytes * 1000.0) / (double)per_thread_limit;
            double actual_ms = (double)(now - rate_window_start);
            if (expected_ms > actual_ms + 5.0) {
                DWORD sleep_ms = (DWORD)(expected_ms - actual_ms);
                if (sleep_ms > 500) sleep_ms = 500;
                Sleep(sleep_ms);
            }
            if (now - rate_window_start >= 1000) {
                rate_window_start = now;
                rate_window_bytes = 0;
            }
        }
    }

    /* Always flush any buffered bytes safely to disk before leaving */
    if (wbuf_used > 0) {
        if (write_all_at_offset(hFile, flush_offset, wbuf, wbuf_used)) {
            flush_offset += wbuf_used;
            EnterCriticalSection(&task->lock);
            task->segments[seg_idx].current_offset = flush_offset;
            task->threads[thread_idx].total_bytes += wbuf_used;
            LeaveCriticalSection(&task->lock);

            ant_speed_meter_add_bytes(&task->threads[thread_idx].speed, wbuf_used);
            ant_speed_meter_add_bytes(&task->total_speed, wbuf_used);
        } else if (result == SEG_DL_OK) {
            swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_DISK_FLUSH), GetLastError());
            result = SEG_DL_FATAL;
        }
    }

    free(wbuf);
    free(rbuf);

cleanup:
    EnterCriticalSection(&task->lock);
    HINTERNET to_close = task->threads[thread_idx].hRequest;
    task->threads[thread_idx].hRequest = NULL;
    LeaveCriticalSection(&task->lock);

    if (to_close) WinHttpCloseHandle(to_close);
    WinHttpCloseHandle(hConnect);
    return result;
}

bool ant_http_head_url(const wchar_t *url, volatile LONG *cancel_flag,
                       AntProbeResult *res, wchar_t *out_content_type, size_t ct_cap) {
    if (!url || !res) return false;
    memset(res, 0, sizeof(*res));
    if (out_content_type && ct_cap > 0) out_content_type[0] = L'\0';
    ant_wstrcpy(res->final_url, ANT_MAX_URL, url);

    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) return false;

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) return false;
    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) return false;

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"HEAD", parsed.path,
                                        NULL, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        return false;
    }

    if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        return false;
    }

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, NULL);
    if (ok) {
        DWORD status = 0, st_len = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
        res->status_code = status;

        DWORD url_bytes = sizeof(res->final_url);
        WinHttpQueryOption(hReq, WINHTTP_OPTION_URL, res->final_url, &url_bytes);

        wchar_t hdr[512];
        if (query_header_wide(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
            res->content_length = _wcstoui64(hdr, NULL, 10);
            res->has_content_length = (res->content_length > 0);
        }
        if (query_header_wide(hReq, WINHTTP_QUERY_ACCEPT_RANGES, WINHTTP_HEADER_NAME_BY_INDEX, hdr, 512)) {
            if (_wcsicmp(hdr, L"bytes") == 0) res->supports_range = true;
        }
        if (query_header_wide(hReq, WINHTTP_QUERY_CUSTOM, L"Content-Disposition", hdr, 512)) {
            ant_parse_content_disposition(hdr, res->suggested_filename, MAX_PATH);
        }
        if (out_content_type && ct_cap > 0) {
            query_header_wide(hReq, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                              out_content_type, (DWORD)ct_cap);
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    return ok && res->status_code >= 200 && res->status_code < 400;
}

bool ant_http_fetch_buffer(const wchar_t *url,
                           bool has_range, uint64_t range_offset, uint64_t range_len,
                           volatile LONG *cancel_flag,
                           uint8_t **out_buf, size_t *out_len,
                           DWORD *out_status, wchar_t *out_content_type, size_t ct_cap,
                           wchar_t *err_out, size_t err_cap) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (out_status) *out_status = 0;
    if (out_content_type && ct_cap > 0) out_content_type[0] = L'\0';
    if (!url || !out_buf || !out_len) return false;

    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) {
        if (err_out) ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_URL_PARSE));
        return false;
    }

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) return false;
    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_CONN_SHORT), GetLastError());
        return false;
    }

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", parsed.path,
                                        NULL, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        DWORD e = GetLastError();
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_REQ_SHORT), e);
        return false;
    }

    if (has_range && range_len > 0) {
        wchar_t rhdr[128];
        swprintf(rhdr, 128, L"Range: bytes=%llu-%llu\r\n",
                 (unsigned long long)range_offset,
                 (unsigned long long)(range_offset + range_len - 1));
        WinHttpAddRequestHeaders(hReq, rhdr, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, NULL);
    if (!ok) {
        DWORD e = GetLastError();
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_REQ_RESP), e);
        return false;
    }

    DWORD status = 0, st_len = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
    if (out_status) *out_status = status;
    if (out_content_type && ct_cap > 0) {
        query_header_wide(hReq, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX,
                          out_content_type, (DWORD)ct_cap);
    }

    if (status < 200 || status >= 300) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_STATUS), status);
        return false;
    }

    size_t cap = 65536;
    size_t len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap + 1);
    if (!buf) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        return false;
    }

    const size_t max_bytes = 64U * 1024U * 1024U; /* 64 MB safety cap */
    bool success = true;
    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            success = false;
            break;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hReq, &avail)) {
            success = false;
            break;
        }
        if (avail == 0) break;
        if (len + avail > max_bytes) {
            success = false;
            break;
        }
        if (len + avail + 1 > cap) {
            size_t nc = cap * 2;
            while (nc < len + avail + 1) nc *= 2;
            uint8_t *nb = (uint8_t *)realloc(buf, nc);
            if (!nb) {
                success = false;
                break;
            }
            buf = nb;
            cap = nc;
        }
        DWORD read_n = 0;
        if (!WinHttpReadData(hReq, buf + len, avail, &read_n)) {
            success = false;
            break;
        }
        if (read_n == 0) break;
        len += read_n;
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);

    if (!success) {
        free(buf);
        return false;
    }
    buf[len] = '\0';
    *out_buf = buf;
    *out_len = len;
    return true;
}

bool ant_http_download_file(const wchar_t *url, const wchar_t *dest_path,
                            volatile LONG *cancel_flag,
                            AntHttpProgressCb cb, void *user,
                            wchar_t *err_out, size_t err_cap) {
    if (!url || !dest_path) return false;
    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) {
        if (err_out) ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_URL_PARSE));
        return false;
    }

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) return false;
    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_CONN_SHORT), GetLastError());
        return false;
    }

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", parsed.path,
                                        NULL, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        return false;
    }

    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hReq, NULL);
    if (!ok) {
        DWORD e = GetLastError();
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_REQ_RESP), e);
        return false;
    }

    DWORD status = 0, st_len = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_STATUS), status);
        return false;
    }

    uint64_t total = 0;
    wchar_t cl_hdr[64];
    if (query_header_wide(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl_hdr, 64)) {
        total = _wcstoui64(cl_hdr, NULL, 10);
    }

    wchar_t tmp_path[MAX_PATH + 16];
    swprintf(tmp_path, MAX_PATH + 16, L"%ls.dl.tmp", dest_path);
    HANDLE hFile = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_DISK_WRITE), e);
        return false;
    }

    uint8_t *buf = (uint8_t *)malloc(65536);
    uint64_t downloaded = 0;
    bool success = (buf != NULL);
    while (success) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            success = false;
            if (err_out) ant_wstrcpy(err_out, err_cap, ant_tr(STR_HTTP_ERR_CANCELLED));
            break;
        }
        DWORD read_n = 0;
        if (!WinHttpReadData(hReq, buf, 65536, &read_n)) {
            DWORD e = GetLastError();
            if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_READ_INTERRUPTED), e);
            success = false;
            break;
        }
        if (read_n == 0) break;
        DWORD written = 0;
        if (!WriteFile(hFile, buf, read_n, &written, NULL) || written != read_n) {
            DWORD e = GetLastError();
            if (err_out) swprintf(err_out, err_cap, ant_tr(STR_HTTP_ERR_DISK_WRITE), e);
            success = false;
            break;
        }
        downloaded += read_n;
        if (cb) cb(downloaded, total, user);
    }

    free(buf);
    if (success) FlushFileBuffers(hFile);
    CloseHandle(hFile);
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);

    if (!success) {
        DeleteFileW(tmp_path);
        return false;
    }
    if (!MoveFileExW(tmp_path, dest_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path);
        return false;
    }
    return true;
}
