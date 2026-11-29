#include "core/updater.h"
#include "core/http_client.h"
#include "core/storage.h"
#include "util/sha256.h"
#include "util/url_parser.h"
#include "util/i18n.h"

#define ANT_UPD_MAX_JSON_BYTES (512U * 1024U)
#define ANT_UPD_MAX_SUMS_BYTES (64U * 1024U)
#define ANT_UPD_MAX_ASSETS     32

/* ============================================================================
 * 1. SemVer Parsing & Comparison
 * ============================================================================ */

bool ant_version_parse(const wchar_t *str, AntSemVer *out) {
    if (!str || !out) return false;
    memset(out, 0, sizeof(*out));

    const wchar_t *p = str;
    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;
    if (*p == L'v' || *p == L'V') p++;
    if (*p < L'0' || *p > L'9') return false;

    int parts[4] = {0, 0, 0, 0};
    int count = 0;
    while (count < 4) {
        if (*p < L'0' || *p > L'9') return false;
        long val = 0;
        while (*p >= L'0' && *p <= L'9') {
            val = val * 10 + (*p - L'0');
            if (val > 999999) val = 999999;
            p++;
        }
        parts[count++] = (int)val;
        if (*p == L'.') {
            p++;
            if (count >= 4) return false;
        } else {
            break;
        }
    }

    out->major = parts[0];
    out->minor = parts[1];
    out->patch = parts[2];
    out->build = parts[3];

    if (*p == L'-') {
        p++;
        out->is_prerelease = true;
        size_t idx = 0;
        while (*p && *p != L'+' && *p != L' ' && *p != L'\t' && *p != L'\r' && *p != L'\n') {
            if (idx + 1 < 32) {
                out->prerelease[idx++] = *p;
            }
            p++;
        }
        out->prerelease[idx] = L'\0';
        if (idx == 0) return false;
    }

    if (*p == L'+') {
        /* Ignore build metadata per SemVer 2.0 */
        while (*p && *p != L' ' && *p != L'\t' && *p != L'\r' && *p != L'\n') p++;
    }

    while (*p == L' ' || *p == L'\t' || *p == L'\r' || *p == L'\n') p++;
    return *p == L'\0';
}

static bool is_all_digits_w(const wchar_t *s, size_t len) {
    if (len == 0) return false;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < L'0' || s[i] > L'9') return false;
    }
    return true;
}

static int compare_prerelease(const wchar_t *a, const wchar_t *b) {
    const wchar_t *pa = a;
    const wchar_t *pb = b;
    while (*pa || *pb) {
        if (!*pa) return -1;
        if (!*pb) return 1;

        const wchar_t *ea = wcschr(pa, L'.');
        const wchar_t *eb = wcschr(pb, L'.');
        size_t la = ea ? (size_t)(ea - pa) : wcslen(pa);
        size_t lb = eb ? (size_t)(eb - pb) : wcslen(pb);

        bool na = is_all_digits_w(pa, la);
        bool nb = is_all_digits_w(pb, lb);

        if (na && nb) {
            long va = 0, vb = 0;
            for (size_t i = 0; i < la; i++) va = va * 10 + (pa[i] - L'0');
            for (size_t i = 0; i < lb; i++) vb = vb * 10 + (pb[i] - L'0');
            if (va != vb) return (va < vb) ? -1 : 1;
        } else if (na != nb) {
            /* Numeric identifiers have lower precedence than non-numeric per SemVer 2.0 */
            return na ? -1 : 1;
        } else {
            size_t min_l = (la < lb) ? la : lb;
            int cmp = _wcsnicmp(pa, pb, min_l);
            if (cmp != 0) return (cmp < 0) ? -1 : 1;
            if (la != lb) return (la < lb) ? -1 : 1;
        }

        pa = ea ? (ea + 1) : (pa + la);
        pb = eb ? (eb + 1) : (pb + lb);
    }
    return 0;
}

int ant_version_compare(const AntSemVer *a, const AntSemVer *b) {
    if (!a || !b) return 0;
    if (a->major != b->major) return (a->major < b->major) ? -1 : 1;
    if (a->minor != b->minor) return (a->minor < b->minor) ? -1 : 1;
    if (a->patch != b->patch) return (a->patch < b->patch) ? -1 : 1;
    if (a->build != b->build) return (a->build < b->build) ? -1 : 1;

    if (!a->is_prerelease && b->is_prerelease) return 1;
    if (a->is_prerelease && !b->is_prerelease) return -1;
    if (a->is_prerelease && b->is_prerelease) {
        return compare_prerelease(a->prerelease, b->prerelease);
    }
    return 0;
}

bool ant_version_is_newer(const wchar_t *current_ver, const wchar_t *remote_tag) {
    AntSemVer cur, rem;
    if (!ant_version_parse(current_ver, &cur)) return false;
    if (!ant_version_parse(remote_tag, &rem)) return false;
    return ant_version_compare(&rem, &cur) > 0;
}

/* ============================================================================
 * 2. Minimal Pure-C11 JSON Scanner for GitHub Releases API
 * ============================================================================ */

static const char *json_skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool parse_u4(const char *p, uint32_t *out) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(p[i]);
        if (h < 0) return false;
        v = (v << 4) | (uint32_t)h;
    }
    *out = v;
    return true;
}

static void append_utf8_codepoint(char *dst, size_t cap, size_t *pos, uint32_t cp) {
    if (!dst || !pos || cap == 0) return;
    if (cp < 0x80U) {
        if (*pos + 1 < cap) dst[(*pos)++] = (char)cp;
    } else if (cp < 0x800U) {
        if (*pos + 2 < cap) {
            dst[(*pos)++] = (char)(0xC0U | (cp >> 6));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp < 0x10000U) {
        if (*pos + 3 < cap) {
            dst[(*pos)++] = (char)(0xE0U | (cp >> 12));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    } else if (cp <= 0x10FFFFU) {
        if (*pos + 4 < cap) {
            dst[(*pos)++] = (char)(0xF0U | (cp >> 18));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 12) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | ((cp >> 6) & 0x3FU));
            dst[(*pos)++] = (char)(0x80U | (cp & 0x3FU));
        }
    }
}

/* Parses a JSON string starting at '"' and writes unescaped UTF-8 to out (if non-NULL).
 * Returns pointer just past closing '"', or NULL on malformed input. */
static const char *json_parse_string(const char *p, char *out, size_t out_cap) {
    p = json_skip_ws(p);
    if (*p != '"') return NULL;
    p++;
    size_t pos = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            p++;
            if (!*p) return NULL;
            switch (*p) {
                case '"':  append_utf8_codepoint(out, out_cap, &pos, '"');  p++; break;
                case '\\': append_utf8_codepoint(out, out_cap, &pos, '\\'); p++; break;
                case '/':  append_utf8_codepoint(out, out_cap, &pos, '/');  p++; break;
                case 'b':  append_utf8_codepoint(out, out_cap, &pos, '\b'); p++; break;
                case 'f':  append_utf8_codepoint(out, out_cap, &pos, '\f'); p++; break;
                case 'n':  append_utf8_codepoint(out, out_cap, &pos, '\n'); p++; break;
                case 'r':  append_utf8_codepoint(out, out_cap, &pos, '\r'); p++; break;
                case 't':  append_utf8_codepoint(out, out_cap, &pos, '\t'); p++; break;
                case 'u': {
                    p++;
                    uint32_t u1 = 0;
                    if (!parse_u4(p, &u1)) return NULL;
                    p += 4;
                    if (u1 >= 0xD800U && u1 <= 0xDBFFU && p[0] == '\\' && p[1] == 'u') {
                        uint32_t u2 = 0;
                        if (parse_u4(p + 2, &u2) && u2 >= 0xDC00U && u2 <= 0xDFFFU) {
                            p += 6;
                            uint32_t cp = 0x10000U + (((u1 - 0xD800U) << 10) | (u2 - 0xDC00U));
                            append_utf8_codepoint(out, out_cap, &pos, cp);
                            break;
                        }
                    }
                    append_utf8_codepoint(out, out_cap, &pos, u1);
                    break;
                }
                default:
                    append_utf8_codepoint(out, out_cap, &pos, (unsigned char)*p);
                    p++;
                    break;
            }
        } else {
            if (out && out_cap > 0 && pos + 1 < out_cap) {
                out[pos++] = *p;
            }
            p++;
        }
    }
    if (*p != '"') return NULL;
    if (out && out_cap > 0) out[pos] = '\0';
    return p + 1;
}

