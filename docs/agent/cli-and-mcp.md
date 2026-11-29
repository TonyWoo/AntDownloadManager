# CLI, Named Pipe IPC & MCP Server Guide

> 适用于修改 `src/cli/`、`src/util/json.[ch]`、`src/core/task_manager.[ch]`、`src/core/rpc_service.[ch]`、`src/core/ipc_pipe.[ch]` 或扩展 CLI 命令与 MCP Tools/Resources。

## 1. 架构与双可执行文件边界

- **`AntGet.exe`**（GUI 子系统 `-mwindows`）：启动时初始化 `g_app.tm` (`AntTaskManager`) 并拉起 Named Pipe 服务端（`\\.\pipe\AntGet_IPC_S<SessionId>`），支持 `--tray` 静默托盘启动与命令行传入 URL（单实例时通过 `WM_COPYDATA` 转发）。
- **`antget-cli.exe`**（控制台子系统 `-municode`，零第三方依赖）：仅链接 `CORE_SRCS` + `CLI_SRCS`（不链接 `src/ui/`），统一承载 **CLI 子命令**、**无界面守护进程 (`daemon`)** 与 **MCP Server (`mcp`)**。

## 2. 核心分层模块

| 文件 | 职责 |
| :--- | :--- |
| `src/util/json.[ch]` | 纯 C11 零依赖 UTF-8/UTF-16 JSON 解析器（含 `\uXXXX` 代理对与 64 层深度限制）与自动逗号追踪构建器 |
| `src/core/task_manager.[ch]` | UI 无关核心任务管理器（`mgr->lock` 保护任务表、`tasks.dat`、`settings.ini`、快照/日志拷贝及 `ant_tm_probe_url`） |
| `src/core/rpc_service.[ch]` | 统一 JSON 请求分派器（`ping`, `url.probe`, `task.add`, `task.list`, `task.get`, `task.control`, `task.remove`, `task.logs`, `stats.get`, `config.get/set`, `update.check`） |
| `src/core/ipc_pipe.[ch]` | Win32 Overlapped Named Pipe 服务端/客户端，4 字节小端长度前缀帧，**当前登录用户 SID DACL + `PIPE_REJECT_REMOTE_CLIENTS`** |
| `src/cli/cli_backend.[ch]` | 统一后端路由（方案 A）：优先连 IPC → 自动后台拉起 `AntGet.exe --tray`（`bInheritHandles = FALSE` 防管道泄漏）→ 优雅回退进程内 `AntTaskManager` |
| `src/cli/cli_cmd.[ch]`, `src/cli/cli_main.c` | `wmain` UTF-16 参数解析、UTF-8 控制台输出、`Ctrl+C` 断点保存与全部 CLI 子命令 |
| `src/cli/mcp_server.[ch]` | MCP stdio JSON-RPC 2.0 服务器（Windows 强制 `_O_BINARY`，诊断日志严格输出至 `stderr`） |

## 3. 锁与线程安全不变量

1. **严格锁序**：`mgr->lock` → `task->lock`（绝不可反序；工作线程永不触碰 `mgr->lock`）。
2. **禁止持锁阻塞**：`ant_tm_remove_task` / `ant_tm_restart_task` / `ant_tm_shutdown` 必须先解锁 `mgr->lock` 再执行 `ant_engine_stop_and_wait` 与文件删除。
3. **GUI 零悬空指针**：`src/ui/` 通过 `task_id` 与 `AntTaskSnapshot` 值快照交互，IPC 线程变更任务后仅 `PostMessageW(hwndMain, WM_APP_IPC_SYNC, ...)`，即使模态弹窗打开也不会卡死 IPC。

## 4. MCP Tools & Resources 清单

- **协议版本协商**：支持 `2024-11-05` / `2025-03-26` / `2025-06-18`，`notifications/*` 严格静默不回包。
- **10 个 Tools**：`antget_probe_url`, `antget_add_download`（支持 `wait=true` 同步等待）, `antget_list_tasks`, `antget_get_task`, `antget_wait_task`, `antget_control_task`, `antget_remove_task`（默认 `delete_files=false`）, `antget_get_task_logs`, `antget_get_stats`, `antget_check_update`（只读查询发布版本）。
- **4 类 Resources**：`antget://tasks`, `antget://config`, `antget://tasks/{id}`, `antget://tasks/{id}/logs`（附 `resources/templates/list`）。

## 5. 端到端自测

```bat
build\test_core.exe
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```
