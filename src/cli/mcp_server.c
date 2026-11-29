#include "cli/mcp_server.h"
#include <fcntl.h>
#include <io.h>

#define MCP_MAX_LINE_BYTES (2U * 1024U * 1024U)

/* ============================================================================
 * Stdio JSON-RPC 2.0 Framing Helpers (UTF-8, newline-delimited, binary mode)
 * ============================================================================ */

static bool read_stdin_line(char **out_line, size_t *out_len) {
    *out_line = NULL;
    if (out_len) *out_len = 0;

    size_t cap = 4096;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return false;

    for (;;) {
        int ch = fgetc(stdin);
        if (ch == EOF) {
            if (len == 0) {
                free(buf);
                return false;
            }
            break;
        }
        if (ch == '\n') break;
        if (len + 2 >= cap) {
            if (cap >= MCP_MAX_LINE_BYTES) {
                while ((ch = fgetc(stdin)) != EOF && ch != '\n') {}
                free(buf);
                return false;
            }
            size_t ncap = cap * 2;
            if (ncap > MCP_MAX_LINE_BYTES) ncap = MCP_MAX_LINE_BYTES;
            char *nb = (char *)realloc(buf, ncap);
            if (!nb) {
                free(buf);
                return false;
            }
            buf = nb;
            cap = ncap;
        }
        buf[len++] = (char)ch;
    }

    while (len > 0 && buf[len - 1] == '\r') len--;
    buf[len] = '\0';
    *out_line = buf;
    if (out_len) *out_len = len;
    return true;
}

static void write_stdout_line(const char *json, size_t len) {
    if (!json || len == 0) return;
    fwrite(json, 1, len, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

static char *build_jsonrpc_result(const AntJsonVal *id_val, const char *result_raw_json) {
    AntJsonBuf jb;
    ant_jb_init(&jb, 512);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "jsonrpc", "2.0");
    ant_jb_key(&jb, "id");
    ant_jb_val(&jb, id_val);
    ant_jb_kv_raw(&jb, "result", result_raw_json ? result_raw_json : "{}");
    ant_jb_obj_end(&jb);
    return ant_jb_detach(&jb, NULL);
}

static char *build_jsonrpc_error(const AntJsonVal *id_val, int code, const char *message) {
    AntJsonBuf jb;
    ant_jb_init(&jb, 256);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "jsonrpc", "2.0");
    ant_jb_key(&jb, "id");
    ant_jb_val(&jb, id_val);
    ant_jb_key(&jb, "error");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_i64(&jb, "code", code);
    ant_jb_kv_str(&jb, "message", message ? message : "Internal error");
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    return ant_jb_detach(&jb, NULL);
}

static char *build_tool_result(const AntJsonVal *id_val, const char *text_payload, bool is_error) {
    AntJsonBuf rb;
    ant_jb_init(&rb, 512);
    ant_jb_obj_begin(&rb);
    ant_jb_key(&rb, "content");
    ant_jb_arr_begin(&rb);
    ant_jb_obj_begin(&rb);
    ant_jb_kv_str(&rb, "type", "text");
    ant_jb_kv_str(&rb, "text", text_payload ? text_payload : "");
    ant_jb_obj_end(&rb);
    ant_jb_arr_end(&rb);
    ant_jb_kv_bool(&rb, "isError", is_error);
    ant_jb_obj_end(&rb);

    char *res_raw = ant_jb_detach(&rb, NULL);
    char *out = res_raw ? build_jsonrpc_result(id_val, res_raw) : NULL;
    free(res_raw);
    return out;
}

/* ============================================================================
 * Resilient Backend Call Wrapper (auto-reconnects if GUI restarted/closed)
 * ============================================================================ */

typedef struct {
    AntCliBackend *backend;
    AntCliMode     mode;
    bool           auto_launch_gui;
    wchar_t        pipe_name[256];
    volatile LONG *cancel_flag;
} McpCtx;

