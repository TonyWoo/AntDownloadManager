# AntDownloadManager（仿网络蚂蚁）技术方案

基于 **纯 C（C11）+ 原生 Win32 API** 开发一款致敬经典「网络蚂蚁（NetAnts）」的多线程断点续传下载软件，核心亮点在于**零第三方依赖、轻量原生性能、高可靠断点续传**以及**直观可视化展示每个线程的任务进度与文件区块搬运状态**。

---

## 1. 技术选型与设计原则

| 模块 | 技术选型 | 选型理由 |
| :--- | :--- | :--- |
| **编程语言** | 纯 C（C11，Unicode `wchar_t` 全链路） | 极致轻量、编译产物小（单 EXE 仅数百 KB）、天然支持中文路径与文件名 |
| **图形界面** | Win32 API + ComCtl32 v6 + 双缓冲 GDI | 零外部框架依赖，原生响应速度；通过 GDI 双缓冲自绘实现经典无闪烁蚂蚁区块图与单线程进度面板 |
| **网络协议层** | Windows 原生 **WinHTTP (`winhttp.dll`)** | 原生支持 HTTP/1.1、HTTPS (TLS 1.2/1.3)、自动重定向、系统代理、`Range` 分段请求与句柄级即时取消，免去裸写 Winsock 集成 OpenSSL 的复杂度 |
| **并发与同步** | `_beginthreadex` + `CRITICAL_SECTION` + `Interlocked*` | Win32 原生线程池/工作线程可控性高，原子计数避免高频加锁开销 |
| **文件与持久化** | Win32 File API + 自定义二进制 `.antmeta` | 支持 >4GB 超大文件（64 位偏移）、磁盘空间预分配、原子替换防断电损坏 |
| **构建系统** | MinGW-w64 (GCC) 优先，同时提供 `CMakeLists.txt` / `Makefile` / `build.bat` 兼容 MSVC | 跨编译器一键构建，方便单元测试与资源编译（`.rc`） |

---

## 2. 系统总体架构

系统严格遵循 **UI 表现层 / 任务调度层 / 下载引擎层 / 持久化层** 分层解耦设计，工作线程绝不直接操作 UI 控件。

```mermaid
flowchart TD
    subgraph UI["Win32 UI 表现层 (主线程)"]
        MainWin["主窗口 & 菜单工具栏"]
        TaskList["任务列表 ListView (Custom Draw)"]
        BlockMap["蚂蚁区块图控件 (双缓冲 GDI)"]
        ThreadView["单线程进度面板 (双缓冲 GDI)"]
        SpeedGraph["实时速度曲线 & 线程日志"]
        NewDlg["新建任务对话框 / 悬浮蚂蚁篮 / 系统托盘"]
    end

    subgraph Core["任务管理与多线程调度层"]
        TaskMgr["TaskManager (任务生命周期 & 队列)"]
        Scheduler["分片调度器 (初始均分 + 动态窃取)"]
        Limiter["限速器 & 速度统计器"]
    end

    subgraph Worker["工作线程池 (每个下载线程独立)"]
        W1["Ant Thread #1 (WinHTTP + 64KB 写缓冲)"]
        W2["Ant Thread #2 (WinHTTP + 64KB 写缓冲)"]
        WN["Ant Thread #N (WinHTTP + 64KB 写缓冲)"]
    end

    subgraph Storage["持久化与存储层"]
        PartFile["预分配数据文件 (.antpart)"]
        MetaFile["断点续传元数据 (.antmeta + CRC32)"]
        TaskDB["全局任务列表 (tasks.dat)"]
    end

    UI <-->|"定时快照拉取 (150ms) + 离散事件 PostMessage"| Core
    Core --> Worker
    W1 & W2 & WN -->|"独立句柄定位写入"| PartFile
    Core -->|"定时/状态变更原子落盘"| MetaFile
    TaskMgr --> TaskDB
```

---

## 3. 核心可视化界面设计（仿网络蚂蚁经典体验）

主窗口采用上下分栏（带可拖动分割条）的经典下载器布局，确保用户一眼看清**全局任务状态**与**单个任务的每个线程进度**：

