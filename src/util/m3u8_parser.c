#include "util/m3u8_parser.h"
#include <bcrypt.h>
#include <ctype.h>

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool ci_contains(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

static const char *trim_leading(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return s;
}

/* Extract KEY=VALUE or KEY="VALUE" from an HLS attribute list */
static bool hls_find_attr(const char *attr_str, const char *key, char *out, size_t cap) {
    if (!attr_str || !key || !out || cap == 0) return false;
    out[0] = '\0';
    size_t klen = strlen(key);
    const char *p = attr_str;

    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        const char *kstart = p;
        while (*p && *p != '=' && *p != ',') p++;
        if (*p != '=') {
            if (*p == ',') p++;
            continue;
        }
        size_t cur_klen = (size_t)(p - kstart);
        while (cur_klen > 0 && (kstart[cur_klen - 1] == ' ' || kstart[cur_klen - 1] == '\t')) cur_klen--;
        p++; /* skip '=' */

        const char *vstart = p;
        const char *vend = p;
        if (*p == '"') {
            p++;
            vstart = p;
            while (*p && *p != '"') p++;
            vend = p;
            if (*p == '"') p++;
        } else {
            vstart = p;
            while (*p && *p != ',' && *p != '\r' && *p != '\n') p++;
            vend = p;
        }

        if (cur_klen == klen && _strnicmp(kstart, key, klen) == 0) {
            size_t vlen = (size_t)(vend - vstart);
            if (vlen >= cap) vlen = cap - 1;
            memcpy(out, vstart, vlen);
            out[vlen] = '\0';
            return true;
        }
    }
    return false;
}

void ant_hls_resolve_url(const char *base_url, const char *rel, char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!rel || !rel[0]) return;

    if (_strnicmp(rel, "http://", 7) == 0 || _strnicmp(rel, "https://", 8) == 0 ||
        _strnicmp(rel, "data:", 5) == 0 || _strnicmp(rel, "skd://", 6) == 0) {
        ant_strcpy(out, cap, rel);
        return;
    }
    if (!base_url || !base_url[0]) {
        ant_strcpy(out, cap, rel);
        return;
    }

    const char *scheme_end = strstr(base_url, "://");
    if (!scheme_end) {
        ant_strcpy(out, cap, rel);
        return;
    }
    size_t scheme_len = (size_t)(scheme_end - base_url);

    if (rel[0] == '/' && rel[1] == '/') {
        snprintf(out, cap, "%.*s:%s", (int)scheme_len, base_url, rel);
        return;
    }

    const char *host_start = scheme_end + 3;
    const char *path_start = strchr(host_start, '/');
    const char *q_start = strchr(host_start, '?');
    if (q_start && (!path_start || q_start < path_start)) path_start = q_start;

    size_t origin_len = path_start ? (size_t)(path_start - base_url) : strlen(base_url);
    if (rel[0] == '/') {
        snprintf(out, cap, "%.*s%s", (int)origin_len, base_url, rel);
        return;
    }

    /* Strip query/fragment from base path and keep up to last '/' */
    char base_dir[ANT_MAX_URL];
    ant_strcpy(base_dir, sizeof(base_dir), base_url);
    char *bq = strchr(base_dir, '?');
    if (bq) *bq = '\0';
    char *bh = strchr(base_dir, '#');
    if (bh) *bh = '\0';

    char *last_slash = strrchr(base_dir + origin_len, '/');
    if (last_slash) {
        last_slash[1] = '\0';
    } else {
        size_t bl = strlen(base_dir);
        if (bl + 2 < sizeof(base_dir)) {
            base_dir[bl] = '/';
            base_dir[bl + 1] = '\0';
        }
    }

    /* Handle leading ../ segments cleanly */
    const char *r = rel;
    while (strncmp(r, "./", 2) == 0) r += 2;
    while (strncmp(r, "../", 3) == 0) {
        r += 3;
        size_t bl = strlen(base_dir);
        if (bl > origin_len + 1) {
            base_dir[bl - 1] = '\0'; /* drop trailing slash */
            char *prev = strrchr(base_dir + origin_len, '/');
            if (prev) prev[1] = '\0';
        }
    }

    snprintf(out, cap, "%s%s", base_dir, r);
}

bool ant_hls_is_master(const char *text) {
    if (!text) return false;
    return strstr(text, "#EXT-X-STREAM-INF") != NULL;
}

