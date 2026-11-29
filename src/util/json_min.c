#include "util/json_min.h"
#include "util/url_parser.h"
#include <ctype.h>
#include <math.h>
#include <errno.h>

#define ANT_JSON_MAX_DEPTH 64

typedef struct {
    const char *src;
    size_t      len;
    size_t      pos;
    int         depth;
} JsonParser;

static void skip_ws(JsonParser *p) {
    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->src[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p->pos++;
        } else {
            break;
        }
    }
}

static AntJsonVal *json_alloc(AntJsonType type) {
    AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
    if (v) v->type = type;
    return v;
}

void ant_json_free(AntJsonVal *val) {
    if (!val) return;
    if (val->str_val) free(val->str_val);
    if (val->keys) {
        for (size_t i = 0; i < val->count; i++) {
            free(val->keys[i]);
        }
        free(val->keys);
    }
    if (val->items) {
        for (size_t i = 0; i < val->count; i++) {
            ant_json_free(val->items[i]);
        }
        free(val->items);
    }
    free(val);
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex4(JsonParser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int d = hex_digit(p->src[p->pos + i]);
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    p->pos += 4;
    *out = v;
    return true;
}

static bool buf_append(char **buf, size_t *len, size_t *cap, const char *data, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t new_cap = (*cap == 0) ? 64 : (*cap * 2);
        while (new_cap < *len + n + 1) new_cap *= 2;
        char *nb = (char *)realloc(*buf, new_cap);
        if (!nb) return false;
        *buf = nb;
        *cap = new_cap;
    }
    memcpy(*buf + *len, data, n);
    *len += n;
    (*buf)[*len] = '\0';
    return true;
}

static bool buf_append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        tmp[0] = (char)(0xC0 | ((cp >> 6) & 0x1F));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        tmp[0] = (char)(0xE0 | ((cp >> 12) & 0x0F));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else if (cp <= 0x10FFFF) {
        tmp[0] = (char)(0xF0 | ((cp >> 18) & 0x07));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    } else {
        return false;
    }
    return buf_append(buf, len, cap, tmp, n);
}

static char *parse_string_raw(JsonParser *p, size_t *out_len) {
    if (p->pos >= p->len || p->src[p->pos] != '"') return NULL;
    p->pos++; /* skip opening quote */

    char *buf = (char *)malloc(32);
    if (!buf) return NULL;
    buf[0] = '\0';
    size_t len = 0, cap = 32;

    while (p->pos < p->len) {
        char c = p->src[p->pos++];
        if (c == '"') {
            if (out_len) *out_len = len;
            return buf;
        }
        if ((unsigned char)c < 0x20) {
            free(buf);
            return NULL;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                free(buf);
                return NULL;
            }
            char esc = p->src[p->pos++];
            char out_c = 0;
            switch (esc) {
                case '"':  out_c = '"'; break;
                case '\\': out_c = '\\'; break;
                case '/':  out_c = '/'; break;
                case 'b':  out_c = '\b'; break;
                case 'f':  out_c = '\f'; break;
                case 'n':  out_c = '\n'; break;
                case 'r':  out_c = '\r'; break;
                case 't':  out_c = '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_hex4(p, &cp)) {
                        free(buf);
                        return NULL;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        /* High surrogate: consume trailing low surrogate if present */
                        if (p->pos + 6 <= p->len && p->src[p->pos] == '\\' && p->src[p->pos + 1] == 'u') {
                            size_t save = p->pos;
                            p->pos += 2;
                            uint32_t lo = 0;
                            if (parse_hex4(p, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            } else {
                                p->pos = save;
                            }
                        }
                    }
                    if (!buf_append_utf8(&buf, &len, &cap, cp)) {
                        free(buf);
                        return NULL;
                    }
                    continue;
                }
                default:
                    free(buf);
                    return NULL;
            }
            if (!buf_append(&buf, &len, &cap, &out_c, 1)) {
                free(buf);
                return NULL;
            }
        } else {
            /* Fast-scan plain span */
            size_t span_start = p->pos - 1;
            while (p->pos < p->len) {
                unsigned char nc = (unsigned char)p->src[p->pos];
                if (nc == '"' || nc == '\\' || nc < 0x20) break;
                p->pos++;
            }
            if (!buf_append(&buf, &len, &cap, p->src + span_start, p->pos - span_start)) {
                free(buf);
                return NULL;
            }
        }
    }

    free(buf);
    return NULL;
}

