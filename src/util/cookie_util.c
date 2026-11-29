#include "util/cookie_util.h"
#include "util/json.h"
#include "util/url_parser.h"
#include <ctype.h>
#include <math.h>

#define ANT_COOKIE_MAX_FILE_BYTES (4U * 1024U * 1024U)
#define ANT_COOKIE_MAX_ITEMS      8192U

typedef struct {
    char     *domain;            /* bare domain without "#HttpOnly_" prefix */
    bool      include_subdomains;
    char     *path;
    bool      secure;
    bool      http_only;
    uint64_t  expires;
    char     *name;
    char     *value;
} CookieRec;

typedef struct {
    CookieRec *items;
    size_t     count;
    size_t     cap;
} CookieList;

static uint64_t now_unix_secs(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    const uint64_t epoch_diff = 116444736000000000ULL;
    if (u.QuadPart < epoch_diff) return 0;
    return (u.QuadPart - epoch_diff) / 10000000ULL;
}

static char *dup_sanitized_field(const char *s, size_t len) {
    if (!s) len = 0;
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\r' || c == '\n' || c == '\t' || c == '\0') continue;
        out[j++] = (char)c;
    }
    out[j] = '\0';
    return out;
}

static void cookie_rec_free(CookieRec *r) {
    if (!r) return;
    free(r->domain);
    free(r->path);
    free(r->name);
    free(r->value);
    memset(r, 0, sizeof(*r));
}

static void cookie_list_free(CookieList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        cookie_rec_free(&list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static bool cookie_list_push(CookieList *list, const CookieRec *src) {
    if (list->count >= ANT_COOKIE_MAX_ITEMS) return false;
    if (list->count >= list->cap) {
        size_t nc = (list->cap == 0) ? 32 : (list->cap * 2);
        if (nc > ANT_COOKIE_MAX_ITEMS) nc = ANT_COOKIE_MAX_ITEMS;
        CookieRec *ni = (CookieRec *)realloc(list->items, nc * sizeof(CookieRec));
        if (!ni) return false;
        list->items = ni;
        list->cap = nc;
    }
    list->items[list->count++] = *src;
    return true;
}

static bool valid_domain_str(const char *d) {
    if (!d || !d[0]) return false;
    const char *bare = (d[0] == '.') ? (d + 1) : d;
    if (!bare[0]) return false;
    if (_stricmp(bare, "localhost") == 0) return true;
    bool has_dot = false;
    for (const char *p = bare; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= ' ' || c >= 0x7F) return false;
        if (c == '.') has_dot = true;
    }
    return has_dot;
}

static bool parse_bool_word(const char *s, bool *out) {
    if (!s || !s[0]) return false;
    if (_stricmp(s, "TRUE") == 0) { *out = true; return true; }
    if (_stricmp(s, "FALSE") == 0) { *out = false; return true; }
    return false;
}

static bool parse_netscape_expiry(const char *s, uint64_t *out) {
    if (!s || !s[0]) return false;
    if (strcmp(s, "-1") == 0) {
        *out = 0;
        return true;
    }
    bool saw_digit = false;
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (isdigit(c)) {
            saw_digit = true;
        } else if (c == '.' && saw_digit) {
            /* tolerate decimal expiry written by some exporters */
        } else {
            return false;
        }
    }
    if (!saw_digit) return false;
    char *endp = NULL;
    double dv = strtod(s, &endp);
    if (endp == s || dv < 0.0) return false;
    *out = (uint64_t)dv;
    return true;
}

static const char *strip_bom(const char *s, size_t *len) {
    if (!s || !len) return s;
    if (*len >= 3 &&
        (unsigned char)s[0] == 0xEF &&
        (unsigned char)s[1] == 0xBB &&
        (unsigned char)s[2] == 0xBF) {
        *len -= 3;
        return s + 3;
    }
    return s;
}

