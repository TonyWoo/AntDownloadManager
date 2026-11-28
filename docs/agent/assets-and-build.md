# Assets, Resources & Build Sync Guide

> 适用于更新应用图标/Logo、修改 `.rc` 资源、调整 DPI 行为或新增/移除源文件。

## 1. 图标与高清 Logo 资产管线

- 现行管线为 `tools/make_ico.py`（依赖 Python + Pillow）：
  - 输入：高分辨率源图（或复用 `res/logo_master.png` 512×512 透明主图）。
  - 处理：角点泛洪去除纯白背景 → 严格内缩裁剪消除 JPEG 白边 → 4× 超采样平滑圆角遮罩 → Lanczos 阶梯缩放 + 小尺寸轻度锐化。
  - 产出：
    - `res/logo_master.png`：512×512 RGBA 主图。
    - `res/logo.png`：256×256 RGBA 透明 PNG，由 `res/app.rc` 以 `IDB_APP_LOGO RCDATA "logo.png"` 嵌入可执行文件，运行时由 `gfx.c` / `splash_wnd.c` 通过 `CreateStreamOnHGlobal` + `GdipLoadImageFromStream` 加载。
    - `res/ant.ico`：包含 7 档分辨率（`16, 24, 32, 48, 64, 128, 256`；其中 `<=128` 为 32 位 BGRA DIB，`256` 为 Vista+ PNG 压缩帧）。
- 重建命令：
  ```bash
  python tools/make_ico.py                  # 从 res/logo_master.png 重新导出 logo.png 和 ant.ico
  python tools/make_ico.py <new_image.png>  # 从全新源图裁剪去底并覆盖全部三份资产
  ```
- `tools/gen_icon.c` 为早期纯 C 像素图标生成器，已不再被主构建流程使用。

## 2. 资源文件与 DPI 配置

- `res/app.rc`：绑定 `IDI_APP_ICON` (`ant.ico`)、`IDB_APP_LOGO` (`logo.png`)、`RT_MANIFEST` (`app.manifest`) 与 `VS_VERSION_INFO`。
- `res/app.manifest`：启用 ComCtl32 v6 视觉样式及 `<dpiAware>true</dpiAware>`。
- **DPI 适配要点**：
  - 图标加载使用 `GetSystemMetrics(SM_CXICON)` / `SM_CXSMICON` 而非硬编码 `32`/`16`。
  - 字体大小通过 `MulDiv(pt, GetDeviceCaps(hdc, LOGPIXELSY), 72)` 计算；启动画面通过 `scale = LOGPIXELSY / 96.0f` 等比缩放。

## 3. 新增源文件或资源时的三端构建同步清单

每当新增/重命名/删除 `src/` 下的 `.c` 文件或 `res/` 下的嵌入资源，**必须同步修改以下 3 个文件**：

1. **`build.bat`**：
   - 第 25 行主程序 `gcc ...` 的源文件列表；若属于 `src/core/` 或 `src/util/`，还需同步更新第 29 行 `test_core.exe` 的源文件列表。
2. **`Makefile`**：
   - `CORE_SRCS`（`src/util/` 与 `src/core/`，同时被主程序与 `test_core.exe` 链接）或 `UI_SRCS`（仅主程序链接）。
   - 若新增嵌入资源，追加到 `$(RES_OBJ)` 的依赖列表中。
3. **`CMakeLists.txt`**：
   - `APP_SOURCES` 列表；若属于核心模块，同时更新 `add_executable(test_core ...)` 列表。

### 标准链接库集合
- 主程序 (`AntGet.exe`，由构建脚本顶部 `APP_NAME` 控制)：`-lwinhttp -lws2_32 -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -lgdiplus -luser32 -ladvapi32 -lshlwapi`（GUI 子系统 `-mwindows -municode -static-libgcc`）。
- 单测 (`test_core.exe`)：`-lwinhttp -lws2_32 -lshlwapi -lshell32 -ladvapi32 -luser32`（控制台子系统 `-static-libgcc`）。
