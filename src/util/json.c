#include "util/json.h"
#include "util/url_parser.h"
#include <errno.h>

/* ============================================================================
 * JSON Writer (AntJsonBuf)
 * ============================================================================ */

static bool jb_reserve(AntJsonBuf *jb, size_t extra) {
    if (!jb || jb->oom) return false;
    size_t need = jb->len + extra + 1;
    if (need <= jb->cap) return true;
    size_t ncap = (jb->cap > 0) ? jb->cap : 256;
    while (ncap < need) {
        if (ncap > (SIZE_MAX / 2)) {
            jb->oom = true;
            return false;
        }
        ncap *= 2;
    }
    char *p = (char *)realloc(jb->data, ncap);
    if (!p) {
        jb->oom = true;
        return false;
    }
    jb->data = p;
    jb->cap = ncap;
    return true;
}

static void jb_append_raw(AntJsonBuf *jb, const char *s, size_t n) {
    if (!s || n == 0 || !jb_reserve(jb, n)) return;
    memcpy(jb->data + jb->len, s, n);
    jb->len += n;
    jb->data[jb->len] = '\0';
}

static void jb_append_ch(AntJsonBuf *jb, char c) {
    if (!jb_reserve(jb, 1)) return;
    jb->data[jb->len++] = c;
    jb->data[jb->len] = '\0';
}

static void jb_before_value(AntJsonBuf *jb) {
    if (jb->depth <= 0) return;
    AntJsonFrame *f = &jb->stack[jb->depth - 1];
    if (f->is_obj) {
        f->expecting_val = false;
        f->has_item = true;
    } else {
        if (f->has_item) jb_append_ch(jb, ',');
        f->has_item = true;
    }
}

static void jb_emit_escaped_str(AntJsonBuf *jb, const char *s, size_t len) {
    jb_append_ch(jb, '"');
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        switch (ch) {
            case '"':  jb_append_raw(jb, "\\\"", 2); break;
            case '\\': jb_append_raw(jb, "\\\\", 2); break;
            case '\b': jb_append_raw(jb, "\\b", 2);  break;
            case '\f': jb_append_raw(jb, "\\f", 2);  break;
            case '\n': jb_append_raw(jb, "\\n", 2);  break;
            case '\r': jb_append_raw(jb, "\\r", 2);  break;
            case '\t': jb_append_raw(jb, "\\t", 2);  break;
            default:
                if (ch < 0x20) {
                    char esc[8];
                    int m = snprintf(esc, sizeof(esc), "\\u%04x", (unsigned int)ch);
                    if (m > 0) jb_append_raw(jb, esc, (size_t)m);
                } else {
                    jb_append_ch(jb, (char)ch);
                }
                break;
        }
    }
    jb_append_ch(jb, '"');
}

void ant_jb_init(AntJsonBuf *jb, size_t initial_cap) {
    if (!jb) return;
    memset(jb, 0, sizeof(*jb));
    if (initial_cap < 64) initial_cap = 256;
    jb->data = (char *)malloc(initial_cap);
    if (!jb->data) {
        jb->oom = true;
        return;
    }
    jb->cap = initial_cap;
    jb->data[0] = '\0';
}

void ant_jb_free(AntJsonBuf *jb) {
    if (!jb) return;
    free(jb->data);
    memset(jb, 0, sizeof(*jb));
}

char *ant_jb_detach(AntJsonBuf *jb, size_t *out_len) {
    if (!jb) return NULL;
    if (jb->oom || !jb->data) {
        ant_jb_free(jb);
        if (out_len) *out_len = 0;
        return NULL;
    }
    char *res = jb->data;
    if (out_len) *out_len = jb->len;
    memset(jb, 0, sizeof(*jb));
    return res;
}

