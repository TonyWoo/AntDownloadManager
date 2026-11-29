#include "core/ipc_pipe.h"
#include <sddl.h>

#define ANT_IPC_MAX_CONCURRENT 16

struct AntIpcServer {
    wchar_t              pipe_name[256];
    AntIpcRequestHandler handler;
    void                *user_ctx;
    HANDLE               hStopEvent;
    HANDLE               hAcceptThread;
    PSECURITY_DESCRIPTOR pSD;
    volatile LONG        active_workers;
    volatile LONG        stopping;
};

typedef struct {
    AntIpcServer *srv;
    HANDLE        hPipe;
} IpcClientCtx;

void ant_ipc_default_pipe_name(wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    DWORD sid = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &sid);
    swprintf(out, cap, L"\\\\.\\pipe\\%ls_IPC_S%lu", ANT_BRAND_EN, (unsigned long)sid);
}

/* Build a DACL allowing ONLY the current logon user full access to the pipe. */
static PSECURITY_DESCRIPTOR create_current_user_sd(void) {
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return NULL;
    }

    DWORD needed = 0;
    GetTokenInformation(hToken, TokenUser, NULL, 0, &needed);
    if (needed == 0) {
        CloseHandle(hToken);
        return NULL;
    }

    TOKEN_USER *tu = (TOKEN_USER *)malloc(needed);
    if (!tu) {
        CloseHandle(hToken);
        return NULL;
    }

    PSECURITY_DESCRIPTOR pSD = NULL;
    if (GetTokenInformation(hToken, TokenUser, tu, needed, &needed)) {
        LPWSTR sid_str = NULL;
        if (ConvertSidToStringSidW(tu->User.Sid, &sid_str) && sid_str) {
            wchar_t sddl[256];
            swprintf(sddl, 256, L"D:(A;;GA;;;%ls)", sid_str);
            ConvertStringSecurityDescriptorToSecurityDescriptorW(
                sddl, SDDL_REVISION_1, &pSD, NULL);
            LocalFree(sid_str);
        }
    }

    free(tu);
    CloseHandle(hToken);
    return pSD;
}

static bool pipe_io_wait(HANDLE hPipe, OVERLAPPED *ov, HANDLE hStopEvent,
                         DWORD timeout_ms, DWORD *out_bytes, bool *out_timed_out) {
    if (out_timed_out) *out_timed_out = false;
    HANDLE handles[2];
    DWORD hcnt = 0;
    handles[hcnt++] = ov->hEvent;
    if (hStopEvent) handles[hcnt++] = hStopEvent;

    DWORD wr = WaitForMultipleObjects(hcnt, handles, FALSE, timeout_ms);
    if (wr == WAIT_OBJECT_0) {
        return GetOverlappedResult(hPipe, ov, out_bytes, FALSE) != FALSE;
    }
    if (wr == WAIT_TIMEOUT && out_timed_out) {
        *out_timed_out = true;
    }
    CancelIoEx(hPipe, ov);
    DWORD dummy = 0;
    GetOverlappedResult(hPipe, ov, &dummy, TRUE);
    return false;
}

static bool pipe_read_exact(HANDLE hPipe, void *buf, size_t len,
                            HANDLE hStopEvent, DWORD timeout_ms, bool *out_timed_out) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    HANDLE hEv = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!hEv) return false;

    ULONGLONG start = GetTickCount64();
    bool ok = true;

    while (got < len) {
        ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed >= timeout_ms) {
            if (out_timed_out) *out_timed_out = true;
            ok = false;
            break;
        }
        DWORD rem_ms = (DWORD)(timeout_ms - elapsed);
        DWORD chunk = (DWORD)((len - got) > 65536U ? 65536U : (len - got));

        ResetEvent(hEv);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = hEv;

        DWORD nread = 0;
        BOOL r = ReadFile(hPipe, p + got, chunk, &nread, &ov);
        if (!r) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                if (!pipe_io_wait(hPipe, &ov, hStopEvent, rem_ms, &nread, out_timed_out)) {
                    ok = false;
                    break;
                }
            } else {
                ok = false;
                break;
            }
        }
        if (nread == 0) {
            ok = false;
            break;
        }
        got += nread;
    }

    CloseHandle(hEv);
    return ok;
}

