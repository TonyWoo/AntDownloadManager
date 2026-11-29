#include "cli/cli_cmd.h"
#include "util/url_parser.h"
#include "core/updater.h"
#include "resource.h"
#include <io.h>

static void print_utf8_bytes(FILE *fp, const char *s) {
    if (!s) return;
    fputs(s, fp);
}

static void print_cli_error(bool json_output, int exit_code, const char *kind, const char *msg) {
    if (json_output) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 256);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", false);
        ant_jb_key(&jb, "error");
        ant_jb_obj_begin(&jb);
        ant_jb_kv_i64(&jb, "exit_code", exit_code);
        ant_jb_kv_str(&jb, "kind", kind ? kind : "error");
        ant_jb_kv_str(&jb, "message", msg ? msg : "unknown error");
        ant_jb_obj_end(&jb);
        ant_jb_obj_end(&jb);
        char *out = ant_jb_detach(&jb, NULL);
        if (out) {
            printf("%s\n", out);
            free(out);
        }
    } else {
        fprintf(stderr, "Error: %s\n", msg ? msg : "unknown error");
    }
}

static int exit_code_for_rpc_error(int64_t code) {
    if (code == ANT_RPC_ERR_NOT_FOUND)       return ANT_EXIT_NOT_FOUND;
    if (code == ANT_RPC_ERR_INVALID_PARAMS ||
        code == ANT_RPC_ERR_UNSUPPORTED_URL) return ANT_EXIT_INVALID_ARGS;
    return ANT_EXIT_ERROR;
}

static int exit_code_for_ipc_status(AntIpcStatus st) {
    if (st == ANT_IPC_ERR_UNAVAILABLE || st == ANT_IPC_ERR_TIMEOUT) return ANT_EXIT_IPC_UNAVAILABLE;
    return ANT_EXIT_ERROR;
}

static bool parse_u32_arg(const wchar_t *w, uint32_t *out) {
    if (!w || !w[0] || !out) return false;
    wchar_t *endp = NULL;
    unsigned long v = wcstoul(w, &endp, 10);
    if (!endp || *endp != L'\0' || v == 0) return false;
    *out = (uint32_t)v;
    return true;
}

static bool parse_i32_arg(const wchar_t *w, int *out) {
    if (!w || !w[0] || !out) return false;
    wchar_t *endp = NULL;
    long v = wcstol(w, &endp, 10);
    if (!endp || *endp != L'\0') return false;
    *out = (int)v;
    return true;
}

static void format_bytes_a(uint64_t bytes, char *out, size_t cap) {
    wchar_t wb[32];
    ant_format_bytes(bytes, wb, 32);
    ant_wide_to_utf8(wb, out, cap);
}

static void format_speed_a(double bps, char *out, size_t cap) {
    wchar_t wb[32];
    ant_format_speed(bps, wb, 32);
    ant_wide_to_utf8(wb, out, cap);
}

static void format_eta_a(uint64_t sec, char *out, size_t cap) {
    wchar_t wb[32];
    ant_format_eta(sec, wb, 32);
    ant_wide_to_utf8(wb, out, cap);
}

static AntCliMode resolve_mode(const AntCliGlobalOpts *gopts, AntCliMode default_mode) {
    if (gopts->force_standalone) return ANT_CLI_MODE_STANDALONE;
    if (gopts->force_ipc)        return ANT_CLI_MODE_IPC_ONLY;
    return default_mode;
}

typedef struct {
    bool is_tty;
    bool printed_any;
} ProgressCtx;

static void on_progress_tick(const AntJsonVal *task_obj, void *ctx) {
    ProgressCtx *pc = (ProgressCtx *)ctx;
    if (!pc || !task_obj) return;

    const char *status = ant_json_get_str(task_obj, "status", "");
    uint64_t dl = 0, tot = 0, eta = 0;
    int64_t act_thr = 0, cfg_thr = 0;
    ant_json_get_u64(task_obj, "downloaded_bytes", &dl);
    ant_json_get_u64(task_obj, "total_size", &tot);
    ant_json_get_u64(task_obj, "eta_seconds", &eta);
    ant_json_get_i64(task_obj, "active_threads", &act_thr);
    ant_json_get_i64(task_obj, "configured_threads", &cfg_thr);

    const AntJsonVal *vpct = ant_json_obj_get(task_obj, "progress_percent");
    const AntJsonVal *vspd = ant_json_obj_get(task_obj, "speed_bps");
    double pct = (vpct && vpct->type == ANT_JSON_NUMBER) ? vpct->num : 0.0;
    double spd = (vspd && vspd->type == ANT_JSON_NUMBER) ? vspd->num : 0.0;

    char s_dl[32], s_tot[32], s_spd[32], s_eta[32];
    format_bytes_a(dl, s_dl, sizeof(s_dl));
    if (tot > 0) format_bytes_a(tot, s_tot, sizeof(s_tot));
    else ant_strcpy(s_tot, sizeof(s_tot), "?");
    format_speed_a(spd, s_spd, sizeof(s_spd));
    format_eta_a(eta, s_eta, sizeof(s_eta));

    if (pc->is_tty) {
        fprintf(stderr, "\r[%5.1f%%] %s / %s | %s | ETA %s | %lld/%lld thr | %-11s",
                pct, s_dl, s_tot, s_spd, s_eta,
                (long long)act_thr, (long long)cfg_thr, status);
        fflush(stderr);
        pc->printed_any = true;
    }
}