void ant_jb_obj_begin(AntJsonBuf *jb) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    jb_append_ch(jb, '{');
    if (jb->depth < ANT_JSON_MAX_DEPTH) {
        jb->stack[jb->depth].is_obj = true;
        jb->stack[jb->depth].has_item = false;
        jb->stack[jb->depth].expecting_val = false;
        jb->depth++;
    }
}

void ant_jb_obj_end(AntJsonBuf *jb) {
    if (!jb || jb->oom) return;
    if (jb->depth > 0) jb->depth--;
    jb_append_ch(jb, '}');
}

void ant_jb_arr_begin(AntJsonBuf *jb) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    jb_append_ch(jb, '[');
    if (jb->depth < ANT_JSON_MAX_DEPTH) {
        jb->stack[jb->depth].is_obj = false;
        jb->stack[jb->depth].has_item = false;
        jb->stack[jb->depth].expecting_val = false;
        jb->depth++;
    }
}

void ant_jb_arr_end(AntJsonBuf *jb) {
    if (!jb || jb->oom) return;
    if (jb->depth > 0) jb->depth--;
    jb_append_ch(jb, ']');
}

void ant_jb_key(AntJsonBuf *jb, const char *key) {
    if (!jb || jb->oom || !key) return;
    if (jb->depth > 0) {
        AntJsonFrame *f = &jb->stack[jb->depth - 1];
        if (f->has_item) jb_append_ch(jb, ',');
        f->expecting_val = true;
    }
    jb_emit_escaped_str(jb, key, strlen(key));
    jb_append_ch(jb, ':');
}

void ant_jb_str_n(AntJsonBuf *jb, const char *utf8, size_t len) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    if (!utf8) {
        jb_append_raw(jb, "\"\"", 2);
        return;
    }
    jb_emit_escaped_str(jb, utf8, len);
}

void ant_jb_str(AntJsonBuf *jb, const char *utf8) {
    if (!utf8) {
        ant_jb_str_n(jb, "", 0);
        return;
    }
    ant_jb_str_n(jb, utf8, strlen(utf8));
}

void ant_jb_wstr(AntJsonBuf *jb, const wchar_t *wide) {
    if (!jb || jb->oom) return;
    if (!wide || wide[0] == L'\0') {
        ant_jb_str_n(jb, "", 0);
        return;
    }
    int need = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if (need <= 1) {
        ant_jb_str_n(jb, "", 0);
        return;
    }
    char stack_buf[512];
    char *buf = stack_buf;
    if ((size_t)need > sizeof(stack_buf)) {
        buf = (char *)malloc((size_t)need);
        if (!buf) {
            jb->oom = true;
            return;
        }
    }
    int written = WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, need, NULL, NULL);
    if (written > 1) {
        ant_jb_str_n(jb, buf, (size_t)(written - 1));
    } else {
        ant_jb_str_n(jb, "", 0);
    }
    if (buf != stack_buf) free(buf);
}

void ant_jb_i64(AntJsonBuf *jb, int64_t val) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%lld", (long long)val);
    if (n > 0) jb_append_raw(jb, tmp, (size_t)n);
}

void ant_jb_u64(AntJsonBuf *jb, uint64_t val) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    char tmp[32];
    int n = snprintf(tmp, sizeof(tmp), "%llu", (unsigned long long)val);
    if (n > 0) jb_append_raw(jb, tmp, (size_t)n);
}

void ant_jb_dbl(AntJsonBuf *jb, double val) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    /* Guard against NaN / Infinity without requiring libm */
    if (!(val == val) || (val - val != 0.0)) {
        jb_append_ch(jb, '0');
        return;
    }
    char tmp[64];
    int n = snprintf(tmp, sizeof(tmp), "%.15g", val);
    if (n > 0) jb_append_raw(jb, tmp, (size_t)n);
}

void ant_jb_bool(AntJsonBuf *jb, bool val) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    if (val) jb_append_raw(jb, "true", 4);
    else     jb_append_raw(jb, "false", 5);
}

