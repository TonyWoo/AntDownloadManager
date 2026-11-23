#include "util/url_parser.h"
#include <wctype.h>

static int hex_val(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void ant_utf8_to_wide(const char *utf8, wchar_t *out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = L'\0';
    if (!utf8 || !utf8[0]) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, (int)out_cap);
    if (n <= 0) {
        MultiByteToWideChar(CP_ACP, 0, utf8, -1, out, (int)out_cap);
    }
    out[out_cap - 1] = L'\0';
}

void ant_wide_to_utf8(const wchar_t *wide, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = '\0';
    if (!wide || !wide[0]) return;
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)out_cap, NULL, NULL);
    out[out_cap - 1] = '\0';
}

static void url_decode_utf8_to_wide(const wchar_t *encoded, wchar_t *out, size_t out_cap) {
    char utf8[1024];
    size_t u = 0;
    for (size_t i = 0; encoded[i] && u + 4 < sizeof(utf8); i++) {
        if (encoded[i] == L'%' && encoded[i + 1] && encoded[i + 2]) {
            int h1 = hex_val(encoded[i + 1]);
            int h2 = hex_val(encoded[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                utf8[u++] = (char)((h1 << 4) | h2);
                i += 2;
                continue;
            }
        }
        if (encoded[i] < 128) {
            utf8[u++] = (char)encoded[i];
        } else {
            char mb[8];
            int n = WideCharToMultiByte(CP_UTF8, 0, &encoded[i], 1, mb, sizeof(mb), NULL, NULL);
            for (int k = 0; k < n && u + 1 < sizeof(utf8); k++) {
                utf8[u++] = mb[k];
            }
        }
    }
    utf8[u] = '\0';
    ant_utf8_to_wide(utf8, out, out_cap);
}

bool ant_is_http_url(const wchar_t *text) {
    if (!text) return false;
    while (*text == L' ' || *text == L'\t' || *text == L'\r' || *text == L'\n') text++;
    return (_wcsnicmp(text, L"http://", 7) == 0 && text[7] != L'\0') ||
           (_wcsnicmp(text, L"https://", 8) == 0 && text[8] != L'\0');
}

bool ant_parse_url(const wchar_t *url, AntParsedUrl *out) {
    if (!url || !out) return false;
    memset(out, 0, sizeof(*out));

    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = out->host;
    uc.dwHostNameLength = (DWORD)(sizeof(out->host) / sizeof(wchar_t));
    uc.lpszUrlPath = out->path;
    uc.dwUrlPathLength = (DWORD)(sizeof(out->path) / sizeof(wchar_t));

    wchar_t extra[1024] = {0};
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = (DWORD)(sizeof(extra) / sizeof(wchar_t));

    if (!WinHttpCrackUrl(url, 0, 0, &uc)) {
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return false;
    }

    out->is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out->port = uc.nPort;
    if (out->path[0] == L'\0') {
        ant_wstrcpy(out->path, sizeof(out->path) / sizeof(wchar_t), L"/");
    }
    if (extra[0] != L'\0') {
        size_t cur_len = wcslen(out->path);
        size_t max_len = sizeof(out->path) / sizeof(wchar_t);
        if (cur_len + wcslen(extra) + 1 < max_len) {
            wcscat(out->path, extra);
        }
    }
    return out->host[0] != L'\0';
}

void ant_sanitize_filename(wchar_t *name) {
    if (!name) return;
    const wchar_t *bad = L"\\/:*?\"<>|";
    for (wchar_t *p = name; *p; p++) {
        if (*p < 32 || wcschr(bad, *p) != NULL) {
            *p = L'_';
        }
    }
    /* Trim trailing dots and spaces */
    size_t len = wcslen(name);
    while (len > 0 && (name[len - 1] == L' ' || name[len - 1] == L'.')) {
        name[--len] = L'\0';
    }
    if (len == 0) {
        wcscpy(name, L"download.bin");
    }
}

void ant_extract_filename_from_url(const wchar_t *url, wchar_t *out, size_t out_cap) {
    if (!out || out_cap == 0) return;
    ant_wstrcpy(out, out_cap, L"download.bin");
    if (!url || !url[0]) return;

    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) return;

    /* Strip query string and fragment */
    wchar_t path_copy[ANT_MAX_URL];
    ant_wstrcpy(path_copy, ANT_MAX_URL, parsed.path);
    wchar_t *q = wcschr(path_copy, L'?');
    if (q) *q = L'\0';
    wchar_t *h = wcschr(path_copy, L'#');
    if (h) *h = L'\0';

    /* Strip trailing slash */
    size_t len = wcslen(path_copy);
    while (len > 1 && path_copy[len - 1] == L'/') {
        path_copy[--len] = L'\0';
    }

    wchar_t *slash = wcsrchr(path_copy, L'/');
    const wchar_t *base = slash ? (slash + 1) : path_copy;
    if (base[0] != L'\0') {
        url_decode_utf8_to_wide(base, out, out_cap);
        ant_sanitize_filename(out);
    }
}

