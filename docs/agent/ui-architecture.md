# UI Architecture & Win32 / GDI+ Guide

> 适用于修改 `src/ui/`、`src/main.c`、`src/app.[ch]` 或扩展窗口、对话框、自定义控件、主题与剪贴板交互。

## 1. 启动编排与窗口类清单

`src/main.c` 的精确启动时序（修改时切勿破坏）：
1. 单实例互斥锁 `ANT_BRAND_MUTEX` (`Local\AntGet_SingleInstance_Mutex`，重复启动向已有窗口发送 `WM_APP_SHOW_MAIN`)。
2. `OleInitialize(NULL)`（悬浮蚂蚁篮 OLE 拖放及 `CreateStreamOnHGlobal` 依赖）→ `InitCommonControlsEx` → `ant_app_init`（加载设置、DPI 图标、字体、GDI+、主题、引擎）。
3. 若 `g_app.show_splash` 为真：`ant_splash_create`（淡入）→ 注册各自定义窗口类 → 创建主窗口 `ant_main_window_create`（此时主窗口与悬浮蚂蚁篮均保持隐藏）→ 平滑推进启动进度至 100% → `ant_splash_close`（淡出）。
4. 显示主窗口 (`ShowWindow`)，随后若 `g_app.basket_visible` 为真则 `SW_SHOWNOACTIVATE` 显示悬浮蚂蚁篮。
5. 全局快捷键表：`Ctrl+N` (`IDM_FILE_NEW`)、`Ctrl+T` (`IDM_VIEW_THEME_TOGGLE`)、`Ctrl+,` (`IDM_TOOLS_SETTINGS`)。

| 窗口类常量 / 名称 | 源文件 | 说明 |
| :--- | :--- | :--- |
| `ANT_MAIN_WND_CLASS` (`AntGetMainWnd`) | `main_window.c` | 主框架：无传统白色菜单栏，顶部自绘工具栏 + 左侧栏 + 分割条 + 下划线 Tab + 底部状态栏 |
| `ANT_SPLASH_CLASS` (`AntGetSplashWnd`) | `splash_wnd.c` | 分层圆角启动窗口 (`WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST`) |
| `ANT_SIDEBAR_CLASS` (`AntSidebarCtrl`) | `sidebar_ctrl.c` | 左侧分类导航与矢量图标 + 胶囊计数角标 |
| `ANT_TASK_LIST_CLASS` (`AntTaskListCtrl`) | `task_list.c` | 自绘任务列表（状态图标、圆角进度条、深浅主题表头） |
| `ANT_BLOCK_MAP_CLASS` (`AntBlockMapCtrl`) | `block_map_ctrl.c` | 蚂蚁区块图矩阵与字节偏移悬停提示 |
| `ANT_THREAD_VIEW_CLASS` (`AntThreadViewCtrl`) | `thread_view_ctrl.c` | 1~16 线程独立进度卡片 |
| `ANT_SPEED_GRAPH_CLASS` (`AntSpeedGraphCtrl`) | `speed_graph_ctrl.c` | 60 秒渐变面积速度波形图 |
| `ANT_LOG_PANEL_CLASS` (`AntLogPanelCtrl`) | `log_panel.c` | 可按线程过滤的通信/引擎日志面板 |
| `ANT_BASKET_CLASS` (`AntDropBasketWnd`) | `drop_basket.c` | 桌面悬浮蚂蚁篮，纯 C COM `IDropTarget` 接收多协议 URL 拖放 |
| `AntNewTaskDialogClass` / `AntSettingsDialogClass` | `new_task_dlg.c`, `settings_dlg.c` | 模态自绘风格对话框（支持 `ESC` 关闭） |
| `ANT_ABOUT_DLG_CLASS` (`AntAboutDialogClass`) | `about_dlg.c` | 双主题关于窗口，左侧展示 124px（按 DPI 缩放）高清 Logo 与径向光晕，支持 `Enter`/`ESC` 关闭 |

## 2. 自定义消息与资源 ID 约定

- **自定义消息**：
  - `common.h`: `WM_APP_TASK_EVENT (WM_APP+1)`、`WM_APP_TRAY_ICON (+2)`、`WM_APP_BASKET_DROP (+3)`、`WM_APP_SHOW_MAIN (+4)`
  - `sidebar_ctrl.h`: `WM_APP_SIDEBAR_SELECT (WM_APP+20)`
  - `task_list.h`: `WM_APP_TASK_SELECT (+30)`、`DBLCLK (+31)`、`RCLICK (+32)`、`DELETE_KEY (+33)`
- **资源 ID 分段 (`res/resource.h`)**：
  - `101..199`：图标与二进制资源 (`IDI_APP_ICON=101`, `IDB_APP_LOGO=102`)
  - `1001..1399`：命令 ID（文件 `100x`、任务 `11xx`、视图 `120x`、工具/设置 `125x`、帮助 `130x`）
  - `2001..2399`：子控件 ID（主界面 `200x`、日志 `210x`、新建对话框 `220x`、设置对话框 `230x`）

