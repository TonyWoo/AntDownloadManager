#include "core/sidecar.h"
#include "core/storage.h"
#include "util/url_parser.h"

static AntSidecarConfig g_sc_cfg;
static bool g_sc_lock_init = false;
static CRITICAL_SECTION g_sc_lock;

static void ensure_sc_lock(void) {
    if (!g_sc_lock_init) {
        InitializeCriticalSection(&g_sc_lock);
        g_sc_lock_init = true;
    }
}

void ant_sidecar_configure(const AntSidecarConfig *cfg) {
    if (!cfg) return;
    ensure_sc_lock();
    EnterCriticalSection(&g_sc_lock);
    g_sc_cfg = *cfg;
    LeaveCriticalSection(&g_sc_lock);
    ant_http_set_proxy(cfg->proxy_mode, cfg->proxy_url);
}

void ant_sidecar_get_config(AntSidecarConfig *out) {
    if (!out) return;
    ensure_sc_lock();
    EnterCriticalSection(&g_sc_lock);
    *out = g_sc_cfg;
    LeaveCriticalSection(&g_sc_lock);
}

void ant_sidecar_get_tools_dir(wchar_t *out, size_t cap) {
    wchar_t base[MAX_PATH];
    ant_storage_get_app_data_dir(base, MAX_PATH);
    swprintf(out, cap, L"%ls\\tools", base);
    ant_storage_ensure_dir(out);
}

void ant_sidecar_get_cookies_path(wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    wchar_t base[MAX_PATH];
    ant_storage_get_app_data_dir(base, MAX_PATH);
    swprintf(out, cap, L"%ls\\cookies.txt", base);
}

const wchar_t *ant_sidecar_tool_name(AntSidecarTool tool) {
    switch (tool) {
        case ANT_TOOL_YTDLP:  return L"yt-dlp";
        case ANT_TOOL_FFMPEG: return L"ffmpeg";
        case ANT_TOOL_DENO:   return L"deno";
        default:              return L"tool";
    }
}

const wchar_t *ant_sidecar_tool_exe(AntSidecarTool tool) {
    switch (tool) {
        case ANT_TOOL_YTDLP:  return L"yt-dlp.exe";
        case ANT_TOOL_FFMPEG: return L"ffmpeg.exe";
        case ANT_TOOL_DENO:   return L"deno.exe";
        default:              return L"";
    }
}

