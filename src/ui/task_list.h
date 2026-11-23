#ifndef ANT_TASK_LIST_H
#define ANT_TASK_LIST_H

#include "core/task.h"

#define ANT_TASK_LIST_CLASS L"AntTaskListCtrl"

#define WM_APP_TASK_SELECT     (WM_APP + 30)
#define WM_APP_TASK_DBLCLK     (WM_APP + 31)
#define WM_APP_TASK_RCLICK     (WM_APP + 32)
#define WM_APP_TASK_DELETE_KEY (WM_APP + 33)

bool ant_task_list_register(HINSTANCE hInst);
HWND ant_task_list_create(HWND parent, HINSTANCE hInst, int id);
void ant_task_list_apply_theme(HWND hwndList);
void ant_task_list_sync(HWND hwndList, AntCategory cat);
uint32_t ant_task_list_get_selected_id(HWND hwndList);

#endif /* ANT_TASK_LIST_H */
