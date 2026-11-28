# Core Engine & Persistence Guide

> 适用于修改 `src/core/`、`src/util/` 或排查多线程下载、断点续传、URL/剪贴板识别逻辑。

## 1. 模块边界

- `src/core/protocol.[ch]`：通用多协议插件注册表（`AntProtocolHandler` 虚表 + `AntEngineCallbacks` + `AntUriInfo`），当前内置 `HTTP/HTTPS` (`proto_http.c`) 与 `eD2k` (`proto_ed2k.c`)，并预留 `ANT_PROTO_BT` / `ANT_PROTO_FTP` 枚举与能力位，新增协议（如 BitTorrent/Magnet）只需实现插件并在 `ant_protocol_register_builtins()` 注册即可。
- `src/core/task.[ch]`：`AntTask` 协议无关核心数据结构（含 `protocol`、`content_hash[32]`、`proto_ctx`）、状态枚举、路径构建 (`ant_task_rebuild_paths`) 与 UI 快照捕获 (`ant_task_capture_snapshot`)。
- `src/core/engine.[ch]`：协议无关任务协调入口、初始分段 (`ant_engine_init_segments`)、动态分片窃取 (`ant_engine_acquire_segment_locked`) 及多态暂停/中止分发。
- `src/core/proto_http.c` + `src/core/http_client.[ch]`：HTTP/HTTPS 协议插件（全局 WinHTTP 会话管理、HEAD/Range 探测、多线程分段流式下载与单任务限速）。
- `src/core/proto_ed2k.[ch]`：纯 C Winsock2 (`ws2_32.dll`) eD2k 协议插件（详见 [protocol-plugins.md](protocol-plugins.md)）。
- `src/core/storage.[ch]`：`.antpart` 预分配、`.antmeta` CRC32 原子持久化、`tasks.dat` 任务列表读写、应用目录与默认下载目录解析。
- `src/core/speed_meter.[ch]`：滑动窗口速度统计与 60 秒历史采样。
- `src/util/md4.[ch]` & `src/util/ed2k_link.[ch]`：纯 C RFC 1320 MD4、eD2k 多分片根哈希计算与 `ed2k://|file|...` 链接解析。
- `src/util/url_parser.[ch]`：多协议 URL 识别 (`ant_is_supported_url`)、HTTP URL 拆解、`Content-Disposition` (含 RFC 5987 `filename*=UTF-8''`)、文件名清洗、字节/速度/ETA 格式化、剪贴板单行 URL 提取 (`ant_extract_clipboard_url`) 与可下载文件识别 (`ant_is_downloadable_url`)。

## 2. 线程模型与锁规则（关键不变量）

每个运行中的 `AntTask` 由 **1 个调度线程** + **1~16 个工作线程**构成：

1. **锁顺序与禁止持锁阻塞**：
   - `task->lock`（`CRITICAL_SECTION`）仅用于保护内存字段（`status`、`segments[]`、`threads[]`、`hProbeRequest`、`threads[i].hRequest`、协议私有 `proto_ctx` 中的套接字/Peer 池等）。
   - **禁止**在持有 `task->lock` 时执行磁盘 I/O、网络 I/O、`WaitForSingleObject`、`WinHttpCloseHandle` 或 `closesocket`。
2. **多态毫秒级暂停/中止机制（`ant_engine_pause_task`）**：
   - 先设置 `TASK_PAUSING` 与 `InterlockedExchange(&task->cancel_flag, 1)`，随后分派给对应协议插件的 `handler->abort_task(task)`。
   - 各插件在 `task->lock` 内拷贝活动句柄/套接字到局部数组并置空，**解锁后**逐个关闭（HTTP 调用 `WinHttpCloseHandle`，eD2k 调用 `shutdown` + `closesocket`），立即唤醒阻塞中的工作线程，避免死锁。
