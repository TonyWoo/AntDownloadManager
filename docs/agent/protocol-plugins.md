# Multi-Protocol Plugin Architecture & eD2k Guide

> 适用于维护通用协议插件层（`protocol.[ch]`）、修改 eD2k（电驴）引擎（`proto_ed2k.[ch]`），或扩展 **BitTorrent / Magnet / FTP** 等新协议。

## 1. 通用协议插件契约（`src/core/protocol.[ch]`）

所有下载协议均通过统一的 `AntProtocolHandler` 虚表注册到全局注册表，避免在 `engine.c`、UI 对话框或剪贴板中硬编码特定协议：

- **协议枚举与能力位**：
  - `AntProtocolId`：`ANT_PROTO_HTTP`、`ANT_PROTO_ED2K`，已预留 `ANT_PROTO_BT`、`ANT_PROTO_FTP`。
  - 能力位：`ANT_PROTO_CAP_RANGE`、`ANT_PROTO_CAP_P2P`、`ANT_PROTO_CAP_HASH_VERIFY`、`ANT_PROTO_CAP_MULTI_FILE`。
- **插件生命周期与回调**：
  - 全局：`global_init()` / `global_shutdown()`（如 WinHTTP 会话、Winsock2 `WSAStartup`、未来 BT DHT 节点）。
  - 纯解析（无 I/O，供 UI 与单测复用）：`can_handle_uri()`、`extract_uri_info()`（填充 `AntUriInfo`：协议、文件名、已知大小、最多 32 字节摘要 `content_hash`）、`is_clipboard_downloadable()`。
  - 执行与取消：`run_task(task, cb)`（在协调线程内执行，共享 `AntEngineCallbacks` 提供的事件通知、`.antmeta` 持久化、预分配与原子落盘）、`abort_task(task)`（**必须在锁外**关闭活动句柄/套接字以实现毫秒级暂停）、`cleanup_task_state(task)`（释放 `task->proto_ctx`）。

## 2. 新增协议插件（如 BitTorrent / Magnet / FTP）的标准步骤

1. **纯解析与哈希层（`src/util/`）**：编写无网络依赖的链接/元数据解析器（如 Bencode / `.torrent` / `magnet:?` 解析与 SHA-1/SHA-256），在 `tests/test_core.c` 补齐单测。
2. **协议识别接入（`src/util/url_parser.c`）**：在 `ant_is_supported_url()`、`ant_extract_clipboard_url()`、`ant_is_downloadable_url()`、`ant_extract_filename_from_url()` 增加对应 scheme 识别（保持 `util -> core -> ui` 单向无环依赖）。
3. **实现插件（`src/core/proto_<name>.c`）**：填充 `AntProtocolHandler` 虚表，私有状态挂在 `task->proto_ctx`，通过 `ant_engine_init_segments` / `ant_engine_acquire_segment_locked` 复用分片与动态窃取（或按协议特性映射到 `task->segments[]` 以直接复用蚂蚁区块图与线程进度卡片）。
4. **注册插件（`src/core/protocol.c`）**：在 `ant_protocol_register_builtins()` 中追加一行 `ant_protocol_register(ant_proto_<name>_handler());`。
5. **UI 与构建同步**：更新 `src/util/i18n.c` 中 `STR_NEW_ERR_INVALID_URL` 提示文案；同步 `build.bat`、`Makefile`、`CMakeLists.txt`（仅链接 Windows 系统库以保持零外部依赖）。
6. **端到端离线回归**：在 `tests/` 新增本地 Python Mock 服务测试脚本并加入验证流程。

## 3. eD2k（电驴）插件关键不变量（`src/core/proto_ed2k.[ch]`）

实现纯 C11 Winsock2 (`ws2_32.dll`) 标准 `0xE3` / `0xC5` 帧协议，**修改时必须保留以下 5 项实战沉淀不变量**：

1. **多源发现优先级**：
   - 依次合并 `ed2k://` 链接内置 `|sources,ip:port|` → 链接内置 `|server,ip:port|` → `%LOCALAPPDATA%\AntGet\ed2k_servers.txt` → 内置默认公网服务器列表（`ed2k-rust` 等，发现 `>= 5` 个 HighID 源即提前结束寻源）。
   - 服务器响应循环上限设为 32 包，防止多条 `OP_SERVERMESSAGE` 掩盖后续 `OP_FOUNDSOURCES`。
2. **单 Peer 独占租约与线程上限（防 eMule 同 IP 踢线）**：
   - 活跃工作线程上限必须约束为 `min(task->configured_threads, ctx->pool.count)`。
   - 所有 Peer 分配统一通过 `AntEd2kPeerPool`（`ant_ed2k_pool_lease` / `ant_ed2k_pool_release`）实施单连接独占租约、指数退避冷却（`2s * fail_count`）及 `OP_FILEREQANSNOFIL` / 连续失败 `ED2K_MAX_PEER_FAILS (4)` 永久标死。
3. **健康长连接复用 + 3 块流水线 + 乱序防空洞覆盖表**：
   - 握手获得 `OP_ACCEPTUPLOADREQ (0x55)` 后保持 TCP 连接跨分片复用，避免重复排队与反吸血限流。
   - 每次 `OP_REQUESTPARTS (0x47)`（>4GB 走 `0xC5/0xA4`）流水线请求最多 3×180 KB（540 KB），经由 `ant_ed2k_cov_apply()` 维护精确字节覆盖表：仅当连续前缀填满时推进 `current_offset`，彻底防止公网 Peer 乱序发送 10 KB 帧产生空洞或重复计速，并精确按 `live_end` 截断被窃取分片。
4. **失败平滑回退与收尾毫秒级唤醒**：
   - Peer 断连/超时时将未完成分片退回 `SEG_PENDING`（保留已写进度），由其他健康长连接线程接管，不直接污染为 `SEG_ERROR`。
   - 协调线程每 200ms 检测 `ed2k_all_segments_done_locked(task)`，全部分片完成后立即置 `ctx->all_done_stop = 1` 并调用 `proto_ed2k_abort_task()` 唤醒所有仍在排队/握手的残余线程，避免 100% 挂起。
5. **端到端 MD4 完整性校验**：
   - 落盘前必须通过 `ant_ed2k_compute_file_hash()`（<9.28 MiB 单次 MD4，>=9.28 MiB 按 9,728,000 字节分块 MD4 根哈希，整数倍补空块 MD4）校验与链接哈希完全一致，否则标记 `TASK_ERROR` 拒绝重命名落盘。
