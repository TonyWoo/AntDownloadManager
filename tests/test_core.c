#include "common.h"
#include "util/crc32.h"
#include "util/md4.h"
#include "util/sha256.h"
#include "util/ed2k_link.h"
#include "util/url_parser.h"
#include "util/cookie_util.h"
#include "util/media_detect.h"
#include "util/m3u8_parser.h"
#include "util/i18n.h"
#include "util/json.h"
#include "core/protocol.h"
#include "core/proto_ed2k.h"
#include "core/proto_hls.h"
#include "core/proto_ytdlp.h"
#include "core/media_probe.h"
#include "core/sidecar.h"
#include "core/task.h"
#include "core/storage.h"
#include "core/engine.h"
#include "core/task_manager.h"
#include "core/rpc_service.h"
#include "core/ipc_pipe.h"
#include "core/updater.h"
#include "cli/cli_backend.h"
#include "cli/mcp_server.h"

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

    /* UTF-8 truncation must preserve valid multi-byte characters instead of falling back to CP_ACP */
    const char *long_utf8 =
        "ERROR: [youtube] Sign in to confirm you\xE2\x80\x99re not a bot. "
        "\xE6\xB5\x8B\xE8\xAF\x95\xE6\x88\xAA\xE6\x96\xAD";
    wchar_t short_w[48];
    ant_utf8_to_wide(long_utf8, short_w, 48);
    ASSERT_TRUE(wcschr(short_w, L'\x2019') != NULL && wcsstr(short_w, L"you\x2019re") != NULL,
                "truncated UTF-8 preserves U+2019 right single quotation mark without mojibake");
    ASSERT_TRUE(wcslen(short_w) == 47, "truncated UTF-8 fills buffer cleanly and null-terminates");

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

