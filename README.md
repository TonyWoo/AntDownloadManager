# AntGet（网络蚂蚁 · 多协议多线程断点续传下载器）

[简体中文](README.md) | [English](README.en.md)

**AntGet（网络蚂蚁，当前版本 `v1.4`）** 是一款使用 **纯 C（C11）+ 原生 Win32 API + GDI+ Flat API + WinHTTP + Winsock2 + Windows CNG (`bcrypt.dll`)** 开发的轻量级 Windows 多协议多线程断点续传下载管理器。整体兼顾经典「网络蚂蚁（NetAnts）」原生体验与现代深色扁平视觉风格，**核心二进制（`AntGet.exe` 与 `antget-cli.exe`）零第三方运行时 DLL 依赖**（支持 Windows 7+）。

---

## 核心特性

### 1. 多协议下载与媒体引擎（可插拔架构）

- **HTTP / HTTPS 多线程断点续传（WinHTTP）**
  - 原生 TLS 安全连接、自动跟随重定向、`Content-Disposition`（含 RFC 5987 `filename*=`）UTF-8 文件名自动识别。
  - 支持 **1~16 线程**并发 `Range` 分段下载与**动态分片窃取（Work Stealing）**，自动对半切分慢速线程剩余区间以消除长尾。
  - 每个工作线程独立文件句柄 + 64 KB 内存缓冲无锁偏移写盘，预分配 `.antpart` 空间。
  - `.antmeta` 二进制断点元数据附带 **CRC32 校验**与临时文件原子替换（`MoveFileExW`），支持毫秒级暂停与冷重启续传；自动检查 `If-Range`（`ETag` / `Last-Modified`）并在不支持 `Range` 时优雅降级为单流下载。
  - 支持单任务限速、指数退避自动重连，以及**网络代理配置**（跟随系统代理 / 不使用代理 / 手动指定代理）。
  - **加密下载链接自动解码**：原生支持解析 `thunder://`（迅雷）、`flashget://`（快车）与 `qqdl://`（旋风）Base64 编码链接，自动还原真实 `HTTP/HTTPS` 或 `eD2k` 地址并接入多线程/P2P 引擎下载（支持剪贴板捕获、新建弹窗与 CLI）。

- **eD2k 电驴协议（纯 C11 Winsock2）**
  - 原生解析 `ed2k://|file|...` 链接（含 UTF-8 文件名、AICH、内置源及服务器）与关联系统 `ed2k://` 协议。
  - 支持多途径自动寻源：链接内 `|sources,ip:port|` → `|server,ip:port|` → `%LOCALAPPDATA%\AntGet\ed2k_servers.txt` → 内置默认公网服务器列表。
  - 针对 eD2k/eMule 网络定制：单 Peer 独占租约与指数退避冷却防同 IP 踢线、健康长连接跨分片复用、3 块流水线请求（兼容 `>4 GB` 扩展协议）、乱序 10 KB 帧精确字节覆盖表防空洞重组。
  - 下载完成落盘前强制执行完整 **eD2k MD4 根哈希（按 9,728,000 字节分块）端到端校验**，拒绝损坏数据重命名落盘。

- **原生 HLS（`.m3u8`）点播与直播录制（`proto_hls`）**
  - **零外部依赖**纯 C11 解析 HLS Master / Media 播放列表，多线程并发拉取 TS 分片；支持多清晰度识别（短边规格如 `1080p`/`720p` 与基于码率的体积估算）。
  - 支持 fMP4 `#EXT-X-MAP` 与 `#EXT-X-BYTERANGE`、Windows CNG (`bcrypt.dll`) **AES-128-CBC 分片解密**，以及 DRM 保护流（如 `SAMPLE-AES` / Widevine）识别拦截。
  - **实时直播流录制**：自动识别无 `#EXT-X-ENDLIST` 的动态直播流，支持设置最长录制时长（分钟）或随时通过工具栏/右键菜单「**停止并保存**」安全停录并封装落盘。

