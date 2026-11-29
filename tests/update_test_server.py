#!/usr/bin/env python3
"""
Local offline mock GitHub Releases API server & end-to-end self-test for AntGet auto-updater.

Usage:
    python tests/update_test_server.py --self-test build/test_core.exe
"""
import argparse
import hashlib
import http.server
import json
import os
import struct
import subprocess
import sys
import tempfile
import threading


def build_minimal_pe_payload(size=8192):
    """Build a minimal structurally valid PE32+ (AMD64) binary buffer for offline verification."""
    buf = bytearray(size)
    # DOS header: 'MZ' magic and e_lfanew = 0x80
    buf[0:2] = b"MZ"
    struct.pack_into("<I", buf, 0x3C, 0x80)
    # NT signature 'PE\0\0' + IMAGE_FILE_HEADER (Machine = IMAGE_FILE_MACHINE_AMD64 = 0x8664)
    buf[0x80:0x84] = b"PE\x00\x00"
    struct.pack_into("<H", buf, 0x84, 0x8664)
    # Deterministic body bytes
    for i in range(0x100, size):
        buf[i] = (i * 37 + 11) & 0xFF
    return bytes(buf)


class MockReleaseState:
    def __init__(self):
        self.pe_bytes = build_minimal_pe_payload(16384)
        self.pe_sha256 = hashlib.sha256(self.pe_bytes).hexdigest()
        self.cli_pe_bytes = build_minimal_pe_payload(12288)
        self.cli_pe_sha256 = hashlib.sha256(self.cli_pe_bytes).hexdigest()
        self.bad_pe_bytes = b"<html><body>Not a PE binary</body></html>" * 16
        self.bad_pe_sha256 = hashlib.sha256(self.bad_pe_bytes).hexdigest()
        self.port = 0