static bool file_exists_non_dir(const wchar_t *path) {
    if (!path || !path[0]) return false;
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool ant_sidecar_find_tool(AntSidecarTool tool, wchar_t *out_path, size_t cap, AntToolSource *out_src) {
    if (out_path && cap > 0) out_path[0] = L'\0';
    if (out_src) *out_src = ANT_TOOL_SRC_MISSING;
    if (tool < 0 || tool >= ANT_TOOL_COUNT) return false;

    const wchar_t *exe = ant_sidecar_tool_exe(tool);
    AntSidecarConfig cfg;
    ant_sidecar_get_config(&cfg);

    /* 1. Custom path configured in settings.ini */
    if (cfg.custom_paths[tool][0] && file_exists_non_dir(cfg.custom_paths[tool])) {
        if (out_path) ant_wstrcpy(out_path, cap, cfg.custom_paths[tool]);
        if (out_src) *out_src = ANT_TOOL_SRC_CUSTOM;
        return true;
    }

    /* 2. Local app data tools dir: %LOCALAPPDATA%\AntGet\tools\ */
    wchar_t tools_dir[MAX_PATH];
    ant_sidecar_get_tools_dir(tools_dir, MAX_PATH);
    wchar_t cand[MAX_PATH];
    swprintf(cand, MAX_PATH, L"%ls\\%ls", tools_dir, exe);
    if (file_exists_non_dir(cand)) {
        if (out_path) ant_wstrcpy(out_path, cap, cand);
        if (out_src) *out_src = ANT_TOOL_SRC_LOCAL;
        return true;
    }
    if (tool == ANT_TOOL_YTDLP) {
        swprintf(cand, MAX_PATH, L"%ls\\yt-dlp\\yt-dlp.exe", tools_dir);
        if (file_exists_non_dir(cand)) {
            if (out_path) ant_wstrcpy(out_path, cap, cand);
            if (out_src) *out_src = ANT_TOOL_SRC_LOCAL;
            return true;
        }
    }

    /* 3. Bundled alongside AntGet.exe */
    wchar_t exe_dir[MAX_PATH] = {0};
    if (GetModuleFileNameW(NULL, exe_dir, MAX_PATH) > 0) {
        wchar_t *sl = wcsrchr(exe_dir, L'\\');
        if (sl) *sl = L'\0';
        swprintf(cand, MAX_PATH, L"%ls\\tools\\%ls", exe_dir, exe);
        if (file_exists_non_dir(cand)) {
            if (out_path) ant_wstrcpy(out_path, cap, cand);
            if (out_src) *out_src = ANT_TOOL_SRC_BUNDLED;
            return true;
        }
        swprintf(cand, MAX_PATH, L"%ls\\%ls", exe_dir, exe);
        if (file_exists_non_dir(cand)) {
            if (out_path) ant_wstrcpy(out_path, cap, cand);
            if (out_src) *out_src = ANT_TOOL_SRC_BUNDLED;
            return true;
        }
    }

    /* 4. System PATH */
    wchar_t found[MAX_PATH] = {0};
    DWORD n = SearchPathW(NULL, exe, NULL, MAX_PATH, found, NULL);
    if (n > 0 && n < MAX_PATH && file_exists_non_dir(found)) {
        if (out_path) ant_wstrcpy(out_path, cap, found);
        if (out_src) *out_src = ANT_TOOL_SRC_PATH;
        return true;
    }

    /* Extra standard install location for deno (%USERPROFILE%\.deno\bin\deno.exe) */
    if (tool == ANT_TOOL_DENO) {
        wchar_t profile[MAX_PATH] = {0};
        if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) > 0) {
            swprintf(cand, MAX_PATH, L"%ls\\.deno\\bin\\deno.exe", profile);
            if (file_exists_non_dir(cand)) {
                if (out_path) ant_wstrcpy(out_path, cap, cand);
                if (out_src) *out_src = ANT_TOOL_SRC_PATH;
                return true;
            }
        }
    }

    return false;
}

static HANDLE create_kill_on_close_job(void) {
    HANDLE hJob = CreateJobObjectW(NULL, NULL);
    if (!hJob) return NULL;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
    memset(&jeli, 0, sizeof(jeli));
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli))) {
        CloseHandle(hJob);
        return NULL;
    }
    return hJob;
}

typedef struct {
    HANDLE  hPipe;
    char   *buf;
    size_t  len;
    size_t  cap;
    size_t  max_bytes;
} PipeReaderArgs;

static unsigned __stdcall pipe_reader_thread(void *param) {
    PipeReaderArgs *a = (PipeReaderArgs *)param;
    a->cap = 4096;
    a->buf = (char *)malloc(a->cap + 1);
    a->len = 0;
    if (!a->buf) return 0;
    a->buf[0] = '\0';

    char tmp[4096];
    for (;;) {
        DWORD rd = 0;
        if (!ReadFile(a->hPipe, tmp, sizeof(tmp), &rd, NULL) || rd == 0) break;
        if (a->len + rd > a->max_bytes) {
            rd = (a->max_bytes > a->len) ? (DWORD)(a->max_bytes - a->len) : 0;
        }
        if (rd > 0) {
            if (a->len + rd + 1 > a->cap) {
                size_t nc = a->cap * 2;
                while (nc < a->len + rd + 1) nc *= 2;
                char *nb = (char *)realloc(a->buf, nc);
                if (!nb) break;
                a->buf = nb;
                a->cap = nc;
            }
            memcpy(a->buf + a->len, tmp, rd);
            a->len += rd;
            a->buf[a->len] = '\0';
        }
    }
    return 0;
}

