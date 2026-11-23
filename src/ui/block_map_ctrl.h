#ifndef ANT_BLOCK_MAP_CTRL_H
#define ANT_BLOCK_MAP_CTRL_H

#include "core/task.h"

#define ANT_BLOCK_MAP_CLASS L"AntBlockMapCtrl"

bool ant_block_map_register(HINSTANCE hInst);
HWND ant_block_map_create(HWND parent, HINSTANCE hInst, int id);
void ant_block_map_set_snapshot(HWND hwnd, const AntTaskSnapshot *snap, bool has_task);

#endif /* ANT_BLOCK_MAP_CTRL_H */