static void test_cmdline_parser(void) {
    AntCmdLineOptions opt;

    /* Empty command line */
    const wchar_t *argv0[] = { L"AntGet.exe" };
    ant_parse_cmdline_args(1, argv0, &opt);
    ASSERT_TRUE(!opt.has_url && !opt.start_minimized, "empty cmdline has no url and not minimized");

    /* Minimized flags (case-insensitive) */
    const wchar_t *argv_min1[] = { L"AntGet.exe", L"--minimized" };
    ant_parse_cmdline_args(2, argv_min1, &opt);
    ASSERT_TRUE(!opt.has_url && opt.start_minimized, "--minimized sets start_minimized");

    const wchar_t *argv_min2[] = { L"AntGet.exe", L"/MINIMIZED" };
    ant_parse_cmdline_args(2, argv_min2, &opt);
    ASSERT_TRUE(opt.start_minimized, "/MINIMIZED sets start_minimized");

    const wchar_t *argv_min3[] = { L"AntGet.exe", L"-m" };
    ant_parse_cmdline_args(2, argv_min3, &opt);
    ASSERT_TRUE(opt.start_minimized, "-m sets start_minimized");

    /* HTTP/HTTPS URL with surrounding quotes/whitespace */
    const wchar_t *argv_http[] = { L"AntGet.exe", L"  \"https://cdn.example.com/release/AntGet.exe\"  " };
    ant_parse_cmdline_args(2, argv_http, &opt);
    ASSERT_TRUE(opt.has_url && wcscmp(opt.url, L"https://cdn.example.com/release/AntGet.exe") == 0,
                "quoted https cmdline URL normalized");

    /* Standard eD2k link */
    const wchar_t *ed2k_std = L"ed2k://|file|demo.iso|1048576|31D6CFE0D16AE931B73C59D7E0C089C0|/";
    const wchar_t *argv_ed2k[] = { L"AntGet.exe", ed2k_std };
    ant_parse_cmdline_args(2, argv_ed2k, &opt);
    ASSERT_TRUE(opt.has_url && wcscmp(opt.url, ed2k_std) == 0, "standard ed2k cmdline URL accepted");

    /* Browser percent-encoded %7C pipes and extra trailing slash in eD2k protocol handoff */
    const wchar_t *ed2k_enc = L"ed2k://%7Cfile%7Cdemo.iso%7C1048576%7C31D6CFE0D16AE931B73C59D7E0C089C0%7C//";
    const wchar_t *argv_enc[] = { L"AntGet.exe", L"--minimized", ed2k_enc };
    ant_parse_cmdline_args(3, argv_enc, &opt);
    ASSERT_TRUE(opt.start_minimized && opt.has_url && wcscmp(opt.url, ed2k_std) == 0,
                "browser %7C-encoded ed2k URL normalized alongside --minimized");

    /* Unsupported/malformed arguments ignored */
    const wchar_t *argv_bad[] = { L"AntGet.exe", L"ftp://example.com/a.zip", L"http://", L"not-a-url" };
    ant_parse_cmdline_args(4, argv_bad, &opt);
    ASSERT_TRUE(!opt.has_url && !opt.start_minimized, "unsupported/malformed cmdline args ignored");

    /* CLI auto-launch headless flags */
    const wchar_t *argv_tray[] = { L"AntGet.exe", L"--tray" };
    ant_parse_cmdline_args(2, argv_tray, &opt);
    ASSERT_TRUE(!opt.has_url && opt.start_minimized, "--tray sets start_minimized");

    const wchar_t *argv_bg[] = { L"AntGet.exe", L"--background" };
    ant_parse_cmdline_args(2, argv_bg, &opt);
    ASSERT_TRUE(!opt.has_url && opt.start_minimized, "--background sets start_minimized");

    /* thunder://, flashget://, and qqdl:// base64 link decoding */
    const wchar_t *th_http = L"thunder://QUFodHRwczovL2V4YW1wbGUuY29tL2FyY2hpdmUuemlwWlo=";
    const wchar_t *th_ed2k = L"thunder://QUFlZDJrOi8vfGZpbGV8dWJ1bnR1Lmlzb3wxMDQ4NTc2fDAxMjM0NTY3ODlBQkNERUYwMTIzNDU2Nzg5QUJDREVGfC9aWg==";
    const wchar_t *fg_http = L"flashget://W0ZMQVNIR0VUXWh0dHBzOi8vY2RuLmV4YW1wbGUuY29tL2FwcC5leGVbRkxBU0hHRVRd&12345";
    const wchar_t *qq_http = L"qqdl://aHR0cHM6Ly9jZG4uZXhhbXBsZS5jb20vZGF0YS43eg==";
    const wchar_t *th_ftp  = L"thunder://QUFmdHA6Ly9leGFtcGxlLmNvbS9hLnppcFpa";

    wchar_t dec[ANT_MAX_URL];
    ASSERT_TRUE(ant_decode_download_url(th_http, dec, ANT_MAX_URL) &&
                wcscmp(dec, L"https://example.com/archive.zip") == 0,
                "decode thunder:// https link");
    ASSERT_TRUE(ant_decode_download_url(th_ed2k, dec, ANT_MAX_URL) &&
                wcscmp(dec, L"ed2k://|file|ubuntu.iso|1048576|0123456789ABCDEF0123456789ABCDEF|/") == 0,
                "decode thunder:// ed2k link");
    ASSERT_TRUE(ant_decode_download_url(fg_http, dec, ANT_MAX_URL) &&
                wcscmp(dec, L"https://cdn.example.com/app.exe") == 0,
                "decode flashget:// link with &uid");
    ASSERT_TRUE(ant_decode_download_url(qq_http, dec, ANT_MAX_URL) &&
                wcscmp(dec, L"https://cdn.example.com/data.7z") == 0,
                "decode qqdl:// link");
    ASSERT_TRUE(!ant_decode_download_url(th_ftp, dec, ANT_MAX_URL),
                "reject thunder:// wrapping unsupported ftp:// scheme");
    ASSERT_TRUE(!ant_decode_download_url(L"thunder://!!!invalid!!!", dec, ANT_MAX_URL),
                "reject invalid base64 thunder://");

    ASSERT_TRUE(ant_is_supported_url(th_http), "thunder:// accepted as supported URL");
    ASSERT_TRUE(ant_is_downloadable_url(th_http, L"zip,exe"), "thunder:// zip matched by downloadable filter");
    wchar_t clip[ANT_MAX_URL];
    ASSERT_TRUE(ant_extract_clipboard_url(th_http, clip, ANT_MAX_URL) &&
                wcscmp(clip, L"https://example.com/archive.zip") == 0,
                "clipboard extracts & decodes thunder://");
    wchar_t fn[MAX_PATH];
    ant_extract_filename_from_url(th_http, fn, MAX_PATH);
    ASSERT_TRUE(wcscmp(fn, L"archive.zip") == 0, "extract filename from thunder://");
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

static bool mock_bt_can_handle(const wchar_t *uri) {
    return uri && _wcsnicmp(uri, L"magnet:?", 8) == 0;
}

static bool mock_bt_extract_info(const wchar_t *uri, AntUriInfo *out_info) {
    if (!mock_bt_can_handle(uri) || !out_info) return false;
    memset(out_info, 0, sizeof(*out_info));
    out_info->protocol = ANT_PROTO_BT;
    ant_wstrcpy(out_info->filename, MAX_PATH, L"magnet_payload.bin");
    return true;
}

static void test_md4_and_ed2k_hash(void) {
    uint8_t digest[16];
    wchar_t hex[33];

    /* RFC 1320 standard MD4 test vectors */
    ant_md4_compute("", 0, digest);
    ant_hex_encode(digest, 16, hex, 33);
    ASSERT_TRUE(wcscmp(hex, L"31D6CFE0D16AE931B73C59D7E0C089C0") == 0, "MD4 empty string vector");

    ant_md4_compute("a", 1, digest);
    ant_hex_encode(digest, 16, hex, 33);
    ASSERT_TRUE(wcscmp(hex, L"BDE52CB31DE33E46245E05FBDBD6FB24") == 0, "MD4 'a' vector");

    ant_md4_compute("abc", 3, digest);
    ant_hex_encode(digest, 16, hex, 33);
    ASSERT_TRUE(wcscmp(hex, L"A448017AAF21D8525FC10AE87AA6729D") == 0, "MD4 'abc' vector");

    ant_md4_compute("message digest", 14, digest);
    ant_hex_encode(digest, 16, hex, 33);
    ASSERT_TRUE(wcscmp(hex, L"D9130A8164549FE818874806E1C7014B") == 0, "MD4 'message digest' vector");

    ant_md4_compute("abcdefghijklmnopqrstuvwxyz", 26, digest);
    ant_hex_encode(digest, 16, hex, 33);
    ASSERT_TRUE(wcscmp(hex, L"D79E1C308AA5BBCDEEA8ED63DF412DA9") == 0, "MD4 a-z vector");

    uint8_t decoded[16];
    ASSERT_TRUE(ant_hex_decode(L"d79e1c308aa5bbcdeea8ed63df412da9", decoded, 16), "hex decode lowercase");
    ASSERT_TRUE(memcmp(decoded, digest, 16) == 0, "hex decode matches MD4 digest");
    ASSERT_TRUE(!ant_hex_decode(L"ZZZZ", decoded, 16), "hex decode rejects invalid length/chars");

    /* eD2k file hash round-trip on temp file */
    wchar_t tmp_dir[MAX_PATH], tmp_file[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp_dir);
    swprintf(tmp_file, MAX_PATH, L"%ls\\antget_md4_test.bin", tmp_dir);
    HANDLE hf = CreateFileW(tmp_file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    ASSERT_TRUE(hf != INVALID_HANDLE_VALUE, "create temp file for eD2k MD4");
    if (hf != INVALID_HANDLE_VALUE) {
        const char *payload = "message digest";
        DWORD wr = 0;
        WriteFile(hf, payload, 14, &wr, NULL);
        CloseHandle(hf);

        uint8_t fhash[16];
        ASSERT_TRUE(ant_ed2k_compute_file_hash(tmp_file, fhash), "compute eD2k file hash");
        ant_hex_encode(fhash, 16, hex, 33);
        ASSERT_TRUE(wcscmp(hex, L"D9130A8164549FE818874806E1C7014B") == 0, "eD2k file hash matches MD4");
        DeleteFileW(tmp_file);
    }
}

static void test_ed2k_link_and_protocol_registry(void) {
    const wchar_t *sample =
        L"ed2k://|file|%E6%B5%8B%E8%AF%95%E7%94%B5%E9%A9%B4.mkv|10485760|"
        L"D9130A8164549FE818874806E1C7014B|h=ABCDEF123456|/|sources,127.0.0.1:4662,192.168.1.5:4663|server,127.0.0.1:4661|/";

    ASSERT_TRUE(ant_is_ed2k_url(sample), "detect ed2k scheme");
    ASSERT_TRUE(ant_is_supported_url(sample), "supported URL accepts ed2k");
    ASSERT_TRUE(!ant_is_http_url(sample), "is_http_url still rejects ed2k");

    AntEd2kLink link;
    ASSERT_TRUE(ant_ed2k_parse_link(sample, &link), "parse full ed2k link");
    ASSERT_TRUE(wcscmp(link.filename, L"测试电驴.mkv") == 0, "ed2k UTF-8 decoded filename");
    ASSERT_TRUE(link.file_size == 10485760ULL, "ed2k exact byte size");
    ASSERT_TRUE(wcscmp(link.aich_hash, L"ABCDEF123456") == 0, "ed2k AICH hash parsed");
    ASSERT_TRUE(link.source_count == 2 && strcmp(link.sources[0].host, "127.0.0.1") == 0 && link.sources[0].port == 4662,
                "ed2k embedded peer sources parsed");
    ASSERT_TRUE(link.server_count == 1 && strcmp(link.servers[0].host, "127.0.0.1") == 0 && link.servers[0].port == 4661,
                "ed2k embedded server parsed");

    /* Invalid ed2k link rejections */
    ASSERT_TRUE(!ant_ed2k_parse_link(L"ed2k://|file|bad.zip|0|D9130A8164549FE818874806E1C7014B|/", &link),
                "reject zero-size ed2k link");
    ASSERT_TRUE(!ant_ed2k_parse_link(L"ed2k://|file|bad.zip|1024|SHORT_HASH|/", &link),
                "reject short hash ed2k link");

    /* Clipboard + downloadable detection for ed2k */
    wchar_t clip[ANT_MAX_URL];
    ASSERT_TRUE(ant_extract_clipboard_url(sample, clip, ANT_MAX_URL), "clipboard accepts valid ed2k link");
    ASSERT_TRUE(ant_is_downloadable_url(clip, ANT_DEFAULT_MONITOR_EXTS), "ed2k link is downloadable");

    /* Universal protocol registry dispatch */
    const AntProtocolHandler *h_http = ant_protocol_find_for_uri(L"https://example.com/a.zip");
    const AntProtocolHandler *h_ed2k = ant_protocol_find_for_uri(sample);
    ASSERT_TRUE(h_http && h_http->id == ANT_PROTO_HTTP, "protocol registry routes HTTPS to HTTP handler");
    ASSERT_TRUE(h_ed2k && h_ed2k->id == ANT_PROTO_ED2K, "protocol registry routes ed2k:// to eD2k handler");

    AntUriInfo info;
    ASSERT_TRUE(ant_protocol_extract_uri_info(sample, &info), "extract_uri_info works for ed2k");
    ASSERT_TRUE(info.protocol == ANT_PROTO_ED2K && info.known_size == 10485760ULL && info.content_hash_len == 16,
                "extract_uri_info fills protocol, size, and 16-byte MD4");

    /* Extensibility check: registering a future BitTorrent plugin works dynamically */
    static const AntProtocolHandler mock_bt = {
        .id = ANT_PROTO_BT,
        .name = "BitTorrent",
        .display_name = L"BT",
        .capabilities = ANT_PROTO_CAP_RANGE | ANT_PROTO_CAP_P2P | ANT_PROTO_CAP_HASH_VERIFY | ANT_PROTO_CAP_MULTI_FILE,
        .can_handle_uri = mock_bt_can_handle,
        .extract_uri_info = mock_bt_extract_info
    };
    ASSERT_TRUE(ant_protocol_register(&mock_bt), "dynamic BT protocol plugin registration");
    const AntProtocolHandler *h_bt = ant_protocol_find_for_uri(L"magnet:?xt=urn:btih:0123456789ABCDEF");
    ASSERT_TRUE(h_bt && h_bt->id == ANT_PROTO_BT, "protocol registry routes magnet:? to registered BT plugin");
}

static void test_ed2k_peer_pool_and_coverage(void) {
    /* 1. Exclusive peer lease prevents duplicate IP connections & enforces cooldown / death */
    AntEd2kPeerPool pool;
    ant_ed2k_pool_init(&pool);
    ASSERT_TRUE(ant_ed2k_pool_lease(&pool, 0, 1000) == -2, "empty peer pool returns -2");

    ASSERT_TRUE(ant_ed2k_pool_add(&pool, "10.0.0.1", 4662), "add peer 0");
    ASSERT_TRUE(!ant_ed2k_pool_add(&pool, "10.0.0.1", 4662), "reject duplicate peer");
    ASSERT_TRUE(ant_ed2k_pool_add(&pool, "10.0.0.2", 4662), "add peer 1");
    ASSERT_TRUE(ant_ed2k_pool_add(&pool, "10.0.0.3", 4662), "add peer 2");
    ASSERT_TRUE(pool.count == 3, "pool has 3 unique peers");

    /* 4 workers competing for 3 peers -> 3 unique leases, 4th gets -1 (no duplicate IP!) */
    int p0 = ant_ed2k_pool_lease(&pool, 0, 1000);
    int p1 = ant_ed2k_pool_lease(&pool, 1, 1000);
    int p2 = ant_ed2k_pool_lease(&pool, 2, 1000);
    int p3 = ant_ed2k_pool_lease(&pool, 0, 1000);
    ASSERT_TRUE(p0 == 0 && p1 == 1 && p2 == 2, "3 workers get 3 distinct exclusive peers");
    ASSERT_TRUE(p3 == -1, "4th worker blocked from double-connecting same peer IP");

    /* Transient failure puts peer 1 on 2000ms cooldown; immediately unavailable, recovers at t=3000 */
    ant_ed2k_pool_release(&pool, p1, false, false, 1000);
    ASSERT_TRUE(ant_ed2k_pool_lease(&pool, 1, 2500) == -1, "peer 1 still cooling down at t=2500");
    int p1_again = ant_ed2k_pool_lease(&pool, 1, 3000);
    ASSERT_TRUE(p1_again == 1, "peer 1 available again after cooldown expires");

    /* Success resets fail_count to 0 and clears cooldown */
    ant_ed2k_pool_release(&pool, p1_again, true, false, 3100);
    ASSERT_TRUE(pool.fail_count[1] == 0 && !pool.dead[1], "success resets peer failure counter");

    /* Permanent NOFIL marks peer 0 dead immediately */
    ant_ed2k_pool_release(&pool, p0, false, true, 3200);
    ASSERT_TRUE(pool.dead[0], "permanent_nofile marks peer dead");

    /* Repeated failures (ED2K_MAX_PEER_FAILS) mark peer 2 dead */
    ant_ed2k_pool_release(&pool, p2, false, false, 4000);
    ULONGLONG t = 20000;
    for (int f = 1; f < ED2K_MAX_PEER_FAILS; f++) {
        int leased = ant_ed2k_pool_lease(&pool, 2, t);
        ASSERT_TRUE(leased == 2 || leased == 1, "lease alive peer");
        if (leased == 2) {
            ant_ed2k_pool_release(&pool, 2, false, false, t);
        } else {
            ant_ed2k_pool_release(&pool, 1, false, true, t);
            f--;
        }
        t += 20000;
    }
    ASSERT_TRUE(pool.dead[2], "peer 2 marked dead after ED2K_MAX_PEER_FAILS failures");
    ant_ed2k_pool_release(&pool, 1, false, true, t);
    ASSERT_TRUE(ant_ed2k_pool_lease(&pool, 0, t + 60000) == -2, "all peers dead returns -2");

    /* 2. Out-of-order 10KB frame coverage & work-stealing clamp (hole-free verification) */
    uint8_t cov[300];
    memset(cov, 0, sizeof(cov));
    uint64_t contig = 0, woff = 0;
    size_t wlen = 0;

    /* Frame 3 [1200..1300) arrives FIRST -> must NOT advance contig_len (prevents hole corruption!) */
    uint64_t n1 = ant_ed2k_cov_apply(cov, 1000, 300, 1299, 1200, 1300, &contig, &woff, &wlen);
    ASSERT_TRUE(n1 == 100 && woff == 1200 && wlen == 100 && contig == 0,
                "out-of-order tail frame does not prematurely advance contiguous offset");

    /* Duplicate frame [1200..1300) -> newly_covered == 0 (no double-counting!) */
    uint64_t dup = ant_ed2k_cov_apply(cov, 1000, 300, 1299, 1200, 1300, &contig, &woff, &wlen);
    ASSERT_TRUE(dup == 0 && contig == 0, "duplicate frame reports 0 newly covered bytes");

    /* Frame 2 [1100..1200) arrives second -> still waiting on gap [1000..1100) */
    uint64_t n2 = ant_ed2k_cov_apply(cov, 1000, 300, 1299, 1100, 1200, &contig, &woff, &wlen);
    ASSERT_TRUE(n2 == 100 && contig == 0, "middle frame waits for leading gap");

    /* Frame 1 [1000..1100) fills leading gap -> contig_len jumps straight to 300! */
    uint64_t n3 = ant_ed2k_cov_apply(cov, 1000, 300, 1299, 1000, 1100, &contig, &woff, &wlen);
    ASSERT_TRUE(n3 == 100 && woff == 1000 && wlen == 100 && contig == 300,
                "filling leading gap advances contiguous offset across all 3 out-of-order frames");

    /* Dynamic work-stealing clamp: live_end shrunk to 1049 -> frame [1000..1100) clamped to 50 bytes */
    memset(cov, 0, sizeof(cov));
    contig = 0;
    uint64_t n4 = ant_ed2k_cov_apply(cov, 1000, 300, 1049, 1000, 1100, &contig, &woff, &wlen);
    ASSERT_TRUE(n4 == 50 && woff == 1000 && wlen == 50 && contig == 50,
                "frame clamped accurately to dynamically stolen segment live_end");
}

static void test_json(void) {
    /* 1. Writer -> Parser roundtrip with Chinese UTF-16, escapes, numbers, arrays, nested objects */
    AntJsonBuf jb;
    ant_jb_init(&jb, 64);
    ant_jb_obj_begin(&jb);
    ant_jb_kv_str(&jb, "ascii", "hello \"world\"\\path\nline2\t\b\f\r");
    ant_jb_kv_str(&jb, "ctrl", "\x01\x1f");
    ant_jb_kv_wstr(&jb, "zh", L"网络蚂蚁测试文件.zip");
    ant_jb_kv_i64(&jb, "neg", -9876543210LL);
    ant_jb_kv_u64(&jb, "big", 10485760000ULL);
    ant_jb_kv_dbl(&jb, "rate", 12.5);
    ant_jb_kv_dbl(&jb, "nan_guard", 0.0 / 0.0);
    ant_jb_kv_dbl(&jb, "inf_guard", 1.0 / 0.0);
    ant_jb_kv_bool(&jb, "ok", true);
    ant_jb_kv_null(&jb, "none");
    ant_jb_key(&jb, "arr");
    ant_jb_arr_begin(&jb);
    ant_jb_i64(&jb, 1);
    ant_jb_str(&jb, "two");
    ant_jb_bool(&jb, false);
    ant_jb_arr_end(&jb);
    ant_jb_obj_end(&jb);

    size_t jlen = 0;
    char *json = ant_jb_detach(&jb, &jlen);
    ASSERT_TRUE(json != NULL && jlen > 20, "JSON writer produces valid string");

    char err[128] = {0};
    AntJsonVal *root = ant_json_parse(json, jlen, err, sizeof(err));
    ASSERT_TRUE(root != NULL && root->type == ANT_JSON_OBJECT, "JSON parser parses written object");
    ASSERT_TRUE(strcmp(ant_json_get_str(root, "ascii", ""), "hello \"world\"\\path\nline2\t\b\f\r") == 0,
                "JSON unescape quotes/backslash/control escapes");
    const AntJsonVal *ctrlv = ant_json_obj_get(root, "ctrl");
    ASSERT_TRUE(ctrlv && ctrlv->type == ANT_JSON_STRING && ctrlv->str_len == 2 &&
                ctrlv->str[0] == 0x01 && ctrlv->str[1] == 0x1F,
                "JSON control chars escaped via \\u00xx and decoded losslessly");

    wchar_t wbuf[128] = {0};
    ASSERT_TRUE(ant_json_get_wstr(root, "zh", wbuf, 128) && wcscmp(wbuf, L"网络蚂蚁测试文件.zip") == 0,
                "JSON UTF-16 <-> UTF-8 Chinese roundtrip");

    int64_t iv = 0;
    uint64_t uv = 0;
    bool bv = false;
    ASSERT_TRUE(ant_json_get_i64(root, "neg", &iv) && iv == -9876543210LL, "JSON int64 negative");
    ASSERT_TRUE(!ant_json_get_u64(root, "neg", &uv), "JSON get_u64 rejects negative integer");
    ASSERT_TRUE(ant_json_get_u64(root, "big", &uv) && uv == 10485760000ULL, "JSON uint64 large");
    ASSERT_TRUE(ant_json_get_bool(root, "ok", &bv) && bv == true, "JSON bool true");
    const AntJsonVal *nv = ant_json_obj_get(root, "none");
    ASSERT_TRUE(nv && nv->type == ANT_JSON_NULL, "JSON null field");
    const AntJsonVal *av = ant_json_obj_get(root, "arr");
    ASSERT_TRUE(av && av->type == ANT_JSON_ARRAY && av->count == 3, "JSON array count == 3");

    /* Stringify roundtrip preserves structure */
    char *s2 = ant_json_stringify(root, NULL);
    AntJsonVal *r2 = s2 ? ant_json_parse(s2, 0, err, sizeof(err)) : NULL;
    ASSERT_TRUE(r2 != NULL && ant_json_get_i64(r2, "neg", &iv) && iv == -9876543210LL,
                "JSON stringify roundtrip");
    ant_json_free(r2);
    free(s2);
    ant_json_free(root);
    free(json);

    /* 2. Unicode \uXXXX, UTF-16 surrogate pairs, UTF-8 BOM, scientific notation, duplicate keys */
    const char *uni = "\xEF\xBB\xBF{\"zh\":\"\\u7f51\\u7edc\",\"emoji\":\"\\uD83D\\uDE00\","
                      "\"sci\":1.5e3,\"dup\":1,\"dup\":2}";
    AntJsonVal *uroot = ant_json_parse(uni, 0, err, sizeof(err));
    ASSERT_TRUE(uroot != NULL, "JSON parses UTF-8 BOM + \\uXXXX + surrogate + sci + dup keys");
    wchar_t zh2[32] = {0};
    ASSERT_TRUE(ant_json_get_wstr(uroot, "zh", zh2, 32) && wcscmp(zh2, L"网络") == 0, "JSON \\uXXXX BMP Chinese");
    const char *emoji = ant_json_get_str(uroot, "emoji", "");
    ASSERT_TRUE((unsigned char)emoji[0] == 0xF0 && (unsigned char)emoji[1] == 0x9F &&
                (unsigned char)emoji[2] == 0x98 && (unsigned char)emoji[3] == 0x80,
                "JSON surrogate pair decodes to 4-byte UTF-8");
    const AntJsonVal *sciv = ant_json_obj_get(uroot, "sci");
    ASSERT_TRUE(sciv && sciv->type == ANT_JSON_NUMBER && sciv->num > 1499.9 && sciv->num < 1500.1,
                "JSON scientific notation number");
    ASSERT_TRUE(ant_json_get_i64(uroot, "dup", &iv) && iv == 2 && uroot->count == 4,
                "JSON duplicate key replaces previous value without inflating count");
    ant_json_free(uroot);

    /* 3. Deep nesting limit (> ANT_JSON_MAX_DEPTH) rejected cleanly */
    char deep[256];
    memset(deep, '[', 70);
    memset(deep + 70, ']', 70);
    deep[140] = '\0';
    ASSERT_TRUE(ant_json_parse(deep, 140, err, sizeof(err)) == NULL,
                "JSON rejects nesting deeper than ANT_JSON_MAX_DEPTH");

    /* 4. Malformed JSON rejection cases */
    ASSERT_TRUE(ant_json_parse("{bad}", 0, err, sizeof(err)) == NULL, "JSON rejects unquoted key");
    ASSERT_TRUE(ant_json_parse("[1,2,]", 0, err, sizeof(err)) == NULL, "JSON rejects trailing comma");
    ASSERT_TRUE(ant_json_parse("{\"a\":1} extra", 0, err, sizeof(err)) == NULL, "JSON rejects trailing garbage");
    ASSERT_TRUE(ant_json_parse("\"raw\nnewline\"", 0, err, sizeof(err)) == NULL, "JSON rejects unescaped control char");
    ASSERT_TRUE(ant_json_parse("\"\\uD800\"", 0, err, sizeof(err)) == NULL, "JSON rejects unpaired high surrogate");
    ASSERT_TRUE(ant_json_parse("\"\\uDC00\"", 0, err, sizeof(err)) == NULL, "JSON rejects unexpected low surrogate");
    ASSERT_TRUE(ant_json_parse("\"\\uD800\\u0041\"", 0, err, sizeof(err)) == NULL, "JSON rejects invalid low surrogate");
    ASSERT_TRUE(ant_json_parse("", 0, err, sizeof(err)) == NULL, "JSON rejects empty input");
}

static void test_task_manager_and_rpc(void) {
    /* 1. Speed limit & category parser comprehensive cases */
    uint64_t bps = 0;
    ASSERT_TRUE(ant_rpc_parse_speed_limit("0", &bps) && bps == 0, "speed limit 0");
    ASSERT_TRUE(ant_rpc_parse_speed_limit("100B", &bps) && bps == 100ULL, "speed limit 100B");
    ASSERT_TRUE(ant_rpc_parse_speed_limit("500K", &bps) && bps == 500ULL * 1024ULL, "speed limit 500K");
    ASSERT_TRUE(ant_rpc_parse_speed_limit("2.5MB/s", &bps) && bps == 2621440ULL, "speed limit 2.5MB/s");
    ASSERT_TRUE(ant_rpc_parse_speed_limit("1G", &bps) && bps == 1024ULL * 1024ULL * 1024ULL, "speed limit 1G");
    ASSERT_TRUE(!ant_rpc_parse_speed_limit("-50K", &bps), "reject negative speed limit");
    ASSERT_TRUE(!ant_rpc_parse_speed_limit("500Kxyz", &bps), "reject speed limit trailing garbage");
    ASSERT_TRUE(!ant_rpc_parse_speed_limit("", &bps), "reject empty speed limit");
    ASSERT_TRUE(!ant_rpc_parse_speed_limit("invalid", &bps), "reject invalid speed limit");

    AntCategory cat = CAT_ALL;
    ASSERT_TRUE(ant_rpc_parse_category("", &cat) && cat == CAT_ALL, "empty category -> ALL");
    ASSERT_TRUE(ant_rpc_parse_category("ACTIVE", &cat) && cat == CAT_DOWNLOADING, "category ACTIVE -> DOWNLOADING");
    ASSERT_TRUE(ant_rpc_parse_category("paused", &cat) && cat == CAT_PAUSED, "category paused");
    ASSERT_TRUE(ant_rpc_parse_category("done", &cat) && cat == CAT_COMPLETED, "category done -> COMPLETED");
    ASSERT_TRUE(ant_rpc_parse_category("failed", &cat) && cat == CAT_ERROR, "category failed -> ERROR");
    ASSERT_TRUE(!ant_rpc_parse_category("bogus", &cat), "reject invalid category");

    /* 2. TaskManager + RPC dispatch (in-memory, persist_tasks=false so real user settings/tasks are untouched) */
    AntTaskManager mgr;
    ASSERT_TRUE(ant_tm_init(&mgr, NULL, false), "AntTaskManager init (ephemeral)");

    /* RPC protocol error handling */
    int64_t ecode = 0;
    char *r_badjson = ant_rpc_dispatch(&mgr, "{not json", 0, "unit-test");
    AntJsonVal *j = ant_json_parse(r_badjson, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_PARSE,
                "RPC malformed JSON returns -32700");
    ant_json_free(j); free(r_badjson);

    char *r_arr = ant_rpc_dispatch(&mgr, "[1,2]", 0, "unit-test");
    j = ant_json_parse(r_arr, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_REQ,
                "RPC non-object root returns -32600");
    ant_json_free(j); free(r_arr);

    char *r_unk = ant_rpc_dispatch(&mgr, "{\"method\":\"no.such.method\"}", 0, "unit-test");
    j = ant_json_parse(r_unk, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_METHOD_NOT_FOUND,
                "RPC unknown method returns -32601");
    ant_json_free(j); free(r_unk);

    char *r_badp = ant_rpc_dispatch(&mgr, "{\"method\":\"task.list\",\"params\":123}", 0, "unit-test");
    j = ant_json_parse(r_badp, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_PARAMS,
                "RPC non-object params returns -32602");
    ant_json_free(j); free(r_badp);

    /* ping */
    char *r_ping = ant_rpc_dispatch(&mgr, "{\"method\":\"ping\"}", 0, "unit-test");
    AntJsonVal *jp = ant_json_parse(r_ping, 0, NULL, 0);
    bool ok = false;
    ASSERT_TRUE(jp && ant_json_get_bool(jp, "ok", &ok) && ok, "RPC ping ok=true");
    const AntJsonVal *res = ant_json_obj_get(jp, "result");
    ASSERT_TRUE(res && strcmp(ant_json_get_str(res, "app", ""), ANT_BRAND_EN_A) == 0, "RPC ping app brand");
    ant_json_free(jp);
    free(r_ping);

    /* url.probe on offline eD2k URI + error cases */
    const char *probe_req =
        "{\"method\":\"url.probe\",\"params\":{\"url\":"
        "\"ed2k://|file|demo.mkv|1048576|D9130A8164549FE818874806E1C7014B|/\"}}";
    char *r_probe = ant_rpc_dispatch(&mgr, probe_req, 0, "unit-test");
    AntJsonVal *jpr = ant_json_parse(r_probe, 0, NULL, 0);
    ok = false;
    ASSERT_TRUE(jpr && ant_json_get_bool(jpr, "ok", &ok) && ok, "RPC url.probe ed2k ok=true");
    res = ant_json_obj_get(jpr, "result");
    uint64_t psize = 0;
    ASSERT_TRUE(res && strcmp(ant_json_get_str(res, "protocol", ""), "eD2k") == 0 &&
                ant_json_get_u64(res, "total_size", &psize) && psize == 1048576ULL,
                "RPC url.probe extracts eD2k protocol and exact size");
    ant_json_free(jpr);
    free(r_probe);

    char *r_pbad = ant_rpc_dispatch(&mgr, "{\"method\":\"url.probe\",\"params\":{\"url\":\"ftp://x/a\"}}", 0, "unit-test");
    j = ant_json_parse(r_pbad, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_UNSUPPORTED_URL,
                "RPC url.probe rejects unsupported protocol");
    ant_json_free(j); free(r_pbad);

    /* task.add: custom filename, speed limit, path traversal sanitization, threads clamping */
    const char *add_req =
        "{\"method\":\"task.add\",\"params\":{\"url\":\"https://example.com/archive.zip\","
        "\"save_dir\":\".\",\"filename\":\"../../evil:name?.zip\",\"threads\":99,"
        "\"speed_limit\":\"512K\",\"auto_start\":false}}";
    char *r_add = ant_rpc_dispatch(&mgr, add_req, 0, "unit-test");
    AntJsonVal *ja = ant_json_parse(r_add, 0, NULL, 0);
    ok = false;
    ASSERT_TRUE(ja && ant_json_get_bool(ja, "ok", &ok) && ok, "RPC task.add ok=true");
    res = ant_json_obj_get(ja, "result");
    uint64_t tid = 0, lim = 0;
    int64_t cfg_thr = 0;
    const char *san_fn = ant_json_get_str(res, "filename", "");
    ASSERT_TRUE(res && ant_json_get_u64(res, "id", &tid) && tid == 1, "RPC task.add assigns id=1");
    ASSERT_TRUE(strchr(san_fn, '/') == NULL && strchr(san_fn, '\\') == NULL && strchr(san_fn, ':') == NULL,
                "RPC task.add sanitizes path traversal and illegal filename chars");
    ASSERT_TRUE(ant_json_get_i64(res, "configured_threads", &cfg_thr) && cfg_thr == ANT_MAX_THREADS,
                "RPC task.add clamps threads > 16 to ANT_MAX_THREADS");
    ASSERT_TRUE(ant_json_get_u64(res, "speed_limit_bps", &lim) && lim == 512ULL * 1024ULL, "RPC task.add speed_limit");
    ant_json_free(ja);
    free(r_add);

    /* task.add rejects unsupported protocol */
    char *r_bad = ant_rpc_dispatch(&mgr, "{\"method\":\"task.add\",\"params\":{\"url\":\"file:///C:/Windows/win.ini\"}}", 0, "unit-test");
    AntJsonVal *jb_err = ant_json_parse(r_bad, 0, NULL, 0);
    ok = true;
    ASSERT_TRUE(jb_err && ant_json_get_bool(jb_err, "ok", &ok) && !ok, "RPC task.add rejects file:// URL");
    ant_json_free(jb_err);
    free(r_bad);

    /* task.logs: inject logs for engine (-1), thread 0, thread 1 -> verify filtering & tail limit */
    EnterCriticalSection(&mgr.lock);
    AntTask *t1 = mgr.tasks[0];
    ant_log_add(&t1->log, -1, ANT_LOG_INFO, L"Engine log #1");
    ant_log_add(&t1->log,  0, ANT_LOG_OK,   L"Thread 0 log #2");
    ant_log_add(&t1->log,  1, ANT_LOG_WARN, L"Thread 1 log #3");
    ant_log_add(&t1->log,  0, ANT_LOG_ERR,  L"Thread 0 log #4");
    LeaveCriticalSection(&mgr.lock);
    ASSERT_TRUE(ant_tm_task_latest_log_seq(&mgr, 1) >= 4, "task latest log seq >= 4");

    char *r_logs_tail = ant_rpc_dispatch(&mgr, "{\"method\":\"task.logs\",\"params\":{\"task_id\":1,\"limit\":2}}", 0, "unit-test");
    j = ant_json_parse(r_logs_tail, 0, NULL, 0);
    const AntJsonVal *larr = ant_json_obj_get(ant_json_obj_get(j, "result"), "logs");
    ASSERT_TRUE(larr && larr->type == ANT_JSON_ARRAY && larr->count == 2 &&
                strcmp(ant_json_get_str(larr->items[1], "message", ""), "Thread 0 log #4") == 0,
                "RPC task.logs respects tail limit=2");
    ant_json_free(j); free(r_logs_tail);

    char *r_logs_t0 = ant_rpc_dispatch(&mgr, "{\"method\":\"task.logs\",\"params\":{\"task_id\":1,\"thread_index\":0}}", 0, "unit-test");
    j = ant_json_parse(r_logs_t0, 0, NULL, 0);
    larr = ant_json_obj_get(ant_json_obj_get(j, "result"), "logs");
    ASSERT_TRUE(larr && larr->type == ANT_JSON_ARRAY && larr->count == 2,
                "RPC task.logs thread_index=0 filters to 2 entries");
    ant_json_free(j); free(r_logs_t0);

    /* task.control: pause, pause_all, unknown action, missing task_id, not_found */
    char *r_cp = ant_rpc_dispatch(&mgr, "{\"method\":\"task.control\",\"params\":{\"action\":\"pause\",\"task_id\":1}}", 0, "unit-test");
    j = ant_json_parse(r_cp, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_bool(j, "ok", &ok) && ok, "RPC task.control pause succeeds");
    ant_json_free(j); free(r_cp);

    char *r_cpa = ant_rpc_dispatch(&mgr, "{\"method\":\"task.control\",\"params\":{\"action\":\"pause_all\"}}", 0, "unit-test");
    j = ant_json_parse(r_cpa, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_bool(j, "ok", &ok) && ok, "RPC task.control pause_all succeeds");
    ant_json_free(j); free(r_cpa);

    char *r_cbad = ant_rpc_dispatch(&mgr, "{\"method\":\"task.control\",\"params\":{\"action\":\"explode\",\"task_id\":1}}", 0, "unit-test");
    j = ant_json_parse(r_cbad, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_PARAMS,
                "RPC task.control rejects unknown action");
    ant_json_free(j); free(r_cbad);

    char *r_cmiss = ant_rpc_dispatch(&mgr, "{\"method\":\"task.control\",\"params\":{\"action\":\"pause\"}}", 0, "unit-test");
    j = ant_json_parse(r_cmiss, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_PARAMS,
                "RPC task.control single action requires task_id");
    ant_json_free(j); free(r_cmiss);

    char *r_cnf = ant_rpc_dispatch(&mgr, "{\"method\":\"task.control\",\"params\":{\"action\":\"pause\",\"task_id\":999}}", 0, "unit-test");
    j = ant_json_parse(r_cnf, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_NOT_FOUND,
                "RPC task.control returns NOT_FOUND for unknown task_id");
    ant_json_free(j); free(r_cnf);

    /* stats.get & config.get / config.set (ephemeral -> does NOT overwrite user's settings.ini!) */
    char *r_stats = ant_rpc_dispatch(&mgr, "{\"method\":\"stats.get\"}", 0, "unit-test");
    j = ant_json_parse(r_stats, 0, NULL, 0);
    int64_t tcnt = 0;
    const AntJsonVal *protos = ant_json_obj_get(ant_json_obj_get(j, "result"), "protocols");
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "result"), "total_count", &tcnt) && tcnt == 1 &&
                protos && protos->type == ANT_JSON_ARRAY && protos->count >= 2,
                "RPC stats.get reports 1 task and >= 2 protocols");
    ant_json_free(j); free(r_stats);

    AntLang saved_lang = ant_i18n_get_lang();
    char *r_cfgset = ant_rpc_dispatch(&mgr,
        "{\"method\":\"config.set\",\"params\":{\"threads\":12,\"language\":\"en-US\",\"clipboard_monitor\":false}}",
        0, "unit-test");
    j = ant_json_parse(r_cfgset, 0, NULL, 0);
    bool clip_m = true;
    ASSERT_TRUE(j && ant_json_get_bool(j, "ok", &ok) && ok &&
                ant_json_get_i64(ant_json_obj_get(j, "result"), "threads", &cfg_thr) && cfg_thr == 12 &&
                ant_json_get_bool(ant_json_obj_get(j, "result"), "clipboard_monitor", &clip_m) && !clip_m,
                "RPC config.set updates ephemeral settings");
    ant_json_free(j); free(r_cfgset);

    char *r_cfgbad1 = ant_rpc_dispatch(&mgr, "{\"method\":\"config.set\",\"params\":{\"threads\":0}}", 0, "unit-test");
    j = ant_json_parse(r_cfgbad1, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_PARAMS,
                "RPC config.set rejects threads=0");
    ant_json_free(j); free(r_cfgbad1);

    char *r_cfgbad2 = ant_rpc_dispatch(&mgr, "{\"method\":\"config.set\",\"params\":{\"language\":\"xx-YY\"}}", 0, "unit-test");
    j = ant_json_parse(r_cfgbad2, 0, NULL, 0);
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_INVALID_PARAMS,
                "RPC config.set rejects unsupported language");
    ant_json_free(j); free(r_cfgbad2);
    ant_i18n_set_lang(saved_lang);

    /* task.list & task.get */
    char *r_list = ant_rpc_dispatch(&mgr, "{\"method\":\"task.list\",\"params\":{\"status\":\"paused\"}}", 0, "unit-test");
    AntJsonVal *jl = ant_json_parse(r_list, 0, NULL, 0);
    int64_t cnt = 0;
    ASSERT_TRUE(jl && ant_json_get_i64(ant_json_obj_get(jl, "result"), "count", &cnt) && cnt == 1,
                "RPC task.list returns 1 paused task");
    ant_json_free(jl);
    free(r_list);

    char *r_get = ant_rpc_dispatch(&mgr, "{\"method\":\"task.get\",\"params\":{\"task_id\":1,\"include_threads\":true,\"include_segments\":true}}", 0, "unit-test");
    AntJsonVal *jg = ant_json_parse(r_get, 0, NULL, 0);
    res = ant_json_obj_get(jg, "result");
    const AntJsonVal *thrs = ant_json_obj_get(res, "threads");
    const AntJsonVal *segs = ant_json_obj_get(res, "segments");
    ASSERT_TRUE(thrs && thrs->type == ANT_JSON_ARRAY && thrs->count == ANT_MAX_THREADS, "RPC task.get returns clamped threads");
    ASSERT_TRUE(segs && segs->type == ANT_JSON_ARRAY, "RPC task.get includes segments array");
    ant_json_free(jg);
    free(r_get);

    /* task.remove */
    char *r_rm = ant_rpc_dispatch(&mgr, "{\"method\":\"task.remove\",\"params\":{\"task_id\":1,\"delete_files\":false}}", 0, "unit-test");
    AntJsonVal *jrm = ant_json_parse(r_rm, 0, NULL, 0);
    ok = false;
    ASSERT_TRUE(jrm && ant_json_get_bool(jrm, "ok", &ok) && ok, "RPC task.remove succeeds");
    ant_json_free(jrm);
    free(r_rm);

    /* task.get on removed task -> NOT_FOUND (-32001) */
    char *r_nf = ant_rpc_dispatch(&mgr, "{\"method\":\"task.get\",\"params\":{\"task_id\":1}}", 0, "unit-test");
    AntJsonVal *jnf = ant_json_parse(r_nf, 0, NULL, 0);
    ASSERT_TRUE(jnf && ant_json_get_i64(ant_json_obj_get(jnf, "error"), "code", &ecode) && ecode == ANT_RPC_ERR_NOT_FOUND,
                "RPC task.get returns ANT_RPC_ERR_NOT_FOUND after remove");
    ant_json_free(jnf);
    free(r_nf);

    ant_tm_shutdown(&mgr);
}