static bool pipe_write_exact(HANDLE hPipe, const void *buf, size_t len,
                             HANDLE hStopEvent, DWORD timeout_ms, bool *out_timed_out) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    HANDLE hEv = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!hEv) return false;

    ULONGLONG start = GetTickCount64();
    bool ok = true;

    while (sent < len) {
        ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed >= timeout_ms) {
            if (out_timed_out) *out_timed_out = true;
            ok = false;
            break;
        }
        DWORD rem_ms = (DWORD)(timeout_ms - elapsed);
        DWORD chunk = (DWORD)((len - sent) > 65536U ? 65536U : (len - sent));

        ResetEvent(hEv);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = hEv;

        DWORD nwritten = 0;
        BOOL w = WriteFile(hPipe, p + sent, chunk, &nwritten, &ov);
        if (!w) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                if (!pipe_io_wait(hPipe, &ov, hStopEvent, rem_ms, &nwritten, out_timed_out)) {
                    ok = false;
                    break;
                }
            } else {
                ok = false;
                break;
            }
        }
        if (nwritten == 0) {
            ok = false;
            break;
        }
        sent += nwritten;
    }

    CloseHandle(hEv);
    return ok;
}

static bool pipe_read_frame(HANDLE hPipe, HANDLE hStopEvent, DWORD timeout_ms,
                            char **out_buf, size_t *out_len, bool *out_timed_out) {
    uint8_t hdr[4];
    if (!pipe_read_exact(hPipe, hdr, 4, hStopEvent, timeout_ms, out_timed_out)) {
        return false;
    }
    uint32_t flen = (uint32_t)hdr[0] |
                    ((uint32_t)hdr[1] << 8) |
                    ((uint32_t)hdr[2] << 16) |
                    ((uint32_t)hdr[3] << 24);
    if (flen == 0 || flen > ANT_IPC_MAX_FRAME_BYTES) {
        return false;
    }

    char *buf = (char *)malloc((size_t)flen + 1);
    if (!buf) return false;

    if (!pipe_read_exact(hPipe, buf, flen, hStopEvent, timeout_ms, out_timed_out)) {
        free(buf);
        return false;
    }
    buf[flen] = '\0';
    *out_buf = buf;
    if (out_len) *out_len = flen;
    return true;
}

static bool pipe_write_frame(HANDLE hPipe, const char *data, size_t len,
                             HANDLE hStopEvent, DWORD timeout_ms, bool *out_timed_out) {
    if (!data || len == 0 || len > ANT_IPC_MAX_FRAME_BYTES) return false;
    uint32_t flen = (uint32_t)len;
    uint8_t hdr[4];
    hdr[0] = (uint8_t)(flen & 0xFFU);
    hdr[1] = (uint8_t)((flen >> 8) & 0xFFU);
    hdr[2] = (uint8_t)((flen >> 16) & 0xFFU);
    hdr[3] = (uint8_t)((flen >> 24) & 0xFFU);

    if (!pipe_write_exact(hPipe, hdr, 4, hStopEvent, timeout_ms, out_timed_out)) {
        return false;
    }
    return pipe_write_exact(hPipe, data, len, hStopEvent, timeout_ms, out_timed_out);
}

static unsigned __stdcall ipc_client_worker_proc(void *param) {
    IpcClientCtx *ctx = (IpcClientCtx *)param;
    AntIpcServer *srv = ctx->srv;
    HANDLE hPipe = ctx->hPipe;
    free(ctx);

    char *req = NULL;
    size_t req_len = 0;
    bool timed_out = false;

    if (pipe_read_frame(hPipe, srv->hStopEvent, ANT_IPC_DEFAULT_TIMEOUT_MS, &req, &req_len, &timed_out)) {
        char *resp = NULL;
        if (srv->handler && !InterlockedCompareExchange(&srv->stopping, 0, 0)) {
            resp = srv->handler(srv->user_ctx, req, req_len);
        }
        free(req);

        if (resp) {
            pipe_write_frame(hPipe, resp, strlen(resp), srv->hStopEvent, ANT_IPC_DEFAULT_TIMEOUT_MS, &timed_out);
            FlushFileBuffers(hPipe);
            free(resp);
        }
    }

    DisconnectNamedPipe(hPipe);
    CloseHandle(hPipe);
    InterlockedDecrement(&srv->active_workers);
    return 0;
}