static AntIpcStatus mcp_backend_call(McpCtx *ctx, const char *req_json, DWORD timeout_ms,
                                     char **out_resp, size_t *out_len) {
    AntIpcStatus st = ant_cli_backend_call(ctx->backend, req_json, 0, timeout_ms, out_resp, out_len);
    if (st == ANT_IPC_ERR_UNAVAILABLE && ctx->backend->use_ipc && ctx->mode == ANT_CLI_MODE_AUTO) {
        ant_cli_backend_close(ctx->backend);
        char err[128] = {0};
        if (ant_cli_backend_open(ctx->backend, ctx->mode, ctx->auto_launch_gui, true,
                                 ctx->pipe_name, err, sizeof(err))) {
            st = ant_cli_backend_call(ctx->backend, req_json, 0, timeout_ms, out_resp, out_len);
        }
    }
    return st;
}

static char *forward_rpc_as_tool(McpCtx *ctx, const AntJsonVal *id_val, const char *req_json, DWORD timeout_ms) {
    char *resp = NULL;
    size_t rlen = 0;
    AntIpcStatus st = mcp_backend_call(ctx, req_json, timeout_ms, &resp, &rlen);
    if (st != ANT_IPC_OK || !resp) {
        free(resp);
        return build_tool_result(id_val,
                                 st == ANT_IPC_ERR_TIMEOUT
                                     ? "{\"error\":\"IPC request timed out\"}"
                                     : "{\"error\":\"AntGet backend unavailable\"}",
                                 true);
    }

    AntJsonVal *parsed = ant_json_parse(resp, rlen, NULL, 0);
    if (!parsed) {
        free(resp);
        return build_tool_result(id_val, "{\"error\":\"Invalid JSON response from engine\"}", true);
    }

    bool ok = false;
    ant_json_get_bool(parsed, "ok", &ok);
    char *out = NULL;
    if (ok) {
        char *res_txt = ant_json_stringify(ant_json_obj_get(parsed, "result"), NULL);
        out = build_tool_result(id_val, res_txt ? res_txt : "{}", false);
        free(res_txt);
    } else {
        char *err_txt = ant_json_stringify(ant_json_obj_get(parsed, "error"), NULL);
        out = build_tool_result(id_val, err_txt ? err_txt : "{\"message\":\"Operation failed\"}", true);
        free(err_txt);
    }

    ant_json_free(parsed);
    free(resp);
    return out;
}

/* ============================================================================
 * MCP Tool Catalog (tools/list)
 * ============================================================================ */

