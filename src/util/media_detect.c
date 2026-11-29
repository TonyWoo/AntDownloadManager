#include "util/media_detect.h"
#include "util/url_parser.h"
#include <wctype.h>

static bool host_matches(const wchar_t *host, const wchar_t *domain) {
    if (!host || !domain) return false;
    size_t hl = wcslen(host);
    size_t dl = wcslen(domain);
    if (hl == dl) return _wcsicmp(host, domain) == 0;
    if (hl > dl && host[hl - dl - 1] == L'.') {
        return _wcsicmp(host + (hl - dl), domain) == 0;
    }
    return false;
}

static int hex_val_w(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

static void url_decode_param(const wchar_t *in, wchar_t *out, size_t cap) {
    char utf8[ANT_MAX_URL];
    size_t u = 0;
    for (size_t i = 0; in[i] && u + 4 < sizeof(utf8); i++) {
        if (in[i] == L'%' && in[i + 1] && in[i + 2]) {
            int h1 = hex_val_w(in[i + 1]);
            int h2 = hex_val_w(in[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                utf8[u++] = (char)((h1 << 4) | h2);
                i += 2;
                continue;
            }
        }
        if (in[i] == L'+') {
            utf8[u++] = ' ';
        } else if (in[i] < 128) {
            utf8[u++] = (char)in[i];
        } else {
            char mb[8];
            int n = WideCharToMultiByte(CP_UTF8, 0, &in[i], 1, mb, sizeof(mb), NULL, NULL);
            for (int k = 0; k < n && u + 1 < sizeof(utf8); k++) utf8[u++] = mb[k];
        }
    }
    utf8[u] = '\0';
    ant_utf8_to_wide(utf8, out, cap);
}

static bool extract_query_param(const wchar_t *path_and_query, const wchar_t *key,
                                wchar_t *out, size_t cap) {
    if (!path_and_query || !key || !out || cap == 0) return false;
    out[0] = L'\0';
    const wchar_t *q = wcschr(path_and_query, L'?');
    if (!q) return false;
    q++;
    size_t klen = wcslen(key);
    while (*q && *q != L'#') {
        const wchar_t *amp = q;
        while (*amp && *amp != L'&' && *amp != L'#') amp++;
        const wchar_t *eq = q;
        while (eq < amp && *eq != L'=') eq++;
        if (eq < amp && (size_t)(eq - q) == klen && _wcsnicmp(q, key, klen) == 0) {
            wchar_t raw[ANT_MAX_URL];
            size_t vlen = (size_t)(amp - (eq + 1));
            if (vlen >= ANT_MAX_URL) vlen = ANT_MAX_URL - 1;
            memcpy(raw, eq + 1, vlen * sizeof(wchar_t));
            raw[vlen] = L'\0';
            url_decode_param(raw, out, cap);
            return out[0] != L'\0';
        }
        if (*amp == L'&') q = amp + 1;
        else break;
    }
    return false;
}

static bool unwrap_redirect_once(const wchar_t *url, wchar_t *out, size_t cap) {
    AntParsedUrl p;
    if (!ant_parse_url(url, &p)) return false;

    const wchar_t *param_key = NULL;
    if (host_matches(p.host, L"youtube.com") && _wcsnicmp(p.path, L"/redirect?", 10) == 0) {
        param_key = L"q";
    } else if (host_matches(p.host, L"google.com") && _wcsnicmp(p.path, L"/url?", 5) == 0) {
        param_key = L"q";
    } else if (host_matches(p.host, L"l.facebook.com") && _wcsnicmp(p.path, L"/l.php?", 7) == 0) {
        param_key = L"u";
    } else if (host_matches(p.host, L"l.instagram.com") && wcschr(p.path, L'?')) {
        param_key = L"u";
    } else if (host_matches(p.host, L"out.reddit.com") && wcschr(p.path, L'?')) {
        param_key = L"url";
    } else if (host_matches(p.host, L"steamcommunity.com") && _wcsnicmp(p.path, L"/linkfilter/", 12) == 0) {
        param_key = L"url";
    }

    if (!param_key) return false;
    wchar_t inner[ANT_MAX_URL] = {0};
    if (!extract_query_param(p.path, param_key, inner, ANT_MAX_URL)) {
        if (wcscmp(param_key, L"q") == 0) {
            if (!extract_query_param(p.path, L"url", inner, ANT_MAX_URL)) return false;
        } else {
            return false;
        }
    }
    if (!ant_is_http_url(inner)) return false;
    ant_wstrcpy(out, cap, inner);
    return true;
}

void ant_media_canonicalize_url(const wchar_t *url, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    if (!url) return;

    while (*url == L' ' || *url == L'\t' || *url == L'\r' || *url == L'\n') url++;
    wchar_t cur[ANT_MAX_URL];
    ant_wstrcpy(cur, ANT_MAX_URL, url);
    size_t len = wcslen(cur);
    while (len > 0 && (cur[len - 1] == L' ' || cur[len - 1] == L'\t' ||
                       cur[len - 1] == L'\r' || cur[len - 1] == L'\n')) {
        cur[--len] = L'\0';
    }

    /* Unwrap up to 3 redirect wrapper layers */
    for (int i = 0; i < 3; i++) {
        wchar_t next[ANT_MAX_URL] = {0};
        if (unwrap_redirect_once(cur, next, ANT_MAX_URL) && wcscmp(next, cur) != 0) {
            ant_wstrcpy(cur, ANT_MAX_URL, next);
        } else {
            break;
        }
    }

    AntParsedUrl p;
    if (!ant_parse_url(cur, &p)) {
        ant_wstrcpy(out, cap, cur);
        return;
    }

    /* Strip Bilibili locale prefix: /zh-Hans/video/... -> /video/... */
    if (host_matches(p.host, L"bilibili.com")) {
        const wchar_t *vpos = wcsstr(p.path, L"/video/");
        if (!vpos) vpos = wcsstr(p.path, L"/bangumi/");
        if (vpos && vpos > p.path && p.path[0] == L'/') {
            /* Ensure prefix looks like locale segment (e.g., /zh-Hans, /en, /ja) */
            size_t pref_len = (size_t)(vpos - (p.path + 1));
            if (pref_len >= 2 && pref_len <= 10) {
                bool valid_loc = true;
                for (size_t k = 1; p.path + k < vpos; k++) {
                    wchar_t ch = p.path[k];
                    if (!iswalpha((wint_t)ch) && ch != L'-' && ch != L'_') {
                        valid_loc = false;
                        break;
                    }
                }
                if (valid_loc) {
                    const wchar_t *scheme = p.is_https ? L"https" : L"http";
                    swprintf(out, cap, L"%ls://%ls%ls", scheme, p.host, vpos);
                    return;
                }
            }
        }
    }

    /* Rewrite rednote.com -> www.xiaohongshu.com */
    if (host_matches(p.host, L"rednote.com") &&
        (_wcsnicmp(p.path, L"/explore/", 9) == 0 || _wcsnicmp(p.path, L"/discovery/item/", 16) == 0)) {
        swprintf(out, cap, L"https://www.xiaohongshu.com%ls", p.path);
        return;
    }

    /* Dropbox share link ?dl=0 -> ?dl=1 */
    if (host_matches(p.host, L"dropbox.com") &&
        (_wcsnicmp(p.path, L"/s/", 3) == 0 || _wcsnicmp(p.path, L"/scl/fi/", 8) == 0)) {
        wchar_t *dl0 = wcsstr(cur, L"dl=0");
        if (dl0 && (dl0 == cur || dl0[-1] == L'?' || dl0[-1] == L'&')) {
            dl0[3] = L'1';
        } else if (!wcsstr(cur, L"dl=1")) {
            size_t cl = wcslen(cur);
            if (cl + 6 < ANT_MAX_URL) {
                wcscat(cur, wcschr(cur, L'?') ? L"&dl=1" : L"?dl=1");
            }
        }
    }

    ant_wstrcpy(out, cap, cur);
}

typedef struct {
    const wchar_t *domain;
    const wchar_t *name;
} MediaSiteEntry;

static const MediaSiteEntry g_media_sites[] = {
    { L"youtube.com",     L"YouTube" },
    { L"youtu.be",        L"YouTube" },
    { L"music.youtube.com", L"YouTube" },
    { L"bilibili.com",    L"Bilibili" },
    { L"b23.tv",          L"Bilibili" },
    { L"live.bilibili.com", L"Bilibili" },
    { L"x.com",           L"X" },
    { L"twitter.com",     L"X" },
    { L"douyin.com",      L"Douyin" },
    { L"iesdouyin.com",   L"Douyin" },
    { L"tiktok.com",      L"TikTok" },
    { L"instagram.com",   L"Instagram" },
    { L"vimeo.com",       L"Vimeo" },
    { L"twitch.tv",       L"Twitch" },
    { L"dailymotion.com", L"Dailymotion" },
    { L"xiaohongshu.com", L"Xiaohongshu" },
    { L"xhslink.com",     L"Xiaohongshu" },
    { L"weibo.com",       L"Weibo" },
    { L"acfun.cn",        L"AcFun" },
    { L"nicovideo.jp",    L"Niconico" },
    { L"soundcloud.com",  L"SoundCloud" },
    { L"facebook.com",    L"Facebook" },
    { L"fb.watch",        L"Facebook" },
    { L"reddit.com",      L"Reddit" },
    { L"redd.it",         L"Reddit" },
    { L"v.qq.com",        L"Tencent Video" },
    { L"youku.com",       L"Youku" },
    { L"iqiyi.com",       L"iQIYI" },
    { L"mgtv.com",        L"MangoTV" },
    { L"douyu.com",       L"DouYu" },
    { L"huya.com",        L"Huya" },
    { L"kuaishou.com",    L"Kuaishou" }
};

static bool path_has_ext(const wchar_t *path, const wchar_t *ext) {
    if (!path || !ext) return false;
    wchar_t clean[ANT_MAX_URL];
    ant_wstrcpy(clean, ANT_MAX_URL, path);
    wchar_t *q = wcschr(clean, L'?');
    if (q) *q = L'\0';
    wchar_t *h = wcschr(clean, L'#');
    if (h) *h = L'\0';
    size_t len = wcslen(clean);
    while (len > 1 && clean[len - 1] == L'/') clean[--len] = L'\0';
    const wchar_t *slash = wcsrchr(clean, L'/');
    const wchar_t *base = slash ? (slash + 1) : clean;
    const wchar_t *dot = wcsrchr(base, L'.');
    if (!dot || dot == base) return false;
    return _wcsicmp(dot + 1, ext) == 0;
}

static bool is_direct_media_or_file_ext(const wchar_t *path) {
    static const wchar_t *const exts[] = {
        L"mp4", L"mkv", L"webm", L"mov", L"avi", L"flv", L"ts", L"m4v", L"ogv",
        L"mp3", L"m4a", L"flac", L"wav", L"aac", L"ogg", L"opus", L"wma",
        L"zip", L"rar", L"7z", L"tar", L"gz", L"xz", L"bz2", L"iso", L"img",
        L"exe", L"msi", L"dmg", L"deb", L"rpm", L"apk", L"pdf", L"bin",
        L"jpg", L"jpeg", L"png", L"webp", L"gif"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if (path_has_ext(path, exts[i])) return true;
    }
    return false;
}

const wchar_t *ant_media_site_name_for_url(const wchar_t *url) {
    if (!url || !ant_is_http_url(url)) return NULL;
    AntParsedUrl p;
    if (!ant_parse_url(url, &p)) return NULL;
    for (size_t i = 0; i < sizeof(g_media_sites) / sizeof(g_media_sites[0]); i++) {
        if (host_matches(p.host, g_media_sites[i].domain)) {
            return g_media_sites[i].name;
        }
    }
    return NULL;
}

bool ant_media_is_hls_url(const wchar_t *url) {
    if (!url || !ant_is_http_url(url)) return false;
    AntParsedUrl p;
    if (!ant_parse_url(url, &p)) return false;
    if (path_has_ext(p.path, L"m3u8") || path_has_ext(p.path, L"m3u")) {
        return true;
    }
    /* Some CDNs put .m3u8 in query or path segment like /playlist.m3u8/chunk */
    if (wcsstr(p.path, L".m3u8?") || wcsstr(p.path, L".m3u8&")) {
        return true;
    }
    return false;
}

static bool is_valid_id_chars(const wchar_t *s, size_t min_len, size_t max_len) {
    size_t n = wcslen(s);
    if (n < min_len || n > max_len) return false;
    for (size_t i = 0; i < n; i++) {
        wchar_t c = s[i];
        if (!iswalnum((wint_t)c) && c != L'-' && c != L'_') return false;
    }
    return true;
}

bool ant_media_detect(const wchar_t *url, AntMediaDetectInfo *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!url || !ant_is_http_url(url)) return false;

    ant_media_canonicalize_url(url, out->canonical_url, ANT_MAX_URL);
    AntParsedUrl p;
    if (!ant_parse_url(out->canonical_url, &p)) return false;

    /* 1. HLS / M3U8 takes priority over site hostnames */
    if (ant_media_is_hls_url(out->canonical_url)) {
        out->kind = ANT_MEDIA_HLS;
        const wchar_t *sn = ant_media_site_name_for_url(out->canonical_url);
        if (sn) ant_wstrcpy(out->site_name, 64, sn);
        else ant_wstrcpy(out->site_name, 64, L"HLS");
        return true;
    }

    /* 2. Direct file/media links (even on CDN subdomains of sites) stay direct HTTP */
    if (is_direct_media_or_file_ext(p.path)) {
        out->kind = ANT_MEDIA_DIRECT;
        return true;
    }

    /* 3. Known video/audio platforms */
    const wchar_t *site = ant_media_site_name_for_url(out->canonical_url);
    if (site) {
        out->kind = ANT_MEDIA_SITE;
        ant_wstrcpy(out->site_name, 64, site);

        if (host_matches(p.host, L"youtube.com") || host_matches(p.host, L"youtu.be")) {
            out->is_youtube = true;
            wchar_t vid[64] = {0};
            wchar_t list_id[128] = {0};
            bool has_v = extract_query_param(p.path, L"v", vid, 64) && is_valid_id_chars(vid, 11, 11);
            if (!has_v && host_matches(p.host, L"youtu.be") && p.path[0] == L'/') {
                size_t i = 0;
                while (p.path[1 + i] && p.path[1 + i] != L'/' && p.path[1 + i] != L'?' && i < 15) {
                    vid[i] = p.path[1 + i];
                    i++;
                }
                vid[i] = L'\0';
                has_v = is_valid_id_chars(vid, 11, 11);
            }
            if (has_v && extract_query_param(p.path, L"list", list_id, 128) &&
                is_valid_id_chars(list_id, 2, 120)) {
                out->has_playlist_ref = true;
                swprintf(out->playlist_url, ANT_MAX_URL, L"https://www.youtube.com/playlist?list=%ls", list_id);
            }
        } else if (host_matches(p.host, L"bilibili.com")) {
            out->is_bilibili = true;
            if (_wcsnicmp(p.path, L"/video/", 7) == 0) {
                /* Extract BV id */
                const wchar_t *bvs = p.path + 7;
                size_t bi = 0;
                while (bvs[bi] && bvs[bi] != L'/' && bvs[bi] != L'?' && bvs[bi] != L'#' && bi + 1 < 32) {
                    out->bilibili_bvid[bi] = bvs[bi];
                    bi++;
                }
                out->bilibili_bvid[bi] = L'\0';

                wchar_t pval[32] = {0};
                if (extract_query_param(p.path, L"p", pval, 32)) {
                    unsigned long pn = wcstoul(pval, NULL, 10);
                    if (pn > 0) {
                        out->bilibili_part_index = (uint32_t)pn;
                        out->has_playlist_ref = true;
                        swprintf(out->playlist_url, ANT_MAX_URL, L"https://www.bilibili.com/video/%ls/", out->bilibili_bvid);
                    }
                } else if (out->bilibili_bvid[0]) {
                    out->is_bilibili_multi_p = true;
                }
            }
        }
        return true;
    }

    out->kind = ANT_MEDIA_DIRECT;
    return true;
}

bool ant_media_is_site_url(const wchar_t *url) {
    AntMediaDetectInfo info;
    return ant_media_detect(url, &info) && info.kind == ANT_MEDIA_SITE;
}

bool ant_media_is_monitorable_url(const wchar_t *url) {
    AntMediaDetectInfo info;
    if (!ant_media_detect(url, &info)) return false;
    return info.kind == ANT_MEDIA_HLS || info.kind == ANT_MEDIA_SITE;
}
