#ifndef ANT_TRAY_ICON_H
#define ANT_TRAY_ICON_H

#include "common.h"

bool ant_tray_add(HWND hwndMain, HICON hIcon);
void ant_tray_remove(HWND hwndMain);
void ant_tray_update_tip(HWND hwndMain, double total_bps, int active_tasks);
void ant_tray_notify(HWND hwndMain, const wchar_t *title, const wchar_t *msg, DWORD info_flags);
void ant_tray_show_context_menu(HWND hwndMain);

#endif /* ANT_TRAY_ICON_H */