void ant_jb_null(AntJsonBuf *jb) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    jb_append_raw(jb, "null", 4);
}

void ant_jb_raw(AntJsonBuf *jb, const char *raw_json) {
    if (!jb || jb->oom) return;
    jb_before_value(jb);
    if (!raw_json || !raw_json[0]) {
        jb_append_raw(jb, "null", 4);
        return;
    }
    jb_append_raw(jb, raw_json, strlen(raw_json));
}

void ant_jb_val(AntJsonBuf *jb, const AntJsonVal *val) {
    if (!jb || jb->oom) return;
    if (!val) {
        ant_jb_null(jb);
        return;
    }
    switch (val->type) {
        case ANT_JSON_NULL:
            ant_jb_null(jb);
            break;
        case ANT_JSON_BOOL:
            ant_jb_bool(jb, val->b);
            break;
        case ANT_JSON_NUMBER:
            if (val->is_int) ant_jb_i64(jb, val->i64);
            else             ant_jb_dbl(jb, val->num);
            break;
        case ANT_JSON_STRING:
            ant_jb_str_n(jb, val->str ? val->str : "", val->str_len);
            break;
        case ANT_JSON_ARRAY:
            ant_jb_arr_begin(jb);
            for (size_t i = 0; i < val->count; i++) {
                ant_jb_val(jb, val->items[i]);
            }
            ant_jb_arr_end(jb);
            break;
        case ANT_JSON_OBJECT:
            ant_jb_obj_begin(jb);
            for (size_t i = 0; i < val->count; i++) {
                ant_jb_key(jb, val->keys[i]);
                ant_jb_val(jb, val->items[i]);
            }
            ant_jb_obj_end(jb);
            break;
    }
}

void ant_jb_kv_str(AntJsonBuf *jb, const char *key, const char *utf8) {
    ant_jb_key(jb, key);
    ant_jb_str(jb, utf8);
}

void ant_jb_kv_wstr(AntJsonBuf *jb, const char *key, const wchar_t *wide) {
    ant_jb_key(jb, key);
    ant_jb_wstr(jb, wide);
}

void ant_jb_kv_i64(AntJsonBuf *jb, const char *key, int64_t val) {
    ant_jb_key(jb, key);
    ant_jb_i64(jb, val);
}

void ant_jb_kv_u64(AntJsonBuf *jb, const char *key, uint64_t val) {
    ant_jb_key(jb, key);
    ant_jb_u64(jb, val);
}

void ant_jb_kv_dbl(AntJsonBuf *jb, const char *key, double val) {
    ant_jb_key(jb, key);
    ant_jb_dbl(jb, val);
}

void ant_jb_kv_bool(AntJsonBuf *jb, const char *key, bool val) {
    ant_jb_key(jb, key);
    ant_jb_bool(jb, val);
}

void ant_jb_kv_null(AntJsonBuf *jb, const char *key) {
    ant_jb_key(jb, key);
    ant_jb_null(jb);
}

void ant_jb_kv_raw(AntJsonBuf *jb, const char *key, const char *raw_json) {
    ant_jb_key(jb, key);
    ant_jb_raw(jb, raw_json);
}

/* ============================================================================
 * JSON Parser (AntJsonVal)
 * ============================================================================ */

typedef struct {
    const char *src;
    size_t      len;
    size_t      pos;
    int         depth;
    char       *err_buf;
    size_t      err_cap;
} JsonParser;

static void jp_set_err(JsonParser *p, const char *msg) {
    if (p->err_buf && p->err_cap > 0 && p->err_buf[0] == '\0') {
        snprintf(p->err_buf, p->err_cap, "%s at offset %llu", msg, (unsigned long long)p->pos);
    }
}

static void jp_skip_ws(JsonParser *p) {
    while (p->pos < p->len) {
        char c = p->src[p->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            p->pos++;
        } else {
            break;
        }
    }
}

