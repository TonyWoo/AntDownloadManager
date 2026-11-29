# AntGet（网络蚂蚁 · 多线程断点续传下载器）

使用 **纯 C（C11）+ 原生 Win32 API + WinHTTP** 开发的轻量级 Windows 多线程断点续传下载管理器，致敬经典「网络蚂蚁（NetAnts）」原生浅色界面风格，零第三方依赖。

## 核心特性

- **多线程断点续传引擎（WinHTTP）**
  - 支持 HTTP/HTTPS（原生 TLS 1.2/1.3）、自动跟随重定向、`Content-Disposition` UTF-8 文件名自动识别。
  - 支持 **1~16 线程**并发 `Range` 分段下载与**动态分片窃取（Work Stealing）**，自动分裂慢速线程剩余区间消除长尾。
  - 每个工作线程独立文件句柄 + 64 KB 内存缓冲无锁偏移写盘，预分配 `.antpart` 空间。
  - `.antmeta` 二进制断点元数据附带 **CRC32 校验** 与临时文件原子替换（`MoveFileExW`），支持强制暂停与重启软件后精准续传；自动检测 `If-Range`（`ETag` / `Last-Modified`）并在不支持 `Range` 的服务器上优雅降级为单线程流式下载。
  - 支持单任务限速、指数退避自动断线重试与毫秒级暂停中断。
- **双主题切换 + 网络蚂蚁经典可视化界面（原生 Win32 + 双缓冲 GDI）**
  - **一键深色/浅色主题切换（`视图 -> 深色/浅色主题` 或 `Ctrl+T`）**：完整保留「Windows 原生浅色经典 NetAnts」风格，同时支持一键切换「深色现代扁平风」（含 Windows 10/11 原生深色标题栏 `DWMWA_USE_IMMERSIVE_DARK_MODE`、扁平工具栏、自定义图标侧边栏、深色列表头与记忆上次主题配置）。
  - **带自定义矢量图标的左侧任务侧边栏**：为「全部任务 / 正在下载 / 已暂停 / 已完成 / 下载出错」绘制专属图标与胶囊计数角标。
  - **蚂蚁区块图（Block Map）**：网格矩阵实时展示全文件每一块的完成状态与每个线程的写入推进位置（按线程区分颜色 + 鼠标悬停 Tooltip 显示精确字节偏移与线程编号）。
  - **单线程进度监控面板**：为每个蚂蚁线程（`Ant #1` ~ `Ant #16`）独立展示负责区间、专属色进度条、瞬时线程速度、累计搬运字节与当前状态。
  - **实时速度曲线 & 线程日志**：60 秒面积波形图与支持按线程过滤的 HTTP 通信/引擎日志。
  - **悬浮蚂蚁篮（Drop Basket）**：经典可拖动桌面悬浮窗，支持从浏览器直接**拖放链接**快速新建下载，实时显示全局速度与进度。
  - **系统托盘通知**：支持后台下载最小化到托盘与下载完成气泡提醒。
- **命令行工具（CLI）与 MCP Server（`antget-cli.exe`）**
  - 纯 C11 零依赖控制台程序，支持直接多线程下载（`download`/`get`，支持 `Ctrl+C` 断点保存）、队列管理（`add`/`list`/`status`/`wait`/`pause`/`resume`/`restart`/`remove`/`logs`/`probe`/`stats`/`config`）、无界面守护进程（`daemon`）与 `--json` 结构化输出。
  - 通过本机 Named Pipe（仅限当前用户 ACL）自动与运行中的 `AntGet.exe` 实时同步；GUI 未运行时自动以 `--tray` 后台拉起或优雅回退到进程内引擎。
  - 内置 **MCP (Model Context Protocol) stdio Server**（`antget-cli mcp`），提供 9 个下载管理 Tools 与 4 类只读 Resources，可直接接入 Claude Desktop、Cursor、VS Code、Antigravity 等 AI 客户端。

## CLI 与 MCP 快速上手

```bat
:: 直接多线程下载（支持 HTTP/HTTPS 与 eD2k）
build\antget-cli.exe download https://example.com/file.zip -d C:\Downloads -t 8

:: 探测链接元数据（不下载）
build\antget-cli.exe probe https://example.com/file.zip --json

:: 向运行中的 AntGet GUI 添加任务并等待完成
build\antget-cli.exe add https://example.com/file.zip --wait
build\antget-cli.exe list
```

### 运行模式（独立下载 vs GUI 联动）

`antget-cli.exe` 同时支持**进程内独立下载**与 **Named Pipe 联动 GUI / 守护进程**，默认按命令类型自动选择：