static const char *const g_tools_list_json =
"{\"tools\":["
  "{\"name\":\"antget_probe_url\","
   "\"description\":\"Inspect a download URL without downloading it. Detects protocol (HTTP/HTTPS or eD2k), resolved filename, byte size, HTTP Range support, ETag, and eD2k MD4 hash.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"url\":{\"type\":\"string\",\"description\":\"HTTP, HTTPS, or ed2k://|file|... URL to probe.\"}"
   "},\"required\":[\"url\"]},"
   "\"annotations\":{\"readOnlyHint\":true,\"openWorldHint\":true}},"

  "{\"name\":\"antget_add_download\","
   "\"description\":\"Add a multi-threaded download task (HTTP/HTTPS or eD2k) to AntGet. Set wait=true to block until the download finishes and directly receive the final local file path.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"url\":{\"type\":\"string\",\"description\":\"Download URL (http://, https://, or ed2k://|file|...).\"},"
     "\"save_dir\":{\"type\":\"string\",\"description\":\"Destination directory path. Defaults to AntGet's configured download folder.\"},"
     "\"filename\":{\"type\":\"string\",\"description\":\"Optional custom filename (sanitized against path traversal).\"},"
     "\"threads\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":16,\"description\":\"Concurrent worker threads (1-16).\"},"
     "\"speed_limit_bps\":{\"type\":\"integer\",\"minimum\":0,\"description\":\"Optional per-task speed limit in bytes/sec (0 = unlimited).\"},"
     "\"auto_start\":{\"type\":\"boolean\",\"default\":true,\"description\":\"Start downloading immediately (default true).\"},"
     "\"wait\":{\"type\":\"boolean\",\"default\":false,\"description\":\"Wait until the task completes or fails before returning (default false).\"},"
     "\"timeout_sec\":{\"type\":\"integer\",\"minimum\":1,\"default\":300,\"description\":\"Wait timeout in seconds when wait=true (default 300).\"}"
   "},\"required\":[\"url\"]},"
   "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":false,\"openWorldHint\":true}},"

  "{\"name\":\"antget_list_tasks\","
   "\"description\":\"List download tasks in AntGet along with global speed and status summary counts.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"status\":{\"type\":\"string\",\"enum\":[\"all\",\"downloading\",\"paused\",\"completed\",\"error\"],\"default\":\"all\",\"description\":\"Filter tasks by status category.\"}"
   "}},"
   "\"annotations\":{\"readOnlyHint\":true}},"

  "{\"name\":\"antget_get_task\","
   "\"description\":\"Get full snapshot of a single download task by ID, optionally including segment byte ranges and per-thread status.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"task_id\":{\"type\":\"integer\",\"minimum\":1,\"description\":\"Task ID.\"},"
     "\"include_segments\":{\"type\":\"boolean\",\"default\":false,\"description\":\"Include segment offset/state array.\"},"
     "\"include_threads\":{\"type\":\"boolean\",\"default\":false,\"description\":\"Include per-thread speed/state array.\"}"
   "},\"required\":[\"task_id\"]},"
   "\"annotations\":{\"readOnlyHint\":true}},"

  "{\"name\":\"antget_wait_task\","
   "\"description\":\"Wait for an existing download task to reach a terminal state (completed, error, or paused), avoiding repeated polling.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"task_id\":{\"type\":\"integer\",\"minimum\":1,\"description\":\"Task ID to wait for.\"},"
     "\"timeout_sec\":{\"type\":\"integer\",\"minimum\":1,\"default\":300,\"description\":\"Maximum wait duration in seconds (default 300).\"}"
   "},\"required\":[\"task_id\"]},"
   "\"annotations\":{\"readOnlyHint\":true}},"

  "{\"name\":\"antget_control_task\","
   "\"description\":\"Control download task execution: start/resume, pause, or restart a single task, or start_all / pause_all.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"action\":{\"type\":\"string\",\"enum\":[\"start\",\"pause\",\"restart\",\"start_all\",\"pause_all\"],\"description\":\"Lifecycle control action.\"},"
     "\"task_id\":{\"type\":\"integer\",\"minimum\":1,\"description\":\"Required for single-task actions (start, pause, restart).\"}"
   "},\"required\":[\"action\"]},"
   "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":false,\"idempotentHint\":true}},"

  "{\"name\":\"antget_remove_task\","
   "\"description\":\"Remove a download task from AntGet. Completed local files are preserved by default unless delete_files=true is explicitly passed.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"task_id\":{\"type\":\"integer\",\"minimum\":1,\"description\":\"Task ID to remove.\"},"
     "\"delete_files\":{\"type\":\"boolean\",\"default\":false,\"description\":\"Also delete the downloaded file on disk (default false).\"}"
   "},\"required\":[\"task_id\"]},"
   "\"annotations\":{\"readOnlyHint\":false,\"destructiveHint\":true}},"

  "{\"name\":\"antget_get_task_logs\","
   "\"description\":\"Fetch recent engine/HTTP/eD2k ring-buffer logs for a task to diagnose errors, redirects, or peer states.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"task_id\":{\"type\":\"integer\",\"minimum\":1,\"description\":\"Task ID.\"},"
     "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":512,\"default\":50,\"description\":\"Maximum number of recent log lines (default 50).\"},"
     "\"thread_index\":{\"type\":\"integer\",\"minimum\":-2,\"maximum\":15,\"default\":-2,\"description\":\"Filter: -2=all, -1=engine/probe, 0..15=specific worker thread.\"}"
   "},\"required\":[\"task_id\"]},"
   "\"annotations\":{\"readOnlyHint\":true}},"

  "{\"name\":\"antget_get_stats\","
   "\"description\":\"Get global AntGet statistics, active download speed, task counts by status, default save directory, and registered protocol plugins.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{}},"
   "\"annotations\":{\"readOnlyHint\":true}},"
  "{\"name\":\"antget_check_update\","
   "\"description\":\"Check GitHub Releases (or a custom release API endpoint) for a newer AntGet / antget-cli version and return download metadata.\","
   "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
     "\"api_url\":{\"type\":\"string\",\"description\":\"Optional custom GitHub Releases JSON API URL.\"}"
   "}},"
   "\"annotations\":{\"readOnlyHint\":true}}"
"]}";

/* ============================================================================
 * MCP Handlers
 * ============================================================================ */

