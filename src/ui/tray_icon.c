#include "ui/tray_icon.h"
#include "ui/theme.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"

#define ANT_TRAY_UID 1001

static bool g_tray_added = false;

bool ant_tray_add(HWND hwndMain, HICON hIcon) {
    if (g_tray_added) return true;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwndMain;
    nid.uID = ANT_TRAY_UID;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY_ICON;
    nid.hIcon = hIcon;
    ant_wstrcpy(nid.szTip, 128, L"AntDownloadManager - 网络蚂蚁");
    g_tray_added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    return g_tray_added;
}

void ant_tray_remove(HWND hwndMain) {
    if (!g_tray_added) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwndMain;
    nid.uID = ANT_TRAY_UID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_tray_added = false;
}

void ant_tray_update_tip(HWND hwndMain, double total_bps, int active_tasks) {
    if (!g_tray_added) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwndMain;
    nid.uID = ANT_TRAY_UID;
    nid.uFlags = NIF_TIP;
    if (active_tasks > 0) {
        wchar_t spd[32];
        ant_format_speed(total_bps, spd, 32);
        swprintf(nid.szTip, 128, L"网络蚂蚁 - 活动中: %d | 速度: %ls", active_tasks, spd);
    } else {
        ant_wstrcpy(nid.szTip, 128, L"网络蚂蚁 - 空闲待命");
    }
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void ant_tray_notify(HWND hwndMain, const wchar_t *title, const wchar_t *msg, DWORD info_flags) {
    if (!g_tray_added) return;
    NOTIFYICONDATAW nid;
    memset(&nid, 0, sizeof(nid));
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwndMain;
    nid.uID = ANT_TRAY_UID;
    nid.uFlags = NIF_INFO;
    ant_wstrcpy(nid.szInfoTitle, 64, title);
    ant_wstrcpy(nid.szInfo, 256, msg);
    nid.dwInfoFlags = info_flags;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void ant_tray_show_context_menu(HWND hwndMain) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_SHOW_MAIN, L"显示主窗口");
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_NEW, L"新建下载任务...");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (g_app.basket_visible ? MF_CHECKED : 0),
                IDM_VIEW_BASKET, L"显示悬浮蚂蚁篮");
    AppendMenuW(hMenu, MF_STRING | (g_app.clipboard_monitor ? MF_CHECKED : 0),
                IDM_TOOLS_CLIPBOARD_MONITOR, L"监控剪贴板自动捕获下载");
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_THEME_TOGGLE,
                ant_theme_is_dark() ? L"切换为浅色经典风格" : L"切换为深色现代扁平风");
    AppendMenuW(hMenu, MF_STRING, IDM_TOOLS_SETTINGS, L"偏好设置...");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_START_ALL, L"全部开始");
    AppendMenuW(hMenu, MF_STRING, IDM_TASK_PAUSE_ALL, L"全部暂停");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_EXIT, L"退出程序");
    SetMenuDefaultItem(hMenu, IDM_VIEW_SHOW_MAIN, FALSE);

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwndMain);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwndMain, NULL);
    PostMessageW(hwndMain, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
}
