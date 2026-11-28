#include "util/i18n.h"

static volatile LONG g_current_lang = (LONG)ANT_LANG_ZH_CN;

static const wchar_t *const g_strings_zh[STR_COUNT] = {
    /* App / Window Titles */
    [STR_APP_TITLE]                 = ANT_BRAND_TITLE_ZH,
    [STR_APP_SHORT_NAME]            = ANT_BRAND_ZH,
    [STR_BASKET_WIN_TITLE]          = L"蚂蚁篮",

    /* Splash Screen */
    [STR_SPLASH_STARTING]           = L"正在启动 " ANT_BRAND_EN L"...",
    [STR_SPLASH_INIT_GFX]           = L"正在初始化矢量渲染引擎与界面主题...",
    [STR_SPLASH_INIT_CORE]          = L"正在加载多线程下载内核与断点存储...",
    [STR_SPLASH_RESTORE]            = L"正在恢复任务列表与启动剪贴板监控...",
    [STR_SPLASH_READY]              = L"准备就绪",
    [STR_SPLASH_SUBTITLE]           = ANT_BRAND_ZH L" · 高速多线程下载引擎",
    [STR_SPLASH_TAG_THREADS]        = L"16 线程加速",
    [STR_SPLASH_TAG_STEAL]          = L"动态分片窃取",
    [STR_SPLASH_TAG_CLIPBOARD]      = L"剪贴板智能捕获",
    [STR_SPLASH_SKIP_HINT]          = L"点击或按 ESC 跳过",

    /* Main Toolbar Buttons */
    [STR_TB_NEW]                    = L"+ 新建下载",
    [STR_TB_START]                  = L"开始",
    [STR_TB_PAUSE]                  = L"暂停",
    [STR_TB_PAUSE_ALL]              = L"全部暂停",
    [STR_TB_DELETE]                 = L"删除",
    [STR_TB_OPEN_DIR]               = L"打开目录",
    [STR_TB_BASKET]                 = L"蚂蚁篮",

    /* Main Toolbar Tooltips */
    [STR_TIP_NEW]                   = L"新建下载任务 (Ctrl+N)",
    [STR_TIP_START]                 = L"开始或断点续传当前选中任务",
    [STR_TIP_PAUSE]                 = L"暂停当前选中任务",
    [STR_TIP_PAUSE_ALL]             = L"暂停所有进行中的任务",
    [STR_TIP_DELETE]                = L"从列表移除当前任务 (Del)",
    [STR_TIP_OPEN_DIR]              = L"打开任务所在本地目录",
    [STR_TIP_BASKET]                = L"显示 / 隐藏桌面悬浮蚂蚁篮",
    [STR_TIP_THEME_TO_LIGHT]        = L"切换为浅色风格 (Ctrl+T)",
    [STR_TIP_THEME_TO_DARK]         = L"切换为深色风格 (Ctrl+T)",
    [STR_TIP_MENU]                  = L"主菜单与偏好设置",

    /* Menus */
    [STR_MENU_NEW_TASK_ACCEL]       = L"新建下载任务...\tCtrl+N",
    [STR_MENU_NEW_TASK]             = L"新建下载任务...",
    [STR_MENU_CUR_TASK]             = L"当前选中任务",
    [STR_MENU_START_RESUME]         = L"开始 / 断点续传",
    [STR_MENU_PAUSE]                = L"暂停下载",
    [STR_MENU_RESTART]              = L"重新下载",
    [STR_MENU_OPEN_DONE_FILE]       = L"打开已下载文件",
    [STR_MENU_OPEN_FILE]            = L"打开文件",
    [STR_MENU_OPEN_FOLDER]          = L"打开所在文件夹",
    [STR_MENU_COPY_URL]             = L"复制下载链接",
    [STR_MENU_REMOVE_TASK_ACCEL]    = L"移除任务\tDel",
    [STR_MENU_REMOVE_TASK]          = L"移除任务",
    [STR_MENU_DELETE_WITH_FILE]     = L"删除任务及本地文件",
    [STR_MENU_START_ALL]            = L"全部开始",
    [STR_MENU_PAUSE_ALL]            = L"全部暂停",
    [STR_MENU_VIEW_THEME]           = L"视图与主题",
    [STR_MENU_THEME_LIGHT]          = L"经典浅色风格 (NetAnts)",
    [STR_MENU_THEME_DARK]           = L"深色现代扁平风格",
    [STR_MENU_THEME_TOGGLE_ACCEL]   = L"一键切换主题\tCtrl+T",
    [STR_MENU_THEME_SWITCH_LIGHT]   = L"切换为浅色经典风格",
    [STR_MENU_THEME_SWITCH_DARK]    = L"切换为深色现代扁平风",
    [STR_MENU_SHOW_BASKET]          = L"显示悬浮蚂蚁篮",
    [STR_MENU_HIDE_BASKET]          = L"隐藏悬浮蚂蚁篮",
    [STR_MENU_BASKET_TOPMOST]       = L"悬浮蚂蚁篮始终置顶",
    [STR_MENU_ALWAYS_ON_TOP]        = L"始终置顶",
    [STR_MENU_LANGUAGE]             = L"语言 / Language",
    [STR_MENU_LANG_ZH]              = L"简体中文",
    [STR_MENU_LANG_EN]              = L"English",
    [STR_MENU_CLIPBOARD_MONITOR]    = L"监控剪贴板自动捕获下载",
    [STR_MENU_SETTINGS_ACCEL]       = L"偏好设置...\tCtrl+,",
    [STR_MENU_SETTINGS]             = L"偏好设置...",
    [STR_MENU_CHECK_UPDATE]         = L"检查更新...",
    [STR_MENU_ABOUT]                = L"关于 " ANT_BRAND_EN L"...",
    [STR_MENU_EXIT]                 = L"退出程序",
    [STR_MENU_EXIT_APP]             = L"退出 " ANT_BRAND_ZH,
    [STR_MENU_SHOW_MAIN]            = L"显示主窗口",

    /* Sidebar Categories */
    [STR_CAT_ALL]                   = L"全部任务",
    [STR_CAT_DOWNLOADING]           = L"正在下载",
    [STR_CAT_PAUSED]                = L"已暂停",
    [STR_CAT_COMPLETED]             = L"已完成",
    [STR_CAT_ERROR]                 = L"下载出错",

    /* Detail Tabs */
    [STR_TAB_BLOCK_MAP]             = L"蚂蚁区块图",
    [STR_TAB_THREAD_VIEW]           = L"单线程进度",
    [STR_TAB_SPEED_GRAPH]           = L"速度曲线",
    [STR_TAB_LOG_PANEL]             = L"线程日志",

    /* Status Bar */
    [STR_SB_GLOBAL_SPEED]           = L"全局速度: %ls",
    [STR_SB_ACTIVE_CLIP]            = L"活动: %d/%d | 剪贴板监控: %ls",
    [STR_SB_ON]                     = L"开",
    [STR_SB_OFF]                    = L"关",
    [STR_SB_SELECTED_TASK]          = L"已选: %ls | 线程 %d/%d | %ls",
    [STR_SB_RANGE_SUPPORTED]        = L"支持断点续传",
    [STR_SB_SINGLE_STREAM]          = L"单流模式",
    [STR_SB_NO_SELECTION]           = L"未选中任务",
    [STR_SB_DISK_FREE]              = L"磁盘可用: %ls",

    /* Dialogs / Notifications / Confirmations */
    [STR_ERR_TITLE]                 = L"错误",
    [STR_HINT_TITLE]                = L"提示",
    [STR_ERR_MAX_TASKS]             = L"无法创建更多任务（已达上限）。",
    [STR_CONFIRM_DEL_TITLE]         = L"确认删除",
    [STR_CONFIRM_DEL_MSG]           = L"确定删除任务「%ls」并同时删除本地磁盘文件吗？",
    [STR_NOTIFY_DONE_TITLE]         = ANT_BRAND_ZH L" - 下载完成",
    [STR_NOTIFY_DONE_MSG]           = L"%ls 已下载完成！",
    [STR_NOTIFY_BG_TITLE]           = ANT_BRAND_ZH L" 仍在后台下载",
    [STR_NOTIFY_BG_MSG]             = L"程序已最小化到系统托盘，双击托盘图标或蚂蚁篮可恢复主窗口。",
    [STR_ABOUT_TITLE]               = L"关于 " ANT_BRAND_ZH,
    [STR_ABOUT_BODY]                = ANT_BRAND_EN L" (" ANT_BRAND_ZH L" 多线程下载器) v" ANT_BRAND_VERSION L"\n\n"
                                      L"• 纯 C (C11) + 原生 Win32 API + GDI+ 抗锯齿矢量渲染\n"
                                      L"• 支持 1~16 线程 HTTP/HTTPS 断点续传与动态分片窃取\n"
                                      L"• 支持智能剪贴板监控，发现可下载文件自动弹出新建任务\n"
                                      L"• 支持「经典浅色 NetAnts」与「深色现代扁平」一键切换 (Ctrl+T)\n"
                                      L"• 支持中英文界面实时切换、启动画面、蚂蚁区块图与悬浮蚂蚁篮",

    /* Tray Icon */
    [STR_TRAY_TIP_DEFAULT]          = ANT_BRAND_TITLE_ZH,
    [STR_TRAY_TIP_ACTIVE]           = ANT_BRAND_ZH L" - 活动中: %d | 速度: %ls",
    [STR_TRAY_TIP_IDLE]             = ANT_BRAND_ZH L" - 空闲待命",

    /* Floating Drop Basket */
    [STR_BASKET_DROP_PROMPT]        = L"松开鼠标\n新建下载!",
    [STR_BASKET_ACTIVE_FMT]         = L"%d 任务 · %.0f%%",
    [STR_BASKET_TITLE]              = L"网络蚂蚁篮",
    [STR_BASKET_HINT]               = L"拖入链接下载",

    /* Task List */
    [STR_TL_COL_STATUS]             = L"状态",
    [STR_TL_COL_FILENAME]           = L"文件名",
    [STR_TL_COL_SIZE]               = L"总大小",
    [STR_TL_COL_PROGRESS]           = L"进度",
    [STR_TL_COL_SPEED]              = L"速度",
    [STR_TL_COL_ETA]                = L"剩余时间",
    [STR_TL_COL_THREADS]            = L"线程",
    [STR_TL_EMPTY]                  = L"暂无下载任务，点击左上角「+ 新建下载」或拖入链接到悬浮蚂蚁篮。",
    [STR_TL_UNKNOWN]                = L"未知",
    [STR_TL_DOWNLOADING_ELLIPSIS]   = L"下载中...",
    [STR_TL_DONE]                   = L"已完成",
    [STR_TL_ERROR]                  = L"出错",
    [STR_TL_PAUSED]                 = L"已暂停",

    /* Block Map */
    [STR_BM_LEGEND_DONE]            = L"已完成",
    [STR_BM_LEGEND_ACTIVE]          = L"蚂蚁下载中(按线程着色)",
    [STR_BM_LEGEND_PENDING]         = L"未下载",
    [STR_BM_LEGEND_ERROR]           = L"重试/出错",
    [STR_BM_EMPTY]                  = L"请在上方任务列表中选择一个下载任务，或点击「+ 新建下载」开始。",
    [STR_BM_INFO_SEGMENTS]          = L"分片: %d  ·  %ls / %ls (%.1f%%)",
    [STR_BM_INFO_SINGLE]            = L"单流模式  ·  已下载 %ls",
    [STR_BM_PROBING]                = L"正在连接服务器探测文件大小与断点续传支持...",
    [STR_BM_UNKNOWN_SIZE_STREAM]    = L"该任务暂无文件大小信息（或服务器未返回 Content-Length），正在以流式方式下载。",
    [STR_BM_TIP_WITH_THREAD]        = L"区块 #%d (%ls - %ls) | 完成 %.1f%% | 线程 Ant #%d",
    [STR_BM_TIP_NO_THREAD]          = L"区块 #%d (%ls - %ls) | 完成 %.1f%%",

    /* Thread View */
    [STR_TV_COL_THREAD]             = L"线程",
    [STR_TV_COL_RANGE]              = L"负责区间",
    [STR_TV_COL_PROGRESS]           = L"单线程进度",
    [STR_TV_COL_SPEED]              = L"线程速度",
    [STR_TV_COL_TRANSFERRED]        = L"累计搬运",
    [STR_TV_COL_STATUS]             = L"当前状态",
    [STR_TV_EMPTY]                  = L"选择下载任务后，这里将实时展示每一个蚂蚁线程的独立进度、区间与速度。",
    [STR_TV_RANGE_UNKNOWN]          = L"0 B - 未知",

    /* Speed Graph */
    [STR_SG_EMPTY]                  = L"选择一个下载任务以查看最近 60 秒实时速度曲线。",
    [STR_SG_HEADER_FMT]             = L"当前速度: %ls    ·    峰值速度: %ls    ·    预计剩余: %ls    ·    活动线程: %d / %d",
    [STR_SG_NOW]                    = L"现在",

    /* Log Panel */
    [STR_LP_EMPTY]                  = L"暂无日志记录。",
    [STR_LP_SRC_ENGINE]             = L"引擎/探测",
    [STR_LP_FILTER_ALL]             = L"全部线程日志",
    [STR_LP_FILTER_ENGINE]          = L"仅引擎 / 探测",
    [STR_LP_FILTER_THREAD_FMT]      = L"仅 Ant #%d",
    [STR_LP_BTN_CLEAR]              = L"清空日志",

    /* New Task Dialog */
    [STR_NEW_TITLE]                 = L"新建下载任务 - " ANT_BRAND_ZH,
    [STR_NEW_TITLE_CLIPBOARD]       = L"新建下载任务 (剪贴板检测) - " ANT_BRAND_ZH,
    [STR_NEW_BROWSE_TITLE]          = L"选择文件保存目录",
    [STR_NEW_LBL_URL]               = L"下载链接:",
    [STR_NEW_LBL_DIR]               = L"保存目录:",
    [STR_NEW_BTN_BROWSE]            = L"浏览...",
    [STR_NEW_LBL_FILENAME]          = L"另存文件名:",
    [STR_NEW_LBL_THREADS]           = L"蚂蚁线程数:",
    [STR_NEW_THREAD_ITEM_SINGULAR]  = L"%d 线程",
    [STR_NEW_THREAD_ITEM_PLURAL]    = L"%d 线程",
    [STR_NEW_LBL_LIMIT]             = L"限速 (KB/s, 0=不限):",
    [STR_NEW_CHK_AUTOSTART]         = L"创建后立即启动多线程下载",
    [STR_NEW_BTN_START]             = L"开始下载",
    [STR_NEW_BTN_CANCEL]            = L"取消",
    [STR_NEW_ERR_INVALID_URL]       = L"请输入有效的 http://、https:// 或 ed2k:// 下载链接。",
    [STR_NEW_ERR_INVALID_DIR]       = L"请选择有效的保存目录。",

    /* Settings Dialog */
    [STR_SET_TITLE]                 = L"偏好设置 - " ANT_BRAND_ZH,
    [STR_SET_BROWSE_TITLE]          = L"选择默认文件保存目录",
    [STR_SET_SEC_CLIPBOARD]         = L"剪贴板智能监控",
    [STR_SET_CHK_CLIP_ENABLE]       = L"监控剪贴板，发现可下载文件链接时自动弹出新建下载任务窗口",
    [STR_SET_LBL_CLIP_EXTS]         = L"监控的文件扩展名（逗号分隔，留空则监控所有非网页直链）:",
    [STR_SET_BTN_CLIP_RESET]        = L"恢复默认",
    [STR_SET_SEC_GENERAL]           = L"默认下载参数",
    [STR_SET_LBL_SAVE_DIR]          = L"默认保存目录:",
    [STR_SET_LBL_THREADS]           = L"默认蚂蚁线程:",
    [STR_SET_SEC_UI]                = L"界面与启动",
    [STR_SET_LBL_LANGUAGE]          = L"界面语言:",
    [STR_SET_CHK_SPLASH]            = L"启动时显示专业启动画面 (Splash Window)",
    [STR_SET_CHK_BASKET_SHOW]       = L"显示桌面悬浮蚂蚁篮",
    [STR_SET_CHK_BASKET_TOP]        = L"悬浮蚂蚁篮始终置顶",
    [STR_SET_CHK_AUTO_UPDATE]       = L"启动时自动检查 GitHub Releases 新版本",
    [STR_SET_BTN_SAVE]              = L"保存设置",
    [STR_SET_ERR_INVALID_DIR]       = L"请选择有效的默认保存目录。",

    /* About & Auto-Update Dialog */
    [STR_ABOUT_BTN_CHECK_UPDATE]    = L"检查更新",
    [STR_UPD_TITLE]                 = L"软件更新 - " ANT_BRAND_ZH,
    [STR_UPD_CHECKING_TITLE]        = L"正在检查更新...",
    [STR_UPD_CHECKING_DESC]         = L"正在连接 GitHub Releases 查询最新版本，请稍候...",
    [STR_UPD_UPTODATE_TITLE]        = L"已是最新版本",
    [STR_UPD_UPTODATE_DESC]         = ANT_BRAND_EN L" v" ANT_BRAND_VERSION L" 已经是当前最新版本，无需更新。",
    [STR_UPD_AVAIL_TITLE]           = L"发现新版本",
    [STR_UPD_AVAIL_META]            = L"发布日期: %ls   ·   大小: %ls",
    [STR_UPD_AVAIL_META_NOSIZE]     = L"发布日期: %ls",
    [STR_UPD_NOTES_LABEL]           = L"更新说明 (Release Notes):",
    [STR_UPD_NO_NOTES]              = L"此版本未提供更新说明。",
    [STR_UPD_DL_TITLE]              = L"正在下载更新...",
    [STR_UPD_DL_STATUS]             = L"已下载 %ls / %ls (%.1f%%)   ·   速度: %ls",
    [STR_UPD_DL_STATUS_NOSIZE]      = L"已下载 %ls   ·   速度: %ls",
    [STR_UPD_VERIFY_TITLE]          = L"正在校验更新文件...",
    [STR_UPD_VERIFY_DESC]           = L"正在校验可执行文件头与 SHA-256 完整性，请稍候...",
    [STR_UPD_APPLY_TITLE]           = L"准备安装更新...",
    [STR_UPD_ERR_TITLE]             = L"检查或更新失败",
    [STR_UPD_ERR_NETWORK]           = L"无法连接到 GitHub Releases，请检查网络连接或系统代理设置。",
    [STR_UPD_ERR_RATE_LIMIT]        = L"GitHub API 访问频率受限，请稍后再试或前往发布页手动下载。",
    [STR_UPD_ERR_PARSE]             = L"解析 GitHub Release 元数据失败。",
    [STR_UPD_ERR_NO_ASSET]          = L"最新版本中未找到可下载的 Windows 可执行文件 (.exe)。",
    [STR_UPD_ERR_DISK]              = L"写入更新临时文件失败，请检查磁盘空间或访问权限。",
    [STR_UPD_ERR_BINARY]            = L"下载的文件不是有效的 Windows 可执行程序，已中止安装。",
    [STR_UPD_ERR_CHECKSUM]          = L"SHA-256 完整性校验失败，文件可能已损坏或被篡改，已自动删除。",
    [STR_UPD_ERR_LAUNCH]            = L"启动更新安装程序失败（错误码 %lu），可能已取消管理员授权。",
    [STR_UPD_ERR_CANCELLED]         = L"更新下载已取消。",
    [STR_UPD_CONFIRM_ACTIVE_TITLE]  = L"确认重启以完成更新",
    [STR_UPD_CONFIRM_ACTIVE_MSG]    = L"当前有 %d 个任务正在下载。立即更新将安全暂停这些任务并保存断点进度，重启新版后可一键续传。\n\n是否立即重启并完成更新？",
    [STR_UPD_BTN_UPDATE]            = L"立即更新",
    [STR_UPD_BTN_SKIP]              = L"跳过此版本",
    [STR_UPD_BTN_LATER]             = L"稍后提醒",
    [STR_UPD_BTN_CLOSE]             = L"关闭",
    [STR_UPD_BTN_CANCEL]            = L"取消",
    [STR_UPD_BTN_RETRY]             = L"重试",
    [STR_UPD_BTN_BROWSER]           = L"查看发布页",

    /* Core Task & Thread States */
    [STR_TASK_ST_QUEUED]            = L"排队中",
    [STR_TASK_ST_PROBING]           = L"连接探测",
    [STR_TASK_ST_DOWNLOADING]       = L"下载中",
    [STR_TASK_ST_PAUSING]           = L"正在暂停",
    [STR_TASK_ST_PAUSED]            = L"已暂停",
    [STR_TASK_ST_COMPLETED]         = L"已完成",
    [STR_TASK_ST_ERROR]             = L"出错",
    [STR_TASK_ST_UNKNOWN]           = L"未知",

    [STR_THR_ST_READY]              = L"就绪",
    [STR_THR_ST_IDLE]               = L"空闲",
    [STR_THR_ST_CONNECTING]         = L"连接中",
    [STR_THR_ST_DOWNLOADING]        = L"下载中",
    [STR_THR_ST_RETRY_WAIT]         = L"等待重试",
    [STR_THR_ST_PAUSED]             = L"已暂停",
    [STR_THR_ST_DONE]               = L"已完成",
    [STR_THR_ST_ERROR]              = L"错误",

    /* Core Engine / HTTP / Storage Messages & Logs */
    [STR_ENG_ERR_OPEN_TEMP]         = L"打开临时文件失败 (%lu)",
    [STR_ENG_LOG_OPEN_PART_FAIL]    = L"打开 .antpart 失败 (错误码 %lu)",
    [STR_ENG_THR_STEAL_SEG]         = L"窃取分片 #%u",
    [STR_ENG_THR_CONNECT_SEG]       = L"连接分片 #%u",
    [STR_ENG_THR_ALL_DONE]          = L"全部任务已完成",
    [STR_ENG_LOG_NO_MORE_SEGS]      = L"无更多待下载分片，线程退出",
    [STR_ENG_LOG_STOLEN_SEG]        = L"动态窃取新分片 #%u (%llu - %llu)",
    [STR_ENG_LOG_SEG_DONE]          = L"分片 #%u 下载完成",
    [STR_ENG_THR_RETRY_FMT]         = L"重试 %d/%d (%ds)",
    [STR_ENG_LOG_RETRY_FMT]         = L"%ls，%d 秒后第 %d 次重试",
    [STR_ENG_THR_ERROR_FMT]         = L"错误: %ls",
    [STR_ENG_LOG_SEG_FAIL]          = L"分片 #%u 失败: %ls",
    [STR_ENG_ERR_PROBE_FAIL]        = L"连接探测失败",
    [STR_ENG_LOG_PROBE_FAIL]        = L"探测失败: %ls",
    [STR_ENG_UNKNOWN_SIZE]          = L"未知大小",
    [STR_ENG_LOG_PROBE_OK]          = L"探测成功: %ls (%ls), %ls, 启动 %d 个初始分片",
    [STR_ENG_RANGE_NO_FALLBACK]     = L"不支持断点续传(降级单线程)",
    [STR_ENG_LOG_RESUME_START]      = L"断点续传模式启动 (%d 个分片)",
    [STR_ENG_THR_STARTING]          = L"启动中...",
    [STR_ENG_THR_DISABLED]          = L"未启用",
    [STR_ENG_LOG_COMPLETED]         = L"下载完成！文件已保存至: %ls",
    [STR_ENG_LOG_PAUSED_SAVED]      = L"任务已暂停，断点进度已保存",
    [STR_ENG_ERR_PARTIAL_FAIL]      = L"部分分片下载失败",
    [STR_ENG_ERR_SPAWN_CTRL]        = L"创建调度线程失败",

    [STR_HTTP_ERR_INVALID_URL]      = L"无效的 HTTP/HTTPS 链接",
    [STR_HTTP_ERR_INIT_FAIL]        = L"WinHTTP 初始化失败",
    [STR_HTTP_ERR_CONNECT_FAIL]     = L"连接服务器失败 (错误码 %lu)",
    [STR_HTTP_ERR_OPEN_REQ_FAIL]    = L"创建 HTTP 请求失败 (错误码 %lu)",
    [STR_HTTP_ERR_CANCELLED]        = L"用户已取消",
    [STR_HTTP_ERR_PROBE_FAIL]       = L"网络探测失败 (错误码 %lu)",
    [STR_HTTP_LOG_PROBE_HEAD]       = L"发送 HEAD 探测请求: %ls",
    [STR_HTTP_LOG_PROBE_RANGE]      = L"使用 GET Range: bytes=0-0 探测断点续传能力...",
    [STR_HTTP_ERR_STATUS]           = L"服务器返回 HTTP %lu",
    [STR_HTTP_ERR_URL_PARSE]        = L"URL 解析失败",
    [STR_HTTP_ERR_CONN_SHORT]       = L"连接失败 (%lu)",
    [STR_HTTP_ERR_REQ_SHORT]        = L"创建请求失败 (%lu)",
    [STR_HTTP_THR_CONNECTING]       = L"正在连接...",
    [STR_HTTP_LOG_SEG_RANGE]        = L"分片 #%u 请求 Range: %llu-%llu",
    [STR_HTTP_LOG_SINGLE_GET]       = L"单线程 GET 流式请求",
    [STR_HTTP_ERR_REQ_RESP]         = L"请求/响应失败 (错误码 %lu)",
    [STR_HTTP_ERR_REMOTE_CHANGED]   = L"远端文件已变更或不再支持 Range",
    [STR_HTTP_LOG_CONN_OK]          = L"连接成功 (HTTP %lu)，开始接收数据",
    [STR_HTTP_ERR_OOM]              = L"内存分配失败",
    [STR_HTTP_ERR_READ_INTERRUPTED] = L"读取数据中断 (错误码 %lu)",
    [STR_HTTP_ERR_EOF_EARLY]        = L"连接提前结束 (还差 %llu 字节)",
    [STR_HTTP_ERR_DISK_WRITE]       = L"写入磁盘失败 (错误码 %lu)",
    [STR_HTTP_ERR_DISK_FLUSH]       = L"刷盘失败 (错误码 %lu)",

    [STR_STOR_ERR_CREATE_TEMP]      = L"无法创建临时文件 (错误码 %lu)",
    [STR_STOR_ERR_PREALLOC]         = L"磁盘空间不足或预分配失败 (错误码 %lu)",
    [STR_STOR_ERR_RENAME]           = L"重命名完成文件失败 (错误码 %lu)",
    [STR_STOR_LOG_META_RESTORED]    = L"已从断点文件恢复进度 (%d 个分片)"
};