typedef struct {
    const wchar_t *pipe_name;
    int            iterations;
    volatile LONG *ok_count;
} IpcStressArg;

static unsigned __stdcall ipc_stress_worker(void *param) {
    IpcStressArg *a = (IpcStressArg *)param;
    for (int i = 0; i < a->iterations; i++) {
        char *resp = NULL;
        size_t rlen = 0;
        if (ant_ipc_call(a->pipe_name, "{\"method\":\"ping\"}", 0, 5000, &resp, &rlen) == ANT_IPC_OK && resp) {
            AntJsonVal *j = ant_json_parse(resp, rlen, NULL, 0);
            bool ok = false;
            if (j && ant_json_get_bool(j, "ok", &ok) && ok) {
                InterlockedIncrement(a->ok_count);
            }
            ant_json_free(j);
            free(resp);
        }
    }
    return 0;
}

static char *test_ipc_echo_or_rpc_handler(void *ctx, const char *req_json, size_t req_len) {
    /* Special large-frame echo test */
    if (req_len > 1000 && memcmp(req_json, "ECHO:", 5) == 0) {
        char *copy = (char *)malloc(req_len + 1);
        if (copy) {
            memcpy(copy, req_json, req_len);
            copy[req_len] = '\0';
        }
        return copy;
    }
    return ant_rpc_dispatch((AntTaskManager *)ctx, req_json, req_len, "ipc-unit-test");
}

