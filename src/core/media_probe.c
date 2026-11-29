#include "core/media_probe.h"
#include "core/http_client.h"
#include "core/proto_hls.h"
#include "core/sidecar.h"
#include "core/storage.h"
#include "util/crc32.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include <ctype.h>

static bool ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nlen) return true;
    }
    return false;
}

void ant_media_probe_free(AntMediaProbeResult *res) {
    if (!res) return;
    free(res->entries);
    res->entries = NULL;
    res->entry_count = 0;
}

static bool is_windows_reserved_name(const wchar_t *stem) {
    if (!stem || !stem[0]) return false;
    static const wchar_t *const reserved[] = {
        L"CON", L"PRN", L"AUX", L"NUL",
        L"COM1", L"COM2", L"COM3", L"COM4", L"COM5", L"COM6", L"COM7", L"COM8", L"COM9",
        L"LPT1", L"LPT2", L"LPT3", L"LPT4", L"LPT5", L"LPT6", L"LPT7", L"LPT8", L"LPT9"
    };
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++) {
        if (_wcsicmp(stem, reserved[i]) == 0) return true;
    }
    return false;
}

static void clean_filename_stem(const wchar_t *src, wchar_t *dst, size_t max_chars) {
    if (!dst || max_chars == 0) return;
    dst[0] = L'\0';
    if (!src || !src[0]) return;

    const wchar_t *bad = L"\\/:*?\"<>|";
    size_t len = 0;
    bool prev_space = true; /* skip leading whitespace */

    for (const wchar_t *p = src; *p && len + 1 < max_chars; p++) {
        wchar_t ch = *p;
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ') {
            if (!prev_space) {
                dst[len++] = L' ';
                prev_space = true;
            }
            continue;
        }
        prev_space = false;
        if (ch < 32 || wcschr(bad, ch) != NULL) {
            dst[len++] = L'_';
        } else {
            dst[len++] = ch;
        }
    }

    /* Do not split a UTF-16 surrogate pair at the truncation boundary */
    if (len > 0 && dst[len - 1] >= 0xD800 && dst[len - 1] <= 0xDBFF) {
        len--;
    }

    while (len > 0 && (dst[len - 1] == L' ' || dst[len - 1] == L'.')) {
        len--;
    }
    dst[len] = L'\0';

    if (is_windows_reserved_name(dst) && len + 2 < max_chars) {
        memmove(dst + 1, dst, (len + 1) * sizeof(wchar_t));
        dst[0] = L'_';
    }
}

void ant_media_build_suggested_filename(const wchar_t *title,
                                        const wchar_t *fallback_stem,
                                        const wchar_t *ext,
                                        wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';

    const wchar_t *e = (ext && ext[0]) ? ext : L"mp4";
    if (e[0] == L'.') e++;
    if (!e[0]) e = L"mp4";

    size_t ext_len = wcslen(e) + 1; /* '.' + ext */
    size_t stem_cap = 141;          /* cap stem at 140 chars to stay well within MAX_PATH */
    if (cap > ext_len && (cap - ext_len) < stem_cap) {
        stem_cap = cap - ext_len;
    }

    wchar_t stem[144];
    clean_filename_stem(title, stem, stem_cap);
    if (!stem[0]) {
        clean_filename_stem(fallback_stem, stem, stem_cap);
    }
    if (!stem[0]) {
        ant_wstrcpy(stem, stem_cap, L"video");
    }

    swprintf(out, cap, L"%ls.%ls", stem, e);
}