```text
+------------------------------------------------------------------------------+
| [文件] [任务] [视图] [帮助]                                                    |
| [+ 新建下载] [开始] [暂停] [全部开始] [全部暂停] [删除] [打开目录] [蚂蚁篮]      |
+------------------------------------------------------------------------------+
| 分类 | 任务列表 (ListView)                                                    |
| 全部 | 状态 | 文件名          | 大小    | 总进度       | 速度     | 剩余 | 线程 |
| 下载 | 下载 | ubuntu-24.iso  | 2.45 GB | [█████░░] 62%| 12.4MB/s | 01:15| 8/8 |
| 完成 | 暂停 | sdk-tools.zip  | 418 MB  | [███░░░░] 38%| 0 B/s    | --   | 5/5 |
+------+-----------------------------------------------------------------------+
| [蚂蚁区块图] [单线程进度] [速度曲线] [线程日志]                                 |
|                                                                              |
|  Tab 1 - 蚂蚁区块图 (经典网格式进度矩阵):                                       |
|  [■][■][■][■][■][▶][□][□][□][■][■][■][▶][□][□][□][■][■][▶][□][□][■][▶][□]... |
|  图例: ■ 已完成(绿)  ▶ 线程下载中(按线程区分高亮色)  □ 未下载(灰)  ■ 重试中(红)  |
|                                                                              |
|  Tab 2 - 单线程任务进度 (每线程独立可视化进度条):                                |
|  Ant #1 [0MB - 314MB]    [████████████████████] 100.0%  已完成                |
|  Ant #2 [314MB - 628MB]  [████████████░░░░░░░░]  64.2%  1.85 MB/s  下载中      |
|  Ant #3 [628MB - 942MB]  [███████████████░░░░░]  78.9%  2.10 MB/s  下载中      |
|  Ant #4 [942MB - 1100MB] [█████░░░░░░░░░░░░░░░]  31.5%  0.42 MB/s  窃取分片    |
+------------------------------------------------------------------------------+
| 全局速度: 12.4 MB/s | 活动任务: 1 | 已选任务详情 | 磁盘可用: 128.4 GB           |
+------------------------------------------------------------------------------+
```

### 核心自绘控件细节

1. **蚂蚁区块图控件（`block_map_ctrl`）**
   - 将文件总大小 `[0, total_size)` 自适应切分为网格方格，按精确字节重叠计算每格完成比例与活跃线程写入头。
   - 绿色表示已落盘完成，16 色线程专属色 + 亮色写入头标记表示活跃蚂蚁搬运中，浅灰表示待下载，红色表示出错重试。
   - 鼠标悬停任意方格弹出原生 Win32 Tooltip，展示精确字节范围、完成百分比与负责线程编号。

2. **单线程进度详情控件（`thread_view_ctrl`）**
   - 为每个下载线程（`Ant #1 ~ Ant #16`）渲染独立进度行：专属色标、负责区间、独立进度条、瞬时速率、累计搬运字节与实时状态，支持垂直滚动。

3. **悬浮蚂蚁篮（`drop_basket`）与系统托盘（`tray_icon`）**
   - 桌面可拖动悬浮窗，基于纯 C OLE `IDropTarget` 支持直接从浏览器拖放链接新建下载，实时显示全局速度与平均进度。
   - 系统托盘支持后台下载最小化隐藏、右键快捷菜单及下载完成气泡提醒。

4. **无闪烁刷新机制**
   - 所有自绘控件处理 `WM_ERASEBKGND` 返回 `1`，通过内存 DC + 位图离屏绘制后 `BitBlt`。
   - UI 主线程每 150ms 拉取一次轻量锁保护的 `AntTaskSnapshot` 快照进行无锁绘制。

---

## 4. 多线程断点续传核心引擎设计

### 4.1 下载探测与协议兼容流程

```mermaid
sequenceDiagram
    participant Engine as 下载引擎
    participant Server as HTTP/HTTPS 服务器
    participant Storage as 本地存储 (.antpart/.antmeta)

    Engine->>Server: 1. HEAD 请求 (自动跟随 301/302 重定向)
    alt HEAD 返回 405/501 或缺少 Content-Length / Range 确认
        Engine->>Server: 回退 GET 请求 (Range: bytes=0-0)
    end
    Server-->>Engine: 返回 Content-Length / Accept-Ranges / ETag / Last-Modified / Content-Disposition
    Engine->>Storage: 2. 预分配 .antpart 文件并初始化分片表
    par 多线程并行 Range 请求
        Engine->>Server: Thread #1: GET (Range: bytes=0-S1, If-Range: ETag)
        Engine->>Server: Thread #2: GET (Range: bytes=S1+1-S2, If-Range: ETag)
        Engine->>Server: Thread #N: GET (Range: bytes=SN-1+1-End, If-Range: ETag)
    end
    Server-->>Engine: 206 Partial Content 流式数据
    Engine->>Storage: 3. 独立句柄写入各自偏移 + 定时原子保存 .antmeta
    Engine->>Storage: 4. 全部分片完成 -> 重命名 .antpart 为目标文件并清理 .antmeta
```

- **不支持断点续传的优雅降级**：若服务器不支持 `Range` 或未提供 `Content-Length`，自动降级为单线程流式下载。
- **远端文件变更防护**：续传请求携带 `If-Range: <ETag / Last-Modified>`，防止远端文件更新导致拼包损坏。

### 4.2 动态分片窃取（Work Stealing）