static void test_ipc_pipe_loopback(void) {
    /* Default pipe name format check */
    wchar_t def_pipe[256] = {0};
    ant_ipc_default_pipe_name(def_pipe, 256);
    ASSERT_TRUE(wcsncmp(def_pipe, L"\\\\.\\pipe\\", 9) == 0 && wcsstr(def_pipe, ANT_BRAND_EN) != NULL,
                "default IPC pipe name scoped by brand and session");

    AntTaskManager mgr;
    ASSERT_TRUE(ant_tm_init(&mgr, NULL, false), "IPC test TaskManager init");

    wchar_t pipe_name[128];
    swprintf(pipe_name, 128, L"\\\\.\\pipe\\AntGet_TestIPC_%lu", (unsigned long)GetCurrentProcessId());

    AntIpcServer *srv = ant_ipc_server_start(pipe_name, test_ipc_echo_or_rpc_handler, &mgr);
    ASSERT_TRUE(srv != NULL, "IPC Named Pipe server starts cleanly");

    bool ready = false;
    for (int i = 0; i < 40; i++) {
        if (ant_ipc_probe_server(pipe_name, 50)) { ready = true; break; }
        Sleep(20);
    }
    ASSERT_TRUE(ready, "IPC client probes running Named Pipe server");

    /* 1. Ping over Named Pipe */
    char *resp = NULL;
    size_t rlen = 0;
    AntIpcStatus st = ant_ipc_call(pipe_name, "{\"method\":\"ping\"}", 0, 5000, &resp, &rlen);
    ASSERT_TRUE(st == ANT_IPC_OK && resp != NULL && rlen > 0, "IPC ping succeeds over Named Pipe");
    if (resp) {
        AntJsonVal *j = ant_json_parse(resp, rlen, NULL, 0);
        bool ok = false;
        ASSERT_TRUE(j && ant_json_get_bool(j, "ok", &ok) && ok, "IPC ping ok=true");
        ASSERT_TRUE(strcmp(ant_json_get_str(ant_json_obj_get(j, "result"), "mode", ""), "ipc-unit-test") == 0,
                    "IPC ping mode matches server");
        ant_json_free(j);
        free(resp);
    }

    /* 2. Add & remove task over Named Pipe (Unicode filename roundtrip) */
    const char *add_req =
        "{\"method\":\"task.add\",\"params\":{\"url\":\"https://example.com/a.zip\","
        "\"save_dir\":\".\",\"filename\":\"管道测试.zip\",\"threads\":2,\"auto_start\":false}}";
    resp = NULL;
    st = ant_ipc_call(pipe_name, add_req, 0, 5000, &resp, &rlen);
    ASSERT_TRUE(st == ANT_IPC_OK && resp != NULL, "IPC task.add succeeds");
    if (resp) {
        AntJsonVal *j = ant_json_parse(resp, rlen, NULL, 0);
        wchar_t fn[128] = {0};
        ASSERT_TRUE(j && ant_json_get_wstr(ant_json_obj_get(j, "result"), "filename", fn, 128) &&
                    wcscmp(fn, L"管道测试.zip") == 0, "IPC task.add UTF-8 Chinese filename roundtrip");
        ant_json_free(j);
        free(resp);
    }

    resp = NULL;
    st = ant_ipc_call(pipe_name, "{\"method\":\"task.remove\",\"params\":{\"task_id\":1}}", 0, 5000, &resp, &rlen);
    ASSERT_TRUE(st == ANT_IPC_OK && resp != NULL, "IPC task.remove succeeds");
    free(resp);

    /* 3. Large > 64KB multi-chunk frame roundtrip (~100 KB) */
    size_t big_len = 100 * 1024;
    char *big_req = (char *)malloc(big_len + 1);
    ASSERT_TRUE(big_req != NULL, "alloc 100KB IPC frame");
    if (big_req) {
        memcpy(big_req, "ECHO:", 5);
        for (size_t i = 5; i < big_len; i++) big_req[i] = (char)('A' + (i % 26));
        big_req[big_len] = '\0';
        resp = NULL;
        rlen = 0;
        st = ant_ipc_call(pipe_name, big_req, big_len, 10000, &resp, &rlen);
        ASSERT_TRUE(st == ANT_IPC_OK && resp != NULL && rlen == big_len && memcmp(resp, big_req, big_len) == 0,
                    "IPC 100KB multi-chunk frame roundtrip matches byte-for-byte");
        free(resp);
        free(big_req);
    }

    /* 4. Concurrent stress test: 8 threads x 10 requests = 80 parallel Named Pipe calls */
    HANDLE threads[8] = {0};
    volatile LONG ok_cnt = 0;
    IpcStressArg sarg = { pipe_name, 10, &ok_cnt };
    for (int i = 0; i < 8; i++) {
        threads[i] = (HANDLE)_beginthreadex(NULL, 0, ipc_stress_worker, &sarg, 0, NULL);
    }
    WaitForMultipleObjects(8, threads, TRUE, 15000);
    for (int i = 0; i < 8; i++) {
        if (threads[i]) CloseHandle(threads[i]);
    }
    ASSERT_TRUE(ok_cnt == 80, "IPC concurrent stress (8 threads x 10 calls = 80/80 succeeded)");

    ant_ipc_server_stop(srv);
    ant_tm_shutdown(&mgr);

    /* 5. Calling stopped pipe returns UNAVAILABLE */
    resp = NULL;
    st = ant_ipc_call(pipe_name, "{\"method\":\"ping\"}", 0, 500, &resp, &rlen);
    ASSERT_TRUE(st == ANT_IPC_ERR_UNAVAILABLE, "IPC call on stopped pipe returns UNAVAILABLE");
    free(resp);
}