static HANDLE create_pipe_instance(AntIpcServer *srv) {
    SECURITY_ATTRIBUTES sa;
    SECURITY_ATTRIBUTES *psa = NULL;
    if (srv->pSD) {
        sa.nLength = sizeof(sa);
        sa.lpSecurityDescriptor = srv->pSD;
        sa.bInheritHandle = FALSE;
        psa = &sa;
    }
    return CreateNamedPipeW(
        srv->pipe_name,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        PIPE_UNLIMITED_INSTANCES,
        65536,
        65536,
        0,
        psa);
}

static unsigned __stdcall ipc_accept_thread_proc(void *param) {
    AntIpcServer *srv = (AntIpcServer *)param;
    HANDLE hConnEv = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!hConnEv) return 0;

    while (!InterlockedCompareExchange(&srv->stopping, 0, 0)) {
        HANDLE hPipe = create_pipe_instance(srv);
        if (hPipe == INVALID_HANDLE_VALUE) {
            if (WaitForSingleObject(srv->hStopEvent, 100) == WAIT_OBJECT_0) break;
            continue;
        }

        ResetEvent(hConnEv);
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = hConnEv;

        bool connected = false;
        BOOL rc = ConnectNamedPipe(hPipe, &ov);
        if (rc) {
            connected = true;
        } else {
            DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { hConnEv, srv->hStopEvent };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr == WAIT_OBJECT_0) {
                    DWORD dummy = 0;
                    connected = GetOverlappedResult(hPipe, &ov, &dummy, FALSE) != FALSE;
                } else {
                    CancelIoEx(hPipe, &ov);
                    DWORD dummy = 0;
                    GetOverlappedResult(hPipe, &ov, &dummy, TRUE);
                    CloseHandle(hPipe);
                    break;
                }
            }
        }

        if (!connected || InterlockedCompareExchange(&srv->stopping, 0, 0)) {
            CloseHandle(hPipe);
            if (InterlockedCompareExchange(&srv->stopping, 0, 0)) break;
            continue;
        }

        if (InterlockedIncrement(&srv->active_workers) > ANT_IPC_MAX_CONCURRENT) {
            InterlockedDecrement(&srv->active_workers);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
            continue;
        }

        IpcClientCtx *cctx = (IpcClientCtx *)malloc(sizeof(IpcClientCtx));
        if (!cctx) {
            InterlockedDecrement(&srv->active_workers);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
            continue;
        }
        cctx->srv = srv;
        cctx->hPipe = hPipe;

        uintptr_t th = _beginthreadex(NULL, 0, ipc_client_worker_proc, cctx, 0, NULL);
        if (th == 0) {
            free(cctx);
            InterlockedDecrement(&srv->active_workers);
            DisconnectNamedPipe(hPipe);
            CloseHandle(hPipe);
        } else {
            CloseHandle((HANDLE)th);
        }
    }

    CloseHandle(hConnEv);
    return 0;
}

AntIpcServer *ant_ipc_server_start(const wchar_t *pipe_name,
                                   AntIpcRequestHandler handler,
                                   void *user_ctx) {
    if (!handler) return NULL;

    AntIpcServer *srv = (AntIpcServer *)calloc(1, sizeof(AntIpcServer));
    if (!srv) return NULL;

    if (pipe_name && pipe_name[0]) {
        ant_wstrcpy(srv->pipe_name, 256, pipe_name);
    } else {
        ant_ipc_default_pipe_name(srv->pipe_name, 256);
    }
    srv->handler = handler;
    srv->user_ctx = user_ctx;
    srv->pSD = create_current_user_sd();
    srv->hStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!srv->hStopEvent) {
        if (srv->pSD) LocalFree(srv->pSD);
        free(srv);
        return NULL;
    }

    uintptr_t th = _beginthreadex(NULL, 0, ipc_accept_thread_proc, srv, 0, NULL);
    if (th == 0) {
        CloseHandle(srv->hStopEvent);
        if (srv->pSD) LocalFree(srv->pSD);
        free(srv);
        return NULL;
    }
    srv->hAcceptThread = (HANDLE)th;
    return srv;
}

