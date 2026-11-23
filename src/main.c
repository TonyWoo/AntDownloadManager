#include "common.h"
#include "app.h"
#include "resource.h"
#include "ui/main_window.h"
#include "ui/sidebar_ctrl.h"
#include "ui/task_list.h"
#include "ui/block_map_ctrl.h"
#include "ui/thread_view_ctrl.h"
#include "ui/speed_graph_ctrl.h"
#include "ui/log_panel.h"
#include "ui/drop_basket.h"
#include <ole2.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR lpCmdLine, int nCmdShow) {
    HANDLE hMutex = CreateMutexW(NULL, TRUE, L"Local\\AntDownloadManager_SingleInstance_Mutex");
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

    ant_sidebar_register(hInstance);
    ant_task_list_register(hInstance);
    ant_block_map_register(hInstance);
    ant_thread_view_register(hInstance);
    ant_speed_graph_register(hInstance);
    ant_log_panel_register(hInstance);
    ant_basket_register(hInstance);
    ant_main_window_register(hInstance);

    HWND hwndMain = ant_main_window_create(hInstance);
    if (!hwndMain) {
        ant_app_shutdown();
        OleUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    ShowWindow(hwndMain, nCmdShow);
    UpdateWindow(hwndMain);

    /* Global keyboard accelerators: Ctrl+N (New Task), Ctrl+T (Toggle Dark/Light Theme) */
    ACCEL accels[2];
    accels[0].fVirt = FCONTROL | FVIRTKEY;
    accels[0].key = 'N';
    accels[0].cmd = IDM_FILE_NEW;
    accels[1].fVirt = FCONTROL | FVIRTKEY;
    accels[1].key = 'T';
    accels[1].cmd = IDM_VIEW_THEME_TOGGLE;
    HACCEL hAccel = CreateAcceleratorTableW(accels, 2);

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
