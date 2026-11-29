#ifndef ANT_MCP_SERVER_H
#define ANT_MCP_SERVER_H

#include "cli/cli_backend.h"

/* Run the MCP (Model Context Protocol) JSON-RPC 2.0 server over stdio.
 * Supports newline-delimited UTF-8 JSON-RPC 2.0 messages.
 * Returns process exit code. */
int ant_mcp_run_stdio(AntCliMode mode,
                      bool auto_launch_gui,
                      const wchar_t *pipe_name,
                      volatile LONG *cancel_flag);

/* Single-message pure JSON-RPC 2.0 dispatcher exposed for unit testing.
 * Returns heap-allocated NUL-terminated JSON response when *out_has_reply is true (caller frees),
 * or NULL when the input is a notification / whitespace-only line (*out_has_reply == false). */
char *ant_mcp_dispatch_line(AntCliBackend *backend,
                            AntCliMode mode,
                            bool auto_launch_gui,
                            const wchar_t *pipe_name,
                            volatile LONG *cancel_flag,
                            const char *line,
                            size_t line_len,
                            bool *out_has_reply);

#endif /* ANT_MCP_SERVER_H */