void ant_media_classify_error(const char *stderr_utf8, AntMediaErrorCode *out_code,
                              wchar_t *out_msg, size_t cap) {
    AntMediaErrorCode code = ANT_MERR_UNKNOWN;
    bool en = (ant_i18n_get_lang() == ANT_LANG_EN_US);

    if (!stderr_utf8 || !stderr_utf8[0]) {
        code = ANT_MERR_UNKNOWN;
        if (out_code) *out_code = code;
        if (out_msg) ant_wstrcpy(out_msg, cap, en ? L"Media probe failed" : L"媒体信息解析失败");
        return;
    }

    if (ci_has(stderr_utf8, "could not copy chrome cookie database") ||
        (ci_has(stderr_utf8, "could not copy") && ci_has(stderr_utf8, "cookie")) ||
        ci_has(stderr_utf8, "failed to decrypt with dpapi") ||
        ci_has(stderr_utf8, "decrypt with dpapi") ||
        ci_has(stderr_utf8, "app-bound") ||
        (ci_has(stderr_utf8, "could not find") && ci_has(stderr_utf8, "cookies database")) ||
        (ci_has(stderr_utf8, "permissionerror") && ci_has(stderr_utf8, "cookie"))) {
        code = ANT_MERR_COOKIE_BROWSER_FAIL;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Cannot read Chrome/Edge cookies directly (locked/DPAPI-encrypted on Windows). Open the Cookie Export Wizard to import cookies.txt, or use Firefox."
               : L"无法直接读取 Chrome/Edge Cookies（Windows 新版已加密并锁定数据库），请点击「Cookies 导出引导向导」导入 cookies.txt，或改用 Firefox");
    } else if (ci_has(stderr_utf8, "drm") || ci_has(stderr_utf8, "widevine") ||
               ci_has(stderr_utf8, "fairplay") || ci_has(stderr_utf8, "playready") ||
               ci_has(stderr_utf8, "protected by drm")) {
        code = ANT_MERR_DRM;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"This content is DRM-protected and cannot be downloaded"
               : L"该视频受版权保护 (DRM)，无法下载");
    } else if (ci_has(stderr_utf8, "confirm you're not a bot") ||
               ci_has(stderr_utf8, "confirm you\xe2\x80\x99re not a bot") ||
               ci_has(stderr_utf8, "captcha") || ci_has(stderr_utf8, "cloudflare") ||
               ci_has(stderr_utf8, "argus") || ci_has(stderr_utf8, "verify")) {
        code = ANT_MERR_NEED_VERIFY;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Site requires verification or Cookies: click 'Cookie Export Wizard' below to import cookies.txt."
               : L"网站需要人机验证或登录态：请点击下方「Cookies 导出引导向导」导入 cookies.txt。");
    } else if (ci_has(stderr_utf8, "sign in") || ci_has(stderr_utf8, "login") ||
               ci_has(stderr_utf8, "logged in") || ci_has(stderr_utf8, "cookies") ||
               ci_has(stderr_utf8, "age-restricted") || ci_has(stderr_utf8, "members-only") ||
               ci_has(stderr_utf8, "private video") || ci_has(stderr_utf8, "vip")) {
        code = ANT_MERR_NEED_LOGIN;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Login required: click 'Cookie Export Wizard' below to import cookies.txt."
               : L"该视频需要登录态才能下载：请点击下方「Cookies 导出引导向导」导入 cookies.txt。");
    } else if (ci_has(stderr_utf8, "not available in your country") ||
               ci_has(stderr_utf8, "geo-restricted") || ci_has(stderr_utf8, "region")) {
        code = ANT_MERR_GEO;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Region/geo-restricted content (configure Proxy in Settings)"
               : L"该视频有地区限制（可在设置中配置代理后重试）");
    } else if (ci_has(stderr_utf8, "429") || ci_has(stderr_utf8, "too many requests") ||
               ci_has(stderr_utf8, "rate limit")) {
        code = ANT_MERR_RATE_LIMITED;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Rate limited (HTTP 429), please retry later"
               : L"请求过于频繁 (HTTP 429)，请稍后再试");
    } else if (ci_has(stderr_utf8, "unavailable") || ci_has(stderr_utf8, "removed") ||
               ci_has(stderr_utf8, "deleted") || ci_has(stderr_utf8, "404")) {
        code = ANT_MERR_UNAVAILABLE;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Video is unavailable or has been deleted"
               : L"视频不存在或已被删除");
    } else if (ci_has(stderr_utf8, "unsupported url") || ci_has(stderr_utf8, "no video formats")) {
        code = ANT_MERR_NO_MEDIA;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"No downloadable video or audio found on this page"
               : L"未在该页面找到可下载的视频或音频");
    } else if (ci_has(stderr_utf8, "timed out") || ci_has(stderr_utf8, "getaddrinfo") ||
               ci_has(stderr_utf8, "connection") || ci_has(stderr_utf8, "unable to download webpage")) {
        code = ANT_MERR_NETWORK;
        if (out_msg) ant_wstrcpy(out_msg, cap,
            en ? L"Network connection failed (check network or proxy settings)"
               : L"网络连接失败（请检查网络或代理设置）");
    } else {
        /* Copy last meaningful error line */
        const char *err_pos = strstr(stderr_utf8, "ERROR:");
        if (!err_pos) err_pos = stderr_utf8;
        char snippet[240];
        size_t i = 0;
        while (err_pos[i] && err_pos[i] != '\r' && err_pos[i] != '\n' && i + 1 < sizeof(snippet)) {
            snippet[i] = err_pos[i];
            i++;
        }
        snippet[i] = '\0';
        if (out_msg) ant_utf8_to_wide(snippet, out_msg, cap);
    }

    if (out_code) *out_code = code;
}

