#include "common.h"
#include "util/crc32.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include "core/task.h"
#include "core/storage.h"
#include "core/engine.h"

static int g_pass = 0;
static int g_fail = 0;

#define ASSERT_TRUE(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("[FAIL] %s (line %d)\n", msg, __LINE__); } \
} while (0)

static void test_crc32(void) {
    const char *s = "123456789";
    uint32_t c = ant_crc32(s, strlen(s));
    ASSERT_TRUE(c == 0xCBF43926U, "CRC32 standard check vector");
}

static void test_url_parser(void) {
    ASSERT_TRUE(ant_is_http_url(L"https://example.com/a.zip"), "valid https url");
    ASSERT_TRUE(ant_is_http_url(L"http://127.0.0.1:8080/file.bin"), "valid http url");
    ASSERT_TRUE(!ant_is_http_url(L"ftp://example.com/a.zip"), "reject ftp url");

    AntParsedUrl p;
    ASSERT_TRUE(ant_parse_url(L"https://cdn.example.com:8443/dir/test.iso?token=1", &p), "parse url");
    ASSERT_TRUE(p.is_https && p.port == 8443, "https and port 8443");
    ASSERT_TRUE(wcscmp(p.host, L"cdn.example.com") == 0, "host match");
    ASSERT_TRUE(wcscmp(p.path, L"/dir/test.iso?token=1") == 0, "path+query match");

    wchar_t fn[MAX_PATH];
    ant_extract_filename_from_url(L"https://example.com/dl/%E6%B5%8B%E8%AF%95%E6%96%87%E4%BB%B6.zip?x=1", fn, MAX_PATH);
    ASSERT_TRUE(wcscmp(fn, L"测试文件.zip") == 0, "UTF-8 URL-decoded filename");

    wchar_t cd_fn[MAX_PATH];
    ASSERT_TRUE(ant_parse_content_disposition(L"attachment; filename=\"archive.tar.gz\"", cd_fn, MAX_PATH), "Content-Disposition filename");
    ASSERT_TRUE(wcscmp(cd_fn, L"archive.tar.gz") == 0, "Content-Disposition parsed value");

    ASSERT_TRUE(ant_parse_content_disposition(L"attachment; filename*=UTF-8''%E8%9A%82%E8%9A%81.bin", cd_fn, MAX_PATH), "RFC 5987 filename*");
    ASSERT_TRUE(wcscmp(cd_fn, L"蚂蚁.bin") == 0, "RFC 5987 UTF-8 filename");

    /* Clipboard URL extraction & downloadable file detection */
    wchar_t clip[ANT_MAX_URL];
    ASSERT_TRUE(ant_extract_clipboard_url(L"  https://cdn.example.com/files/app-v1.3.exe \r\n", clip, ANT_MAX_URL),
                "extract trimmed single-line URL");
    ASSERT_TRUE(wcscmp(clip, L"https://cdn.example.com/files/app-v1.3.exe") == 0, "trimmed URL exact value");
    ASSERT_TRUE(!ant_extract_clipboard_url(L"https://example.com/a.zip\r\nsecond line text", clip, ANT_MAX_URL),
                "reject multi-line clipboard block");
    ASSERT_TRUE(!ant_extract_clipboard_url(L"https://example.com/a b.zip", clip, ANT_MAX_URL),
                "reject URL with embedded space");
    ASSERT_TRUE(ant_extract_clipboard_url(L"http://localhost:8080/test.bin", clip, ANT_MAX_URL),
                "accept localhost URL");

    ASSERT_TRUE(ant_is_downloadable_url(L"https://github.com/org/repo/releases/download/v1.0/AntSetup.exe", ANT_DEFAULT_MONITOR_EXTS),
                "detect .exe release link");
    ASSERT_TRUE(ant_is_downloadable_url(L"https://cdn.example.com/pkg/archive.tar.gz?token=xyz", ANT_DEFAULT_MONITOR_EXTS),
                "detect .tar.gz link with query");
    ASSERT_TRUE(ant_is_downloadable_url(L"https://oss.example.com/dl?filename=report.pdf&sig=1", ANT_DEFAULT_MONITOR_EXTS),
                "detect filename= query download link");
    ASSERT_TRUE(ant_is_downloadable_url(L"https://s3.example.com/obj?response-content-disposition=attachment%3B%20filename%3Dbackup.7z", ANT_DEFAULT_MONITOR_EXTS),
                "detect S3 response-content-disposition download link");
    ASSERT_TRUE(!ant_is_downloadable_url(L"https://github.com/org/repo", ANT_DEFAULT_MONITOR_EXTS),
                "reject regular webpage URL");
    ASSERT_TRUE(!ant_is_downloadable_url(L"https://example.com/index.html", ANT_DEFAULT_MONITOR_EXTS),
                "reject .html page URL");
    ASSERT_TRUE(ant_is_downloadable_url(L"https://example.com/custom.myext", L".myext; zip"),
                "match custom extension list with leading dot");
    ASSERT_TRUE(ant_is_downloadable_url(L"https://example.com/anyfile.dat", L""),
                "empty ext list allows non-webpage files");
    ASSERT_TRUE(!ant_is_downloadable_url(L"https://example.com/page.php", L""),
                "empty ext list still rejects .php webpage");
}

