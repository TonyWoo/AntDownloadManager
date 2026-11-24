#ifndef ANT_NEW_TASK_DLG_H
#define ANT_NEW_TASK_DLG_H

#include "common.h"

typedef struct {
    wchar_t url[ANT_MAX_URL];
    wchar_t save_dir[MAX_PATH];
    wchar_t filename[MAX_PATH];
    int thread_count;
    uint64_t speed_limit_bps;
    bool auto_start;
    bool accepted;
} AntNewTaskParams;

bool ant_show_new_task_dialog(HWND hwndParent, const wchar_t *prefill_url, AntNewTaskParams *out);
bool ant_show_new_task_dialog_ex(HWND hwndParent, const wchar_t *prefill_url, bool from_clipboard, AntNewTaskParams *out);

#endif /* ANT_NEW_TASK_DLG_H */