bool ant_hls_is_drm_key(const char *method, const char *keyformat) {
    if (method && method[0]) {
        if (_stricmp(method, "SAMPLE-AES") == 0 ||
            _stricmp(method, "SAMPLE-AES-CTR") == 0 ||
            _stricmp(method, "SAMPLE-AES-CENC") == 0 ||
            _stricmp(method, "ISO-23001-7") == 0) {
            return true;
        }
    }
    if (keyformat && keyformat[0]) {
        if (ci_contains(keyformat, "edef8ba9-79d6-4ace-a3c8-27dcd51d21ed") ||
            ci_contains(keyformat, "9a04f079-9840-4286-ab92-e65be0885f95") ||
            ci_contains(keyformat, "com.microsoft.playready") ||
            ci_contains(keyformat, "com.apple.streamingkeydelivery") ||
            ci_contains(keyformat, "com.widevine")) {
            return true;
        }
    }
    return false;
}

typedef struct {
    char group_id[64];
    char uri[ANT_MAX_URL];
    bool is_default;
} AudioGroup;

static int cmp_variant_desc(const void *a, const void *b) {
    const AntHlsVariant *va = (const AntHlsVariant *)a;
    const AntHlsVariant *vb = (const AntHlsVariant *)b;
    if (va->short_edge != vb->short_edge) {
        return (vb->short_edge > va->short_edge) ? 1 : -1;
    }
    if (va->bandwidth != vb->bandwidth) {
        return (vb->bandwidth > va->bandwidth) ? 1 : -1;
    }
    return 0;
}