static int jp_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool jp_parse_hex4(JsonParser *p, uint32_t *out) {
    if (p->pos + 4 > p->len) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int d = jp_hex_digit(p->src[p->pos + (size_t)i]);
        if (d < 0) return false;
        v = (v << 4) | (uint32_t)d;
    }
    p->pos += 4;
    *out = v;
    return true;
}

static bool jp_append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else if (cp <= 0x10FFFF) {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    } else {
        return false;
    }
    if (*len + n + 1 > *cap) {
        size_t ncap = (*cap > 0) ? (*cap * 2) : 64;
        while (ncap < *len + n + 1) ncap *= 2;
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb) return false;
        *buf = nb;
        *cap = ncap;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    (*buf)[*len] = '\0';
    return true;
}

static bool jp_parse_raw_string(JsonParser *p, char **out_str, size_t *out_len) {
    if (p->pos >= p->len || p->src[p->pos] != '"') {
        jp_set_err(p, "expected '\"'");
        return false;
    }
    p->pos++; /* skip opening quote */

    size_t cap = 64, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        jp_set_err(p, "out of memory");
        return false;
    }
    buf[0] = '\0';

    while (p->pos < p->len) {
        unsigned char c = (unsigned char)p->src[p->pos++];
        if (c == '"') {
            *out_str = buf;
            if (out_len) *out_len = len;
            return true;
        }
        if (c < 0x20) {
            free(buf);
            jp_set_err(p, "unescaped control character in string");
            return false;
        }
        if (c == '\\') {
            if (p->pos >= p->len) {
                free(buf);
                jp_set_err(p, "unterminated escape sequence");
                return false;
            }
            char esc = p->src[p->pos++];
            char out_c = 0;
            switch (esc) {
                case '"':  out_c = '"';  break;
                case '\\': out_c = '\\'; break;
                case '/':  out_c = '/';  break;
                case 'b':  out_c = '\b'; break;
                case 'f':  out_c = '\f'; break;
                case 'n':  out_c = '\n'; break;
                case 'r':  out_c = '\r'; break;
                case 't':  out_c = '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!jp_parse_hex4(p, &cp)) {
                        free(buf);
                        jp_set_err(p, "invalid \\uXXXX escape");
                        return false;
                    }
                    /* Handle UTF-16 surrogate pair */
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (p->pos + 2 <= p->len && p->src[p->pos] == '\\' && p->src[p->pos + 1] == 'u') {
                            p->pos += 2;
                            uint32_t low = 0;
                            if (!jp_parse_hex4(p, &low) || low < 0xDC00 || low > 0xDFFF) {
                                free(buf);
                                jp_set_err(p, "invalid UTF-16 low surrogate");
                                return false;
                            }
                            cp = 0x10000U + (((cp - 0xD800U) << 10) | (low - 0xDC00U));
                        } else {
                            free(buf);
                            jp_set_err(p, "unpaired UTF-16 high surrogate");
                            return false;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        free(buf);
                        jp_set_err(p, "unexpected UTF-16 low surrogate");
                        return false;
                    }
                    if (!jp_append_utf8(&buf, &len, &cap, cp)) {
                        free(buf);
                        jp_set_err(p, "out of memory");
                        return false;
                    }
                    continue;
                }
                default:
                    free(buf);
                    jp_set_err(p, "invalid escape character");
                    return false;
            }
            if (len + 2 > cap) {
                cap *= 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb) {
                    free(buf);
                    jp_set_err(p, "out of memory");
                    return false;
                }
                buf = nb;
            }
            buf[len++] = out_c;
            buf[len] = '\0';
        } else {
            if (len + 2 > cap) {
                cap *= 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb) {
                    free(buf);
                    jp_set_err(p, "out of memory");
                    return false;
                }
                buf = nb;
            }
            buf[len++] = (char)c;
            buf[len] = '\0';
        }
    }

    free(buf);
    jp_set_err(p, "unterminated string");
    return false;
}

