#include "util/url_parser.h"
#include "util/ed2k_link.h"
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

    int req = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, NULL, 0);
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (req <= 0) {
        cp = CP_ACP;
        flags = 0;
        req = MultiByteToWideChar(cp, flags, utf8, -1, NULL, 0);
    }
    if (req <= 0) return;

    if ((size_t)req <= out_cap) {
        MultiByteToWideChar(cp, flags, utf8, -1, out, (int)out_cap);
        out[out_cap - 1] = L'\0';
        return;
    }

    wchar_t *tmp = (wchar_t *)malloc((size_t)req * sizeof(wchar_t));
    if (!tmp) return;
    if (MultiByteToWideChar(cp, flags, utf8, -1, tmp, req) > 0) {
        wcsncpy(out, tmp, out_cap - 1);
    }
    out[out_cap - 1] = L'\0';
    free(tmp);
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

static int b64_val(wchar_t c) {
    if (c >= L'A' && c <= L'Z') return (int)(c - L'A');
    if (c >= L'a' && c <= L'z') return (int)(c - L'a' + 26);
    if (c >= L'0' && c <= L'9') return (int)(c - L'0' + 52);
    if (c == L'+' || c == L'-') return 62;
    if (c == L'/' || c == L'_') return 63;
    return -1;
}

static bool b64_decode_wide(const wchar_t *b64, size_t b64_len, char *out, size_t out_cap, size_t *out_len) {
    if (!b64 || !out || out_cap == 0) return false;
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (size_t i = 0; i < b64_len; i++) {
        wchar_t c = b64[i];
        if (c == L'=') break;
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') continue;
        int v = b64_val(c);
        if (v < 0) return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n + 1 >= out_cap) return false;
            out[n++] = (char)((acc >> bits) & 0xFF);
        }
    }
    out[n] = '\0';
    if (out_len) *out_len = n;
    return n > 0;
}

static bool is_encoded_scheme(const wchar_t *p) {
    if (!p) return false;
    return (_wcsnicmp(p, L"thunder://", 10) == 0) ||
           (_wcsnicmp(p, L"flashget://", 11) == 0) ||
           (_wcsnicmp(p, L"qqdl://", 7) == 0);
}

bool ant_decode_download_url(const wchar_t *raw_url, wchar_t *out_url, size_t out_cap) {
    if (!raw_url || !out_url || out_cap == 0) return false;
    out_url[0] = L'\0';

    const wchar_t *p = raw_url;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;

    int kind = 0; /* 1=thunder, 2=flashget, 3=qqdl */
    const wchar_t *payload = NULL;
    if (_wcsnicmp(p, L"thunder://", 10) == 0) {
        kind = 1;
        payload = p + 10;
    } else if (_wcsnicmp(p, L"flashget://", 11) == 0) {
        kind = 2;
        payload = p + 11;
    } else if (_wcsnicmp(p, L"qqdl://", 7) == 0) {
        kind = 3;
        payload = p + 7;
    } else {
        return false;
    }

    const wchar_t *end = payload;
    while (*end && *end != L' ' && *end != L'\t' && *end != L'\r' && *end != L'\n') {
        if (kind == 2 && *end == L'&') break; /* flashget://...&uid */
        end++;
    }
    while (end > payload && end[-1] == L'/') end--;
    size_t plen = (size_t)(end - payload);
    if (plen < 4) return false;

    char raw_bytes[ANT_MAX_URL * 3];
    size_t raw_len = 0;
    if (!b64_decode_wide(payload, plen, raw_bytes, sizeof(raw_bytes), &raw_len)) {
        return false;
    }

    const char *inner = raw_bytes;
    size_t ilen = raw_len;
    if (kind == 1) {
        /* Thunder: "AA" + url + "ZZ" */
        if (ilen < 5 || strncmp(inner, "AA", 2) != 0 || strncmp(inner + ilen - 2, "ZZ", 2) != 0) {
            return false;
        }
        inner += 2;
        ilen -= 4;
    } else if (kind == 2) {
        /* FlashGet: "[FLASHGET]" + url + "[FLASHGET]" */
        if (ilen < 21 || strncmp(inner, "[FLASHGET]", 10) != 0 ||
            strncmp(inner + ilen - 10, "[FLASHGET]", 10) != 0) {
            return false;
        }
        inner += 10;
        ilen -= 20;
    }

    char inner_copy[ANT_MAX_URL * 3];
    if (ilen == 0 || ilen >= sizeof(inner_copy)) return false;
    memcpy(inner_copy, inner, ilen);
    inner_copy[ilen] = '\0';

    wchar_t decoded[ANT_MAX_URL];
    ant_utf8_to_wide(inner_copy, decoded, ANT_MAX_URL);

    if (ant_is_http_url(decoded)) {
        AntParsedUrl parsed;
        if (!ant_parse_url(decoded, &parsed)) return false;
    } else if (ant_is_ed2k_url(decoded)) {
        AntEd2kLink link;
        if (!ant_ed2k_parse_link(decoded, &link)) return false;
    } else {
        return false;
    }

    ant_wstrcpy(out_url, out_cap, decoded);
    return out_url[0] != L'\0';
}

