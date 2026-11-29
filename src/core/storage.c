#include "core/storage.h"
#include "util/crc32.h"
#include "util/i18n.h"

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t crc32;
    uint64_t total_size;
    uint64_t created_time;
    uint32_t thread_count;
    uint32_t segment_count;
    uint32_t flags; /* bit 0: supports_range, bit 1: custom_filename */
    uint32_t status;
    uint64_t speed_limit_bps;
    wchar_t  url[ANT_MAX_URL];
    wchar_t  final_url[ANT_MAX_URL];
    wchar_t  save_dir[MAX_PATH];
    wchar_t  filename[MAX_PATH];
    char     etag[128];
    char     last_modified[64];
} AntMetaHeader;

typedef struct {
    uint32_t id;
    uint64_t start_offset;
    uint64_t current_offset;
    uint64_t end_offset;
    uint32_t state;
    int32_t  owner_thread;
} AntMetaSegment;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t count;
    uint32_t next_id;
} AntTaskDbHeader;

typedef struct {
    uint32_t id;
    uint32_t status;
    uint32_t configured_threads;
    uint32_t flags;
    uint64_t total_size;
    uint64_t speed_limit_bps;
    wchar_t  url[ANT_MAX_URL];
    wchar_t  save_dir[MAX_PATH];
    wchar_t  filename[MAX_PATH];
} AntTaskDbEntryV1;

typedef struct {
    uint32_t id;
    uint32_t status;
    uint32_t configured_threads;
    uint32_t flags; /* bit 0: supports_range, bit 1: custom_filename, bit 2: audio_only, bit 3: is_live */
    uint64_t total_size;
    uint64_t speed_limit_bps;
    wchar_t  url[ANT_MAX_URL];
    wchar_t  save_dir[MAX_PATH];
    wchar_t  filename[MAX_PATH];
    uint32_t protocol;
    uint32_t playlist_item;
    uint32_t record_max_secs;
    wchar_t  format_selector[128];
    wchar_t  hls_variant_url[ANT_MAX_URL];
    wchar_t  hls_audio_url[ANT_MAX_URL];
} AntTaskDbEntryV2;
#pragma pack(pop)

bool ant_storage_ensure_dir(const wchar_t *dir_path) {
    if (!dir_path || !dir_path[0]) return false;
    int res = SHCreateDirectoryExW(NULL, dir_path, NULL);
    return (res == ERROR_SUCCESS || res == ERROR_ALREADY_EXISTS || res == ERROR_FILE_EXISTS);
}

bool ant_storage_preallocate(const wchar_t *part_path, uint64_t size, wchar_t *err_buf, size_t err_cap) {
    wchar_t dir[MAX_PATH];
    ant_wstrcpy(dir, MAX_PATH, part_path);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash) {
        *slash = L'\0';
        ant_storage_ensure_dir(dir);
    }

    HANDLE h = CreateFileW(part_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (err_buf) swprintf(err_buf, err_cap, ant_tr(STR_STOR_ERR_CREATE_TEMP), GetLastError());
        return false;
    }

    if (size > 0) {
        LARGE_INTEGER li;
        li.QuadPart = (LONGLONG)size;
        if (!SetFilePointerEx(h, li, NULL, FILE_BEGIN) || !SetEndOfFile(h)) {
            DWORD err = GetLastError();
            CloseHandle(h);
            DeleteFileW(part_path);
            if (err_buf) swprintf(err_buf, err_cap, ant_tr(STR_STOR_ERR_PREALLOC), err);
            return false;
        }
    }

    CloseHandle(h);
    return true;
}

bool ant_storage_check_part_valid(const AntTask *task) {
    if (!task) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(task->part_path, GetFileExInfoStandard, &fad)) {
        return false;
    }
    if (task->total_size == 0) return true;
    uint64_t fsize = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    return fsize == task->total_size;
}

