#ifndef ANT_IPC_PIPE_H
#define ANT_IPC_PIPE_H

#include "common.h"

#define ANT_IPC_MAX_FRAME_BYTES (4U * 1024U * 1024U)
#define ANT_IPC_DEFAULT_TIMEOUT_MS 15000U

typedef enum {
    ANT_IPC_OK              = 0,
    ANT_IPC_ERR_UNAVAILABLE = 1,
    ANT_IPC_ERR_TIMEOUT     = 2,
    ANT_IPC_ERR_IO          = 3,
    ANT_IPC_ERR_PROTOCOL    = 4,
    ANT_IPC_ERR_OOM         = 5
} AntIpcStatus;

/* Handler callback invoked by IPC server for each JSON request frame.
 * Must return a heap-allocated NUL-terminated UTF-8 JSON response string (freed by server). */
typedef char *(*AntIpcRequestHandler)(void *user_ctx, const char *req_json, size_t req_len);

typedef struct AntIpcServer AntIpcServer;

/* Build per-session default pipe path: \\.\pipe\AntGet_IPC_S<SessionId> */
void ant_ipc_default_pipe_name(wchar_t *out, size_t cap);

/* Server lifecycle (Named Pipe with current-user-only DACL + PIPE_REJECT_REMOTE_CLIENTS) */
AntIpcServer *ant_ipc_server_start(const wchar_t *pipe_name,
                                   AntIpcRequestHandler handler,
                                   void *user_ctx);
void ant_ipc_server_stop(AntIpcServer *srv);

/* Client helpers */
bool ant_ipc_probe_server(const wchar_t *pipe_name, DWORD wait_ms);

AntIpcStatus ant_ipc_call(const wchar_t *pipe_name,
                          const char *req_json,
                          size_t req_len,
                          DWORD timeout_ms,
                          char **out_resp_json,
                          size_t *out_resp_len);

#endif /* ANT_IPC_PIPE_H */