static bool json_num_field(const AntJsonVal *obj, const char *key, double *out) {
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (!v || v->type != ANT_JSON_NUMBER) return false;
    if (out) *out = v->is_int ? (double)v->i64 : v->num;
    return true;
}

static uint64_t format_size_bytes(const AntJsonVal *f, double duration) {
    uint64_t sz = 0;
    if (ant_json_get_u64(f, "filesize", &sz) && sz > 0) return sz;
    if (ant_json_get_u64(f, "filesize_approx", &sz) && sz > 0) return sz;
    double tbr = 0.0;
    if (duration > 0.0) {
        if (!json_num_field(f, "tbr", &tbr) || tbr <= 0.0) {
            json_num_field(f, "abr", &tbr);
        }
        if (tbr > 0.0) {
            return (uint64_t)((tbr * 1000.0 / 8.0) * duration);
        }
    }
    return 0;
}

static bool codec_is_none(const AntJsonVal *f, const char *key) {
    const char *s = ant_json_get_str(f, key, NULL);
    return s && _stricmp(s, "none") == 0;
}

static uint32_t format_short_edge(const AntJsonVal *f, bool *out_vertical) {
    uint64_t w = 0, h = 0;
    ant_json_get_u64(f, "width", &w);
    ant_json_get_u64(f, "height", &h);
    if (w > 0 && h > 0) {
        if (out_vertical && h > w) *out_vertical = true;
        return (uint32_t)(w < h ? w : h);
    }
    return (uint32_t)h;
}

typedef struct {
    uint32_t short_edge;
    double   best_tbr;
    uint64_t est_bytes;
    bool     is_vertical;
} QualityBucket;

static int cmp_bucket_desc(const void *a, const void *b) {
    const QualityBucket *ba = (const QualityBucket *)a;
    const QualityBucket *bb = (const QualityBucket *)b;
    if (ba->short_edge != bb->short_edge) {
        return (bb->short_edge > ba->short_edge) ? 1 : -1;
    }
    return 0;
}

