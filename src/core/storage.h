#ifndef ANT_STORAGE_H
#define ANT_STORAGE_H

#include "core/task.h"

#define ANT_META_MAGIC   0x4D544E41U /* 'ANTM' */
#define ANT_META_VERSION 1U

#define ANT_DB_MAGIC     0x42444E41U /* 'ANDB' */
#define ANT_DB_VERSION   1U

bool ant_storage_ensure_dir(const wchar_t *dir_path);
bool ant_storage_preallocate(const wchar_t *part_path, uint64_t size, wchar_t *err_buf, size_t err_cap);
bool ant_storage_save_meta(AntTask *task);
bool ant_storage_load_meta(const wchar_t *meta_path, AntTask *task);
bool ant_storage_finalize(AntTask *task, wchar_t *err_buf, size_t err_cap);
bool ant_storage_check_part_valid(const AntTask *task);

void ant_storage_get_app_data_dir(wchar_t *out, size_t cap);
void ant_storage_get_default_download_dir(wchar_t *out, size_t cap);

bool ant_storage_save_task_list(AntTask **tasks, int count);
int  ant_storage_load_task_list(AntTask **out_tasks, int max_tasks, HWND notify_hwnd, uint32_t *out_next_id);

#endif /* ANT_STORAGE_H */