bool ant_storage_save_meta(AntTask *task) {
    if (!task) return false;

    AntMetaHeader *hdr = (AntMetaHeader *)calloc(1, sizeof(AntMetaHeader));
    if (!hdr) return false;
    AntMetaSegment segs[ANT_MAX_SEGMENTS];
    int seg_count = 0;
    wchar_t meta_path[MAX_PATH];

    EnterCriticalSection(&task->lock);
    hdr->magic = ANT_META_MAGIC;
    hdr->version = ANT_META_VERSION;
    hdr->crc32 = 0;
    hdr->total_size = task->total_size;
    hdr->created_time = task->created_time;
    hdr->thread_count = (uint32_t)task->configured_threads;
    seg_count = task->segment_count;
    if (seg_count > ANT_MAX_SEGMENTS) seg_count = ANT_MAX_SEGMENTS;
    hdr->segment_count = (uint32_t)seg_count;
    hdr->flags = (task->supports_range ? 1U : 0U) | (task->custom_filename ? 2U : 0U);
    hdr->status = (uint32_t)task->status;
    hdr->speed_limit_bps = task->speed_limit_bps;
    ant_wstrcpy(hdr->url, ANT_MAX_URL, task->url);
    ant_wstrcpy(hdr->final_url, ANT_MAX_URL, task->final_url);
    ant_wstrcpy(hdr->save_dir, MAX_PATH, task->save_dir);
    ant_wstrcpy(hdr->filename, MAX_PATH, task->filename);
    ant_strcpy(hdr->etag, sizeof(hdr->etag), task->etag);
    ant_strcpy(hdr->last_modified, sizeof(hdr->last_modified), task->last_modified);

    for (int i = 0; i < seg_count; i++) {
        segs[i].id = task->segments[i].id;
        segs[i].start_offset = task->segments[i].start_offset;
        segs[i].current_offset = task->segments[i].current_offset;
        segs[i].end_offset = task->segments[i].end_offset;
        segs[i].state = (uint32_t)task->segments[i].state;
        segs[i].owner_thread = task->segments[i].owner_thread;
    }
    ant_wstrcpy(meta_path, MAX_PATH, task->meta_path);
    LeaveCriticalSection(&task->lock);

    /* Calculate CRC32 over header (with crc32=0) + segment records */
    uint32_t crc = ant_crc32_update(0, hdr, sizeof(AntMetaHeader));
    if (seg_count > 0) {
        crc = ant_crc32_update(crc, segs, sizeof(AntMetaSegment) * (size_t)seg_count);
    }
    hdr->crc32 = crc;

    wchar_t tmp_path[MAX_PATH + 16];
    swprintf(tmp_path, MAX_PATH + 16, L"%ls.tmp", meta_path);

    HANDLE h = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        free(hdr);
        return false;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(h, hdr, (DWORD)sizeof(AntMetaHeader), &written, NULL) &&
              written == sizeof(AntMetaHeader);
    if (ok && seg_count > 0) {
        DWORD seg_bytes = (DWORD)(sizeof(AntMetaSegment) * (size_t)seg_count);
        ok = WriteFile(h, segs, seg_bytes, &written, NULL) && written == seg_bytes;
    }
    if (ok) {
        FlushFileBuffers(h);
    }
    CloseHandle(h);
    free(hdr);

    if (!ok) {
        DeleteFileW(tmp_path);
        return false;
    }
    return MoveFileExW(tmp_path, meta_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool ant_storage_load_meta(const wchar_t *meta_path, AntTask *task) {
    if (!meta_path || !task) return false;

    HANDLE h = CreateFileW(meta_path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    AntMetaHeader *hdr = (AntMetaHeader *)calloc(1, sizeof(AntMetaHeader));
    if (!hdr) {
        CloseHandle(h);
        return false;
    }

    DWORD bytes_read = 0;
    BOOL ok = ReadFile(h, hdr, (DWORD)sizeof(AntMetaHeader), &bytes_read, NULL) &&
              bytes_read == sizeof(AntMetaHeader);
    if (!ok || hdr->magic != ANT_META_MAGIC || hdr->version != ANT_META_VERSION ||
        hdr->segment_count > ANT_MAX_SEGMENTS) {
        CloseHandle(h);
        free(hdr);
        return false;
    }

    AntMetaSegment segs[ANT_MAX_SEGMENTS];
    if (hdr->segment_count > 0) {
        DWORD seg_bytes = (DWORD)(sizeof(AntMetaSegment) * (size_t)hdr->segment_count);
        ok = ReadFile(h, segs, seg_bytes, &bytes_read, NULL) && bytes_read == seg_bytes;
        if (!ok) {
            CloseHandle(h);
            free(hdr);
            return false;
        }
    }
    CloseHandle(h);

    /* Verify CRC32 */
    uint32_t expected_crc = hdr->crc32;
    hdr->crc32 = 0;
    uint32_t actual_crc = ant_crc32_update(0, hdr, sizeof(AntMetaHeader));
    if (hdr->segment_count > 0) {
        actual_crc = ant_crc32_update(actual_crc, segs, sizeof(AntMetaSegment) * (size_t)hdr->segment_count);
    }
    if (actual_crc != expected_crc) {
        free(hdr);
        return false;
    }

    EnterCriticalSection(&task->lock);
    task->total_size = hdr->total_size;
    task->created_time = hdr->created_time;
    task->configured_threads = (int)hdr->thread_count;
    if (task->configured_threads < 1) task->configured_threads = 1;
    if (task->configured_threads > ANT_MAX_THREADS) task->configured_threads = ANT_MAX_THREADS;
    task->supports_range = (hdr->flags & 1U) != 0;
    task->custom_filename = (hdr->flags & 2U) != 0;
    task->speed_limit_bps = hdr->speed_limit_bps;
    ant_wstrcpy(task->url, ANT_MAX_URL, hdr->url);
    ant_wstrcpy(task->final_url, ANT_MAX_URL, hdr->final_url);
    ant_wstrcpy(task->save_dir, MAX_PATH, hdr->save_dir);
    ant_wstrcpy(task->filename, MAX_PATH, hdr->filename);
    ant_strcpy(task->etag, sizeof(task->etag), hdr->etag);
    ant_strcpy(task->last_modified, sizeof(task->last_modified), hdr->last_modified);
    ant_task_rebuild_paths(task);

    task->segment_count = (int)hdr->segment_count;
    for (int i = 0; i < task->segment_count; i++) {
        task->segments[i].id = segs[i].id;
        task->segments[i].start_offset = segs[i].start_offset;
        task->segments[i].current_offset = segs[i].current_offset;
        task->segments[i].end_offset = segs[i].end_offset;
        /* Reset ACTIVE/ERROR segments back to PENDING so they cleanly resume */
        if (segs[i].state == SEG_DONE ||
            (segs[i].end_offset != UINT64_MAX && segs[i].current_offset > segs[i].end_offset)) {
            task->segments[i].state = SEG_DONE;
        } else {
            task->segments[i].state = SEG_PENDING;
        }
        task->segments[i].owner_thread = segs[i].owner_thread;
    }
    task->probed = (task->segment_count > 0);
    LeaveCriticalSection(&task->lock);

    free(hdr);
    return true;
}

bool ant_storage_finalize(AntTask *task, wchar_t *err_buf, size_t err_cap) {
    if (!task) return false;
    if (!MoveFileExW(task->part_path, task->full_path, MOVEFILE_REPLACE_EXISTING)) {
        if (err_buf) {
            swprintf(err_buf, err_cap, ant_tr(STR_STOR_ERR_RENAME), GetLastError());
        }
        return false;
    }
    DeleteFileW(task->meta_path);
    wchar_t tmp_path[MAX_PATH + 16];
    swprintf(tmp_path, MAX_PATH + 16, L"%ls.tmp", task->meta_path);
    DeleteFileW(tmp_path);
    return true;
}

static void migrate_legacy_data_if_needed(const wchar_t *base, const wchar_t *new_dir) {
    static volatile LONG migrated = 0;
    if (InterlockedCompareExchange(&migrated, 1, 0) != 0) return;

    static const wchar_t *const legacy_dirs[] = { L"NetAntX", L"AntDownloadManager" };
    static const wchar_t *const files[2] = { L"settings.ini", L"tasks.dat" };

    for (int d = 0; d < (int)(sizeof(legacy_dirs) / sizeof(legacy_dirs[0])); d++) {
        if (_wcsicmp(legacy_dirs[d], ANT_BRAND_DATA_DIR) == 0) continue;
        wchar_t old_dir[MAX_PATH] = {0};
        swprintf(old_dir, MAX_PATH, L"%ls\\%ls", base, legacy_dirs[d]);
        DWORD attr = GetFileAttributesW(old_dir);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) continue;

        for (int i = 0; i < 2; i++) {
            wchar_t src[MAX_PATH] = {0};
            wchar_t dst[MAX_PATH] = {0};
            swprintf(src, MAX_PATH, L"%ls\\%ls", old_dir, files[i]);
            swprintf(dst, MAX_PATH, L"%ls\\%ls", new_dir, files[i]);
            if (GetFileAttributesW(src) != INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesW(dst) == INVALID_FILE_ATTRIBUTES) {
                CopyFileW(src, dst, TRUE);
            }
        }
    }
}

void ant_storage_get_app_data_dir(wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    wchar_t env_dir[MAX_PATH] = {0};
    DWORD env_len = GetEnvironmentVariableW(L"ANTGET_DATA_DIR", env_dir, MAX_PATH);
    if (env_len > 0 && env_len < MAX_PATH && env_dir[0] != L'\0') {
        ant_wstrcpy(out, cap, env_dir);
        ant_storage_ensure_dir(out);
        return;
    }

    wchar_t base[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base))) {
        swprintf(out, cap, L"%ls\\%ls", base, ANT_BRAND_DATA_DIR);
        ant_storage_ensure_dir(out);
        migrate_legacy_data_if_needed(base, out);
    } else {
        GetCurrentDirectoryW((DWORD)cap, out);
        ant_storage_ensure_dir(out);
    }
}