static char *handle_initialize(const AntJsonVal *id_val, const AntJsonVal *params) {
    const char *req_ver = params ? ant_json_get_str(params, "protocolVersion", "") : "";
    const char *neg_ver = "2025-03-26";
    if (strcmp(req_ver, "2024-11-05") == 0 ||
        strcmp(req_ver, "2025-03-26") == 0 ||
        strcmp(req_ver, "2025-06-18") == 0) {
        neg_ver = req_ver;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 512);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "protocolVersion", neg_ver);
    ant_jb_key(&jb, "capabilities");
    ant_jb_obj_begin(&jb);
    ant_jb_key(&jb, "tools");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_bool(&jb, "listChanged", false);
    ant_jb_obj_end(&jb);
    ant_jb_key(&jb, "resources");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_bool(&jb, "subscribe", false);
    ant_jb_kv_bool(&jb, "listChanged", false);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    ant_jb_key(&jb, "serverInfo");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "name", "antget");
    ant_jb_kv_str(&jb, "title", ANT_BRAND_EN_A " Downloader");
    ant_jb_kv_str(&jb, "version", ANT_BRAND_VERSION_A);
    ant_jb_obj_end(&jb);
    ant_jb_kv_str(&jb, "instructions",
                  "AntGet multi-threaded Windows downloader supporting HTTP/HTTPS and eD2k. "
                  "Use antget_probe_url to inspect links before downloading, antget_add_download "
                  "(with wait=true for synchronous completion) to download files, and antget_list_tasks / "
                  "antget_get_task / antget_control_task / antget_remove_task to manage tasks.");
    ant_jb_obj_end(&jb);

    char *res = ant_jb_detach(&jb, NULL);
    char *out = res ? build_jsonrpc_result(id_val, res) : NULL;
    free(res);
    return out;
}

static char *handle_wait_result(const AntJsonVal *id_val, char *final_json,
                                bool wait_ok, bool timed_out, bool cancelled) {
    if (!wait_ok || !final_json) {
        if (final_json) {
            AntJsonVal *er = ant_json_parse(final_json, 0, NULL, 0);
            char *err_txt = er ? ant_json_stringify(ant_json_obj_get(er, "error"), NULL) : NULL;
            char *out = build_tool_result(id_val, err_txt ? err_txt : "{\"message\":\"Task not found\"}", true);
            free(err_txt);
            ant_json_free(er);
            free(final_json);
            return out;
        }
        return build_tool_result(id_val, "{\"message\":\"Lost connection while waiting for task\"}", true);
    }

    AntJsonVal *froot = ant_json_parse(final_json, 0, NULL, 0);
    const AntJsonVal *ftask = froot ? ant_json_obj_get(froot, "result") : NULL;
    const char *st = ant_json_get_str(ftask, "status", "");

    char *out = NULL;
    if (timed_out || cancelled) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 1024);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "timed_out", timed_out);
        ant_jb_kv_bool(&jb, "cancelled", cancelled);
        ant_jb_key(&jb, "task");
        ant_jb_val(&jb, ftask);
        ant_jb_obj_end(&jb);
        char *txt = ant_jb_detach(&jb, NULL);
        out = build_tool_result(id_val, txt ? txt : "{\"timed_out\":true}", true);
        free(txt);
    } else {
        char *txt = ant_json_stringify(ftask, NULL);
        bool is_err = (strcmp(st, "error") == 0);
        out = build_tool_result(id_val, txt ? txt : "{}", is_err);
        free(txt);
    }

    ant_json_free(froot);
    free(final_json);
    return out;
}