bool ant_sidecar_run_capture(const wchar_t *cmdline, const wchar_t *work_dir,
                             DWORD timeout_ms, volatile LONG *cancel_flag,
                             char **out_stdout, size_t *out_stdout_len,
                             char **out_stderr, size_t *out_stderr_len,
                             DWORD *out_exit_code) {
    if (out_stdout) *out_stdout = NULL;
    if (out_stdout_len) *out_stdout_len = 0;
    if (out_stderr) *out_stderr = NULL;
    if (out_stderr_len) *out_stderr_len = 0;
    if (out_exit_code) *out_exit_code = (DWORD)-1;
    if (!cmdline || !cmdline[0]) return false;

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRd = NULL, hOutWr = NULL;
    HANDLE hErrRd = NULL, hErrWr = NULL;
    if (!CreatePipe(&hOutRd, &hOutWr, &sa, 0)) return false;
    if (!CreatePipe(&hErrRd, &hErrWr, &sa, 0)) {
        CloseHandle(hOutRd); CloseHandle(hOutWr);
        return false;
    }
    SetHandleInformation(hOutRd, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(hErrRd, HANDLE_FLAG_INHERIT, 0);

    size_t clen = wcslen(cmdline) + 1;
    wchar_t *mut_cmd = (wchar_t *)malloc(clen * sizeof(wchar_t));
    if (!mut_cmd) {
        CloseHandle(hOutRd); CloseHandle(hOutWr);
        CloseHandle(hErrRd); CloseHandle(hErrWr);
        return false;
    }
    memcpy(mut_cmd, cmdline, clen * sizeof(wchar_t));

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = hOutWr;
    si.hStdError = hErrWr;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    HANDLE hJob = create_kill_on_close_job();
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    BOOL ok = CreateProcessW(NULL, mut_cmd, NULL, NULL, TRUE, flags, NULL, work_dir, &si, &pi);
    free(mut_cmd);
    CloseHandle(hOutWr);
    CloseHandle(hErrWr);

    if (!ok) {
        if (hJob) CloseHandle(hJob);
        CloseHandle(hOutRd);
        CloseHandle(hErrRd);
        return false;
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
    ResumeThread(pi.hThread);

    PipeReaderArgs out_args = { .hPipe = hOutRd, .max_bytes = 32U * 1024U * 1024U };
    PipeReaderArgs err_args = { .hPipe = hErrRd, .max_bytes = 2U * 1024U * 1024U };
    HANDLE hOutThr = (HANDLE)_beginthreadex(NULL, 0, pipe_reader_thread, &out_args, 0, NULL);
    HANDLE hErrThr = (HANDLE)_beginthreadex(NULL, 0, pipe_reader_thread, &err_args, 0, NULL);

    ULONGLONG start_tick = GetTickCount64();
    bool timed_out_or_cancelled = false;
    for (;;) {
        DWORD wr = WaitForSingleObject(pi.hProcess, 100);
        if (wr == WAIT_OBJECT_0) break;
        if (cancel_flag && InterlockedCompareExchange(cancel_flag, 0, 0) != 0) {
            timed_out_or_cancelled = true;
            break;
        }
        if (timeout_ms > 0 && (GetTickCount64() - start_tick) >= (ULONGLONG)timeout_ms) {
            timed_out_or_cancelled = true;
            break;
        }
    }

    if (timed_out_or_cancelled) {
        if (hJob) TerminateJobObject(hJob, 1);
        else TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 3000);
    }

    DWORD exit_code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    if (out_exit_code) *out_exit_code = exit_code;

    if (hOutThr) { WaitForSingleObject(hOutThr, 5000); CloseHandle(hOutThr); }
    if (hErrThr) { WaitForSingleObject(hErrThr, 5000); CloseHandle(hErrThr); }

    CloseHandle(hOutRd);
    CloseHandle(hErrRd);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (hJob) CloseHandle(hJob);

    if (out_stdout) { *out_stdout = out_args.buf; } else { free(out_args.buf); }
    if (out_stdout_len) *out_stdout_len = out_args.len;
    if (out_stderr) { *out_stderr = err_args.buf; } else { free(err_args.buf); }
    if (out_stderr_len) *out_stderr_len = err_args.len;

    return !timed_out_or_cancelled;
}

bool ant_sidecar_spawn(const wchar_t *cmdline, const wchar_t *work_dir,
                       bool merge_stderr, bool new_proc_group,
                       AntSidecarProc *out) {
    if (!cmdline || !out) return false;
    memset(out, 0, sizeof(*out));

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hOutRd = NULL, hOutWr = NULL;
    if (!CreatePipe(&hOutRd, &hOutWr, &sa, 0)) return false;
    SetHandleInformation(hOutRd, HANDLE_FLAG_INHERIT, 0);

    HANDLE hErrWr = NULL;
    if (merge_stderr) {
        DuplicateHandle(GetCurrentProcess(), hOutWr, GetCurrentProcess(), &hErrWr,
                        0, TRUE, DUPLICATE_SAME_ACCESS);
    }

    size_t clen = wcslen(cmdline) + 1;
    wchar_t *mut_cmd = (wchar_t *)malloc(clen * sizeof(wchar_t));
    if (!mut_cmd) {
        CloseHandle(hOutRd); CloseHandle(hOutWr);
        if (hErrWr) CloseHandle(hErrWr);
        return false;
    }
    memcpy(mut_cmd, cmdline, clen * sizeof(wchar_t));

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hOutWr;
    si.hStdError = merge_stderr ? hErrWr : hOutWr;

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    HANDLE hJob = create_kill_on_close_job();
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    if (new_proc_group) flags |= CREATE_NEW_PROCESS_GROUP;

    BOOL ok = CreateProcessW(NULL, mut_cmd, NULL, NULL, TRUE, flags, NULL, work_dir, &si, &pi);
    free(mut_cmd);
    CloseHandle(hOutWr);
    if (hErrWr) CloseHandle(hErrWr);

    if (!ok) {
        if (hJob) CloseHandle(hJob);
        CloseHandle(hOutRd);
        return false;
    }

    if (hJob) AssignProcessToJobObject(hJob, pi.hProcess);
    ResumeThread(pi.hThread);

    out->hProcess = pi.hProcess;
    out->hThread = pi.hThread;
    out->hJob = hJob;
    out->hStdoutRead = hOutRd;
    out->pid = pi.dwProcessId;
    return true;
}

bool ant_sidecar_send_ctrl_break(AntSidecarProc *proc) {
    if (!proc || proc->pid == 0) return false;
    return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, proc->pid) != FALSE;
}

