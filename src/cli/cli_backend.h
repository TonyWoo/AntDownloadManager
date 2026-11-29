#ifndef ANT_CLI_BACKEND_H
#define ANT_CLI_BACKEND_H

#include "core/task_manager.h"
#include "core/ipc_pipe.h"
#include "core/rpc_service.h"

#define ANT_EXIT_OK              0
#define ANT_EXIT_ERROR           1
#define ANT_EXIT_INVALID_ARGS    2
#define ANT_EXIT_NOT_FOUND       3
#define ANT_EXIT_IPC_UNAVAILABLE 4
#define ANT_EXIT_DOWNLOAD_FAILED 5

typedef enum {
    ANT_CLI_MODE_AUTO       = 0, /* Try IPC -> auto-launch AntGet.exe --tray -> fallback standalone */
    ANT_CLI_MODE_IPC_ONLY   = 1, /* Strictly IPC (fail if unavailable) */
    ANT_CLI_MODE_STANDALONE = 2  /* Always run in-process AntTaskManager */
} AntCliMode;

typedef struct {
    AntCliMode     requested_mode;
    bool           auto_launch_gui;
    bool           persist_tasks;
    wchar_t        pipe_name[256];
    bool           use_ipc;
    bool           tm_active;
    HANDLE         hLocalMutex;
    AntTaskManager tm;
    char           runtime_mode[32];
} AntCliBackend;

bool ant_cli_backend_open(AntCliBackend *b,
                          AntCliMode mode,
                          bool auto_launch_gui,
                          bool persist_tasks,
                          const wchar_t *pipe_name,
                          char *err_buf,
                          size_t err_cap);

void ant_cli_backend_close(AntCliBackend *b);

/* Execute a unified JSON RPC request against either Named Pipe IPC or local AntTaskManager.
 * Caller must free(*out_resp). */
AntIpcStatus ant_cli_backend_call(AntCliBackend *b,
                                  const char *req_json,
                                  size_t req_len,
                                  DWORD timeout_ms,
                                  char **out_resp,
                                  size_t *out_resp_len);

/* Poll task.get until status reaches completed/error/paused or timeout_sec expires (0 = no timeout).
 * Optionally invokes progress callback while waiting.
 * Returns final parsed response JSON in *out_final_json (caller frees) and sets *out_timed_out. */
bool ant_cli_backend_wait_task(AntCliBackend *b,
                               uint32_t task_id,
                               uint32_t timeout_sec,
                               volatile LONG *cancel_flag,
                               void (*on_tick)(const AntJsonVal *task_obj, void *ctx),
                               void *tick_ctx,
                               char **out_final_json,
                               bool *out_timed_out,
                               bool *out_cancelled);

#endif /* ANT_CLI_BACKEND_H */
