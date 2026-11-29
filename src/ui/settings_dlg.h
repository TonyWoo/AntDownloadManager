#ifndef ANT_SETTINGS_DLG_H
#define ANT_SETTINGS_DLG_H

#include "common.h"

/* Modal theme-aware Preferences dialog. Returns true if settings were saved. */
bool ant_show_settings_dialog(HWND hwndParent);
bool ant_show_settings_dialog_tab(HWND hwndParent, int initial_tab);

#endif /* ANT_SETTINGS_DLG_H */