void ant_sidecar_terminate(AntSidecarProc *proc) {
    if (!proc) return;
    if (proc->hJob) {
        TerminateJobObject(proc->hJob, 1);
    } else if (proc->hProcess) {
        TerminateProcess(proc->hProcess, 1);
    }
}

void ant_sidecar_close(AntSidecarProc *proc) {
    if (!proc) return;
    if (proc->hStdoutRead) { CloseHandle(proc->hStdoutRead); proc->hStdoutRead = NULL; }
    if (proc->hThread)     { CloseHandle(proc->hThread);     proc->hThread = NULL; }
    if (proc->hProcess)    { CloseHandle(proc->hProcess);    proc->hProcess = NULL; }
    if (proc->hJob)        { CloseHandle(proc->hJob);        proc->hJob = NULL; }
    proc->pid = 0;
}

bool ant_sidecar_get_version(AntSidecarTool tool, wchar_t *out_ver, size_t cap) {
    if (!out_ver || cap == 0) return false;
    out_ver[0] = L'\0';
    wchar_t path[MAX_PATH] = {0};
    if (!ant_sidecar_find_tool(tool, path, MAX_PATH, NULL)) return false;

    wchar_t cmd[MAX_PATH + 64];
    if (tool == ANT_TOOL_FFMPEG) {
        swprintf(cmd, MAX_PATH + 64, L"\"%ls\" -version", path);
    } else {
        swprintf(cmd, MAX_PATH + 64, L"\"%ls\" --version", path);
    }

    char *out = NULL;
    size_t out_len = 0;
    DWORD exit_code = 1;
    if (!ant_sidecar_run_capture(cmd, NULL, 5000, NULL, &out, &out_len, NULL, NULL, &exit_code)) {
        free(out);
        return false;
    }

    bool ok = false;
    if (exit_code == 0 && out && out[0]) {
        /* First line trimmed */
        char *nl = strpbrk(out, "\r\n");
        if (nl) *nl = '\0';
        /* Shorten verbose ffmpeg header "ffmpeg version N-12345..." -> "N-12345..." */
        const char *ver_s = out;
        if (tool == ANT_TOOL_FFMPEG && strncmp(out, "ffmpeg version ", 15) == 0) {
            ver_s = out + 15;
            char *sp = strchr((char *)ver_s, ' ');
            if (sp) *sp = '\0';
        } else if (tool == ANT_TOOL_DENO && strncmp(out, "deno ", 5) == 0) {
            ver_s = out + 5;
            char *sp = strchr((char *)ver_s, ' ');
            if (sp) *sp = '\0';
        }
        ant_utf8_to_wide(ver_s, out_ver, cap);
        ok = (out_ver[0] != L'\0');
    }
    free(out);
    return ok;
}