static const char *json_skip_value(const char *p, int depth);

static const char *json_skip_value(const char *p, int depth) {
    if (depth > 32) return NULL;
    p = json_skip_ws(p);
    if (!*p) return NULL;

    if (*p == '"') {
        return json_parse_string(p, NULL, 0);
    }
    if (*p == '{') {
        p = json_skip_ws(p + 1);
        if (*p == '}') return p + 1;
        while (*p) {
            p = json_parse_string(p, NULL, 0);
            if (!p) return NULL;
            p = json_skip_ws(p);
            if (*p != ':') return NULL;
            p = json_skip_value(p + 1, depth + 1);
            if (!p) return NULL;
            p = json_skip_ws(p);
            if (*p == ',') {
                p = json_skip_ws(p + 1);
                continue;
            }
            if (*p == '}') return p + 1;
            return NULL;
        }
        return NULL;
    }
    if (*p == '[') {
        p = json_skip_ws(p + 1);
        if (*p == ']') return p + 1;
        while (*p) {
            p = json_skip_value(p, depth + 1);
            if (!p) return NULL;
            p = json_skip_ws(p);
            if (*p == ',') {
                p = json_skip_ws(p + 1);
                continue;
            }
            if (*p == ']') return p + 1;
            return NULL;
        }
        return NULL;
    }
    if (strncmp(p, "true", 4) == 0)  return p + 4;
    if (strncmp(p, "false", 5) == 0) return p + 5;
    if (strncmp(p, "null", 4) == 0)  return p + 4;

    /* Number */
    if (*p == '-') p++;
    if (*p < '0' || *p > '9') return NULL;
    while ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-') {
        p++;
    }
    return p;
}

static const char *json_parse_bool(const char *p, bool *out) {
    p = json_skip_ws(p);
    if (strncmp(p, "true", 4) == 0) {
        if (out) *out = true;
        return p + 4;
    }
    if (strncmp(p, "false", 5) == 0) {
        if (out) *out = false;
        return p + 5;
    }
    return NULL;
}

static const char *json_parse_u64(const char *p, uint64_t *out) {
    p = json_skip_ws(p);
    if (*p < '0' || *p > '9') return NULL;
    uint64_t val = 0;
    while (*p >= '0' && *p <= '9') {
        val = val * 10ULL + (uint64_t)(*p - '0');
        p++;
    }
    if (out) *out = val;
    return p;
}

static void normalize_notes_crlf(const wchar_t *src, wchar_t *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = L'\0';
        return;
    }
    size_t j = 0;
    for (size_t i = 0; src[i] != L'\0' && j + 1 < dst_cap; i++) {
        if (src[i] == L'\r') {
            if (src[i + 1] == L'\n') i++;
            if (j + 2 < dst_cap) {
                dst[j++] = L'\r';
                dst[j++] = L'\n';
            }
        } else if (src[i] == L'\n') {
            if (j + 2 < dst_cap) {
                dst[j++] = L'\r';
                dst[j++] = L'\n';
            }
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = L'\0';
}

typedef struct {
    wchar_t name[MAX_PATH];
    wchar_t download_url[ANT_MAX_URL];
    uint64_t size;
    char digest_sha256[65];
} ParsedAsset;

static bool ends_with_ci_w(const wchar_t *str, const wchar_t *suffix) {
    size_t sl = wcslen(str);
    size_t fl = wcslen(suffix);
    if (sl < fl) return false;
    return _wcsicmp(str + sl - fl, suffix) == 0;
}

static bool contains_ci_w(const wchar_t *haystack, const wchar_t *needle) {
    size_t nl = wcslen(needle);
    if (nl == 0) return true;
    for (const wchar_t *p = haystack; *p; p++) {
        if (_wcsnicmp(p, needle, nl) == 0) return true;
    }
    return false;
}

static const char *parse_asset_object(const char *p, ParsedAsset *asset) {
    memset(asset, 0, sizeof(*asset));
    p = json_skip_ws(p);
    if (*p != '{') return NULL;
    p = json_skip_ws(p + 1);
    if (*p == '}') return p + 1;

    while (*p) {
        char key[64];
        p = json_parse_string(p, key, sizeof(key));
        if (!p) return NULL;
        p = json_skip_ws(p);
        if (*p != ':') return NULL;
        p = json_skip_ws(p + 1);

        if (strcmp(key, "name") == 0 && *p == '"') {
            char buf[MAX_PATH * 3];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) return NULL;
            ant_utf8_to_wide(buf, asset->name, MAX_PATH);
        } else if (strcmp(key, "browser_download_url") == 0 && *p == '"') {
            char buf[ANT_MAX_URL * 2];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) return NULL;
            ant_utf8_to_wide(buf, asset->download_url, ANT_MAX_URL);
        } else if (strcmp(key, "size") == 0 && *p >= '0' && *p <= '9') {
            p = json_parse_u64(p, &asset->size);
            if (!p) return NULL;
        } else if (strcmp(key, "digest") == 0 && *p == '"') {
            char buf[128];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) return NULL;
            if (_strnicmp(buf, "sha256:", 7) == 0 && ant_sha256_is_valid_hex(buf + 7)) {
                for (int i = 0; i < 64; i++) {
                    char c = buf[7 + i];
                    asset->digest_sha256[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
                }
                asset->digest_sha256[64] = '\0';
            }
        } else {
            p = json_skip_value(p, 1);
            if (!p) return NULL;
        }

        p = json_skip_ws(p);
        if (*p == ',') {
            p = json_skip_ws(p + 1);
            continue;
        }
        if (*p == '}') return p + 1;
        return NULL;
    }
    return NULL;
}

