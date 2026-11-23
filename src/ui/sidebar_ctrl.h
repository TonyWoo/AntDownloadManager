#ifndef ANT_SIDEBAR_CTRL_H
#define ANT_SIDEBAR_CTRL_H

#include "common.h"

#define ANT_SIDEBAR_CLASS L"AntSidebarCtrl"
#define WM_APP_SIDEBAR_SELECT (WM_APP + 20)

bool ant_sidebar_register(HINSTANCE hInst);
HWND ant_sidebar_create(HWND parent, HINSTANCE hInst, int id);
void ant_sidebar_set_counts(HWND hwnd, int c_all, int c_dl, int c_pause, int c_done, int c_err);
void ant_sidebar_set_selected(HWND hwnd, AntCategory cat);

#endif /* ANT_SIDEBAR_CTRL_H */
