#ifndef ANT_PROTO_HLS_H
#define ANT_PROTO_HLS_H

#include "core/protocol.h"
#include "util/m3u8_parser.h"

typedef struct {
    bool         is_master;
    bool         is_live;
    bool         has_drm;
    char         drm_info[128];
    double       duration_secs;
    AntHlsMaster master;
    char         direct_media_url[ANT_MAX_URL];
    int          segment_count;
} AntHlsProbeInfo;

/* Network probe of an HLS master or media playlist (safe to call from probe thread & tests) */
bool ant_hls_probe_url(const wchar_t *url, volatile LONG *cancel_flag,
                       AntHlsProbeInfo *out, wchar_t *err_out, size_t err_cap);

#endif /* ANT_PROTO_HLS_H */