static bool parse_netscape_text(const char *utf8, size_t len, CookieList *out_list) {
    size_t pos = 0;
    while (pos < len) {
        size_t line_start = pos;
        while (pos < len && utf8[pos] != '\n' && utf8[pos] != '\r') pos++;
        size_t line_len = pos - line_start;
        while (pos < len && (utf8[pos] == '\n' || utf8[pos] == '\r')) pos++;

        const char *line = utf8 + line_start;
        while (line_len > 0 && (line[0] == ' ' || line[0] == '\t')) {
            line++;
            line_len--;
        }
        while (line_len > 0 && (line[line_len - 1] == ' ' || line[line_len - 1] == '\t')) {
            line_len--;
        }
        if (line_len == 0) continue;

        bool http_only = false;
        if (line[0] == '#') {
            if (line_len >= 10 && strncmp(line, "#HttpOnly_", 10) == 0) {
                http_only = true;
                line += 10;
                line_len -= 10;
            } else {
                continue;
            }
        }

        /* Must split cleanly into 7 tab-separated columns */
        const char *cols[7] = {0};
        size_t clens[7] = {0};
        int ncol = 0;
        size_t cstart = 0;
        for (size_t i = 0; i <= line_len; i++) {
            if (i == line_len || (line[i] == '\t' && ncol < 6)) {
                cols[ncol] = line + cstart;
                clens[ncol] = i - cstart;
                ncol++;
                cstart = i + 1;
            }
        }
        if (ncol != 7) continue;

        char *domain = dup_sanitized_field(cols[0], clens[0]);
        char *flag_s = dup_sanitized_field(cols[1], clens[1]);
        char *path   = dup_sanitized_field(cols[2], clens[2]);
        char *sec_s  = dup_sanitized_field(cols[3], clens[3]);
        char *exp_s  = dup_sanitized_field(cols[4], clens[4]);
        char *name   = dup_sanitized_field(cols[5], clens[5]);
        char *value  = dup_sanitized_field(cols[6], clens[6]);

        bool inc_sub = false, sec = false;
        uint64_t exp_ts = 0;
        bool ok = domain && flag_s && path && sec_s && exp_s && name && value &&
                  valid_domain_str(domain) &&
                  parse_bool_word(flag_s, &inc_sub) &&
                  path[0] == '/' &&
                  parse_bool_word(sec_s, &sec) &&
                  parse_netscape_expiry(exp_s, &exp_ts) &&
                  name[0] != '\0';

        free(flag_s);
        free(sec_s);
        free(exp_s);

        if (!ok) {
            free(domain);
            free(path);
            free(name);
            free(value);
            continue;
        }

        CookieRec rec;
        rec.domain = domain;
        rec.include_subdomains = inc_sub;
        rec.path = path;
        rec.secure = sec;
        rec.http_only = http_only;
        rec.expires = exp_ts;
        rec.name = name;
        rec.value = value;
        if (!cookie_list_push(out_list, &rec)) {
            cookie_rec_free(&rec);
            break;
        }
    }
    return out_list->count > 0;
}

static bool parse_json_text(const char *utf8, size_t len, CookieList *out_list) {
    AntJsonVal *root = ant_json_parse(utf8, len, NULL, 0);
    if (!root) return false;

    const AntJsonVal *arr = root;
    if (root->type == ANT_JSON_OBJECT) {
        const AntJsonVal *c = ant_json_obj_get(root, "cookies");
        if (c && c->type == ANT_JSON_ARRAY) arr = c;
    }

    if (!arr || arr->type != ANT_JSON_ARRAY || arr->count == 0) {
        ant_json_free(root);
        return false;
    }

    for (size_t i = 0; i < arr->count; i++) {
        const AntJsonVal *item = arr->items[i];
        if (!item || item->type != ANT_JSON_OBJECT) continue;

        const char *dom_raw  = ant_json_get_str(item, "domain", NULL);
        const char *name_raw = ant_json_get_str(item, "name", NULL);
        const char *val_raw  = ant_json_get_str(item, "value", NULL);
        const char *path_raw = ant_json_get_str(item, "path", NULL);
        if (!dom_raw || !name_raw || !val_raw) continue;

        bool sec = false, http_only = false, host_only = false, has_host_only = false;
        ant_json_get_bool(item, "secure", &sec);
        ant_json_get_bool(item, "httpOnly", &http_only);
        has_host_only = ant_json_get_bool(item, "hostOnly", &host_only);

        uint64_t exp_ts = 0;
        const AntJsonVal *ev = ant_json_obj_get(item, "expirationDate");
        if (ev && ev->type == ANT_JSON_NUMBER) {
            double exp_d = ev->is_int ? (double)ev->i64 : ev->num;
            if (exp_d > 0.0) exp_ts = (uint64_t)exp_d;
        }

        if (!path_raw || path_raw[0] != '/') path_raw = "/";

        char *domain = dup_sanitized_field(dom_raw, strlen(dom_raw));
        char *path   = dup_sanitized_field(path_raw, strlen(path_raw));
        char *name   = dup_sanitized_field(name_raw, strlen(name_raw));
        char *value  = dup_sanitized_field(val_raw, strlen(val_raw));
        if (!domain || !path || !name || !value || !name[0] || !valid_domain_str(domain)) {
            free(domain);
            free(path);
            free(name);
            free(value);
            continue;
        }

        bool inc_sub = (domain[0] == '.');
        if (has_host_only) {
            if (host_only) {
                inc_sub = false;
                if (domain[0] == '.') {
                    memmove(domain, domain + 1, strlen(domain));
                }
            } else {
                inc_sub = true;
                if (domain[0] != '.') {
                    size_t dl = strlen(domain);
                    char *pref = (char *)malloc(dl + 2);
                    if (pref) {
                        pref[0] = '.';
                        memcpy(pref + 1, domain, dl + 1);
                        free(domain);
                        domain = pref;
                    }
                }
            }
        }

        CookieRec rec;
        rec.domain = domain;
        rec.include_subdomains = inc_sub;
        rec.path = path;
        rec.secure = sec;
        rec.http_only = http_only;
        rec.expires = exp_ts;
        rec.name = name;
        rec.value = value;
        if (!cookie_list_push(out_list, &rec)) {
            cookie_rec_free(&rec);
            break;
        }
    }

    ant_json_free(root);
    return out_list->count > 0;
}