bool ant_is_supported_url(const wchar_t *text) {
    if (!text) return false;
    if (ant_is_http_url(text)) return true;
    if (ant_is_ed2k_url(text)) {
        AntEd2kLink link;
        return ant_ed2k_parse_link(text, &link);
    }
    wchar_t decoded[ANT_MAX_URL];
    return ant_decode_download_url(text, decoded, ANT_MAX_URL);
}

bool ant_normalize_launch_url(const wchar_t *raw, wchar_t *out_url, size_t out_cap) {
    if (!raw || !out_url || out_cap == 0) return false;
    out_url[0] = L'\0';

    const wchar_t *start = raw;
    while (*start == L' ' || *start == L'\t' || *start == L'\r' || *start == L'\n') start++;
    size_t len = wcslen(start);
    while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t' ||
                       start[len - 1] == L'\r' || start[len - 1] == L'\n')) {
        len--;
    }
    if (len >= 2 && start[0] == L'"' && start[len - 1] == L'"') {
        start++;
        len -= 2;
        while (len > 0 && (*start == L' ' || *start == L'\t')) {
            start++;
            len--;
        }
        while (len > 0 && (start[len - 1] == L' ' || start[len - 1] == L'\t')) {
            len--;
        }
    }
    if (len == 0 || len >= ANT_MAX_URL || len >= out_cap) return false;

    wchar_t buf[ANT_MAX_URL];
    memcpy(buf, start, len * sizeof(wchar_t));
    buf[len] = L'\0';

    /* Normalize browser percent-encoded pipe separators (%7C) in eD2k protocol handoffs */
    if (_wcsnicmp(buf, L"ed2k://", 7) == 0) {
        wchar_t norm[ANT_MAX_URL];
        size_t o = 0;
        for (size_t i = 0; buf[i] && o + 1 < ANT_MAX_URL; i++) {
            if (buf[i] == L'%' && buf[i + 1] == L'7' &&
                (buf[i + 2] == L'C' || buf[i + 2] == L'c')) {
                norm[o++] = L'|';
                i += 2;
            } else {
                norm[o++] = buf[i];
            }
        }
        norm[o] = L'\0';
        while (o >= 3 && norm[o - 1] == L'/' && norm[o - 2] == L'/') {
            norm[--o] = L'\0';
        }
        if (o >= out_cap) return false;
        ant_wstrcpy(buf, ANT_MAX_URL, norm);
    }

    wchar_t decoded[ANT_MAX_URL];
    if (ant_decode_download_url(buf, decoded, ANT_MAX_URL)) {
        ant_wstrcpy(buf, ANT_MAX_URL, decoded);
    }

    if (ant_is_http_url(buf)) {
        AntParsedUrl parsed;
        if (!ant_parse_url(buf, &parsed)) return false;
    } else if (!ant_is_supported_url(buf)) {
        return false;
    }

    ant_wstrcpy(out_url, out_cap, buf);
    return true;
}

void ant_parse_cmdline_args(int argc, const wchar_t *const *argv, AntCmdLineOptions *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!argv || argc <= 1) return;

    for (int i = 1; i < argc; i++) {
        const wchar_t *arg = argv[i];
        if (!arg || !arg[0]) continue;
        if (_wcsicmp(arg, L"--minimized") == 0 ||
            _wcsicmp(arg, L"-m") == 0 ||
            _wcsicmp(arg, L"/minimized") == 0 ||
            _wcsicmp(arg, L"--tray") == 0 ||
            _wcsicmp(arg, L"--background") == 0) {
            out->start_minimized = true;
            continue;
        }
        if (!out->has_url) {
            wchar_t norm[ANT_MAX_URL];
            if (ant_normalize_launch_url(arg, norm, ANT_MAX_URL)) {
                ant_wstrcpy(out->url, ANT_MAX_URL, norm);
                out->has_url = true;
            }
        }
    }
}