static char *handle_tool_call(McpCtx *ctx, const AntJsonVal *id_val, const AntJsonVal *params) {
    if (!params || params->type != ANT_JSON_OBJECT) {
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_PARAMS, "Missing params object");
    }
    const char *name = ant_json_get_str(params, "name", NULL);
    const AntJsonVal *args = ant_json_obj_get(params, "arguments");
    if (!name || !name[0]) {
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_PARAMS, "Missing tool name");
    }
    if (args && args->type != ANT_JSON_OBJECT) {
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_PARAMS, "'arguments' must be an object");
    }

    if (strcmp(name, "antget_probe_url") == 0) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 512);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_str(&jb, "method", "url.probe");
        ant_jb_key(&jb, "params");
        if (args) ant_jb_val(&jb, args); else { ant_jb_obj_begin(&jb); ant_jb_obj_end(&jb); }
        ant_jb_obj_end(&jb);
        char *req = ant_jb_detach(&jb, NULL);
        char *out = forward_rpc_as_tool(ctx, id_val, req, 30000);
        free(req);
        return out;
    }

    if (strcmp(name, "antget_add_download") == 0) {
        bool wait_flag = false;
        bool auto_start = true;
        uint64_t timeout_sec = 300;
        if (args) {
            ant_json_get_bool(args, "wait", &wait_flag);
            ant_json_get_bool(args, "auto_start", &auto_start);
            ant_json_get_u64(args, "timeout_sec", &timeout_sec);
        }

        AntJsonBuf jb;
        ant_jb_init(&jb, 512);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_str(&jb, "method", "task.add");
        ant_jb_key(&jb, "params");
        if (args) ant_jb_val(&jb, args); else { ant_jb_obj_begin(&jb); ant_jb_obj_end(&jb); }
        ant_jb_obj_end(&jb);
        char *req = ant_jb_detach(&jb, NULL);

        if (!wait_flag || !auto_start) {
            char *out = forward_rpc_as_tool(ctx, id_val, req, ANT_IPC_DEFAULT_TIMEOUT_MS);
            free(req);
            return out;
        }

        char *resp = NULL;
        size_t rlen = 0;
        AntIpcStatus st = mcp_backend_call(ctx, req, ANT_IPC_DEFAULT_TIMEOUT_MS, &resp, &rlen);
        free(req);
        if (st != ANT_IPC_OK || !resp) {
            free(resp);
            return build_tool_result(id_val, "{\"error\":\"AntGet backend unavailable\"}", true);
        }

        AntJsonVal *root = ant_json_parse(resp, rlen, NULL, 0);
        free(resp);
        if (!root) {
            return build_tool_result(id_val, "{\"error\":\"Invalid engine response\"}", true);
        }
        bool ok = false;
        ant_json_get_bool(root, "ok", &ok);
        if (!ok) {
            char *err_txt = ant_json_stringify(ant_json_obj_get(root, "error"), NULL);
            char *out = build_tool_result(id_val, err_txt ? err_txt : "{\"message\":\"Failed to add task\"}", true);
            free(err_txt);
            ant_json_free(root);
            return out;
        }

        uint64_t tid = 0;
        ant_json_get_u64(ant_json_obj_get(root, "result"), "id", &tid);
        ant_json_free(root);

        char *final_json = NULL;
        bool timed_out = false, cancelled = false;
        bool wok = ant_cli_backend_wait_task(ctx->backend, (uint32_t)tid,
                                             (uint32_t)(timeout_sec > 0 ? timeout_sec : 300),
                                             ctx->cancel_flag, NULL, NULL,
                                             &final_json, &timed_out, &cancelled);
        return handle_wait_result(id_val, final_json, wok, timed_out, cancelled);
    }

    if (strcmp(name, "antget_wait_task") == 0) {
        uint64_t tid = 0, timeout_sec = 300;
        if (!args || !ant_json_get_u64(args, "task_id", &tid) || tid == 0) {
            return build_tool_result(id_val, "{\"error\":\"Missing required parameter: task_id\"}", true);
        }
        ant_json_get_u64(args, "timeout_sec", &timeout_sec);

        char *final_json = NULL;
        bool timed_out = false, cancelled = false;
        bool wok = ant_cli_backend_wait_task(ctx->backend, (uint32_t)tid,
                                             (uint32_t)(timeout_sec > 0 ? timeout_sec : 300),
                                             ctx->cancel_flag, NULL, NULL,
                                             &final_json, &timed_out, &cancelled);
        return handle_wait_result(id_val, final_json, wok, timed_out, cancelled);
    }

    const char *rpc_method = NULL;
    if (strcmp(name, "antget_list_tasks") == 0)         rpc_method = "task.list";
    else if (strcmp(name, "antget_get_task") == 0)      rpc_method = "task.get";
    else if (strcmp(name, "antget_control_task") == 0)  rpc_method = "task.control";
    else if (strcmp(name, "antget_remove_task") == 0)   rpc_method = "task.remove";
    else if (strcmp(name, "antget_get_task_logs") == 0) rpc_method = "task.logs";
    else if (strcmp(name, "antget_get_stats") == 0)     rpc_method = "stats.get";
    else if (strcmp(name, "antget_check_update") == 0)  rpc_method = "update.check";

    if (!rpc_method) {
        char msg[128];
        snprintf(msg, sizeof(msg), "Unknown tool: %s", name);
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_PARAMS, msg);
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 512);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", rpc_method);
    if (args) {
        ant_jb_key(&jb, "params");
        ant_jb_val(&jb, args);
    }
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);
    char *out = forward_rpc_as_tool(ctx, id_val, req, ANT_IPC_DEFAULT_TIMEOUT_MS);
    free(req);
    return out;
}