static bool parse_any_cookie_text(const char *utf8, size_t len, CookieList *out_list, AntCookieInputFormat *out_fmt) {
    memset(out_list, 0, sizeof(*out_list));
    if (out_fmt) *out_fmt = ANT_COOKIE_FMT_INVALID;
    if (!utf8 || len == 0) return false;

    const char *p = strip_bom(utf8, &len);
    size_t ws = 0;
    while (ws < len && isspace((unsigned char)p[ws])) ws++;
    if (ws >= len) return false;

    if (p[ws] == '[' || p[ws] == '{') {
        if (parse_json_text(p, len, out_list)) {
            if (out_fmt) *out_fmt = ANT_COOKIE_FMT_JSON;
            return true;
        }
        cookie_list_free(out_list);
        return false;
    }

    if (parse_netscape_text(p, len, out_list)) {
        if (out_fmt) *out_fmt = ANT_COOKIE_FMT_NETSCAPE;
        return true;
    }
    cookie_list_free(out_list);
    return false;
}

static const char *bare_domain_ptr(const char *d) {
    if (!d) return "";
    if (d[0] == '.') return d + 1;
    return d;
}

static bool domain_matches_site(const char *bare_dom, const char *site) {
    if (!bare_dom || !site) return false;
    size_t dl = strlen(bare_dom);
    size_t sl = strlen(site);
    if (dl == sl) return _stricmp(bare_dom, site) == 0;
    if (dl > sl && bare_dom[dl - sl - 1] == '.') {
        return _stricmp(bare_dom + dl - sl, site) == 0;
    }
    return false;
}

static void extract_display_host(const char *dom, char *out, size_t cap) {
    const char *b = bare_domain_ptr(dom);
    if (_strnicmp(b, "www.", 4) == 0 && strchr(b + 4, '.') != NULL) {
        b += 4;
    }
    ant_strcpy(out, cap, b);
    for (size_t i = 0; out[i]; i++) {
        out[i] = (char)tolower((unsigned char)out[i]);
    }
}

static int site_priority(const char *host) {
    if (domain_matches_site(host, "youtube.com") || domain_matches_site(host, "youtu.be")) return 10;
    if (domain_matches_site(host, "bilibili.com")) return 9;
    if (domain_matches_site(host, "x.com") || domain_matches_site(host, "twitter.com")) return 8;
    if (domain_matches_site(host, "douyin.com")) return 7;
    if (domain_matches_site(host, "tiktok.com")) return 6;
    if (domain_matches_site(host, "instagram.com")) return 5;
    if (domain_matches_site(host, "google.com")) return 3;
    return 1;
}