- 初始将文件均分为 `N` 个分片（1~16 线程，单分片最小 `256 KB`）。
- 当某线程率先完成当前分片，调度器寻找剩余字节数最多的活跃分片；若剩余量 $\ge 512\text{ KB}$ 且分片总数未达上限，则从中间切分：收缩原分片终点，空闲线程接管后半段立即发起新的 `Range` 请求，消除慢连接长尾。

### 4.3 并发无锁写盘与 `.antmeta` 原子持久化

- 每个工作线程独立 `CreateFileW` 打开预分配的 `.antpart` 文件，搭配 64 KB 内存写缓冲按 64 位偏移批量 `WriteFile`，仅在写盘成功后推进 `current_offset`。
- `.antmeta` 采用头部 + 分片数组二进制格式并附带 IEEE CRC32 校验，先写入 `.antmeta.tmp` 并 `FlushFileBuffers`，再通过 `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)` 原子替换。
- 暂停或退出时置位原子 `cancel_flag` 并关闭对应 WinHTTP 请求句柄，工作线程毫秒级唤醒、刷盘后安全退出。

---

## 5. 目录与模块划分

```text
AntDownloadManager/
├── CMakeLists.txt                  # 兼容 MinGW-w64 (GCC) 与 MSVC
├── Makefile                        # MSYS2 / MinGW-w64 构建脚本
├── build.bat                       # Windows 一键编译脚本
├── docs/
│   ├── design_plan.md              # 本技术方案文档
│   └── prototype/                  # 深色现代扁平风格 UI 原型图与配色规范
├── src/
│   ├── main.c                      # WinMain 入口、单实例、OLE/ComCtl32 初始化
│   ├── app.h / app.c               # 全局应用上下文、任务管理与持久化协调
│   ├── common.h                    # 全局常量、16 线程色板与安全工具宏
│   ├── core/
│   │   ├── task.h / task.c         # Task / Segment / ThreadState 与 UI 快照
│   │   ├── http_client.h / .c      # WinHTTP 探测、Range 流式下载与安全中断
│   │   ├── engine.h / engine.c     # 多线程调度、动态分片窃取、限速与退避重试
│   │   ├── storage.h / storage.c   # 预分配、.antmeta 原子读写、tasks.dat 持久化
│   │   └── speed_meter.h / .c      # 滑动窗口瞬时速率与 60 秒历史采样
│   ├── ui/
│   │   ├── main_window.h / .c      # 主窗口、菜单、工具栏、分类树、分割条、状态栏
│   │   ├── task_list.h / .c        # 任务列表 ListView 与 Custom Draw 进度条
│   │   ├── block_map_ctrl.h / .c   # 蚂蚁区块图控件（双缓冲 GDI + Tooltip）
│   │   ├── thread_view_ctrl.h / .c # 单线程进度面板（双缓冲 GDI + 滚动）
│   │   ├── speed_graph_ctrl.h / .c # 60 秒实时速度曲线面积图
│   │   ├── log_panel.h / .c        # 支持按线程过滤的彩色日志面板
│   │   ├── new_task_dlg.h / .c     # 新建下载对话框（剪贴板嗅探、目录浏览）
│   │   ├── drop_basket.h / .c      # 悬浮蚂蚁篮（OLE 拖放链接 + 实时进度）
│   │   └── tray_icon.h / .c        # 系统托盘图标、菜单与气泡通知
│   └── util/
│       ├── crc32.h / crc32.c       # IEEE 802.3 CRC32 校验
│       ├── url_parser.h / .c       # URL 拆解、UTF-8 文件名解析与格式化工具
│       └── ring_log.h / .c         # 线程安全环形日志缓冲区
├── res/
│   ├── resource.h / app.rc         # 资源 ID 与 Win32 资源脚本
│   ├── app.manifest                # Common Controls v6 与 DPI 感知声明
│   └── ant.ico                     # 16x16 & 32x32 32 位 RGBA 经典蚂蚁图标
├── tools/
│   └── gen_icon.c                  # 纯 C 图标生成工具
└── tests/
    ├── test_core.c                 # 核心算法单元测试与 CLI 下载测试驱动
    └── range_test_server.py        # 本地 HTTP Range/断点/降级端到端验证服务器
```

---

## 6. 已确认的首版规格

1. **编译工具链**：优先支持 **MinGW-w64 (GCC)**，同时兼容 **MSVC**。
2. **首版界面风格**：Windows 原生浅色 NetAnts 经典风格（深色/现代扁平风格原型已存档于 [docs/prototype/README.md](./prototype/README.md) 供后续主题扩展参考）。
3. **首版功能范围**：多线程断点续传引擎 + 蚂蚁区块图 + 单线程进度监控 + 速度曲线/线程日志 + 系统托盘 + 悬浮蚂蚁篮。
