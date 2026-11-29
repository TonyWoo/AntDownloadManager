#!/usr/bin/env python3
"""
Local offline HLS (M3U8) test server & end-to-end self-test for AntGet:
  1. Master playlist with multiple variants + vertical resolution short-edge + estimated sizes
  2. VOD stream with plain TS segments (multi-threaded download + exact SHA-256 verification)
  3. VOD stream with fMP4 #EXT-X-MAP BYTERANGE + #EXT-X-BYTERANGE segments
  4. DRM-protected playlist (SAMPLE-AES / Widevine) -> must reject cleanly
  5. Dynamic Live stream (no #EXT-X-ENDLIST, growing media sequence) -> record & graceful stop-and-save
Usage:
  python tests/hls_test_server.py --self-test build/test_core.exe
"""
import hashlib
import http.server
import os
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

SEG_COUNT = 12
SEG_PAYLOADS = [
    bytes(((s * 97 + i * 31) & 0xFF) for i in range(16384 + s * 137))
    for s in range(SEG_COUNT)
]
VOD_EXPECTED = b"".join(SEG_PAYLOADS)
VOD_SHA256 = hashlib.sha256(VOD_EXPECTED).hexdigest()

# Combined fMP4 single file for BYTERANGE + EXT-X-MAP test
FMP4_INIT = b"ftypisom" + bytes((i * 13) & 0xFF for i in range(512))
FMP4_SEGS = [bytes(((s * 53 + i * 19) & 0xFF) for i in range(4096)) for s in range(4)]
FMP4_BLOB = FMP4_INIT + b"".join(FMP4_SEGS)
FMP4_SHA256 = hashlib.sha256(FMP4_BLOB).hexdigest()

LIVE_START_TIME = time.monotonic()


def live_seq_count():
    # Start with 3 segments and grow 1 segment every 0.35s
    elapsed = max(0.0, time.monotonic() - LIVE_START_TIME)
    return 3 + int(elapsed / 0.35)


class ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


class HlsHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass

    def _send_bytes(self, data, content_type="application/octet-stream", status=200, extra=None):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/master.m3u8":
            body = (
                "#EXTM3U\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
                "vod_1080.m3u8\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=1500000,RESOLUTION=1280x720\n"
                "vod_720.m3u8\n"
            ).encode("utf-8")
            self._send_bytes(body, "application/vnd.apple.mpegurl")
            return

        if self.path in ("/vod_1080.m3u8", "/vod_720.m3u8"):
            lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:4", "#EXT-X-MEDIA-SEQUENCE:0"]
            for i in range(SEG_COUNT):
                lines.append("#EXTINF:2.500,")
                lines.append(f"seg_{i}.ts")
            lines.append("#EXT-X-ENDLIST")
            self._send_bytes(("\n".join(lines) + "\n").encode("utf-8"), "application/vnd.apple.mpegurl")
            return

        if self.path.startswith("/seg_") and self.path.endswith(".ts"):
            idx = int(self.path[5:-3])
            if 0 <= idx < SEG_COUNT:
                self._send_bytes(SEG_PAYLOADS[idx], "video/mp2t")
                return

        if self.path == "/fmp4.m3u8":
            off = len(FMP4_INIT)
            lines = [
                "#EXTM3U",
                "#EXT-X-VERSION:7",
                "#EXT-X-TARGETDURATION:4",
                "#EXT-X-MEDIA-SEQUENCE:1",
                f'#EXT-X-MAP:URI="main.mp4",BYTERANGE="{len(FMP4_INIT)}@0"',
            ]
            for s in FMP4_SEGS:
                lines.append("#EXTINF:3.000,")
                lines.append(f"#EXT-X-BYTERANGE:{len(s)}@{off}")
                lines.append("main.mp4")
                off += len(s)
            lines.append("#EXT-X-ENDLIST")
            self._send_bytes(("\n".join(lines) + "\n").encode("utf-8"), "application/vnd.apple.mpegurl")
            return

        if self.path == "/main.mp4":
            rng = self.headers.get("Range")
            if rng and rng.startswith("bytes="):
                s_str, e_str = rng[6:].split("-")
                s = int(s_str)
                e = int(e_str) if e_str else len(FMP4_BLOB) - 1
                chunk = FMP4_BLOB[s:e + 1]
                self._send_bytes(
                    chunk,
                    "video/mp4",
                    status=206,
                    extra={"Content-Range": f"bytes {s}-{e}/{len(FMP4_BLOB)}"},
                )
            else:
                self._send_bytes(FMP4_BLOB, "video/mp4")
            return

        if self.path == "/drm.m3u8":
            body = (
                "#EXTM3U\n"
                "#EXT-X-VERSION:6\n"
                "#EXT-X-TARGETDURATION:4\n"
                '#EXT-X-KEY:METHOD=SAMPLE-AES-CTR,URI="data:text/plain;base64,AA==",KEYFORMAT="urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed"\n'
                "#EXTINF:4.0,\n"
                "seg_0.ts\n"
                "#EXT-X-ENDLIST\n"
            ).encode("utf-8")
            self._send_bytes(body, "application/vnd.apple.mpegurl")
            return

        if self.path == "/live.m3u8":
            total = live_seq_count()
            win_start = max(0, total - 5)
            lines = [
                "#EXTM3U",
                "#EXT-X-VERSION:3",
                "#EXT-X-TARGETDURATION:2",
                f"#EXT-X-MEDIA-SEQUENCE:{win_start}",
            ]
            for seq in range(win_start, total):
                lines.append("#EXTINF:1.000,")
                lines.append(f"live_seg_{seq}.ts")
            self._send_bytes(("\n".join(lines) + "\n").encode("utf-8"), "application/vnd.apple.mpegurl")
            return

        if self.path.startswith("/live_seg_") and self.path.endswith(".ts"):
            seq = int(self.path[10:-3])
            seg_data = (f"LIVE_SEG_{seq:04d}_".encode("ascii") * 256)
            self._send_bytes(seg_data, "video/mp2t")
            return

        self.send_error(404)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(65536)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def run_self_test(test_exe):
    global LIVE_START_TIME
    LIVE_START_TIME = time.monotonic()

    srv = ThreadedHTTPServer(("127.0.0.1", 0), HlsHandler)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()

    try:
        with tempfile.TemporaryDirectory(prefix="antget_hls_test_") as tmp:
            # Test 1: Master M3U8 probe & multi-variant size estimation
            r1 = subprocess.run(
                [test_exe, "--hls-probe", f"http://127.0.0.1:{port}/master.m3u8"],
                capture_output=True, text=True, timeout=30
            )
            if r1.returncode != 0:
                print(f"[FAIL] HLS master probe failed:\n{r1.stdout}\n{r1.stderr}")
                return 1
            print(f"[PASS] HLS Master probe: {r1.stdout.strip()}")

            # Test 2: Master -> 1080p VOD download (saves as master.mp4 in tmp dir)
            out_vod = os.path.join(tmp, "master.mp4")
            r2 = subprocess.run(
                [test_exe, "--hls-download", f"http://127.0.0.1:{port}/master.m3u8", tmp, "4"],
                capture_output=True, text=True, timeout=30
            )
            if r2.returncode != 0 or not os.path.exists(out_vod):
                print(f"[FAIL] HLS VOD download failed:\n{r2.stdout}\n{r2.stderr}")
                return 1
            got_hash = sha256_file(out_vod)
            if got_hash != VOD_SHA256:
                print(f"[FAIL] HLS VOD SHA-256 mismatch: expected {VOD_SHA256}, got {got_hash}")
                return 1
            print(f"[PASS] HLS VOD 4-thread download verified (SHA-256={got_hash[:16]}...)")

            # Test 3: fMP4 BYTERANGE + EXT-X-MAP (saves as fmp4.mp4 in tmp dir)
            out_fmp4 = os.path.join(tmp, "fmp4.mp4")
            r3 = subprocess.run(
                [test_exe, "--hls-download", f"http://127.0.0.1:{port}/fmp4.m3u8", tmp, "2"],
                capture_output=True, text=True, timeout=30
            )
            if r3.returncode != 0 or not os.path.exists(out_fmp4):
                print(f"[FAIL] HLS fMP4 BYTERANGE failed:\n{r3.stdout}\n{r3.stderr}")
                return 1
            got_fmp4 = sha256_file(out_fmp4)
            if got_fmp4 != FMP4_SHA256:
                print(f"[FAIL] HLS fMP4 SHA-256 mismatch: expected {FMP4_SHA256}, got {got_fmp4}")
                return 1
            print(f"[PASS] HLS fMP4 BYTERANGE + EXT-X-MAP verified (SHA-256={got_fmp4[:16]}...)")

            # Test 4: DRM detection rejects cleanly
            r4 = subprocess.run(
                [test_exe, "--hls-probe", f"http://127.0.0.1:{port}/drm.m3u8"],
                capture_output=True, text=True, timeout=30
            )
            if "DRM=1" not in r4.stdout:
                print(f"[FAIL] HLS DRM not detected:\n{r4.stdout}\n{r4.stderr}")
                return 1
            print(f"[PASS] HLS Widevine/SAMPLE-AES DRM detected cleanly")

            # Test 5: Live stream recording + stop-and-save
            out_live = os.path.join(tmp, "live_out.ts")
            r5 = subprocess.run(
                [test_exe, "--hls-live", f"http://127.0.0.1:{port}/live.m3u8", out_live, "1500"],
                capture_output=True, text=True, timeout=30
            )
            if r5.returncode != 0 or not os.path.exists(out_live):
                print(f"[FAIL] HLS Live record & stop-and-save failed:\n{r5.stdout}\n{r5.stderr}")
                return 1
            live_data = open(out_live, "rb").read()
            if len(live_data) < 3 * 256 * 14 or b"LIVE_SEG_" not in live_data:
                print(f"[FAIL] HLS Live output too small or corrupt ({len(live_data)} bytes)")
                return 1
            print(f"[PASS] HLS Live record & graceful stop-and-save verified ({len(live_data)} bytes)")

        print("ALL HLS SELF-TESTS PASSED!")
        return 0
    finally:
        srv.shutdown()


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--self-test":
        sys.exit(run_self_test(sys.argv[2]))
    print("Usage: python tests/hls_test_server.py --self-test build/test_core.exe")
    sys.exit(2)
