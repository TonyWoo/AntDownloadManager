#ifndef ANT_URL_PARSER_H
#define ANT_URL_PARSER_H

#include "common.h"

typedef struct {
    wchar_t host[256];
    wchar_t path[ANT_MAX_URL];
    INTERNET_PORT port;
    bool is_https;
} AntParsedUrl;

bool ant_is_http_url(const wchar_t *text);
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
