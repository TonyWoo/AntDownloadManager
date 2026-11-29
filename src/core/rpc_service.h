#ifndef ANT_RPC_SERVICE_H
#define ANT_RPC_SERVICE_H

#include "core/task_manager.h"
#include "util/json.h"

/* Standard JSON-RPC 2.0 & AntGet domain error codes */
#define ANT_RPC_OK                    0
#define ANT_RPC_ERR_PARSE             -32700
#define ANT_RPC_ERR_INVALID_REQ       -32600
#define ANT_RPC_ERR_METHOD_NOT_FOUND  -32601
#define ANT_RPC_ERR_INVALID_PARAMS    -32602
#define ANT_RPC_ERR_INTERNAL          -32603
#define ANT_RPC_ERR_NOT_FOUND         -32001
#define ANT_RPC_ERR_MAX_TASKS         -32002
#define ANT_RPC_ERR_UNSUPPORTED_URL   -32003
#define ANT_RPC_ERR_PROBE_FAILED      -32004

/* Machine-readable status/protocol/log-level string helpers */
const char *ant_rpc_task_status_str(AntTaskStatus st);
const char *ant_rpc_seg_state_str(AntSegState st);
const char *ant_rpc_thread_state_str(AntThreadState st);
const char *ant_rpc_log_level_str(AntLogLevel lvl);
const char *ant_rpc_protocol_name(AntProtocolId id);

/* Parse human-readable rate like "500K", "2M", "1048576", "0" into bytes/sec */
bool ant_rpc_parse_speed_limit(const char *text, uint64_t *out_bps);

/* Parse status filter string ("all", "downloading", "paused", "completed", "error") */
bool ant_rpc_parse_category(const char *text, AntCategory *out_cat);

/* JSON serializers for snapshots & stats */
void ant_rpc_write_task_snapshot(AntJsonBuf *jb, const AntTaskSnapshot *s,
                                 bool include_segments, bool include_threads);
void ant_rpc_write_global_stats(AntJsonBuf *jb, const AntGlobalStats *st);

/* Dispatch a JSON request string: {"method":"...", "params":{...}}
 * Returns heap-allocated NUL-terminated UTF-8 JSON response:
 *   {"ok":true,"result":{...}} or {"ok":false,"error":{"code":...,"kind":"...","message":"..."}}
 * Caller must free() the returned string. */
char *ant_rpc_dispatch(AntTaskManager *mgr,
                       const char *req_json,
                       size_t req_len,
                       const char *runtime_mode);

#endif /* ANT_RPC_SERVICE_H */
