#ifndef ANT_CLI_CMD_H
#define ANT_CLI_CMD_H

#include "cli/cli_backend.h"

typedef struct {
    bool       json_output;
    bool       force_standalone;
    bool       force_ipc;
    bool       no_auto_launch;
    wchar_t    pipe_name[256];
    volatile LONG *cancel_flag;
} AntCliGlobalOpts;

void ant_cli_print_help(void);
void ant_cli_print_version(bool json_output);

/* Dispatch parsed CLI subcommand (argv[0] is the subcommand name). Returns process exit code. */
int ant_cli_dispatch_command(int argc, wchar_t **argv, const AntCliGlobalOpts *gopts);

#endif /* ANT_CLI_CMD_H */