static void print_task_detail_human(const AntJsonVal *t, bool show_segments, bool show_threads) {
    if (!t) return;
    uint64_t id = 0, dl = 0, tot = 0, lim = 0, eta = 0;
    int64_t act = 0, cfg = 0, segs = 0;
    bool range = false;
    ant_json_get_u64(t, "id", &id);
    ant_json_get_u64(t, "downloaded_bytes", &dl);
    ant_json_get_u64(t, "total_size", &tot);
    ant_json_get_u64(t, "speed_limit_bps", &lim);
    ant_json_get_u64(t, "eta_seconds", &eta);
    ant_json_get_i64(t, "active_threads", &act);
    ant_json_get_i64(t, "configured_threads", &cfg);
    ant_json_get_i64(t, "segment_count", &segs);
    ant_json_get_bool(t, "supports_range", &range);

    const AntJsonVal *vpct = ant_json_obj_get(t, "progress_percent");
    const AntJsonVal *vspd = ant_json_obj_get(t, "speed_bps");
    double pct = (vpct && vpct->type == ANT_JSON_NUMBER) ? vpct->num : 0.0;
    double spd = (vspd && vspd->type == ANT_JSON_NUMBER) ? vspd->num : 0.0;

    char s_dl[32], s_tot[32], s_spd[32], s_eta[32], s_lim[32];
    format_bytes_a(dl, s_dl, sizeof(s_dl));
    if (tot > 0) format_bytes_a(tot, s_tot, sizeof(s_tot));
    else ant_strcpy(s_tot, sizeof(s_tot), "unknown");
    format_speed_a(spd, s_spd, sizeof(s_spd));
    format_eta_a(eta, s_eta, sizeof(s_eta));
    if (lim > 0) format_speed_a((double)lim, s_lim, sizeof(s_lim));
    else ant_strcpy(s_lim, sizeof(s_lim), "unlimited");

    printf("ID:         %llu\n", (unsigned long long)id);
    printf("Protocol:   %s\n", ant_json_get_str(t, "protocol", ""));
    printf("Status:     %s\n", ant_json_get_str(t, "status", ""));
    printf("Filename:   %s\n", ant_json_get_str(t, "filename", ""));
    printf("Path:       %s\n", ant_json_get_str(t, "full_path", ""));
    printf("URL:        %s\n", ant_json_get_str(t, "url", ""));
    printf("Progress:   %.1f%% (%s / %s)\n", pct, s_dl, s_tot);
    printf("Speed:      %s (limit: %s, ETA: %s)\n", s_spd, s_lim, s_eta);
    printf("Threads:    %lld / %lld (range: %s, segments: %lld)\n",
           (long long)act, (long long)cfg, range ? "yes" : "no", (long long)segs);
    const char *err = ant_json_get_str(t, "error", "");
    if (err && err[0]) printf("Error:      %s\n", err);

    if (show_segments) {
        const AntJsonVal *arr = ant_json_obj_get(t, "segments");
        if (arr && arr->type == ANT_JSON_ARRAY && arr->count > 0) {
            printf("\nSegments (%llu):\n", (unsigned long long)arr->count);
            for (size_t i = 0; i < arr->count; i++) {
                const AntJsonVal *s = arr->items[i];
                uint64_t sid = 0, so = 0, co = 0, eo = 0;
                int64_t owner = -1;
                ant_json_get_u64(s, "id", &sid);
                ant_json_get_u64(s, "start_offset", &so);
                ant_json_get_u64(s, "current_offset", &co);
                bool has_end = ant_json_get_u64(s, "end_offset", &eo);
                ant_json_get_i64(s, "owner_thread", &owner);
                char end_str[32];
                if (has_end) snprintf(end_str, sizeof(end_str), "%llu", (unsigned long long)eo);
                else ant_strcpy(end_str, sizeof(end_str), "inf");
                printf("  #%02llu [%-7s] %llu -> %llu / %s (thr=%lld)\n",
                       (unsigned long long)sid,
                       ant_json_get_str(s, "state", ""),
                       (unsigned long long)so,
                       (unsigned long long)co,
                       end_str,
                       (long long)owner);
            }
        }
    }

    if (show_threads) {
        const AntJsonVal *arr = ant_json_obj_get(t, "threads");
        if (arr && arr->type == ANT_JSON_ARRAY && arr->count > 0) {
            printf("\nThreads (%llu):\n", (unsigned long long)arr->count);
            for (size_t i = 0; i < arr->count; i++) {
                const AntJsonVal *th = arr->items[i];
                int64_t idx = 0, seg = -1, retries = 0;
                uint64_t bytes = 0;
                ant_json_get_i64(th, "index", &idx);
                ant_json_get_i64(th, "active_segment", &seg);
                ant_json_get_i64(th, "retry_count", &retries);
                ant_json_get_u64(th, "total_bytes", &bytes);
                const AntJsonVal *ts = ant_json_obj_get(th, "speed_bps");
                double tspd = (ts && ts->type == ANT_JSON_NUMBER) ? ts->num : 0.0;
                char bs[32], ss[32];
                format_bytes_a(bytes, bs, sizeof(bs));
                format_speed_a(tspd, ss, sizeof(ss));
                printf("  Ant #%02lld [%-11s] seg=%lld | %s | %s | retries=%lld | %s\n",
                       (long long)(idx + 1),
                       ant_json_get_str(th, "state", ""),
                       (long long)seg, bs, ss, (long long)retries,
                       ant_json_get_str(th, "status_text", ""));
            }
        }
    }
}

void ant_cli_print_version(bool json_output) {
    if (json_output) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 128);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_str(&jb, "app", ANT_BRAND_EN_A);
        ant_jb_kv_str(&jb, "version", ANT_BRAND_VERSION_A);
        ant_jb_kv_str(&jb, "cli", "antget-cli");
        ant_jb_obj_end(&jb);
        char *s = ant_jb_detach(&jb, NULL);
        if (s) {
            printf("%s\n", s);
            free(s);
        }
    } else {
        printf("%s CLI v%s\n", ANT_BRAND_EN_A, ANT_BRAND_VERSION_A);
    }
}

void ant_cli_print_help(void) {
    printf(
        "%s CLI v%s - Multi-threaded Downloader CLI & MCP Server\n\n"
        "Usage:\n"
        "  antget-cli [global-options] <command> [command-options]\n\n"
        "Global Options:\n"
        "  --json                 Output machine-readable JSON\n"
        "  --standalone           Run in-process engine without connecting to GUI\n"
        "  --ipc                  Require running GUI/daemon Named Pipe IPC\n"
        "  --no-auto-launch       Do not auto-start AntGet.exe --tray when IPC is offline\n"
        "  --pipe <name>          Override Named Pipe path\n"
        "  -v, --version          Print version information\n"
        "  -h, --help             Show this help message\n\n"
        "Commands:\n"
        "  download, get <url>    Direct download to local directory (supports Ctrl+C resume)\n"
        "                         [-d|--dir <dir>] [-o|--output <name>] [-t|--threads 1-16]\n"
        "                         [--limit <rate>] [--timeout <sec>]\n"
        "  add <url>              Add download task to queue (auto-connects to GUI/daemon)\n"
        "                         [-d|--dir <dir>] [-o|--output <name>] [-t|--threads 1-16]\n"
        "                         [--limit <rate>] [--paused] [--wait] [--timeout <sec>]\n"
        "  list, ls               List tasks [--status all|downloading|paused|completed|error]\n"
        "  status, info <id>      Show task details [--segments] [--threads]\n"
        "  wait <id>              Wait for task to finish [--timeout <sec>]\n"
        "  pause <id | --all>     Pause one task or all active tasks\n"
        "  resume, start <id|--all> Resume one task or all paused/error tasks\n"
        "  restart <id>           Clear partial state and restart task from scratch\n"
        "  remove, rm <id>        Remove task [--delete-files]\n"
        "  logs <id>              Show task ring logs [--tail <n>] [--thread <idx>]\n"
        "  probe <url>            Inspect URL metadata (protocol, size, filename, range, hash)\n"
        "  stats                  Show global download stats and supported protocols\n"
        "  config [get|set k v]   Read or update settings.ini values\n"
        "  update [opts]          Check for updates (--check) or apply (--apply) [--api-url u]\n"
        "  daemon                 Run headless background download engine + IPC server\n"
        "  mcp                    Start MCP (Model Context Protocol) server over stdio\n"
        "                         [--mode auto|ipc|standalone]\n",
        ANT_BRAND_EN_A, ANT_BRAND_VERSION_A);
}

/* Helper to execute a single RPC call, returning parsed root (caller frees both resp & root).
 * On error, prints error and returns appropriate exit code in *out_exit. */
static bool exec_rpc(AntCliBackend *b, const char *req_json, DWORD timeout_ms,
                     bool json_output, char **out_resp, AntJsonVal **out_root, int *out_exit) {
    *out_resp = NULL;
    *out_root = NULL;
    *out_exit = ANT_EXIT_OK;

    char *resp = NULL;
    size_t rlen = 0;
    AntIpcStatus st = ant_cli_backend_call(b, req_json, 0, timeout_ms, &resp, &rlen);
    if (st != ANT_IPC_OK || !resp) {
        free(resp);
        *out_exit = exit_code_for_ipc_status(st);
        print_cli_error(json_output, *out_exit, "ipc_error",
                        st == ANT_IPC_ERR_TIMEOUT ? "IPC request timed out" : "IPC communication failed");
        return false;
    }

    AntJsonVal *root = ant_json_parse(resp, rlen, NULL, 0);
    if (!root) {
        free(resp);
        *out_exit = ANT_EXIT_ERROR;
        print_cli_error(json_output, *out_exit, "protocol_error", "Malformed JSON response from engine");
        return false;
    }

    bool ok = false;
    if (!ant_json_get_bool(root, "ok", &ok) || !ok) {
        const AntJsonVal *err = ant_json_obj_get(root, "error");
        int64_t code = ANT_RPC_ERR_INTERNAL;
        ant_json_get_i64(err, "code", &code);
        *out_exit = exit_code_for_rpc_error(code);
        if (json_output) {
            printf("%s\n", resp);
        } else {
            fprintf(stderr, "Error: %s\n", ant_json_get_str(err, "message", "operation failed"));
        }
        ant_json_free(root);
        free(resp);
        return false;
    }

    *out_resp = resp;
    *out_root = root;
    return true;
}

