# AGENTS.md — AntGet (网络蚂蚁)

> 本文档面向 AI Coding Agent，严格采用**渐进式披露（Progressive Disclosure）**：根目录仅保留全局硬性约束、快捷验证命令与按需路由索引；涉及任何特定子系统修改前，必须先按下方路由表读取对应的 `docs/agent/*.md` 专题文档，避免一次性加载无关上下文。

## 项目概览

**AntGet（网络蚂蚁）** 是基于 **纯 C（C11）+ 原生 Win32 API + GDI+ Flat API + WinHTTP + Winsock2** 的 Windows 多协议多线程断点续传下载器（当前内置 **HTTP/HTTPS** 与 **eD2k 电驴**，并通过插件注册表预留 **BitTorrent / Magnet / FTP** 扩展），**零第三方运行时依赖**（目标平台 Windows 7+，`_WIN32_WINNT=0x0601`）。应用品牌与版本号统一定义在 [res/app_brand.h](res/app_brand.h)（单一事实源，C 代码与 `.rc` 共享）。

## 常用构建与验证命令

```bat
:: 1. 编译主程序、CLI/MCP 与单元测试（需 MinGW-w64 GCC，自动探测 C:\msys64\mingw64\bin）
cmd /c build.bat

:: 2. 运行全部核心单元测试（CRC32、URL/剪贴板、MD4、eD2k、协议路由、分片窃取、.antmeta、i18n、JSON、RPC、Named Pipe IPC、Updater/SHA256）
build\test_core.exe

:: 3. 运行本地 HTTP、eD2k、自动更新与 CLI/MCP 端到端自测（均离线运行，SHA-256 / MD4 校验）
python tests\range_test_server.py --self-test build\test_core.exe
python tests\ed2k_test_server.py --self-test build\test_core.exe
python tests\update_test_server.py --self-test build\test_core.exe
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```

备选构建方式：`make && make test`（MSYS2/MinGW，与 `.github/workflows/build.yml` CI 一致）或 `cmake -B build && cmake --build build --config Release`（MinGW/MSVC）。

## 代码库结构速览

| 路径 | 职责 |
| :--- | :--- |
| `src/main.c`, `src/app.[ch]`, `src/common.h` | 入口、单实例互斥、启动编排、全局状态 `g_app`、设置持久化、Winsock2/Win32 基础头与消息 ID |
| `src/core/` | 通用协议注册表 (`protocol`)、协议无关调度器 (`engine`)、任务管理器 (`task_manager`)、统一 JSON RPC (`rpc_service`)、Named Pipe IPC (`ipc_pipe`)、HTTP 插件 (`proto_http`, `http_client`)、eD2k 插件 (`proto_ed2k`)、任务状态 (`task`)、断点/DB 存储 (`storage`)、测速 (`speed_meter`) |
| `src/util/` | 多协议 URL 与剪贴板解析 (`url_parser`)、eD2k 链接解析 (`ed2k_link`)、CRC32 (`crc32`)、MD4 (`md4`)、纯 C11 JSON (`json`)、中英文 i18n (`i18n`)、环形日志 (`ring_log`) |
| `src/cli/` | 独立控制台可执行文件 `antget-cli.exe`：入口 (`cli_main`)、双模 IPC/独立后端 (`cli_backend`)、CLI 子命令 (`cli_cmd`) 与 stdio MCP Server (`mcp_server`) |
| `src/ui/` | 主窗口 (`main_window`)、启动画面 (`splash_wnd`)、关于窗口 (`about_dlg`)、偏好设置 (`settings_dlg`)、新建任务 (`new_task_dlg`)、GDI+ 封装 (`gfx`)、双主题 (`theme`) 及各自定义控件 |
| `res/` | 单源品牌头 (`app_brand.h`)、图标/高清 Logo (`ant.ico`, `logo.png`, `logo_master.png`)、Logo 方案归档库 (`logos/`)、资源脚本 (`app.rc`, `resource.h`)、DPI 清单 (`app.manifest`) |
| `tools/` | 图标构建脚本 `make_ico.py`（现行）与早期原型 `gen_icon.c`（已废弃） |
| `installer/` | Windows 安装包 (`AntGet.iss` Inno Setup 6 脚本，集成 `AntGet.exe` 与 `antget-cli.exe` 及可选 PATH 注入) 与发布打包脚本 (`package.py`) |
| `tests/` | 核心单元测试 (`test_core.c`)、本地 HTTP Range 自测 (`range_test_server.py`)、Mock eD2k Server/Peer 自测 (`ed2k_test_server.py`)、Mock Release 自动更新自测 (`update_test_server.py`) 与 CLI/MCP 端到端自测 (`cli_mcp_test.py`) |
| `.github/workflows/` | GitHub Actions CI（`build.yml`：MSYS2 MinGW-w64 构建 `AntGet.exe` 并跑单测） |

## 全局硬性约束（Always Follow）

