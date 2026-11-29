#include "common.h"
#include "util/crc32.h"
#include "util/md4.h"
#include "util/ed2k_link.h"
#include "util/url_parser.h"
#include "util/json_min.h"
#include "util/cookie_util.h"
#include "util/media_detect.h"
#include "util/m3u8_parser.h"
#include "util/i18n.h"
#include "core/protocol.h"
#include "core/proto_ed2k.h"
#include "core/proto_hls.h"
#include "core/proto_ytdlp.h"
#include "core/media_probe.h"
#include "core/sidecar.h"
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

static void test_json_and_media_detect(void) {
    /* 1. JSON parser: nested object, arrays, unicode escapes + surrogate pair, numbers */
    const char *sample_json =
        "{\"title\":\"\\u6d4b\\u8bd5 \\uD83D\\uDE80\",\"duration\":125.5,\"is_live\":false,"
        "\"formats\":[{\"height\":1080,\"width\":1920,\"filesize\":420000000,\"vcodec\":\"avc1\",\"acodec\":\"none\"},"
        "{\"height\":720,\"tbr\":1500.25}],\"meta\":null}";
    AntJsonVal *root = ant_json_parse(sample_json, strlen(sample_json));
    ASSERT_TRUE(root != NULL && root->type == ANT_JSON_OBJECT, "json parse root object");

    wchar_t wtitle[128];
    ASSERT_TRUE(ant_json_str_wide(ant_json_get(root, "title"), wtitle, 128), "json wide string decode");
    ASSERT_TRUE(wcsstr(wtitle, L"测试") != NULL, "json unicode \\uXXXX decoded to UTF-16");

    double dur = 0.0;
    ASSERT_TRUE(ant_json_num(ant_json_get(root, "duration"), &dur) && dur > 125.4 && dur < 125.6, "json float");
    bool live = true;
    ASSERT_TRUE(ant_json_bool(ant_json_get(root, "is_live"), &live) && !live, "json bool false");
    const AntJsonVal *fmts = ant_json_get(root, "formats");
    ASSERT_TRUE(fmts && fmts->type == ANT_JSON_ARRAY && fmts->count == 2, "json formats array");
    uint64_t fsz = 0;
    ASSERT_TRUE(ant_json_u64(ant_json_get(ant_json_at(fmts, 0), "filesize"), &fsz) && fsz == 420000000ULL,
                "json u64 filesize");
    ant_json_free(root);

    /* Reject malformed JSON */
    ASSERT_TRUE(ant_json_parse("{\"a\":1", 6) == NULL, "json reject unclosed object");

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
    AntJsonVal *root = ant_json_parse(yt_json, strlen(yt_json));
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
    root = ant_json_parse(pl_json, strlen(pl_json));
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
    test_md4_and_ed2k_hash();
    test_ed2k_link_and_protocol_registry();
    test_ed2k_peer_pool_and_coverage();
    test_segment_init_and_steal();
    test_meta_roundtrip();
    test_i18n();
    test_json_and_media_detect();
    test_m3u8_parser_and_aes();
    test_media_probe_and_ytdlp_parsers();
    test_cookie_util_and_errors();

    printf("Unit tests finished: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