static AntJsonVal *parse_value(JsonParser *p);

static AntJsonVal *parse_number(JsonParser *p) {
    size_t start = p->pos;
    bool is_float = false;

    if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;
    if (p->pos >= p->len) return NULL;
    if (p->src[p->pos] == '0') {
        p->pos++;
    } else if (p->src[p->pos] >= '1' && p->src[p->pos] <= '9') {
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9') p->pos++;
    } else {
        return NULL;
    }

    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = true;
        p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) return NULL;
        while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
    }
    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = true;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->src[p->pos])) return NULL;
        while (p->pos < p->len && isdigit((unsigned char)p->src[p->pos])) p->pos++;
    }

    size_t nlen = p->pos - start;
    char tmp[128];
    if (nlen == 0 || nlen >= sizeof(tmp)) return NULL;
    memcpy(tmp, p->src + start, nlen);
    tmp[nlen] = '\0';

    AntJsonVal *v = json_alloc(ANT_JSON_NUMBER);
    if (!v) return NULL;

    char *endp = NULL;
    errno = 0;
    v->num_val = strtod(tmp, &endp);
    if (!is_float) {
        errno = 0;
        long long iv = strtoll(tmp, &endp, 10);
        if (errno == 0 && endp && *endp == '\0') {
            v->int_val = (int64_t)iv;
            v->has_int = true;
        }
    }
    return v;
}

static bool arr_push(AntJsonVal *arr, AntJsonVal *item) {
    if (arr->count >= arr->cap) {
        size_t nc = (arr->cap == 0) ? 8 : (arr->cap * 2);
        AntJsonVal **ni = (AntJsonVal **)realloc(arr->items, nc * sizeof(AntJsonVal *));
        if (!ni) return false;
        arr->items = ni;
        arr->cap = nc;
    }
    arr->items[arr->count++] = item;
    return true;
}

static bool obj_push(AntJsonVal *obj, char *key, AntJsonVal *val) {
    if (obj->count >= obj->cap) {
        size_t nc = (obj->cap == 0) ? 8 : (obj->cap * 2);
        char **nk = (char **)realloc(obj->keys, nc * sizeof(char *));
        if (!nk) return false;
        obj->keys = nk;
        AntJsonVal **ni = (AntJsonVal **)realloc(obj->items, nc * sizeof(AntJsonVal *));
        if (!ni) return false;
        obj->items = ni;
        obj->cap = nc;
    }
    obj->keys[obj->count] = key;
    obj->items[obj->count] = val;
    obj->count++;
    return true;
}

static AntJsonVal *parse_array(JsonParser *p) {
    if (p->depth >= ANT_JSON_MAX_DEPTH) return NULL;
    p->depth++;
    p->pos++; /* '[' */

    AntJsonVal *arr = json_alloc(ANT_JSON_ARRAY);
    if (!arr) {
        p->depth--;
        return NULL;
    }

    skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == ']') {
        p->pos++;
        p->depth--;
        return arr;
    }

    for (;;) {
        skip_ws(p);
        AntJsonVal *item = parse_value(p);
        if (!item) {
            ant_json_free(arr);
            p->depth--;
            return NULL;
        }
        if (!arr_push(arr, item)) {
            ant_json_free(item);
            ant_json_free(arr);
            p->depth--;
            return NULL;
        }
        skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->src[p->pos] == ']') {
            p->pos++;
            p->depth--;
            return arr;
        }
        ant_json_free(arr);
        p->depth--;
        return NULL;
    }
}

static AntJsonVal *parse_object(JsonParser *p) {
    if (p->depth >= ANT_JSON_MAX_DEPTH) return NULL;
    p->depth++;
    p->pos++; /* '{' */

    AntJsonVal *obj = json_alloc(ANT_JSON_OBJECT);
    if (!obj) {
        p->depth--;
        return NULL;
    }

    skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == '}') {
        p->pos++;
        p->depth--;
        return obj;
    }

    for (;;) {
        skip_ws(p);
        char *key = parse_string_raw(p, NULL);
        if (!key) {
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }
        skip_ws(p);
        if (p->pos >= p->len || p->src[p->pos] != ':') {
            free(key);
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }
        p->pos++;
        skip_ws(p);
        AntJsonVal *val = parse_value(p);
        if (!val) {
            free(key);
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }
        if (!obj_push(obj, key, val)) {
            free(key);
            ant_json_free(val);
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }
        skip_ws(p);
        if (p->pos < p->len && p->src[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->pos < p->len && p->src[p->pos] == '}') {
            p->pos++;
            p->depth--;
            return obj;
        }
        ant_json_free(obj);
        p->depth--;
        return NULL;
    }
}

