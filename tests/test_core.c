#include "common.h"
#include "util/crc32.h"
#include "util/md4.h"
#include "util/sha256.h"
#include "util/ed2k_link.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include "core/protocol.h"
#include "core/proto_ed2k.h"
#include "core/task.h"
#include "core/storage.h"
#include "core/engine.h"
#include "core/updater.h"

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
        "    {\"name\": \"AntGet.exe\", \"size\": 456789, \"digest\": \"sha256:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD\", \"browser_download_url\": \"https://example.com/AntGet.exe\"},\n"
        "    {\"name\": \"SHA256SUMS.txt\", \"size\": 80, \"browser_download_url\": \"https://example.com/SHA256SUMS.txt\"}\n"
        "  ]\n"
        "}";

    AntReleaseInfo info;
    ASSERT_TRUE(ant_updater_parse_release_json(sample_json, &info), "parse GitHub release JSON");
    ASSERT_TRUE(wcscmp(info.tag_name, L"v1.4.0") == 0, "tag_name parsed");
    ASSERT_TRUE(wcscmp(info.published_at, L"2026-11-28") == 0, "published_at date trimmed");
    ASSERT_TRUE(wcscmp(info.asset_name, L"AntGet.exe") == 0, "prefer exact AntGet.exe asset over Setup");
    ASSERT_TRUE(info.asset_size == 456789, "asset size parsed");
    ASSERT_TRUE(strcmp(info.asset_sha256, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
                "GitHub asset digest parsed and lowercased");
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
    printf("DOWNLOAD err=%d http=%lu verified=%d\n",
           (int)dl.error, (unsigned long)dl.http_status, dl.checksum_verified ? 1 : 0);
    ant_engine_shutdown();
    return (dl.error == ANT_UPD_OK) ? 0 : (20 + (int)dl.error);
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

    printf("Unit tests finished: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