static char *handle_resources_list(McpCtx *ctx, const AntJsonVal *id_val) {
    AntJsonBuf jb;
    ant_jb_init(&jb, 1024);
    ant_jb_obj_begin(&jb);
    ant_jb_key(&jb, "resources");
    ant_jb_arr_begin(&jb);

    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "uri", "antget://tasks");
    ant_jb_kv_str(&jb, "name", "All Download Tasks");
    ant_jb_kv_str(&jb, "description", "JSON list of all download tasks and global speed stats");
    ant_jb_kv_str(&jb, "mimeType", "application/json");
    ant_jb_obj_end(&jb);

    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "uri", "antget://config");
    ant_jb_kv_str(&jb, "name", "AntGet Configuration");
    ant_jb_kv_str(&jb, "description", "Current AntGet download settings (save directory, threads, language, clipboard)");
    ant_jb_kv_str(&jb, "mimeType", "application/json");
    ant_jb_obj_end(&jb);

    char *resp = NULL;
    size_t rlen = 0;
    if (mcp_backend_call(ctx, "{\"method\":\"task.list\"}", 5000, &resp, &rlen) == ANT_IPC_OK && resp) {
        AntJsonVal *root = ant_json_parse(resp, rlen, NULL, 0);
        const AntJsonVal *tasks = root ? ant_json_obj_get(ant_json_obj_get(root, "result"), "tasks") : NULL;
        if (tasks && tasks->type == ANT_JSON_ARRAY) {
            for (size_t i = 0; i < tasks->count; i++) {
                const AntJsonVal *t = tasks->items[i];
                uint64_t tid = 0;
                if (!ant_json_get_u64(t, "id", &tid) || tid == 0) continue;
                const char *fn = ant_json_get_str(t, "filename", "task");

                char uri[96], label[320];
                snprintf(uri, sizeof(uri), "antget://tasks/%llu", (unsigned long long)tid);
                snprintf(label, sizeof(label), "Task #%llu: %s", (unsigned long long)tid, fn);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_str(&jb, "uri", uri);
                ant_jb_kv_str(&jb, "name", label);
                ant_jb_kv_str(&jb, "description", "Full task snapshot with segments and thread status");
                ant_jb_kv_str(&jb, "mimeType", "application/json");
                ant_jb_obj_end(&jb);

                snprintf(uri, sizeof(uri), "antget://tasks/%llu/logs", (unsigned long long)tid);
                snprintf(label, sizeof(label), "Task #%llu Logs: %s", (unsigned long long)tid, fn);
                ant_jb_obj_begin(&jb);
                ant_jb_kv_str(&jb, "uri", uri);
                ant_jb_kv_str(&jb, "name", label);
                ant_jb_kv_str(&jb, "description", "Recent engine and protocol logs for this task");
                ant_jb_kv_str(&jb, "mimeType", "application/json");
                ant_jb_obj_end(&jb);
            }
        }
        ant_json_free(root);
        free(resp);
    }

    ant_jb_arr_end(&jb);
    ant_jb_obj_end(&jb);

    char *res = ant_jb_detach(&jb, NULL);
    char *out = res ? build_jsonrpc_result(id_val, res) : NULL;
    free(res);
    return out;
}

