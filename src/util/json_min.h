#ifndef ANT_JSON_MIN_H
#define ANT_JSON_MIN_H

#include "common.h"

typedef enum {
    ANT_JSON_NULL = 0,
    ANT_JSON_BOOL,
    ANT_JSON_NUMBER,
    ANT_JSON_STRING,
    ANT_JSON_ARRAY,
    ANT_JSON_OBJECT
} AntJsonType;

typedef struct AntJsonVal {
    AntJsonType type;
    bool        bool_val;
    double      num_val;
    int64_t     int_val;
    bool        has_int;
    char       *str_val;
    size_t      str_len;

    char              **keys;   /* object only */
    struct AntJsonVal **items;  /* array & object */
    size_t              count;
    size_t              cap;
} AntJsonVal;

AntJsonVal *ant_json_parse(const char *src, size_t len);
void        ant_json_free(AntJsonVal *val);

const AntJsonVal *ant_json_get(const AntJsonVal *obj, const char *key);
const AntJsonVal *ant_json_at(const AntJsonVal *arr, size_t idx);
const char       *ant_json_str(const AntJsonVal *v);
bool              ant_json_str_wide(const AntJsonVal *v, wchar_t *out, size_t cap);
bool              ant_json_num(const AntJsonVal *v, double *out);
bool              ant_json_i64(const AntJsonVal *v, int64_t *out);
bool              ant_json_u64(const AntJsonVal *v, uint64_t *out);
bool              ant_json_bool(const AntJsonVal *v, bool *out);

#endif /* ANT_JSON_MIN_H */