static void test_mcp_protocol(void) {
    /* Pure in-process C unit tests for MCP JSON-RPC 2.0 dispatcher (ephemeral backend) */
    AntCliBackend backend;
    char err[128] = {0};
    ASSERT_TRUE(ant_cli_backend_open(&backend, ANT_CLI_MODE_STANDALONE, false, false, NULL, err, sizeof(err)),
                "MCP unit test standalone ephemeral backend open");

    bool has_reply = false;
    volatile LONG cancel = 0;

    /* 1. Blank line & notification -> NO reply */
    char *r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel, "   \r\n", 0, &has_reply);
    ASSERT_TRUE(!has_reply && r == NULL, "MCP ignores blank line without reply");

    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", 0, &has_reply);
    ASSERT_TRUE(!has_reply && r == NULL, "MCP notification produces zero reply");

    /* 2. Malformed JSON -> -32700 Parse error, id: null */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel, "{broken", 0, &has_reply);
    ASSERT_TRUE(has_reply && r != NULL, "MCP parse error sends reply");
    AntJsonVal *j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    int64_t code = 0;
    ASSERT_TRUE(j && ant_json_obj_get(j, "id")->type == ANT_JSON_NULL &&
                ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &code) && code == ANT_RPC_ERR_PARSE,
                "MCP parse error returns code -32700 and id=null");
    ant_json_free(j); free(r);

    /* 3. initialize protocol version negotiation + string ID preservation */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":\"init-1\",\"method\":\"initialize\","
                              "\"params\":{\"protocolVersion\":\"2024-11-05\"}}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    ASSERT_TRUE(j && strcmp(ant_json_get_str(j, "id", ""), "init-1") == 0 &&
                strcmp(ant_json_get_str(ant_json_obj_get(j, "result"), "protocolVersion", ""), "2024-11-05") == 0,
                "MCP initialize preserves string id and negotiates 2024-11-05");
    ant_json_free(j); free(r);

    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"initialize\","
                              "\"params\":{\"protocolVersion\":\"2099-01-01\"}}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    ASSERT_TRUE(j && strcmp(ant_json_get_str(ant_json_obj_get(j, "result"), "protocolVersion", ""), "2025-03-26") == 0,
                "MCP initialize falls back to 2025-03-26 on unknown future version");
    ant_json_free(j); free(r);

    /* 4. Unknown method -> -32601; unknown tool -> -32602 */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"unknown/op\"}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &code) && code == ANT_RPC_ERR_METHOD_NOT_FOUND,
                "MCP unknown method returns -32601");
    ant_json_free(j); free(r);

    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\","
                              "\"params\":{\"name\":\"no_such_tool\",\"arguments\":{}}}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &code) && code == ANT_RPC_ERR_INVALID_PARAMS,
                "MCP unknown tool returns -32602");
    ant_json_free(j); free(r);

    /* 5. tools/list has all 9 tools with valid inputSchema & annotations */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/list\"}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    const AntJsonVal *tools = ant_json_obj_get(ant_json_obj_get(j, "result"), "tools");
    bool schemas_ok = (tools && tools->type == ANT_JSON_ARRAY && tools->count == 10);
    bool has_check_update_tool = false;
    if (schemas_ok) {
        for (size_t i = 0; i < tools->count; i++) {
            const AntJsonVal *t = tools->items[i];
            const AntJsonVal *nm = ant_json_obj_get(t, "name");
            if (!nm || !ant_json_obj_get(t, "inputSchema") || !ant_json_obj_get(t, "annotations")) {
                schemas_ok = false;
            }
            if (nm && nm->type == ANT_JSON_STRING && nm->str &&
                strcmp(nm->str, "antget_check_update") == 0) {
                has_check_update_tool = true;
            }
        }
    }
    ASSERT_TRUE(schemas_ok && has_check_update_tool,
                "MCP tools/list exposes 10 tools including antget_check_update with inputSchema & annotations");
    ant_json_free(j); free(r);

    /* 6. tools/call lifecycle (probe eD2k -> add paused -> list -> get -> control -> logs -> stats -> remove) */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"tools/call\","
                              "\"params\":{\"name\":\"antget_add_download\",\"arguments\":"
                              "{\"url\":\"https://example.com/mcp_unit.zip\",\"save_dir\":\".\","
                              "\"filename\":\"mcp_unit.zip\",\"threads\":4,\"auto_start\":false}}}",
                              0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    bool is_err = true;
    ASSERT_TRUE(j && ant_json_get_bool(ant_json_obj_get(j, "result"), "isError", &is_err) && !is_err,
                "MCP antget_add_download(auto_start=false) succeeds");
    ant_json_free(j); free(r);

    /* resources/templates/list & resources/read */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"resources/templates/list\"}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    const AntJsonVal *tpls = ant_json_obj_get(ant_json_obj_get(j, "result"), "resourceTemplates");
    ASSERT_TRUE(tpls && tpls->type == ANT_JSON_ARRAY && tpls->count == 2,
                "MCP resources/templates/list returns 2 templates");
    ant_json_free(j); free(r);

    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"resources/read\","
                              "\"params\":{\"uri\":\"antget://tasks/1\"}}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    const AntJsonVal *contents = ant_json_obj_get(ant_json_obj_get(j, "result"), "contents");
    ASSERT_TRUE(contents && contents->type == ANT_JSON_ARRAY && contents->count == 1,
                "MCP resources/read antget://tasks/1 returns JSON content");
    ant_json_free(j); free(r);

    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"resources/read\","
                              "\"params\":{\"uri\":\"antget://tasks/999\"}}", 0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    ASSERT_TRUE(j && ant_json_get_i64(ant_json_obj_get(j, "error"), "code", &code) && code == -32002,
                "MCP resources/read nonexistent task returns -32002");
    ant_json_free(j); free(r);

    /* Security guardrail via MCP tool call */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"tools/call\","
                              "\"params\":{\"name\":\"antget_add_download\",\"arguments\":{\"url\":\"file:///etc/passwd\"}}}",
                              0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    is_err = false;
    ASSERT_TRUE(j && ant_json_get_bool(ant_json_obj_get(j, "result"), "isError", &is_err) && is_err,
                "MCP antget_add_download rejects file:// with isError=true");
    ant_json_free(j); free(r);

    /* Remove task */
    r = ant_mcp_dispatch_line(&backend, ANT_CLI_MODE_STANDALONE, false, NULL, &cancel,
                              "{\"jsonrpc\":\"2.0\",\"id\":11,\"method\":\"tools/call\","
                              "\"params\":{\"name\":\"antget_remove_task\",\"arguments\":{\"task_id\":1}}}",
                              0, &has_reply);
    j = r ? ant_json_parse(r, 0, NULL, 0) : NULL;
    is_err = true;
    ASSERT_TRUE(j && ant_json_get_bool(ant_json_obj_get(j, "result"), "isError", &is_err) && !is_err,
                "MCP antget_remove_task removes task #1");
    ant_json_free(j); free(r);

    ant_cli_backend_close(&backend);
}

static void test_sha256(void) {
    uint8_t digest[32];
    char hex[65];

    /* FIPS 180-4 test vectors */
    ant_sha256_compute("", 0, digest);
    ant_sha256_to_hex(digest, hex);
    ASSERT_TRUE(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
                "SHA-256 empty vector");

    ant_sha256_compute("abc", 3, digest);
    ant_sha256_to_hex(digest, hex);
    ASSERT_TRUE(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                "SHA-256 'abc' vector");

    const char *v3 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    ant_sha256_compute(v3, strlen(v3), digest);
    ant_sha256_to_hex(digest, hex);
    ASSERT_TRUE(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
                "SHA-256 448-bit vector");

    /* SHA256SUMS parsing: standard double-space, binary asterisk, path prefix & standalone */
    const char *sums =
        "# comment line\n"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  other.zip\n"
        "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD *build/AntGet.exe\n";
    ASSERT_TRUE(ant_sha256_parse_sums_file(sums, L"AntGet.exe", hex), "parse SHA256SUMS match");
    ASSERT_TRUE(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                "parsed SHA256SUMS normalized lowercase");
    ASSERT_TRUE(!ant_sha256_parse_sums_file(sums, L"missing.exe", hex), "missing filename returns false");

    const char *standalone = "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1\r\n";
    ASSERT_TRUE(ant_sha256_parse_sums_file(standalone, L"AntGet.exe", hex), "parse standalone .sha256 file");
    ASSERT_TRUE(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
                "standalone hash exact match");

    /* File streaming SHA-256 */
    wchar_t tmp_dir[MAX_PATH], tmp_file[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp_dir);
    swprintf(tmp_file, MAX_PATH, L"%lsant_sha256_test.tmp", tmp_dir);
    HANDLE h = CreateFileW(tmp_file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, "abc", 3, &w, NULL);
        CloseHandle(h);
    }
    ASSERT_TRUE(ant_sha256_file(tmp_file, digest), "ant_sha256_file succeeds");
    ant_sha256_to_hex(digest, hex);
    ASSERT_TRUE(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                "ant_sha256_file digest matches");
    DeleteFileW(tmp_file);
}

static void test_updater_semver(void) {
    AntSemVer v;
    ASSERT_TRUE(ant_version_parse(L"1.3", &v) && v.major == 1 && v.minor == 3 && v.patch == 0 && !v.is_prerelease,
                "parse 2-part version 1.3");
    ASSERT_TRUE(ant_version_parse(L"v1.4.2", &v) && v.major == 1 && v.minor == 4 && v.patch == 2,
                "parse prefixed v1.4.2");
    ASSERT_TRUE(ant_version_parse(L"V2.0.0-beta.2+20261128", &v) && v.major == 2 && v.is_prerelease &&
                wcscmp(v.prerelease, L"beta.2") == 0,
                "parse prerelease + build meta");
    ASSERT_TRUE(!ant_version_parse(L"invalid", &v), "reject non-version string");
    ASSERT_TRUE(!ant_version_parse(L"v1.2-", &v), "reject dangling hyphen");

    ASSERT_TRUE(ant_version_is_newer(L"1.3", L"v1.3.1"), "1.3.1 > 1.3");
    ASSERT_TRUE(ant_version_is_newer(L"1.3", L"v1.4.0"), "1.4.0 > 1.3");
    ASSERT_TRUE(!ant_version_is_newer(L"1.3", L"v1.3.0"), "1.3.0 == 1.3");
    ASSERT_TRUE(!ant_version_is_newer(L"1.4.0", L"v1.3.9"), "1.3.9 < 1.4.0");
    ASSERT_TRUE(ant_version_is_newer(L"1.4.0-rc.1", L"v1.4.0"), "stable > prerelease");
    ASSERT_TRUE(!ant_version_is_newer(L"1.4.0", L"v1.4.0-rc.1"), "prerelease < stable");
    ASSERT_TRUE(ant_version_is_newer(L"1.4.0-beta.2", L"v1.4.0-beta.10"), "numeric prerelease precedence");
}