static int cmd_download_or_add(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts, bool is_direct_download) {
    wchar_t url[ANT_MAX_URL] = {0};
    wchar_t save_dir[MAX_PATH] = {0};
    wchar_t filename[MAX_PATH] = {0};
    int threads = 0;
    uint64_t speed_limit = 0;
    bool auto_start = true;
    bool wait_done = is_direct_download;
    uint32_t timeout_sec = 0;

    for (int i = 1; i < argc; i++) {
        if ((wcscmp(argv[i], L"-d") == 0 || wcscmp(argv[i], L"--dir") == 0) && i + 1 < argc) {
            ant_wstrcpy(save_dir, MAX_PATH, argv[++i]);
        } else if ((wcscmp(argv[i], L"-o") == 0 || wcscmp(argv[i], L"--output") == 0) && i + 1 < argc) {
            ant_wstrcpy(filename, MAX_PATH, argv[++i]);
        } else if ((wcscmp(argv[i], L"-t") == 0 || wcscmp(argv[i], L"--threads") == 0) && i + 1 < argc) {
            if (!parse_i32_arg(argv[++i], &threads) || threads < 1 || threads > ANT_MAX_THREADS) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "threads must be 1..16");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (wcscmp(argv[i], L"--limit") == 0 && i + 1 < argc) {
            char lim_a[64];
            ant_wide_to_utf8(argv[++i], lim_a, sizeof(lim_a));
            if (!ant_rpc_parse_speed_limit(lim_a, &speed_limit)) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid --limit rate (e.g. 500K, 2M, 0)");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (wcscmp(argv[i], L"--paused") == 0) {
            auto_start = false;
            wait_done = false;
        } else if (wcscmp(argv[i], L"--wait") == 0) {
            wait_done = true;
        } else if (wcscmp(argv[i], L"--timeout") == 0 && i + 1 < argc) {
            uint32_t t = 0;
            if (!parse_u32_arg(argv[++i], &t)) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid --timeout value");
                return ANT_EXIT_INVALID_ARGS;
            }
            timeout_sec = t;
        } else if (argv[i][0] == L'-') {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "unknown option");
            return ANT_EXIT_INVALID_ARGS;
        } else if (!url[0]) {
            ant_wstrcpy(url, ANT_MAX_URL, argv[i]);
        }
    }

    if (!url[0]) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <url> argument");
        return ANT_EXIT_INVALID_ARGS;
    }

    /* For direct download without -d, default to current working directory (curl/wget convention) */
    if (is_direct_download && !save_dir[0]) {
        GetCurrentDirectoryW(MAX_PATH, save_dir);
    }

    /* Plan A: download/get defaults to standalone direct (ephemeral); add defaults to AUTO (IPC -> launch GUI -> standalone) */
    AntCliMode mode = is_direct_download
        ? resolve_mode(gopts, ANT_CLI_MODE_STANDALONE)
        : resolve_mode(gopts, ANT_CLI_MODE_AUTO);
    bool persist = !is_direct_download;

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, mode, !gopts->no_auto_launch, persist, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 512);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.add");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_wstr(&jb, "url", url);
    if (save_dir[0]) ant_jb_kv_wstr(&jb, "save_dir", save_dir);
    if (filename[0]) ant_jb_kv_wstr(&jb, "filename", filename);
    if (threads > 0) ant_jb_kv_i64(&jb, "threads", threads);
    if (speed_limit > 0) ant_jb_kv_u64(&jb, "speed_limit_bps", speed_limit);
    ant_jb_kv_bool(&jb, "auto_start", auto_start);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    const AntJsonVal *task_obj = ant_json_obj_get(root, "result");
    uint64_t tid = 0;
    ant_json_get_u64(task_obj, "id", &tid);

    if (!wait_done) {
        if (gopts->json_output) {
            printf("%s\n", resp);
        } else {
            printf("Added task #%llu: %s (%s) -> %s\n",
                   (unsigned long long)tid,
                   ant_json_get_str(task_obj, "filename", ""),
                   ant_json_get_str(task_obj, "status", ""),
                   ant_json_get_str(task_obj, "full_path", ""));
        }
        ant_json_free(root);
        free(resp);
        ant_cli_backend_close(&backend);
        return ANT_EXIT_OK;
    }

    ant_json_free(root);
    free(resp);

    ProgressCtx pctx = { !gopts->json_output && (_isatty(_fileno(stderr)) != 0), false };
    char *final_json = NULL;
    bool timed_out = false, cancelled = false;
    bool wait_ok = ant_cli_backend_wait_task(
        &backend, (uint32_t)tid, timeout_sec, gopts->cancel_flag,
        gopts->json_output ? NULL : on_progress_tick, &pctx,
        &final_json, &timed_out, &cancelled);
    if (pctx.printed_any) fprintf(stderr, "\n");

    if (!wait_ok || !final_json) {
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "wait_failed", "Lost connection while waiting for task");
        free(final_json);
        ant_cli_backend_close(&backend);
        return ANT_EXIT_ERROR;
    }

    AntJsonVal *froot = ant_json_parse(final_json, 0, NULL, 0);
    const AntJsonVal *ftask = froot ? ant_json_obj_get(froot, "result") : NULL;
    const char *fstatus = ant_json_get_str(ftask, "status", "");

    int exit_rc = ANT_EXIT_OK;
    if (cancelled) {
        exit_rc = ANT_EXIT_ERROR;
    } else if (timed_out) {
        exit_rc = ANT_EXIT_DOWNLOAD_FAILED;
    } else if (strcmp(fstatus, "completed") != 0) {
        exit_rc = ANT_EXIT_DOWNLOAD_FAILED;
    }

    if (gopts->json_output) {
        printf("%s\n", final_json);
    } else if (cancelled) {
        fprintf(stderr, "Interrupted: task #%llu paused (checkpoint saved)\n", (unsigned long long)tid);
    } else if (timed_out) {
        fprintf(stderr, "Timed out waiting for task #%llu (current status: %s)\n", (unsigned long long)tid, fstatus);
    } else if (strcmp(fstatus, "completed") == 0) {
        uint64_t sz = 0;
        ant_json_get_u64(ftask, "total_size", &sz);
        char sb[32];
        format_bytes_a(sz, sb, sizeof(sb));
        printf("Completed: %s (%s)\n", ant_json_get_str(ftask, "full_path", ""), sb);
    } else {
        fprintf(stderr, "Download failed (%s): %s\n", fstatus, ant_json_get_str(ftask, "error", "unknown error"));
    }

    ant_json_free(froot);
    free(final_json);
    ant_cli_backend_close(&backend);
    return exit_rc;
}