bool ant_extract_clipboard_url(const wchar_t *text, wchar_t *out_url, size_t out_cap) {
    if (!text || !out_url || out_cap == 0) return false;
    out_url[0] = L'\0';

    const wchar_t *p = text;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;
    bool is_http = ant_is_http_url(p);
    bool is_ed2k = !is_http && ant_is_ed2k_url(p);
    bool is_enc  = !is_http && !is_ed2k && is_encoded_scheme(p);
    if (!is_http && !is_ed2k && !is_enc) return false;

    const wchar_t *start = p;
    while (*p && *p != L'\r' && *p != L'\n') {
        p++;
    }
    const wchar_t *end = p;
    while (end > start && (end[-1] == L' ' || end[-1] == L'\t')) {
        end--;
    }

    /* Reject multi-line clipboard content (e.g., copied article/paragraph) */
    while (*p) {
        if (*p != L' ' && *p != L'\t' && *p != L'\r' && *p != L'\n') {
            return false;
        }
        p++;
    }

    size_t len = (size_t)(end - start);
    if (len < 10 || len >= out_cap) return false;

    /* Reject embedded whitespace inside HTTP URLs (eD2k filenames may occasionally contain spaces) */
    if (is_http) {
        for (size_t i = 0; i < len; i++) {
            if (start[i] == L' ' || start[i] == L'\t') return false;
        }
    }

    memcpy(out_url, start, len * sizeof(wchar_t));
    out_url[len] = L'\0';

    if (is_enc) {
        wchar_t decoded[ANT_MAX_URL];
        if (!ant_decode_download_url(out_url, decoded, ANT_MAX_URL)) {
            out_url[0] = L'\0';
            return false;
        }
        ant_wstrcpy(out_url, out_cap, decoded);
        return true;
    }

    if (is_ed2k) {
        AntEd2kLink link;
        if (!ant_ed2k_parse_link(out_url, &link)) {
            out_url[0] = L'\0';
            return false;
        }
        return true;
    }

    AntParsedUrl parsed;
    if (!ant_parse_url(out_url, &parsed)) {
        out_url[0] = L'\0';
        return false;
    }
    if (!wcschr(parsed.host, L'.') && _wcsicmp(parsed.host, L"localhost") != 0) {
        out_url[0] = L'\0';
        return false;
    }
    return true;
}

static bool extract_ext_from_segment(const wchar_t *seg, wchar_t *out_ext, size_t cap) {
    if (!seg || !seg[0] || !out_ext || cap == 0) return false;
    out_ext[0] = L'\0';

    wchar_t decoded[512];
    url_decode_utf8_to_wide(seg, decoded, 512);

    /* Strip trailing quotes/spaces/semicolons */
    size_t len = wcslen(decoded);
    while (len > 0 && (decoded[len - 1] == L' ' || decoded[len - 1] == L'"' ||
                       decoded[len - 1] == L'\'' || decoded[len - 1] == L';')) {
        decoded[--len] = L'\0';
    }

    const wchar_t *slash = wcsrchr(decoded, L'/');
    const wchar_t *bslash = wcsrchr(decoded, L'\\');
    const wchar_t *base = decoded;
    if (slash && slash + 1 > base) base = slash + 1;
    if (bslash && bslash + 1 > base) base = bslash + 1;

    const wchar_t *dot = wcsrchr(base, L'.');
    if (!dot || dot == base) return false;
    const wchar_t *ext = dot + 1;
    size_t elen = wcslen(ext);
    if (elen == 0 || elen > 10 || elen >= cap) return false;

    for (size_t i = 0; i < elen; i++) {
        if (!iswalnum((wint_t)ext[i])) return false;
        out_ext[i] = (wchar_t)towlower((wint_t)ext[i]);
    }
    out_ext[elen] = L'\0';
    return true;
}