| 命令 | 默认方式 | 具体行为 |
| :--- | :--- | :--- |
| `download` / `get` | **独立下载** | 在 `antget-cli.exe` 进程内直接运行多线程引擎，不依赖也不启动 GUI，不改动 GUI 的任务数据库（支持 `Ctrl+C` 保存 `.antmeta` 断点）。 |
| `probe` | **独立探测** | 进程内直接探测协议、文件名、大小、Range 支持与 eD2k 哈希，不会拉起 GUI。 |
| `add` / `list` / `status` / `wait` / `pause` / `resume` / `restart` / `remove` / `logs` / `stats` / `config` 与 `mcp` | **优先联动 GUI** | 1. 检测到 `AntGet.exe` 或 `daemon` 已运行 → 通过 Named Pipe 同步到 GUI 后台下载，界面实时可见；<br>2. 未运行时 → 自动静默拉起同目录 `AntGet.exe --tray` 到系统托盘；<br>3. 找不到 `AntGet.exe` 时 → 自动回退到进程内独立引擎。 |
| `daemon` | **无界面独立后台** | 无需 GUI，由 `antget-cli.exe` 常驻后台托管下载并开放 Named Pipe 供其他 CLI/MCP 连接。 |

**手动强制切换参数**：
- `--standalone`：任何命令均强制进程内独立执行，绝不连接或拉起 GUI。
- `--ipc`：强制仅连接已运行的 `AntGet.exe` / `daemon`（包括 `download`），未运行时直接返回退出码 `4`。
- `--no-auto-launch`：GUI 已运行时走 IPC，未运行时不自动拉起 GUI，直接回退到进程内独立模式。

```bat
:: 强制以进程内独立模式运行队列命令或 MCP Server
build\antget-cli.exe --standalone add https://example.com/file.zip --wait
build\antget-cli.exe mcp --mode standalone

:: 仅连接已运行的 GUI / daemon（不自动拉起）
build\antget-cli.exe --ipc download https://example.com/file.zip
build\antget-cli.exe --no-auto-launch list
```

**MCP 客户端配置示例（Claude Desktop / Cursor / VS Code / Antigravity）**：
```json
{
  "mcpServers": {
    "antget": {
      "command": "C:\\Path\\To\\antget-cli.exe",
      "args": ["mcp"]
    }
  }
}
```

## 构建说明

兼容 **MinGW-w64 (GCC)**（优先推荐）与 **Visual Studio (MSVC)**：

### 方式 1：一键批处理（MinGW-w64）
```bat
build.bat
```
产物位于 `build\AntGet.exe`、`build\antget-cli.exe` 与 `build\test_core.exe`。

### 方式 2：Makefile（MSYS2 / MinGW-w64）
```bash
make
make test
```

### 方式 3：CMake（同时支持 MinGW-w64 与 MSVC）
```bash
cmake -B build
cmake --build build --config Release
```

## 自动化验证

```bash
build\test_core.exe
python tests\range_test_server.py --self-test build\test_core.exe
python tests\ed2k_test_server.py --self-test build\test_core.exe
python tests\update_test_server.py --self-test build\test_core.exe
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```

## CLI、自动更新与 Windows 安装包集成

- **自动更新联动**：
  - GUI 在线更新（`帮助 -> 检查更新`）会自动下载并 SHA-256 校验 `AntGet.exe` 与同版本的 `antget-cli.exe`，重启替换时同步更新两个可执行文件。
  - CLI 支持 `antget-cli update [--check] [--apply] [--api-url <url>]`：检测或应用更新；若安装目录下同时存在 `AntGet.exe` 且正在运行，会通知其优雅退出并在双二进制替换完成后按原状态重启。
  - 统一 RPC (`update.check`) 与第 10 个 MCP 工具 (`antget_check_update`) 支持通过 AI Agent 查询最新版本及下载校验信息。
- **Windows 安装包与便携版**：
  - `installer\AntGet.iss` 与 `installer\package.py` 会同时打包 `AntGet.exe` 与 `antget-cli.exe`（安装包 + 便携版 ZIP + `SHA256SUMS.txt`）。
  - 安装向导默认勾选“将安装目录添加到 PATH 环境变量”（`addtopath`），安装后可直接在任意终端运行 `antget-cli`，卸载时精准清理 PATH 项。

## Windows 安装包构建与发版

本地构建安装包（需已安装 [Inno Setup 6](https://jrsoftware.org/isinfo.php)，或通过 `winget install JRSoftware.InnoSetup` 安装）：

```bash
cmd /c build.bat
python installer\package.py --check-imports
```

产物输出到 `dist\` 目录：
- `AntGet-<ver>-win64-setup.exe`：中英文双语 Windows x64 安装向导（支持当前用户免 UAC / 所有用户双模式、快捷方式、可选开机自启、`ed2k://` 协议关联、卸载可选保留数据）。
- `AntGet-<ver>-win64-portable.zip`：免安装绿色便携版。
- `SHA256SUMS.txt`：产物 SHA-256 校验清单。

推送 `v*` 标签（例如 `git tag v1.3.0 && git push origin v1.3.0`）后，GitHub Actions 会自动编译、运行测试与安装包冒烟测试并发布 GitHub Release。
