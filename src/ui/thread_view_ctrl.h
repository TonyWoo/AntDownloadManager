#ifndef ANT_THREAD_VIEW_CTRL_H
#define ANT_THREAD_VIEW_CTRL_H

#include "core/task.h"

#define ANT_THREAD_VIEW_CLASS L"AntThreadViewCtrl"

bool ant_thread_view_register(HINSTANCE hInst);
HWND ant_thread_view_create(HWND parent, HINSTANCE hInst, int id);
void ant_thread_view_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task);

#endif /* ANT_THREAD_VIEW_CTRL_H */
