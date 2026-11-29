#ifndef ANT_UPDATE_DLG_H
#define ANT_UPDATE_DLG_H

#include "common.h"
#include "core/updater.h"

#define ANT_UPDATE_DLG_CLASS L"AntUpdateDialogClass"

/* Returns true if update installation was launched and the application should exit now. */
bool ant_show_update_dialog_check(HWND hwndParent);
bool ant_show_update_dialog_result(HWND hwndParent, const AntReleaseInfo *info);

#endif /* ANT_UPDATE_DLG_H */