static AntJsonVal *jp_parse_value(JsonParser *p);

static AntJsonVal *jp_parse_array(JsonParser *p) {
    if (p->depth >= ANT_JSON_MAX_DEPTH) {
        jp_set_err(p, "maximum nesting depth exceeded");
        return NULL;
    }
    p->depth++;
    p->pos++; /* skip '[' */

    AntJsonVal *arr = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
    if (!arr) {
        p->depth--;
        jp_set_err(p, "out of memory");
        return NULL;
    }
    arr->type = ANT_JSON_ARRAY;

    jp_skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == ']') {
        p->pos++;
        p->depth--;
        return arr;
    }

    for (;;) {
        jp_skip_ws(p);
        AntJsonVal *elem = jp_parse_value(p);
        if (!elem) {
            ant_json_free(arr);
            p->depth--;
            return NULL;
        }
        if (arr->count >= arr->cap) {
            size_t ncap = (arr->cap > 0) ? (arr->cap * 2) : 8;
            AntJsonVal **ni = (AntJsonVal **)realloc(arr->items, sizeof(AntJsonVal *) * ncap);
            if (!ni) {
                ant_json_free(elem);
                ant_json_free(arr);
                p->depth--;
                jp_set_err(p, "out of memory");
                return NULL;
            }
            arr->items = ni;
            arr->cap = ncap;
        }
        arr->items[arr->count++] = elem;

        jp_skip_ws(p);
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
        jp_set_err(p, "expected ',' or ']' in array");
        return NULL;
    }
}