static int cmd_list(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    char status_filter[32] = "all";
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--status") == 0 && i + 1 < argc) {
            ant_wide_to_utf8(argv[++i], status_filter, sizeof(status_filter));
        } else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "unknown argument for list");
            return ANT_EXIT_INVALID_ARGS;
        }
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 128);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.list");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "status", status_filter);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else {
        const AntJsonVal *res = ant_json_obj_get(root, "result");
        const AntJsonVal *tasks = ant_json_obj_get(res, "tasks");
        if (!tasks || tasks->type != ANT_JSON_ARRAY || tasks->count == 0) {
            printf("No tasks.\n");
        } else {
            printf("%-5s %-6s %-11s %-7s %-11s %-12s %s\n",
                   "ID", "PROTO", "STATUS", "PROG", "SIZE", "SPEED", "FILENAME");
            for (size_t i = 0; i < tasks->count; i++) {
                const AntJsonVal *t = tasks->items[i];
                uint64_t id = 0, tot = 0;
                ant_json_get_u64(t, "id", &id);
                ant_json_get_u64(t, "total_size", &tot);
                const AntJsonVal *vp = ant_json_obj_get(t, "progress_percent");
                const AntJsonVal *vs = ant_json_obj_get(t, "speed_bps");
                double pct = (vp && vp->type == ANT_JSON_NUMBER) ? vp->num : 0.0;
                double spd = (vs && vs->type == ANT_JSON_NUMBER) ? vs->num : 0.0;
                char s_tot[32], s_spd[32];
                if (tot > 0) format_bytes_a(tot, s_tot, sizeof(s_tot));
                else ant_strcpy(s_tot, sizeof(s_tot), "?");
                format_speed_a(spd, s_spd, sizeof(s_spd));
                printf("%-5llu %-6s %-11s %5.1f%%  %-11s %-12s %s\n",
                       (unsigned long long)id,
                       ant_json_get_str(t, "protocol", ""),
                       ant_json_get_str(t, "status", ""),
                       pct, s_tot, s_spd,
                       ant_json_get_str(t, "filename", ""));
            }
        }
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_status(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    uint32_t tid = 0;
    bool inc_seg = false, inc_thr = false;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--segments") == 0) inc_seg = true;
        else if (wcscmp(argv[i], L"--threads") == 0) inc_thr = true;
        else if (tid == 0 && parse_u32_arg(argv[i], &tid)) { /* ok */ }
        else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: status <id> [--segments] [--threads]");
            return ANT_EXIT_INVALID_ARGS;
        }
    }
    if (tid == 0) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <id>");
        return ANT_EXIT_INVALID_ARGS;
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 192);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.get");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_u64(&jb, "task_id", tid);
    ant_jb_kv_bool(&jb, "include_segments", inc_seg);
    ant_jb_kv_bool(&jb, "include_threads", inc_thr);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) printf("%s\n", resp);
    else print_task_detail_human(ant_json_obj_get(root, "result"), inc_seg, inc_thr);

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_wait(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    uint32_t tid = 0, timeout_sec = 0;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--timeout") == 0 && i + 1 < argc) {
            if (!parse_u32_arg(argv[++i], &timeout_sec)) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid --timeout");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (tid == 0 && parse_u32_arg(argv[i], &tid)) { /* ok */ }
        else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: wait <id> [--timeout <sec>]");
            return ANT_EXIT_INVALID_ARGS;
        }
    }
    if (tid == 0) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <id>");
        return ANT_EXIT_INVALID_ARGS;
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    ProgressCtx pctx = { !gopts->json_output && (_isatty(_fileno(stderr)) != 0), false };
    char *final_json = NULL;
    bool timed_out = false, cancelled = false;
    bool ok = ant_cli_backend_wait_task(
        &backend, tid, timeout_sec, gopts->cancel_flag,
        gopts->json_output ? NULL : on_progress_tick, &pctx,
        &final_json, &timed_out, &cancelled);
    if (pctx.printed_any) fprintf(stderr, "\n");

    if (!ok) {
        if (final_json) {
            if (gopts->json_output) printf("%s\n", final_json);
            else fprintf(stderr, "Error: task #%u not found or unavailable\n", (unsigned int)tid);
            AntJsonVal *er = ant_json_parse(final_json, 0, NULL, 0);
            int64_t ec = 0;
            int ret = ANT_EXIT_ERROR;
            if (er && ant_json_get_i64(ant_json_obj_get(er, "error"), "code", &ec)) {
                ret = exit_code_for_rpc_error(ec);
            }
            ant_json_free(er);
            free(final_json);
            ant_cli_backend_close(&backend);
            return ret;
        }
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_error", "Failed while polling task");
        ant_cli_backend_close(&backend);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonVal *root = ant_json_parse(final_json, 0, NULL, 0);
    const AntJsonVal *t = root ? ant_json_obj_get(root, "result") : NULL;
    const char *st = ant_json_get_str(t, "status", "");
    int rc = (timed_out || strcmp(st, "error") == 0) ? ANT_EXIT_DOWNLOAD_FAILED : ANT_EXIT_OK;
    if (cancelled) rc = ANT_EXIT_ERROR;

    if (gopts->json_output) printf("%s\n", final_json);
    else if (timed_out) fprintf(stderr, "Timed out waiting for task #%u (status: %s)\n", (unsigned int)tid, st);
    else printf("Task #%u finished with status: %s (%s)\n", (unsigned int)tid, st, ant_json_get_str(t, "full_path", ""));

    ant_json_free(root);
    free(final_json);
    ant_cli_backend_close(&backend);
    return rc;
}

