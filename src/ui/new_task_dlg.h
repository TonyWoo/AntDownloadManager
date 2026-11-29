#ifndef ANT_NEW_TASK_DLG_H
#define ANT_NEW_TASK_DLG_H

#include "common.h"
#include "app.h"

typedef struct {
    wchar_t url[ANT_MAX_URL];
    wchar_t save_dir[MAX_PATH];
    wchar_t filename[MAX_PATH];
    int thread_count;
    uint64_t speed_limit_bps;
    bool auto_start;
    bool accepted;
} AntNewTaskParams;

typedef struct {
    AntMediaTaskSpec *items;
    int               count;
    bool              accepted;
} AntNewTaskBatch;

bool ant_show_new_task_dialog(HWND hwndParent, const wchar_t *prefill_url, AntNewTaskParams *out);
bool ant_show_new_task_dialog_ex(HWND hwndParent, const wchar_t *prefill_url, bool from_clipboard, AntNewTaskParams *out);

/* Full media-aware dialog supporting single videos, quality selection, playlists/multi-P, and live recording */
bool ant_show_new_task_dialog_batch(HWND hwndParent, const wchar_t *prefill_url,
                                    bool from_clipboard, AntNewTaskBatch *out_batch);
void ant_new_task_batch_free(AntNewTaskBatch *batch);

#endif /* ANT_NEW_TASK_DLG_H */
