#ifndef ANT_PROTO_YTDLP_H
#define ANT_PROTO_YTDLP_H

#include "core/protocol.h"

typedef struct {
    bool     has_downloaded;
    uint64_t downloaded_bytes;
    bool     has_total;
    uint64_t total_bytes;
    bool     has_speed;
    double   speed_bps;
    bool     has_eta;
    uint64_t eta_secs;
} AntYtdlpProgress;

/* Pure helpers exposed for unit tests */
bool ant_ytdlp_parse_progress_line(const char *line, AntYtdlpProgress *out);
bool ant_ytdlp_parse_final_path_line(const char *line, wchar_t *out_path, size_t cap);
void ant_ytdlp_strip_media_ext(const wchar_t *filename, wchar_t *out_stem, size_t cap);
void ant_ytdlp_escape_output_template(const wchar_t *stem, wchar_t *out, size_t cap);

#endif /* ANT_PROTO_YTDLP_H */
