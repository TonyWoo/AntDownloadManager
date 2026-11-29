#ifndef ANT_TASK_H
#define ANT_TASK_H

#include "common.h"
#include "core/protocol.h"
#include "core/speed_meter.h"
#include "util/ring_log.h"

typedef enum {
    TASK_QUEUED      = 0,
    TASK_PROBING     = 1,
    TASK_DOWNLOADING = 2,
    TASK_PAUSING     = 3,
    TASK_PAUSED      = 4,
    TASK_COMPLETED   = 5,
    TASK_ERROR       = 6,
    TASK_RECORDING   = 7
} AntTaskStatus;

typedef enum {
    SEG_PENDING = 0,
    SEG_ACTIVE  = 1,
    SEG_DONE    = 2,
    SEG_ERROR   = 3
} AntSegState;

typedef enum {
    THR_IDLE        = 0,
    THR_CONNECTING  = 1,
    THR_DOWNLOADING = 2,
    THR_RETRY_WAIT  = 3,
    THR_PAUSED      = 4,
    THR_DONE        = 5,
    THR_ERROR       = 6
} AntThreadState;

typedef struct {
    uint32_t id;
    uint64_t start_offset;
    uint64_t current_offset;
    uint64_t end_offset;      /* inclusive; for unknown size set to UINT64_MAX */
    AntSegState state;
    int32_t owner_thread;     /* 0..15 or -1 */
} AntSegment;

typedef struct {
    int index;
    HANDLE hThread;
    HINTERNET hRequest;       /* guarded by task->lock for instant abort */
    int active_seg_idx;
    uint64_t seg_start;
    uint64_t seg_current;
    uint64_t seg_end;
    uint64_t total_bytes;     /* cumulative bytes transferred by this thread */
    AntSpeedMeter speed;
    AntThreadState state;
    int retry_count;
    int segments_completed;
    wchar_t status_text[96];
} AntThreadRuntime;

typedef struct AntTask {
    uint32_t id;
    AntProtocolId protocol;
    wchar_t url[ANT_MAX_URL];
    wchar_t final_url[ANT_MAX_URL];
    wchar_t save_dir[MAX_PATH];
    wchar_t filename[MAX_PATH];
    wchar_t full_path[MAX_PATH];
    wchar_t part_path[MAX_PATH];
    wchar_t meta_path[MAX_PATH];
    bool custom_filename;

    char etag[128];
    char last_modified[64];
    uint8_t content_hash[32];    /* Protocol-agnostic digest (MD4=16B, SHA1=20B, SHA256=32B) */
    uint8_t content_hash_len;

    uint64_t total_size;
    bool supports_range;
    bool probed;
    int configured_threads;
    int active_threads;
    uint64_t speed_limit_bps; /* 0 = unlimited */

    AntTaskStatus status;
    wchar_t error_msg[256];

    /* Media / HLS / yt-dlp / Live recording options & runtime stats */
    wchar_t  format_selector[128];     /* yt-dlp -f selector (empty = auto best) */
    bool     audio_only;
    wchar_t  hls_variant_url[ANT_MAX_URL]; /* Selected HLS media playlist URL */
    wchar_t  hls_audio_url[ANT_MAX_URL];   /* Optional separate HLS audio playlist URL */
    uint32_t playlist_item;            /* 1-based playlist item index (0 = none) */
    bool     is_live;                  /* True when recording a live stream */
    uint32_t record_max_secs;          /* 0 = unlimited, >0 = auto stop-and-save */
    uint64_t recorded_secs;            /* Live elapsed recording seconds */
    uint64_t recorded_bytes;           /* Live recorded bytes (when total_size==0) */
    wchar_t  info_json_path[MAX_PATH]; /* Optional cached yt-dlp info.json */

    volatile LONG cancel_flag;
    volatile LONG stop_save_flag;      /* Set by stop-and-save for live recordings */
    CRITICAL_SECTION lock;
    HANDLE hControlThread;
    HINTERNET hProbeRequest;  /* guarded by task->lock (HTTP plugin) */
    void *proto_ctx;          /* private runtime state owned by protocol plugin */

    AntSegment segments[ANT_MAX_SEGMENTS];
    int segment_count;

    AntThreadRuntime threads[ANT_MAX_THREADS];
    AntSpeedMeter total_speed;
    AntRingLog log;

    uint64_t created_time;
    HWND notify_hwnd;
} AntTask;

/* Lock-free plain snapshot used by UI rendering */
typedef struct {
    int index;
    int active_seg_idx;
    uint64_t seg_start;
    uint64_t seg_current;
    uint64_t seg_end;
    uint64_t total_bytes;
    double speed_bps;
    AntThreadState state;
    int retry_count;
    int segments_completed;
    wchar_t status_text[96];
} AntThreadSnapshot;

typedef struct {
    uint32_t id;
    AntProtocolId protocol;
    wchar_t url[ANT_MAX_URL];
    wchar_t save_dir[MAX_PATH];
    wchar_t filename[MAX_PATH];
    wchar_t full_path[MAX_PATH];
    wchar_t error_msg[256];

    uint64_t total_size;
    uint64_t downloaded_bytes;
    bool supports_range;
    int configured_threads;
    int active_threads;
    uint64_t speed_limit_bps;

    AntTaskStatus status;
    bool is_live;
    uint32_t record_max_secs;
    uint64_t recorded_secs;
    double total_speed_bps;
    double peak_speed_bps;
    uint64_t eta_seconds;

    AntSegment segments[ANT_MAX_SEGMENTS];
    int segment_count;

    AntThreadSnapshot threads[ANT_MAX_THREADS];
    double speed_history[ANT_SPEED_HISTORY];
    int speed_history_count;
} AntTaskSnapshot;

AntTask *ant_task_create(uint32_t id, const wchar_t *url, const wchar_t *save_dir,
                         const wchar_t *filename, int threads, uint64_t speed_limit_bps,
                         HWND notify_hwnd);
void ant_task_destroy(AntTask *task);
void ant_task_rebuild_paths(AntTask *task);
uint64_t ant_task_calc_downloaded_locked(const AntTask *task);
void ant_task_capture_snapshot(AntTask *task, AntTaskSnapshot *out);
const wchar_t *ant_task_status_text(AntTaskStatus st);
const wchar_t *ant_thread_state_text(AntThreadState st);

#endif /* ANT_TASK_H */