static const wchar_t *const g_strings_en[STR_COUNT] = {
    /* App / Window Titles */
    [STR_APP_TITLE]                 = ANT_BRAND_TITLE_EN,
    [STR_APP_SHORT_NAME]            = ANT_BRAND_EN,
    [STR_BASKET_WIN_TITLE]          = L"Ant Basket",

    /* Splash Screen */
    [STR_SPLASH_STARTING]           = L"Starting " ANT_BRAND_EN L"...",
    [STR_SPLASH_INIT_GFX]           = L"Initializing vector rendering engine & theme...",
    [STR_SPLASH_INIT_CORE]          = L"Loading multi-threaded download engine & storage...",
    [STR_SPLASH_RESTORE]            = L"Restoring task list & clipboard monitor...",
    [STR_SPLASH_READY]              = L"Ready",
    [STR_SPLASH_SUBTITLE]           = L"High-Speed Multi-Threaded Engine",
    [STR_SPLASH_TAG_THREADS]        = L"16-Thread Boost",
    [STR_SPLASH_TAG_STEAL]          = L"Work Stealing",
    [STR_SPLASH_TAG_CLIPBOARD]      = L"Smart Clipboard",
    [STR_SPLASH_SKIP_HINT]          = L"Click or ESC to skip",

    /* Main Toolbar Buttons */
    [STR_TB_NEW]                    = L"+ New Task",
    [STR_TB_START]                  = L"Start",
    [STR_TB_PAUSE]                  = L"Pause",
    [STR_TB_PAUSE_ALL]              = L"Pause All",
    [STR_TB_DELETE]                 = L"Delete",
    [STR_TB_OPEN_DIR]               = L"Open Folder",
    [STR_TB_BASKET]                 = L"Basket",

    /* Main Toolbar Tooltips */
    [STR_TIP_NEW]                   = L"New Download Task (Ctrl+N)",
    [STR_TIP_START]                 = L"Start or resume the selected task",
    [STR_TIP_PAUSE]                 = L"Pause the selected task",
    [STR_TIP_PAUSE_ALL]             = L"Pause all active tasks",
    [STR_TIP_DELETE]                = L"Remove selected task from list (Del)",
    [STR_TIP_OPEN_DIR]              = L"Open local folder of selected task",
    [STR_TIP_BASKET]                = L"Show / Hide floating Ant Basket",
    [STR_TIP_THEME_TO_LIGHT]        = L"Switch to Light Theme (Ctrl+T)",
    [STR_TIP_THEME_TO_DARK]         = L"Switch to Dark Theme (Ctrl+T)",
    [STR_TIP_MENU]                  = L"Main Menu & Preferences",

    /* Menus */
    [STR_MENU_NEW_TASK_ACCEL]       = L"New Download Task...\tCtrl+N",
    [STR_MENU_NEW_TASK]             = L"New Download Task...",
    [STR_MENU_CUR_TASK]             = L"Selected Task",
    [STR_MENU_START_RESUME]         = L"Start / Resume",
    [STR_MENU_PAUSE]                = L"Pause",
    [STR_MENU_RESTART]              = L"Restart Download",
    [STR_MENU_OPEN_DONE_FILE]       = L"Open Downloaded File",
    [STR_MENU_OPEN_FILE]            = L"Open File",
    [STR_MENU_OPEN_FOLDER]          = L"Open Containing Folder",
    [STR_MENU_COPY_URL]             = L"Copy Download URL",
    [STR_MENU_REMOVE_TASK_ACCEL]    = L"Remove Task\tDel",
    [STR_MENU_REMOVE_TASK]          = L"Remove Task",
    [STR_MENU_DELETE_WITH_FILE]     = L"Delete Task && Local Files",
    [STR_MENU_START_ALL]            = L"Start All",
    [STR_MENU_PAUSE_ALL]            = L"Pause All",
    [STR_MENU_VIEW_THEME]           = L"View && Theme",
    [STR_MENU_THEME_LIGHT]          = L"Classic Light (NetAnts)",
    [STR_MENU_THEME_DARK]           = L"Modern Dark Flat",
    [STR_MENU_THEME_TOGGLE_ACCEL]   = L"Toggle Theme\tCtrl+T",
    [STR_MENU_THEME_SWITCH_LIGHT]   = L"Switch to Light Theme",
    [STR_MENU_THEME_SWITCH_DARK]    = L"Switch to Dark Theme",
    [STR_MENU_SHOW_BASKET]          = L"Show Floating Ant Basket",
    [STR_MENU_HIDE_BASKET]          = L"Hide Floating Ant Basket",
    [STR_MENU_BASKET_TOPMOST]       = L"Keep Ant Basket Always on Top",
    [STR_MENU_ALWAYS_ON_TOP]        = L"Always on Top",
    [STR_MENU_LANGUAGE]             = L"Language / 语言",
    [STR_MENU_LANG_ZH]              = L"简体中文",
    [STR_MENU_LANG_EN]              = L"English",
    [STR_MENU_CLIPBOARD_MONITOR]    = L"Auto-Capture Download Links from Clipboard",
    [STR_MENU_SETTINGS_ACCEL]       = L"Preferences...\tCtrl+,",
    [STR_MENU_SETTINGS]             = L"Preferences...",
    [STR_MENU_CHECK_UPDATE]         = L"Check for Updates...",
    [STR_MENU_ABOUT]                = L"About " ANT_BRAND_EN L"...",
    [STR_MENU_EXIT]                 = L"Exit",
    [STR_MENU_EXIT_APP]             = L"Exit " ANT_BRAND_EN,
    [STR_MENU_SHOW_MAIN]            = L"Show Main Window",

    /* Sidebar Categories */
    [STR_CAT_ALL]                   = L"All Tasks",
    [STR_CAT_DOWNLOADING]           = L"Downloading",
    [STR_CAT_PAUSED]                = L"Paused",
    [STR_CAT_COMPLETED]             = L"Completed",
    [STR_CAT_ERROR]                 = L"Errors",

    /* Detail Tabs */
    [STR_TAB_BLOCK_MAP]             = L"Block Map",
    [STR_TAB_THREAD_VIEW]           = L"Thread View",
    [STR_TAB_SPEED_GRAPH]           = L"Speed Graph",
    [STR_TAB_LOG_PANEL]             = L"Thread Logs",

    /* Status Bar */
    [STR_SB_GLOBAL_SPEED]           = L"Speed: %ls",
    [STR_SB_ACTIVE_CLIP]            = L"Active: %d/%d | Clipboard: %ls",
    [STR_SB_ON]                     = L"On",
    [STR_SB_OFF]                    = L"Off",
    [STR_SB_SELECTED_TASK]          = L"Selected: %ls | Threads %d/%d | %ls",
    [STR_SB_RANGE_SUPPORTED]        = L"Resumable",
    [STR_SB_SINGLE_STREAM]          = L"Single Stream",
    [STR_SB_NO_SELECTION]           = L"No task selected",
    [STR_SB_DISK_FREE]              = L"Disk Free: %ls",

    /* Dialogs / Notifications / Confirmations */
    [STR_ERR_TITLE]                 = L"Error",
    [STR_HINT_TITLE]                = L"Notice",
    [STR_ERR_MAX_TASKS]             = L"Cannot create more tasks (limit reached).",
    [STR_CONFIRM_DEL_TITLE]         = L"Confirm Delete",
    [STR_CONFIRM_DEL_MSG]           = L"Delete task \"%ls\" and permanently remove its local files?",
    [STR_NOTIFY_DONE_TITLE]         = ANT_BRAND_EN L" - Completed",
    [STR_NOTIFY_DONE_MSG]           = L"%ls has finished downloading!",
    [STR_NOTIFY_BG_TITLE]           = L"Downloading in Background",
    [STR_NOTIFY_BG_MSG]             = L"Minimized to system tray. Double-click the tray icon or Ant Basket to restore.",
    [STR_ABOUT_TITLE]               = L"About " ANT_BRAND_EN,
    [STR_ABOUT_BODY]                = ANT_BRAND_EN L" (NetAnts-Inspired Multi-Threaded Downloader) v" ANT_BRAND_VERSION L"\n\n"
                                      L"• Pure C (C11) + Native Win32 API + GDI+ Anti-Aliased Vector UI\n"
                                      L"• 1–16 Thread HTTP/HTTPS Resumable Downloads & Dynamic Work Stealing\n"
                                      L"• Smart Clipboard Monitor for automatic download link capture\n"
                                      L"• One-click Light & Dark Theme switching (Ctrl+T)\n"
                                      L"• Live Chinese / English UI, Splash Screen, Block Map & Floating Basket",

    /* Tray Icon */
    [STR_TRAY_TIP_DEFAULT]          = ANT_BRAND_EN,
    [STR_TRAY_TIP_ACTIVE]           = ANT_BRAND_EN L" - Active: %d | Speed: %ls",
    [STR_TRAY_TIP_IDLE]             = ANT_BRAND_EN L" - Idle",

    /* Floating Drop Basket */
    [STR_BASKET_DROP_PROMPT]        = L"Drop URL\nto Download!",
    [STR_BASKET_ACTIVE_FMT]         = L"%d active · %.0f%%",
    [STR_BASKET_TITLE]              = L"Ant Basket",
    [STR_BASKET_HINT]               = L"Drop URL here",

    /* Task List */
    [STR_TL_COL_STATUS]             = L"Status",
    [STR_TL_COL_FILENAME]           = L"Filename",
    [STR_TL_COL_SIZE]               = L"Size",
    [STR_TL_COL_PROGRESS]           = L"Progress",
    [STR_TL_COL_SPEED]              = L"Speed",
    [STR_TL_COL_ETA]                = L"ETA",
    [STR_TL_COL_THREADS]            = L"Threads",
    [STR_TL_EMPTY]                  = L"No download tasks yet. Click \"+ New Task\" or drop a URL onto the floating Ant Basket.",
    [STR_TL_UNKNOWN]                = L"Unknown",
    [STR_TL_DOWNLOADING_ELLIPSIS]   = L"Downloading...",
    [STR_TL_DONE]                   = L"Done",
    [STR_TL_ERROR]                  = L"Error",
    [STR_TL_PAUSED]                 = L"Paused",

    /* Block Map */
    [STR_BM_LEGEND_DONE]            = L"Completed",
    [STR_BM_LEGEND_ACTIVE]          = L"Active (by thread)",
    [STR_BM_LEGEND_PENDING]         = L"Pending",
    [STR_BM_LEGEND_ERROR]           = L"Retry / Error",
    [STR_BM_EMPTY]                  = L"Select a task above, or click \"+ New Task\" to begin downloading.",
    [STR_BM_INFO_SEGMENTS]          = L"Segments: %d  ·  %ls / %ls (%.1f%%)",
    [STR_BM_INFO_SINGLE]            = L"Single Stream  ·  Downloaded %ls",
    [STR_BM_PROBING]                = L"Connecting to server to probe file size and range support...",
    [STR_BM_UNKNOWN_SIZE_STREAM]    = L"File size is unknown (server did not return Content-Length); downloading as a single stream.",
    [STR_BM_TIP_WITH_THREAD]        = L"Block #%d (%ls - %ls) | Done %.1f%% | Thread Ant #%d",
    [STR_BM_TIP_NO_THREAD]          = L"Block #%d (%ls - %ls) | Done %.1f%%",

    /* Thread View */
    [STR_TV_COL_THREAD]             = L"Thread",
    [STR_TV_COL_RANGE]              = L"Byte Range",
    [STR_TV_COL_PROGRESS]           = L"Thread Progress",
    [STR_TV_COL_SPEED]              = L"Speed",
    [STR_TV_COL_TRANSFERRED]        = L"Transferred",
    [STR_TV_COL_STATUS]             = L"Status",
    [STR_TV_EMPTY]                  = L"Select a download task to inspect per-thread progress, byte ranges, and live speed.",
    [STR_TV_RANGE_UNKNOWN]          = L"0 B - Unknown",

    /* Speed Graph */
    [STR_SG_EMPTY]                  = L"Select a download task to view the 60-second real-time speed graph.",
    [STR_SG_HEADER_FMT]             = L"Current: %ls    ·    Peak: %ls    ·    ETA: %ls    ·    Active Threads: %d / %d",
    [STR_SG_NOW]                    = L"Now",

    /* Log Panel */
    [STR_LP_EMPTY]                  = L"No log entries yet.",
    [STR_LP_SRC_ENGINE]             = L"Engine/Probe",
    [STR_LP_FILTER_ALL]             = L"All Thread Logs",
    [STR_LP_FILTER_ENGINE]          = L"Engine / Probe Only",
    [STR_LP_FILTER_THREAD_FMT]      = L"Ant #%d Only",
    [STR_LP_BTN_CLEAR]              = L"Clear Logs",

    /* New Task Dialog */
    [STR_NEW_TITLE]                 = L"New Download Task - " ANT_BRAND_EN,
    [STR_NEW_TITLE_CLIPBOARD]       = L"New Download Task (Clipboard) - " ANT_BRAND_EN,
    [STR_NEW_BROWSE_TITLE]          = L"Select Download Folder",
    [STR_NEW_LBL_URL]               = L"Download URL:",
    [STR_NEW_LBL_DIR]               = L"Save Folder:",
    [STR_NEW_BTN_BROWSE]            = L"Browse...",
    [STR_NEW_LBL_FILENAME]          = L"Save As:",
    [STR_NEW_LBL_THREADS]           = L"Threads:",
    [STR_NEW_THREAD_ITEM_SINGULAR]  = L"%d Thread",
    [STR_NEW_THREAD_ITEM_PLURAL]    = L"%d Threads",
    [STR_NEW_LBL_LIMIT]             = L"Limit (KB/s, 0=Off):",
    [STR_NEW_CHK_AUTOSTART]         = L"Start multi-threaded download immediately",
    [STR_NEW_BTN_START]             = L"Start",
    [STR_NEW_BTN_CANCEL]            = L"Cancel",
    [STR_NEW_ERR_INVALID_URL]       = L"Please enter a valid http://, https://, or ed2k:// download URL.",
    [STR_NEW_ERR_INVALID_DIR]       = L"Please select a valid save folder.",

    /* Settings Dialog */
    [STR_SET_TITLE]                 = L"Preferences - " ANT_BRAND_EN,
    [STR_SET_BROWSE_TITLE]          = L"Select Default Download Folder",
    [STR_SET_SEC_CLIPBOARD]         = L"Smart Clipboard Monitor",
    [STR_SET_CHK_CLIP_ENABLE]       = L"Monitor clipboard and auto-prompt when a downloadable link is copied",
    [STR_SET_LBL_CLIP_EXTS]         = L"Monitored extensions (comma-separated; empty = all non-webpage links):",
    [STR_SET_BTN_CLIP_RESET]        = L"Reset Default",
    [STR_SET_SEC_GENERAL]           = L"Default Download Settings",
    [STR_SET_LBL_SAVE_DIR]          = L"Default Folder:",
    [STR_SET_LBL_THREADS]           = L"Default Threads:",
    [STR_SET_SEC_UI]                = L"Interface & Startup",
    [STR_SET_LBL_LANGUAGE]          = L"Language:",
    [STR_SET_CHK_SPLASH]            = L"Show splash screen on startup",
    [STR_SET_CHK_BASKET_SHOW]       = L"Show floating Ant Basket",
    [STR_SET_CHK_BASKET_TOP]        = L"Keep Ant Basket always on top",
    [STR_SET_CHK_AUTO_UPDATE]       = L"Check for updates automatically on startup",
    [STR_SET_BTN_SAVE]              = L"Save",
    [STR_SET_ERR_INVALID_DIR]       = L"Please select a valid default save folder.",

    /* About & Auto-Update Dialog */
    [STR_ABOUT_BTN_CHECK_UPDATE]    = L"Check Updates",
    [STR_UPD_TITLE]                 = L"Software Update - " ANT_BRAND_EN,
    [STR_UPD_CHECKING_TITLE]        = L"Checking for Updates...",
    [STR_UPD_CHECKING_DESC]         = L"Connecting to GitHub Releases to check for the latest version...",
    [STR_UPD_UPTODATE_TITLE]        = L"You're Up to Date",
    [STR_UPD_UPTODATE_DESC]         = ANT_BRAND_EN L" v" ANT_BRAND_VERSION L" is already the latest version.",
    [STR_UPD_AVAIL_TITLE]           = L"Update Available",
    [STR_UPD_AVAIL_META]            = L"Released: %ls   ·   Size: %ls",
    [STR_UPD_AVAIL_META_NOSIZE]     = L"Released: %ls",
    [STR_UPD_NOTES_LABEL]           = L"Release Notes:",
    [STR_UPD_NO_NOTES]              = L"No release notes provided for this version.",
    [STR_UPD_DL_TITLE]              = L"Downloading Update...",
    [STR_UPD_DL_STATUS]             = L"Downloaded %ls / %ls (%.1f%%)   ·   Speed: %ls",
    [STR_UPD_DL_STATUS_NOSIZE]      = L"Downloaded %ls   ·   Speed: %ls",
    [STR_UPD_VERIFY_TITLE]          = L"Verifying Update...",
    [STR_UPD_VERIFY_DESC]           = L"Verifying PE executable header and SHA-256 checksum...",
    [STR_UPD_APPLY_TITLE]           = L"Preparing to Install...",
    [STR_UPD_ERR_TITLE]             = L"Update Failed",
    [STR_UPD_ERR_NETWORK]           = L"Unable to connect to GitHub Releases. Please check your network or proxy settings.",
    [STR_UPD_ERR_RATE_LIMIT]        = L"GitHub API rate limit exceeded. Please try again later or download manually on GitHub.",
    [STR_UPD_ERR_PARSE]             = L"Failed to parse GitHub Release metadata.",
    [STR_UPD_ERR_NO_ASSET]          = L"No downloadable Windows executable (.exe) asset was found in this release.",
    [STR_UPD_ERR_DISK]              = L"Failed to write update temp file. Please check disk space and permissions.",
    [STR_UPD_ERR_BINARY]            = L"Downloaded file is not a valid Windows executable. Update aborted.",
    [STR_UPD_ERR_CHECKSUM]          = L"SHA-256 checksum verification failed. File may be corrupted and was deleted.",
    [STR_UPD_ERR_LAUNCH]            = L"Failed to launch update installer (error %lu). Elevation may have been cancelled.",
    [STR_UPD_ERR_CANCELLED]         = L"Update download was cancelled.",
    [STR_UPD_CONFIRM_ACTIVE_TITLE]  = L"Confirm Restart to Update",
    [STR_UPD_CONFIRM_ACTIVE_MSG]    = L"%d download task(s) are currently active. Updating now will safely pause them and preserve checkpoints so you can resume after restart.\n\nRestart and install update now?",
    [STR_UPD_BTN_UPDATE]            = L"Update Now",
    [STR_UPD_BTN_SKIP]              = L"Skip Version",
    [STR_UPD_BTN_LATER]             = L"Later",
    [STR_UPD_BTN_CLOSE]             = L"Close",
    [STR_UPD_BTN_CANCEL]            = L"Cancel",
    [STR_UPD_BTN_RETRY]             = L"Retry",
    [STR_UPD_BTN_BROWSER]           = L"View on GitHub",

    /* Core Task & Thread States */
    [STR_TASK_ST_QUEUED]            = L"Queued",
    [STR_TASK_ST_PROBING]           = L"Probing",
    [STR_TASK_ST_DOWNLOADING]       = L"Downloading",
    [STR_TASK_ST_PAUSING]           = L"Pausing",
    [STR_TASK_ST_PAUSED]            = L"Paused",
    [STR_TASK_ST_COMPLETED]         = L"Completed",
    [STR_TASK_ST_ERROR]             = L"Error",
    [STR_TASK_ST_UNKNOWN]           = L"Unknown",

    [STR_THR_ST_READY]              = L"Ready",
    [STR_THR_ST_IDLE]               = L"Idle",
    [STR_THR_ST_CONNECTING]         = L"Connecting",
    [STR_THR_ST_DOWNLOADING]        = L"Downloading",
    [STR_THR_ST_RETRY_WAIT]         = L"Retry Wait",
    [STR_THR_ST_PAUSED]             = L"Paused",
    [STR_THR_ST_DONE]               = L"Completed",
    [STR_THR_ST_ERROR]              = L"Error",

    /* Core Engine / HTTP / Storage Messages & Logs */
    [STR_ENG_ERR_OPEN_TEMP]         = L"Failed to open temp file (%lu)",
    [STR_ENG_LOG_OPEN_PART_FAIL]    = L"Failed to open .antpart (error %lu)",
    [STR_ENG_THR_STEAL_SEG]         = L"Stealing #%u",
    [STR_ENG_THR_CONNECT_SEG]       = L"Connecting #%u",
    [STR_ENG_THR_ALL_DONE]          = L"All done",
    [STR_ENG_LOG_NO_MORE_SEGS]      = L"No pending segments left, worker exiting",
    [STR_ENG_LOG_STOLEN_SEG]        = L"Stole segment #%u (%llu - %llu)",
    [STR_ENG_LOG_SEG_DONE]          = L"Segment #%u completed",
    [STR_ENG_THR_RETRY_FMT]         = L"Retry %d/%d (%ds)",
    [STR_ENG_LOG_RETRY_FMT]         = L"%ls, retrying in %ds (attempt %d)",
    [STR_ENG_THR_ERROR_FMT]         = L"Error: %ls",
    [STR_ENG_LOG_SEG_FAIL]          = L"Segment #%u failed: %ls",
    [STR_ENG_ERR_PROBE_FAIL]        = L"Connection probe failed",
    [STR_ENG_LOG_PROBE_FAIL]        = L"Probe failed: %ls",
    [STR_ENG_UNKNOWN_SIZE]          = L"unknown size",
    [STR_ENG_LOG_PROBE_OK]          = L"Probe OK: %ls (%ls), %ls, starting %d initial segment(s)",
    [STR_ENG_RANGE_NO_FALLBACK]     = L"Range unsupported (single-stream fallback)",
    [STR_ENG_LOG_RESUME_START]      = L"Resuming from checkpoint (%d segment(s))",
    [STR_ENG_THR_STARTING]          = L"Starting...",
    [STR_ENG_THR_DISABLED]          = L"Idle",
    [STR_ENG_LOG_COMPLETED]         = L"Download complete! Saved to: %ls",
    [STR_ENG_LOG_PAUSED_SAVED]      = L"Task paused, checkpoint saved",
    [STR_ENG_ERR_PARTIAL_FAIL]      = L"One or more segments failed",
    [STR_ENG_ERR_SPAWN_CTRL]        = L"Failed to create coordinator thread",

    [STR_HTTP_ERR_INVALID_URL]      = L"Invalid HTTP/HTTPS URL",
    [STR_HTTP_ERR_INIT_FAIL]        = L"WinHTTP initialization failed",
    [STR_HTTP_ERR_CONNECT_FAIL]     = L"Failed to connect to server (error %lu)",
    [STR_HTTP_ERR_OPEN_REQ_FAIL]    = L"Failed to open HTTP request (error %lu)",
    [STR_HTTP_ERR_CANCELLED]        = L"Cancelled by user",
    [STR_HTTP_ERR_PROBE_FAIL]       = L"Network probe failed (error %lu)",
    [STR_HTTP_LOG_PROBE_HEAD]       = L"Sending HEAD probe: %ls",
    [STR_HTTP_LOG_PROBE_RANGE]      = L"Probing range support with GET Range: bytes=0-0...",
    [STR_HTTP_ERR_STATUS]           = L"Server returned HTTP %lu",
    [STR_HTTP_ERR_URL_PARSE]        = L"URL parse failed",
    [STR_HTTP_ERR_CONN_SHORT]       = L"Connect failed (%lu)",
    [STR_HTTP_ERR_REQ_SHORT]        = L"Request failed (%lu)",
    [STR_HTTP_THR_CONNECTING]       = L"Connecting...",
    [STR_HTTP_LOG_SEG_RANGE]        = L"Segment #%u requesting Range: %llu-%llu",
    [STR_HTTP_LOG_SINGLE_GET]       = L"Single-stream GET request",
    [STR_HTTP_ERR_REQ_RESP]         = L"Request/response failed (error %lu)",
    [STR_HTTP_ERR_REMOTE_CHANGED]   = L"Remote file changed or Range no longer supported",
    [STR_HTTP_LOG_CONN_OK]          = L"Connected (HTTP %lu), receiving data",
    [STR_HTTP_ERR_OOM]              = L"Memory allocation failed",
    [STR_HTTP_ERR_READ_INTERRUPTED] = L"Read interrupted (error %lu)",
    [STR_HTTP_ERR_EOF_EARLY]        = L"Connection closed early (%llu bytes remaining)",
    [STR_HTTP_ERR_DISK_WRITE]       = L"Disk write failed (error %lu)",
    [STR_HTTP_ERR_DISK_FLUSH]       = L"Disk flush failed (error %lu)",

    [STR_STOR_ERR_CREATE_TEMP]      = L"Failed to create temp file (error %lu)",
    [STR_STOR_ERR_PREALLOC]         = L"Insufficient disk space or preallocation failed (error %lu)",
    [STR_STOR_ERR_RENAME]           = L"Failed to rename completed file (error %lu)",
    [STR_STOR_LOG_META_RESTORED]    = L"Restored checkpoint progress (%d segment(s))"
};