void ant_media_extract_qualities_from_json(const AntJsonVal *root, AntMediaProbeResult *out) {
    if (!root || !out) return;

    double dur = 0.0;
    json_num_field(root, "duration", &dur);
    out->duration_secs = dur;

    if (!ant_json_get_wstr(root, "title", out->title, 256) || !out->title[0]) {
        ant_json_get_wstr(root, "fulltitle", out->title, 256);
    }
    wchar_t vid_id[64] = {0};
    ant_json_get_wstr(root, "id", vid_id, 64);
    if (!out->title[0] && vid_id[0]) {
        ant_wstrcpy(out->title, 256, vid_id);
    }
    if (!out->site_name[0]) {
        if (!ant_json_get_wstr(root, "extractor_key", out->site_name, 64)) {
            ant_json_get_wstr(root, "extractor", out->site_name, 64);
        }
    }

    const char *live_st = ant_json_get_str(root, "live_status", NULL);
    if (live_st && strcmp(live_st, "is_live") == 0) {
        out->is_live = true;
    } else {
        bool il = false;
        if (ant_json_get_bool(root, "is_live", &il) && il) out->is_live = true;
    }

    uint64_t rw = 0, rh = 0;
    ant_json_get_u64(root, "width", &rw);
    ant_json_get_u64(root, "height", &rh);
    if (rw > 0 && rh > rw) out->is_vertical = true;

    const AntJsonVal *formats = ant_json_obj_get(root, "formats");
    uint64_t best_audio_bytes = 0;
    double best_audio_br = -1.0;
    bool has_audio = false;

    QualityBucket buckets[ANT_PROBE_MAX_QUALITIES];
    int bucket_count = 0;

    if (formats && formats->type == ANT_JSON_ARRAY) {
        /* Pass 1: find best audio-only track for DASH video+audio size estimation */
        for (size_t i = 0; i < formats->count; i++) {
            const AntJsonVal *f = formats->items[i];
            if (!f || f->type != ANT_JSON_OBJECT) continue;
            if (codec_is_none(f, "vcodec") && !codec_is_none(f, "acodec")) {
                has_audio = true;
                double br = 0.0;
                if (!json_num_field(f, "abr", &br) || br <= 0.0) {
                    json_num_field(f, "tbr", &br);
                }
                uint64_t sz = format_size_bytes(f, dur);
                if (br > best_audio_br || (best_audio_bytes == 0 && sz > 0)) {
                    best_audio_br = br;
                    if (sz > 0) best_audio_bytes = sz;
                }
            }
        }
        out->audio_est_bytes = best_audio_bytes;

        /* Pass 2: group video formats by short-edge height */
        for (size_t i = 0; i < formats->count; i++) {
            const AntJsonVal *f = formats->items[i];
            if (!f || f->type != ANT_JSON_OBJECT) continue;
            if (codec_is_none(f, "vcodec")) continue;

            bool vert = out->is_vertical;
            uint32_t se = format_short_edge(f, &vert);
            if (se < 144) continue;
            if (vert) out->is_vertical = true;

            double tbr = 0.0;
            json_num_field(f, "tbr", &tbr);
            uint64_t sz = out->is_live ? 0 : format_size_bytes(f, dur);
            if (!out->is_live && sz > 0 && codec_is_none(f, "acodec")) {
                sz += best_audio_bytes;
            }

            int idx = -1;
            for (int b = 0; b < bucket_count; b++) {
                if (buckets[b].short_edge == se) { idx = b; break; }
            }
            if (idx >= 0) {
                if (tbr > buckets[idx].best_tbr || (buckets[idx].est_bytes == 0 && sz > 0)) {
                    buckets[idx].best_tbr = tbr;
                    if (sz > 0) buckets[idx].est_bytes = sz;
                }
            } else if (bucket_count < ANT_PROBE_MAX_QUALITIES - 1) {
                buckets[bucket_count].short_edge = se;
                buckets[bucket_count].best_tbr = tbr;
                buckets[bucket_count].est_bytes = sz;
                buckets[bucket_count].is_vertical = vert;
                bucket_count++;
            }
        }
    }

    if (bucket_count > 1) {
        qsort(buckets, (size_t)bucket_count, sizeof(QualityBucket), cmp_bucket_desc);
    }

    out->quality_count = 0;
    const wchar_t *side_key = out->is_vertical ? L"width" : L"height";
    for (int i = 0; i < bucket_count && out->quality_count < ANT_PROBE_MAX_QUALITIES - 1; i++) {
        AntProbeQuality *q = &out->qualities[out->quality_count++];
        memset(q, 0, sizeof(*q));
        q->short_edge = buckets[i].short_edge;
        q->est_bytes = buckets[i].est_bytes;
        swprintf(q->label, 64, L"%up", q->short_edge);
        swprintf(q->format_selector, 128, L"bv*[%ls<=%u]+ba/b[%ls<=%u]/bv*+ba/b",
                 side_key, q->short_edge, side_key, q->short_edge);
    }

    if (out->quality_count == 0 && (!has_audio || out->is_live)) {
        AntProbeQuality *q = &out->qualities[out->quality_count++];
        memset(q, 0, sizeof(*q));
        uint32_t se = format_short_edge(root, NULL);
        q->short_edge = se;
        q->est_bytes = out->is_live ? 0 : format_size_bytes(root, dur);
        if (se > 0) swprintf(q->label, 64, L"%up", se);
        else ant_wstrcpy(q->label, 64, L"Best");
        ant_wstrcpy(q->format_selector, 128, L"bv*+ba/b");
    }

    if (!out->is_live && (has_audio || best_audio_bytes > 0) && out->quality_count < ANT_PROBE_MAX_QUALITIES) {
        AntProbeQuality *aq = &out->qualities[out->quality_count++];
        memset(aq, 0, sizeof(*aq));
        aq->audio_only = true;
        aq->est_bytes = best_audio_bytes;
        ant_wstrcpy(aq->label, 64, (ant_i18n_get_lang() == ANT_LANG_EN_US) ? L"Audio only" : L"仅音频");
        ant_wstrcpy(aq->format_selector, 128, L"ba/b");
    }

    /* Clean suggested filename from title */
    const wchar_t *def_ext = L"mp4";
    if (out->quality_count > 0 && out->qualities[0].audio_only) {
        def_ext = L"m4a";
        const char *jext = ant_json_get_str(root, "ext", NULL);
        if (jext) {
            if (_stricmp(jext, "mp3") == 0) def_ext = L"mp3";
            else if (_stricmp(jext, "opus") == 0) def_ext = L"opus";
            else if (_stricmp(jext, "ogg") == 0) def_ext = L"ogg";
            else if (_stricmp(jext, "flac") == 0) def_ext = L"flac";
            else if (_stricmp(jext, "wav") == 0) def_ext = L"wav";
        }
    }
    ant_media_build_suggested_filename(out->title, vid_id, def_ext, out->suggested_filename, MAX_PATH);
}

