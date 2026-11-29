#ifndef ANT_M3U8_PARSER_H
#define ANT_M3U8_PARSER_H

#include "common.h"

#define ANT_HLS_MAX_VARIANTS 32

typedef struct {
    char     uri[ANT_MAX_URL];
    char     audio_uri[ANT_MAX_URL];
    char     label[32];         /* e.g. "1080p", "720p" (short edge) */
    uint32_t width;
    uint32_t height;
    uint32_t short_edge;
    uint64_t bandwidth;         /* bits/sec */
    uint64_t est_bytes;         /* estimated total bytes once duration is known */
    bool     has_separate_audio;
} AntHlsVariant;

typedef struct {
    bool    active;
    bool    is_aes128;
    bool    is_drm;
    char    method[32];
    char    uri[ANT_MAX_URL];
    char    keyformat[128];
    bool    has_iv;
    uint8_t iv[16];
} AntHlsKey;

typedef struct {
    bool     present;
    char     uri[ANT_MAX_URL];
    bool     has_byterange;
    uint64_t range_len;
    uint64_t range_offset;
} AntHlsMap;

typedef struct {
    char      uri[ANT_MAX_URL];
    double    duration;
    uint64_t  seq;
    AntHlsKey key;
    bool      has_byterange;
    uint64_t  range_len;
    uint64_t  range_offset;
} AntHlsSegment;

typedef struct {
    AntHlsVariant variants[ANT_HLS_MAX_VARIANTS];
    int           variant_count;
    bool          has_drm;
    char          drm_info[128];
} AntHlsMaster;

typedef struct {
    AntHlsSegment *segments;
    int            segment_count;
    int            segment_cap;
    AntHlsMap      init_map;
    bool           endlist;
    double         target_duration;
    double         total_duration;
    uint64_t       media_sequence;
    bool           has_drm;
    char           drm_info[128];
} AntHlsMedia;

bool ant_hls_is_master(const char *text);
bool ant_hls_is_drm_key(const char *method, const char *keyformat);
void ant_hls_resolve_url(const char *base_url, const char *rel, char *out, size_t cap);

bool ant_hls_parse_master(const char *text, const char *base_url, AntHlsMaster *out);
bool ant_hls_parse_media(const char *text, const char *base_url, AntHlsMedia *out);
void ant_hls_media_free(AntHlsMedia *media);
void ant_hls_estimate_variant_sizes(AntHlsMaster *master, double duration_secs);

/* Build default big-endian sequence IV for AES-128-CBC when IV attribute is absent */
void ant_hls_seq_to_iv(uint64_t seq, uint8_t out_iv[16]);

/* Windows CNG (bcrypt.dll) AES-128-CBC with PKCS#7 padding */
bool ant_hls_aes128_cbc_decrypt(const uint8_t key[16], const uint8_t iv[16],
                                const uint8_t *in_data, size_t in_len,
                                uint8_t *out_data, size_t *out_len);
bool ant_hls_aes128_cbc_encrypt(const uint8_t key[16], const uint8_t iv[16],
                                const uint8_t *in_data, size_t in_len,
                                uint8_t *out_data, size_t out_cap, size_t *out_len);

#endif /* ANT_M3U8_PARSER_H */
