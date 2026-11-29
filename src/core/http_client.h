#ifndef ANT_HTTP_CLIENT_H
#define ANT_HTTP_CLIENT_H

#include "core/task.h"

typedef struct {
    DWORD status_code;
    uint64_t content_length;
    bool has_content_length;
    bool supports_range;
    char etag[128];
    char last_modified[64];
    wchar_t suggested_filename[MAX_PATH];
    wchar_t final_url[ANT_MAX_URL];
    DWORD win_error;
    wchar_t error_text[256];
} AntProbeResult;

typedef enum {
    SEG_DL_OK           = 0,
    SEG_DL_CANCELLED    = 1,
    SEG_DL_RETRYABLE    = 2,
    SEG_DL_FATAL        = 3,
    SEG_DL_REMOTE_CHANGED = 4
} AntSegDlResult;

typedef enum {
    ANT_PROXY_SYSTEM = 0,
    ANT_PROXY_DIRECT = 1,
    ANT_PROXY_MANUAL = 2
} AntProxyMode;

typedef void (*AntHttpProgressCb)(uint64_t downloaded, uint64_t total, void *user);

bool ant_http_global_init(void);
void ant_http_global_shutdown(void);
HINTERNET ant_http_get_session(void);
void ant_http_set_proxy(AntProxyMode mode, const wchar_t *proxy_url);

bool ant_http_probe(AntTask *task, AntProbeResult *res);
bool ant_http_head_url(const wchar_t *url, volatile LONG *cancel_flag,
                       AntProbeResult *res, wchar_t *out_content_type, size_t ct_cap);

bool ant_http_fetch_buffer(const wchar_t *url,
                           bool has_range, uint64_t range_offset, uint64_t range_len,
                           volatile LONG *cancel_flag,
                           uint8_t **out_buf, size_t *out_len,
                           DWORD *out_status, wchar_t *out_content_type, size_t ct_cap,
                           wchar_t *err_out, size_t err_cap);

bool ant_http_download_file(const wchar_t *url, const wchar_t *dest_path,
                            volatile LONG *cancel_flag,
                            AntHttpProgressCb cb, void *user,
                            wchar_t *err_out, size_t err_cap);

AntSegDlResult ant_http_download_segment(AntTask *task, int thread_idx, int seg_idx,
                                         HANDLE hFile, wchar_t *err_out, size_t err_cap);

#endif /* ANT_HTTP_CLIENT_H */
