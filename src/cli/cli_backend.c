#include "cli/cli_backend.h"

static bool try_launch_gui_tray(const wchar_t *pipe_name) {
    wchar_t self_path[MAX_PATH] = {0};
    DWORD n = GetModuleFileNameW(NULL, self_path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;

    wchar_t *slash = wcsrchr(self_path, L'\\');
    if (!slash) return false;
    *(slash + 1) = L'\0';

    wchar_t gui_exe[MAX_PATH] = {0};
    swprintf(gui_exe, MAX_PATH, L"%ls%ls.exe", self_path, ANT_BRAND_EN);
    if (GetFileAttributesW(gui_exe) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }

    wchar_t cmdline[MAX_PATH + 32];
    swprintf(cmdline, MAX_PATH + 32, L"\"%ls\" --tray", gui_exe);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    /* CRITICAL: bInheritHandles = FALSE so launched GUI never inherits CLI/MCP stdio pipes! */
    BOOL ok = CreateProcessW(
        gui_exe,
        cmdline,
        NULL,
        NULL,
        FALSE,
        DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
        NULL,
        self_path,
        &si,
        &pi);
    if (!ok) return false;

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    /* Wait up to 4 seconds for GUI to publish its Named Pipe */
    for (int i = 0; i < 40; i++) {
        if (ant_ipc_probe_server(pipe_name, 100)) {
            return true;
        }
        Sleep(100);
    }
    return false;
}

bool ant_cli_backend_open(AntCliBackend *b,
                          AntCliMode mode,
                          bool auto_launch_gui,
                          bool persist_tasks,
                          const wchar_t *pipe_name,
                          char *err_buf,
                          size_t err_cap) {
    if (!b) return false;
    memset(b, 0, sizeof(*b));
    if (err_buf && err_cap > 0) err_buf[0] = '\0';

    b->requested_mode = mode;
    b->auto_launch_gui = auto_launch_gui;
    b->persist_tasks = persist_tasks;

    if (pipe_name && pipe_name[0]) {
        ant_wstrcpy(b->pipe_name, 256, pipe_name);
    } else {
        ant_ipc_default_pipe_name(b->pipe_name, 256);
    }

    bool custom_pipe = (pipe_name && pipe_name[0] != L'\0');

    if (mode != ANT_CLI_MODE_STANDALONE) {
        if (ant_ipc_probe_server(b->pipe_name, 80)) {
            b->use_ipc = true;
            ant_strcpy(b->runtime_mode, sizeof(b->runtime_mode), "ipc");
            return true;
        }

        if (mode == ANT_CLI_MODE_AUTO && auto_launch_gui && !custom_pipe) {
            if (try_launch_gui_tray(b->pipe_name)) {
                b->use_ipc = true;
                ant_strcpy(b->runtime_mode, sizeof(b->runtime_mode), "ipc");
                return true;
            }
        }

        if (mode == ANT_CLI_MODE_IPC_ONLY) {
            if (err_buf && err_cap > 0) {
                ant_strcpy(err_buf, err_cap, "AntGet IPC server is not running (start AntGet.exe or 'antget-cli daemon')");
            }
            return false;
        }
    }

    /* Standalone / Direct fallback */
    bool eff_persist = persist_tasks;
    if (eff_persist) {
        HANDLE hMtx = CreateMutexW(NULL, TRUE, ANT_BRAND_MUTEX);
        if (hMtx && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(hMtx);
            /* Another instance already owns tasks.dat; retry IPC once before falling back to non-persistent */
            if (mode != ANT_CLI_MODE_STANDALONE && ant_ipc_probe_server(b->pipe_name, 400)) {
                b->use_ipc = true;
                ant_strcpy(b->runtime_mode, sizeof(b->runtime_mode), "ipc");
                return true;
            }
            eff_persist = false;
        } else {
            b->hLocalMutex = hMtx;
        }
    }

    if (!ant_tm_init(&b->tm, NULL, eff_persist)) {
        if (b->hLocalMutex) {
            CloseHandle(b->hLocalMutex);
            b->hLocalMutex = NULL;
        }
        if (err_buf && err_cap > 0) {
            ant_strcpy(err_buf, err_cap, "Failed to initialize download engine");
        }
        return false;
    }

    if (eff_persist) {
        ant_tm_load_saved_tasks(&b->tm);
    }

    b->tm_active = true;
    b->persist_tasks = eff_persist;
    ant_strcpy(b->runtime_mode, sizeof(b->runtime_mode),
               eff_persist ? "standalone" : "direct");
    return true;
}

void ant_cli_backend_close(AntCliBackend *b) {
    if (!b) return;
    if (b->tm_active) {
        ant_tm_shutdown(&b->tm);
        b->tm_active = false;
    }
    if (b->hLocalMutex) {
        CloseHandle(b->hLocalMutex);
        b->hLocalMutex = NULL;
    }
}

AntIpcStatus ant_cli_backend_call(AntCliBackend *b,
                                  const char *req_json,
                                  size_t req_len,
                                  DWORD timeout_ms,
                                  char **out_resp,
                                  size_t *out_resp_len) {
    if (out_resp) *out_resp = NULL;
    if (out_resp_len) *out_resp_len = 0;
    if (!b || !req_json) return ANT_IPC_ERR_PROTOCOL;
    if (req_len == 0) req_len = strlen(req_json);

    if (b->use_ipc) {
        return ant_ipc_call(b->pipe_name, req_json, req_len, timeout_ms, out_resp, out_resp_len);
    }

    if (!b->tm_active) return ANT_IPC_ERR_UNAVAILABLE;

    char *resp = ant_rpc_dispatch(&b->tm, req_json, req_len, b->runtime_mode);
    if (!resp) return ANT_IPC_ERR_OOM;
    size_t rlen = strlen(resp);
    if (out_resp) *out_resp = resp;
    else free(resp);
    if (out_resp_len) *out_resp_len = rlen;
    return ANT_IPC_OK;
}

bool ant_cli_backend_wait_task(AntCliBackend *b,
                               uint32_t task_id,
                               uint32_t timeout_sec,
                               volatile LONG *cancel_flag,
                               void (*on_tick)(const AntJsonVal *task_obj, void *ctx),
                               void *tick_ctx,
                               char **out_final_json,
                               bool *out_timed_out,
                               bool *out_cancelled) {
    if (out_final_json) *out_final_json = NULL;
    if (out_timed_out) *out_timed_out = false;
    if (out_cancelled) *out_cancelled = false;
    if (!b || task_id == 0) return false;

    char req[128];
    snprintf(req, sizeof(req), "{\"method\":\"task.get\",\"params\":{\"task_id\":%u}}", (unsigned int)task_id);

    ULONGLONG start_ms = GetTickCount64();
    ULONGLONG limit_ms = (timeout_sec > 0) ? ((ULONGLONG)timeout_sec * 1000ULL) : 0ULL;

    for (;;) {
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            /* Request graceful pause before returning */
            char preq[128];
            snprintf(preq, sizeof(preq),
                     "{\"method\":\"task.control\",\"params\":{\"action\":\"pause\",\"task_id\":%u}}",
                     (unsigned int)task_id);
            char *presp = NULL;
            ant_cli_backend_call(b, preq, 0, 5000, &presp, NULL);
            free(presp);

            /* Fetch last snapshot */
            char *fresp = NULL;
            ant_cli_backend_call(b, req, 0, 5000, &fresp, NULL);
            if (out_final_json) *out_final_json = fresp;
            else free(fresp);
            if (out_cancelled) *out_cancelled = true;
            return true;
        }

        char *resp = NULL;
        size_t rlen = 0;
        AntIpcStatus st = ant_cli_backend_call(b, req, 0, 10000, &resp, &rlen);
        if (st != ANT_IPC_OK || !resp) {
            free(resp);
            return false;
        }

        AntJsonVal *root = ant_json_parse(resp, rlen, NULL, 0);
        if (!root) {
            free(resp);
            return false;
        }

        bool ok = false;
        if (!ant_json_get_bool(root, "ok", &ok) || !ok) {
            ant_json_free(root);
            if (out_final_json) *out_final_json = resp;
            else free(resp);
            return false;
        }

        const AntJsonVal *task_obj = ant_json_obj_get(root, "result");
        const char *status = ant_json_get_str(task_obj, "status", "");
        if (on_tick && task_obj) {
            on_tick(task_obj, tick_ctx);
        }

        bool terminal = (strcmp(status, "completed") == 0 ||
                         strcmp(status, "error") == 0 ||
                         strcmp(status, "paused") == 0);
        ant_json_free(root);

        if (terminal) {
            if (out_final_json) *out_final_json = resp;
            else free(resp);
            return true;
        }

        if (limit_ms > 0 && (GetTickCount64() - start_ms) >= limit_ms) {
            if (out_timed_out) *out_timed_out = true;
            if (out_final_json) *out_final_json = resp;
            else free(resp);
            return true;
        }

        free(resp);
        Sleep(150);
    }
}