bool ant_updater_parse_release_json(const char *json_utf8, AntReleaseInfo *out) {
    if (!json_utf8 || !out) return false;
    memset(out, 0, sizeof(*out));

    const char *p = json_skip_ws(json_utf8);
    if (*p != '{') return false;
    p = json_skip_ws(p + 1);
    if (*p == '}') return false;

    ParsedAsset *assets = (ParsedAsset *)calloc(ANT_UPD_MAX_ASSETS, sizeof(ParsedAsset));
    if (!assets) return false;
    int asset_count = 0;

    char *body_u8 = (char *)malloc(16384);
    wchar_t *body_w = (wchar_t *)malloc(8192 * sizeof(wchar_t));
    if (!body_u8 || !body_w) {
        free(assets);
        free(body_u8);
        free(body_w);
        return false;
    }
    body_u8[0] = '\0';

    bool ok = false;
    while (*p) {
        char key[64];
        p = json_parse_string(p, key, sizeof(key));
        if (!p) goto done;
        p = json_skip_ws(p);
        if (*p != ':') goto done;
        p = json_skip_ws(p + 1);

        if (strcmp(key, "tag_name") == 0 && *p == '"') {
            char buf[128];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) goto done;
            ant_utf8_to_wide(buf, out->tag_name, 64);
        } else if (strcmp(key, "name") == 0 && *p == '"') {
            char buf[256];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) goto done;
            ant_utf8_to_wide(buf, out->release_name, 128);
        } else if (strcmp(key, "published_at") == 0 && *p == '"') {
            char buf[64];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) goto done;
            /* Keep YYYY-MM-DD prefix if ISO-8601 */
            if (strlen(buf) >= 10 && buf[4] == '-' && buf[7] == '-') {
                buf[10] = '\0';
            }
            ant_utf8_to_wide(buf, out->published_at, 32);
        } else if (strcmp(key, "html_url") == 0 && *p == '"') {
            char buf[ANT_MAX_URL * 2];
            p = json_parse_string(p, buf, sizeof(buf));
            if (!p) goto done;
            ant_utf8_to_wide(buf, out->html_url, ANT_MAX_URL);
        } else if (strcmp(key, "body") == 0 && *p == '"') {
            p = json_parse_string(p, body_u8, 16384);
            if (!p) goto done;
            ant_utf8_to_wide(body_u8, body_w, 8192);
            normalize_notes_crlf(body_w, out->release_notes, 8192);
        } else if (strcmp(key, "draft") == 0) {
            p = json_parse_bool(p, &out->is_draft);
            if (!p) goto done;
        } else if (strcmp(key, "prerelease") == 0) {
            p = json_parse_bool(p, &out->is_prerelease);
            if (!p) goto done;
        } else if (strcmp(key, "assets") == 0 && *p == '[') {
            p = json_skip_ws(p + 1);
            if (*p != ']') {
                while (*p) {
                    if (*p == '{' && asset_count < ANT_UPD_MAX_ASSETS) {
                        p = parse_asset_object(p, &assets[asset_count]);
                        if (!p) goto done;
                        if (assets[asset_count].name[0] && assets[asset_count].download_url[0]) {
                            asset_count++;
                        }
                    } else {
                        p = json_skip_value(p, 1);
                        if (!p) goto done;
                    }
                    p = json_skip_ws(p);
                    if (*p == ',') {
                        p = json_skip_ws(p + 1);
                        continue;
                    }
                    if (*p == ']') break;
                    goto done;
                }
            }
            if (*p != ']') goto done;
            p++;
        } else {
            p = json_skip_value(p, 1);
            if (!p) goto done;
        }

        p = json_skip_ws(p);
        if (*p == ',') {
            p = json_skip_ws(p + 1);
            continue;
        }
        if (*p == '}') {
            ok = (out->tag_name[0] != L'\0');
            break;
        }
        goto done;
    }

    if (ok && asset_count > 0) {
        /* Choose best primary GUI .exe asset (exclude installer and CLI binary) */
        int best_idx = -1;
        int best_score = 0;
        size_t brand_len = wcslen(ANT_BRAND_EN);
        for (int i = 0; i < asset_count; i++) {
            if (!ends_with_ci_w(assets[i].name, L".exe")) continue;
            if (contains_ci_w(assets[i].name, L"setup") ||
                contains_ci_w(assets[i].name, L"install") ||
                _wcsicmp(assets[i].name, ANT_BRAND_CLI_EXE_W) == 0 ||
                contains_ci_w(assets[i].name, L"-cli") ||
                contains_ci_w(assets[i].name, L"_cli")) {
                continue;
            }
            int score = 1;
            if (_wcsicmp(assets[i].name, ANT_BRAND_EXE_W) == 0) {
                score = 3;
            } else if (_wcsnicmp(assets[i].name, ANT_BRAND_EN, brand_len) == 0) {
                score = 2;
            }
            if (score > best_score) {
                best_score = score;
                best_idx = i;
            }
        }

        if (best_idx >= 0) {
            ant_wstrcpy(out->asset_name, MAX_PATH, assets[best_idx].name);
            ant_wstrcpy(out->asset_url, ANT_MAX_URL, assets[best_idx].download_url);
            out->asset_size = assets[best_idx].size;
            ant_strcpy(out->asset_sha256, sizeof(out->asset_sha256), assets[best_idx].digest_sha256);
        }

        /* Choose companion CLI .exe asset (antget-cli.exe) */
        int best_cli = -1;
        int best_cli_score = 0;
        for (int i = 0; i < asset_count; i++) {
            if (!ends_with_ci_w(assets[i].name, L".exe")) continue;
            if (contains_ci_w(assets[i].name, L"setup") ||
                contains_ci_w(assets[i].name, L"install")) {
                continue;
            }
            int score = 0;
            if (_wcsicmp(assets[i].name, ANT_BRAND_CLI_EXE_W) == 0) {
                score = 2;
            } else if (contains_ci_w(assets[i].name, L"cli") &&
                       _wcsnicmp(assets[i].name, ANT_BRAND_EN, brand_len) == 0) {
                score = 1;
            }
            if (score > best_cli_score) {
                best_cli_score = score;
                best_cli = i;
            }
        }

        if (best_cli >= 0) {
            ant_wstrcpy(out->cli_asset_name, MAX_PATH, assets[best_cli].name);
            ant_wstrcpy(out->cli_asset_url, ANT_MAX_URL, assets[best_cli].download_url);
            out->cli_asset_size = assets[best_cli].size;
            ant_strcpy(out->cli_asset_sha256, sizeof(out->cli_asset_sha256), assets[best_cli].digest_sha256);
        }

        if (best_idx >= 0 || best_cli >= 0) {
            /* Look for matching checksum asset: <asset>.sha256 > SHA256SUMS.txt > SHA256SUMS */
            wchar_t exact_gui_sha[MAX_PATH + 16] = {0};
            wchar_t exact_cli_sha[MAX_PATH + 16] = {0};
            if (out->asset_name[0]) swprintf(exact_gui_sha, MAX_PATH + 16, L"%ls.sha256", out->asset_name);
            if (out->cli_asset_name[0]) swprintf(exact_cli_sha, MAX_PATH + 16, L"%ls.sha256", out->cli_asset_name);

            int best_ck = -1;
            int best_ck_score = 0;
            for (int i = 0; i < asset_count; i++) {
                int sc = 0;
                if ((exact_gui_sha[0] && _wcsicmp(assets[i].name, exact_gui_sha) == 0) ||
                    (exact_cli_sha[0] && _wcsicmp(assets[i].name, exact_cli_sha) == 0)) {
                    sc = 3;
                } else if (_wcsicmp(assets[i].name, L"SHA256SUMS.txt") == 0 ||
                           _wcsicmp(assets[i].name, L"SHA256SUMS") == 0) {
                    sc = 2;
                } else if (contains_ci_w(assets[i].name, L"sha256") &&
                           (ends_with_ci_w(assets[i].name, L".txt") || ends_with_ci_w(assets[i].name, L".sha256"))) {
                    sc = 1;
                }
                if (sc > best_ck_score) {
                    best_ck_score = sc;
                    best_ck = i;
                }
            }
            if (best_ck >= 0) {
                ant_wstrcpy(out->checksum_asset_name, MAX_PATH, assets[best_ck].name);
                ant_wstrcpy(out->checksum_url, ANT_MAX_URL, assets[best_ck].download_url);
            }
        }
    }

done:
    free(assets);
    free(body_u8);
    free(body_w);
    return ok;
}

/* ============================================================================
 * 3. PE Binary Header Sanity Validator
 * ============================================================================ */