def make_handler(state: MockReleaseState):
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def send_json(self, code, obj):
            data = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def send_bytes(self, code, data, ctype="application/octet-stream"):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            base = f"http://127.0.0.1:{state.port}"
            if self.path == "/releases/latest-sums":
                self.send_json(200, {
                    "tag_name": "v1.4.0",
                    "name": "AntGet v1.4.0",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-11-28T08:00:00Z",
                    "html_url": f"{base}/html/v1.4.0",
                    "body": "### Highlights\n- Auto update from GitHub Releases\n- SHA-256 verification",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.pe_bytes),
                            "browser_download_url": f"{base}/assets/AntGet.exe",
                        },
                        {
                            "name": "SHA256SUMS.txt",
                            "size": len(f"{state.pe_sha256}  AntGet.exe\n".encode()),
                            "browser_download_url": f"{base}/assets/SHA256SUMS.txt",
                        },
                    ],
                })
            elif self.path == "/releases/latest-digest":
                self.send_json(200, {
                    "tag_name": "v1.5.0",
                    "name": "AntGet v1.5.0",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-12-01T08:00:00Z",
                    "html_url": f"{base}/html/v1.5.0",
                    "body": "API digest verified release",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.pe_bytes),
                            "digest": f"sha256:{state.pe_sha256}",
                            "browser_download_url": f"{base}/assets/AntGet.exe",
                        }
                    ],
                })
            elif self.path == "/releases/uptodate":
                self.send_json(200, {
                    "tag_name": "v1.3.0",
                    "name": "AntGet v1.3.0",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-11-01T00:00:00Z",
                    "html_url": f"{base}/html/v1.3.0",
                    "body": "Current release",
                    "assets": [],
                })
            elif self.path == "/releases/tampered":
                self.send_json(200, {
                    "tag_name": "v1.4.1",
                    "name": "AntGet v1.4.1",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-11-29T00:00:00Z",
                    "html_url": f"{base}/html/v1.4.1",
                    "body": "Tampered asset test",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.pe_bytes),
                            "browser_download_url": f"{base}/assets/AntGet.exe",
                        },
                        {
                            "name": "SHA256SUMS.txt",
                            "size": 78,
                            "browser_download_url": f"{base}/assets/SHA256SUMS_BAD.txt",
                        },
                    ],
                })
            elif self.path == "/releases/not-pe":
                self.send_json(200, {
                    "tag_name": "v1.4.2",
                    "name": "AntGet v1.4.2",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-11-29T00:00:00Z",
                    "html_url": f"{base}/html/v1.4.2",
                    "body": "Invalid binary test",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.bad_pe_bytes),
                            "digest": f"sha256:{state.bad_pe_sha256}",
                            "browser_download_url": f"{base}/assets/not_pe.exe",
                        }
                    ],
                })
            elif self.path == "/releases/rate-limit":
                self.send_json(403, {"message": "API rate limit exceeded"})
            elif self.path == "/releases/dual-sums":
                sums = f"{state.pe_sha256}  AntGet.exe\n{state.cli_pe_sha256}  antget-cli.exe\n".encode("utf-8")
                self.send_json(200, {
                    "tag_name": "v1.6.0",
                    "name": "AntGet v1.6.0",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-12-05T10:00:00Z",
                    "html_url": f"{base}/html/v1.6.0",
                    "body": "### Dual Binary Release\n- GUI + antget-cli.exe companion update",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.pe_bytes),
                            "browser_download_url": f"{base}/assets/AntGet.exe",
                        },
                        {
                            "name": "antget-cli.exe",
                            "size": len(state.cli_pe_bytes),
                            "browser_download_url": f"{base}/assets/antget-cli.exe",
                        },
                        {
                            "name": "SHA256SUMS.txt",
                            "size": len(sums),
                            "browser_download_url": f"{base}/assets/SHA256SUMS_DUAL.txt",
                        },
                    ],
                })
            elif self.path == "/releases/cli-tampered":
                sums = f"{state.pe_sha256}  AntGet.exe\n{'0' * 64}  antget-cli.exe\n".encode("utf-8")
                self.send_json(200, {
                    "tag_name": "v1.6.1",
                    "name": "AntGet v1.6.1",
                    "draft": False,
                    "prerelease": False,
                    "published_at": "2026-12-05T11:00:00Z",
                    "html_url": f"{base}/html/v1.6.1",
                    "body": "Tampered companion CLI checksum test",
                    "assets": [
                        {
                            "name": "AntGet.exe",
                            "size": len(state.pe_bytes),
                            "browser_download_url": f"{base}/assets/AntGet.exe",
                        },
                        {
                            "name": "antget-cli.exe",
                            "size": len(state.cli_pe_bytes),
                            "browser_download_url": f"{base}/assets/antget-cli.exe",
                        },
                        {
                            "name": "SHA256SUMS.txt",
                            "size": len(sums),
                            "browser_download_url": f"{base}/assets/SHA256SUMS_CLI_BAD.txt",
                        },
                    ],
                })
            elif self.path == "/assets/AntGet.exe":
                self.send_bytes(200, state.pe_bytes)
            elif self.path == "/assets/antget-cli.exe":
                self.send_bytes(200, state.cli_pe_bytes)
            elif self.path == "/assets/not_pe.exe":
                self.send_bytes(200, state.bad_pe_bytes, "text/html")
            elif self.path == "/assets/SHA256SUMS.txt":
                self.send_bytes(200, f"{state.pe_sha256}  AntGet.exe\n".encode("utf-8"), "text/plain")
            elif self.path == "/assets/SHA256SUMS_BAD.txt":
                bad_hash = "0" * 64
                self.send_bytes(200, f"{bad_hash}  AntGet.exe\n".encode("utf-8"), "text/plain")
            elif self.path == "/assets/SHA256SUMS_DUAL.txt":
                sums = f"{state.pe_sha256}  AntGet.exe\n{state.cli_pe_sha256}  antget-cli.exe\n"
                self.send_bytes(200, sums.encode("utf-8"), "text/plain")
            elif self.path == "/assets/SHA256SUMS_CLI_BAD.txt":
                sums = f"{state.pe_sha256}  AntGet.exe\n{'0' * 64}  antget-cli.exe\n"
                self.send_bytes(200, sums.encode("utf-8"), "text/plain")
            else:
                self.send_bytes(404, b"Not Found", "text/plain")

    return Handler


