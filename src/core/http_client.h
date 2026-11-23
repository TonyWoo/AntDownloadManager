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

bool ant_http_global_init(void);
void ant_http_global_shutdown(void);
HINTERNET ant_http_get_session(void);

bool ant_http_probe(AntTask *task, AntProbeResult *res);

AntSegDlResult ant_http_download_segment(AntTask *task, int thread_idx, int seg_idx,
                                         HANDLE hFile, wchar_t *err_out, size_t err_cap);

#endif /* ANT_HTTP_CLIENT_H */