static void test_segment_init_and_steal(void) {
    AntTask *t = ant_task_create(1, L"http://127.0.0.1/big.bin", L".", L"big.bin", 4, 0, NULL);
    ASSERT_TRUE(t != NULL, "task create");
    t->total_size = 4ULL * 1024ULL * 1024ULL; /* 4 MB */
    t->supports_range = true;

    ant_engine_init_segments(t);
    ASSERT_TRUE(t->segment_count == 4, "4 initial segments");
    ASSERT_TRUE(t->segments[0].start_offset == 0 && t->segments[0].end_offset == 1048575, "seg 0 range");
    ASSERT_TRUE(t->segments[3].end_offset == t->total_size - 1, "seg 3 ends at total_size - 1");

    /* Claim all 4 segments */
    bool stolen = false;
    for (int i = 0; i < 4; i++) {
        int s = ant_engine_acquire_segment_locked(t, i, &stolen);
        ASSERT_TRUE(s == i && !stolen, "claim initial pending segment");
    }

    /* Simulate thread 0 finishing seg 0, while seg 1 still has 1 MB remaining -> should steal half of seg 1! */
    t->segments[0].current_offset = t->segments[0].end_offset + 1;
    t->segments[0].state = SEG_DONE;

    int new_seg = ant_engine_acquire_segment_locked(t, 0, &stolen);
    ASSERT_TRUE(new_seg == 4 && stolen, "dynamic work stealing creates segment #5");
    ASSERT_TRUE(t->segment_count == 5, "segment_count incremented to 5");
    ASSERT_TRUE(t->segments[1].end_offset + 1 == t->segments[4].start_offset, "split boundary contiguous");
    ASSERT_TRUE(t->segments[4].end_offset == 2ULL * 1024ULL * 1024ULL - 1, "stolen tail covers original end");

    ant_task_destroy(t);
}

