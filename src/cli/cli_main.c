#include "cli/cli_cmd.h"
#include "cli/mcp_server.h"
#include "core/updater.h"

static volatile LONG g_cancel_flag = 0;

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
            InterlockedExchange(&g_cancel_flag, 1);
            return TRUE;
        default:
            return FALSE;
    }
}

static int run_mcp_subcmd(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts) {
    AntCliMode mode = ANT_CLI_MODE_AUTO;
    if (gopts->force_standalone) mode = ANT_CLI_MODE_STANDALONE;
    else if (gopts->force_ipc)   mode = ANT_CLI_MODE_IPC_ONLY;

    bool auto_launch = !gopts->no_auto_launch;
    wchar_t pipe[256];
    ant_wstrcpy(pipe, 256, gopts->pipe_name);

    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--mode") == 0 && i + 1 < argc) {
            const wchar_t *m = argv[++i];
            if (_wcsicmp(m, L"auto") == 0)            mode = ANT_CLI_MODE_AUTO;
            else if (_wcsicmp(m, L"ipc") == 0)        mode = ANT_CLI_MODE_IPC_ONLY;
            else if (_wcsicmp(m, L"standalone") == 0) mode = ANT_CLI_MODE_STANDALONE;
            else {
                fprintf(stderr, "Error: invalid --mode (expected: auto, ipc, standalone)\n");
                return ANT_EXIT_INVALID_ARGS;
            }
        } else if (wcscmp(argv[i], L"--no-auto-launch") == 0) {
            auto_launch = false;
        } else if (wcscmp(argv[i], L"--pipe") == 0 && i + 1 < argc) {
            ant_wstrcpy(pipe, 256, argv[++i]);
        } else if (wcscmp(argv[i], L"-h") == 0 || wcscmp(argv[i], L"--help") == 0) {
            fprintf(stderr,
                    "Usage: antget-cli mcp [--mode auto|ipc|standalone] [--no-auto-launch] [--pipe <name>]\n"
                    "Starts the AntGet MCP (Model Context Protocol) JSON-RPC 2.0 server over stdio.\n");
            return ANT_EXIT_OK;
        } else {
            fprintf(stderr, "Error: unknown option for mcp subcommand\n");
            return ANT_EXIT_INVALID_ARGS;
        }
    }

    return ant_mcp_run_stdio(mode, auto_launch, pipe, gopts->cancel_flag);
}

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    if (argc >= 4 && wcscmp(argv[1], L"--apply-update") == 0) {
        DWORD old_pid = (DWORD)_wtol(argv[2]);
        const wchar_t *target_gui = (argv[3][0] != L'\0') ? argv[3] : NULL;
        const wchar_t *staged_cli = (argc >= 5 && argv[4][0] != L'\0') ? argv[4] : NULL;
        const wchar_t *target_cli = (argc >= 6 && argv[5][0] != L'\0') ? argv[5] : NULL;
        bool relaunch_gui = (argc >= 7) ? (_wtol(argv[6]) != 0) : false;
        return ant_updater_run_apply_mode_ex(old_pid, target_gui, staged_cli, target_cli, relaunch_gui);
    }
    if (argc >= 4 && wcscmp(argv[1], L"--cleanup-update") == 0) {
        DWORD helper_pid = (DWORD)_wtol(argv[2]);
        ant_updater_run_cleanup_paths(helper_pid, argc - 3, (const wchar_t *const *)(argv + 3));
        return 0;
    }

    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    AntCliGlobalOpts gopts;
    memset(&gopts, 0, sizeof(gopts));
    gopts.cancel_flag = &g_cancel_flag;

    bool show_help = false;
    bool show_version = false;

    /* Separate global flags from subcommand argv so global flags work before or after the subcommand */
    wchar_t **sub_argv = (wchar_t **)calloc((size_t)(argc + 1), sizeof(wchar_t *));
    if (!sub_argv) return ANT_EXIT_ERROR;
    int sub_argc = 0;

    for (int i = 1; i < argc; i++) {
        const wchar_t *a = argv[i];
        if (wcscmp(a, L"--json") == 0) {
            gopts.json_output = true;
        } else if (wcscmp(a, L"--standalone") == 0) {
            gopts.force_standalone = true;
        } else if (wcscmp(a, L"--ipc") == 0) {
            gopts.force_ipc = true;
        } else if (wcscmp(a, L"--no-auto-launch") == 0) {
            gopts.no_auto_launch = true;
        } else if (wcscmp(a, L"--pipe") == 0 && i + 1 < argc) {
            ant_wstrcpy(gopts.pipe_name, 256, argv[++i]);
        } else if (sub_argc == 0 && (wcscmp(a, L"-h") == 0 || wcscmp(a, L"--help") == 0)) {
            show_help = true;
        } else if (sub_argc == 0 && (wcscmp(a, L"-v") == 0 || wcscmp(a, L"--version") == 0)) {
            show_version = true;
        } else {
            sub_argv[sub_argc++] = argv[i];
        }
    }

    int rc = ANT_EXIT_OK;
    if (show_version) {
        ant_cli_print_version(gopts.json_output);
    } else if (show_help || sub_argc == 0) {
        ant_cli_print_help();
        rc = show_help ? ANT_EXIT_OK : ANT_EXIT_INVALID_ARGS;
    } else if (_wcsicmp(sub_argv[0], L"mcp") == 0) {
        rc = run_mcp_subcmd(sub_argc, sub_argv, &gopts);
    } else {
        rc = ant_cli_dispatch_command(sub_argc, sub_argv, &gopts);
    }

    free(sub_argv);
    return rc;
}