bool ant_media_extract_entries_from_json(const AntJsonVal *root, const wchar_t *base_url,
                                         AntMediaProbeResult *out) {
    if (!root || !out) return false;
    const char *typ = ant_json_get_str(root, "_type", NULL);
    const AntJsonVal *entries = ant_json_obj_get(root, "entries");
    if (!entries || entries->type != ANT_JSON_ARRAY || entries->count == 0) return false;
    if (!typ || (strcmp(typ, "playlist") != 0 && strcmp(typ, "multi_video") != 0)) {
        return false;
    }

    /* Single-entry playlist is treated as a single video if entry has full formats */
    if (entries->count == 1) {
        const AntJsonVal *first = entries->items[0];
        if (first && ant_json_obj_get(first, "formats")) {
            ant_media_extract_qualities_from_json(first, out);
            out->kind = ANT_PROBE_VIDEO;
            return false;
        }
    }

    if (!ant_json_get_wstr(root, "title", out->title, 256) || !out->title[0]) {
        ant_json_get_wstr(root, "fulltitle", out->title, 256);
    }
    wchar_t vid_id[64] = {0};
    ant_json_get_wstr(root, "id", vid_id, 64);
    if (!out->title[0] && vid_id[0]) {
        ant_wstrcpy(out->title, 256, vid_id);
    }
    if (!out->site_name[0]) {
        ant_json_get_wstr(root, "extractor_key", out->site_name, 64);
    }

    size_t n = entries->count;
    if (n > ANT_PROBE_MAX_ENTRIES) n = ANT_PROBE_MAX_ENTRIES;
    out->entries = (AntProbeEntry *)calloc(n, sizeof(AntProbeEntry));
    if (!out->entries) return false;

    int count = 0;
    for (size_t i = 0; i < n; i++) {
        const AntJsonVal *e = entries->items[i];
        if (!e || e->type != ANT_JSON_OBJECT) continue;
        AntProbeEntry *dst = &out->entries[count];
        dst->index = (uint32_t)(i + 1);
        if (!ant_json_get_wstr(e, "title", dst->title, 256) || !dst->title[0]) {
            swprintf(dst->title, 256, L"Item #%u", dst->index);
        }
        json_num_field(e, "duration", &dst->duration_secs);
        if (!ant_json_get_wstr(e, "webpage_url", dst->url, ANT_MAX_URL) || !dst->url[0]) {
            if (!ant_json_get_wstr(e, "url", dst->url, ANT_MAX_URL) || !dst->url[0]) {
                if (base_url) ant_wstrcpy(dst->url, ANT_MAX_URL, base_url);
            }
        }
        /* Resolve relative YouTube video IDs from --flat-playlist */
        if (dst->url[0] && !ant_is_http_url(dst->url) && base_url && wcsstr(base_url, L"youtube.com")) {
            wchar_t vid[64];
            ant_wstrcpy(vid, 64, dst->url);
            swprintf(dst->url, ANT_MAX_URL, L"https://www.youtube.com/watch?v=%ls", vid);
        }
        count++;
    }
    out->entry_count = count;
    out->kind = ANT_PROBE_PLAYLIST;
    return count > 0;
}

static uint32_t query_bilibili_pagelist_count(const wchar_t *bvid, volatile LONG *cancel_flag) {
    if (!bvid || !bvid[0]) return 0;
    wchar_t api[256];
    swprintf(api, 256, L"https://api.bilibili.com/x/player/pagelist?bvid=%ls", bvid);
    uint8_t *buf = NULL;
    size_t len = 0;
    if (!ant_http_fetch_buffer(api, false, 0, 0, cancel_flag, &buf, &len, NULL, NULL, 0, NULL, 0)) {
        return 0;
    }
    uint32_t count = 0;
    AntJsonVal *root = ant_json_parse((const char *)buf, len, NULL, 0);
    free(buf);
    if (root) {
        int64_t code = -1;
        const AntJsonVal *data = ant_json_obj_get(root, "data");
        if (ant_json_get_i64(root, "code", &code) && code == 0 &&
            data && data->type == ANT_JSON_ARRAY) {
            count = (uint32_t)data->count;
        }
        ant_json_free(root);
    }
    return count;
}