bool ant_updater_validate_pe_file(const wchar_t *file_path) {
    if (!file_path || !file_path[0]) return false;
    HANDLE h = CreateFileW(file_path, GENERIC_READ, FILE_SHARE_READ,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsize;
    if (!GetFileSizeEx(h, &fsize) || fsize.QuadPart < (LONGLONG)(sizeof(IMAGE_DOS_HEADER) + 24)) {
        CloseHandle(h);
        return false;
    }

    IMAGE_DOS_HEADER dos;
    DWORD rd = 0;
    if (!ReadFile(h, &dos, sizeof(dos), &rd, NULL) || rd != sizeof(dos)) {
        CloseHandle(h);
        return false;
    }
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) {
        CloseHandle(h);
        return false;
    }
    if (dos.e_lfanew < (LONG)sizeof(IMAGE_DOS_HEADER) ||
        (LONGLONG)dos.e_lfanew > fsize.QuadPart - (LONGLONG)(sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER))) {
        CloseHandle(h);
        return false;
    }

    LARGE_INTEGER off;
    off.QuadPart = dos.e_lfanew;
    if (!SetFilePointerEx(h, off, NULL, FILE_BEGIN)) {
        CloseHandle(h);
        return false;
    }

    DWORD nt_sig = 0;
    IMAGE_FILE_HEADER fh;
    if (!ReadFile(h, &nt_sig, sizeof(nt_sig), &rd, NULL) || rd != sizeof(nt_sig) ||
        !ReadFile(h, &fh, sizeof(fh), &rd, NULL) || rd != sizeof(fh)) {
        CloseHandle(h);
        return false;
    }
    CloseHandle(h);

    if (nt_sig != IMAGE_NT_SIGNATURE) return false;
    if (fh.Machine != IMAGE_FILE_MACHINE_I386 &&
        fh.Machine != IMAGE_FILE_MACHINE_AMD64 &&
        fh.Machine != 0xAA64 /* ARM64 */) {
        return false;
    }
    return true;
}

/* ============================================================================
 * 4. Download Cancellation Control
 * ============================================================================ */

void ant_updater_ctrl_init(AntUpdateDownloadCtrl *ctrl) {
    if (!ctrl) return;
    memset(ctrl, 0, sizeof(*ctrl));
    InitializeCriticalSection(&ctrl->lock);
}

void ant_updater_ctrl_destroy(AntUpdateDownloadCtrl *ctrl) {
    if (!ctrl) return;
    EnterCriticalSection(&ctrl->lock);
    HINTERNET h = ctrl->active_req;
    ctrl->active_req = NULL;
    LeaveCriticalSection(&ctrl->lock);
    if (h) WinHttpCloseHandle(h);
    DeleteCriticalSection(&ctrl->lock);
}

void ant_updater_ctrl_cancel(AntUpdateDownloadCtrl *ctrl) {
    if (!ctrl) return;
    InterlockedExchange(&ctrl->cancel_flag, 1);
    EnterCriticalSection(&ctrl->lock);
    HINTERNET h = ctrl->active_req;
    ctrl->active_req = NULL;
    LeaveCriticalSection(&ctrl->lock);
    /* Always close WinHTTP handle outside critical section */
    if (h) WinHttpCloseHandle(h);
}

bool ant_updater_ctrl_is_cancelled(AntUpdateDownloadCtrl *ctrl) {
    if (!ctrl) return false;
    return InterlockedCompareExchange(&ctrl->cancel_flag, 0, 0) != 0;
}

/* ============================================================================
 * 5. WinHTTP Check & Download
 * ============================================================================ */

static bool http_get_buffer(const wchar_t *url, bool is_github_api, size_t max_bytes,
                            AntUpdateDownloadCtrl *ctrl,
                            DWORD *out_status, DWORD *out_winerr,
                            char **out_data, size_t *out_len) {
    if (out_status) *out_status = 0;
    if (out_winerr) *out_winerr = 0;
    if (out_data) *out_data = NULL;
    if (out_len) *out_len = 0;

    AntParsedUrl parsed;
    if (!ant_parse_url(url, &parsed)) return false;

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) return false;

    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        if (out_winerr) *out_winerr = GetLastError();
        return false;
    }

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", parsed.path,
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        if (out_winerr) *out_winerr = GetLastError();
        WinHttpCloseHandle(hConnect);
        return false;
    }

    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        if (ant_updater_ctrl_is_cancelled(ctrl)) {
            LeaveCriticalSection(&ctrl->lock);
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            return false;
        }
        ctrl->active_req = hRequest;
        LeaveCriticalSection(&ctrl->lock);
    }

    if (is_github_api) {
        WinHttpAddRequestHeaders(hRequest,
                                 L"Accept: application/vnd.github+json\r\n"
                                 L"X-GitHub-Api-Version: 2022-11-28\r\n",
                                 (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) ok = WinHttpReceiveResponse(hRequest, NULL);

    char *buf = NULL;
    size_t cap = 0, used = 0;
    bool result = false;

    if (!ok) {
        if (out_winerr) *out_winerr = GetLastError();
        goto cleanup;
    }

    DWORD status = 0, st_len = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
    if (out_status) *out_status = status;
    if (status < 200 || status >= 300) {
        goto cleanup;
    }

    cap = 16384;
    buf = (char *)malloc(cap);
    if (!buf) goto cleanup;

    while (true) {
        if (ctrl && ant_updater_ctrl_is_cancelled(ctrl)) goto cleanup;
        DWORD rd = 0;
        uint8_t chunk[8192];
        if (!WinHttpReadData(hRequest, chunk, sizeof(chunk), &rd)) {
            if (out_winerr) *out_winerr = GetLastError();
            goto cleanup;
        }
        if (rd == 0) break;
        if (used + rd + 1 > max_bytes) {
            goto cleanup;
        }
        if (used + rd + 1 > cap) {
            size_t new_cap = cap * 2;
            while (new_cap < used + rd + 1) new_cap *= 2;
            if (new_cap > max_bytes) new_cap = max_bytes;
            char *nb = (char *)realloc(buf, new_cap);
            if (!nb) goto cleanup;
            buf = nb;
            cap = new_cap;
        }
        memcpy(buf + used, chunk, rd);
        used += rd;
    }

    buf[used] = '\0';
    if (out_data) {
        *out_data = buf;
        buf = NULL;
    }
    if (out_len) *out_len = used;
    result = true;

cleanup:
    free(buf);
    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        HINTERNET to_close = ctrl->active_req;
        ctrl->active_req = NULL;
        LeaveCriticalSection(&ctrl->lock);
        if (to_close) WinHttpCloseHandle(to_close);
    } else {
        WinHttpCloseHandle(hRequest);
    }
    WinHttpCloseHandle(hConnect);
    return result;
}

bool ant_updater_check_sync(const wchar_t *api_url_opt, const wchar_t *current_ver,
                            AntUpdateCheckResult *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    const wchar_t *api_url = (api_url_opt && api_url_opt[0]) ? api_url_opt : ANT_BRAND_RELEASES_API;
    const wchar_t *cur_ver = (current_ver && current_ver[0]) ? current_ver : ANT_BRAND_VERSION;

    char *json = NULL;
    size_t json_len = 0;
    DWORD status = 0, winerr = 0;
    bool ok = http_get_buffer(api_url, true, ANT_UPD_MAX_JSON_BYTES, NULL,
                              &status, &winerr, &json, &json_len);
    out->http_status = status;
    out->win_error = winerr;

    if (!ok) {
        if (status == 404) {
            /* Repo has no published releases yet -> treat as up-to-date */
            out->error = ANT_UPD_OK;
            out->has_update = false;
            return true;
        }
        if (status == 403 || status == 429) {
            out->error = ANT_UPD_ERR_RATE_LIMIT;
        } else if (status > 0) {
            out->error = ANT_UPD_ERR_HTTP_STATUS;
        } else {
            out->error = ANT_UPD_ERR_NETWORK;
        }
        return false;
    }

    bool parsed = ant_updater_parse_release_json(json, &out->info);
    free(json);
    if (!parsed) {
        out->error = ANT_UPD_ERR_PARSE;
        return false;
    }

    if (out->info.html_url[0] == L'\0') {
        ant_wstrcpy(out->info.html_url, ANT_MAX_URL, ANT_BRAND_RELEASES_PAGE);
    }

    out->error = ANT_UPD_OK;
    if (!out->info.is_draft && ant_version_is_newer(cur_ver, out->info.tag_name)) {
        out->has_update = true;
    } else {
        out->has_update = false;
    }
    return true;
}