3. **无锁并发写盘**：
   - 每个工作线程独立 `CreateFileW(task->part_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, ...)` 并通过 `SetFilePointerEx` 写入互不重叠的字节区间（每线程 64 KB 写缓冲 `ANT_WRITE_BUF_SIZE`）。
4. **动态分片窃取（Work Stealing）**：
   - 空闲线程先领取 `SEG_PENDING` 分片；若无待领分片且 `supports_range == true` 且 `segment_count < ANT_MAX_SEGMENTS (128)`，则寻找剩余字节最大的 `SEG_ACTIVE` 分片，在剩余 `>= 2 * ANT_MIN_SPLIT_SIZE (512 KB)` 时从 `mid` 对半切分，缩短受害分片的 `end_offset` 并创建尾部新分片。
   - 受害线程在读取循环中每次写盘都需检查自身 `end_offset` 是否已被其他线程动态缩减。

## 3. 持久化文件格式

所有二进制结构使用 `#pragma pack(push, 1)`；修改字段时务必递增对应 `*_VERSION` 或保持兼容：

| 文件 | 位置 | 校验与原子性 | 说明 |
| :--- | :--- | :--- | :--- |
| `<file>.antpart` | 目标保存目录 | 预分配 `total_size` | 下载中临时文件；全部 `SEG_DONE` 后 `MoveFileExW` 重命名为最终文件 |
| `<file>.antmeta` | 目标保存目录 | `ANT_META_MAGIC ('ANTM')` + **CRC32** + 写 `.tmp` + `FlushFileBuffers` + `MoveFileExW(..., WRITE_THROUGH)` | 每 2 秒及分片完成/窃取/暂停时保存；加载时将非 `SEG_DONE` 分片重置为 `SEG_PENDING` |
| `tasks.dat` | `%LOCALAPPDATA%\AntGet\` | `ANT_DB_MAGIC ('ANDB')` + `.tmp` 原子替换 | 活动任务保存为 `TASK_PAUSED`，启动加载时自动匹配 `.antmeta` 恢复精确分片偏移 |
| `settings.ini` | `%LOCALAPPDATA%\AntGet\` | Win32 INI (`Get/WritePrivateProfile*`) | `[General]` (`SaveDir`, `Threads`)、`[UI]` (`ThemeMode`, `BasketVisible`, `BasketTopmost`, `ShowSplash`)、`[Clipboard]` (`Enabled`, `Extensions`) |

> 注意：`[Clipboard] Extensions` 使用哨兵值 `"__ANT_DEFAULT__"` 区分「从未配置过（使用 `ANT_DEFAULT_MONITOR_EXTS`）」与「用户刻意清空（监控所有非网页直链）」。

## 4. 多协议 URL 与剪贴板可下载文件识别规则

- `ant_is_supported_url`：接受有效 `http://`/`https://` 及通过 `ant_ed2k_parse_link()` 校验的 `ed2k://|file|...` 链接（新建任务弹窗与悬浮蚂蚁篮统一调用）。
- `ant_extract_clipboard_url`：剔除首尾空白；**拒绝多行文本**（避免复制文章/代码段误触发）；HTTP 链接拒绝内含空格并需通过 `WinHttpCrackUrl` 校验（主机名含 `.` 或为 `localhost`）；`ed2k://` 链接需通过 `ant_ed2k_parse_link()` 校验。
- `ant_is_downloadable_url`：
  1. 有效 `ed2k://|file|...` 链接直接判定为可下载文件。
  2. HTTP/HTTPS 链接提取路径末段扩展名（URL 解码后）与 `ext_list`（支持 `, ; | 空格` 分隔及可选前导 `.`）不区分大小写比对；若路径无匹配，继续解析下载查询参数（`file`, `filename`, `name`, `download`, `dl`, `attname`, `response-content-disposition`, `rscd`），兼容 S3/OSS 签名链接。
  3. 若 `ext_list` 为空，则匹配除常见网页/脚本后缀（`html/htm/php/asp/aspx/jsp/cgi/css/js` 等）外的所有文件后缀。