static void test_meta_roundtrip(void) {
    wchar_t tmp_dir[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp_dir);

    AntTask *t = ant_task_create(99, L"http://127.0.0.1:9000/sample.bin", tmp_dir, L"ant_unit_test.bin", 6, 0, NULL);
    t->total_size = 6ULL * 1024ULL * 1024ULL;
    t->supports_range = true;
    ant_strcpy(t->etag, sizeof(t->etag), "\"v1-etag-test\"");
    ant_engine_init_segments(t);
    t->segments[0].current_offset = 500000;
    t->segments[0].state = SEG_ACTIVE;
    t->segments[1].current_offset = t->segments[1].end_offset + 1;
    t->segments[1].state = SEG_DONE;

    ASSERT_TRUE(ant_storage_save_meta(t), "save .antmeta atomically");

    AntTask *t2 = ant_task_create(100, L"http://placeholder", tmp_dir, L"ant_unit_test.bin", 2, 0, NULL);
    ASSERT_TRUE(ant_storage_load_meta(t->meta_path, t2), "load .antmeta with CRC32 verification");
    ASSERT_TRUE(t2->total_size == t->total_size, "restored total_size");
    ASSERT_TRUE(t2->segment_count == 6, "restored segment_count");
    ASSERT_TRUE(t2->segments[0].current_offset == 500000 && t2->segments[0].state == SEG_PENDING,
                "active segment resets to PENDING with exact offset");
    ASSERT_TRUE(t2->segments[1].state == SEG_DONE, "completed segment remains DONE");
    ASSERT_TRUE(strcmp(t2->etag, "\"v1-etag-test\"") == 0, "restored ETag");

    DeleteFileW(t->meta_path);
    ant_task_destroy(t);
    ant_task_destroy(t2);
}

static void test_i18n(void) {
    AntLang parsed = ANT_LANG_ZH_CN;
    ASSERT_TRUE(ant_i18n_parse_code(L"en-US", &parsed) && parsed == ANT_LANG_EN_US, "parse en-US");
    ASSERT_TRUE(ant_i18n_parse_code(L"EN", &parsed) && parsed == ANT_LANG_EN_US, "parse EN case-insensitive");
    ASSERT_TRUE(ant_i18n_parse_code(L"zh-CN", &parsed) && parsed == ANT_LANG_ZH_CN, "parse zh-CN");
    ASSERT_TRUE(ant_i18n_parse_code(L"0", &parsed) && parsed == ANT_LANG_ZH_CN, "parse legacy numeric 0");
    ASSERT_TRUE(ant_i18n_parse_code(L"1", &parsed) && parsed == ANT_LANG_EN_US, "parse legacy numeric 1");
    ASSERT_TRUE(!ant_i18n_parse_code(L"fr-FR", &parsed), "reject unsupported language code");
    ASSERT_TRUE(wcscmp(ant_i18n_lang_code(ANT_LANG_ZH_CN), L"zh-CN") == 0, "zh-CN code");
    ASSERT_TRUE(wcscmp(ant_i18n_lang_code(ANT_LANG_EN_US), L"en-US") == 0, "en-US code");

    /* Verify every string ID is populated and non-empty for both Chinese and English */
    bool all_ok = true;
    for (int i = 0; i < (int)STR_COUNT; i++) {
        const wchar_t *zh = ant_tr_lang(ANT_LANG_ZH_CN, (AntStrId)i);
        const wchar_t *en = ant_tr_lang(ANT_LANG_EN_US, (AntStrId)i);
        if (!zh || zh[0] == L'\0' || !en || en[0] == L'\0') {
            all_ok = false;
            printf("[FAIL] Missing translation for AntStrId=%d\n", i);
        }
    }
    ASSERT_TRUE(all_ok, "all string IDs populated in both zh-CN and en-US");

    /* Verify live language switching affects core status helpers */
    ant_i18n_set_lang(ANT_LANG_ZH_CN);
    ASSERT_TRUE(ant_i18n_get_lang() == ANT_LANG_ZH_CN, "switch to zh-CN");
    ASSERT_TRUE(wcscmp(ant_task_status_text(TASK_DOWNLOADING), L"下载中") == 0, "zh-CN task status");
    ASSERT_TRUE(wcscmp(ant_thread_state_text(THR_DONE), L"已完成") == 0, "zh-CN thread state");

    ant_i18n_set_lang(ANT_LANG_EN_US);
    ASSERT_TRUE(ant_i18n_get_lang() == ANT_LANG_EN_US, "switch to en-US");
    ASSERT_TRUE(wcscmp(ant_task_status_text(TASK_DOWNLOADING), L"Downloading") == 0, "en-US task status");
    ASSERT_TRUE(wcscmp(ant_thread_state_text(THR_DONE), L"Completed") == 0, "en-US thread state");
    ASSERT_TRUE(wcscmp(ant_tr(STR_TB_NEW), L"+ New Task") == 0, "en-US toolbar label");

    /* Restore system default */
    ant_i18n_init();
}