static int cmd_control(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts, const char *base_action) {
    uint32_t tid = 0;
    bool all = false;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--all") == 0) all = true;
        else if (tid == 0 && parse_u32_arg(argv[i], &tid)) { /* ok */ }
        else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid arguments");
            return ANT_EXIT_INVALID_ARGS;
        }
    }

    char action[32];
    if (all) {
        if (strcmp(base_action, "restart") == 0) {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "restart requires a specific <id>");
            return ANT_EXIT_INVALID_ARGS;
        }
        snprintf(action, sizeof(action), "%s_all", strcmp(base_action, "resume") == 0 ? "start" : base_action);
    } else {
        if (tid == 0) {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <id> (or --all)");
            return ANT_EXIT_INVALID_ARGS;
        }
        ant_strcpy(action, sizeof(action), strcmp(base_action, "resume") == 0 ? "start" : base_action);
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 192);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.control");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "action", action);
    if (!all) ant_jb_kv_u64(&jb, "task_id", tid);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else if (all) {
        int64_t aff = 0;
        ant_json_get_i64(ant_json_obj_get(root, "result"), "affected", &aff);
        printf("%s: %lld task(s) affected\n", action, (long long)aff);
    } else {
        printf("Task #%u: %s requested\n", (unsigned int)tid, action);
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_remove(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    uint32_t tid = 0;
    bool del_files = false;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--delete-files") == 0) del_files = true;
        else if (tid == 0 && parse_u32_arg(argv[i], &tid)) { /* ok */ }
        else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: remove <id> [--delete-files]");
            return ANT_EXIT_INVALID_ARGS;
        }
    }
    if (tid == 0) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <id>");
        return ANT_EXIT_INVALID_ARGS;
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 192);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.remove");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_u64(&jb, "task_id", tid);
    ant_jb_kv_bool(&jb, "delete_files", del_files);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) printf("%s\n", resp);
    else printf("Removed task #%u%s\n", (unsigned int)tid, del_files ? " (and deleted files)" : "");

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_logs(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    uint32_t tid = 0;
    int tail = 50;
    int thr = -2;
    for (int i = 1; i < argc; i++) {
        if ((wcscmp(argv[i], L"--tail") == 0 || wcscmp(argv[i], L"-n") == 0) && i + 1 < argc) {
            if (!parse_i32_arg(argv[++i], &tail) || tail < 1) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid --tail");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (wcscmp(argv[i], L"--thread") == 0 && i + 1 < argc) {
            if (!parse_i32_arg(argv[++i], &thr)) {
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "invalid --thread");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (tid == 0 && parse_u32_arg(argv[i], &tid)) { /* ok */ }
        else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: logs <id> [--tail <n>] [--thread <idx>]");
            return ANT_EXIT_INVALID_ARGS;
        }
    }
    if (tid == 0) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "missing <id>");
        return ANT_EXIT_INVALID_ARGS;
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 192);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "task.logs");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_u64(&jb, "task_id", tid);
    ant_jb_kv_i64(&jb, "limit", tail);
    ant_jb_kv_i64(&jb, "thread_index", thr);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else {
        const AntJsonVal *logs = ant_json_obj_get(ant_json_obj_get(root, "result"), "logs");
        if (!logs || logs->type != ANT_JSON_ARRAY || logs->count == 0) {
            printf("No log entries.\n");
        } else {
            for (size_t i = 0; i < logs->count; i++) {
                const AntJsonVal *e = logs->items[i];
                int64_t ti = -1;
                ant_json_get_i64(e, "thread_index", &ti);
                char src[16];
                if (ti < 0) ant_strcpy(src, sizeof(src), "Engine");
                else snprintf(src, sizeof(src), "Ant#%02lld", (long long)(ti + 1));
                printf("[%s] [%-5s] [%-6s] %s\n",
                       ant_json_get_str(e, "timestamp", ""),
                       ant_json_get_str(e, "level", "info"),
                       src,
                       ant_json_get_str(e, "message", ""));
            }
        }
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_probe(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    if (argc < 2) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: probe <url>");
        return ANT_EXIT_INVALID_ARGS;
    }

    /* Probe runs standalone by default so it never launches GUI unnecessarily */
    AntCliMode mode = gopts->force_ipc ? ANT_CLI_MODE_IPC_ONLY : ANT_CLI_MODE_STANDALONE;
    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, mode, false, false, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    AntJsonBuf jb;
    ant_jb_init(&jb, 512);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "method", "url.probe");
    ant_jb_key(&jb, "params");
    ant_jb_obj_begin(&jb);
    ant_jb_kv_wstr(&jb, "url", argv[1]);
    ant_jb_obj_end(&jb);
    ant_jb_obj_end(&jb);
    char *req = ant_jb_detach(&jb, NULL);

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, 30000, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else {
        const AntJsonVal *r = ant_json_obj_get(root, "result");
        uint64_t sz = 0, st = 0;
        bool has_sz = false, range = false;
        ant_json_get_u64(r, "total_size", &sz);
        ant_json_get_bool(r, "has_size", &has_sz);
        ant_json_get_bool(r, "supports_range", &range);
        ant_json_get_u64(r, "http_status", &st);
        char sb[32];
        if (has_sz) format_bytes_a(sz, sb, sizeof(sb));
        else ant_strcpy(sb, sizeof(sb), "unknown");

        printf("Protocol:   %s\n", ant_json_get_str(r, "protocol", ""));
        printf("Filename:   %s\n", ant_json_get_str(r, "filename", ""));
        printf("Size:       %s (%llu bytes)\n", sb, (unsigned long long)sz);
        printf("Range:      %s\n", range ? "supported" : "not supported");
        if (st > 0) printf("HTTP Code:  %llu\n", (unsigned long long)st);
        printf("Final URL:  %s\n", ant_json_get_str(r, "final_url", ""));
        const char *hash = ant_json_get_str(r, "content_hash", "");
        if (hash && hash[0]) printf("Hash:       %s\n", hash);
        const char *etag = ant_json_get_str(r, "etag", "");
        if (etag && etag[0]) printf("ETag:       %s\n", etag);
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_stats(const AntCliGlobalOpts *gopts) {
    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, "{\"method\":\"stats.get\"}", ANT_IPC_DEFAULT_TIMEOUT_MS,
                  gopts->json_output, &resp, &root, &rc)) {
        ant_cli_backend_close(&backend);
        return rc;
    }

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else {
        const AntJsonVal *r = ant_json_obj_get(root, "result");
        int64_t total = 0, act = 0, dl = 0, pa = 0, dn = 0, er = 0, thr = 0;
        ant_json_get_i64(r, "total_count", &total);
        ant_json_get_i64(r, "active_count", &act);
        ant_json_get_i64(r, "downloading_count", &dl);
        ant_json_get_i64(r, "paused_count", &pa);
        ant_json_get_i64(r, "completed_count", &dn);
        ant_json_get_i64(r, "error_count", &er);
        ant_json_get_i64(r, "default_threads", &thr);
        const AntJsonVal *vs = ant_json_obj_get(r, "total_speed_bps");
        char spd[32];
        format_speed_a((vs && vs->type == ANT_JSON_NUMBER) ? vs->num : 0.0, spd, sizeof(spd));

        printf("%s v%s (mode: %s)\n",
               ant_json_get_str(r, "app", ANT_BRAND_EN_A),
               ant_json_get_str(r, "version", ANT_BRAND_VERSION_A),
               ant_json_get_str(r, "mode", ""));
        printf("Speed:      %s (active: %lld)\n", spd, (long long)act);
        printf("Tasks:      total=%lld (downloading=%lld, paused=%lld, completed=%lld, error=%lld)\n",
               (long long)total, (long long)dl, (long long)pa, (long long)dn, (long long)er);
        printf("Save Dir:   %s (default threads: %lld)\n",
               ant_json_get_str(r, "default_save_dir", ""), (long long)thr);

        const AntJsonVal *protos = ant_json_obj_get(r, "protocols");
        printf("Protocols:  ");
        if (protos && protos->type == ANT_JSON_ARRAY) {
            for (size_t i = 0; i < protos->count; i++) {
                if (i > 0) printf(", ");
                if (protos->items[i]->type == ANT_JSON_STRING) {
                    print_utf8_bytes(stdout, protos->items[i]->str);
                }
            }
        }
        printf("\n");
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static int cmd_config(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    bool is_set = (argc >= 2 && wcscmp(argv[1], L"set") == 0);
    if (is_set && argc < 4) {
        print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "usage: config set <key> <value>");
        return ANT_EXIT_INVALID_ARGS;
    }

    AntCliBackend backend;
    char err[256] = {0};
    if (!ant_cli_backend_open(&backend, resolve_mode(gopts, ANT_CLI_MODE_AUTO),
                              !gopts->no_auto_launch, true, gopts->pipe_name, err, sizeof(err))) {
        print_cli_error(gopts->json_output, ANT_EXIT_IPC_UNAVAILABLE, "ipc_unavailable", err);
        return ANT_EXIT_IPC_UNAVAILABLE;
    }

    char *req = NULL;
    if (!is_set) {
        req = (char *)malloc(32);
        if (req) ant_strcpy(req, 32, "{\"method\":\"config.get\"}");
    } else {
        char key[64];
        ant_wide_to_utf8(argv[2], key, sizeof(key));

        AntJsonBuf jb;
        ant_jb_init(&jb, 256);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_str(&jb, "method", "config.set");
        ant_jb_key(&jb, "params");
        ant_jb_obj_begin(&jb);
        if (strcmp(key, "threads") == 0) {
            int tv = 0;
            if (!parse_i32_arg(argv[3], &tv)) {
                ant_jb_free(&jb);
                print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args", "threads must be an integer");
                ant_cli_backend_close(&backend);
                return ANT_EXIT_INVALID_ARGS;
            }
            ant_jb_kv_i64(&jb, "threads", tv);
        } else if (strcmp(key, "clipboard_monitor") == 0 || strcmp(key, "basket_visible") == 0 ||
                   strcmp(key, "basket_topmost") == 0 || strcmp(key, "show_splash") == 0) {
            bool bv = (_wcsicmp(argv[3], L"1") == 0 || _wcsicmp(argv[3], L"true") == 0 || _wcsicmp(argv[3], L"on") == 0);
            ant_jb_kv_bool(&jb, key, bv);
        } else {
            ant_jb_kv_wstr(&jb, key, argv[3]);
        }
        ant_jb_obj_end(&jb);
        ant_jb_obj_end(&jb);
        req = ant_jb_detach(&jb, NULL);
    }

    char *resp = NULL;
    AntJsonVal *root = NULL;
    int rc = ANT_EXIT_OK;
    if (!exec_rpc(&backend, req, ANT_IPC_DEFAULT_TIMEOUT_MS, gopts->json_output, &resp, &root, &rc)) {
        free(req);
        ant_cli_backend_close(&backend);
        return rc;
    }
    free(req);

    if (gopts->json_output) {
        printf("%s\n", resp);
    } else {
        const AntJsonVal *r = ant_json_obj_get(root, "result");
        int64_t thr = 0;
        bool clip = false, bv = false, bt = false, sp = false;
        ant_json_get_i64(r, "threads", &thr);
        ant_json_get_bool(r, "clipboard_monitor", &clip);
        ant_json_get_bool(r, "basket_visible", &bv);
        ant_json_get_bool(r, "basket_topmost", &bt);
        ant_json_get_bool(r, "show_splash", &sp);
        printf("save_dir          = %s\n", ant_json_get_str(r, "save_dir", ""));
        printf("threads           = %lld\n", (long long)thr);
        printf("language          = %s\n", ant_json_get_str(r, "language", ""));
        printf("clipboard_monitor = %s\n", clip ? "true" : "false");
        printf("clipboard_exts    = %s\n", ant_json_get_str(r, "clipboard_exts", ""));
        printf("basket_visible    = %s\n", bv ? "true" : "false");
        printf("basket_topmost    = %s\n", bt ? "true" : "false");
        printf("show_splash       = %s\n", sp ? "true" : "false");
    }

    ant_json_free(root);
    free(resp);
    ant_cli_backend_close(&backend);
    return ANT_EXIT_OK;
}