bool ant_sidecar_ffmpeg_remux(const wchar_t *in_video, const wchar_t *in_audio_opt,
                              const wchar_t *out_mp4, volatile LONG *cancel_flag,
                              wchar_t *err_out, size_t err_cap) {
    wchar_t ffmpeg_path[MAX_PATH] = {0};
    if (!ant_sidecar_find_tool(ANT_TOOL_FFMPEG, ffmpeg_path, MAX_PATH, NULL)) {
        if (err_out) ant_wstrcpy(err_out, err_cap, L"ffmpeg not found");
        return false;
    }

    wchar_t cmd[MAX_PATH * 4 + 256];
    if (in_audio_opt && in_audio_opt[0]) {
        swprintf(cmd, MAX_PATH * 4 + 256,
                 L"\"%ls\" -y -loglevel error -i \"%ls\" -i \"%ls\" -c copy -movflags +faststart \"%ls\"",
                 ffmpeg_path, in_video, in_audio_opt, out_mp4);
    } else {
        swprintf(cmd, MAX_PATH * 4 + 256,
                 L"\"%ls\" -y -loglevel error -i \"%ls\" -c copy -movflags +faststart \"%ls\"",
                 ffmpeg_path, in_video, out_mp4);
    }

    char *err_buf = NULL;
    DWORD exit_code = 1;
    bool ran = ant_sidecar_run_capture(cmd, NULL, 300000, cancel_flag,
                                       NULL, NULL, &err_buf, NULL, &exit_code);
    if (!ran || exit_code != 0) {
        if (err_out) {
            if (err_buf && err_buf[0]) ant_utf8_to_wide(err_buf, err_out, err_cap);
            else swprintf(err_out, err_cap, L"ffmpeg remux failed (code %lu)", exit_code);
        }
        free(err_buf);
        return false;
    }
    free(err_buf);
    return file_exists_non_dir(out_mp4);
}

typedef struct {
    AntToolDownloadCb cb;
    void             *user;
    const wchar_t    *stage;
} ToolDlCtx;

static void tool_dl_progress(uint64_t done, uint64_t total, void *user) {
    ToolDlCtx *c = (ToolDlCtx *)user;
    if (c && c->cb) c->cb(c->stage, done, total, c->user);
}

static bool extract_zip_builtin(const wchar_t *zip_path, const wchar_t *dest_dir,
                                volatile LONG *cancel_flag) {
    ant_storage_ensure_dir(dest_dir);

    /* Try Windows 10/11 built-in tar.exe first (fast, zero startup overhead) */
    wchar_t cmd[MAX_PATH * 3 + 128];
    swprintf(cmd, MAX_PATH * 3 + 128, L"tar.exe -xf \"%ls\" -C \"%ls\"", zip_path, dest_dir);
    DWORD exit_code = 1;
    if (ant_sidecar_run_capture(cmd, NULL, 180000, cancel_flag, NULL, NULL, NULL, NULL, &exit_code) &&
        exit_code == 0) {
        return true;
    }

    /* Fallback to PowerShell Expand-Archive (Windows 7+/10+) */
    swprintf(cmd, MAX_PATH * 3 + 128,
             L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath '%ls' -DestinationPath '%ls' -Force\"",
             zip_path, dest_dir);
    exit_code = 1;
    return ant_sidecar_run_capture(cmd, NULL, 180000, cancel_flag, NULL, NULL, NULL, NULL, &exit_code) &&
           exit_code == 0;
}