static int run_download_cli(const char *url_a, const char *dir_a, int threads, bool do_pause_resume) {
    wchar_t url[ANT_MAX_URL], dir[MAX_PATH];
    ant_utf8_to_wide(url_a, url, ANT_MAX_URL);
    ant_utf8_to_wide(dir_a, dir, MAX_PATH);

    ant_engine_init();
    AntTask *t = ant_task_create(1, url, dir, NULL, threads, 0, NULL);
    if (!t) return 2;

    ant_engine_start_task(t);

    if (do_pause_resume) {
        /* Wait until some bytes are downloaded, pause, verify .antmeta exists, then resume! */
        for (int i = 0; i < 100; i++) {
            Sleep(50);
            AntTaskSnapshot snap;
            ant_task_capture_snapshot(t, &snap);
            if (snap.downloaded_bytes > 200 * 1024 || snap.status == TASK_COMPLETED || snap.status == TASK_ERROR) {
                break;
            }
        }
        if (t->status == TASK_DOWNLOADING) {
            printf("[INFO] Triggering mid-download pause...\n");
            ant_engine_stop_and_wait(t);
            AntTaskSnapshot psnap;
            ant_task_capture_snapshot(t, &psnap);
            printf("[INFO] Paused at %llu / %llu bytes (status=%d, meta exists=%d)\n",
                   (unsigned long long)psnap.downloaded_bytes,
                   (unsigned long long)psnap.total_size,
                   (int)psnap.status,
                   GetFileAttributesW(t->meta_path) != INVALID_FILE_ATTRIBUTES ? 1 : 0);

            /* Simulate cold restart: create fresh task & reload .antmeta */
            wchar_t meta_copy[MAX_PATH];
            ant_wstrcpy(meta_copy, MAX_PATH, t->meta_path);
            ant_task_destroy(t);

            t = ant_task_create(2, url, dir, NULL, threads, 0, NULL);
            if (!ant_storage_load_meta(meta_copy, t)) {
                printf("[FAIL] Could not reload .antmeta after simulated restart!\n");
                ant_task_destroy(t);
                ant_engine_shutdown();
                return 3;
            }
            printf("[INFO] Reloaded .antmeta (%d segments), resuming download...\n", t->segment_count);
            ant_engine_start_task(t);
        }
    }

    /* Wait for completion */
    for (int i = 0; i < 600; i++) {
        Sleep(100);
        if (t->status == TASK_COMPLETED || t->status == TASK_ERROR) {
            break;
        }
    }

    AntTaskSnapshot final_snap;
    ant_task_capture_snapshot(t, &final_snap);
    int rc = (final_snap.status == TASK_COMPLETED) ? 0 : 4;
    printf("[RESULT] status=%d downloaded=%llu total=%llu segments=%d range=%d\n",
           (int)final_snap.status,
           (unsigned long long)final_snap.downloaded_bytes,
           (unsigned long long)final_snap.total_size,
           final_snap.segment_count,
           final_snap.supports_range ? 1 : 0);
    if (rc != 0) {
        wprintf(L"[ERROR] %ls\n", final_snap.error_msg);
    }

    ant_engine_stop_and_wait(t);
    ant_task_destroy(t);
    ant_engine_shutdown();
    return rc;
}

int main(int argc, char **argv) {
    if (argc >= 4 && strcmp(argv[1], "--download") == 0) {
        int threads = (argc >= 5) ? atoi(argv[4]) : 8;
        bool pause_resume = (argc >= 6 && strcmp(argv[5], "--pause-resume") == 0);
        return run_download_cli(argv[2], argv[3], threads, pause_resume);
    }

    test_crc32();
    test_url_parser();
    test_segment_init_and_steal();
    test_meta_roundtrip();
    test_i18n();

    printf("Unit tests finished: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