static char *daemon_ipc_handler(void *ctx, const char *req_json, size_t req_len) {
    return ant_rpc_dispatch((AntTaskManager *)ctx, req_json, req_len, "daemon");
}

static int cmd_daemon(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    bool ephemeral = false;
    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--ephemeral") == 0) ephemeral = true;
    }

    wchar_t pipe[256];
    if (gopts->pipe_name[0]) ant_wstrcpy(pipe, 256, gopts->pipe_name);
    else ant_ipc_default_pipe_name(pipe, 256);

    HANDLE hMutex = NULL;
    if (!ephemeral && !gopts->pipe_name[0]) {
        hMutex = CreateMutexW(NULL, TRUE, ANT_BRAND_MUTEX);
        if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(hMutex);
            print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "already_running",
                            "Another AntGet GUI or daemon instance is already running");
            return ANT_EXIT_ERROR;
        }
    }

    AntTaskManager tm;
    if (!ant_tm_init(&tm, NULL, !ephemeral)) {
        if (hMutex) CloseHandle(hMutex);
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "init_failed", "Failed to initialize engine");
        return ANT_EXIT_ERROR;
    }
    if (!ephemeral) {
        ant_tm_load_saved_tasks(&tm);
    }

    AntIpcServer *srv = ant_ipc_server_start(pipe, daemon_ipc_handler, &tm);
    if (!srv) {
        ant_tm_shutdown(&tm);
        if (hMutex) CloseHandle(hMutex);
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "ipc_start_failed", "Failed to start Named Pipe server");
        return ANT_EXIT_ERROR;
    }

    char pipe_u8[256];
    ant_wide_to_utf8(pipe, pipe_u8, sizeof(pipe_u8));
    if (gopts->json_output) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 256);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", true);
        ant_jb_kv_str(&jb, "mode", "daemon");
        ant_jb_kv_str(&jb, "pipe", pipe_u8);
        ant_jb_kv_u64(&jb, "pid", (uint64_t)GetCurrentProcessId());
        ant_jb_obj_end(&jb);
        char *s = ant_jb_detach(&jb, NULL);
        if (s) {
            printf("%s\n", s);
            fflush(stdout);
            free(s);
        }
    } else {
        printf("%s daemon listening on %s (Ctrl+C to stop)\n", ANT_BRAND_EN_A, pipe_u8);
        fflush(stdout);
    }

    while (!gopts->cancel_flag || InterlockedCompareExchange(gopts->cancel_flag, 0, 0) == 0) {
        Sleep(100);
    }

    ant_ipc_server_stop(srv);
    ant_tm_shutdown(&tm);
    if (hMutex) CloseHandle(hMutex);
    return ANT_EXIT_OK;
}

typedef struct {
    bool is_tty;
    bool quiet;
    bool json_output;
    AntUpdatePhase last_phase;
    DWORD last_tick;
} UpdateCliProgCtx;

static void on_cli_update_progress(const AntUpdateProgress *p, void *user) {
    UpdateCliProgCtx *ctx = (UpdateCliProgCtx *)user;
    if (!ctx || !p || ctx->quiet || ctx->json_output) return;
    DWORD now = GetTickCount();
    if (p->phase == ctx->last_phase && (now - ctx->last_tick) < 250 && p->downloaded < p->total) {
        return;
    }
    ctx->last_phase = p->phase;
    ctx->last_tick = now;

    char dl_s[32], tot_s[32], spd_s[32];
    format_bytes_a(p->downloaded, dl_s, sizeof(dl_s));
    format_bytes_a(p->total, tot_s, sizeof(tot_s));
    format_speed_a(p->speed_bps, spd_s, sizeof(spd_s));
    const char *phase_str = (p->phase == ANT_UPD_PHASE_VERIFYING) ? "Verifying" : "Downloading";

    if (ctx->is_tty) {
        if (p->total > 0) {
            double pct = (double)p->downloaded * 100.0 / (double)p->total;
            if (pct > 100.0) pct = 100.0;
            fprintf(stderr, "\r%s... %s / %s (%.1f%%) @ %s   ", phase_str, dl_s, tot_s, pct, spd_s);
        } else {
            fprintf(stderr, "\r%s... %s @ %s   ", phase_str, dl_s, spd_s);
        }
        fflush(stderr);
    }
}