static void save_probe_json_cache(const wchar_t *url, const char *json_buf, size_t json_len,
                                  wchar_t *out_path, size_t out_cap) {
    if (!url || !json_buf || json_len == 0 || !out_path) return;
    out_path[0] = L'\0';
    wchar_t base[MAX_PATH], cache_dir[MAX_PATH];
    ant_storage_get_app_data_dir(base, MAX_PATH);
    swprintf(cache_dir, MAX_PATH, L"%ls\\cache", base);
    ant_storage_ensure_dir(cache_dir);

    char u8[ANT_MAX_URL];
    ant_wide_to_utf8(url, u8, sizeof(u8));
    uint32_t h = ant_crc32(u8, strlen(u8));
    swprintf(out_path, out_cap, L"%ls\\probe_%08X.json", cache_dir, h);

    HANDLE hf = CreateFileW(out_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        out_path[0] = L'\0';
        return;
    }
    size_t off = 0;
    while (off < json_len) {
        DWORD chunk = (json_len - off > 1048576U) ? 1048576U : (DWORD)(json_len - off);
        DWORD wr = 0;
        if (!WriteFile(hf, json_buf + off, chunk, &wr, NULL) || wr != chunk) break;
        off += wr;
    }
    CloseHandle(hf);
}

static bool probe_hls_impl(const wchar_t *url, volatile LONG *cancel_flag, AntMediaProbeResult *out) {
    AntHlsProbeInfo hi;
    wchar_t err[256] = {0};
    if (!ant_hls_probe_url(url, cancel_flag, &hi, err, 256)) {
        out->ok = false;
        out->err_code = (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0)
            ? ANT_MERR_CANCELLED : ANT_MERR_NETWORK;
        ant_wstrcpy(out->err_msg, 256, err[0] ? err : L"Failed to probe M3U8 playlist");
        return false;
    }
    if (hi.has_drm) {
        out->ok = false;
        out->err_code = ANT_MERR_DRM;
        ant_wstrcpy(out->err_msg, 256,
            (ant_i18n_get_lang() == ANT_LANG_EN_US)
                ? L"This HLS stream is DRM-protected and cannot be downloaded"
                : L"该 M3U8 流受版权保护 (DRM)，无法下载");
        return false;
    }

    out->ok = true;
    out->kind = ANT_PROBE_HLS;
    out->protocol = ANT_PROTO_HLS;
    out->is_live = hi.is_live;
    out->duration_secs = hi.duration_secs;
    ant_wstrcpy(out->site_name, 64, L"HLS");

    wchar_t base[MAX_PATH];
    ant_extract_filename_from_url(url, base, MAX_PATH);
    wchar_t *dot = wcsrchr(base, L'.');
    if (dot && (_wcsicmp(dot, L".m3u8") == 0 || _wcsicmp(dot, L".m3u") == 0)) *dot = L'\0';
    if (!base[0]) ant_wstrcpy(base, MAX_PATH, L"stream");
    ant_wstrcpy(out->title, 256, base);
    ant_media_build_suggested_filename(base, L"stream", L"mp4", out->suggested_filename, MAX_PATH);

    if (hi.is_master && hi.master.variant_count > 0) {
        for (int i = 0; i < hi.master.variant_count && out->quality_count < ANT_PROBE_MAX_QUALITIES; i++) {
            const AntHlsVariant *v = &hi.master.variants[i];
            AntProbeQuality *q = &out->qualities[out->quality_count++];
            memset(q, 0, sizeof(*q));
            ant_utf8_to_wide(v->label, q->label, 64);
            q->short_edge = v->short_edge;
            q->est_bytes = hi.is_live ? 0 : v->est_bytes;
            ant_utf8_to_wide(v->uri, q->hls_uri, ANT_MAX_URL);
            if (v->has_separate_audio) {
                ant_utf8_to_wide(v->audio_uri, q->hls_audio_uri, ANT_MAX_URL);
            }
        }
    } else {
        AntProbeQuality *q = &out->qualities[out->quality_count++];
        memset(q, 0, sizeof(*q));
        ant_wstrcpy(q->label, 64, hi.is_live ? L"Live" : L"Default");
        ant_wstrcpy(q->hls_uri, ANT_MAX_URL, url);
    }

    if (!hi.is_live && hi.duration_secs > 0.0) {
        out->audio_est_bytes = (uint64_t)(hi.duration_secs * 128000.0 / 8.0);
    }
    return true;
}