static bool find_file_recursive(const wchar_t *dir, const wchar_t *filename, wchar_t *out, size_t cap) {
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        wchar_t full[MAX_PATH];
        swprintf(full, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (find_file_recursive(full, filename, out, cap)) {
                found = true;
                break;
            }
        } else if (_wcsicmp(fd.cFileName, filename) == 0) {
            ant_wstrcpy(out, cap, full);
            found = true;
            break;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

static void remove_dir_recursive(const wchar_t *dir) {
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t full[MAX_PATH];
            swprintf(full, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                remove_dir_recursive(full);
            } else {
                DeleteFileW(full);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

bool ant_sidecar_download_tool(AntSidecarTool tool, volatile LONG *cancel_flag,
                               AntToolDownloadCb cb, void *user,
                               wchar_t *err_out, size_t err_cap) {
    if (err_out && err_cap > 0) err_out[0] = L'\0';
    wchar_t tools_dir[MAX_PATH];
    ant_sidecar_get_tools_dir(tools_dir, MAX_PATH);

    ToolDlCtx ctx = { .cb = cb, .user = user, .stage = L"Downloading" };

    if (tool == ANT_TOOL_YTDLP) {
        wchar_t dest[MAX_PATH];
        swprintf(dest, MAX_PATH, L"%ls\\yt-dlp.exe", tools_dir);
        return ant_http_download_file(
            L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe",
            dest, cancel_flag, tool_dl_progress, &ctx, err_out, err_cap);
    }

    if (tool == ANT_TOOL_DENO) {
        wchar_t zip_path[MAX_PATH], tmp_dir[MAX_PATH], found[MAX_PATH], dest[MAX_PATH];
        swprintf(zip_path, MAX_PATH, L"%ls\\_deno_dl.zip", tools_dir);
        swprintf(tmp_dir, MAX_PATH, L"%ls\\_deno_ext", tools_dir);
        swprintf(dest, MAX_PATH, L"%ls\\deno.exe", tools_dir);

        if (!ant_http_download_file(
                L"https://github.com/denoland/deno/releases/latest/download/deno-x86_64-pc-windows-msvc.zip",
                zip_path, cancel_flag, tool_dl_progress, &ctx, err_out, err_cap)) {
            return false;
        }
        if (cb) cb(L"Extracting", 0, 0, user);
        remove_dir_recursive(tmp_dir);
        bool ok = extract_zip_builtin(zip_path, tmp_dir, cancel_flag) &&
                  find_file_recursive(tmp_dir, L"deno.exe", found, MAX_PATH) &&
                  MoveFileExW(found, dest, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        DeleteFileW(zip_path);
        remove_dir_recursive(tmp_dir);
        if (!ok && err_out && !err_out[0]) ant_wstrcpy(err_out, err_cap, L"Failed to extract deno.exe");
        return ok;
    }

    if (tool == ANT_TOOL_FFMPEG) {
        wchar_t zip_path[MAX_PATH], tmp_dir[MAX_PATH], found[MAX_PATH], dest[MAX_PATH];
        swprintf(zip_path, MAX_PATH, L"%ls\\_ffmpeg_dl.zip", tools_dir);
        swprintf(tmp_dir, MAX_PATH, L"%ls\\_ffmpeg_ext", tools_dir);
        swprintf(dest, MAX_PATH, L"%ls\\ffmpeg.exe", tools_dir);

        bool dl_ok = ant_http_download_file(
            L"https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip",
            zip_path, cancel_flag, tool_dl_progress, &ctx, err_out, err_cap);
        if (!dl_ok && (!cancel_flag || InterlockedCompareExchange(cancel_flag, 0, 0) == 0)) {
            dl_ok = ant_http_download_file(
                L"https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip",
                zip_path, cancel_flag, tool_dl_progress, &ctx, err_out, err_cap);
        }
        if (!dl_ok) return false;

        if (cb) cb(L"Extracting", 0, 0, user);
        remove_dir_recursive(tmp_dir);
        bool ok = extract_zip_builtin(zip_path, tmp_dir, cancel_flag) &&
                  find_file_recursive(tmp_dir, L"ffmpeg.exe", found, MAX_PATH) &&
                  MoveFileExW(found, dest, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (ok) {
            wchar_t ffprobe_src[MAX_PATH], ffprobe_dst[MAX_PATH];
            if (find_file_recursive(tmp_dir, L"ffprobe.exe", ffprobe_src, MAX_PATH)) {
                swprintf(ffprobe_dst, MAX_PATH, L"%ls\\ffprobe.exe", tools_dir);
                MoveFileExW(ffprobe_src, ffprobe_dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            }
        }
        DeleteFileW(zip_path);
        remove_dir_recursive(tmp_dir);
        if (!ok && err_out && !err_out[0]) ant_wstrcpy(err_out, err_cap, L"Failed to extract ffmpeg.exe");
        return ok;
    }

    return false;
}