- **在线视频解析、合集批量下载与侧车工具（`yt-dlp` / `ffmpeg` / `deno`）**
  - **30+ 视频/音频站点识别**：内置支持 YouTube、Bilibili（含 `b23.tv`、`BV` 分P与直播）、X (Twitter)、抖音、TikTok、Instagram、Vimeo、Twitch、Dailymotion、小红书、微博、AcFun、Niconico、SoundCloud、Facebook、Reddit、腾讯视频、优酷、爱奇艺、芒果 TV、斗鱼、虎牙、快手等，并自动解包常见重定向跳转链接。
  - **清晰度、播放列表与直播封装**：新建任务弹窗支持异步解析媒体信息，**自动以清洗后的原视频标题命名保存文件**（提供「使用原名」一键恢复按钮，切换「仅音频」时实时同步 `.m4a`/`.mp4` 后缀）；支持切换清晰度 / 仅音频模式、展开 **YouTube 播放列表 / B站多P合集**多选批量添加；结合 `ffmpeg` 支持音视频无损混流（`-c copy`）以及直播先录 MPEG-TS 防中断损坏、停录后自动无损转码 MP4。
  - **新建任务支持类型提示**：弹窗内置 URL 占位提示、支持类型一行摘要及可展开的 4 类支持清单卡片（直链 / 迅雷编码链、30+ 视频站、HLS M3U8、eD2k）。
  - **内置工具管理器**：在「偏好设置 -> 媒体工具与代理」中自动探测 `PATH` 与 `%LOCALAPPDATA%\AntGet\tools\` 下的 `yt-dlp.exe`、`ffmpeg.exe`、`deno.exe`，支持图形化进度条**一键下载/更新**缺失工具或指定自定义路径。
  - **Cookies 导出与导入引导向导**：针对 Windows 新版 Edge / Chrome 锁定并 DPAPI 加密 Cookie 数据库的问题，内置「**Cookies 导出与导入引导向导**」（可从工具菜单、设置页或下载报错弹窗直接打开）：
    - 自动扫描下载/桌面目录近期导出的 `*cookie*.txt/.json` 文件，支持一键导入、剪贴板粘贴或本地浏览导入；
    - 兼容 **Netscape `cookies.txt`** 与 **Cookie-Editor JSON**，支持**多网站合并保存**到托管 `cookies.txt`；
    - 检测到本机安装 Firefox 时，也可一键切换为免扩展直接读取 Firefox 登录态。

### 2. 双主题双语现代 Win32 界面

- **分层透明启动画面 & 主题化关于窗口**：启动时呈现 GDI+ `UpdateLayeredWindow` 圆角启动画面与高清 AntGet 视觉徽标；支持主/副窗口高 DPI 自适应缩放。
- **一键深浅主题切换（`Ctrl+T`）**：完整保留经典 NetAnts 浅色原生风，同时支持深色现代扁平风（含 Windows 10/11 原生深色标题栏、扁平自绘工具栏、深色列表头与自绘复选框）。
- **中英文实时热切换**：主界面、菜单、侧边栏、托盘、对话框及状态提示支持「简体中文 / English」无缝实时切换并持久化保存。
- **网络蚂蚁经典可视化细节视图**：
  - 左侧矢量图标分类侧边栏（全部任务 / 正在下载 / 已暂停 / 已完成 / 下载出错，带实时计数角标）；
  - **蚂蚁区块图（Block Map）**：网格实时呈现各分片完成进度与每条线程当前写入位置（悬停显示精确字节偏移与线程编号）；
  - **单线程进度卡片（`Ant #1` ~ `Ant #16`）**、**60 秒渐变面积速度曲线**与**可按线程过滤的通信/引擎日志面板**。
- **高效桌面交互**：
  - **智能剪贴板监控**：启动快照 + 120ms 防抖 + 自复制抑制 + 模态防重入，可分别开关普通可下载链接与视频网站/`M3U8` 链接自动捕获；
  - **悬浮蚂蚁篮（Drop Basket）**：经典可拖动桌面悬浮窗（支持置顶切换与 OLE `IDropTarget` 拖放链接快捷新建下载）；
  - **单实例与系统托盘**：支持命令行传入 URL 自动唤醒已有实例、最小化后台运行及完成气泡提醒。

### 3. 命令行工具（CLI）、Named Pipe IPC 与 MCP Server