static AntJsonVal *jp_parse_object(JsonParser *p) {
    if (p->depth >= ANT_JSON_MAX_DEPTH) {
        jp_set_err(p, "maximum nesting depth exceeded");
        return NULL;
    }
    p->depth++;
    p->pos++; /* skip '{' */

    AntJsonVal *obj = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
    if (!obj) {
        p->depth--;
        jp_set_err(p, "out of memory");
        return NULL;
    }
    obj->type = ANT_JSON_OBJECT;

    jp_skip_ws(p);
    if (p->pos < p->len && p->src[p->pos] == '}') {
        p->pos++;
        p->depth--;
        return obj;
    }

    for (;;) {
        jp_skip_ws(p);
        char *key = NULL;
        if (!jp_parse_raw_string(p, &key, NULL)) {
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }

        jp_skip_ws(p);
        if (p->pos >= p->len || p->src[p->pos] != ':') {
            free(key);
            ant_json_free(obj);
            p->depth--;
            jp_set_err(p, "expected ':' after object key");
            return NULL;
        }
        p->pos++; /* skip ':' */

        jp_skip_ws(p);
        AntJsonVal *val = jp_parse_value(p);
        if (!val) {
            free(key);
            ant_json_free(obj);
            p->depth--;
            return NULL;
        }

        /* Replace duplicate key if present, else append */
        bool replaced = false;
        for (size_t i = 0; i < obj->count; i++) {
            if (strcmp(obj->keys[i], key) == 0) {
                ant_json_free(obj->items[i]);
                obj->items[i] = val;
                free(key);
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            if (obj->count >= obj->cap) {
                size_t ncap = (obj->cap > 0) ? (obj->cap * 2) : 8;
                char **nk = (char **)realloc(obj->keys, sizeof(char *) * ncap);
                if (!nk) {
                    free(key);
                    ant_json_free(val);
                    ant_json_free(obj);
                    p->depth--;
                    jp_set_err(p, "out of memory");
                    return NULL;
                }
                obj->keys = nk;
                AntJsonVal **nv = (AntJsonVal **)realloc(obj->items, sizeof(AntJsonVal *) * ncap);
                if (!nv) {
                    free(key);
                    ant_json_free(val);
                    ant_json_free(obj);
                    p->depth--;
                    jp_set_err(p, "out of memory");
                    return NULL;
                }
                obj->items = nv;
                obj->cap = ncap;
            }
            obj->keys[obj->count] = key;
            obj->items[obj->count] = val;
            obj->count++;
        }

        jp_skip_ws(p);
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
        jp_set_err(p, "expected ',' or '}' in object");
        return NULL;
    }
}

static AntJsonVal *jp_parse_number(JsonParser *p) {
    size_t start = p->pos;
    bool is_float = false;

    if (p->pos < p->len && p->src[p->pos] == '-') p->pos++;
    if (p->pos >= p->len) {
        jp_set_err(p, "invalid number");
        return NULL;
    }
    if (p->src[p->pos] == '0') {
        p->pos++;
    } else if (p->src[p->pos] >= '1' && p->src[p->pos] <= '9') {
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9') p->pos++;
    } else {
        jp_set_err(p, "invalid number");
        return NULL;
    }

    if (p->pos < p->len && p->src[p->pos] == '.') {
        is_float = true;
        p->pos++;
        if (p->pos >= p->len || p->src[p->pos] < '0' || p->src[p->pos] > '9') {
            jp_set_err(p, "invalid fraction in number");
            return NULL;
        }
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9') p->pos++;
    }

    if (p->pos < p->len && (p->src[p->pos] == 'e' || p->src[p->pos] == 'E')) {
        is_float = true;
        p->pos++;
        if (p->pos < p->len && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || p->src[p->pos] < '0' || p->src[p->pos] > '9') {
            jp_set_err(p, "invalid exponent in number");
            return NULL;
        }
        while (p->pos < p->len && p->src[p->pos] >= '0' && p->src[p->pos] <= '9') p->pos++;
    }

    size_t nlen = p->pos - start;
    char tmp[128];
    if (nlen >= sizeof(tmp)) {
        jp_set_err(p, "number token too long");
        return NULL;
    }
    memcpy(tmp, p->src + start, nlen);
    tmp[nlen] = '\0';

    AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
    if (!v) {
        jp_set_err(p, "out of memory");
        return NULL;
    }
    v->type = ANT_JSON_NUMBER;

    errno = 0;
    v->num = strtod(tmp, NULL);
    if (!is_float) {
        errno = 0;
        char *endp = NULL;
        long long iv = strtoll(tmp, &endp, 10);
        if (errno == 0 && endp && *endp == '\0') {
            v->i64 = (int64_t)iv;
            v->is_int = true;
        }
    }
    return v;
}

static AntJsonVal *jp_parse_value(JsonParser *p) {
    jp_skip_ws(p);
    if (p->pos >= p->len) {
        jp_set_err(p, "unexpected end of JSON");
        return NULL;
    }

    char c = p->src[p->pos];
    if (c == '{') return jp_parse_object(p);
    if (c == '[') return jp_parse_array(p);
    if (c == '"') {
        char *s = NULL;
        size_t slen = 0;
        if (!jp_parse_raw_string(p, &s, &slen)) return NULL;
        AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
        if (!v) {
            free(s);
            jp_set_err(p, "out of memory");
            return NULL;
        }
        v->type = ANT_JSON_STRING;
        v->str = s;
        v->str_len = slen;
        return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        return jp_parse_number(p);
    }
    if (c == 't' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "true", 4) == 0) {
        p->pos += 4;
        AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
        if (!v) { jp_set_err(p, "out of memory"); return NULL; }
        v->type = ANT_JSON_BOOL;
        v->b = true;
        return v;
    }
    if (c == 'f' && p->pos + 5 <= p->len && memcmp(p->src + p->pos, "false", 5) == 0) {
        p->pos += 5;
        AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
        if (!v) { jp_set_err(p, "out of memory"); return NULL; }
        v->type = ANT_JSON_BOOL;
        v->b = false;
        return v;
    }
    if (c == 'n' && p->pos + 4 <= p->len && memcmp(p->src + p->pos, "null", 4) == 0) {
        p->pos += 4;
        AntJsonVal *v = (AntJsonVal *)calloc(1, sizeof(AntJsonVal));
        if (!v) { jp_set_err(p, "out of memory"); return NULL; }
        v->type = ANT_JSON_NULL;
        return v;
    }

    jp_set_err(p, "unexpected token");
    return NULL;
}