typedef struct {
    HWND notify_hwnd;
    wchar_t api_url[ANT_MAX_URL];
    bool silent;
} CheckAsyncArgs;

static unsigned __stdcall check_async_thread(void *param) {
    CheckAsyncArgs *args = (CheckAsyncArgs *)param;
    AntUpdateCheckResult *res = (AntUpdateCheckResult *)calloc(1, sizeof(AntUpdateCheckResult));
    if (res) {
        ant_updater_check_sync(args->api_url[0] ? args->api_url : NULL, ANT_BRAND_VERSION, res);
        if (!IsWindow(args->notify_hwnd) ||
            !PostMessageW(args->notify_hwnd, WM_APP_UPDATE_CHECK_DONE, (WPARAM)(args->silent ? 1 : 0), (LPARAM)res)) {
            free(res);
        }
    }
    free(args);
    return 0;
}

bool ant_updater_check_async(HWND notify_hwnd, const wchar_t *api_url_opt, bool silent) {
    if (!notify_hwnd || !IsWindow(notify_hwnd)) return false;
    CheckAsyncArgs *args = (CheckAsyncArgs *)calloc(1, sizeof(CheckAsyncArgs));
    if (!args) return false;
    args->notify_hwnd = notify_hwnd;
    args->silent = silent;
    if (api_url_opt && api_url_opt[0]) {
        ant_wstrcpy(args->api_url, ANT_MAX_URL, api_url_opt);
    }
    uintptr_t th = _beginthreadex(NULL, 0, check_async_thread, args, 0, NULL);
    if (!th) {
        free(args);
        return false;
    }
    CloseHandle((HANDLE)th);
    return true;
}

static bool download_single_asset_verified(
    const wchar_t *asset_url,
    const wchar_t *asset_name,
    uint64_t expected_size,
    const char *api_sha256,
    const char *sums_txt_opt,
    const wchar_t *dest_path,
    AntUpdateDownloadCtrl *ctrl,
    AntUpdateProgressFn cb,
    void *user,
    uint64_t progress_base,
    uint64_t progress_total,
    AntUpdateError *out_err,
    DWORD *out_http,
    DWORD *out_winerr,
    bool *out_verified) {

    if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
    if (out_http) *out_http = 0;
    if (out_winerr) *out_winerr = 0;
    if (out_verified) *out_verified = false;

    if (!asset_url || !asset_url[0] || !dest_path || !dest_path[0]) {
        if (out_err) *out_err = ANT_UPD_ERR_NO_ASSET;
        return false;
    }

    AntParsedUrl parsed;
    if (!ant_parse_url(asset_url, &parsed)) {
        if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
        return false;
    }

    /* Ensure parent directory exists */
    wchar_t dir[MAX_PATH];
    ant_wstrcpy(dir, MAX_PATH, dest_path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) {
        *slash = L'\0';
        ant_storage_ensure_dir(dir);
    }

    wchar_t tmp_path[MAX_PATH + 16];
    swprintf(tmp_path, MAX_PATH + 16, L"%ls.tmp", dest_path);
    DeleteFileW(tmp_path);

    HINTERNET hSession = ant_http_get_session();
    if (!hSession) {
        if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
        return false;
    }

    HINTERNET hConnect = WinHttpConnect(hSession, parsed.host, parsed.port, 0);
    if (!hConnect) {
        if (out_winerr) *out_winerr = GetLastError();
        if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
        return false;
    }

    DWORD flags = parsed.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", parsed.path,
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        if (out_winerr) *out_winerr = GetLastError();
        WinHttpCloseHandle(hConnect);
        if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
        return false;
    }

    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        if (ant_updater_ctrl_is_cancelled(ctrl)) {
            LeaveCriticalSection(&ctrl->lock);
            WinHttpCloseHandle(hRequest);
            WinHttpCloseHandle(hConnect);
            if (out_err) *out_err = ANT_UPD_ERR_CANCELLED;
            return false;
        }
        ctrl->active_req = hRequest;
        LeaveCriticalSection(&ctrl->lock);
    }

    HANDLE hFile = INVALID_HANDLE_VALUE;
    uint8_t *buf = NULL;
    bool ok = false;

    BOOL sent = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                   WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (sent) sent = WinHttpReceiveResponse(hRequest, NULL);
    if (!sent) {
        if (out_winerr) *out_winerr = GetLastError();
        if (out_err) *out_err = (ctrl && ant_updater_ctrl_is_cancelled(ctrl)) ? ANT_UPD_ERR_CANCELLED : ANT_UPD_ERR_NETWORK;
        goto cleanup_http;
    }

    DWORD status = 0, st_len = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_len, WINHTTP_NO_HEADER_INDEX);
    if (out_http) *out_http = status;
    if (status < 200 || status >= 300) {
        if (out_err) *out_err = (status == 403 || status == 429) ? ANT_UPD_ERR_RATE_LIMIT : ANT_UPD_ERR_HTTP_STATUS;
        goto cleanup_http;
    }

    uint64_t total_bytes = expected_size;
    wchar_t cl_hdr[64] = {0};
    DWORD cl_size = sizeof(cl_hdr);
    if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                            cl_hdr, &cl_size, WINHTTP_NO_HEADER_INDEX)) {
        uint64_t hdr_len = _wcstoui64(cl_hdr, NULL, 10);
        if (hdr_len > 0) total_bytes = hdr_len;
    }
    uint64_t ui_total = (progress_total > 0) ? progress_total : total_bytes;

    hFile = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) {
        if (out_winerr) *out_winerr = GetLastError();
        if (out_err) *out_err = ANT_UPD_ERR_DISK;
        goto cleanup_http;
    }

    buf = (uint8_t *)malloc(32768);
    if (!buf) {
        if (out_err) *out_err = ANT_UPD_ERR_DISK;
        goto cleanup_http;
    }

    uint64_t downloaded = 0;
    ULONGLONG start_ms = GetTickCount64();
    ULONGLONG last_cb_ms = start_ms;

    if (cb) {
        AntUpdateProgress p = { ANT_UPD_PHASE_DOWNLOADING, progress_base, ui_total, 0.0 };
        cb(&p, user);
    }

    while (true) {
        if (ctrl && ant_updater_ctrl_is_cancelled(ctrl)) {
            if (out_err) *out_err = ANT_UPD_ERR_CANCELLED;
            goto cleanup_http;
        }
        DWORD rd = 0;
        if (!WinHttpReadData(hRequest, buf, 32768, &rd)) {
            if (out_winerr) *out_winerr = GetLastError();
            if (out_err) *out_err = (ctrl && ant_updater_ctrl_is_cancelled(ctrl)) ? ANT_UPD_ERR_CANCELLED : ANT_UPD_ERR_NETWORK;
            goto cleanup_http;
        }
        if (rd == 0) break;

        DWORD written = 0;
        while (written < rd) {
            DWORD w = 0;
            if (!WriteFile(hFile, buf + written, rd - written, &w, NULL) || w == 0) {
                if (out_winerr) *out_winerr = GetLastError();
                if (out_err) *out_err = ANT_UPD_ERR_DISK;
                goto cleanup_http;
            }
            written += w;
        }
        downloaded += rd;

        ULONGLONG now_ms = GetTickCount64();
        if (cb && (now_ms - last_cb_ms >= 90 || (total_bytes > 0 && downloaded >= total_bytes))) {
            double elapsed_s = (double)(now_ms - start_ms) / 1000.0;
            double bps = (elapsed_s > 0.05) ? ((double)downloaded / elapsed_s) : 0.0;
            AntUpdateProgress p = { ANT_UPD_PHASE_DOWNLOADING, progress_base + downloaded, ui_total, bps };
            cb(&p, user);
            last_cb_ms = now_ms;
        }
    }

    CloseHandle(hFile);
    hFile = INVALID_HANDLE_VALUE;
    free(buf);
    buf = NULL;

    /* Close download HTTP handles before verification phase */
    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        HINTERNET to_close = ctrl->active_req;
        ctrl->active_req = NULL;
        LeaveCriticalSection(&ctrl->lock);
        if (to_close) WinHttpCloseHandle(to_close);
    } else {
        WinHttpCloseHandle(hRequest);
    }
    hRequest = NULL;
    WinHttpCloseHandle(hConnect);
    hConnect = NULL;

    /* Verification phase */
    if (cb) {
        uint64_t done_bytes = progress_base + downloaded;
        AntUpdateProgress p = { ANT_UPD_PHASE_VERIFYING, done_bytes, ui_total > 0 ? ui_total : done_bytes, 0.0 };
        cb(&p, user);
    }

    /* 1. Verify exact size if server/API declared one */
    if (expected_size > 0 && downloaded != expected_size) {
        DeleteFileW(tmp_path);
        if (out_err) *out_err = ANT_UPD_ERR_NETWORK;
        return false;
    }

    /* 2. Verify valid PE executable header (prevents replacing with HTML error pages) */
    if (!ant_updater_validate_pe_file(tmp_path)) {
        DeleteFileW(tmp_path);
        if (out_err) *out_err = ANT_UPD_ERR_INVALID_BINARY;
        return false;
    }

    /* 3. Resolve expected SHA-256 (API digest > companion SHA256SUMS) */
    char expected_hex[65] = {0};
    if (api_sha256 && ant_sha256_is_valid_hex(api_sha256)) {
        ant_strcpy(expected_hex, sizeof(expected_hex), api_sha256);
    } else if (sums_txt_opt && sums_txt_opt[0] && asset_name && asset_name[0]) {
        ant_sha256_parse_sums_file(sums_txt_opt, asset_name, expected_hex);
    }

    if (expected_hex[0]) {
        uint8_t digest[32];
        if (!ant_sha256_file(tmp_path, digest)) {
            DeleteFileW(tmp_path);
            if (out_err) *out_err = ANT_UPD_ERR_DISK;
            return false;
        }
        char actual_hex[65];
        ant_sha256_to_hex(digest, actual_hex);
        if (_stricmp(actual_hex, expected_hex) != 0) {
            DeleteFileW(tmp_path);
            if (out_err) *out_err = ANT_UPD_ERR_CHECKSUM;
            return false;
        }
        if (out_verified) *out_verified = true;
    }

    /* Atomically promote staged temp file to final staged .exe path */
    if (!MoveFileExW(tmp_path, dest_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        if (out_winerr) *out_winerr = GetLastError();
        DeleteFileW(tmp_path);
        if (out_err) *out_err = ANT_UPD_ERR_DISK;
        return false;
    }

    if (out_err) *out_err = ANT_UPD_OK;
    return true;

cleanup_http:
    free(buf);
    if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
    DeleteFileW(tmp_path);
    if (ctrl) {
        EnterCriticalSection(&ctrl->lock);
        HINTERNET to_close = ctrl->active_req;
        ctrl->active_req = NULL;
        LeaveCriticalSection(&ctrl->lock);
        if (to_close) WinHttpCloseHandle(to_close);
    } else if (hRequest) {
        WinHttpCloseHandle(hRequest);
    }
    if (hConnect) WinHttpCloseHandle(hConnect);
    return ok;
}