static bool ext_matches_list(const wchar_t *ext, const wchar_t *ext_list) {
    if (!ext || !ext[0]) return false;

    /* Check whether user supplied a non-empty list */
    bool has_tokens = false;
    if (ext_list) {
        const wchar_t *p = ext_list;
        while (*p) {
            while (*p == L',' || *p == L';' || *p == L' ' || *p == L'\t' ||
                   *p == L'|' || *p == L'\r' || *p == L'\n') {
                p++;
            }
            if (!*p) break;
            if (*p == L'.') p++;
            const wchar_t *tok_start = p;
            while (*p && *p != L',' && *p != L';' && *p != L' ' && *p != L'\t' &&
                   *p != L'|' && *p != L'\r' && *p != L'\n') {
                p++;
            }
            size_t tlen = (size_t)(p - tok_start);
            if (tlen > 0) {
                has_tokens = true;
                if (tlen == wcslen(ext) && _wcsnicmp(tok_start, ext, tlen) == 0) {
                    return true;
                }
            }
        }
    }

    if (has_tokens) {
        return false;
    }

    /* Empty list fallback: match any file extension except common web page/script types */
    static const wchar_t *const web_exts[] = {
        L"html", L"htm", L"shtml", L"xhtml", L"php", L"asp", L"aspx",
        L"jsp", L"jspx", L"cfm", L"cgi", L"css", L"js", L"mjs", L"do", L"action"
    };
    for (size_t i = 0; i < sizeof(web_exts) / sizeof(web_exts[0]); i++) {
        if (_wcsicmp(ext, web_exts[i]) == 0) return false;
    }
    return true;
}

bool ant_is_downloadable_url(const wchar_t *url, const wchar_t *ext_list) {
    if (!url) return false;
    wchar_t decoded[ANT_MAX_URL];
    if (ant_decode_download_url(url, decoded, ANT_MAX_URL)) {
        return ant_is_downloadable_url(decoded, ext_list);
    }
    if (ant_is_ed2k_url(url)) {
        AntEd2kLink link;
        return ant_ed2k_parse_link(url, &link);
    }
    if (!ant_is_http_url(url)) return false;

    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) return false;

    wchar_t path_copy[ANT_MAX_URL];
    ant_wstrcpy(path_copy, ANT_MAX_URL, parsed.path);

    /* Strip fragment */
    wchar_t *hash = wcschr(path_copy, L'#');
    if (hash) *hash = L'\0';

    /* Split query string */
    wchar_t *query = wcschr(path_copy, L'?');
    if (query) {
        *query = L'\0';
        query++;
    }

    /* 1. Check path filename extension */
    size_t plen = wcslen(path_copy);
    while (plen > 1 && path_copy[plen - 1] == L'/') {
        path_copy[--plen] = L'\0';
    }
    const wchar_t *slash = wcsrchr(path_copy, L'/');
    const wchar_t *base = slash ? (slash + 1) : path_copy;

    wchar_t ext[16];
    if (extract_ext_from_segment(base, ext, 16) && ext_matches_list(ext, ext_list)) {
        return true;
    }

    /* 2. Check common download filename query parameters */
    if (query && query[0]) {
        static const wchar_t *const dl_keys[] = {
            L"file", L"filename", L"name", L"download", L"dl", L"attname",
            L"response-content-disposition", L"rscd"
        };
        wchar_t *cur = query;
        while (cur && *cur) {
            wchar_t *amp = wcschr(cur, L'&');
            if (amp) *amp = L'\0';

            wchar_t *eq = wcschr(cur, L'=');
            if (eq && eq > cur && eq[1] != L'\0') {
                *eq = L'\0';
                const wchar_t *key = cur;
                const wchar_t *val = eq + 1;

                bool key_match = false;
                for (size_t i = 0; i < sizeof(dl_keys) / sizeof(dl_keys[0]); i++) {
                    if (_wcsicmp(key, dl_keys[i]) == 0) {
                        key_match = true;
                        break;
                    }
                }
                if (key_match) {
                    wchar_t decoded_val[512];
                    url_decode_utf8_to_wide(val, decoded_val, 512);
                    /* Handle Content-Disposition inside query param (e.g., S3/OSS signed URLs) */
                    wchar_t cd_name[MAX_PATH];
                    if (ant_parse_content_disposition(decoded_val, cd_name, MAX_PATH)) {
                        if (extract_ext_from_segment(cd_name, ext, 16) && ext_matches_list(ext, ext_list)) {
                            return true;
                        }
                    } else if (extract_ext_from_segment(decoded_val, ext, 16) && ext_matches_list(ext, ext_list)) {
                        return true;
                    }
                }
            }
            cur = amp ? (amp + 1) : NULL;
        }
    }

    return false;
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

    wchar_t decoded[ANT_MAX_URL];
    if (ant_decode_download_url(url, decoded, ANT_MAX_URL)) {
        url = decoded;
    }

    if (ant_is_ed2k_url(url)) {
        AntEd2kLink link;
        if (ant_ed2k_parse_link(url, &link) && link.filename[0]) {
            ant_wstrcpy(out, out_cap, link.filename);
        }
        return;
    }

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
