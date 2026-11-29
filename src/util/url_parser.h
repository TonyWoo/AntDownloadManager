#ifndef ANT_URL_PARSER_H
#define ANT_URL_PARSER_H

#include "common.h"

typedef struct {
    wchar_t host[256];
    wchar_t path[ANT_MAX_URL];
    INTERNET_PORT port;
    bool is_https;
} AntParsedUrl;

#define ANT_DEFAULT_MONITOR_EXTS \
    L"zip,rar,7z,tar,gz,tgz,bz2,xz,zst,iso,img,dmg,exe,msi,msix,cab,apk,ipa,deb,rpm,bin," \
    L"pdf,doc,docx,xls,xlsx,ppt,pptx,epub,mobi,mp4,mkv,avi,mov,wmv,flv,webm,m4v,ts," \
    L"mp3,flac,wav,aac,ogg,m4a,wma,jpg,jpeg,png,gif,webp,bmp,svg,psd,torrent,pkg,whl,jar,dll"

typedef struct {
    wchar_t url[ANT_MAX_URL];
    bool    has_url;
    bool    start_minimized;
} AntCmdLineOptions;

bool ant_is_http_url(const wchar_t *text);
bool ant_decode_download_url(const wchar_t *raw_url, wchar_t *out_url, size_t out_cap);
bool ant_is_supported_url(const wchar_t *text);
bool ant_normalize_launch_url(const wchar_t *raw, wchar_t *out_url, size_t out_cap);
void ant_parse_cmdline_args(int argc, const wchar_t *const *argv, AntCmdLineOptions *out);
bool ant_extract_clipboard_url(const wchar_t *text, wchar_t *out_url, size_t out_cap);
bool ant_is_downloadable_url(const wchar_t *url, const wchar_t *ext_list);
bool ant_parse_url(const wchar_t *url, AntParsedUrl *out);
void ant_extract_filename_from_url(const wchar_t *url, wchar_t *out, size_t out_cap);
bool ant_parse_content_disposition(const wchar_t *header, wchar_t *out, size_t out_cap);
void ant_sanitize_filename(wchar_t *name);

void ant_format_bytes(uint64_t bytes, wchar_t *out, size_t cap);
void ant_format_speed(double bytes_per_sec, wchar_t *out, size_t cap);
void ant_format_eta(uint64_t seconds, wchar_t *out, size_t cap);

void ant_utf8_to_wide(const char *utf8, wchar_t *out, size_t out_cap);
void ant_wide_to_utf8(const wchar_t *wide, char *out, size_t out_cap);

#endif /* ANT_URL_PARSER_H */
