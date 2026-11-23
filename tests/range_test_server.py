#!/usr/bin/env python3
"""
Local HTTP test server for verifying AntDownloadManager:
  - /file.bin       : Full Range (206 Partial Content), ETag, Content-Disposition, optional throttle
  - /no-range.bin   : Ignores Range (200 OK) to test single-thread fallback
Also includes an automated end-to-end verification runner (--self-test <test_core.exe>).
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

PAYLOAD_SIZE = 4 * 1024 * 1024 + 12345  # ~4.01 MB (non-aligned size tests edge offsets!)
PAYLOAD = bytes((i * 131 + (i >> 8) * 17) & 0xFF for i in range(PAYLOAD_SIZE))
PAYLOAD_SHA256 = hashlib.sha256(PAYLOAD).hexdigest()
ETAG = f'"{PAYLOAD_SHA256[:16]}"'
THROTTLE_CHUNK_DELAY = 0.004  # gentle delay so pause/resume & stealing are exercised


class ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


class RangeHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass  # quiet during automated tests

    def do_HEAD(self):
        if self.path == "/file.bin":
            self.send_response(200)
            self.send_header("Content-Length", str(PAYLOAD_SIZE))
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("ETag", ETAG)
            self.send_header("Content-Disposition", 'attachment; filename="verified_file.bin"')
            self.end_headers()
        elif self.path == "/no-range.bin":
            self.send_response(200)
            self.send_header("Content-Length", str(PAYLOAD_SIZE))
            self.end_headers()
        else:
            self.send_error(404)

    def do_GET(self):
        if self.path == "/no-range.bin":
            self.send_response(200)
            self.send_header("Content-Length", str(PAYLOAD_SIZE))
            self.end_headers()
            self._stream_slice(0, PAYLOAD_SIZE - 1, delay=0.0)
            return

        if self.path != "/file.bin":
            self.send_error(404)
            return

        rng = self.headers.get("Range")
        if rng and rng.startswith("bytes="):
            spec = rng[6:].split(",")[0].strip()
            s_str, e_str = spec.split("-")
            start = int(s_str) if s_str else 0
            end = int(e_str) if e_str else PAYLOAD_SIZE - 1
            if end >= PAYLOAD_SIZE:
                end = PAYLOAD_SIZE - 1
            length = end - start + 1
            self.send_response(206)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Range", f"bytes {start}-{end}/{PAYLOAD_SIZE}")
            self.send_header("Content-Length", str(length))
            self.send_header("ETag", ETAG)
            self.send_header("Content-Disposition", 'attachment; filename="verified_file.bin"')
            self.end_headers()
            self._stream_slice(start, end, delay=THROTTLE_CHUNK_DELAY)
        else:
            self.send_response(200)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(PAYLOAD_SIZE))
            self.send_header("ETag", ETAG)
            self.end_headers()
            self._stream_slice(0, PAYLOAD_SIZE - 1, delay=0.0)

    def _stream_slice(self, start, end, delay):
        pos = start
        chunk = 32768
        try:
            while pos <= end:
                hi = min(pos + chunk, end + 1)
                self.wfile.write(PAYLOAD[pos:hi])
                pos = hi
                if delay > 0:
                    time.sleep(delay)
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(65536)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def run_self_test(test_bin):
    server = ThreadedHTTPServer(("127.0.0.1", 0), RangeHandler)
    port = server.server_address[1]
    t = threading.Thread(target=server.serve_forever, daemon=True)
    t.start()

    ok = True
    with tempfile.TemporaryDirectory(prefix="ant_e2e_") as tmp:
        print(f"[E2E] Server running on 127.0.0.1:{port}, payload={PAYLOAD_SIZE} bytes, sha256={PAYLOAD_SHA256[:16]}...")

        # Test 1: 8-thread Range download
        d1 = os.path.join(tmp, "t1")
        os.makedirs(d1, exist_ok=True)
        r1 = subprocess.run([test_bin, "--download", f"http://127.0.0.1:{port}/file.bin", d1, "8"],
                            capture_output=True, text=True, timeout=60)
        print("[Test 1 - 8-thread Range]", r1.stdout.strip())
        f1 = os.path.join(d1, "verified_file.bin")
        if r1.returncode != 0 or not os.path.exists(f1) or sha256_file(f1) != PAYLOAD_SHA256:
            print("[FAIL] Test 1 failed!", r1.stderr)
            ok = False
        else:
            print("[PASS] Test 1 SHA-256 verified!")

        # Test 2: 8-thread download with mid-flight PAUSE + cold .antmeta RESUME
        d2 = os.path.join(tmp, "t2")
        os.makedirs(d2, exist_ok=True)
        r2 = subprocess.run([test_bin, "--download", f"http://127.0.0.1:{port}/file.bin", d2, "8", "--pause-resume"],
                            capture_output=True, text=True, timeout=60)
        print("[Test 2 - Pause & Resume]", r2.stdout.strip())
        f2 = os.path.join(d2, "verified_file.bin")
        if r2.returncode != 0 or not os.path.exists(f2) or sha256_file(f2) != PAYLOAD_SHA256:
            print("[FAIL] Test 2 failed!", r2.stderr)
            ok = False
        else:
            print("[PASS] Test 2 Pause + Cold Resume SHA-256 verified!")

        # Test 3: Server without Range support -> single-thread fallback
        d3 = os.path.join(tmp, "t3")
        os.makedirs(d3, exist_ok=True)
        r3 = subprocess.run([test_bin, "--download", f"http://127.0.0.1:{port}/no-range.bin", d3, "8"],
                            capture_output=True, text=True, timeout=60)
        print("[Test 3 - Non-Range Fallback]", r3.stdout.strip())
        f3 = os.path.join(d3, "no-range.bin")
        if r3.returncode != 0 or not os.path.exists(f3) or sha256_file(f3) != PAYLOAD_SHA256:
            print("[FAIL] Test 3 failed!", r3.stderr)
            ok = False
        else:
            print("[PASS] Test 3 Non-Range Fallback SHA-256 verified!")

    server.shutdown()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--self-test":
        run_self_test(sys.argv[2])
    else:
        port = int(sys.argv[1]) if len(sys.argv) > 1 else 18080
        srv = ThreadedHTTPServer(("127.0.0.1", port), RangeHandler)
        print(f"Serving http://127.0.0.1:{port}/file.bin ({PAYLOAD_SIZE} bytes) and /no-range.bin ...")
        srv.serve_forever()