bool ant_hls_parse_master(const char *text, const char *base_url, AntHlsMaster *out) {
    if (!text || !out) return false;
    memset(out, 0, sizeof(*out));
    if (strncmp(trim_leading(text), "#EXTM3U", 7) != 0) return false;

    AudioGroup groups[16];
    int group_count = 0;

    /* Pass 1: collect #EXT-X-MEDIA TYPE=AUDIO and check #EXT-X-SESSION-KEY */
    const char *p = text;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        size_t llen = (size_t)(eol - p);
        char line[ANT_MAX_URL + 256];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        const char *t = trim_leading(line);

        if (strncmp(t, "#EXT-X-SESSION-KEY:", 19) == 0) {
            char method[32] = {0}, kf[128] = {0};
            hls_find_attr(t + 19, "METHOD", method, sizeof(method));
            hls_find_attr(t + 19, "KEYFORMAT", kf, sizeof(kf));
            if (ant_hls_is_drm_key(method, kf)) {
                out->has_drm = true;
                snprintf(out->drm_info, sizeof(out->drm_info), "EXT-X-SESSION-KEY:%s", method);
            }
        } else if (strncmp(t, "#EXT-X-MEDIA:", 13) == 0) {
            char type[32] = {0}, gid[64] = {0}, uri[ANT_MAX_URL] = {0}, def[16] = {0};
            hls_find_attr(t + 13, "TYPE", type, sizeof(type));
            if (_stricmp(type, "AUDIO") == 0 &&
                hls_find_attr(t + 13, "GROUP-ID", gid, sizeof(gid)) &&
                hls_find_attr(t + 13, "URI", uri, sizeof(uri)) && uri[0]) {
                hls_find_attr(t + 13, "DEFAULT", def, sizeof(def));
                bool is_def = (_stricmp(def, "YES") == 0);
                int idx = -1;
                for (int i = 0; i < group_count; i++) {
                    if (strcmp(groups[i].group_id, gid) == 0) { idx = i; break; }
                }
                if (idx >= 0) {
                    if (is_def && !groups[idx].is_default) {
                        ant_hls_resolve_url(base_url, uri, groups[idx].uri, sizeof(groups[idx].uri));
                        groups[idx].is_default = true;
                    }
                } else if (group_count < 16) {
                    ant_strcpy(groups[group_count].group_id, sizeof(groups[group_count].group_id), gid);
                    ant_hls_resolve_url(base_url, uri, groups[group_count].uri, sizeof(groups[group_count].uri));
                    groups[group_count].is_default = is_def;
                    group_count++;
                }
            }
        }

        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }

    /* Pass 2: parse #EXT-X-STREAM-INF + URI pairs */
    bool has_pending = false;
    AntHlsVariant pending;
    memset(&pending, 0, sizeof(pending));

    p = text;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        size_t llen = (size_t)(eol - p);
        char line[ANT_MAX_URL + 256];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        const char *t = trim_leading(line);

        if (strncmp(t, "#EXT-X-STREAM-INF:", 18) == 0) {
            memset(&pending, 0, sizeof(pending));
            char bw[32] = {0}, res[64] = {0}, audio_g[64] = {0};
            if (hls_find_attr(t + 18, "AVERAGE-BANDWIDTH", bw, sizeof(bw)) && bw[0]) {
                pending.bandwidth = strtoull(bw, NULL, 10);
            }
            if (pending.bandwidth == 0 && hls_find_attr(t + 18, "BANDWIDTH", bw, sizeof(bw))) {
                pending.bandwidth = strtoull(bw, NULL, 10);
            }
            if (hls_find_attr(t + 18, "RESOLUTION", res, sizeof(res))) {
                unsigned int w = 0, h = 0;
                if (sscanf(res, "%u%*c%u", &w, &h) == 2 && w > 0 && h > 0) {
                    pending.width = w;
                    pending.height = h;
                    pending.short_edge = (w < h) ? w : h;
                }
            }
            if (pending.short_edge > 0) {
                snprintf(pending.label, sizeof(pending.label), "%up", pending.short_edge);
            } else if (pending.bandwidth > 0) {
                snprintf(pending.label, sizeof(pending.label), "%lluk",
                         (unsigned long long)(pending.bandwidth / 1000ULL));
            } else {
                ant_strcpy(pending.label, sizeof(pending.label), "Default");
            }
            if (hls_find_attr(t + 18, "AUDIO", audio_g, sizeof(audio_g))) {
                for (int i = 0; i < group_count; i++) {
                    if (strcmp(groups[i].group_id, audio_g) == 0) {
                        ant_strcpy(pending.audio_uri, sizeof(pending.audio_uri), groups[i].uri);
                        pending.has_separate_audio = true;
                        break;
                    }
                }
            }
            has_pending = true;
        } else if (t[0] != '\0' && t[0] != '#' && has_pending) {
            ant_hls_resolve_url(base_url, t, pending.uri, sizeof(pending.uri));
            if (out->variant_count < ANT_HLS_MAX_VARIANTS) {
                out->variants[out->variant_count++] = pending;
            }
            has_pending = false;
        }

        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }

    if (out->variant_count > 1) {
        qsort(out->variants, (size_t)out->variant_count, sizeof(AntHlsVariant), cmp_variant_desc);
        /* Deduplicate identical labels (keep highest bandwidth) */
        int w = 0;
        for (int i = 0; i < out->variant_count; i++) {
            bool dup = false;
            for (int j = 0; j < w; j++) {
                if (strcmp(out->variants[j].label, out->variants[i].label) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                if (w != i) out->variants[w] = out->variants[i];
                w++;
            }
        }
        out->variant_count = w;
    }

    return out->variant_count > 0;
}

