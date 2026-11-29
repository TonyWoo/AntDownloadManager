#ifndef ANT_SIDECAR_H
#define ANT_SIDECAR_H

#include "common.h"
#include "core/http_client.h"

typedef enum {
    ANT_TOOL_YTDLP  = 0,
    ANT_TOOL_FFMPEG = 1,
    ANT_TOOL_DENO   = 2,
    ANT_TOOL_COUNT  = 3
} AntSidecarTool;

typedef enum {
    ANT_TOOL_SRC_MISSING = 0,
    ANT_TOOL_SRC_CUSTOM  = 1,
    ANT_TOOL_SRC_LOCAL   = 2, /* %LOCALAPPDATA%\AntGet\tools\ */
    ANT_TOOL_SRC_BUNDLED = 3, /* <exe_dir>\tools\ or <exe_dir>\ */
    ANT_TOOL_SRC_PATH    = 4  /* System PATH or user bin */
} AntToolSource;

typedef enum {
    ANT_COOKIE_NONE    = 0,
    ANT_COOKIE_FILE    = 1, /* Netscape cookies.txt */
    ANT_COOKIE_FIREFOX = 2, /* --cookies-from-browser firefox */
    ANT_COOKIE_EDGE    = 3, /* --cookies-from-browser edge */
    ANT_COOKIE_CHROME  = 4  /* --cookies-from-browser chrome */
} AntCookieMode;

typedef struct {
    wchar_t       custom_paths[ANT_TOOL_COUNT][MAX_PATH];
    AntProxyMode  proxy_mode;
    wchar_t       proxy_url[256];
    AntCookieMode cookie_mode;
    wchar_t       cookie_file[MAX_PATH];
} AntSidecarConfig;

typedef struct {
    HANDLE hProcess;
    HANDLE hThread;
    HANDLE hJob;
    HANDLE hStdoutRead;
    DWORD  pid;
} AntSidecarProc;

typedef void (*AntToolDownloadCb)(const wchar_t *stage, uint64_t downloaded, uint64_t total, void *user);

void ant_sidecar_configure(const AntSidecarConfig *cfg);
void ant_sidecar_get_config(AntSidecarConfig *out);
void ant_sidecar_get_tools_dir(wchar_t *out, size_t cap);
void ant_sidecar_get_cookies_path(wchar_t *out, size_t cap);

const wchar_t *ant_sidecar_tool_name(AntSidecarTool tool);
const wchar_t *ant_sidecar_tool_exe(AntSidecarTool tool);

bool ant_sidecar_find_tool(AntSidecarTool tool, wchar_t *out_path, size_t cap, AntToolSource *out_src);
bool ant_sidecar_get_version(AntSidecarTool tool, wchar_t *out_ver, size_t cap);

/* Run command hidden inside Job Object and capture UTF-8 stdout + stderr */
bool ant_sidecar_run_capture(const wchar_t *cmdline, const wchar_t *work_dir,
                             DWORD timeout_ms, volatile LONG *cancel_flag,
                             char **out_stdout, size_t *out_stdout_len,
                             char **out_stderr, size_t *out_stderr_len,
                             DWORD *out_exit_code);

/* Spawn streaming process inside Job Object (reading stdout line-by-line) */
bool ant_sidecar_spawn(const wchar_t *cmdline, const wchar_t *work_dir,
                       bool merge_stderr, bool new_proc_group,
                       AntSidecarProc *out);
bool ant_sidecar_send_ctrl_break(AntSidecarProc *proc);
void ant_sidecar_terminate(AntSidecarProc *proc);
void ant_sidecar_close(AntSidecarProc *proc);

/* Lossless remux using ffmpeg -c copy (returns false if ffmpeg missing or failed) */
bool ant_sidecar_ffmpeg_remux(const wchar_t *in_video, const wchar_t *in_audio_opt,
                              const wchar_t *out_mp4, volatile LONG *cancel_flag,
                              wchar_t *err_out, size_t err_cap);

/* One-click download & install tool into %LOCALAPPDATA%\AntGet\tools\ */
bool ant_sidecar_download_tool(AntSidecarTool tool, volatile LONG *cancel_flag,
                               AntToolDownloadCb cb, void *user,
                               wchar_t *err_out, size_t err_cap);

#endif /* ANT_SIDECAR_H */