static char *handle_resource_templates_list(const AntJsonVal *id_val) {
    static const char *const templates_json =
        "{\"resourceTemplates\":["
          "{\"uriTemplate\":\"antget://tasks/{id}\","
           "\"name\":\"Task Snapshot\","
           "\"description\":\"Full JSON snapshot of a specific AntGet download task\","
           "\"mimeType\":\"application/json\"},"
          "{\"uriTemplate\":\"antget://tasks/{id}/logs\","
           "\"name\":\"Task Logs\","
           "\"description\":\"Recent engine/HTTP/eD2k logs for a specific download task\","
           "\"mimeType\":\"application/json\"}"
        "]}";
    return build_jsonrpc_result(id_val, templates_json);
}

static char *handle_resources_read(McpCtx *ctx, const AntJsonVal *id_val, const AntJsonVal *params) {
    const char *uri = params ? ant_json_get_str(params, "uri", NULL) : NULL;
    if (!uri || !uri[0]) {
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_PARAMS, "Missing required parameter: uri");
    }

    char req[256] = {0};
    if (strcmp(uri, "antget://tasks") == 0) {
        ant_strcpy(req, sizeof(req), "{\"method\":\"task.list\"}");
    } else if (strcmp(uri, "antget://config") == 0) {
        ant_strcpy(req, sizeof(req), "{\"method\":\"config.get\"}");
    } else if (strncmp(uri, "antget://tasks/", 15) == 0) {
        const char *p = uri + 15;
        char *endp = NULL;
        unsigned long long tid = strtoull(p, &endp, 10);
        if (tid == 0 || !endp) {
            return build_jsonrpc_error(id_val, -32002, "Invalid task URI");
        }
        if (*endp == '\0') {
            snprintf(req, sizeof(req),
                     "{\"method\":\"task.get\",\"params\":{\"task_id\":%llu,\"include_segments\":true,\"include_threads\":true}}",
                     tid);
        } else if (strcmp(endp, "/logs") == 0) {
            snprintf(req, sizeof(req),
                     "{\"method\":\"task.logs\",\"params\":{\"task_id\":%llu,\"limit\":100}}",
                     tid);
        } else {
            return build_jsonrpc_error(id_val, -32002, "Resource not found");
        }
    } else {
        return build_jsonrpc_error(id_val, -32002, "Resource not found");
    }

    char *resp = NULL;
    size_t rlen = 0;
    AntIpcStatus st = mcp_backend_call(ctx, req, ANT_IPC_DEFAULT_TIMEOUT_MS, &resp, &rlen);
    if (st != ANT_IPC_OK || !resp) {
        free(resp);
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INTERNAL, "Backend unavailable");
    }

    AntJsonVal *root = ant_json_parse(resp, rlen, NULL, 0);
    free(resp);
    if (!root) {
        return build_jsonrpc_error(id_val, ANT_RPC_ERR_INTERNAL, "Malformed backend JSON");
    }

    bool ok = false;
    ant_json_get_bool(root, "ok", &ok);
    if (!ok) {
        const char *emsg = ant_json_get_str(ant_json_obj_get(root, "error"), "message", "Resource not found");
        char *out = build_jsonrpc_error(id_val, -32002, emsg);
        ant_json_free(root);
        return out;
    }

    char *payload_txt = ant_json_stringify(ant_json_obj_get(root, "result"), NULL);
    ant_json_free(root);

    AntJsonBuf jb;
    ant_jb_init(&jb, 1024);
    ant_jb_obj_begin(&jb);
    ant_jb_key(&jb, "contents");
    ant_jb_arr_begin(&jb);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "uri", uri);
    ant_jb_kv_str(&jb, "mimeType", "application/json");
    ant_jb_kv_str(&jb, "text", payload_txt ? payload_txt : "{}");
    ant_jb_obj_end(&jb);
    ant_jb_arr_end(&jb);
    ant_jb_obj_end(&jb);
    free(payload_txt);

    char *res = ant_jb_detach(&jb, NULL);
    char *out = res ? build_jsonrpc_result(id_val, res) : NULL;
    free(res);
    return out;
}

/* ============================================================================
 * Public Single-Message Dispatcher & Stdio Server Loop
 * ============================================================================ */