- **`antget-cli.exe`**：独立零第三方依赖控制台程序，支持直接多线程下载（`download` / `get`，支持 `Ctrl+C` 保存 `.antmeta` 断点）、链接探测（`probe`）、队列全生命周期控制（`add` / `list` / `status` / `wait` / `pause` / `resume` / `restart` / `remove` / `logs` / `stats` / `config`）、在线更新检查与应用（`update`）、无界面守护进程（`daemon`）与 `--json` 结构化输出。
- **用户隔离的 Named Pipe IPC**：使用当前登录用户 SID DACL 保护的 Named Pipe（`\\.\pipe\AntGet_IPC_S<SessionId>`）与运行中的 `AntGet.exe` 或 `daemon` 实时双向同步。
- **内置 MCP stdio Server（`antget-cli mcp`）**：实现 MCP JSON-RPC 2.0（协商版本 `2024-11-05` / `2025-03-26` / `2025-06-18`），提供 **10 个 Tools** 与 **4 类只读 Resources**，可直接接入 Claude Desktop、Cursor、VS Code、Antigravity 等 AI 客户端。

### 4. 在线自动更新与 Windows 安装包

- **GitHub Releases 自动更新与双二进制联动**：
  - GUI（「帮助 -> 检查更新...」，支持配置启动时后台静默检查与跳过版本）与 CLI（`antget-cli update --check / --apply`）均可获取最新发布并展示更新日志。
  - 下载阶段强制校验 **PE 二进制结构合法性**与 **SHA-256 摘要**（支持 `SHA256SUMS.txt` 与 GitHub Release API `digest`），并在重启替换时**同步原子更新 `AntGet.exe` 与同目录 `antget-cli.exe`**；任一文件校验失败均自动回滚。
- **Windows x64 安装包与绿色便携版**：
  - Inno Setup 6 双语安装向导支持当前用户免 UAC / 所有用户安装、桌面与开始菜单快捷方式、关联 `ed2k://` 协议、可选开机 `--minimized` 自启，并默认将安装目录加入用户/系统 `PATH`（卸载时精准清理）；同步提供便携版 ZIP 与 `SHA256SUMS.txt`。

---

## CLI 与 MCP 快速上手

```bat
:: 1. 直接多线程下载（支持 HTTP/HTTPS 与 eD2k，Ctrl+C 可保留断点）
build\antget-cli.exe download https://example.com/file.zip -d C:\Downloads -t 8

:: 2. 探测链接元数据（协议、文件名、大小、Range 支持与 eD2k 哈希，不实际下载）
build\antget-cli.exe probe https://example.com/file.zip --json

:: 3. 向运行中的 AntGet GUI（或后台daemon）添加任务并等待完成
build\antget-cli.exe add https://example.com/file.zip --wait
build\antget-cli.exe list

:: 4. 检查或应用 GitHub Releases 在线更新（支持同步更新 AntGet.exe 与 antget-cli.exe）
build\antget-cli.exe update --check --json
build\antget-cli.exe update --apply
```

### 运行模式说明（独立执行 vs GUI/Daemon IPC 联动）

| 命令 | 默认方式 | 具体行为 |
| :--- | :--- | :--- |
| `download` / `get` | **独立下载** | 在 `antget-cli.exe` 进程内直接运行引擎，不依赖也不启动 GUI，不修改 GUI 数据库。 |
| `probe` | **独立探测** | 进程内直接探测协议、文件名、大小、Range 支持与 eD2k 哈希，不会拉起 GUI。 |
| `add` / `list` / `status` / `wait` / `pause` / `resume` / `restart` / `remove` / `logs` / `stats` / `config` / `mcp` | **优先联动 GUI** | 1. 检测到 `AntGet.exe` 或 `daemon` 在线 → 通过 Named Pipe 同步；<br>2. 均未运行 → 自动静默拉起同目录 `AntGet.exe --tray` 到托盘；<br>3. 未找到 `AntGet.exe` → 自动回退到进程内独立引擎。 |
| `update` | **就地检测/替换** | 检测最新 Release；执行 `--apply` 时完成双二进制下载校验并协调同目录 `AntGet.exe` 退出与替换重启。 |
| `daemon` | **无界面守护进程** | 不启动窗口，由 `antget-cli.exe` 常驻后台托管任务队列并开放 Named Pipe 供其他 CLI/MCP 连接。 |

常用全局开关：
- `--standalone`：任何命令强制进程内独立执行，不连接也不拉起 GUI。
- `--ipc`：强制仅连接已运行的 `AntGet.exe` / `daemon`，离线时直接返回退出码 `4`。
- `--no-auto-launch`：GUI 未运行时不自动拉起，直接回退到进程内独立引擎。
- `--json` / `--pipe <name>`：分别切换 JSON 结构化输出或自定义 Named Pipe 路径。