def run_self_test(test_bin: str) -> int:
    state = MockReleaseState()
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), make_handler(state))
    state.port = server.server_address[1]
    t = threading.Thread(target=server.serve_forever, daemon=True)
    t.start()

    base = f"http://127.0.0.1:{state.port}"
    failures = 0

    def run_case(
        name,
        endpoint,
        cur_ver,
        expected_rc,
        expect_substrings,
        expect_file_exists,
        expect_cli_exists=False,
    ):
        nonlocal failures
        with tempfile.TemporaryDirectory(prefix="ant_upd_test_") as td:
            out_exe = os.path.join(td, "AntGet_staged.exe")
            proc = subprocess.run(
                [test_bin, "--test-update", f"{base}{endpoint}", cur_ver, out_exe],
                capture_output=True,
                text=True,
                timeout=30,
            )
            ok = proc.returncode == expected_rc
            for s in expect_substrings:
                if s not in proc.stdout:
                    ok = False
            exists = os.path.isfile(out_exe)
            if exists != expect_file_exists:
                ok = False
            if ok and expect_file_exists:
                with open(out_exe, "rb") as f:
                    if hashlib.sha256(f.read()).hexdigest() != state.pe_sha256:
                        ok = False

            cli_path = ""
            for line in proc.stdout.splitlines():
                if line.startswith("CLI_STAGED "):
                    cli_path = line[len("CLI_STAGED "):].strip()
                    break
            if expect_cli_exists:
                if not cli_path or not os.path.isfile(cli_path):
                    ok = False
                else:
                    with open(cli_path, "rb") as f:
                        if hashlib.sha256(f.read()).hexdigest() != state.cli_pe_sha256:
                            ok = False
            elif cli_path and os.path.isfile(cli_path):
                ok = False

            status = "PASS" if ok else "FAIL"
            print(f"[{status}] {name} (rc={proc.returncode}, expected={expected_rc})")
            if not ok:
                print(f"  stdout: {proc.stdout.strip()}")
                print(f"  stderr: {proc.stderr.strip()}")
                print(f"  file_exists={exists}, expected={expect_file_exists}, cli_path={cli_path!r}")
                failures += 1

    try:
        run_case(
            "1. Update available + SHA256SUMS.txt verification",
            "/releases/latest-sums", "1.3", 0,
            ["CHECK err=0", "has_update=1", "DOWNLOAD err=0", "verified=1"], True,
        )
        run_case(
            "2. Update available + GitHub API digest verification",
            "/releases/latest-digest", "1.3", 0,
            ["CHECK err=0", "has_update=1", "DOWNLOAD err=0", "verified=1"], True,
        )
        run_case(
            "3. Already up-to-date (v1.3.0 vs 1.3)",
            "/releases/uptodate", "1.3", 0,
            ["CHECK err=0", "has_update=0"], False,
        )
        run_case(
            "4. Tampered SHA-256 rejected & staged file absent",
            "/releases/tampered", "1.3", 30,  # 20 + ANT_UPD_ERR_CHECKSUM(10)
            ["DOWNLOAD err=10"], False,
        )
        run_case(
            "5. Non-PE HTML payload rejected",
            "/releases/not-pe", "1.3", 29,  # 20 + ANT_UPD_ERR_INVALID_BINARY(9)
            ["DOWNLOAD err=9"], False,
        )
        run_case(
            "6. GitHub API HTTP 403 rate limit detected",
            "/releases/rate-limit", "1.3", 13,  # 10 + ANT_UPD_ERR_RATE_LIMIT(3)
            ["CHECK err=3 http=403"], False,
        )
        run_case(
            "7. Dual GUI + CLI companion update & dual SHA-256 verification",
            "/releases/dual-sums", "1.3", 0,
            ["CHECK err=0", "has_update=1", "DOWNLOAD err=0", "verified=1", "cli_verified=1"],
            True, expect_cli_exists=True,
        )
        run_case(
            "8. Tampered companion CLI SHA-256 rolls back GUI staged file",
            "/releases/cli-tampered", "1.3", 30,
            ["DOWNLOAD err=10"], False, expect_cli_exists=False,
        )
    finally:
        server.shutdown()
        server.server_close()

    if failures == 0:
        print("[OK] All 8 offline GitHub Releases auto-update end-to-end scenarios passed!")
        return 0
    print(f"[FAIL] {failures} scenario(s) failed.")
    return 1


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", required=True, help="Path to build/test_core.exe")
    args = parser.parse_args()
    sys.exit(run_self_test(args.self_test))


if __name__ == "__main__":
    main()