bool ant_parse_content_disposition(const wchar_t *header, wchar_t *out, size_t out_cap) {
    if (!header || !out || out_cap == 0) return false;

    /* Prefer RFC 5987 filename*=UTF-8''... */
    const wchar_t *p = header;
    while (*p) {
        if (_wcsnicmp(p, L"filename*=", 10) == 0) {
            p += 10;
            while (*p == L' ' || *p == L'"') p++;
            const wchar_t *qt = wcsstr(p, L"''");
            if (qt) p = qt + 2;
            wchar_t raw[MAX_PATH] = {0};
            size_t i = 0;
            while (*p && *p != L';' && *p != L'"' && i + 1 < MAX_PATH) {
                raw[i++] = *p++;
            }
            raw[i] = L'\0';
            if (i > 0) {
                url_decode_utf8_to_wide(raw, out, out_cap);
                ant_sanitize_filename(out);
                return true;
            }
        }
        p++;
    }

    /* Fallback to filename="..." or filename=... */
    p = header;
    while (*p) {
        if (_wcsnicmp(p, L"filename=", 9) == 0) {
            p += 9;
            while (*p == L' ') p++;
            bool quoted = (*p == L'"');
            if (quoted) p++;
            wchar_t raw[MAX_PATH] = {0};
            size_t i = 0;
            while (*p && i + 1 < MAX_PATH) {
                if (quoted && *p == L'"') break;
                if (!quoted && (*p == L';' || *p == L'\r' || *p == L'\n')) break;
                raw[i++] = *p++;
            }
            raw[i] = L'\0';
            if (i > 0) {
                url_decode_utf8_to_wide(raw, out, out_cap);
                ant_sanitize_filename(out);
                return true;
            }
        }
        p++;
    }

    return false;
}

void ant_format_bytes(uint64_t bytes, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    if (bytes >= (1024ULL * 1024ULL * 1024ULL)) {
        swprintf(out, cap, L"%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    } else if (bytes >= (1024ULL * 1024ULL)) {
        swprintf(out, cap, L"%.2f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        swprintf(out, cap, L"%.1f KB", (double)bytes / 1024.0);
    } else {
        swprintf(out, cap, L"%llu B", (unsigned long long)bytes);
    }
}

void ant_format_speed(double bytes_per_sec, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    if (bytes_per_sec <= 0.5) {
        ant_wstrcpy(out, cap, L"0 B/s");
    } else if (bytes_per_sec >= (1024.0 * 1024.0)) {
        swprintf(out, cap, L"%.2f MB/s", bytes_per_sec / (1024.0 * 1024.0));
    } else if (bytes_per_sec >= 1024.0) {
        swprintf(out, cap, L"%.1f KB/s", bytes_per_sec / 1024.0);
    } else {
        swprintf(out, cap, L"%.0f B/s", bytes_per_sec);
    }
}

void ant_format_eta(uint64_t seconds, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    if (seconds == 0 || seconds > 99 * 3600) {
        ant_wstrcpy(out, cap, L"--:--");
        return;
    }
    uint64_t h = seconds / 3600;
    uint64_t m = (seconds % 3600) / 60;
    uint64_t s = seconds % 60;
    if (h > 0) {
        swprintf(out, cap, L"%02llu:%02llu:%02llu",
                 (unsigned long long)h, (unsigned long long)m, (unsigned long long)s);
    } else {
        swprintf(out, cap, L"%02llu:%02llu",
                 (unsigned long long)m, (unsigned long long)s);
    }
}