### MCP Server 工具与资源清单

- **10 个 MCP Tools**：
  - `antget_probe_url`：探测链接协议、文件名、字节大小、Range 支持、ETag 与 eD2k MD4 哈希（只读）
  - `antget_add_download`：添加下载任务（可选线程数、限速、保存路径、`wait=true` 同步等待结果文件）
  - `antget_list_tasks`：按状态列出任务及全局速度统计
  - `antget_get_task`：查询单任务快照（可选返回分片区间与单线程状态）
  - `antget_wait_task`：阻塞等待指定任务进入终态（完成/出错/暂停）
  - `antget_control_task`：控制任务生命周期（`start` / `pause` / `restart` / `start_all` / `pause_all`）
  - `antget_remove_task`：移除任务（默认保留已完成文件，需显式传 `delete_files=true` 才删盘）
  - `antget_get_task_logs`：拉取任务环形日志用于排障（支持按 `thread_index` 与 `limit` 过滤）
  - `antget_get_stats`：获取全局速率、任务计数、默认保存目录与已注册协议列表
  - `antget_check_update`：只读查询最新 GitHub Release 版本、更新日志及校验元数据
- **4 类 MCP Resources**：`antget://tasks`、`antget://config`、`antget://tasks/{id}`、`antget://tasks/{id}/logs`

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

> 可附加 `["mcp", "--mode", "standalone"]` 在无 GUI 环境下以纯独立引擎运行。

---

## 构建说明

兼容 **MinGW-w64 (GCC)**（优先推荐）与 **Visual Studio (MSVC)**，同时编译 `AntGet.exe`、`antget-cli.exe` 与核心单元测试 `test_core.exe`：

### 方式 1：一键批处理（MinGW-w64）

```bat
cmd /c build.bat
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

---

## 自动化验证（单元测试与离线端到端自测）

全部测试均可**完全离线**运行，不依赖外网：

```bat
:: 1. 纯 C11 核心单元测试（359 项断言）
build\test_core.exe

:: 2. HTTP Range 多线程并发、断点重启续传、单流降级与 SHA-256 校验（3 场景）
python tests\range_test_server.py --self-test build\test_core.exe

:: 3. eD2k Mock Server/Peer 多源寻源、乱序帧重组、MD4 篡改拦截与 8 线程压测（4 场景）
python tests\ed2k_test_server.py --self-test build\test_core.exe

:: 4. HLS Master/VOD TS、fMP4 BYTERANGE/MAP、DRM 拦截与直播动态停录自测（5 场景）
python tests\hls_test_server.py --self-test build\test_core.exe

:: 5. 离线 Mock yt-dlp 画质/DASH 体积解析、B站多P、直播探测与停录混流自测（5 场景）
python tests\ytdlp_mock_test.py --self-test build\test_core.exe

:: 6. 离线 Mock GitHub Releases API、PE+SHA256 校验与 GUI/CLI 双二进制更新自测（8 场景）
python tests\update_test_server.py --self-test build\test_core.exe

:: 7. CLI 下载/探测、Daemon Named Pipe IPC、MCP stdio 与 CLI update 端到端自测
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```

---

## Windows 安装包构建与 CI 发版

本地打包需先安装 [Inno Setup 6](https://jrsoftware.org/isinfo.php)（或执行 `winget install JRSoftware.InnoSetup`）：

```bat
cmd /c build.bat
python installer\package.py --check-imports --out-dir dist
```

- `--check-imports` 会验证 `AntGet.exe` 与 `antget-cli.exe` 的 PE 导入表仅包含 Windows 内置系统 DLL（零第三方运行时依赖）。
- 产物输出到 `dist\` 目录：
  - `AntGet-<ver>-win64-setup.exe`：中英文双语 Windows x64 安装向导
  - `AntGet-<ver>-win64-portable.zip`：免安装绿色便携版（含 `AntGet.exe`、`antget-cli.exe` 与 `README.md`）
  - `AntGet.exe` / `antget-cli.exe` 与全量 `SHA256SUMS.txt` 校验清单

推送 `v*` 标签（例如 `git tag v1.4.0 && git push origin v1.4.0`）后，GitHub Actions（`.github/workflows/build.yml`）会自动完成 MinGW 编译、全部单测与本地端到端自测、PE 零依赖检查、Inno Setup 打包与静默安装/卸载冒烟测试，并自动发布 GitHub Release。