static bool parse_hex_iv(const char *s, uint8_t out_iv[16]) {
    if (!s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    size_t len = strlen(s);
    if (len == 0 || len > 32) return false;
    char padded[33];
    size_t pad = 32 - len;
    memset(padded, '0', pad);
    memcpy(padded + pad, s, len);
    padded[32] = '\0';
    for (int i = 0; i < 16; i++) {
        int h1 = hex_nibble(padded[i * 2]);
        int h2 = hex_nibble(padded[i * 2 + 1]);
        if (h1 < 0 || h2 < 0) return false;
        out_iv[i] = (uint8_t)((h1 << 4) | h2);
    }
    return true;
}

static bool parse_byterange(const char *s, uint64_t *out_len, bool *has_off, uint64_t *out_off) {
    if (!s || !out_len || !has_off || !out_off) return false;
    *out_len = 0;
    *has_off = false;
    *out_off = 0;
    const char *at = strchr(s, '@');
    *out_len = strtoull(s, NULL, 10);
    if (*out_len == 0) return false;
    if (at && at[1]) {
        *out_off = strtoull(at + 1, NULL, 10);
        *has_off = true;
    }
    return true;
}

bool ant_hls_parse_media(const char *text, const char *base_url, AntHlsMedia *out) {
    if (!text || !out) return false;
    memset(out, 0, sizeof(*out));
    if (strncmp(trim_leading(text), "#EXTM3U", 7) != 0) return false;

    uint64_t seq = 0;
    AntHlsKey cur_key;
    memset(&cur_key, 0, sizeof(cur_key));

    double pending_dur = 0.0;
    bool has_pending_br = false;
    uint64_t pending_br_len = 0;
    bool pending_br_has_off = false;
    uint64_t pending_br_off = 0;

    char last_br_uri[ANT_MAX_URL] = {0};
    uint64_t last_br_next_off = 0;

    const char *p = text;
    while (*p) {
        const char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        size_t llen = (size_t)(eol - p);
        char line[ANT_MAX_URL + 256];
        if (llen >= sizeof(line)) llen = sizeof(line) - 1;
        memcpy(line, p, llen);
        line[llen] = '\0';
        const char *t = trim_leading(line);

        if (strncmp(t, "#EXT-X-MEDIA-SEQUENCE:", 22) == 0) {
            seq = strtoull(t + 22, NULL, 10);
            out->media_sequence = seq;
        } else if (strncmp(t, "#EXT-X-TARGETDURATION:", 22) == 0) {
            out->target_duration = strtod(t + 22, NULL);
        } else if (strncmp(t, "#EXT-X-KEY:", 11) == 0) {
            memset(&cur_key, 0, sizeof(cur_key));
            hls_find_attr(t + 11, "METHOD", cur_key.method, sizeof(cur_key.method));
            hls_find_attr(t + 11, "KEYFORMAT", cur_key.keyformat, sizeof(cur_key.keyformat));
            if (_stricmp(cur_key.method, "NONE") != 0 && cur_key.method[0] != '\0') {
                cur_key.active = true;
                cur_key.is_aes128 = (_stricmp(cur_key.method, "AES-128") == 0);
                cur_key.is_drm = ant_hls_is_drm_key(cur_key.method, cur_key.keyformat);
                if (cur_key.is_drm && !out->has_drm) {
                    out->has_drm = true;
                    snprintf(out->drm_info, sizeof(out->drm_info), "EXT-X-KEY:%s", cur_key.method);
                }
                char kuri[ANT_MAX_URL] = {0};
                if (hls_find_attr(t + 11, "URI", kuri, sizeof(kuri)) && kuri[0]) {
                    ant_hls_resolve_url(base_url, kuri, cur_key.uri, sizeof(cur_key.uri));
                }
                char iv_str[80] = {0};
                if (hls_find_attr(t + 11, "IV", iv_str, sizeof(iv_str)) && iv_str[0]) {
                    cur_key.has_iv = parse_hex_iv(iv_str, cur_key.iv);
                }
            }
        } else if (strncmp(t, "#EXT-X-MAP:", 11) == 0) {
            char muri[ANT_MAX_URL] = {0};
            if (hls_find_attr(t + 11, "URI", muri, sizeof(muri)) && muri[0]) {
                out->init_map.present = true;
                ant_hls_resolve_url(base_url, muri, out->init_map.uri, sizeof(out->init_map.uri));
                char br[64] = {0};
                if (hls_find_attr(t + 11, "BYTERANGE", br, sizeof(br)) && br[0]) {
                    bool has_o = false;
                    uint64_t rlen = 0, roff = 0;
                    if (parse_byterange(br, &rlen, &has_o, &roff)) {
                        out->init_map.has_byterange = true;
                        out->init_map.range_len = rlen;
                        out->init_map.range_offset = has_o ? roff : 0;
                    }
                }
            }
        } else if (strncmp(t, "#EXTINF:", 8) == 0) {
            pending_dur = strtod(t + 8, NULL);
            if (pending_dur < 0.0) pending_dur = 0.0;
        } else if (strncmp(t, "#EXT-X-BYTERANGE:", 17) == 0) {
            has_pending_br = parse_byterange(t + 17, &pending_br_len, &pending_br_has_off, &pending_br_off);
        } else if (strncmp(t, "#EXT-X-ENDLIST", 14) == 0) {
            out->endlist = true;
        } else if (t[0] != '\0' && t[0] != '#') {
            if (out->segment_count >= out->segment_cap) {
                int nc = (out->segment_cap == 0) ? 64 : (out->segment_cap * 2);
                AntHlsSegment *ns = (AntHlsSegment *)realloc(out->segments, (size_t)nc * sizeof(AntHlsSegment));
                if (!ns) {
                    ant_hls_media_free(out);
                    return false;
                }
                out->segments = ns;
                out->segment_cap = nc;
            }
            AntHlsSegment *seg = &out->segments[out->segment_count++];
            memset(seg, 0, sizeof(*seg));
            ant_hls_resolve_url(base_url, t, seg->uri, sizeof(seg->uri));
            seg->duration = pending_dur;
            seg->seq = seq++;
            seg->key = cur_key;
            if (has_pending_br) {
                seg->has_byterange = true;
                seg->range_len = pending_br_len;
                if (pending_br_has_off) {
                    seg->range_offset = pending_br_off;
                } else if (strcmp(last_br_uri, seg->uri) == 0) {
                    seg->range_offset = last_br_next_off;
                } else {
                    seg->range_offset = 0;
                }
                ant_strcpy(last_br_uri, sizeof(last_br_uri), seg->uri);
                last_br_next_off = seg->range_offset + seg->range_len;
            }
            out->total_duration += pending_dur;
            pending_dur = 0.0;
            has_pending_br = false;
        }

        p = eol;
        while (*p == '\r' || *p == '\n') p++;
    }

    return true;
}

void ant_hls_media_free(AntHlsMedia *media) {
    if (!media) return;
    free(media->segments);
    memset(media, 0, sizeof(*media));
}

void ant_hls_estimate_variant_sizes(AntHlsMaster *master, double duration_secs) {
    if (!master || duration_secs <= 0.0) return;
    for (int i = 0; i < master->variant_count; i++) {
        if (master->variants[i].bandwidth > 0) {
            double bytes = ((double)master->variants[i].bandwidth * duration_secs) / 8.0;
            master->variants[i].est_bytes = (uint64_t)(bytes + 0.5);
        }
    }
}

void ant_hls_seq_to_iv(uint64_t seq, uint8_t out_iv[16]) {
    memset(out_iv, 0, 16);
    for (int i = 0; i < 8; i++) {
        out_iv[15 - i] = (uint8_t)((seq >> (i * 8)) & 0xFFU);
    }
}

bool ant_hls_aes128_cbc_decrypt(const uint8_t key[16], const uint8_t iv[16],
                                const uint8_t *in_data, size_t in_len,
                                uint8_t *out_data, size_t *out_len) {
    if (!key || !iv || !in_data || !out_data || !out_len || in_len == 0 || (in_len % 16) != 0) {
        return false;
    }

    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    bool ok = false;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) {
        return false;
    }
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                          (PUCHAR)BCRYPT_CHAIN_MODE_CBC,
                          sizeof(BCRYPT_CHAIN_MODE_CBC), 0) == 0) {
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, NULL, 0, (PUCHAR)key, 16, 0) == 0) {
            uint8_t iv_copy[16];
            memcpy(iv_copy, iv, 16);
            ULONG cbResult = 0;
            NTSTATUS st = BCryptDecrypt(hKey, (PUCHAR)in_data, (ULONG)in_len, NULL,
                                        iv_copy, 16, out_data, (ULONG)in_len,
                                        &cbResult, BCRYPT_BLOCK_PADDING);
            if (st == 0) {
                *out_len = (size_t)cbResult;
                ok = true;
            }
            BCryptDestroyKey(hKey);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

bool ant_hls_aes128_cbc_encrypt(const uint8_t key[16], const uint8_t iv[16],
                                const uint8_t *in_data, size_t in_len,
                                uint8_t *out_data, size_t out_cap, size_t *out_len) {
    if (!key || !iv || !in_data || !out_data || !out_len) return false;
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_KEY_HANDLE hKey = NULL;
    bool ok = false;

    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, NULL, 0) != 0) {
        return false;
    }
    if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                          (PUCHAR)BCRYPT_CHAIN_MODE_CBC,
                          sizeof(BCRYPT_CHAIN_MODE_CBC), 0) == 0) {
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, NULL, 0, (PUCHAR)key, 16, 0) == 0) {
            uint8_t iv_copy[16];
            memcpy(iv_copy, iv, 16);
            ULONG cbResult = 0;
            NTSTATUS st = BCryptEncrypt(hKey, (PUCHAR)in_data, (ULONG)in_len, NULL,
                                        iv_copy, 16, out_data, (ULONG)out_cap,
                                        &cbResult, BCRYPT_BLOCK_PADDING);
            if (st == 0) {
                *out_len = (size_t)cbResult;
                ok = true;
            }
            BCryptDestroyKey(hKey);
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}
