#ifndef ANT_MAIN_WINDOW_H
#define ANT_MAIN_WINDOW_H

#include "common.h"

#define ANT_MAIN_WND_CLASS L"AntDownloadManagerMainWnd"

bool ant_main_window_register(HINSTANCE hInst);
HWND ant_main_window_create(HINSTANCE hInst);

#endif /* ANT_MAIN_WINDOW_H */