static char *fetch_sums_if_needed(const AntReleaseInfo *info, bool need_gui, bool need_cli,
                                  AntUpdateDownloadCtrl *ctrl, bool *out_cancelled) {
    if (out_cancelled) *out_cancelled = false;
    if (!info || !info->checksum_url[0]) return NULL;
    bool need_fetch = (need_gui && !ant_sha256_is_valid_hex(info->asset_sha256)) ||
                      (need_cli && info->cli_asset_url[0] && !ant_sha256_is_valid_hex(info->cli_asset_sha256));
    if (!need_fetch) return NULL;

    char *sums_txt = NULL;
    size_t sums_len = 0;
    DWORD ck_status = 0, ck_err = 0;
    if (!http_get_buffer(info->checksum_url, false, ANT_UPD_MAX_SUMS_BYTES, ctrl,
                         &ck_status, &ck_err, &sums_txt, &sums_len)) {
        if (out_cancelled && ctrl && ant_updater_ctrl_is_cancelled(ctrl)) {
            *out_cancelled = true;
        }
        return NULL;
    }
    return sums_txt;
}

static void derive_companion_cli_stage_path(const wchar_t *gui_dest_path, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    if (!gui_dest_path || !gui_dest_path[0]) return;
    wchar_t dir[MAX_PATH];
    ant_wstrcpy(dir, MAX_PATH, gui_dest_path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) {
        *slash = L'\0';
        swprintf(out, cap, L"%ls\\%ls_update_staged.exe", dir, ANT_BRAND_CLI_NAME_W);
    } else {
        swprintf(out, cap, L"%ls_update_staged.exe", ANT_BRAND_CLI_NAME_W);
    }
}

bool ant_updater_download_sync(const AntReleaseInfo *info, const wchar_t *dest_path,
                               AntUpdateDownloadCtrl *ctrl, AntUpdateProgressFn cb, void *user,
                               AntUpdateDownloadResult *out) {
    if (!info || !dest_path || !dest_path[0] || !out) return false;
    memset(out, 0, sizeof(*out));

    if (!info->asset_url[0]) {
        out->error = ANT_UPD_ERR_NO_ASSET;
        return false;
    }

    bool has_cli = (info->cli_asset_url[0] != L'\0');
    bool sums_cancelled = false;
    char *sums_txt = fetch_sums_if_needed(info, true, has_cli, ctrl, &sums_cancelled);
    if (sums_cancelled) {
        free(sums_txt);
        out->error = ANT_UPD_ERR_CANCELLED;
        return false;
    }

    uint64_t total_combined = (info->asset_size > 0 && (!has_cli || info->cli_asset_size > 0))
                              ? (info->asset_size + info->cli_asset_size)
                              : info->asset_size;

    if (!download_single_asset_verified(
            info->asset_url, info->asset_name, info->asset_size, info->asset_sha256,
            sums_txt, dest_path, ctrl, cb, user, 0, total_combined,
            &out->error, &out->http_status, &out->win_error, &out->checksum_verified)) {
        free(sums_txt);
        return false;
    }

    if (has_cli) {
        wchar_t cli_dest[MAX_PATH];
        derive_companion_cli_stage_path(dest_path, cli_dest, MAX_PATH);
        if (!download_single_asset_verified(
                info->cli_asset_url, info->cli_asset_name, info->cli_asset_size, info->cli_asset_sha256,
                sums_txt, cli_dest, ctrl, cb, user, info->asset_size, total_combined,
                &out->error, &out->http_status, &out->win_error, &out->cli_checksum_verified)) {
            DeleteFileW(dest_path);
            free(sums_txt);
            return false;
        }
        ant_wstrcpy(out->staged_cli_path, MAX_PATH, cli_dest);
    }

    free(sums_txt);
    ant_wstrcpy(out->staged_path, MAX_PATH, dest_path);
    out->error = ANT_UPD_OK;
    return true;
}