static void inspect_cookie_list(const CookieList *list, AntCookieInputFormat fmt, AntCookieInspection *out) {
    memset(out, 0, sizeof(*out));
    if (!list || list->count == 0 || fmt == ANT_COOKIE_FMT_INVALID) return;

    out->valid = true;
    out->format = fmt;
    out->total_entries = (uint32_t)list->count;

    uint64_t now = now_unix_secs();

    typedef struct {
        char host[64];
        int  prio;
    } HostSlot;
    HostSlot uniq[64];
    size_t uniq_count = 0;

    for (size_t i = 0; i < list->count; i++) {
        const CookieRec *r = &list->items[i];
        if (r->expires == 0 || r->expires > now) {
            out->active_entries++;
        } else {
            out->expired_entries++;
        }

        const char *bd = bare_domain_ptr(r->domain);
        if (domain_matches_site(bd, "youtube.com") ||
            domain_matches_site(bd, "youtu.be") ||
            domain_matches_site(bd, "youtube-nocookie.com")) {
            out->has_youtube = true;
        }
        if (domain_matches_site(bd, "bilibili.com") || domain_matches_site(bd, "bilivideo.com")) {
            out->has_bilibili = true;
        }
        if (domain_matches_site(bd, "x.com") || domain_matches_site(bd, "twitter.com")) {
            out->has_x = true;
        }
        if (domain_matches_site(bd, "douyin.com") || domain_matches_site(bd, "iesdouyin.com")) {
            out->has_douyin = true;
        }
        if (domain_matches_site(bd, "tiktok.com")) {
            out->has_tiktok = true;
        }
        if (domain_matches_site(bd, "instagram.com")) {
            out->has_instagram = true;
        }

        char disp[64];
        extract_display_host(r->domain, disp, sizeof(disp));
        bool seen = false;
        for (size_t u = 0; u < uniq_count; u++) {
            if (_stricmp(uniq[u].host, disp) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen && uniq_count < 64) {
            ant_strcpy(uniq[uniq_count].host, sizeof(uniq[uniq_count].host), disp);
            uniq[uniq_count].prio = site_priority(disp);
            uniq_count++;
        }
    }

    /* Sort by site priority descending so major video domains appear first */
    for (size_t i = 0; i < uniq_count; i++) {
        for (size_t j = i + 1; j < uniq_count; j++) {
            if (uniq[j].prio > uniq[i].prio) {
                HostSlot tmp = uniq[i];
                uniq[i] = uniq[j];
                uniq[j] = tmp;
            }
        }
    }

    char sum_u8[160] = {0};
    size_t spos = 0;
    size_t show_n = (uniq_count > 3) ? 3 : uniq_count;
    for (size_t i = 0; i < show_n; i++) {
        if (i > 0 && spos + 2 < sizeof(sum_u8)) {
            sum_u8[spos++] = ',';
            sum_u8[spos++] = ' ';
        }
        size_t hl = strlen(uniq[i].host);
        if (spos + hl >= sizeof(sum_u8) - 16) break;
        memcpy(sum_u8 + spos, uniq[i].host, hl);
        spos += hl;
    }
    if (uniq_count > show_n && spos + 14 < sizeof(sum_u8)) {
        snprintf(sum_u8 + spos, sizeof(sum_u8) - spos, " (+%zu)", uniq_count - show_n);
    } else {
        sum_u8[spos] = '\0';
    }
    ant_utf8_to_wide(sum_u8, out->domains_summary, 160);
}

static bool read_file_bytes_limited(const wchar_t *path, char **out_buf, size_t *out_len) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (!path || !path[0]) return false;

    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz;
    if (!GetFileSizeEx(hf, &fsz) || fsz.QuadPart <= 0 ||
        (uint64_t)fsz.QuadPart > ANT_COOKIE_MAX_FILE_BYTES) {
        CloseHandle(hf);
        return false;
    }

    size_t cap = (size_t)fsz.QuadPart;
    char *buf = (char *)malloc(cap + 1);
    if (!buf) {
        CloseHandle(hf);
        return false;
    }

    size_t off = 0;
    while (off < cap) {
        DWORD chunk = (cap - off > 65536U) ? 65536U : (DWORD)(cap - off);
        DWORD rd = 0;
        if (!ReadFile(hf, buf + off, chunk, &rd, NULL) || rd == 0) break;
        off += rd;
    }
    CloseHandle(hf);

    buf[off] = '\0';
    *out_buf = buf;
    *out_len = off;
    return off > 0;
}

