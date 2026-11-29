#include "common.h"
#include "app.h"
#include "resource.h"
#include "ui/main_window.h"
#include "ui/splash_wnd.h"
#include "ui/sidebar_ctrl.h"
#include "ui/task_list.h"
#include "ui/block_map_ctrl.h"
#include "ui/thread_view_ctrl.h"
#include "ui/speed_graph_ctrl.h"
#include "ui/log_panel.h"
#include "ui/drop_basket.h"
#include "util/i18n.h"
#include "util/url_parser.h"
#include <ole2.h>

static void parse_gui_cmdline(bool *out_tray_mode, wchar_t *out_url, size_t url_cap) {
    if (out_tray_mode) *out_tray_mode = false;
    if (out_url && url_cap > 0) out_url[0] = L'\0';

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;

    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--tray") == 0 || _wcsicmp(argv[i], L"--minimized") == 0 ||
            _wcsicmp(argv[i], L"--background") == 0) {
            if (out_tray_mode) *out_tray_mode = true;
        } else if (out_url && !out_url[0] && ant_is_supported_url(argv[i])) {
            ant_wstrcpy(out_url, url_cap, argv[i]);
        }
    }

    LocalFree(argv);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    bool tray_mode = false;
    wchar_t initial_url[ANT_MAX_URL] = {0};
    parse_gui_cmdline(&tray_mode, initial_url, ANT_MAX_URL);

    HANDLE hMutex = CreateMutexW(NULL, TRUE, ANT_BRAND_MUTEX);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(ANT_MAIN_WND_CLASS, NULL);
        if (hExisting) {
            if (initial_url[0]) {
                COPYDATASTRUCT cds;
                cds.dwData = ANT_COPYDATA_OPEN_URL;
                cds.cbData = (DWORD)((wcslen(initial_url) + 1) * sizeof(wchar_t));
                cds.lpData = initial_url;
                SendMessageTimeoutW(hExisting, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 3000, NULL);
            } else if (!tray_mode) {
                PostMessageW(hExisting, WM_APP_SHOW_MAIN, 0, 0);
            }
        }
        CloseHandle(hMutex);
        return 0;
    }

    OleInitialize(NULL);

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES |
                ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    ant_app_init(hInstance);

    HWND hwndSplash = NULL;
    if (!tray_mode && g_app.show_splash) {
        hwndSplash = ant_splash_create(hInstance);
    }

    if (hwndSplash) {
        ant_splash_animate_to(hwndSplash, 0.24f, ant_tr(STR_SPLASH_INIT_GFX), 180);
    }

    ant_sidebar_register(hInstance);
    ant_task_list_register(hInstance);
    ant_block_map_register(hInstance);
    ant_thread_view_register(hInstance);
    ant_speed_graph_register(hInstance);
    ant_log_panel_register(hInstance);
    ant_basket_register(hInstance);
    ant_main_window_register(hInstance);

    if (hwndSplash) {
        ant_splash_animate_to(hwndSplash, 0.54f, ant_tr(STR_SPLASH_INIT_CORE), 210);
    }

    HWND hwndMain = ant_main_window_create(hInstance);
    if (!hwndMain) {
        if (hwndSplash) ant_splash_close(hwndSplash);
        ant_app_shutdown();
        OleUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    if (hwndSplash) {
        if (ant_splash_animate_to(hwndSplash, 0.85f, ant_tr(STR_SPLASH_RESTORE), 220)) {
            ant_splash_animate_to(hwndSplash, 1.00f, ant_tr(STR_SPLASH_READY), 180);
        }
        ant_splash_close(hwndSplash);
    }

    if (!tray_mode) {
        ShowWindow(hwndMain, nCmdShow);
        UpdateWindow(hwndMain);
        if (g_app.basket_visible && g_app.hwndBasket) {
            ShowWindow(g_app.hwndBasket, SW_SHOWNOACTIVATE);
        }
    }

    if (initial_url[0]) {
        wchar_t *copy = (wchar_t *)malloc((wcslen(initial_url) + 1) * sizeof(wchar_t));
        if (copy) {
            wcscpy(copy, initial_url);
            PostMessageW(hwndMain, WM_APP_BASKET_DROP, 0, (LPARAM)copy);
        }
    }

    /* Global keyboard accelerators: Ctrl+N (New Task), Ctrl+T (Toggle Theme), Ctrl+, (Settings) */
    ACCEL accels[3];
    accels[0].fVirt = FCONTROL | FVIRTKEY;
    accels[0].key = 'N';
    accels[0].cmd = IDM_FILE_NEW;
    accels[1].fVirt = FCONTROL | FVIRTKEY;
    accels[1].key = 'T';
    accels[1].cmd = IDM_VIEW_THEME_TOGGLE;
    accels[2].fVirt = FCONTROL | FVIRTKEY;
    accels[2].key = VK_OEM_COMMA;
    accels[2].cmd = IDM_TOOLS_SETTINGS;
    HACCEL hAccel = CreateAcceleratorTableW(accels, 3);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwndMain, hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (hAccel) DestroyAcceleratorTable(hAccel);
    ant_app_shutdown();
    OleUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return (int)msg.wParam;
}