1. **纯 C11 与零第三方依赖**：严格使用 `-std=c11 -Wall -Wextra -Wno-unused-parameter`，不得引入 C++ 代码或第三方运行时库；所有 Win32 API 必须使用宽字符 `W` 版本（`-DUNICODE -D_UNICODE`），源码统一 UTF-8（`-finput-charset=UTF-8`）；`common.h` 中 `<winsock2.h>` 必须始终位于 `<windows.h>` 之前。
2. **三份构建文件必须同步**：增删任何 `.c` 文件、嵌入资源或系统链接库时，必须同时更新 `build.bat`、`Makefile` 和 `CMakeLists.txt`（CI 依赖 `Makefile`）。
3. **核心逻辑与 UI 严格解耦**：`test_core.exe` 仅链接 `src/util/` + `src/core/`，不链接 `src/ui/`；任何可单元测试的纯逻辑（URL/协议解析、哈希、Peer 调度、字节覆盖、分片算法、序列化）都应放在 `src/util/` 或 `src/core/`，禁止反向依赖 `src/ui/`。
4. **线程安全与 UI 快照隔离**：工作线程不得直接操作 HWND/GDI；所有状态变更通过 `task->lock` 保护，跨线程通知仅使用 `PostMessageW(..., WM_APP_TASK_EVENT, ...)`；UI 渲染统一通过 `ant_task_capture_snapshot()` 获取无锁快照；瞬时取消 I/O（关句柄/套接字）必须在释放 `task->lock` 后执行。
5. **双主题、双语与单源品牌规范**：界面色值统一从 `ant_theme_colors()` 读取，对话框复选框必须使用 `BS_OWNERDRAW` + `ant_gfx_draw_checkbox()`；文案统一走 `ant_tr()`（中英文同步维护）；应用品牌名/版本号只从 `res/app_brand.h` 引用，禁止在业务代码中硬编码应用名称。
6. **运行时数据路径**：用户配置 (`settings.ini`)、任务数据库 (`tasks.dat`) 与可选 eD2k 服务器列表 (`ed2k_servers.txt`) 统一保存在 `%LOCALAPPDATA%\<ANT_BRAND_DATA_DIR>\`（当前为 `%LOCALAPPDATA%\AntGet\`，首次启动自动兼容迁移旧目录 `NetAntX` / `AntDownloadManager`），不得写入可执行文件目录。

## 按需深入阅读（Progressive Disclosure）

**仅在任务涉及对应子系统时读取相应文档：**

| 当你需要修改或排查…… | 先阅读 |
| :--- | :--- |
| 通用调度器、动态分片窃取、锁与暂停规则、`.antmeta`/`.antpart`/`tasks.dat` 持久化、HTTP/剪贴板 URL 识别 | [docs/agent/core-engine.md](docs/agent/core-engine.md) |
| 多协议插件注册表 (`AntProtocolHandler`)、eD2k 协议（Server/Peer 调度、独占租约、乱序覆盖表、MD4 校验）、以及新增 BitTorrent / Magnet / FTP 插件 | [docs/agent/protocol-plugins.md](docs/agent/protocol-plugins.md) |
| CLI (`antget-cli.exe`)、MCP stdio Server、纯 C11 JSON、Named Pipe IPC 与 `AntTaskManager` / RPC 分发层 | [docs/agent/cli-and-mcp.md](docs/agent/cli-and-mcp.md) |
| 主窗口、启动画面 (`UpdateLayeredWindow`)、关于窗口、GDI+ Flat API、深浅主题、中英文 i18n、设置/新建对话框、剪贴板监听、悬浮蚂蚁篮、托盘与控件 ID | [docs/agent/ui-architecture.md](docs/agent/ui-architecture.md) |
| 品牌改名 (`res/app_brand.h`)、Logo 归档库 (`res/logos/`) 与 `tools/make_ico.py`、`.rc`/DPI 适配、三端构建同步、CI 与零依赖检查 | [docs/agent/assets-and-build.md](docs/agent/assets-and-build.md) |
| 编写核心单测 (`test_core.c`)、执行本地 HTTP / eD2k 端到端自测、使用 `PrintWindow` 截图验收 Win32 UI | [docs/agent/testing-and-verification.md](docs/agent/testing-and-verification.md) |

## 提交前检查清单

- [ ] `cmd /c build.bat` 零警告、零错误通过。
- [ ] `build\test_core.exe` 全部断言通过（新增纯逻辑须同步补充测试）。
- [ ] 涉及引擎/存储/HTTP 改动时，`python tests\range_test_server.py --self-test build\test_core.exe` 通过。
- [ ] 涉及协议注册表/eD2k 改动时，`python tests\ed2k_test_server.py --self-test build\test_core.exe` 通过。
- [ ] 涉及自动更新/校验改动时，`python tests\update_test_server.py --self-test build\test_core.exe` 通过。
- [ ] 涉及 CLI / MCP / IPC / RPC 改动时，`python tests\cli_mcp_test.py --self-test build\antget-cli.exe` 通过。
- [ ] 涉及 UI/主题/图标改动时，分别在**深色与浅色主题**下核验视觉效果及可读性；新增链接库时核验 PE 导入表无第三方 DLL。