bool ant_cookie_inspect_text(const char *utf8, size_t len, AntCookieInspection *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    CookieList list;
    AntCookieInputFormat fmt = ANT_COOKIE_FMT_INVALID;
    if (!parse_any_cookie_text(utf8, len, &list, &fmt)) {
        return false;
    }
    inspect_cookie_list(&list, fmt, out);
    cookie_list_free(&list);
    return out->valid;
}

bool ant_cookie_inspect_file(const wchar_t *path, AntCookieInspection *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    char *buf = NULL;
    size_t len = 0;
    if (!read_file_bytes_limited(path, &buf, &len)) return false;
    bool ok = ant_cookie_inspect_text(buf, len, out);
    free(buf);
    return ok;
}

static bool same_cookie_key(const CookieRec *a, const CookieRec *b) {
    if (!a || !b) return false;
    if (_stricmp(bare_domain_ptr(a->domain), bare_domain_ptr(b->domain)) != 0) return false;
    if (strcmp(a->path, b->path) != 0) return false;
    if (strcmp(a->name, b->name) != 0) return false;
    return true;
}

static void merge_cookie_lists(CookieList *dst, CookieList *incoming) {
    for (size_t i = 0; i < incoming->count; i++) {
        CookieRec *inc = &incoming->items[i];
        int match_idx = -1;
        for (size_t j = 0; j < dst->count; j++) {
            if (same_cookie_key(&dst->items[j], inc)) {
                match_idx = (int)j;
                break;
            }
        }
        if (match_idx >= 0) {
            cookie_rec_free(&dst->items[match_idx]);
            dst->items[match_idx] = *inc;
            memset(inc, 0, sizeof(*inc));
        } else {
            if (cookie_list_push(dst, inc)) {
                memset(inc, 0, sizeof(*inc));
            }
        }
    }
}

static void ensure_parent_dir(const wchar_t *file_path) {
    wchar_t dir[MAX_PATH];
    ant_wstrcpy(dir, MAX_PATH, file_path);
    wchar_t *sl = wcsrchr(dir, L'\\');
    if (sl && sl > dir) {
        *sl = L'\0';
        CreateDirectoryW(dir, NULL);
    }
}

static bool write_all_bytes(HANDLE hf, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t off = 0;
    while (off < len) {
        DWORD chunk = (len - off > 65536U) ? 65536U : (DWORD)(len - off);
        DWORD wr = 0;
        if (!WriteFile(hf, p + off, chunk, &wr, NULL) || wr != chunk) return false;
        off += wr;
    }
    return true;
}

static bool write_netscape_file_atomic(const wchar_t *dest_path, const CookieList *list) {
    ensure_parent_dir(dest_path);

    wchar_t tmp_path[MAX_PATH + 16];
    swprintf(tmp_path, MAX_PATH + 16, L"%ls.tmp", dest_path);

    HANDLE hf = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return false;

    const char *hdr =
        "# Netscape HTTP Cookie File\r\n"
        "# Exported / normalized by AntGet\r\n\r\n";
    bool ok = write_all_bytes(hf, hdr, strlen(hdr));

    for (size_t i = 0; ok && i < list->count; i++) {
        const CookieRec *r = &list->items[i];
        const char *prefix = r->http_only ? "#HttpOnly_" : "";
        const char *inc_s  = r->include_subdomains ? "TRUE" : "FALSE";
        const char *sec_s  = r->secure ? "TRUE" : "FALSE";

        char line_hdr[1024];
        int n = snprintf(line_hdr, sizeof(line_hdr), "%s%s\t%s\t%s\t%s\t%llu\t%s\t",
                         prefix, r->domain, inc_s, r->path, sec_s,
                         (unsigned long long)r->expires, r->name);
        if (n <= 0 || (size_t)n >= sizeof(line_hdr)) {
            ok = false;
            break;
        }
        if (!write_all_bytes(hf, line_hdr, (size_t)n) ||
            !write_all_bytes(hf, r->value, strlen(r->value)) ||
            !write_all_bytes(hf, "\r\n", 2)) {
            ok = false;
        }
    }

    if (ok) FlushFileBuffers(hf);
    CloseHandle(hf);

    if (!ok) {
        DeleteFileW(tmp_path);
        return false;
    }
    if (!MoveFileExW(tmp_path, dest_path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp_path);
        return false;
    }
    return true;
}