static bool get_exe_and_sibling_gui(wchar_t *cli_exe, size_t cli_cap,
                                    wchar_t *gui_exe, size_t gui_cap) {
    if (!cli_exe || cli_cap == 0 || !gui_exe || gui_cap == 0) return false;
    DWORD n = GetModuleFileNameW(NULL, cli_exe, (DWORD)cli_cap);
    if (n == 0 || n >= cli_cap) return false;

    ant_wstrcpy(gui_exe, gui_cap, cli_exe);
    wchar_t *slash = wcsrchr(gui_exe, L'\\');
    if (!slash) return false;
    *(slash + 1) = L'\0';
    size_t dir_len = wcslen(gui_exe);
    if (dir_len + wcslen(ANT_BRAND_EXE_W) + 1 > gui_cap) return false;
    wcscat(gui_exe, ANT_BRAND_EXE_W);
    return GetFileAttributesW(gui_exe) != INVALID_FILE_ATTRIBUTES;
}

static bool close_running_gui_if_present(void) {
    HWND gui_wnd = FindWindowW(ANT_BRAND_MAIN_CLASS, NULL);
    HANDLE mtx = OpenMutexW(SYNCHRONIZE, FALSE, ANT_BRAND_MUTEX);
    bool running = (gui_wnd != NULL) || (mtx != NULL);
    if (mtx) CloseHandle(mtx);
    if (!running) return false;

    if (gui_wnd) {
        PostMessageW(gui_wnd, WM_COMMAND, (WPARAM)IDM_FILE_EXIT, 0);
    }
    for (int i = 0; i < 60; i++) {
        HWND w = FindWindowW(ANT_BRAND_MAIN_CLASS, NULL);
        HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, ANT_BRAND_MUTEX);
        bool still = (w != NULL) || (m != NULL);
        if (m) CloseHandle(m);
        if (!still) break;
        Sleep(100);
    }
    return true;
}

static int cmd_update(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    bool do_apply = false;
    bool quiet = false;
    wchar_t api_url[1024] = {0};

    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--check") == 0) {
            do_apply = false;
        } else if (wcscmp(argv[i], L"--apply") == 0) {
            do_apply = true;
        } else if (wcscmp(argv[i], L"--quiet") == 0 || wcscmp(argv[i], L"-q") == 0) {
            quiet = true;
        } else if (wcscmp(argv[i], L"--api-url") == 0 && i + 1 < argc) {
            ant_wstrcpy(api_url, sizeof(api_url) / sizeof(api_url[0]), argv[++i]);
        } else if (wcscmp(argv[i], L"-h") == 0 || wcscmp(argv[i], L"--help") == 0) {
            fprintf(stderr,
                    "Usage: %ls update [--check] [--apply] [--api-url <url>] [--quiet]\n"
                    "Checks GitHub Releases for a newer %s / %ls version and optionally applies it.\n",
                    ANT_BRAND_CLI_NAME_W, ANT_BRAND_EN_A, ANT_BRAND_CLI_EXE_W);
            return ANT_EXIT_OK;
        } else {
            print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "invalid_args",
                            "Unknown option for 'update'. Use 'antget-cli update --help'.");
            return ANT_EXIT_INVALID_ARGS;
        }
    }

    wchar_t cli_exe[MAX_PATH] = {0};
    wchar_t gui_exe[MAX_PATH] = {0};
    bool sibling_gui = get_exe_and_sibling_gui(cli_exe, MAX_PATH, gui_exe, MAX_PATH);

    AntUpdateCheckResult check;
    memset(&check, 0, sizeof(check));
    if (!ant_updater_check_sync(api_url[0] ? api_url : NULL, ANT_BRAND_VERSION, &check) ||
        check.error != ANT_UPD_OK) {
        wchar_t err_w[256];
        char err_a[512];
        ant_updater_format_error(check.error, check.http_status, check.win_error, err_w, 256);
        ant_wide_to_utf8(err_w, err_a, sizeof(err_a));
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "update_error", err_a);
        return ANT_EXIT_ERROR;
    }

    char cur_ver[64], tag_a[64], html_a[512], asset_name_a[256], cli_name_a[256];
    ant_wide_to_utf8(ANT_BRAND_VERSION, cur_ver, sizeof(cur_ver));
    ant_wide_to_utf8(check.info.tag_name, tag_a, sizeof(tag_a));
    ant_wide_to_utf8(check.info.html_url, html_a, sizeof(html_a));
    ant_wide_to_utf8(check.info.asset_name, asset_name_a, sizeof(asset_name_a));
    ant_wide_to_utf8(check.info.cli_asset_name, cli_name_a, sizeof(cli_name_a));

    if (!do_apply) {
        if (gopts->json_output) {
            AntJsonBuf jb;
            ant_jb_init(&jb, 1024);
            ant_jb_obj_begin(&jb);
            ant_jb_kv_bool(&jb, "ok", true);
            ant_jb_kv_bool(&jb, "has_update", check.has_update);
            ant_jb_kv_wstr(&jb, "current_version", ANT_BRAND_VERSION);
            ant_jb_kv_wstr(&jb, "tag_name", check.info.tag_name);
            ant_jb_kv_wstr(&jb, "release_name", check.info.release_name);
            ant_jb_kv_wstr(&jb, "html_url", check.info.html_url);
            ant_jb_kv_wstr(&jb, "published_at", check.info.published_at);
            ant_jb_kv_wstr(&jb, "release_notes", check.info.release_notes);
            ant_jb_kv_wstr(&jb, "asset_name", check.info.asset_name);
            ant_jb_kv_wstr(&jb, "asset_url", check.info.asset_url);
            ant_jb_kv_u64(&jb, "asset_size", check.info.asset_size);
            ant_jb_kv_str(&jb, "asset_sha256", check.info.asset_sha256);
            ant_jb_kv_wstr(&jb, "cli_asset_name", check.info.cli_asset_name);
            ant_jb_kv_wstr(&jb, "cli_asset_url", check.info.cli_asset_url);
            ant_jb_kv_u64(&jb, "cli_asset_size", check.info.cli_asset_size);
            ant_jb_kv_str(&jb, "cli_asset_sha256", check.info.cli_asset_sha256);
            ant_jb_kv_bool(&jb, "sibling_gui_present", sibling_gui);
            ant_jb_obj_end(&jb);
            char *out = ant_jb_detach(&jb, NULL);
            if (out) {
                printf("%s\n", out);
                free(out);
            }
        } else if (!quiet) {
            printf("Current version : %s\n", cur_ver);
            printf("Latest release  : %s\n", tag_a);
            if (check.has_update) {
                printf("Status          : Update available\n");
                if (asset_name_a[0]) {
                    char sz[32];
                    format_bytes_a(check.info.asset_size, sz, sizeof(sz));
                    printf("GUI Asset       : %s (%s)%s\n", asset_name_a, sz,
                           check.info.asset_sha256[0] ? " [SHA-256]" : "");
                }
                if (cli_name_a[0]) {
                    char sz[32];
                    format_bytes_a(check.info.cli_asset_size, sz, sizeof(sz));
                    printf("CLI Asset       : %s (%s)%s\n", cli_name_a, sz,
                           check.info.cli_asset_sha256[0] ? " [SHA-256]" : "");
                }
                if (html_a[0]) printf("Release URL     : %s\n", html_a);
                printf("Run 'antget-cli update --apply' to download and install.\n");
            } else {
                printf("Status          : Already up to date\n");
            }
        }
        return ANT_EXIT_OK;
    }

    if (!check.has_update) {
        if (gopts->json_output) {
            AntJsonBuf jb;
            ant_jb_init(&jb, 256);
            ant_jb_obj_begin(&jb);
            ant_jb_kv_bool(&jb, "ok", true);
            ant_jb_kv_bool(&jb, "has_update", false);
            ant_jb_kv_bool(&jb, "applied", false);
            ant_jb_kv_wstr(&jb, "current_version", ANT_BRAND_VERSION);
            ant_jb_kv_wstr(&jb, "tag_name", check.info.tag_name);
            ant_jb_obj_end(&jb);
            char *out = ant_jb_detach(&jb, NULL);
            if (out) {
                printf("%s\n", out);
                free(out);
            }
        } else if (!quiet) {
            printf("%s is already up to date (v%s).\n", ANT_BRAND_EN_A, cur_ver);
        }
        return ANT_EXIT_OK;
    }

    bool has_gui_asset = (check.info.asset_url[0] != L'\0');
    bool has_cli_asset = (check.info.cli_asset_url[0] != L'\0');
    if (!(sibling_gui && has_gui_asset) && !has_cli_asset) {
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "no_compatible_asset",
                        "Release does not include a matching executable asset to apply.");
        return ANT_EXIT_ERROR;
    }

    UpdateCliProgCtx pctx;
    memset(&pctx, 0, sizeof(pctx));
    pctx.is_tty = (_isatty(_fileno(stderr)) != 0);
    pctx.quiet = quiet;
    pctx.json_output = gopts->json_output;

    AntUpdateDownloadCtrl ctrl;
    ant_updater_ctrl_init(&ctrl);
    AntUpdateDownloadResult dl_res;
    memset(&dl_res, 0, sizeof(dl_res));

    bool apply_gui = (sibling_gui && has_gui_asset);
    wchar_t staged_gui[MAX_PATH] = {0};
    wchar_t staged_cli[MAX_PATH] = {0};
    bool dl_ok = false;

    if (apply_gui) {
        ant_updater_get_stage_path(staged_gui, MAX_PATH);
        dl_ok = ant_updater_download_sync(&check.info, staged_gui, &ctrl,
                                          on_cli_update_progress, &pctx, &dl_res);
    } else {
        ant_updater_get_cli_stage_path(staged_cli, MAX_PATH);
        dl_ok = ant_updater_download_cli_only_sync(&check.info, staged_cli, &ctrl,
                                                   on_cli_update_progress, &pctx, &dl_res);
    }
    ant_updater_ctrl_destroy(&ctrl);
    if (pctx.is_tty && !quiet && !gopts->json_output) {
        fprintf(stderr, "\n");
    }

    if (!dl_ok || dl_res.error != ANT_UPD_OK) {
        wchar_t err_w[256];
        char err_a[512];
        ant_updater_format_error(dl_res.error, dl_res.http_status, dl_res.win_error, err_w, 256);
        ant_wide_to_utf8(err_w, err_a, sizeof(err_a));
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "download_error", err_a);
        return ANT_EXIT_ERROR;
    }

    bool was_gui_running = false;
    if (apply_gui) {
        was_gui_running = close_running_gui_if_present();
    }

    const wchar_t *helper_exe = apply_gui ? dl_res.staged_path : dl_res.staged_cli_path;
    const wchar_t *target_gui = apply_gui ? gui_exe : NULL;
    const wchar_t *target_cli = (dl_res.staged_cli_path[0] && cli_exe[0]) ? cli_exe : NULL;
    const wchar_t *staged_cli_arg = (target_cli && dl_res.staged_cli_path[0]) ? dl_res.staged_cli_path : NULL;

    DWORD launch_err = 0;
    if (!ant_updater_launch_apply_ex(helper_exe, target_gui, staged_cli_arg, target_cli,
                                     was_gui_running, &launch_err)) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Failed to launch update helper (Win32 error %lu).",
                 (unsigned long)launch_err);
        print_cli_error(gopts->json_output, ANT_EXIT_ERROR, "apply_launch_failed", msg);
        return ANT_EXIT_ERROR;
    }

    if (gopts->json_output) {
        AntJsonBuf jb;
        ant_jb_init(&jb, 512);
        ant_jb_obj_begin(&jb);
        ant_jb_kv_bool(&jb, "ok", true);
        ant_jb_kv_bool(&jb, "has_update", true);
        ant_jb_kv_bool(&jb, "applied", true);
        ant_jb_kv_wstr(&jb, "current_version", ANT_BRAND_VERSION);
        ant_jb_kv_wstr(&jb, "tag_name", check.info.tag_name);
        ant_jb_kv_bool(&jb, "gui_updated", apply_gui);
        ant_jb_kv_bool(&jb, "cli_updated", staged_cli_arg != NULL);
        ant_jb_kv_bool(&jb, "gui_relaunching", was_gui_running);
        ant_jb_kv_bool(&jb, "checksum_verified", dl_res.checksum_verified);
        ant_jb_kv_bool(&jb, "cli_checksum_verified", dl_res.cli_checksum_verified);
        ant_jb_obj_end(&jb);
        char *out = ant_jb_detach(&jb, NULL);
        if (out) {
            printf("%s\n", out);
            free(out);
        }
    } else if (!quiet) {
        printf("Update %s staged and installer helper launched; replacing %s...\n",
               tag_a,
               (apply_gui && staged_cli_arg) ? "AntGet.exe + antget-cli.exe" :
               (apply_gui ? "AntGet.exe" : "antget-cli.exe"));
    }
    return ANT_EXIT_OK;
}

