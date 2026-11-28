#include "util/ed2k_link.h"
#include "util/md4.h"
#include "util/url_parser.h"

static int hex_nibble_w(wchar_t c) {
    if (c >= L'0' && c <= L'9') return (int)(c - L'0');
    if (c >= L'a' && c <= L'f') return (int)(c - L'a' + 10);
    if (c >= L'A' && c <= L'F') return (int)(c - L'A' + 10);
    return -1;
}

static void decode_ed2k_filename(const wchar_t *raw, size_t raw_len, wchar_t *out, size_t out_cap) {
    char utf8[1024];
    size_t u = 0;
    for (size_t i = 0; i < raw_len && u + 4 < sizeof(utf8); i++) {
        if (raw[i] == L'%' && i + 2 < raw_len) {
            int h1 = hex_nibble_w(raw[i + 1]);
            int h2 = hex_nibble_w(raw[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                utf8[u++] = (char)((h1 << 4) | h2);
                i += 2;
                continue;
            }
        }
        if (raw[i] < 128) {
            utf8[u++] = (char)raw[i];
        } else {
            char mb[8];
            int n = WideCharToMultiByte(CP_UTF8, 0, &raw[i], 1, mb, sizeof(mb), NULL, NULL);
            for (int k = 0; k < n && u + 1 < sizeof(utf8); k++) {
                utf8[u++] = mb[k];
            }
        }
    }
    utf8[u] = '\0';
    ant_utf8_to_wide(utf8, out, out_cap);
    ant_sanitize_filename(out);
}

static bool parse_host_port(const wchar_t *tok, size_t len, AntEd2kEndpoint *out) {
    if (!tok || len == 0 || !out) return false;
    const wchar_t *colon = NULL;
    for (size_t i = 0; i < len; i++) {
        if (tok[i] == L':') {
            colon = tok + i;
            break;
        }
    }
    if (!colon || colon == tok || colon + 1 >= tok + len) return false;

    size_t hlen = (size_t)(colon - tok);
    if (hlen == 0 || hlen >= sizeof(out->host)) return false;

    wchar_t whost[128] = {0};
    memcpy(whost, tok, hlen * sizeof(wchar_t));
    whost[hlen] = L'\0';

    wchar_t wport[16] = {0};
    size_t plen = (size_t)((tok + len) - (colon + 1));
    if (plen == 0 || plen >= 15) return false;
    memcpy(wport, colon + 1, plen * sizeof(wchar_t));
    wport[plen] = L'\0';

    wchar_t *endp = NULL;
    unsigned long port_val = wcstoul(wport, &endp, 10);
    if (!endp || *endp != L'\0' || port_val == 0 || port_val > 65535UL) return false;

    ant_wide_to_utf8(whost, out->host, sizeof(out->host));
    if (out->host[0] == '\0') return false;
    out->port = (uint16_t)port_val;
    return true;
}

static void parse_endpoint_list(const wchar_t *list, size_t len,
                                AntEd2kEndpoint *arr, int *count, int max_count) {
    size_t i = 0;
    while (i < len && *count < max_count) {
        size_t start = i;
        while (i < len && list[i] != L',') i++;
        size_t tlen = i - start;
        if (tlen > 0) {
            AntEd2kEndpoint ep;
            if (parse_host_port(list + start, tlen, &ep)) {
                arr[(*count)++] = ep;
            }
        }
        if (i < len && list[i] == L',') i++;
    }
}

bool ant_is_ed2k_url(const wchar_t *text) {
    if (!text) return false;
    while (*text == L' ' || *text == L'\t' || *text == L'\r' || *text == L'\n') text++;
    return _wcsnicmp(text, L"ed2k://|", 8) == 0;
}

bool ant_ed2k_parse_link(const wchar_t *url, AntEd2kLink *out) {
    if (!url || !out) return false;
    memset(out, 0, sizeof(*out));

    while (*url == L' ' || *url == L'\t' || *url == L'\r' || *url == L'\n') url++;
    if (_wcsnicmp(url, L"ed2k://|", 8) != 0) return false;

    const wchar_t *p = url + 8;

    /* Helper to extract next '|'-delimited field */
    const wchar_t *fields[16];
    size_t flens[16];
    int fcount = 0;

    while (*p && fcount < 16) {
        if (*p == L'/' && (p[1] == L'\0' || p[1] == L' ' || p[1] == L'\r' || p[1] == L'\n')) {
            break;
        }
        const wchar_t *start = p;
        while (*p && *p != L'|') p++;
        fields[fcount] = start;
        flens[fcount] = (size_t)(p - start);
        fcount++;
        if (*p == L'|') p++;
    }

    /* Minimum: |file|<name>|<size>|<hash>| */
    if (fcount < 4) return false;
    if (flens[0] != 4 || _wcsnicmp(fields[0], L"file", 4) != 0) return false;
    if (flens[1] == 0 || flens[2] == 0 || flens[3] != 32) return false;

    /* 1. Filename */
    decode_ed2k_filename(fields[1], flens[1], out->filename, MAX_PATH);
    if (out->filename[0] == L'\0') return false;

    /* 2. Exact byte size */
    wchar_t size_buf[32] = {0};
    if (flens[2] >= 31) return false;
    memcpy(size_buf, fields[2], flens[2] * sizeof(wchar_t));
    wchar_t *endp = NULL;
    uint64_t sz = _wcstoui64(size_buf, &endp, 10);
    if (!endp || *endp != L'\0' || sz == 0) return false;
    out->file_size = sz;

    /* 3. 32-char hex MD4 hash */
    wchar_t hash_buf[33] = {0};
    memcpy(hash_buf, fields[3], 32 * sizeof(wchar_t));
    if (!ant_hex_decode(hash_buf, out->file_hash, 16)) return false;

    /* 4. Optional trailing fields: h=<AICH>, sources,ip:port,..., server,ip:port */
    for (int i = 4; i < fcount; i++) {
        const wchar_t *f = fields[i];
        size_t fl = flens[i];
        if (fl == 0 || (fl == 1 && f[0] == L'/')) continue;

        if (fl > 2 && (f[0] == L'h' || f[0] == L'H') && f[1] == L'=') {
            size_t alen = fl - 2;
            if (alen >= sizeof(out->aich_hash) / sizeof(wchar_t)) {
                alen = sizeof(out->aich_hash) / sizeof(wchar_t) - 1;
            }
            memcpy(out->aich_hash, f + 2, alen * sizeof(wchar_t));
            out->aich_hash[alen] = L'\0';
        } else if (fl > 8 && _wcsnicmp(f, L"sources,", 8) == 0) {
            parse_endpoint_list(f + 8, fl - 8, out->sources, &out->source_count, ANT_ED2K_MAX_ENDPOINTS);
        } else if (fl > 7 && _wcsnicmp(f, L"server,", 7) == 0) {
            parse_endpoint_list(f + 7, fl - 7, out->servers, &out->server_count, ANT_ED2K_MAX_ENDPOINTS);
        } else if (fl > 8 && _wcsnicmp(f, L"servers,", 8) == 0) {
            parse_endpoint_list(f + 8, fl - 8, out->servers, &out->server_count, ANT_ED2K_MAX_ENDPOINTS);
        }
    }

    return true;
}
