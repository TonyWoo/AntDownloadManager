#ifndef ANT_COOKIE_UTIL_H
#define ANT_COOKIE_UTIL_H

#include "common.h"

typedef enum {
    ANT_COOKIE_FMT_INVALID  = 0,
    ANT_COOKIE_FMT_NETSCAPE = 1, /* Netscape cookies.txt (7 tab-separated columns) */
    ANT_COOKIE_FMT_JSON     = 2  /* Cookie-Editor / EditThisCookie JSON array */
} AntCookieInputFormat;

typedef struct {
    bool                 valid;
    AntCookieInputFormat format;
    uint32_t             total_entries;
    uint32_t             active_entries;   /* expires == 0 (session) or expires > now */
    uint32_t             expired_entries;
    bool                 has_youtube;      /* youtube.com / youtu.be */
    bool                 has_bilibili;     /* bilibili.com */
    bool                 has_x;            /* x.com / twitter.com */
    bool                 has_douyin;       /* douyin.com */
    bool                 has_tiktok;       /* tiktok.com */
    bool                 has_instagram;    /* instagram.com */
    wchar_t              domains_summary[160]; /* e.g. L"youtube.com, bilibili.com (+2)" */
} AntCookieInspection;

/* Parse and inspect raw UTF-8 text (auto-detects Netscape cookies.txt or JSON array). */
bool ant_cookie_inspect_text(const char *utf8, size_t len, AntCookieInspection *out);

/* Read and inspect a local cookies file (UTF-8 Netscape or JSON). */
bool ant_cookie_inspect_file(const wchar_t *path, AntCookieInspection *out);

/* Validate and import UTF-8 text (Netscape or JSON) into dest_path in canonical Netscape format.
 * When merge_existing is true and dest_path already contains valid cookies, existing entries
 * for other (domain, path, name) keys are preserved and matching keys are updated in-place. */
bool ant_cookie_import_text_to_file(const char *utf8, size_t len, const wchar_t *dest_path,
                                    bool merge_existing, AntCookieInspection *out_after,
                                    wchar_t *err_out, size_t err_cap);

/* Same as ant_cookie_import_text_to_file, reading input from src_path. */
bool ant_cookie_import_file_to_file(const wchar_t *src_path, const wchar_t *dest_path,
                                    bool merge_existing, AntCookieInspection *out_after,
                                    wchar_t *err_out, size_t err_cap);

/* Scan user's Downloads and Desktop folders for recently exported valid cookie files
 * matching *cookie*.txt / *cookie*.json within the last 7 days. */
bool ant_cookie_find_recent_export(wchar_t *out_path, size_t cap,
                                   AntCookieInspection *out_info, uint64_t *out_age_secs);

/* Return true if a Mozilla Firefox profile directory appears to exist on this machine. */
bool ant_cookie_detect_firefox_profile(void);

#endif /* ANT_COOKIE_UTIL_H */