void ant_ipc_server_stop(AntIpcServer *srv) {
    if (!srv) return;
    InterlockedExchange(&srv->stopping, 1);
    SetEvent(srv->hStopEvent);

    if (srv->hAcceptThread) {
        WaitForSingleObject(srv->hAcceptThread, 5000);
        CloseHandle(srv->hAcceptThread);
        srv->hAcceptThread = NULL;
    }

    /* Wait briefly for active client worker threads to finish */
    for (int i = 0; i < 200; i++) {
        if (InterlockedCompareExchange(&srv->active_workers, 0, 0) == 0) break;
        Sleep(10);
    }

    if (srv->hStopEvent) CloseHandle(srv->hStopEvent);
    if (srv->pSD) LocalFree(srv->pSD);
    free(srv);
}

static HANDLE connect_pipe_with_retry(const wchar_t *pipe_name, DWORD timeout_ms, AntIpcStatus *out_err) {
    ULONGLONG start = GetTickCount64();
    for (;;) {
        HANDLE h = CreateFileW(
            pipe_name,
            GENERIC_READ | GENERIC_WRITE,
            0,
            NULL,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            NULL);
        if (h != INVALID_HANDLE_VALUE) {
            if (out_err) *out_err = ANT_IPC_OK;
            return h;
        }

        DWORD err = GetLastError();
        if (err == ERROR_PIPE_BUSY) {
            ULONGLONG elapsed = GetTickCount64() - start;
            if (elapsed >= timeout_ms) {
                if (out_err) *out_err = ANT_IPC_ERR_TIMEOUT;
                return INVALID_HANDLE_VALUE;
            }
            DWORD rem = (DWORD)(timeout_ms - elapsed);
            WaitNamedPipeW(pipe_name, rem > 500 ? 500 : rem);
            continue;
        }

        if (out_err) *out_err = ANT_IPC_ERR_UNAVAILABLE;
        return INVALID_HANDLE_VALUE;
    }
}

bool ant_ipc_probe_server(const wchar_t *pipe_name, DWORD wait_ms) {
    wchar_t eff_name[256];
    if (pipe_name && pipe_name[0]) {
        ant_wstrcpy(eff_name, 256, pipe_name);
    } else {
        ant_ipc_default_pipe_name(eff_name, 256);
    }
    if (WaitNamedPipeW(eff_name, wait_ms > 0 ? wait_ms : 50)) {
        return true;
    }
    DWORD err = GetLastError();
    if (err == ERROR_SEM_TIMEOUT) {
        /* Pipe exists but busy */
        return true;
    }
    return false;
}

AntIpcStatus ant_ipc_call(const wchar_t *pipe_name,
                          const char *req_json,
                          size_t req_len,
                          DWORD timeout_ms,
                          char **out_resp_json,
                          size_t *out_resp_len) {
    if (out_resp_json) *out_resp_json = NULL;
    if (out_resp_len) *out_resp_len = 0;
    if (!req_json) return ANT_IPC_ERR_PROTOCOL;
    if (req_len == 0) req_len = strlen(req_json);
    if (timeout_ms == 0) timeout_ms = ANT_IPC_DEFAULT_TIMEOUT_MS;

    wchar_t eff_name[256];
    if (pipe_name && pipe_name[0]) {
        ant_wstrcpy(eff_name, 256, pipe_name);
    } else {
        ant_ipc_default_pipe_name(eff_name, 256);
    }

    AntIpcStatus conn_st = ANT_IPC_OK;
    HANDLE hPipe = connect_pipe_with_retry(eff_name, timeout_ms > 2000 ? 2000 : timeout_ms, &conn_st);
    if (hPipe == INVALID_HANDLE_VALUE) {
        return conn_st;
    }

    bool timed_out = false;
    if (!pipe_write_frame(hPipe, req_json, req_len, NULL, timeout_ms, &timed_out)) {
        CloseHandle(hPipe);
        return timed_out ? ANT_IPC_ERR_TIMEOUT : ANT_IPC_ERR_IO;
    }

    char *resp = NULL;
    size_t resp_len = 0;
    if (!pipe_read_frame(hPipe, NULL, timeout_ms, &resp, &resp_len, &timed_out)) {
        CloseHandle(hPipe);
        return timed_out ? ANT_IPC_ERR_TIMEOUT : ANT_IPC_ERR_IO;
    }

    CloseHandle(hPipe);
    if (out_resp_json) {
        *out_resp_json = resp;
    } else {
        free(resp);
    }
    if (out_resp_len) *out_resp_len = resp_len;
    return ANT_IPC_OK;
}