static void test_updater_json_and_pe(void) {
    const char *sample_json =
        "{\n"
        "  \"tag_name\": \"v1.4.0\",\n"
        "  \"name\": \"AntGet v1.4.0\",\n"
        "  \"draft\": false,\n"
        "  \"prerelease\": false,\n"
        "  \"published_at\": \"2026-11-28T10:20:30Z\",\n"
        "  \"html_url\": \"https://github.com/TonyWoo/AntDownloadManager/releases/tag/v1.4.0\",\n"
        "  \"body\": \"### \\u65b0\\u7279\\u6027\\n- \\u652f\\u6301\\u81ea\\u52a8\\u66f4\\u65b0 \\ud83d\\ude80\\n- \\\"quote\\\" & slash \\/ ok\",\n"
        "  \"assets\": [\n"
        "    {\"name\": \"AntGet-Setup.exe\", \"size\": 999, \"browser_download_url\": \"https://example.com/setup.exe\"},\n"
        "    {\"name\": \"antget-cli.exe\", \"size\": 123456, \"digest\": \"sha256:E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855\", \"browser_download_url\": \"https://example.com/antget-cli.exe\"},\n"
        "    {\"name\": \"AntGet.exe\", \"size\": 456789, \"digest\": \"sha256:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD\", \"browser_download_url\": \"https://example.com/AntGet.exe\"},\n"
        "    {\"name\": \"SHA256SUMS.txt\", \"size\": 80, \"browser_download_url\": \"https://example.com/SHA256SUMS.txt\"}\n"
        "  ]\n"
        "}";

    AntReleaseInfo info;
    ASSERT_TRUE(ant_updater_parse_release_json(sample_json, &info), "parse GitHub release JSON");
    ASSERT_TRUE(wcscmp(info.tag_name, L"v1.4.0") == 0, "tag_name parsed");
    ASSERT_TRUE(wcscmp(info.published_at, L"2026-11-28") == 0, "published_at date trimmed");
    ASSERT_TRUE(wcscmp(info.asset_name, L"AntGet.exe") == 0, "prefer exact AntGet.exe asset over Setup and antget-cli.exe");
    ASSERT_TRUE(info.asset_size == 456789, "asset size parsed");
    ASSERT_TRUE(strcmp(info.asset_sha256, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                "GitHub asset digest parsed and lowercased");
    ASSERT_TRUE(wcscmp(info.cli_asset_name, L"antget-cli.exe") == 0, "companion antget-cli.exe asset parsed");
    ASSERT_TRUE(info.cli_asset_size == 123456, "companion CLI asset size parsed");
    ASSERT_TRUE(strcmp(info.cli_asset_sha256, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
                "companion CLI digest parsed and lowercased");
    ASSERT_TRUE(wcscmp(info.checksum_asset_name, L"SHA256SUMS.txt") == 0, "companion SHA256SUMS.txt detected");
    ASSERT_TRUE(wcsstr(info.release_notes, L"新特性\r\n") != NULL, "Unicode \\uXXXX and CRLF normalization");
    ASSERT_TRUE(wcsstr(info.release_notes, L"\"quote\" & slash / ok") != NULL, "JSON escapes decoded");

    /* PE header validation: own test_core.exe must pass, HTML temp file must fail */
    wchar_t self_exe[MAX_PATH] = {0};
    GetModuleFileNameW(NULL, self_exe, MAX_PATH);
    ASSERT_TRUE(ant_updater_validate_pe_file(self_exe), "valid PE executable passes validation");

    wchar_t tmp_dir[MAX_PATH], html_file[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp_dir);
    swprintf(html_file, MAX_PATH, L"%lsant_fake_html.tmp", tmp_dir);
    HANDLE h = CreateFileW(html_file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        const char *html = "<html><body>404 Not Found - Not a PE executable at all, padded past 128 bytes....................................................</body></html>";
        DWORD w = 0;
        WriteFile(h, html, (DWORD)strlen(html), &w, NULL);
        CloseHandle(h);
    }
    ASSERT_TRUE(!ant_updater_validate_pe_file(html_file), "HTML payload rejected by PE validator");
    DeleteFileW(html_file);
}

static int run_update_cli(const char *api_url_u8, const char *cur_ver_u8, const char *out_exe_u8) {
    ant_engine_init();
    wchar_t api_url[ANT_MAX_URL], cur_ver[64], out_exe[MAX_PATH];
    ant_utf8_to_wide(api_url_u8, api_url, ANT_MAX_URL);
    ant_utf8_to_wide(cur_ver_u8, cur_ver, 64);
    ant_utf8_to_wide(out_exe_u8, out_exe, MAX_PATH);

    AntUpdateCheckResult chk;
    ant_updater_check_sync(api_url, cur_ver, &chk);
    printf("CHECK err=%d http=%lu has_update=%d tag=%ls\n",
           (int)chk.error, (unsigned long)chk.http_status, chk.has_update ? 1 : 0, chk.info.tag_name);
    if (chk.error != ANT_UPD_OK) {
        ant_engine_shutdown();
        return 10 + (int)chk.error;
    }
    if (!chk.has_update) {
        ant_engine_shutdown();
        return 0;
    }

    AntUpdateDownloadCtrl ctrl;
    ant_updater_ctrl_init(&ctrl);
    AntUpdateDownloadResult dl;
    ant_updater_download_sync(&chk.info, out_exe, &ctrl, NULL, NULL, &dl);
    ant_updater_ctrl_destroy(&ctrl);
    printf("DOWNLOAD err=%d http=%lu verified=%d cli_verified=%d\n",
           (int)dl.error, (unsigned long)dl.http_status,
           dl.checksum_verified ? 1 : 0,
           dl.cli_checksum_verified ? 1 : 0);
    if (dl.staged_cli_path[0]) {
        printf("CLI_STAGED %ls\n", dl.staged_cli_path);
    }
    ant_engine_shutdown();
    return (dl.error == ANT_UPD_OK) ? 0 : (20 + (int)dl.error);
}

static void test_json_and_media_detect(void) {
    /* 1. JSON parser: nested object, arrays, unicode escapes + surrogate pair, numbers */
    const char *sample_json =
        "{\"title\":\"\\u6d4b\\u8bd5 \\uD83D\\uDE80\",\"duration\":125.5,\"is_live\":false,"
        "\"formats\":[{\"height\":1080,\"width\":1920,\"filesize\":420000000,\"vcodec\":\"avc1\",\"acodec\":\"none\"},"
        "{\"height\":720,\"tbr\":1500.25}],\"meta\":null}";
    AntJsonVal *root = ant_json_parse(sample_json, strlen(sample_json), NULL, 0);
    ASSERT_TRUE(root != NULL && root->type == ANT_JSON_OBJECT, "json parse root object");

    wchar_t wtitle[128];
    ASSERT_TRUE(ant_json_get_wstr(root, "title", wtitle, 128), "json wide string decode");
    ASSERT_TRUE(wcsstr(wtitle, L"测试") != NULL, "json unicode \\uXXXX decoded to UTF-16");

    const AntJsonVal *vdur = ant_json_obj_get(root, "duration");
    ASSERT_TRUE(vdur && vdur->type == ANT_JSON_NUMBER && vdur->num > 125.4 && vdur->num < 125.6, "json float");
    bool live = true;
    ASSERT_TRUE(ant_json_get_bool(root, "is_live", &live) && !live, "json bool false");
    const AntJsonVal *fmts = ant_json_obj_get(root, "formats");
    ASSERT_TRUE(fmts && fmts->type == ANT_JSON_ARRAY && fmts->count == 2, "json formats array");
    uint64_t fsz = 0;
    ASSERT_TRUE(ant_json_get_u64(fmts->items[0], "filesize", &fsz) && fsz == 420000000ULL,
                "json u64 filesize");
    ant_json_free(root);

    /* Reject malformed JSON */
    ASSERT_TRUE(ant_json_parse("{\"a\":1", 6, NULL, 0) == NULL, "json reject unclosed object");

    /* 2. Media detect & URL canonicalization */
    wchar_t canon[ANT_MAX_URL];
    ant_media_canonicalize_url(L"https://www.bilibili.com/zh-Hans/video/BV1xx411c7mD?p=2", canon, ANT_MAX_URL);
    ASSERT_TRUE(wcscmp(canon, L"https://www.bilibili.com/video/BV1xx411c7mD?p=2") == 0,
                "canonicalize Bilibili locale prefix");

    ant_media_canonicalize_url(
        L"https://www.youtube.com/redirect?q=https%3A%2F%2Fwww.bilibili.com%2Fvideo%2FBV1xx411c7mD",
        canon, ANT_MAX_URL);
    ASSERT_TRUE(wcscmp(canon, L"https://www.bilibili.com/video/BV1xx411c7mD") == 0,
                "unwrap YouTube redirect");

    AntMediaDetectInfo di;
    ASSERT_TRUE(ant_media_detect(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PL12345", &di),
                "detect YouTube video with playlist");
    ASSERT_TRUE(di.kind == ANT_MEDIA_SITE && di.is_youtube && di.has_playlist_ref &&
                wcsstr(di.playlist_url, L"list=PL12345") != NULL,
                "extract YouTube playlist ref");

    ASSERT_TRUE(ant_media_detect(L"https://www.bilibili.com/video/BV1xx411c7mD", &di),
                "detect Bilibili multi-P candidate");
    ASSERT_TRUE(di.kind == ANT_MEDIA_SITE && di.is_bilibili && di.is_bilibili_multi_p &&
                wcscmp(di.bilibili_bvid, L"BV1xx411c7mD") == 0,
                "Bilibili without ?p= flagged as multi-P candidate");

    ASSERT_TRUE(ant_media_detect(L"https://www.bilibili.com/video/BV1xx411c7mD?p=3", &di),
                "detect Bilibili specific part");
    ASSERT_TRUE(di.bilibili_part_index == 3 && !di.is_bilibili_multi_p && di.has_playlist_ref,
                "Bilibili ?p=3 parsed with set ref");

    ASSERT_TRUE(ant_media_detect(L"https://cdn.example.com/live/master.m3u8?token=1", &di) &&
                di.kind == ANT_MEDIA_HLS, "detect M3U8 HLS");
    ASSERT_TRUE(ant_media_detect(L"https://cdn.example.com/video.mp4", &di) &&
                di.kind == ANT_MEDIA_DIRECT, "detect direct mp4");

    const AntProtocolHandler *h_hls = ant_protocol_find_for_uri(L"https://cdn.example.com/live/master.m3u8");
    ASSERT_TRUE(h_hls && h_hls->id == ANT_PROTO_HLS, "protocol registry routes .m3u8 to HLS plugin");
}

static void test_m3u8_parser_and_aes(void) {
    /* 1. Master playlist with vertical video short-edge + separate audio group */
    const char *master_txt =
        "#EXTM3U\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Main\",DEFAULT=YES,URI=\"audio/index.m3u8\"\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1080x1920,AUDIO=\"aac\"\n"
        "hi/video.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=480x854,AUDIO=\"aac\"\n"
        "lo/video.m3u8\n";
    AntHlsMaster master;
    ASSERT_TRUE(ant_hls_is_master(master_txt), "detect master playlist");
    ASSERT_TRUE(ant_hls_parse_master(master_txt, "https://cdn.example.com/s/master.m3u8", &master),
                "parse master playlist");
    ASSERT_TRUE(master.variant_count == 2, "2 variants parsed");
    ASSERT_TRUE(strcmp(master.variants[0].label, "1080p") == 0 && master.variants[0].short_edge == 1080,
                "vertical 1080x1920 uses short edge 1080p");
    ASSERT_TRUE(master.variants[0].has_separate_audio &&
                strcmp(master.variants[0].audio_uri, "https://cdn.example.com/s/audio/index.m3u8") == 0,
                "resolved separate audio URI");
    ant_hls_estimate_variant_sizes(&master, 100.0);
    ASSERT_TRUE(master.variants[0].est_bytes == 50000000ULL, "estimated bytes = 4Mbps * 100s / 8 = 50MB");

    /* 2. Media playlist with #EXT-X-MAP BYTERANGE and sequential #EXT-X-BYTERANGE */
    const char *media_txt =
        "#EXTM3U\n"
        "#EXT-X-VERSION:7\n"
        "#EXT-X-TARGETDURATION:8\n"
        "#EXT-X-MEDIA-SEQUENCE:1\n"
        "#EXT-X-MAP:URI=\"main.mp4\",BYTERANGE=\"1118@0\"\n"
        "#EXTINF:7.5,\n"
        "#EXT-X-BYTERANGE:1000@1118\n"
        "main.mp4\n"
        "#EXTINF:8.0,\n"
        "#EXT-X-BYTERANGE:2000\n"
        "main.mp4\n"
        "#EXT-X-ENDLIST\n";
    AntHlsMedia media;
    ASSERT_TRUE(ant_hls_parse_media(media_txt, "https://cdn.example.com/v/prog.m3u8", &media),
                "parse media playlist");
    ASSERT_TRUE(media.endlist && media.segment_count == 2, "VOD endlist and 2 segments");
    ASSERT_TRUE(media.init_map.present && media.init_map.has_byterange &&
                media.init_map.range_len == 1118 && media.init_map.range_offset == 0,
                "EXT-X-MAP BYTERANGE parsed");
    ASSERT_TRUE(media.segments[1].has_byterange && media.segments[1].range_len == 2000 &&
                media.segments[1].range_offset == 2118,
                "sequential BYTERANGE offset inherited from previous segment");
    ant_hls_media_free(&media);

    /* 3. Widevine DRM detection */
    const char *drm_txt =
        "#EXTM3U\n"
        "#EXT-X-KEY:METHOD=SAMPLE-AES-CTR,URI=\"data:text/plain;base64,AA==\",KEYFORMAT=\"urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed\"\n"
        "#EXTINF:4.0,\nseg0.m4s\n#EXT-X-ENDLIST\n";
    ASSERT_TRUE(ant_hls_parse_media(drm_txt, "https://cdn.example.com/drm.m3u8", &media) && media.has_drm,
                "Widevine SAMPLE-AES-CTR detected as DRM");
    ant_hls_media_free(&media);

    /* 4. CNG (bcrypt.dll) AES-128-CBC encrypt/decrypt roundtrip */
    const uint8_t key[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
    uint8_t iv[16];
    ant_hls_seq_to_iv(42, iv);
    ASSERT_TRUE(iv[15] == 42 && iv[0] == 0, "big-endian sequence IV");
    const char *plain = "AntGet pure-C11 Windows CNG AES-128-CBC HLS segment payload!";
    uint8_t cipher[128] = {0}, dec[128] = {0};
    size_t clen = 0, dlen = 0;
    ASSERT_TRUE(ant_hls_aes128_cbc_encrypt(key, iv, (const uint8_t *)plain, strlen(plain), cipher, sizeof(cipher), &clen),
                "CNG AES-128-CBC encrypt");
    ASSERT_TRUE(ant_hls_aes128_cbc_decrypt(key, iv, cipher, clen, dec, &dlen),
                "CNG AES-128-CBC decrypt");
    ASSERT_TRUE(dlen == strlen(plain) && memcmp(dec, plain, dlen) == 0,
                "CNG AES-128-CBC roundtrip exact match");
}

static int run_hls_probe_cli(const char *url_u8) {
    ant_engine_init();
    wchar_t wurl[ANT_MAX_URL];
    ant_utf8_to_wide(url_u8, wurl, ANT_MAX_URL);
    AntHlsProbeInfo info;
    wchar_t err[256] = {0};
    bool ok = ant_hls_probe_url(wurl, NULL, &info, err, 256);
    ant_engine_shutdown();
    if (!ok) {
        fprintf(stderr, "HLS probe failed: %ls\n", err);
        return 1;
    }
    printf("MASTER=%d VARIANTS=%d LIVE=%d DRM=%d DUR=%.1f TOP=%s:%llu\n",
           info.is_master ? 1 : 0, info.master.variant_count,
           info.is_live ? 1 : 0, info.has_drm ? 1 : 0,
           info.duration_secs,
           info.master.variant_count > 0 ? info.master.variants[0].label : "direct",
           (unsigned long long)(info.master.variant_count > 0 ? info.master.variants[0].est_bytes : 0));
    return 0;
}

static int run_hls_live_cli(const char *url_u8, const char *out_path_u8, int record_ms) {
    ant_engine_init();
    wchar_t wurl[ANT_MAX_URL], wfull[MAX_PATH], wdir[MAX_PATH], wfile[MAX_PATH];
    ant_utf8_to_wide(url_u8, wurl, ANT_MAX_URL);
    ant_utf8_to_wide(out_path_u8, wfull, MAX_PATH);
    ant_wstrcpy(wdir, MAX_PATH, wfull);
    wchar_t *sl = wcsrchr(wdir, L'\\');
    if (!sl) sl = wcsrchr(wdir, L'/');
    if (sl) {
        ant_wstrcpy(wfile, MAX_PATH, sl + 1);
        *sl = L'\0';
    } else {
        ant_wstrcpy(wdir, MAX_PATH, L".");
        ant_wstrcpy(wfile, MAX_PATH, wfull);
    }

    AntTask *t = ant_task_create(1, wurl, wdir, wfile, 4, 0, NULL);
    t->is_live = true;
    ant_engine_start_task(t);

    ULONGLONG start = GetTickCount64();
    bool stopped = false;
    while (GetTickCount64() - start < 20000) {
        AntTaskSnapshot snap;
        ant_task_capture_snapshot(t, &snap);
        if (!stopped && snap.status == TASK_RECORDING &&
            (int)(GetTickCount64() - start) >= record_ms && snap.downloaded_bytes > 0) {
            ant_engine_stop_and_save_task(t);
            stopped = true;
        }
        if (snap.status == TASK_COMPLETED || snap.status == TASK_ERROR) break;
        Sleep(100);
    }

    ant_engine_stop_and_wait(t);
    int rc = (t->status == TASK_COMPLETED) ? 0 : 1;
    if (rc != 0) fprintf(stderr, "HLS live failed: status=%d err=%ls\n", t->status, t->error_msg);
    ant_task_destroy(t);
    ant_engine_shutdown();
    return rc;
}

static void test_media_probe_and_ytdlp_parsers(void) {
    /* 1. Quality aggregation with vertical short-edge + DASH audio addition */
    const char *yt_json =
        "{\"title\":\"Vertical Demo\",\"duration\":100.0,\"width\":1080,\"height\":1920,"
        "\"extractor_key\":\"BiliBili\",\"live_status\":\"not_live\","
        "\"formats\":["
        "{\"vcodec\":\"none\",\"acodec\":\"mp4a\",\"abr\":128.0,\"filesize\":2000000},"
        "{\"vcodec\":\"avc1\",\"acodec\":\"none\",\"width\":1080,\"height\":1920,\"tbr\":4000.0,\"filesize\":50000000},"
        "{\"vcodec\":\"avc1\",\"acodec\":\"none\",\"width\":720,\"height\":1280,\"tbr\":2000.0,\"filesize_approx\":25000000},"
        "{\"vcodec\":\"avc1\",\"acodec\":\"mp4a\",\"width\":480,\"height\":854,\"tbr\":1000.0,\"filesize\":12000000}"
        "]}";
    AntJsonVal *root = ant_json_parse(yt_json, strlen(yt_json), NULL, 0);
    ASSERT_TRUE(root != NULL, "parse mock yt-dlp json");
    AntMediaProbeResult pr;
    memset(&pr, 0, sizeof(pr));
    ant_media_extract_qualities_from_json(root, &pr);
    ASSERT_TRUE(pr.is_vertical, "vertical video detected");
    ASSERT_TRUE(pr.quality_count == 4, "3 video tiers + 1 audio-only tier");
    ASSERT_TRUE(wcscmp(pr.qualities[0].label, L"1080p") == 0 && pr.qualities[0].est_bytes == 52000000ULL,
                "1080p DASH adds best audio size (50MB + 2MB = 52MB)");
    ASSERT_TRUE(wcscmp(pr.qualities[1].label, L"720p") == 0 && pr.qualities[1].est_bytes == 27000000ULL,
                "720p DASH adds best audio size (25MB + 2MB = 27MB)");
    ASSERT_TRUE(wcscmp(pr.qualities[2].label, L"480p") == 0 && pr.qualities[2].est_bytes == 12000000ULL,
                "480p muxed keeps own filesize (12MB)");
    ASSERT_TRUE(pr.qualities[3].audio_only && pr.qualities[3].est_bytes == 2000000ULL,
                "audio-only tier reports 2MB");
    ASSERT_TRUE(wcsstr(pr.qualities[0].format_selector, L"width<=1080") != NULL,
                "vertical video format selector uses width<=1080");
    ant_json_free(root);

    /* 2. Playlist / Bilibili multi-P entries extraction */
    const char *pl_json =
        "{\"_type\":\"playlist\",\"title\":\"Course Series\",\"extractor_key\":\"BiliBili\","
        "\"entries\":["
        "{\"title\":\"P1 Intro\",\"duration\":300.0,\"webpage_url\":\"https://www.bilibili.com/video/BV1xx?p=1\"},"
        "{\"title\":\"P2 Deep Dive\",\"duration\":620.0,\"webpage_url\":\"https://www.bilibili.com/video/BV1xx?p=2\"}"
        "]}";
    root = ant_json_parse(pl_json, strlen(pl_json), NULL, 0);
    memset(&pr, 0, sizeof(pr));
    ASSERT_TRUE(ant_media_extract_entries_from_json(root, L"https://www.bilibili.com/video/BV1xx", &pr),
                "extract playlist entries");
    ASSERT_TRUE(pr.kind == ANT_PROBE_PLAYLIST && pr.entry_count == 2, "2 entries extracted");
    ASSERT_TRUE(wcscmp(pr.entries[1].title, L"P2 Deep Dive") == 0 && pr.entries[1].index == 2,
                "entry 2 title and index match");
    ant_media_probe_free(&pr);
    ant_json_free(root);

    /* 3. Error classification */
    AntMediaErrorCode ec = ANT_MERR_OK;
    wchar_t emsg[256];
    ant_media_classify_error("ERROR: Sign in to confirm you're not a bot", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_NEED_VERIFY, "classify bot verification error");
    ant_media_classify_error("ERROR: This video is DRM protected", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_DRM, "classify DRM error");
    ant_media_classify_error("ERROR: HTTP Error 429: Too Many Requests", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_RATE_LIMITED, "classify HTTP 429 error");

    /* 4. yt-dlp progress template & final path parsing */
    AntYtdlpProgress yp;
    ASSERT_TRUE(ant_ytdlp_parse_progress_line("ANTP|10485760|52428800|NA|2097152.5|20", &yp),
                "parse ANTP progress line");
    ASSERT_TRUE(yp.has_downloaded && yp.downloaded_bytes == 10485760ULL &&
                yp.has_total && yp.total_bytes == 52428800ULL &&
                yp.has_speed && yp.speed_bps > 2097152.0 && yp.eta_secs == 20,
                "ANTP fields accurate");
    wchar_t fpath[MAX_PATH];
    ASSERT_TRUE(ant_ytdlp_parse_final_path_line("ANTF|C:\\Downloads\\测试视频.mp4\r\n", fpath, MAX_PATH),
                "parse ANTF final UTF-8 path");
    ASSERT_TRUE(wcscmp(fpath, L"C:\\Downloads\\测试视频.mp4") == 0, "ANTF UTF-8 wide path exact");

    /* 5. Protocol registry routes YouTube to YTDLP */
    const AntProtocolHandler *h_yt = ant_protocol_find_for_uri(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ");
    ASSERT_TRUE(h_yt && h_yt->id == ANT_PROTO_YTDLP, "protocol registry routes YouTube to YTDLP plugin");

    /* 6. Original video filename sanitization, surrogate safety, reserved names & audio ext */
    wchar_t fn_out[MAX_PATH];
    ant_media_build_suggested_filename(L"  YouTube: How to Build? *100%* <Fast>  ", L"dQw4w9WgXcQ", L"mp4", fn_out, MAX_PATH);
    ASSERT_TRUE(wcscmp(fn_out, L"YouTube_ How to Build_ _100%_ _Fast_.mp4") == 0,
                "sanitize illegal chars and trim spaces in video title");

    ant_media_build_suggested_filename(L"...", L"dQw4w9WgXcQ", L"mp4", fn_out, MAX_PATH);
    ASSERT_TRUE(wcscmp(fn_out, L"dQw4w9WgXcQ.mp4") == 0,
                "dots-only title falls back to video ID rather than download.bin");

    ant_media_build_suggested_filename(L"CON", L"fallback", L"mp4", fn_out, MAX_PATH);
    ASSERT_TRUE(wcscmp(fn_out, L"_CON.mp4") == 0, "Windows reserved device name prefixed with _");

    wchar_t emoji_title[200];
    for (int i = 0; i < 139; i++) emoji_title[i] = L'A';
    emoji_title[139] = 0xD83D; /* UTF-16 high surrogate at boundary 140 */
    emoji_title[140] = 0xDE00;
    emoji_title[141] = L'\0';
    ant_media_build_suggested_filename(emoji_title, L"id1", L"mp4", fn_out, MAX_PATH);
    size_t fn_len = wcslen(fn_out);
    ASSERT_TRUE(fn_len == 143 && fn_out[138] == L'A' && fn_out[139] == L'.',
                "UTF-16 surrogate pair is not split at truncation boundary");

    /* 7. yt-dlp strip_media_ext & % template escaping */
    wchar_t stem[MAX_PATH], esc[MAX_PATH * 2];
    ant_ytdlp_strip_media_ext(L"AntGet v1.4 Release.mp4", stem, MAX_PATH);
    ASSERT_TRUE(wcscmp(stem, L"AntGet v1.4 Release") == 0, "strip known .mp4 ext");
    ant_ytdlp_strip_media_ext(L"Node.js 2026 Tutorial", stem, MAX_PATH);
    ASSERT_TRUE(wcscmp(stem, L"Node.js 2026 Tutorial") == 0, "preserve non-media .js segment in title");
    ant_ytdlp_escape_output_template(L"100% Real %(title)s", esc, MAX_PATH * 2);
    ASSERT_TRUE(wcscmp(esc, L"100%% Real %%(title)s") == 0, "escape % to %% for yt-dlp -o template");

    /* 8. Single-entry playlist with full formats keeps original video title */
    const char *single_pl_json =
        "{\"_type\":\"playlist\",\"title\":\"Wrapper\",\"entries\":[{"
        "\"id\":\"abc12345678\",\"title\":\"Original YouTube Title 100%\",\"duration\":120.0,"
        "\"extractor_key\":\"Youtube\",\"formats\":[{\"vcodec\":\"none\",\"acodec\":\"mp4a\",\"abr\":128.0}]"
        "}]}";
    root = ant_json_parse(single_pl_json, strlen(single_pl_json), NULL, 0);
    ASSERT_TRUE(root != NULL, "parse single-entry playlist json");
    memset(&pr, 0, sizeof(pr));
    ASSERT_TRUE(!ant_media_extract_entries_from_json(root, L"https://www.youtube.com/watch?v=abc12345678", &pr),
                "single-entry playlist with formats resolves as single video");
    ASSERT_TRUE(pr.kind == ANT_PROBE_VIDEO &&
                wcscmp(pr.suggested_filename, L"Original YouTube Title 100%.m4a") == 0,
                "audio-only single entry uses original title with .m4a");
    ant_json_free(root);
}

static void test_cookie_util_and_errors(void) {
    /* 1. Netscape parsing with UTF-8 BOM, #HttpOnly_, session + future + expired cookies */
    const char *netscape_bom =
        "\xEF\xBB\xBF# Netscape HTTP Cookie File\r\n"
        "#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t4102444800\tSID\tabc123\r\n"
        ".bilibili.com\tTRUE\t/\tFALSE\t0\tSESSDATA\txyz789\r\n"
        ".x.com\tTRUE\t/\tTRUE\t1000\told_tok\tstale\r\n";
    AntCookieInspection info;
    ASSERT_TRUE(ant_cookie_inspect_text(netscape_bom, strlen(netscape_bom), &info),
                "inspect valid Netscape text with BOM & HttpOnly");
    ASSERT_TRUE(info.valid && info.format == ANT_COOKIE_FMT_NETSCAPE, "format detected as Netscape");
    ASSERT_TRUE(info.total_entries == 3 && info.active_entries == 2 && info.expired_entries == 1,
                "active=2 (session + future), expired=1");
    ASSERT_TRUE(info.has_youtube && info.has_bilibili && info.has_x,
                "detected youtube.com, bilibili.com, and x.com");

    /* 2. Cookie-Editor JSON array parsing + conversion to canonical Netscape file */
    const char *json_cookies =
        "["
        "{\"domain\":\".youtube.com\",\"hostOnly\":false,\"httpOnly\":true,\"secure\":true,"
        "\"path\":\"/\",\"expirationDate\":4102444800.5,\"name\":\"HSID\",\"value\":\"v1\"},"
        "{\"domain\":\"www.douyin.com\",\"hostOnly\":true,\"httpOnly\":false,\"secure\":false,"
        "\"path\":\"/\",\"name\":\"ttwid\",\"value\":\"v2\"}"
        "]";
    ASSERT_TRUE(ant_cookie_inspect_text(json_cookies, strlen(json_cookies), &info),
                "inspect Cookie-Editor JSON array");
    ASSERT_TRUE(info.valid && info.format == ANT_COOKIE_FMT_JSON && info.total_entries == 2,
                "JSON cookie count == 2");
    ASSERT_TRUE(info.has_youtube && info.has_douyin, "detected youtube + douyin from JSON");

    /* 3. Invalid inputs rejected */
    ASSERT_TRUE(!ant_cookie_inspect_text("https://www.youtube.com/watch?v=123", 35, &info),
                "reject plain URL as invalid cookie text");
    ASSERT_TRUE(!ant_cookie_inspect_text("", 0, &info), "reject empty cookie text");

    /* 4. Multi-site merge & deduplication into temp file */
    wchar_t tmp_dir[MAX_PATH] = {0}, dest_path[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmp_dir);
    swprintf(dest_path, MAX_PATH, L"%lsantget_cookie_test_%lu.txt", tmp_dir, (unsigned long)GetCurrentProcessId());
    DeleteFileW(dest_path);

    AntCookieInspection after;
    wchar_t err[128] = {0};
    ASSERT_TRUE(ant_cookie_import_text_to_file(json_cookies, strlen(json_cookies), dest_path,
                                               true, &after, err, 128),
                "import JSON cookies to Netscape file");
    ASSERT_TRUE(after.total_entries == 2 && after.has_youtube && after.has_douyin,
                "first import has youtube + douyin");

    /* Verify file on disk parses back as Netscape */
    ASSERT_TRUE(ant_cookie_inspect_file(dest_path, &info) &&
                info.format == ANT_COOKIE_FMT_NETSCAPE && info.total_entries == 2,
                "written file re-inspects as canonical Netscape");

    /* Merge Bilibili + updated youtube HSID without duplicating keys */
    const char *more_netscape =
        "#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t4102444800\tHSID\tupdated_v1\r\n"
        ".bilibili.com\tTRUE\t/\tFALSE\t4102444800\tSESSDATA\tbili_cookie\r\n";
    ASSERT_TRUE(ant_cookie_import_text_to_file(more_netscape, strlen(more_netscape), dest_path,
                                               true, &after, err, 128),
                "merge additional Netscape cookies");
    ASSERT_TRUE(after.total_entries == 3 && after.has_youtube && after.has_douyin && after.has_bilibili,
                "merge updated HSID in-place (3 unique entries) and preserved douyin + added bilibili");

    /* Non-merge overwrite replaces instead of merging */
    ASSERT_TRUE(ant_cookie_import_text_to_file(more_netscape, strlen(more_netscape), dest_path,
                                               false, &after, err, 128),
                "overwrite mode replaces previous cookies");
    ASSERT_TRUE(after.total_entries == 2 && !after.has_douyin,
                "overwrite replaced old cookies");
    DeleteFileW(dest_path);

    /* 5. Windows Chromium DB lock & DPAPI error classification */
    AntMediaErrorCode ec = ANT_MERR_OK;
    wchar_t emsg[256];
    ant_media_classify_error("ERROR: Could not copy Chrome cookie database", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_COOKIE_BROWSER_FAIL, "classify Chrome cookie DB lock");
    ant_media_classify_error("WARNING: Failed to decrypt with DPAPI", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_COOKIE_BROWSER_FAIL, "classify DPAPI decryption failure");
    ant_media_classify_error("ERROR: App-Bound Encryption prevents cookie decryption", &ec, emsg, 256);
    ASSERT_TRUE(ec == ANT_MERR_COOKIE_BROWSER_FAIL, "classify App-Bound Encryption failure");
}

static int run_ytdlp_mock_cli(const char *mode, const char *mock_tool_u8, const char *url_u8, const char *dir_u8) {
    ant_engine_init();
    AntSidecarConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    ant_utf8_to_wide(mock_tool_u8, cfg.custom_paths[ANT_TOOL_YTDLP], MAX_PATH);
    ant_sidecar_configure(&cfg);

    wchar_t wurl[ANT_MAX_URL];
    ant_utf8_to_wide(url_u8, wurl, ANT_MAX_URL);

    if (strcmp(mode, "--ytdlp-mock-probe") == 0) {
        AntMediaProbeResult pr;
        bool ok = ant_media_probe(wurl, false, NULL, &pr);
        if (!ok) {
            fprintf(stderr, "Mock probe failed: code=%d msg=%ls\n", pr.err_code, pr.err_msg);
            ant_media_probe_free(&pr);
            ant_engine_shutdown();
            return 1;
        }
        printf("KIND=%d QUALS=%d ENTRIES=%d LIVE=%d TITLE=%ls TOP=%ls:%llu\n",
               (int)pr.kind, pr.quality_count, pr.entry_count, pr.is_live ? 1 : 0,
               pr.title,
               pr.quality_count > 0 ? pr.qualities[0].label : L"-",
               (unsigned long long)(pr.quality_count > 0 ? pr.qualities[0].est_bytes : 0));
        ant_media_probe_free(&pr);
        ant_engine_shutdown();
        return 0;
    }

    wchar_t wdir[MAX_PATH];
    ant_utf8_to_wide(dir_u8, wdir, MAX_PATH);
    AntTask *t = ant_task_create(1, wurl, wdir, L"mock_video.mp4", 4, 0, NULL);
    if (strcmp(mode, "--ytdlp-mock-live") == 0) {
        t->is_live = true;
    } else {
        ant_wstrcpy(t->format_selector, 128, L"bv*[height<=1080]+ba/b");
    }
    ant_engine_start_task(t);

    ULONGLONG start = GetTickCount64();
    bool stopped = false;
    while (GetTickCount64() - start < 20000) {
        AntTaskSnapshot snap;
        ant_task_capture_snapshot(t, &snap);
        if (t->is_live && !stopped && snap.status == TASK_RECORDING && (GetTickCount64() - start) >= 800) {
            ant_engine_stop_and_save_task(t);
            stopped = true;
        }
        if (snap.status == TASK_COMPLETED || snap.status == TASK_ERROR) break;
        Sleep(100);
    }

    ant_engine_stop_and_wait(t);
    int rc = (t->status == TASK_COMPLETED) ? 0 : 1;
    if (rc == 0) printf("SAVED=%ls BYTES=%llu\n", t->full_path, (unsigned long long)t->total_size);
    else fprintf(stderr, "Mock dl failed: status=%d err=%ls\n", t->status, t->error_msg);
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
    if (argc >= 5 && strcmp(argv[1], "--test-update") == 0) {
        return run_update_cli(argv[2], argv[3], argv[4]);
    }
    if (argc >= 3 && strcmp(argv[1], "--hls-probe") == 0) {
        return run_hls_probe_cli(argv[2]);
    }
    if (argc >= 4 && strcmp(argv[1], "--hls-download") == 0) {
        int threads = (argc >= 5) ? atoi(argv[4]) : 4;
        return run_download_cli(argv[2], argv[3], threads, false);
    }
    if (argc >= 4 && strcmp(argv[1], "--hls-live") == 0) {
        int rec_ms = (argc >= 5) ? atoi(argv[4]) : 1500;
        return run_hls_live_cli(argv[2], argv[3], rec_ms);
    }
    if (argc >= 4 && (strcmp(argv[1], "--ytdlp-mock-probe") == 0 ||
                      strcmp(argv[1], "--ytdlp-mock-dl") == 0 ||
                      strcmp(argv[1], "--ytdlp-mock-live") == 0)) {
        return run_ytdlp_mock_cli(argv[1], argv[2], argv[3], argc >= 5 ? argv[4] : ".");
    }

    test_crc32();
    test_url_parser();
    test_cmdline_parser();
    test_md4_and_ed2k_hash();
    test_sha256();
    test_updater_semver();
    test_updater_json_and_pe();
    test_ed2k_link_and_protocol_registry();
    test_ed2k_peer_pool_and_coverage();
    test_segment_init_and_steal();
    test_meta_roundtrip();
    test_i18n();
    test_json();
    test_task_manager_and_rpc();
    test_ipc_pipe_loopback();
    test_mcp_protocol();
    test_json_and_media_detect();
    test_m3u8_parser_and_aes();
    test_media_probe_and_ytdlp_parsers();
    test_cookie_util_and_errors();

    printf("Unit tests finished: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