AntJsonVal *ant_json_parse(const char *text, size_t len, char *err_buf, size_t err_cap) {
    if (err_buf && err_cap > 0) err_buf[0] = '\0';
    if (!text) {
        if (err_buf && err_cap > 0) ant_strcpy(err_buf, err_cap, "null input");
        return NULL;
    }
    if (len == 0) len = strlen(text);

    /* Skip optional UTF-8 BOM */
    if (len >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
        len -= 3;
    }

    JsonParser p;
    memset(&p, 0, sizeof(p));
    p.src = text;
    p.len = len;
    p.err_buf = err_buf;
    p.err_cap = err_cap;

    AntJsonVal *root = jp_parse_value(&p);
    if (!root) return NULL;

    jp_skip_ws(&p);
    if (p.pos != p.len) {
        jp_set_err(&p, "trailing characters after JSON value");
        ant_json_free(root);
        return NULL;
    }
    return root;
}

void ant_json_free(AntJsonVal *val) {
    if (!val) return;
    if (val->type == ANT_JSON_STRING) {
        free(val->str);
    } else if (val->type == ANT_JSON_ARRAY) {
        for (size_t i = 0; i < val->count; i++) {
            ant_json_free(val->items[i]);
        }
        free(val->items);
    } else if (val->type == ANT_JSON_OBJECT) {
        for (size_t i = 0; i < val->count; i++) {
            free(val->keys[i]);
            ant_json_free(val->items[i]);
        }
        free(val->keys);
        free(val->items);
    }
    free(val);
}

char *ant_json_stringify(const AntJsonVal *val, size_t *out_len) {
    AntJsonBuf jb;
    ant_jb_init(&jb, 128);
    ant_jb_val(&jb, val);
    return ant_jb_detach(&jb, out_len);
}

const AntJsonVal *ant_json_obj_get(const AntJsonVal *obj, const char *key) {
    if (!obj || obj->type != ANT_JSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->count; i++) {
        if (strcmp(obj->keys[i], key) == 0) return obj->items[i];
    }
    return NULL;
}

const char *ant_json_get_str(const AntJsonVal *obj, const char *key, const char *def_val) {
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (v && v->type == ANT_JSON_STRING && v->str) return v->str;
    return def_val;
}

bool ant_json_get_wstr(const AntJsonVal *obj, const char *key, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return false;
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (!v || v->type != ANT_JSON_STRING || !v->str) return false;
    ant_utf8_to_wide(v->str, out, cap);
    return true;
}

bool ant_json_get_i64(const AntJsonVal *obj, const char *key, int64_t *out) {
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (!v || v->type != ANT_JSON_NUMBER) return false;
    if (out) *out = v->is_int ? v->i64 : (int64_t)v->num;
    return true;
}

bool ant_json_get_u64(const AntJsonVal *obj, const char *key, uint64_t *out) {
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (!v || v->type != ANT_JSON_NUMBER) return false;
    if (v->is_int) {
        if (v->i64 < 0) return false;
        if (out) *out = (uint64_t)v->i64;
        return true;
    }
    if (v->num < 0.0) return false;
    if (out) *out = (uint64_t)v->num;
    return true;
}

bool ant_json_get_bool(const AntJsonVal *obj, const char *key, bool *out) {
    const AntJsonVal *v = ant_json_obj_get(obj, key);
    if (!v || v->type != ANT_JSON_BOOL) return false;
    if (out) *out = v->b;
    return true;
}
