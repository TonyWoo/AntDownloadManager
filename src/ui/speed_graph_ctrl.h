#ifndef ANT_SPEED_GRAPH_CTRL_H
#define ANT_SPEED_GRAPH_CTRL_H

#include "core/task.h"

#define ANT_SPEED_GRAPH_CLASS L"AntSpeedGraphCtrl"

bool ant_speed_graph_register(HINSTANCE hInst);
HWND ant_speed_graph_create(HWND parent, HINSTANCE hInst, int id);
void ant_speed_graph_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task);

#endif /* ANT_SPEED_GRAPH_CTRL_H */
