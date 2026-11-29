#ifndef ANT_MEDIA_DETECT_H
#define ANT_MEDIA_DETECT_H

#include "common.h"

typedef enum {
    ANT_MEDIA_UNKNOWN = 0,
    ANT_MEDIA_DIRECT  = 1, /* Direct media/file URL */
    ANT_MEDIA_HLS     = 2, /* M3U8 / HLS stream */
    ANT_MEDIA_SITE    = 3  /* Recognized video/audio platform handled by yt-dlp */
} AntMediaKind;

typedef struct {
    AntMediaKind kind;
    wchar_t      canonical_url[ANT_MAX_URL];
    wchar_t      site_name[64];
    bool         is_youtube;
    bool         is_bilibili;
    bool         is_bilibili_multi_p;   /* bilibili /video/BV... without ?p= */
    uint32_t     bilibili_part_index;   /* ?p=N if specified */
    wchar_t      bilibili_bvid[32];     /* BV... id if bilibili video */
    bool         has_playlist_ref;      /* YouTube watch?v=...&list=... or Bilibili ?p=N */
    wchar_t      playlist_url[ANT_MAX_URL];
} AntMediaDetectInfo;

/* Canonicalize known redirect wrappers, Bilibili locale prefixes, Rednote host, Dropbox dl=0->1 */
void ant_media_canonicalize_url(const wchar_t *url, wchar_t *out, size_t cap);

/* Pure classification (no network I/O) */
bool ant_media_detect(const wchar_t *url, AntMediaDetectInfo *out);
bool ant_media_is_hls_url(const wchar_t *url);
bool ant_media_is_site_url(const wchar_t *url);
bool ant_media_is_monitorable_url(const wchar_t *url);

/* Site display name lookup by URL (returns NULL if unrecognized) */
const wchar_t *ant_media_site_name_for_url(const wchar_t *url);

#endif /* ANT_MEDIA_DETECT_H */