bool ant_cookie_import_text_to_file(const char *utf8, size_t len, const wchar_t *dest_path,
                                    bool merge_existing, AntCookieInspection *out_after,
                                    wchar_t *err_out, size_t err_cap) {
    if (out_after) memset(out_after, 0, sizeof(*out_after));
    if (err_out && err_cap > 0) err_out[0] = L'\0';
    if (!dest_path || !dest_path[0]) {
        if (err_out) ant_wstrcpy(err_out, err_cap, L"Invalid destination path");
        return false;
    }

    CookieList incoming;
    AntCookieInputFormat fmt = ANT_COOKIE_FMT_INVALID;
    if (!parse_any_cookie_text(utf8, len, &incoming, &fmt)) {
        if (err_out) {
            ant_wstrcpy(err_out, err_cap,
                        L"No valid cookies found (expected Netscape cookies.txt or Cookie-Editor JSON)");
        }
        return false;
    }

    CookieList final_list = {0};
    if (merge_existing && GetFileAttributesW(dest_path) != INVALID_FILE_ATTRIBUTES) {
        char *old_buf = NULL;
        size_t old_len = 0;
        if (read_file_bytes_limited(dest_path, &old_buf, &old_len)) {
            AntCookieInputFormat old_fmt = ANT_COOKIE_FMT_INVALID;
            parse_any_cookie_text(old_buf, old_len, &final_list, &old_fmt);
            free(old_buf);
        }
    }

    if (final_list.count > 0) {
        merge_cookie_lists(&final_list, &incoming);
        cookie_list_free(&incoming);
    } else {
        cookie_list_free(&final_list);
        final_list = incoming;
    }

    bool wrote = write_netscape_file_atomic(dest_path, &final_list);
    if (wrote && out_after) {
        inspect_cookie_list(&final_list, ANT_COOKIE_FMT_NETSCAPE, out_after);
    } else if (!wrote && err_out) {
        ant_wstrcpy(err_out, err_cap, L"Failed to write managed cookies.txt file");
    }

    cookie_list_free(&final_list);
    return wrote;
}

bool ant_cookie_import_file_to_file(const wchar_t *src_path, const wchar_t *dest_path,
                                    bool merge_existing, AntCookieInspection *out_after,
                                    wchar_t *err_out, size_t err_cap) {
    if (out_after) memset(out_after, 0, sizeof(*out_after));
    if (err_out && err_cap > 0) err_out[0] = L'\0';
    char *buf = NULL;
    size_t len = 0;
    if (!read_file_bytes_limited(src_path, &buf, &len)) {
        if (err_out) ant_wstrcpy(err_out, err_cap, L"Cannot read selected cookie file (missing or >4 MB)");
        return false;
    }
    bool ok = ant_cookie_import_text_to_file(buf, len, dest_path, merge_existing, out_after, err_out, err_cap);
    free(buf);
    return ok;
}

static void get_real_downloads_dir(wchar_t *out, size_t cap) {
    out[0] = L'\0';
    HKEY hk = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders",
                      0, KEY_READ, &hk) == ERROR_SUCCESS) {
        wchar_t raw[MAX_PATH] = {0};
        DWORD bytes = sizeof(raw);
        DWORD typ = 0;
        if (RegQueryValueExW(hk, L"{374DE290-123F-4565-9164-39C4925E467B}",
                             NULL, &typ, (LPBYTE)raw, &bytes) == ERROR_SUCCESS &&
            (typ == REG_SZ || typ == REG_EXPAND_SZ) && raw[0]) {
            wchar_t expanded[MAX_PATH] = {0};
            DWORD n = ExpandEnvironmentStringsW(raw, expanded, MAX_PATH);
            if (n > 0 && n <= MAX_PATH && GetFileAttributesW(expanded) != INVALID_FILE_ATTRIBUTES) {
                ant_wstrcpy(out, cap, expanded);
            }
        }
        RegCloseKey(hk);
    }
    if (!out[0]) {
        wchar_t profile[MAX_PATH] = {0};
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROFILE, NULL, 0, profile))) {
            swprintf(out, cap, L"%ls\\Downloads", profile);
        }
    }
}

