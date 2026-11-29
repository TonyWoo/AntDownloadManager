#ifndef ANT_UPDATER_H
#define ANT_UPDATER_H

#include "common.h"

typedef struct {
    int major;
    int minor;
    int patch;
    int build;
    bool is_prerelease;
    wchar_t prerelease[32];
} AntSemVer;

typedef struct {
    wchar_t tag_name[64];
    wchar_t release_name[128];
    wchar_t published_at[32];
    wchar_t html_url[ANT_MAX_URL];
    wchar_t release_notes[8192];

    wchar_t asset_name[MAX_PATH];
    wchar_t asset_url[ANT_MAX_URL];
    uint64_t asset_size;
    char asset_sha256[65];

    wchar_t cli_asset_name[MAX_PATH];
    wchar_t cli_asset_url[ANT_MAX_URL];
    uint64_t cli_asset_size;
    char cli_asset_sha256[65];

    wchar_t checksum_url[ANT_MAX_URL];
    wchar_t checksum_asset_name[MAX_PATH];
    bool is_draft;
    bool is_prerelease;
} AntReleaseInfo;

typedef enum {
    ANT_UPD_OK = 0,
    ANT_UPD_ERR_NETWORK = 1,
    ANT_UPD_ERR_HTTP_STATUS = 2,
    ANT_UPD_ERR_RATE_LIMIT = 3,
    ANT_UPD_ERR_NO_RELEASE = 4,
    ANT_UPD_ERR_PARSE = 5,
    ANT_UPD_ERR_NO_ASSET = 6,
    ANT_UPD_ERR_CANCELLED = 7,
    ANT_UPD_ERR_DISK = 8,
    ANT_UPD_ERR_INVALID_BINARY = 9,
    ANT_UPD_ERR_CHECKSUM = 10
} AntUpdateError;

typedef struct {
    AntUpdateError error;
    DWORD http_status;
    DWORD win_error;
    bool has_update;
    AntReleaseInfo info;
} AntUpdateCheckResult;

typedef enum {
    ANT_UPD_PHASE_DOWNLOADING = 0,
    ANT_UPD_PHASE_VERIFYING   = 1
} AntUpdatePhase;

typedef struct {
    AntUpdatePhase phase;
    uint64_t downloaded;
    uint64_t total;
    double speed_bps;
} AntUpdateProgress;

typedef struct {
    AntUpdateError error;
    DWORD http_status;
    DWORD win_error;
    bool checksum_verified;
    bool cli_checksum_verified;
    wchar_t staged_path[MAX_PATH];
    wchar_t staged_cli_path[MAX_PATH];
} AntUpdateDownloadResult;

typedef struct {
    CRITICAL_SECTION lock;
    volatile LONG cancel_flag;
    HINTERNET active_req;
} AntUpdateDownloadCtrl;

typedef void (*AntUpdateProgressFn)(const AntUpdateProgress *prog, void *user);

/* SemVer helpers */
bool ant_version_parse(const wchar_t *str, AntSemVer *out);
int  ant_version_compare(const AntSemVer *a, const AntSemVer *b);
bool ant_version_is_newer(const wchar_t *current_ver, const wchar_t *remote_tag);

/* GitHub Releases JSON parser & binary integrity validator */
bool ant_updater_parse_release_json(const char *json_utf8, AntReleaseInfo *out);
bool ant_updater_validate_pe_file(const wchar_t *file_path);

/* Download cancellation control */
void ant_updater_ctrl_init(AntUpdateDownloadCtrl *ctrl);
void ant_updater_ctrl_destroy(AntUpdateDownloadCtrl *ctrl);
void ant_updater_ctrl_cancel(AntUpdateDownloadCtrl *ctrl);
bool ant_updater_ctrl_is_cancelled(AntUpdateDownloadCtrl *ctrl);

/* Check & download APIs (api_url_opt == NULL uses ANT_BRAND_RELEASES_API) */
bool ant_updater_check_sync(const wchar_t *api_url_opt, const wchar_t *current_ver,
                            AntUpdateCheckResult *out);
bool ant_updater_check_async(HWND notify_hwnd, const wchar_t *api_url_opt, bool silent);

bool ant_updater_download_sync(const AntReleaseInfo *info, const wchar_t *dest_path,
                               AntUpdateDownloadCtrl *ctrl, AntUpdateProgressFn cb, void *user,
                               AntUpdateDownloadResult *out);
bool ant_updater_download_cli_only_sync(const AntReleaseInfo *info, const wchar_t *dest_cli_path,
                                        AntUpdateDownloadCtrl *ctrl, AntUpdateProgressFn cb, void *user,
                                        AntUpdateDownloadResult *out);

/* Self-replace staging, permission probe, apply & cleanup helpers */
void ant_updater_get_stage_path(wchar_t *out, size_t cap);
void ant_updater_get_cli_stage_path(wchar_t *out, size_t cap);
bool ant_updater_is_dir_writable(const wchar_t *exe_path);
bool ant_updater_launch_apply(const wchar_t *staged_exe, DWORD *out_winerr);
bool ant_updater_launch_apply_ex(const wchar_t *helper_exe,
                                 const wchar_t *target_gui_opt,
                                 const wchar_t *staged_cli_opt,
                                 const wchar_t *target_cli_opt,
                                 bool relaunch_gui,
                                 DWORD *out_winerr);
int  ant_updater_run_apply_mode(DWORD old_pid, const wchar_t *target_exe);
int  ant_updater_run_apply_mode_ex(DWORD old_pid,
                                   const wchar_t *target_gui_opt,
                                   const wchar_t *staged_cli_opt,
                                   const wchar_t *target_cli_opt,
                                   bool relaunch_gui);
void ant_updater_run_cleanup_mode(DWORD helper_pid, const wchar_t *staged_exe, const wchar_t *backup_exe);
void ant_updater_run_cleanup_paths(DWORD helper_pid, int count, const wchar_t *const *paths);

/* Localized error text helper */
void ant_updater_format_error(AntUpdateError err, DWORD http_status, DWORD win_error,
                              wchar_t *out, size_t cap);

#endif /* ANT_UPDATER_H */
