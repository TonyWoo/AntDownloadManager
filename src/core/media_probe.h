#ifndef ANT_MEDIA_PROBE_H
#define ANT_MEDIA_PROBE_H

#include "common.h"
#include "core/protocol.h"
#include "util/media_detect.h"
#include "util/json.h"

#define ANT_PROBE_MAX_QUALITIES 24
#define ANT_PROBE_MAX_ENTRIES   500

typedef enum {
    ANT_MERR_OK           = 0,
    ANT_MERR_NEED_TOOL    = 1,
    ANT_MERR_NEED_LOGIN   = 2,
    ANT_MERR_NEED_VERIFY  = 3,
    ANT_MERR_DRM          = 4,
    ANT_MERR_GEO          = 5,
    ANT_MERR_UNAVAILABLE  = 6,
    ANT_MERR_RATE_LIMITED = 7,
    ANT_MERR_NO_MEDIA     = 8,
    ANT_MERR_NETWORK      = 9,
    ANT_MERR_CANCELLED    = 10,
    ANT_MERR_COOKIE_BROWSER_FAIL = 11,
    ANT_MERR_UNKNOWN      = 12
} AntMediaErrorCode;

typedef enum {
    ANT_PROBE_DIRECT   = 0,
    ANT_PROBE_HLS      = 1,
    ANT_PROBE_VIDEO    = 2,
    ANT_PROBE_PLAYLIST = 3
} AntProbeKind;

typedef struct {
    wchar_t  label[64];             /* e.g. L"1080p", L"720p", L"Audio only" */
    uint32_t short_edge;            /* 1080, 720, 0 for audio-only */
    uint64_t est_bytes;             /* 0 if unknown (e.g. live) */
    bool     audio_only;
    wchar_t  format_selector[128];  /* yt-dlp -f string */
    wchar_t  hls_uri[ANT_MAX_URL];  /* HLS variant playlist URL */
    wchar_t  hls_audio_uri[ANT_MAX_URL];
} AntProbeQuality;

typedef struct {
    uint32_t index;                 /* 1-based index */
    wchar_t  title[256];
    double   duration_secs;
    wchar_t  url[ANT_MAX_URL];
} AntProbeEntry;

typedef struct {
    bool              ok;
    AntMediaErrorCode err_code;
    wchar_t           err_msg[256];
    AntProbeKind      kind;
    AntProtocolId     protocol;

    wchar_t  canonical_url[ANT_MAX_URL];
    wchar_t  title[256];
    wchar_t  suggested_filename[MAX_PATH];
    wchar_t  site_name[64];
    double   duration_secs;
    bool     is_live;
    bool     is_vertical;

    AntProbeQuality qualities[ANT_PROBE_MAX_QUALITIES];
    int             quality_count;
    uint64_t        audio_est_bytes;
    uint64_t        direct_size;

    /* Playlist / Multi-video / Bilibili multi-P entries */
    AntProbeEntry  *entries;
    int             entry_count;

    /* Associated playlist / Bilibili part set reference */
    bool            has_playlist_ref;
    wchar_t         playlist_url[ANT_MAX_URL];
    uint32_t        part_index;
    uint32_t        part_total;

    /* Cached info.json path for single-video yt-dlp --load-info-json */
    wchar_t         info_json_path[MAX_PATH];
} AntMediaProbeResult;

/* Pure helpers (exposed for unit tests) */
void ant_media_build_suggested_filename(const wchar_t *title,
                                        const wchar_t *fallback_stem,
                                        const wchar_t *ext,
                                        wchar_t *out, size_t cap);
void ant_media_classify_error(const char *stderr_utf8, AntMediaErrorCode *out_code,
                              wchar_t *out_msg, size_t cap);
void ant_media_extract_qualities_from_json(const AntJsonVal *root, AntMediaProbeResult *out);
bool ant_media_extract_entries_from_json(const AntJsonVal *root, const wchar_t *base_url,
                                         AntMediaProbeResult *out);

/* Unified probe entry point (runs synchronously; call from background worker thread) */
bool ant_media_probe(const wchar_t *url, bool expand_playlist, volatile LONG *cancel_flag,
                     AntMediaProbeResult *out);
void ant_media_probe_free(AntMediaProbeResult *res);

#endif /* ANT_MEDIA_PROBE_H */