static bool probe_ytdlp_impl(const wchar_t *url, const AntMediaDetectInfo *di,
                             bool expand_playlist, volatile LONG *cancel_flag,
                             AntMediaProbeResult *out) {
    wchar_t ytdlp[MAX_PATH] = {0};
    if (!ant_sidecar_find_tool(ANT_TOOL_YTDLP, ytdlp, MAX_PATH, NULL)) {
        out->ok = false;
        out->err_code = ANT_MERR_NEED_TOOL;
        ant_wstrcpy(out->err_msg, 256,
            (ant_i18n_get_lang() == ANT_LANG_EN_US)
                ? L"yt-dlp.exe not found. Open Settings -> Media Tools to download it with one click."
                : L"未检测到 yt-dlp.exe，请到「偏好设置 → 媒体工具」一键下载安装。");
        return false;
    }

    AntSidecarConfig cfg;
    ant_sidecar_get_config(&cfg);
    wchar_t deno[MAX_PATH] = {0};
    bool has_deno = ant_sidecar_find_tool(ANT_TOOL_DENO, deno, MAX_PATH, NULL);

    wchar_t cmd[ANT_MAX_URL + MAX_PATH * 3 + 512];
    size_t pos = 0;
    pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                            L"\"%ls\" -J --encoding utf-8 --no-warnings --no-color", ytdlp);

    bool want_list = expand_playlist || (di && di->is_bilibili_multi_p);
    if (!want_list) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos, L" --no-playlist");
    }
    pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                            L" --flat-playlist --playlist-end %d", ANT_PROBE_MAX_ENTRIES);

    if (has_deno) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --no-js-runtimes --js-runtimes \"deno:%ls\"", deno);
    }
    if (cfg.proxy_mode == ANT_PROXY_MANUAL && cfg.proxy_url[0]) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --proxy \"%ls\"", cfg.proxy_url);
    } else if (cfg.proxy_mode == ANT_PROXY_DIRECT) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos, L" --proxy \"\"");
    }
    if (cfg.cookie_mode == ANT_COOKIE_FILE && cfg.cookie_file[0]) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --cookies \"%ls\"", cfg.cookie_file);
    } else if (cfg.cookie_mode == ANT_COOKIE_FIREFOX) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --cookies-from-browser firefox");
    } else if (cfg.cookie_mode == ANT_COOKIE_EDGE) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --cookies-from-browser edge");
    } else if (cfg.cookie_mode == ANT_COOKIE_CHROME) {
        pos += (size_t)swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos,
                                L" --cookies-from-browser chrome");
    }

    swprintf(cmd + pos, (sizeof(cmd) / sizeof(cmd[0])) - pos, L" \"%ls\"", url);

    char *stdout_buf = NULL, *stderr_buf = NULL;
    size_t stdout_len = 0, stderr_len = 0;
    DWORD exit_code = 1;
    bool ran = ant_sidecar_run_capture(cmd, NULL, 90000, cancel_flag,
                                       &stdout_buf, &stdout_len,
                                       &stderr_buf, &stderr_len, &exit_code);
    if (!ran) {
        free(stdout_buf);
        free(stderr_buf);
        out->ok = false;
        out->err_code = (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0)
            ? ANT_MERR_CANCELLED : ANT_MERR_NETWORK;
        ant_wstrcpy(out->err_msg, 256,
            out->err_code == ANT_MERR_CANCELLED ? L"Probe cancelled" : L"Probe timed out");
        return false;
    }

    if (exit_code != 0 || !stdout_buf || stdout_len == 0) {
        ant_media_classify_error(stderr_buf, &out->err_code, out->err_msg, 256);
        free(stdout_buf);
        free(stderr_buf);
        out->ok = false;
        return false;
    }

    AntJsonVal *root = ant_json_parse(stdout_buf, stdout_len, NULL, 0);
    free(stderr_buf);
    if (!root) {
        free(stdout_buf);
        out->ok = false;
        out->err_code = ANT_MERR_UNKNOWN;
        ant_wstrcpy(out->err_msg, 256, L"Failed to parse yt-dlp JSON output");
        return false;
    }

    out->protocol = ANT_PROTO_YTDLP;
    if (ant_media_extract_entries_from_json(root, url, out)) {
        out->ok = true;
    } else {
        if (out->kind != ANT_PROBE_VIDEO || out->quality_count == 0) {
            out->kind = ANT_PROBE_VIDEO;
            ant_media_extract_qualities_from_json(root, out);
        }
        if (!out->is_live) {
            save_probe_json_cache(url, stdout_buf, stdout_len, out->info_json_path, MAX_PATH);
        }
        out->ok = true;
    }

    ant_json_free(root);
    free(stdout_buf);

    /* Populate associated playlist / Bilibili multi-P info */
    if (di && di->has_playlist_ref && out->kind == ANT_PROBE_VIDEO) {
        out->has_playlist_ref = true;
        ant_wstrcpy(out->playlist_url, ANT_MAX_URL, di->playlist_url);
        out->part_index = di->bilibili_part_index;
        if (di->is_bilibili && di->bilibili_bvid[0]) {
            uint32_t total_p = query_bilibili_pagelist_count(di->bilibili_bvid, cancel_flag);
            if (total_p <= 1) {
                out->has_playlist_ref = false;
            } else {
                out->part_total = total_p;
            }
        }
    }

    return out->ok;
}