bool ant_updater_download_cli_only_sync(const AntReleaseInfo *info, const wchar_t *dest_cli_path,
                                        AntUpdateDownloadCtrl *ctrl, AntUpdateProgressFn cb, void *user,
                                        AntUpdateDownloadResult *out) {
    if (!info || !dest_cli_path || !dest_cli_path[0] || !out) return false;
    memset(out, 0, sizeof(*out));

    if (!info->cli_asset_url[0]) {
        out->error = ANT_UPD_ERR_NO_ASSET;
        return false;
    }

    bool sums_cancelled = false;
    char *sums_txt = fetch_sums_if_needed(info, false, true, ctrl, &sums_cancelled);
    if (sums_cancelled) {
        free(sums_txt);
        out->error = ANT_UPD_ERR_CANCELLED;
        return false;
    }

    bool verified = false;
    if (!download_single_asset_verified(
            info->cli_asset_url, info->cli_asset_name, info->cli_asset_size, info->cli_asset_sha256,
            sums_txt, dest_cli_path, ctrl, cb, user, 0, info->cli_asset_size,
            &out->error, &out->http_status, &out->win_error, &verified)) {
        free(sums_txt);
        return false;
    }

    free(sums_txt);
    out->checksum_verified = verified;
    out->cli_checksum_verified = verified;
    ant_wstrcpy(out->staged_cli_path, MAX_PATH, dest_cli_path);
    out->error = ANT_UPD_OK;
    return true;
}

/* ============================================================================
 * 6. Native Self-Replace & Cleanup (No .bat / No cmd.exe)
 * ============================================================================ */

void ant_updater_get_stage_path(wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    wchar_t data_dir[MAX_PATH];
    ant_storage_get_app_data_dir(data_dir, MAX_PATH);
    wchar_t upd_dir[MAX_PATH];
    swprintf(upd_dir, MAX_PATH, L"%ls\\update", data_dir);
    ant_storage_ensure_dir(upd_dir);
    swprintf(out, cap, L"%ls\\%ls_update_staged.exe", upd_dir, ANT_BRAND_EN);
}

void ant_updater_get_cli_stage_path(wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    wchar_t data_dir[MAX_PATH];
    ant_storage_get_app_data_dir(data_dir, MAX_PATH);
    wchar_t upd_dir[MAX_PATH];
    swprintf(upd_dir, MAX_PATH, L"%ls\\update", data_dir);
    ant_storage_ensure_dir(upd_dir);
    swprintf(out, cap, L"%ls\\%ls_update_staged.exe", upd_dir, ANT_BRAND_CLI_NAME_W);
}

bool ant_updater_is_dir_writable(const wchar_t *exe_path) {
    if (!exe_path || !exe_path[0]) return false;
    wchar_t dir[MAX_PATH];
    ant_wstrcpy(dir, MAX_PATH, exe_path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) return false;
    *slash = L'\0';

    wchar_t probe[MAX_PATH + 40];
    swprintf(probe, MAX_PATH + 40, L"%ls\\.ant_upd_probe_%lu.tmp", dir, (unsigned long)GetCurrentProcessId());
    HANDLE h = CreateFileW(probe, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    DeleteFileW(probe);
    return true;
}

static bool is_empty_opt_arg(const wchar_t *s) {
    return (!s || !s[0] || wcscmp(s, L"-") == 0);
}

bool ant_updater_launch_apply_ex(const wchar_t *helper_exe,
                                 const wchar_t *target_gui_opt,
                                 const wchar_t *staged_cli_opt,
                                 const wchar_t *target_cli_opt,
                                 bool relaunch_gui,
                                 DWORD *out_winerr) {
    if (out_winerr) *out_winerr = 0;
    if (!helper_exe || !helper_exe[0]) return false;

    const wchar_t *gui_arg  = is_empty_opt_arg(target_gui_opt) ? L"-" : target_gui_opt;
    const wchar_t *scli_arg = is_empty_opt_arg(staged_cli_opt) ? L"-" : staged_cli_opt;
    const wchar_t *tcli_arg = is_empty_opt_arg(target_cli_opt) ? L"-" : target_cli_opt;

    const wchar_t *probe_target = !is_empty_opt_arg(target_gui_opt) ? target_gui_opt : target_cli_opt;
    if (is_empty_opt_arg(probe_target)) {
        probe_target = helper_exe;
    }

    DWORD pid = GetCurrentProcessId();
    wchar_t params[MAX_PATH * 3 + 96];
    swprintf(params, MAX_PATH * 3 + 96,
             L"--apply-update %lu \"%ls\" \"%ls\" \"%ls\" %d",
             (unsigned long)pid, gui_arg, scli_arg, tcli_arg, relaunch_gui ? 1 : 0);

    if (ant_updater_is_dir_writable(probe_target)) {
        wchar_t cmdline[MAX_PATH * 4 + 128];
        swprintf(cmdline, MAX_PATH * 4 + 128, L"\"%ls\" %ls", helper_exe, params);

        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof(si));
        memset(&pi, 0, sizeof(pi));
        si.cb = sizeof(si);
        DWORD create_flags = relaunch_gui ? 0 : CREATE_NO_WINDOW;

        if (!CreateProcessW(helper_exe, cmdline, NULL, NULL, FALSE, create_flags, NULL, NULL, &si, &pi)) {
            if (out_winerr) *out_winerr = GetLastError();
            return false;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    /* Protected folder (e.g. Program Files): request UAC elevation via ShellExecuteExW */
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = helper_exe;
    sei.lpParameters = params;
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        if (out_winerr) *out_winerr = GetLastError();
        return false;
    }
    return true;
}

bool ant_updater_launch_apply(const wchar_t *staged_exe, DWORD *out_winerr) {
    wchar_t cur_exe[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, cur_exe, MAX_PATH) == 0) {
        if (out_winerr) *out_winerr = GetLastError();
        return false;
    }
    return ant_updater_launch_apply_ex(staged_exe, cur_exe, NULL, NULL, true, out_winerr);
}

static bool replace_binary_with_backup(const wchar_t *src_exe, const wchar_t *dst_exe,
                                       wchar_t *out_backup, size_t backup_cap) {
    if (!src_exe || !src_exe[0] || !dst_exe || !dst_exe[0]) return false;

    wchar_t backup_exe[MAX_PATH + 16];
    swprintf(backup_exe, MAX_PATH + 16, L"%ls.old", dst_exe);

    bool target_existed = (GetFileAttributesW(dst_exe) != INVALID_FILE_ATTRIBUTES);
    bool backed_up = false;
    if (target_existed) {
        for (int attempt = 0; attempt < 30; attempt++) {
            DeleteFileW(backup_exe);
            if (MoveFileExW(dst_exe, backup_exe, MOVEFILE_REPLACE_EXISTING)) {
                backed_up = true;
                break;
            }
            Sleep(200);
        }
        if (!backed_up) return false;
    }

    bool copied = false;
    for (int attempt = 0; attempt < 15; attempt++) {
        if (CopyFileW(src_exe, dst_exe, FALSE)) {
            copied = true;
            break;
        }
        Sleep(200);
    }

    if (!copied) {
        if (backed_up) {
            MoveFileExW(backup_exe, dst_exe, MOVEFILE_REPLACE_EXISTING);
        }
        return false;
    }

    if (out_backup && backup_cap > 0) {
        if (backed_up) ant_wstrcpy(out_backup, backup_cap, backup_exe);
        else out_backup[0] = L'\0';
    }
    return true;
}

