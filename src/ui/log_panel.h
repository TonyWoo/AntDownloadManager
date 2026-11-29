#ifndef ANT_LOG_PANEL_H
#define ANT_LOG_PANEL_H

#include "core/task.h"

#define ANT_LOG_PANEL_CLASS L"AntLogPanelCtrl"

bool ant_log_panel_register(HINSTANCE hInst);
HWND ant_log_panel_create(HWND parent, HINSTANCE hInst, int id);
void ant_log_panel_apply_theme(HWND hwnd);
void ant_log_panel_refresh_language(HWND hwnd);
void ant_log_panel_refresh(HWND hwnd, uint32_t task_id, bool force);

#endif /* ANT_LOG_PANEL_H */
