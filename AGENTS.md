# AGENTS.md — AntGet (网络蚂蚁)

> 本文档面向 AI Coding Agent，采用**渐进式披露（Progressive Disclosure）**：仅在根目录保留全局约束、构建命令与路由索引；修改特定子系统前，请按下方路由表按需读取 `docs/agent/` 下的专题文档，避免一次性加载无关上下文。

## 项目概览

**AntGet（网络蚂蚁）** 是基于 **纯 C（C11）+ 原生 Win32 API + GDI+ Flat API + WinHTTP** 的 Windows 多线程断点续传下载器，**零第三方运行时依赖**，目标平台 Windows 7+（`_WIN32_WINNT=0x0601`）。应用品牌与版本号统一定义在 [res/app_brand.h](res/app_brand.h)（单一事实源，C 代码与 `.rc` 共享）。

## 常用构建与验证命令

```bat
:: 1. 编译主程序与单元测试（需 MinGW-w64 GCC，自动探测 C:\msys64\mingw64\bin）
cmd /c build.bat

:: 2. 运行核心单元测试（CRC32、URL/剪贴板解析、分片窃取、.antmeta 往返）
build\test_core.exe

:: 3. 运行本地 HTTP Range / 断点续传 / 降级单流 端到端测试（SHA-256 校验）
python tests\range_test_server.py --self-test build\test_core.exe
```

备选构建方式：`make && make test`（MSYS2/MinGW）或 `cmake -B build && cmake --build build --config Release`（MinGW/MSVC）。

## 代码库结构速览

| 路径 | 职责 |
| :--- | :--- |
| `src/main.c`, `src/app.[ch]`, `src/common.h` | 入口、单实例互斥、启动编排、全局状态 `g_app`、设置持久化、通用常量与消息 ID |
| `src/core/` | 下载调度引擎 (`engine`)、WinHTTP 客户端 (`http_client`)、任务状态 (`task`)、断点/DB 存储 (`storage`)、测速 (`speed_meter`) |
| `src/util/` | URL 解析与剪贴板可下载链接识别 (`url_parser`)、CRC32 (`crc32`)、线程安全环形日志 (`ring_log`) |
| `src/ui/` | 主窗口 (`main_window`)、启动画面 (`splash_wnd`)、偏好设置 (`settings_dlg`)、新建任务 (`new_task_dlg`)、GDI+ 封装 (`gfx`)、双主题 (`theme`) 及各自定义控件 |
| `res/` | 图标/高清 Logo (`ant.ico`, `logo.png`, `logo_master.png`)、资源脚本 (`app.rc`, `resource.h`)、DPI 清单 (`app.manifest`) |
| `tools/` | 图标构建脚本 `make_ico.py`（现行）与早期原型 `gen_icon.c`（已废弃） |
| `tests/` | 核心单元测试 (`test_core.c`) 与本地 Range/断点测试服务 (`range_test_server.py`) |

## 全局硬性约束（Always Follow）

1. **纯 C11 与零依赖**：严格使用 `-std=c11 -Wall -Wextra -Wno-unused-parameter`，不得引入 C++ 代码或第三方 C 库；所有 Win32 API 必须使用宽字符 `W` 版本（`-DUNICODE -D_UNICODE`），源码统一 UTF-8（`-finput-charset=UTF-8`）。
2. **三份构建文件必须同步**：增删任何 `.c` 文件或资源文件时，必须同时更新 `build.bat`、`Makefile` 和 `CMakeLists.txt`。
3. **核心逻辑与 UI 严格解耦**：`test_core.exe` 仅链接 `src/util/` + `src/core/`，不链接 `src/ui/`；任何可单元测试的纯逻辑（如 URL 规则、分片算法、序列化）都应放在 `src/util/` 或 `src/core/`，禁止反向依赖 `src/ui/`。
4. **线程安全与 UI 快照隔离**：工作线程不得直接操作 HWND/GDI；所有状态变更通过 `task->lock` 保护，跨线程通知仅使用 `PostMessageW(..., WM_APP_TASK_EVENT, ...)`；UI 渲染统一通过 `ant_task_capture_snapshot()` 获取无锁快照。
5. **双主题与深色模式规范**：所有界面色值必须从 `ant_theme_colors()` 读取，禁止硬编码颜色；对话框中的复选框必须使用 `BS_OWNERDRAW` + `ant_gfx_draw_checkbox()`（ComCtl32 v6 视觉样式下原生 `BS_AUTOCHECKBOX` 在深色模式会忽略 `SetTextColor` 导致黑字不可读）。
6. **运行时数据路径**：用户配置 (`settings.ini`) 与任务数据库 (`tasks.dat`) 统一保存在 `%LOCALAPPDATA%\<ANT_BRAND_DATA_DIR>\`（当前为 `%LOCALAPPDATA%\AntGet\`，首次启动自动兼容迁移旧目录 `NetAntX` / `AntDownloadManager`），不得写入可执行文件目录。

## 按需深入阅读（Progressive Disclosure）

**仅在任务涉及对应子系统时读取相应文档：**

| 当你需要修改或排查…… | 先阅读 |
| :--- | :--- |
| 下载引擎、HTTP/Range、动态分片窃取、线程锁与取消、`.antmeta`/`.antpart`/`tasks.dat` 持久化、URL/剪贴板文件识别 | [docs/agent/core-engine.md](docs/agent/core-engine.md) |
| 主窗口、工具栏图标按钮、启动画面 (`UpdateLayeredWindow`)、GDI+ Flat API、深浅主题、设置/新建对话框、剪贴板监听、悬浮蚂蚁篮、系统托盘、`WM_APP_*` 与控件 ID | [docs/agent/ui-architecture.md](docs/agent/ui-architecture.md) |
| 应用图标/高清 Logo 生成管线、`res/app.rc`、`res/resource.h`、DPI 适配、MinGW/MSVC/CMake 构建与链接库 | [docs/agent/assets-and-build.md](docs/agent/assets-and-build.md) |
| 编写核心单测、执行本地 Range/断点端到端自测、使用 `PrintWindow` 截图验收 Win32 UI 与剪贴板弹窗 | [docs/agent/testing-and-verification.md](docs/agent/testing-and-verification.md) |

## 提交前检查清单

- [ ] `cmd /c build.bat` 零警告、零错误通过。
- [ ] `build\test_core.exe` 全部断言通过（新增纯逻辑须同步补充测试）。
- [ ] 涉及下载引擎/存储改动时，`python tests\range_test_server.py --self-test build\test_core.exe` 通过。
- [ ] 涉及 UI/主题/图标改动时，分别在**深色与浅色主题**下核验视觉效果及可读性。
