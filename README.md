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

## 构建说明

兼容 **MinGW-w64 (GCC)**（优先推荐）与 **Visual Studio (MSVC)**：

### 方式 1：一键批处理（MinGW-w64）
```bat
build.bat
```
产物位于 `build\AntGet.exe` 与 `build\test_core.exe`。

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
```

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
