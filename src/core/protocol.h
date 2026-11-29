#ifndef ANT_PROTOCOL_H
#define ANT_PROTOCOL_H

#include "common.h"

/* Forward declaration to avoid circular include with task.h */
struct AntTask;

typedef enum {
    ANT_PROTO_UNKNOWN = 0,
    ANT_PROTO_HTTP    = 1,  /* http://, https:// */
    ANT_PROTO_ED2K    = 2,  /* ed2k:// (eDonkey / eMule P2P) */
    ANT_PROTO_BT      = 3,  /* magnet:?, .torrent (reserved for BitTorrent plugin) */
    ANT_PROTO_FTP     = 4,  /* ftp:// (reserved) */
    ANT_PROTO_HLS     = 5,  /* .m3u8 / HLS streaming (VOD + Live) */
    ANT_PROTO_YTDLP   = 6   /* Video platforms via external yt-dlp sidecar */
} AntProtocolId;

/* Capability bitmask advertised by each protocol plugin */
#define ANT_PROTO_CAP_RANGE          (1U << 0) /* Byte-range resume / segmented download */
#define ANT_PROTO_CAP_P2P            (1U << 1) /* Peer-to-peer multi-source swarm */
#define ANT_PROTO_CAP_HASH_VERIFY    (1U << 2) /* Built-in cryptographic hash check (MD4/SHA1/etc.) */
#define ANT_PROTO_CAP_MULTI_FILE     (1U << 3) /* Multi-file payload (e.g. BitTorrent) */
#define ANT_PROTO_CAP_LIVE_RECORD    (1U << 4) /* Supports live stream recording & stop-and-save */
#define ANT_PROTO_CAP_QUALITY_SELECT (1U << 5) /* Supports pre-download quality/format selection */

typedef struct {
    AntProtocolId protocol;
    wchar_t       filename[MAX_PATH];
    uint64_t      known_size;        /* 0 if unknown until server/peer probe */
    uint8_t       content_hash[32];  /* MD4 (16B) for eD2k, SHA1 (20B) / SHA256 (32B) for BT */
    uint8_t       content_hash_len;
} AntUriInfo;

/* Shared engine runtime callbacks provided to every protocol plugin */
typedef struct {
    void (*post_event)(struct AntTask *task, WPARAM evt);
    bool (*save_meta)(struct AntTask *task);
    bool (*check_part_valid)(const struct AntTask *task);
    bool (*preallocate)(const wchar_t *part_path, uint64_t size, wchar_t *err_buf, size_t err_cap);
    bool (*finalize)(struct AntTask *task, wchar_t *err_buf, size_t err_cap);
} AntEngineCallbacks;

/* Polymorphic Protocol Plugin Interface (extensible to HTTP, eD2k, BitTorrent, FTP, ...) */
typedef struct AntProtocolHandler {
    AntProtocolId  id;
    const char    *name;          /* ASCII identifier, e.g. "HTTP", "eD2k", "BitTorrent" */
    const wchar_t *display_name;  /* UI badge/label, e.g. L"HTTP/HTTPS", L"eD2k" */
    uint32_t       capabilities;

    /* Global subsystem lifecycle */
    bool (*global_init)(void);
    void (*global_shutdown)(void);

    /* Pure URI matching & metadata extraction (no network I/O; safe for UI & unit tests) */
    bool (*can_handle_uri)(const wchar_t *uri);
    bool (*extract_uri_info)(const wchar_t *uri, AntUriInfo *out_info);
    bool (*is_clipboard_downloadable)(const wchar_t *uri, const wchar_t *ext_list);

    /* Task execution (runs inside coordinator thread) & instant cancellation */
    void (*run_task)(struct AntTask *task, const AntEngineCallbacks *cb);
    void (*abort_task)(struct AntTask *task);

    /* Optional graceful stop-and-save for live recordings */
    bool (*stop_and_save)(struct AntTask *task);

    /* Optional cleanup of task->proto_ctx when AntTask is destroyed */
    void (*cleanup_task_state)(struct AntTask *task);
} AntProtocolHandler;

/* Global protocol registry */
bool ant_protocol_register(const AntProtocolHandler *handler);
void ant_protocol_register_builtins(void);
bool ant_protocol_init_all(void);
void ant_protocol_shutdown_all(void);

const AntProtocolHandler *ant_protocol_find_by_id(AntProtocolId id);
const AntProtocolHandler *ant_protocol_find_for_uri(const wchar_t *uri);
bool ant_protocol_extract_uri_info(const wchar_t *uri, AntUriInfo *out_info);
bool ant_protocol_is_supported_uri(const wchar_t *uri);
const wchar_t *ant_protocol_display_name(AntProtocolId id);
int ant_protocol_count(void);
const AntProtocolHandler *ant_protocol_get_at(int index);

/* Built-in protocol handlers */
const AntProtocolHandler *ant_proto_http_handler(void);
const AntProtocolHandler *ant_proto_ed2k_handler(void);
const AntProtocolHandler *ant_proto_hls_handler(void);
const AntProtocolHandler *ant_proto_ytdlp_handler(void);

#endif /* ANT_PROTOCOL_H */