static AntJsonVal *parse_value(JsonParser *p) {
    skip_ws(p);
    if (p->pos >= p->len) return NULL;
    char c = p->src[p->pos];
    if (c == '"') {
        size_t slen = 0;
        char *s = parse_string_raw(p, &slen);
        if (!s) return NULL;
        AntJsonVal *v = json_alloc(ANT_JSON_STRING);
        if (!v) {
            free(s);
            return NULL;
        }
        v->str_val = s;
        v->str_len = slen;
        return v;
    }
    if (c == '{') return parse_object(p);
    if (c == '[') return parse_array(p);
    if (c == 't' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "true", 4) == 0) {
        p->pos += 4;
        AntJsonVal *v = json_alloc(ANT_JSON_BOOL);
        if (v) v->bool_val = true;
        return v;
    }
    if (c == 'f' && p->pos + 5 <= p->len && memcmp(p->src + p->pos, "false", 5) == 0) {
        p->pos += 5;
        AntJsonVal *v = json_alloc(ANT_JSON_BOOL);
        if (v) v->bool_val = false;
        return v;
    }
    if (c == 'n' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "null", 4) == 0) {
        p->pos += 4;
        return json_alloc(ANT_JSON_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return parse_number(p);
    }
    return NULL;
}

AntJsonVal *ant_json_parse(const char *src, size_t len) {
    if (!src) return NULL;
    if (len == 0) len = strlen(src);
    /* Skip UTF-8 BOM if present */
    if (len >= 3 && (unsigned char)src[0] == 0xEF &&
        (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) {
        src += 3;
        len -= 3;
    }
    JsonParser p = { .src = src, .len = len, .pos = 0, .depth = 0 };
    AntJsonVal *root = parse_value(&p);
    if (!root) return NULL;
    skip_ws(&p);
    if (p.pos != p.len) {
        ant_json_free(root);
        return NULL;
    }
    return root;
}

const AntJsonVal *ant_json_get(const AntJsonVal *obj, const char *key) {
    if (!obj || obj->type != ANT_JSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->count; i++) {
        if (strcmp(obj->keys[i], key) == 0) {
            return obj->items[i];
        }
    }
    return NULL;
}

const AntJsonVal *ant_json_at(const AntJsonVal *arr, size_t idx) {
    if (!arr || arr->type != ANT_JSON_ARRAY || idx >= arr->count) return NULL;
    return arr->items[idx];
}

const char *ant_json_str(const AntJsonVal *v) {
    if (!v || v->type != ANT_JSON_STRING) return NULL;
    return v->str_val;
}

bool ant_json_str_wide(const AntJsonVal *v, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = L'\0';
    if (!v || v->type != ANT_JSON_STRING || !v->str_val) return false;
    ant_utf8_to_wide(v->str_val, out, cap);
    return true;
}

bool ant_json_num(const AntJsonVal *v, double *out) {
    if (!v || v->type != ANT_JSON_NUMBER || !out) return false;
    if (!isfinite(v->num_val)) return false;
    *out = v->num_val;
    return true;
}

bool ant_json_i64(const AntJsonVal *v, int64_t *out) {
    if (!v || v->type != ANT_JSON_NUMBER || !out) return false;
    if (v->has_int) {
        *out = v->int_val;
        return true;
    }
    if (!isfinite(v->num_val)) return false;
    *out = (int64_t)v->num_val;
    return true;
}

bool ant_json_u64(const AntJsonVal *v, uint64_t *out) {
    if (!v || v->type != ANT_JSON_NUMBER || !out) return false;
    if (v->has_int) {
        if (v->int_val < 0) return false;
        *out = (uint64_t)v->int_val;
        return true;
    }
    if (!isfinite(v->num_val) || v->num_val < 0.0) return false;
    *out = (uint64_t)v->num_val;
    return true;
}

bool ant_json_bool(const AntJsonVal *v, bool *out) {
    if (!v || v->type != ANT_JSON_BOOL || !out) return false;
    *out = v->bool_val;
    return true;
}
