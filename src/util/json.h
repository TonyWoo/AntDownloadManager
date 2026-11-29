#ifndef ANT_JSON_H
#define ANT_JSON_H

#include "common.h"

#define ANT_JSON_MAX_DEPTH 64

typedef enum {
    ANT_JSON_NULL   = 0,
    ANT_JSON_BOOL   = 1,
    ANT_JSON_NUMBER = 2,
    ANT_JSON_STRING = 3,
    ANT_JSON_ARRAY  = 4,
    ANT_JSON_OBJECT = 5
} AntJsonType;

typedef struct AntJsonVal {
    AntJsonType type;
    bool        b;
    double      num;
    int64_t     i64;
    bool        is_int;
    char       *str;
    size_t      str_len;

    struct AntJsonVal **items;
    char              **keys;
    size_t              count;
    size_t              cap;
} AntJsonVal;

typedef struct {
    bool is_obj;
    bool has_item;
    bool expecting_val;
} AntJsonFrame;

typedef struct {
    char        *data;
    size_t       len;
    size_t       cap;
    bool         oom;
    AntJsonFrame stack[ANT_JSON_MAX_DEPTH];
    int          depth;
} AntJsonBuf;

/* ---------------- JSON Writer ---------------- */
void  ant_jb_init(AntJsonBuf *jb, size_t initial_cap);
void  ant_jb_free(AntJsonBuf *jb);
char *ant_jb_detach(AntJsonBuf *jb, size_t *out_len);

void ant_jb_obj_begin(AntJsonBuf *jb);
void ant_jb_obj_end(AntJsonBuf *jb);
void ant_jb_arr_begin(AntJsonBuf *jb);
void ant_jb_arr_end(AntJsonBuf *jb);
void ant_jb_key(AntJsonBuf *jb, const char *key);

void ant_jb_str(AntJsonBuf *jb, const char *utf8);
void ant_jb_str_n(AntJsonBuf *jb, const char *utf8, size_t len);
void ant_jb_wstr(AntJsonBuf *jb, const wchar_t *wide);
void ant_jb_i64(AntJsonBuf *jb, int64_t val);
void ant_jb_u64(AntJsonBuf *jb, uint64_t val);
void ant_jb_dbl(AntJsonBuf *jb, double val);
void ant_jb_bool(AntJsonBuf *jb, bool val);
void ant_jb_null(AntJsonBuf *jb);
void ant_jb_raw(AntJsonBuf *jb, const char *raw_json);
void ant_jb_val(AntJsonBuf *jb, const AntJsonVal *val);

void ant_jb_kv_str(AntJsonBuf *jb, const char *key, const char *utf8);
void ant_jb_kv_wstr(AntJsonBuf *jb, const char *key, const wchar_t *wide);
void ant_jb_kv_i64(AntJsonBuf *jb, const char *key, int64_t val);
void ant_jb_kv_u64(AntJsonBuf *jb, const char *key, uint64_t val);
void ant_jb_kv_dbl(AntJsonBuf *jb, const char *key, double val);
void ant_jb_kv_bool(AntJsonBuf *jb, const char *key, bool val);
void ant_jb_kv_null(AntJsonBuf *jb, const char *key);
void ant_jb_kv_raw(AntJsonBuf *jb, const char *key, const char *raw_json);

/* ---------------- JSON Parser ---------------- */
AntJsonVal       *ant_json_parse(const char *text, size_t len, char *err_buf, size_t err_cap);
void              ant_json_free(AntJsonVal *val);
char             *ant_json_stringify(const AntJsonVal *val, size_t *out_len);

const AntJsonVal *ant_json_obj_get(const AntJsonVal *obj, const char *key);
const char       *ant_json_get_str(const AntJsonVal *obj, const char *key, const char *def_val);
bool              ant_json_get_wstr(const AntJsonVal *obj, const char *key, wchar_t *out, size_t cap);
bool              ant_json_get_i64(const AntJsonVal *obj, const char *key, int64_t *out);
bool              ant_json_get_u64(const AntJsonVal *obj, const char *key, uint64_t *out);
bool              ant_json_get_bool(const AntJsonVal *obj, const char *key, bool *out);

#endif /* ANT_JSON_H */