char *ant_mcp_dispatch_line(AntCliBackend *backend,
                            AntCliMode mode,
                            bool auto_launch_gui,
                            const wchar_t *pipe_name,
                            volatile LONG *cancel_flag,
                            const char *line,
                            size_t line_len,
                            bool *out_has_reply) {
    if (out_has_reply) *out_has_reply = false;
    if (!line) return NULL;
    if (line_len == 0) line_len = strlen(line);

    size_t pos = 0;
    while (pos < line_len && (line[pos] == ' ' || line[pos] == '\t' || line[pos] == '\r' || line[pos] == '\n')) {
        pos++;
    }
    if (pos == line_len) return NULL;

    char perr[160] = {0};
    AntJsonVal *msg = ant_json_parse(line, line_len, perr, sizeof(perr));
    if (!msg) {
        if (out_has_reply) *out_has_reply = true;
        return build_jsonrpc_error(NULL, ANT_RPC_ERR_PARSE, perr[0] ? perr : "Parse error");
    }

    if (msg->type != ANT_JSON_OBJECT) {
        ant_json_free(msg);
        if (out_has_reply) *out_has_reply = true;
        return build_jsonrpc_error(NULL, ANT_RPC_ERR_INVALID_REQ, "Invalid JSON-RPC request");
    }

    const AntJsonVal *id_val = ant_json_obj_get(msg, "id");
    const char *method = ant_json_get_str(msg, "method", NULL);
    const AntJsonVal *params = ant_json_obj_get(msg, "params");
    bool is_notification = (id_val == NULL);

    if (!method || !method[0]) {
        char *out = NULL;
        if (!is_notification) {
            if (out_has_reply) *out_has_reply = true;
            out = build_jsonrpc_error(id_val, ANT_RPC_ERR_INVALID_REQ, "Missing method");
        }
        ant_json_free(msg);
        return out;
    }

    if (is_notification) {
        ant_json_free(msg);
        return NULL;
    }

    McpCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.backend = backend;
    ctx.mode = mode;
    ctx.auto_launch_gui = auto_launch_gui;
    if (pipe_name && pipe_name[0]) ant_wstrcpy(ctx.pipe_name, 256, pipe_name);
    ctx.cancel_flag = cancel_flag;

    char *reply = NULL;
    if (strcmp(method, "initialize") == 0) {
        reply = handle_initialize(id_val, params);
    } else if (strcmp(method, "ping") == 0) {
        reply = build_jsonrpc_result(id_val, "{}");
    } else if (strcmp(method, "tools/list") == 0) {
        reply = build_jsonrpc_result(id_val, g_tools_list_json);
    } else if (strcmp(method, "tools/call") == 0) {
        reply = handle_tool_call(&ctx, id_val, params);
    } else if (strcmp(method, "resources/list") == 0) {
        reply = handle_resources_list(&ctx, id_val);
    } else if (strcmp(method, "resources/templates/list") == 0) {
        reply = handle_resource_templates_list(id_val);
    } else if (strcmp(method, "resources/read") == 0) {
        reply = handle_resources_read(&ctx, id_val, params);
    } else {
        char emsg[128];
        snprintf(emsg, sizeof(emsg), "Method not found: %s", method);
        reply = build_jsonrpc_error(id_val, ANT_RPC_ERR_METHOD_NOT_FOUND, emsg);
    }

    ant_json_free(msg);
    if (reply && out_has_reply) *out_has_reply = true;
    return reply;
}

int ant_mcp_run_stdio(AntCliMode mode,
                      bool auto_launch_gui,
                      const wchar_t *pipe_name,
                      volatile LONG *cancel_flag) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, mode, auto_launch_gui, true,
                              pipe_name, err, sizeof(err))) {
        fprintf(stderr, "[antget-mcp] Failed to open backend: %s\n", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    fprintf(stderr, "[antget-mcp] Ready (v%s, backend=%s)\n",
            ANT_BRAND_VERSION_A, backend.runtime_mode);
    fflush(stderr);

    char *line = NULL;
    size_t line_len = 0;
    while ((!cancel_flag || InterlockedCompareExchange(cancel_flag, 0, 0) == 0) &&
           read_stdin_line(&line, &line_len)) {
        bool has_reply = false;
        char *reply = ant_mcp_dispatch_line(&backend, mode, auto_launch_gui, pipe_name,
                                            cancel_flag, line, line_len, &has_reply);
        free(line);
        if (has_reply && reply) {
            write_stdout_line(reply, strlen(reply));
        }
        free(reply);
    }

    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}