static bool wcsistr_has(const wchar_t *hay, const wchar_t *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nl = wcslen(needle);
    for (const wchar_t *p = hay; *p; p++) {
        if (_wcsnicmp(p, needle, nl) == 0) return true;
    }
    return false;
}

static bool has_cookie_ext(const wchar_t *name) {
    const wchar_t *dot = wcsrchr(name, L'.');
    if (!dot) return false;
    return _wcsicmp(dot, L".txt") == 0 || _wcsicmp(dot, L".json") == 0;
}

typedef struct {
    wchar_t             path[MAX_PATH];
    uint64_t            mtime_u64;
    uint64_t            age_secs;
    AntCookieInspection info;
} CookieScanCandidate;

static void scan_dir_for_cookie_files(const wchar_t *dir, uint64_t now_ft, CookieScanCandidate *best, bool *found) {
    if (!dir || !dir[0]) return;
    wchar_t pat[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%ls\\*", dir);

    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!has_cookie_ext(fd.cFileName)) continue;
        if (!wcsistr_has(fd.cFileName, L"cookie")) continue;

        uint64_t sz = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (sz < 32ULL || sz > ANT_COOKIE_MAX_FILE_BYTES) continue;

        ULARGE_INTEGER mtime_u;
        mtime_u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        mtime_u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        uint64_t age_s = (now_ft > mtime_u.QuadPart) ? ((now_ft - mtime_u.QuadPart) / 10000000ULL) : 0ULL;
        if (age_s > 7ULL * 86400ULL) continue;
        if (*found && mtime_u.QuadPart <= best->mtime_u64) continue;

        wchar_t full[MAX_PATH];
        swprintf(full, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
        AntCookieInspection info;
        if (ant_cookie_inspect_file(full, &info) && info.valid) {
            ant_wstrcpy(best->path, MAX_PATH, full);
            best->mtime_u64 = mtime_u.QuadPart;
            best->age_secs = age_s;
            best->info = info;
            *found = true;
        }
    } while (FindNextFileW(hf, &fd));

    FindClose(hf);
}

bool ant_cookie_find_recent_export(wchar_t *out_path, size_t cap,
                                   AntCookieInspection *out_info, uint64_t *out_age_secs) {
    if (out_path && cap > 0) out_path[0] = L'\0';
    if (out_info) memset(out_info, 0, sizeof(*out_info));
    if (out_age_secs) *out_age_secs = 0;

    FILETIME ft_now;
    GetSystemTimeAsFileTime(&ft_now);
    ULARGE_INTEGER now_u;
    now_u.LowPart = ft_now.dwLowDateTime;
    now_u.HighPart = ft_now.dwHighDateTime;

    CookieScanCandidate best;
    memset(&best, 0, sizeof(best));
    bool found = false;

    wchar_t dl_dir[MAX_PATH] = {0};
    get_real_downloads_dir(dl_dir, MAX_PATH);
    if (dl_dir[0]) scan_dir_for_cookie_files(dl_dir, now_u.QuadPart, &best, &found);

    wchar_t desk_dir[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk_dir)) && desk_dir[0]) {
        if (_wcsicmp(desk_dir, dl_dir) != 0) {
            scan_dir_for_cookie_files(desk_dir, now_u.QuadPart, &best, &found);
        }
    }

    if (!found) return false;
    if (out_path && cap > 0) ant_wstrcpy(out_path, cap, best.path);
    if (out_info) *out_info = best.info;
    if (out_age_secs) *out_age_secs = best.age_secs;
    return true;
}

bool ant_cookie_detect_firefox_profile(void) {
    wchar_t appdata[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata)) || !appdata[0]) {
        return false;
    }

    wchar_t ini[MAX_PATH];
    swprintf(ini, MAX_PATH, L"%ls\\Mozilla\\Firefox\\profiles.ini", appdata);
    DWORD a = GetFileAttributesW(ini);
    if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)) {
        return true;
    }

    wchar_t prof_pat[MAX_PATH];
    swprintf(prof_pat, MAX_PATH, L"%ls\\Mozilla\\Firefox\\Profiles\\*", appdata);
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(prof_pat, &fd);
    if (hf == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            wcscmp(fd.cFileName, L".") != 0 &&
            wcscmp(fd.cFileName, L"..") != 0) {
            found = true;
            break;
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return found;
}