AntLang ant_i18n_detect_system_lang(void) {
    LANGID lid = GetUserDefaultUILanguage();
    return (PRIMARYLANGID(lid) == LANG_CHINESE) ? ANT_LANG_ZH_CN : ANT_LANG_EN_US;
}

void ant_i18n_init(void) {
    ant_i18n_set_lang(ant_i18n_detect_system_lang());
}

AntLang ant_i18n_get_lang(void) {
    LONG v = InterlockedCompareExchange(&g_current_lang, 0, 0);
    return (v == (LONG)ANT_LANG_EN_US) ? ANT_LANG_EN_US : ANT_LANG_ZH_CN;
}

void ant_i18n_set_lang(AntLang lang) {
    AntLang norm = (lang == ANT_LANG_EN_US) ? ANT_LANG_EN_US : ANT_LANG_ZH_CN;
    InterlockedExchange(&g_current_lang, (LONG)norm);
}

const wchar_t *ant_i18n_lang_code(AntLang lang) {
    return (lang == ANT_LANG_EN_US) ? L"en-US" : L"zh-CN";
}

bool ant_i18n_parse_code(const wchar_t *code, AntLang *out_lang) {
    if (!code || !code[0] || !out_lang) return false;
    while (*code == L' ' || *code == L'\t') code++;
    if (_wcsnicmp(code, L"en", 2) == 0 || wcscmp(code, L"1") == 0) {
        *out_lang = ANT_LANG_EN_US;
        return true;
    }
    if (_wcsnicmp(code, L"zh", 2) == 0 || wcscmp(code, L"0") == 0) {
        *out_lang = ANT_LANG_ZH_CN;
        return true;
    }
    return false;
}

const wchar_t *ant_tr_lang(AntLang lang, AntStrId id) {
    if ((int)id < 0 || id >= STR_COUNT) return L"";
    const wchar_t *s = (lang == ANT_LANG_EN_US) ? g_strings_en[id] : g_strings_zh[id];
    if (s) return s;
    return g_strings_zh[id] ? g_strings_zh[id] : L"";
}

const wchar_t *ant_tr(AntStrId id) {
    return ant_tr_lang(ant_i18n_get_lang(), id);
}
