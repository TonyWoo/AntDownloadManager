#include "common.h"
#include "app.h"
#include "resource.h"
#include "core/updater.h"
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
#include <ole2.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    bool launched_after_update = false;
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        if (argc >= 4 && wcscmp(argv[1], L"--apply-update") == 0) {
            DWORD old_pid = (DWORD)_wtol(argv[2]);
            int rc = ant_updater_run_apply_mode(old_pid, argv[3]);
            LocalFree(argv);
            return rc;
        }
        if (argc >= 5 && wcscmp(argv[1], L"--cleanup-update") == 0) {
            DWORD helper_pid = (DWORD)_wtol(argv[2]);
            ant_updater_run_cleanup_mode(helper_pid, argv[3], argv[4]);
            launched_after_update = true;
        }
        LocalFree(argv);
    }

    HANDLE hMutex = CreateMutexW(NULL, TRUE, ANT_BRAND_MUTEX);
    if (launched_after_update && hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int attempt = 0; attempt < 20; attempt++) {
            CloseHandle(hMutex);
            Sleep(100);
            hMutex = CreateMutexW(NULL, TRUE, ANT_BRAND_MUTEX);
            if (!hMutex || GetLastError() != ERROR_ALREADY_EXISTS) {
                break;
            }
        }
    }
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowW(ANT_MAIN_WND_CLASS, NULL);
        if (hExisting) {
            PostMessageW(hExisting, WM_APP_SHOW_MAIN, 0, 0);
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
    if (g_app.show_splash) {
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

    ShowWindow(hwndMain, nCmdShow);
    UpdateWindow(hwndMain);
    if (g_app.basket_visible && g_app.hwndBasket) {
        ShowWindow(g_app.hwndBasket, SW_SHOWNOACTIVATE);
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