int ant_cli_dispatch_command(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    if (argc <= 0 || !argv[0]) {
        ant_cli_print_help();
        return ANT_EXIT_INVALID_ARGS;
    }

    const wchar_t *cmd = argv[0];
    if (_wcsicmp(cmd, L"download") == 0 || _wcsicmp(cmd, L"get") == 0) {
        return cmd_download_or_add(argc, argv, gopts, true);
    }
    if (_wcsicmp(cmd, L"add") == 0) {
        return cmd_download_or_add(argc, argv, gopts, false);
    }
    if (_wcsicmp(cmd, L"list") == 0 || _wcsicmp(cmd, L"ls") == 0) {
        return cmd_list(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"status") == 0 || _wcsicmp(cmd, L"info") == 0) {
        return cmd_status(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"wait") == 0) {
        return cmd_wait(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"pause") == 0) {
        return cmd_control(argc, argv, gopts, "pause");
    }
    if (_wcsicmp(cmd, L"resume") == 0 || _wcsicmp(cmd, L"start") == 0) {
        return cmd_control(argc, argv, gopts, "start");
    }
    if (_wcsicmp(cmd, L"restart") == 0) {
        return cmd_control(argc, argv, gopts, "restart");
    }
    if (_wcsicmp(cmd, L"remove") == 0 || _wcsicmp(cmd, L"rm") == 0 || _wcsicmp(cmd, L"delete") == 0) {
        return cmd_remove(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"logs") == 0) {
        return cmd_logs(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"probe") == 0) {
        return cmd_probe(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"stats") == 0) {
        return cmd_stats(gopts);
    }
    if (_wcsicmp(cmd, L"config") == 0) {
        return cmd_config(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"update") == 0) {
        return cmd_update(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"daemon") == 0) {
        return cmd_daemon(argc, argv, gopts);
    }
    if (_wcsicmp(cmd, L"help") == 0) {
        ant_cli_print_help();
        return ANT_EXIT_OK;
    }

    char cmd_u8[64];
    ant_wide_to_utf8(cmd, cmd_u8, sizeof(cmd_u8));
    char msg[128];
    snprintf(msg, sizeof(msg), "Unknown command '%s' (run 'antget-cli --help')", cmd_u8);
    print_cli_error(gopts->json_output, ANT_EXIT_INVALID_ARGS, "unknown_command", msg);
    return ANT_EXIT_INVALID_ARGS;
}