int ant_updater_run_apply_mode_ex(DWORD old_pid,
                                  const wchar_t *target_gui_opt,
                                  const wchar_t *staged_cli_opt,
                                  const wchar_t *target_cli_opt,
                                  bool relaunch_gui) {
    bool has_gui = !is_empty_opt_arg(target_gui_opt);
    bool has_cli_target = !is_empty_opt_arg(target_cli_opt);
    bool has_staged_cli = !is_empty_opt_arg(staged_cli_opt) &&
                          (GetFileAttributesW(staged_cli_opt) != INVALID_FILE_ATTRIBUTES);
    if (!has_gui && !has_cli_target) return 1;

    /* 1. Wait cleanly for old process to exit and release file/mutex locks */
    if (old_pid > 0) {
        HANDLE hOld = OpenProcess(SYNCHRONIZE, FALSE, old_pid);
        if (hOld) {
            WaitForSingleObject(hOld, 15000);
            CloseHandle(hOld);
        }
    }

    wchar_t self_exe[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, self_exe, MAX_PATH) == 0) return 2;

    wchar_t gui_backup[MAX_PATH + 16] = {0};
    wchar_t cli_backup[MAX_PATH + 16] = {0};
    wchar_t eff_target_cli[MAX_PATH] = {0};
    bool cli_updated = false;

    if (has_gui) {
        if (!replace_binary_with_backup(self_exe, target_gui_opt, gui_backup, MAX_PATH + 16)) {
            return 3;
        }

        if (has_staged_cli) {
            if (has_cli_target) {
                ant_wstrcpy(eff_target_cli, MAX_PATH, target_cli_opt);
            } else {
                wchar_t gui_dir[MAX_PATH];
                ant_wstrcpy(gui_dir, MAX_PATH, target_gui_opt);
                wchar_t *sl = wcsrchr(gui_dir, L'\\');
                if (sl) {
                    *sl = L'\0';
                    swprintf(eff_target_cli, MAX_PATH, L"%ls\\%ls", gui_dir, ANT_BRAND_CLI_EXE_W);
                }
            }
            if (eff_target_cli[0] &&
                (has_cli_target || GetFileAttributesW(eff_target_cli) != INVALID_FILE_ATTRIBUTES)) {
                cli_updated = replace_binary_with_backup(staged_cli_opt, eff_target_cli, cli_backup, MAX_PATH + 16);
            }
        }
    } else if (has_cli_target) {
        /* Standalone CLI self-update: helper process IS staged CLI */
        ant_wstrcpy(eff_target_cli, MAX_PATH, target_cli_opt);
        if (!replace_binary_with_backup(self_exe, eff_target_cli, cli_backup, MAX_PATH + 16)) {
            return 4;
        }
        cli_updated = true;
    }

    /* 2. Launch updated binary in cleanup mode to delete staged & .old backup files */
    const wchar_t *cleanup_exe = (relaunch_gui && has_gui)
                                 ? target_gui_opt
                                 : (cli_updated ? eff_target_cli : (has_gui ? target_gui_opt : NULL));
    if (cleanup_exe && cleanup_exe[0]) {
        wchar_t cmdline[MAX_PATH * 5 + 160];
        int pos = swprintf(cmdline, MAX_PATH * 5 + 160,
                           L"\"%ls\" --cleanup-update %lu \"%ls\"",
                           cleanup_exe, (unsigned long)GetCurrentProcessId(), self_exe);
        if (gui_backup[0] && pos > 0) {
            pos += swprintf(cmdline + pos, (MAX_PATH * 5 + 160) - (size_t)pos, L" \"%ls\"", gui_backup);
        }
        if (has_staged_cli && _wcsicmp(staged_cli_opt, self_exe) != 0 && pos > 0) {
            pos += swprintf(cmdline + pos, (MAX_PATH * 5 + 160) - (size_t)pos, L" \"%ls\"", staged_cli_opt);
        }
        if (cli_backup[0] && pos > 0) {
            swprintf(cmdline + pos, (MAX_PATH * 5 + 160) - (size_t)pos, L" \"%ls\"", cli_backup);
        }

        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof(si));
        memset(&pi, 0, sizeof(pi));
        si.cb = sizeof(si);
        DWORD flags = (relaunch_gui && has_gui) ? 0 : CREATE_NO_WINDOW;
        if (CreateProcessW(cleanup_exe, cmdline, NULL, NULL, FALSE, flags, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    return 0;
}

int ant_updater_run_apply_mode(DWORD old_pid, const wchar_t *target_exe) {
    return ant_updater_run_apply_mode_ex(old_pid, target_exe, NULL, NULL, true);
}

void ant_updater_run_cleanup_paths(DWORD helper_pid, int count, const wchar_t *const *paths) {
    if (helper_pid > 0) {
        HANDLE hHelper = OpenProcess(SYNCHRONIZE, FALSE, helper_pid);
        if (hHelper) {
            WaitForSingleObject(hHelper, 5000);
            CloseHandle(hHelper);
        }
    }

    for (int i = 0; i < count; i++) {
        const wchar_t *p = paths ? paths[i] : NULL;
        if (is_empty_opt_arg(p)) continue;
        bool deleted = false;
        for (int attempt = 0; attempt < 15; attempt++) {
            if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) {
                deleted = true;
                break;
            }
            if (DeleteFileW(p)) {
                deleted = true;
                break;
            }
            Sleep(120);
        }
        if (!deleted) {
            MoveFileExW(p, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
    }
}

void ant_updater_run_cleanup_mode(DWORD helper_pid, const wchar_t *staged_exe, const wchar_t *backup_exe) {
    const wchar_t *paths[2] = { staged_exe, backup_exe };
    ant_updater_run_cleanup_paths(helper_pid, 2, paths);
}

void ant_updater_format_error(AntUpdateError err, DWORD http_status, DWORD win_error,
                              wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    switch (err) {
        case ANT_UPD_OK:
            out[0] = L'\0';
            break;
        case ANT_UPD_ERR_RATE_LIMIT:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_RATE_LIMIT));
            break;
        case ANT_UPD_ERR_HTTP_STATUS:
            swprintf(out, cap, ant_tr(STR_HTTP_ERR_STATUS), (unsigned long)http_status);
            break;
        case ANT_UPD_ERR_PARSE:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_PARSE));
            break;
        case ANT_UPD_ERR_NO_ASSET:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_NO_ASSET));
            break;
        case ANT_UPD_ERR_CANCELLED:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_CANCELLED));
            break;
        case ANT_UPD_ERR_DISK:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_DISK));
            break;
        case ANT_UPD_ERR_INVALID_BINARY:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_BINARY));
            break;
        case ANT_UPD_ERR_CHECKSUM:
            ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_CHECKSUM));
            break;
        case ANT_UPD_ERR_NETWORK:
        default:
            if (win_error > 0) {
                swprintf(out, cap, L"%ls (%lu)", ant_tr(STR_UPD_ERR_NETWORK), (unsigned long)win_error);
            } else {
                ant_wstrcpy(out, cap, ant_tr(STR_UPD_ERR_NETWORK));
            }
            break;
    }
}
