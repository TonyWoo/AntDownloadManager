# Testing & Live Verification Guide

> 适用于编写测试、验证下载引擎正确性或对 Win32 GUI / 剪贴板功能进行自动化与视觉回归。

## 1. 核心单元测试（`tests/test_core.c`）

编译并执行：
```bat
cmd /c build.bat
build\test_core.exe
```

当前覆盖范围（纯内存/临时文件，无需外网）：
- `test_crc32`：标准 CRC32 校验向量 (`"123456789"` → `0xCBF43926`)。
- `test_url_parser`：HTTP/HTTPS 校验、端口与查询串解析、UTF-8 百分比解码文件名、`Content-Disposition` 与 RFC 5987 `filename*=`、剪贴板单行 URL 提取 (`ant_extract_clipboard_url`) 及可下载文件判定 (`ant_is_downloadable_url`，含路径扩展名、查询参数 `filename=` / `response-content-disposition=`、网页过滤、自定义/空扩展名列表)。
- `test_md4_and_ed2k_hash`：RFC 1320 MD4 标准向量、Hex 编解码与 eD2k 文件根哈希往返。
- `test_ed2k_link_and_protocol_registry`：`ed2k://|file|...` 解析（UTF-8 文件名、AICH、内置源/服务器）、剪贴板识别、通用协议注册表路由及动态扩展模拟 BT 插件。
- `test_ed2k_peer_pool_and_coverage`：单 Peer 独占租约防重连冲突、指数冷却/永久失效状态机、乱序 10 KB 帧无空洞字节覆盖表、重复帧去重及动态分片窃取截断边界。
- `test_segment_init_and_steal`：多段初始化与动态分片窃取边界连续性。
- `test_meta_roundtrip`：`.antmeta` 原子保存、CRC32 校验、冷加载后 `SEG_ACTIVE` 重置为 `SEG_PENDING` 且精确保留偏移。
- `test_i18n`：中英文全量文案表非空完整性与语言码解析。
- `test_json`：纯 C11 JSON 读写往返、UTF-8 BOM、UTF-16 中文与 `\uXXXX` 代理对解码、控制字符转义、科学计数法、NaN/Inf 保护、重复键覆盖、64 层深度限制与各类畸形/非法代理对拒绝。
- `test_task_manager_and_rpc`：全量限速单位/分类别名解析、`AntTaskManager` 生命周期、路径穿越文件名清洗、线程数钳位、`url.probe` / `task.add` / `task.list` / `task.get` / `task.control` / `task.logs`（按线程过滤与尾行截断）/ `stats.get` / `config.get/set`（含临时模式不污染用户配置）及 JSON-RPC 错误码（`-32700` ~ `-32003`）。
- `test_ipc_pipe_loopback`：默认管道命名校验、Win32 Named Pipe 环回通信（当前用户 DACL）、UTF-8 中文文件名往返、100 KB 跨块大帧校验、8 线程 × 10 请求（80 并发）压力测试与停服后 `UNAVAILABLE` 返回。
- `test_mcp_protocol`：进程内 C 单元测试覆盖 `ant_mcp_dispatch_line`（协议版本协商、通知静默不回包、字符串/整数/null ID、畸形 JSON/未知方法/未知工具错误码、10 Tools schema & annotations 完整性、`resources/list` / `resources/templates/list` / `resources/read` 与 `file://` 安全拦截）。

> 原则：新增任何不依赖窗口句柄的解析、状态机或算法逻辑，都应暴露在 `src/util/` 或 `src/core/` 并在 `tests/test_core.c` 补充 `ASSERT_TRUE` 用例。

## 2. 本地协议端到端自测（HTTP & eD2k）

```bat
python tests\range_test_server.py --self-test build\test_core.exe
python tests\ed2k_test_server.py --self-test build\test_core.exe
python tests\update_test_server.py --self-test build\test_core.exe
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```

- `tests/range_test_server.py`：本地多线程 HTTP 服务器（~4.01 MB 确定性负载 + SHA-256 校验），验证 8 线程 Range 并发、暂停冷重启续传与单流降级 3 个场景。
- `tests/ed2k_test_server.py`：本地 Mock eD2k TCP Server + 多 Peer 集群，验证 4 个场景：
  1. 多 Peer 直连并发下载（MD4 + SHA-256 校验）；
  2. eD2k 服务器寻源（`OP_LOGINREQUEST`/`OP_GETSOURCES`）+ 排队名次 + 暂停冷重启续传；
  3. 篡改数据拦截（MD4 校验失败拒绝落盘）；
  4. **8 线程综合回归压测**：严格单 IP 防重连（校验 0 违规）、长连接跨分片复用、乱序 10 KB 帧无空洞重组、中途断连平滑接管、永久排队 Peer 下 100% 瞬间唤醒不卡死。

## 3. Win32 GUI 与剪贴板自动化视觉验证技巧

修改 UI、主题、启动画面或剪贴板监听时，推荐编写一次性 Python (`ctypes` + `Pillow`) 验收脚本（存放在临时目录，勿提交到仓库）：

- **锁屏/受限会话截图**：优先调用 `user32.PrintWindow(hwnd, hdc_mem, 2 /* PW_RENDERFULLCONTENT */)` 而非 `ImageGrab.grab()`，在锁屏或桌面不可抓屏环境下依然能精准截取含 GDI+ 与 `UpdateLayeredWindow` 的窗口内容。
- **DPI 感知**：抓图脚本需先调用 `shcore.SetProcessDpiAwareness(2)`，否则 `GetWindowRect` 返回逻辑坐标会导致截图裁切错位。
- **关键自动化消息与窗口类**：
  - 窗口类：`AntGetSplashWnd`、`AntGetMainWnd`（由 `res/app_brand.h` 派生）、`AntDropBasketWnd`、`AntSettingsDialogClass`、`AntNewTaskDialogClass`、`AntAboutDialogClass`。
  - 触发命令 (`PostMessageW(hwndMain, WM_COMMAND, id, 0)`)：
    - 浅色 / 深色主题：`1204` (`IDM_VIEW_THEME_LIGHT`) / `1205` (`IDM_VIEW_THEME_DARK`)
    - 打开偏好设置：`1251` (`IDM_TOOLS_SETTINGS`)
    - 打开关于窗口：`1301` (`IDM_HELP_ABOUT`)
    - 安全退出：`1002` (`IDM_FILE_EXIT`)
  - 剪贴板联调顺序：先写入普通文本再启动程序 → 验证启动不误弹 → 写入 `https://example.com/index.html` 验证被忽略 → 写入 `https://cdn.example.com/demo.zip` 验证自动弹出 `AntNewTaskDialogClass` 并核验 `IDC_NEW_URL (2201)` 与 `IDC_NEW_FILENAME (2204)` 文本 → 测试结束后清空剪贴板并发送 `IDM_FILE_EXIT` 正常退出。
