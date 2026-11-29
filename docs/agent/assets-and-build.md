# Assets, Resources & Build Sync Guide

> 适用于更新应用图标/Logo、修改 `.rc` 资源、调整 DPI 行为或新增/移除源文件。

## 1. 图标、Logo 归档库与资产管线

- **Logo 方案归档库（`res/logos/`）**：保存全部 512×512 RGBA 透明候选主图（含当前启用的超大蚂蚁矢量源 `bright_cyan_emblem.svg` / `bright_cyan_emblem.png` 及其他深/浅色备选方案，索引见 `res/logos/README.md`）。
- 现行管线为 `tools/make_ico.py`（依赖 Python + Pillow）：
  - 输入：透明 RGBA 主图（自动检测四角透明并无损直通，不破坏亮色边缘）或纯白背景高分辨率源图（仅外部角点泛洪 + 边缘腐蚀柔化抗锯齿，安全保留亮色内部高光）。
  - 产出：
    - `res/logo_master.png`：512×512 RGBA 主图。
    - `res/logo.png`：256×256 RGBA 透明 PNG，由 `res/app.rc` 以 `IDB_APP_LOGO RCDATA "logo.png"` 嵌入可执行文件，运行时由 `gfx.c` / `splash_wnd.c` / `about_dlg.c` 通过 `CreateStreamOnHGlobal` + `GdipLoadImageFromStream` 加载。
    - `res/ant.ico`：包含 7 档分辨率（`16, 24, 32, 48, 64, 128, 256`；其中 `<=128` 为 32 位 BGRA DIB，`256` 为 Vista+ PNG 压缩帧）。
- 重建与切换命令：
  ```bash
  python tools/make_ico.py                                # 从 res/logo_master.png 重新导出 logo.png 和 ant.ico
  python tools/make_ico.py res/logos/<variant>.png        # 切换为归档库中的指定方案并覆盖三份资产
  ```
- `tools/gen_icon.c` 为早期纯 C 像素图标生成器，已不再被主构建流程使用。

## 2. 单源品牌配置、资源文件与 DPI 适配

- **`res/app_brand.h`（品牌单一事实源）**：统一定义 `ANT_BRAND_EN`、`ANT_BRAND_ZH`、`ANT_BRAND_VERSION`、`ANT_BRAND_MUTEX`、`ANT_BRAND_DATA_DIR`、窗口类名及 GUI/CLI `VERSIONINFO` 常量，同时被 `src/common.h`、`res/app.rc` 与 `res/cli.rc` 包含。改名仅需修改此文件（若同时改 `.exe` 文件名，再同步三端构建脚本顶部的 `APP_NAME` / `CLI_NAME` 变量及 `res/app.manifest`）。
- `res/app.rc`：绑定 GUI 程序的 `IDI_APP_ICON` (`ant.ico`)、`IDB_APP_LOGO` (`logo.png`)、`RT_MANIFEST` (`app.manifest`) 与 `VS_VERSION_INFO`。
- `res/cli.rc`：绑定 `antget-cli.exe` 的 `IDI_APP_ICON` (`ant.ico`) 与 `VS_VERSION_INFO`（不嵌入 GUI 启动图 `logo.png` 以保持轻量）。
- `res/app.manifest`：启用 ComCtl32 v6 视觉样式及 `<dpiAware>true</dpiAware>`。
- **DPI 适配要点**：
  - 图标加载使用 `GetSystemMetrics(SM_CXICON)` / `SM_CXSMICON` 而非硬编码 `32`/`16`。
  - 字体大小通过 `MulDiv(pt, GetDeviceCaps(hdc, LOGPIXELSY), 72)` 计算；启动画面与关于窗口通过 `scale = LOGPIXELSY / 96.0f` 等比缩放。

## 3. 新增源文件或资源时的三端构建同步清单

每当新增/重命名/删除 `src/` 下的 `.c` 文件或 `res/` 下的嵌入资源，**必须同步修改以下 3 个文件**：

1. **`build.bat`**：
   - 第 25 行主程序 `gcc ...` 的源文件列表；若属于 `src/core/` 或 `src/util/`，还需同步更新第 29 行 `test_core.exe` 的源文件列表。
2. **`Makefile`**：
   - `CORE_SRCS`（`src/util/` 与 `src/core/`，同时被主程序与 `test_core.exe` 链接）或 `UI_SRCS`（仅主程序链接）。
   - 若新增嵌入资源，追加到 `$(RES_OBJ)` 的依赖列表中。
3. **`CMakeLists.txt`**：
   - `APP_SOURCES` 列表；若属于核心模块，同时更新 `add_executable(test_core ...)` 列表。

### 标准链接库集合与零依赖复核
- 主程序 (`AntGet.exe`，由构建脚本顶部 `APP_NAME` 控制)：`-lwinhttp -lws2_32 -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -lgdiplus -luser32 -ladvapi32 -lshlwapi`（GUI 子系统 `-mwindows -municode -static-libgcc`）。
- CLI + MCP (`antget-cli.exe`，由构建脚本顶部 `CLI_NAME` 控制)：`-lwinhttp -lws2_32 -lshlwapi -lshell32 -ladvapi32 -luser32`（控制台子系统 `-municode -static-libgcc`）。
- 单测 (`test_core.exe`)：`-lwinhttp -lws2_32 -lshlwapi -lshell32 -ladvapi32 -luser32`（控制台子系统 `-static-libgcc`）。
- **零外部依赖核验**：新增系统库后运行 `objdump -p build\AntGet.exe | findstr "DLL Name"` 与 `objdump -p build\antget-cli.exe | findstr "DLL Name"`，确认导入表仅包含 Windows 系统内置 DLL（无 `vcruntime*`、`libgcc_s*`、`libwinpthread*`）。

## 4. GitHub Actions CI（`.github/workflows/build.yml`）

- 推送到 `main` 时自动在 `windows-latest` + MSYS2 `MINGW64` 环境执行 `mingw32-make -j2`（上传 `build/AntGet.exe` 产物）与 `mingw32-make test`（运行全部核心单测）。因此 `Makefile` 的 `CORE_SRCS` / `UI_SRCS` / `$(RES_OBJ)` 依赖必须时刻与 `build.bat` 保持一致。