## 3. GDI+ Flat API 与分层窗口注意事项

- 本项目为纯 C，禁止 `#include <gdiplus.h>`（C++ 头文件）；所有 GDI+ 调用通过 `src/ui/gfx.c`（以及 `splash_wnd.c`）中手写的 `extern WINAPI Gdip*` Flat API 声明链接 `-lgdiplus`。
- **分层窗口 (`UpdateLayeredWindow`) 必须遵守的 Alpha 规则**：
  - 切勿直接对 32 位 DIB 的 `HDC` 调用普通 GDI `DrawTextW` / `FillRect`（会把像素 Alpha 通道清零导致文字透明）。
  - 正确做法（见 `splash_wnd.c`）：创建顶向下的 32 位 `CreateDIBSection`，用 `GdipCreateBitmapFromScan0(w, h, w*4, 0x000E200B /* PixelFormat32bppPARGB */, bits, &gpBmp)` + `GdipGetImageGraphicsContext` 进行全部图形与 `GdipDrawString` 渲染，并用 `GdipSetClipPath` 裁切内部径向光晕防止溢出圆角边界。

## 4. 深浅主题与深色模式陷阱

- 主题切换由 `ant_theme_set_mode()` 持久化并调用 `main_window.c:apply_theme_to_all()`：
  - 标题栏通过动态加载 `dwmapi.dll` 设置 `DWMWA_USE_IMMERSIVE_DARK_MODE (20/19)` 与 `DWMWA_CAPTION_COLOR (35)`。
  - 顶栏右侧「主题切换」与「主菜单」为 `icon_only = true` 的 `34×30` 纯图标自绘按钮，图标由 `ant_gfx_draw_sun_icon` / `ant_gfx_draw_moon_icon` / `ant_gfx_draw_menu_icon` 绘制，并通过 `TOOLTIPS_CLASSW` 动态更新悬浮提示文本。
- **深色模式复选框陷阱**：启用 ComCtl32 v6 视觉样式清单后，原生 `BS_AUTOCHECKBOX` 忽略 `WM_CTLCOLORSTATIC` 的 `SetTextColor`，在深色背景上会渲染成黑字。**新建对话框中的复选框一律使用 `BS_OWNERDRAW` + `ant_gfx_draw_checkbox()`** 并在 `WM_COMMAND` 中切换布尔状态。

## 5. 剪贴板自动监控机制（`main_window.c`）

- 在主窗口 `WM_CREATE` 注册 `AddClipboardFormatListener(hwnd)`，在 `WM_DESTROY` 移除 `RemoveClipboardFormatListener(hwnd)`。
- **四重防误触保护**（修改时必须保留）：
  1. **启动快照**：`WM_CREATE` 记录当前 `GetClipboardSequenceNumber()` 与现有剪贴板 URL，防止启动时对旧剪贴板内容误弹窗。
  2. **120ms 防抖**：`WM_CLIPBOARDUPDATE` 启动/重置 `TIMER_CLIPBOARD_CHECK`（120ms），规避浏览器单次复制触发多次写入及剪贴板锁短暂占用。
  3. **自复制与重复抑制**：`IDM_TASK_COPY_URL` 写入剪贴板前记录 `ignore_clip_url`；3 秒内相同 URL 不重复弹窗。
  4. **模态重入保护与后台置顶**：通过 `st->modal_open` 防止嵌套弹窗（覆盖新建、设置与关于对话框）；剪贴板触发调用 `ant_show_new_task_dialog_ex(..., true, ...)`，当主窗口隐藏在托盘或最小化时，弹窗以 `owner = NULL` + `WS_EX_TOPMOST` 在屏幕居中置顶，避免把主窗口强行拉到浏览器上方。

## 6. 中英文国际化（`src/util/i18n.[ch]`）

- 所有面向用户的字符串枚举定义在 `AntStrId`（`src/util/i18n.h`），中英文表 (`g_strings_zh` / `g_strings_en`) 同步维护在 `src/util/i18n.c`，通过 `ant_tr(id)` 获取当前语言文本。
- 品牌名、版本号文案一律通过 `res/app_brand.h` 宏（`ANT_BRAND_EN` / `ANT_BRAND_ZH` / `ANT_BRAND_VERSION`）在编译期与宽字符串字面量拼接，禁止硬编码应用名。
- 切换语言（菜单 `IDM_VIEW_LANG_ZH (1208)` / `IDM_VIEW_LANG_EN (1209)` 或偏好设置）会持久化到 `settings.ini` 并触发 `main_window.c:apply_language_to_all()` 实时刷新全部标题、工具栏、侧边栏、托盘与子控件。
