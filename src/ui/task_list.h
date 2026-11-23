#ifndef ANT_TASK_LIST_H
#define ANT_TASK_LIST_H

#include "core/task.h"

HWND ant_task_list_create(HWND parent, HINSTANCE hInst, int id);
void ant_task_list_sync(HWND hwndList, AntCategory cat);
uint32_t ant_task_list_get_selected_id(HWND hwndList);
LRESULT ant_task_list_custom_draw(HWND hwndList, NMLVCUSTOMDRAW *cd);

#endif /* ANT_TASK_LIST_H */