void ant_storage_get_default_download_dir(wchar_t *out, size_t cap) {
    wchar_t profile[MAX_PATH] = {0};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROFILE, NULL, 0, profile))) {
        swprintf(out, cap, L"%ls\\Downloads", profile);
        if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) {
            return;
        }
    }
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, profile))) {
        swprintf(out, cap, L"%ls\\AntDownloads", profile);
        ant_storage_ensure_dir(out);
        return;
    }
    GetCurrentDirectoryW((DWORD)cap, out);
}

bool ant_storage_save_task_list(AntTask **tasks, int count) {
    wchar_t dir[MAX_PATH];
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    wchar_t db_path[MAX_PATH];
    wchar_t tmp_path[MAX_PATH];
    swprintf(db_path, MAX_PATH, L"%ls\\tasks.dat", dir);
    swprintf(tmp_path, MAX_PATH, L"%ls\\tasks.dat.tmp", dir);

    HANDLE h = CreateFileW(tmp_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;

    uint32_t max_id = 0;
    for (int i = 0; i < count; i++) {
        if (tasks[i] && tasks[i]->id > max_id) max_id = tasks[i]->id;
    }

    AntTaskDbHeader hdr;
    hdr.magic = ANT_DB_MAGIC;
    hdr.version = ANT_DB_VERSION;
    hdr.count = (uint32_t)count;
    hdr.next_id = max_id + 1;

    DWORD written = 0;
    BOOL ok = WriteFile(h, &hdr, sizeof(hdr), &written, NULL) && written == sizeof(hdr);

    AntTaskDbEntryV2 *entry = (AntTaskDbEntryV2 *)calloc(1, sizeof(AntTaskDbEntryV2));
    if (!entry) {
        CloseHandle(h);
        DeleteFileW(tmp_path);
        return false;
    }

    for (int i = 0; ok && i < count; i++) {
        AntTask *t = tasks[i];
        if (!t) continue;
        memset(entry, 0, sizeof(*entry));
        EnterCriticalSection(&t->lock);
        entry->id = t->id;
        /* Persist active downloading/recording tasks as PAUSED so user can resume cleanly */
        entry->status = (t->status == TASK_DOWNLOADING || t->status == TASK_PROBING ||
                         t->status == TASK_PAUSING || t->status == TASK_RECORDING)
                        ? TASK_PAUSED : t->status;
        entry->configured_threads = (uint32_t)t->configured_threads;
        entry->flags = (t->supports_range ? 1U : 0U) |
                       (t->custom_filename ? 2U : 0U) |
                       (t->audio_only ? 4U : 0U) |
                       (t->is_live ? 8U : 0U);
        entry->total_size = t->total_size;
        entry->speed_limit_bps = t->speed_limit_bps;
        ant_wstrcpy(entry->url, ANT_MAX_URL, t->url);
        ant_wstrcpy(entry->save_dir, MAX_PATH, t->save_dir);
        ant_wstrcpy(entry->filename, MAX_PATH, t->filename);
        entry->protocol = (uint32_t)t->protocol;
        entry->playlist_item = t->playlist_item;
        entry->record_max_secs = t->record_max_secs;
        ant_wstrcpy(entry->format_selector, 128, t->format_selector);
        ant_wstrcpy(entry->hls_variant_url, ANT_MAX_URL, t->hls_variant_url);
        ant_wstrcpy(entry->hls_audio_url, ANT_MAX_URL, t->hls_audio_url);
        LeaveCriticalSection(&t->lock);

        ok = WriteFile(h, entry, sizeof(*entry), &written, NULL) && written == sizeof(*entry);
    }

    free(entry);
    if (ok) FlushFileBuffers(h);
    CloseHandle(h);

    if (!ok) {
        DeleteFileW(tmp_path);
        return false;
    }
    return MoveFileExW(tmp_path, db_path, MOVEFILE_REPLACE_EXISTING) != 0;
}

int ant_storage_load_task_list(AntTask **out_tasks, int max_tasks, HWND notify_hwnd, uint32_t *out_next_id) {
    if (out_next_id) *out_next_id = 1;
    wchar_t dir[MAX_PATH];
    ant_storage_get_app_data_dir(dir, MAX_PATH);
    wchar_t db_path[MAX_PATH];
    swprintf(db_path, MAX_PATH, L"%ls\\tasks.dat", dir);

    HANDLE h = CreateFileW(db_path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;

    AntTaskDbHeader hdr;
    DWORD read = 0;
    if (!ReadFile(h, &hdr, sizeof(hdr), &read, NULL) || read != sizeof(hdr) ||
        hdr.magic != ANT_DB_MAGIC || (hdr.version != 1U && hdr.version != ANT_DB_VERSION)) {
        CloseHandle(h);
        return 0;
    }
    if (out_next_id && hdr.next_id > 0) *out_next_id = hdr.next_id;

    int loaded = 0;
    if (hdr.version == 1U) {
        AntTaskDbEntryV1 *entry = (AntTaskDbEntryV1 *)calloc(1, sizeof(AntTaskDbEntryV1));
        if (entry) {
            for (uint32_t i = 0; i < hdr.count && loaded < max_tasks; i++) {
                if (!ReadFile(h, entry, sizeof(*entry), &read, NULL) || read != sizeof(*entry)) break;
                AntTask *t = ant_task_create(entry->id, entry->url, entry->save_dir, entry->filename,
                                             (int)entry->configured_threads, entry->speed_limit_bps,
                                             notify_hwnd);
                if (!t) continue;
                t->total_size = entry->total_size;
                t->supports_range = (entry->flags & 1U) != 0;
                t->custom_filename = (entry->flags & 2U) != 0;
                t->status = (AntTaskStatus)entry->status;
                if (t->status != TASK_COMPLETED && ant_storage_load_meta(t->meta_path, t)) {
                    ant_log_add(&t->log, -1, ANT_LOG_INFO, ant_tr(STR_STOR_LOG_META_RESTORED), t->segment_count);
                }
                out_tasks[loaded++] = t;
            }
            free(entry);
        }
    } else {
        AntTaskDbEntryV2 *entry = (AntTaskDbEntryV2 *)calloc(1, sizeof(AntTaskDbEntryV2));
        if (entry) {
            for (uint32_t i = 0; i < hdr.count && loaded < max_tasks; i++) {
                if (!ReadFile(h, entry, sizeof(*entry), &read, NULL) || read != sizeof(*entry)) break;
                AntTask *t = ant_task_create(entry->id, entry->url, entry->save_dir, entry->filename,
                                             (int)entry->configured_threads, entry->speed_limit_bps,
                                             notify_hwnd);
                if (!t) continue;
                t->total_size = entry->total_size;
                t->supports_range = (entry->flags & 1U) != 0;
                t->custom_filename = (entry->flags & 2U) != 0;
                t->audio_only = (entry->flags & 4U) != 0;
                t->is_live = (entry->flags & 8U) != 0;
                if (entry->protocol != ANT_PROTO_UNKNOWN) t->protocol = (AntProtocolId)entry->protocol;
                t->playlist_item = entry->playlist_item;
                t->record_max_secs = entry->record_max_secs;
                ant_wstrcpy(t->format_selector, 128, entry->format_selector);
                ant_wstrcpy(t->hls_variant_url, ANT_MAX_URL, entry->hls_variant_url);
                ant_wstrcpy(t->hls_audio_url, ANT_MAX_URL, entry->hls_audio_url);
                t->status = (AntTaskStatus)entry->status;
                if (t->status != TASK_COMPLETED && ant_storage_load_meta(t->meta_path, t)) {
                    ant_log_add(&t->log, -1, ANT_LOG_INFO, ant_tr(STR_STOR_LOG_META_RESTORED), t->segment_count);
                }
                out_tasks[loaded++] = t;
            }
            free(entry);
        }
    }

    CloseHandle(h);
    return loaded;
}