bool ant_media_probe(const wchar_t *url, bool expand_playlist, volatile LONG *cancel_flag,
                     AntMediaProbeResult *out) {
    if (!url || !out) return false;
    memset(out, 0, sizeof(*out));

    AntMediaDetectInfo di;
    if (!ant_media_detect(url, &di)) {
        out->ok = false;
        out->err_code = ANT_MERR_NO_MEDIA;
        ant_wstrcpy(out->err_msg, 256, L"Unsupported URL");
        return false;
    }
    ant_wstrcpy(out->canonical_url, ANT_MAX_URL, di.canonical_url);
    ant_wstrcpy(out->site_name, 64, di.site_name);

    if (di.kind == ANT_MEDIA_HLS) {
        return probe_hls_impl(di.canonical_url, cancel_flag, out);
    }

    if (di.kind == ANT_MEDIA_SITE || expand_playlist) {
        return probe_ytdlp_impl(di.canonical_url, &di, expand_playlist, cancel_flag, out);
    }

    /* Direct link: HEAD check to catch disguised HTML or M3U8 or audio radio stream */
    AntProbeResult hr;
    wchar_t ct[128] = {0};
    if (ant_http_head_url(di.canonical_url, cancel_flag, &hr, ct, 128)) {
        char ct_u8[128];
        ant_wide_to_utf8(ct, ct_u8, sizeof(ct_u8));
        if (ci_has(ct_u8, "mpegurl")) {
            return probe_hls_impl(hr.final_url[0] ? hr.final_url : di.canonical_url, cancel_flag, out);
        }
        if (ci_has(ct_u8, "text/html")) {
            return probe_ytdlp_impl(hr.final_url[0] ? hr.final_url : di.canonical_url, &di, false, cancel_flag, out);
        }
        out->ok = true;
        out->kind = ANT_PROBE_DIRECT;
        out->protocol = ANT_PROTO_HTTP;
        out->direct_size = hr.has_content_length ? hr.content_length : 0;
        if (ci_has(ct_u8, "audio/") && !hr.has_content_length) {
            out->is_live = true;
        }
        if (hr.suggested_filename[0]) {
            ant_wstrcpy(out->suggested_filename, MAX_PATH, hr.suggested_filename);
        } else {
            ant_extract_filename_from_url(hr.final_url[0] ? hr.final_url : di.canonical_url,
                                          out->suggested_filename, MAX_PATH);
        }
        ant_wstrcpy(out->title, 256, out->suggested_filename);
        return true;
    }

    /* Fallback to direct HTTP task */
    out->ok = true;
    out->kind = ANT_PROBE_DIRECT;
    out->protocol = ANT_PROTO_HTTP;
    ant_extract_filename_from_url(di.canonical_url, out->suggested_filename, MAX_PATH);
    ant_wstrcpy(out->title, 256, out->suggested_filename);
    return true;
}
