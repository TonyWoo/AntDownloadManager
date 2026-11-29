#!/usr/bin/env python3
"""
End-to-end offline verification suite for AntGet CLI (antget-cli.exe) and MCP Server.

Tests:
  1. CLI direct download (HTTP Range + eD2k) with SHA-256 verification
  2. CLI URL probe (HTTP + eD2k)
  3. Daemon Named Pipe IPC + CLI task lifecycle (add, list, resume, wait, status, logs, stats, remove)
  4. MCP Server over stdio JSON-RPC 2.0 (initialize, ping, tools/list, tools/call with wait=true & Chinese filename,
     resources/list, resources/read, error guardrails, clean EOF shutdown)

Usage:
    python tests/cli_mcp_test.py --self-test build/antget-cli.exe
"""
import ctypes
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

# Reuse existing local mock servers
TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TESTS_DIR)
import range_test_server as rts
import ed2k_test_server as ets
import update_test_server as uts


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            b = f.read(65536)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def run_cli(cli_bin: str, args, timeout=60):
    proc = subprocess.run(
        [cli_bin] + args,
        capture_output=True,
        timeout=timeout,
    )
    stdout = proc.stdout.decode("utf-8", errors="replace").strip()
    stderr = proc.stderr.decode("utf-8", errors="replace").strip()
    return proc.returncode, stdout, stderr


class McpClient:
    def __init__(self, cli_bin: str, extra_args):
        self.proc = subprocess.Popen(
            [cli_bin, "mcp"] + extra_args,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self._id = 0

    def send_notification(self, method: str, params=None):
        msg = {"jsonrpc": "2.0", "method": method}
        if params is not None:
            msg["params"] = params
        line = (json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8")
        self.proc.stdin.write(line)
        self.proc.stdin.flush()

    def call(self, method: str, params=None, timeout=60.0):
        self._id += 1
        req_id = self._id
        msg = {"jsonrpc": "2.0", "id": req_id, "method": method}
        if params is not None:
            msg["params"] = params
        line = (json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8")
        self.proc.stdin.write(line)
        self.proc.stdin.flush()

        # Read single newline-delimited JSON response
        result_holder = []

        def _read():
            raw = self.proc.stdout.readline()
            result_holder.append(raw)

        t = threading.Thread(target=_read, daemon=True)
        t.start()
        t.join(timeout=timeout)
        if t.is_alive() or not result_holder or not result_holder[0]:
            err_out = ""
            try:
                err_out = self.proc.stderr.read().decode("utf-8", errors="replace")
            except Exception:
                pass
            raise RuntimeError(f"MCP call {method} timed out or hit EOF. stderr={err_out}")

        resp = json.loads(result_holder[0].decode("utf-8"))
        assert resp.get("jsonrpc") == "2.0", f"Invalid jsonrpc version: {resp}"
        assert resp.get("id") == req_id, f"Mismatched response id: expected {req_id}, got {resp}"
        return resp

    def close(self):
        try:
            self.proc.stdin.close()
        except Exception:
            pass
        rc = self.proc.wait(timeout=10)
        stderr_txt = self.proc.stderr.read().decode("utf-8", errors="replace")
        return rc, stderr_txt


def verify_embedded_icon_and_version(exe_path: str):
    """Verify antget-cli.exe embeds IDI_APP_ICON (101) RT_GROUP_ICON and VS_VERSION_INFO (1)."""
    k32 = ctypes.windll.kernel32
    k32.LoadLibraryExW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint32]
    k32.LoadLibraryExW.restype = ctypes.c_void_p
    k32.FindResourceW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    k32.FindResourceW.restype = ctypes.c_void_p
    k32.FreeLibrary.argtypes = [ctypes.c_void_p]

    LOAD_LIBRARY_AS_DATAFILE = 0x00000002
    RT_GROUP_ICON = 14
    RT_VERSION = 16
    IDI_APP_ICON = 101

    hmod = k32.LoadLibraryExW(os.path.abspath(exe_path), None, LOAD_LIBRARY_AS_DATAFILE)
    assert hmod, f"LoadLibraryExW failed for {exe_path}"
    try:
        h_icon = k32.FindResourceW(hmod, ctypes.c_void_p(IDI_APP_ICON), ctypes.c_void_p(RT_GROUP_ICON))
        h_ver = k32.FindResourceW(hmod, ctypes.c_void_p(1), ctypes.c_void_p(RT_VERSION))
        assert h_icon, f"Missing embedded RT_GROUP_ICON (IDI_APP_ICON=101) in {exe_path}"
        assert h_ver, f"Missing embedded VS_VERSION_INFO in {exe_path}"
    finally:
        k32.FreeLibrary(hmod)


def run_self_test(cli_bin: str):
    if not os.path.exists(cli_bin):
        print(f"[FAIL] CLI binary not found: {cli_bin}")
        sys.exit(1)

    verify_embedded_icon_and_version(cli_bin)
    print("[PASS] 0. Embedded ant.ico (IDI_APP_ICON=101) & VS_VERSION_INFO verified in antget-cli.exe")

    # Start local HTTP Range server
    http_srv = rts.ThreadedHTTPServer(("127.0.0.1", 0), rts.RangeHandler)
    http_port = http_srv.server_address[1]
    threading.Thread(target=http_srv.serve_forever, daemon=True).start()
    http_url = f"http://127.0.0.1:{http_port}/file.bin"

    # Start local Mock eD2k peer
    ed2k_size = 512 * 1024 + 3333
    ed2k_payload = bytes((i * 73 + 29) & 0xFF for i in range(ed2k_size))
    ed2k_hash = ets.md4_pure(ed2k_payload)
    ed2k_hash_hex = ed2k_hash.hex().upper()
    ed2k_sha256 = hashlib.sha256(ed2k_payload).hexdigest()
    ed2k_peer = ets.MockEd2kPeer(ed2k_hash, ed2k_payload, "cli_ed2k.bin")
    ed2k_peer.start()
    ed2k_url = f"ed2k://|file|cli_ed2k.bin|{ed2k_size}|{ed2k_hash_hex}|/|sources,127.0.0.1:{ed2k_peer.port}|/"

    pipe_name = rf"\\.\pipe\AntGet_E2E_{os.getpid()}_{int(time.time())}"
    daemon_proc = None

    try:
        with tempfile.TemporaryDirectory(prefix="antget_cli_mcp_") as tmp:
            print(f"[E2E] HTTP=127.0.0.1:{http_port}, eD2k peer=127.0.0.1:{ed2k_peer.port}, pipe={pipe_name}")

            # 1. CLI --version & probe (HTTP + eD2k)
            rc, out, err = run_cli(cli_bin, ["--version", "--json"])
            assert rc == 0, f"--version failed: {err}"
            vdata = json.loads(out)
            assert vdata["app"] == "AntGet" and vdata["cli"] == "antget-cli", vdata

            rc, out, err = run_cli(cli_bin, ["probe", http_url, "--json"])
            assert rc == 0, f"HTTP probe failed: {out} {err}"
            pdata = json.loads(out)
            assert pdata["ok"] is True
            assert pdata["result"]["protocol"] == "HTTP"
            assert pdata["result"]["filename"] == "verified_file.bin"
            assert pdata["result"]["total_size"] == rts.PAYLOAD_SIZE
            assert pdata["result"]["supports_range"] is True
            print("[PASS] 1a. CLI HTTP probe verified")

            rc, out, err = run_cli(cli_bin, ["probe", ed2k_url, "--json"])
            assert rc == 0, f"eD2k probe failed: {out} {err}"
            pdata2 = json.loads(out)
            assert pdata2["ok"] is True
            assert pdata2["result"]["protocol"] == "eD2k"
            assert pdata2["result"]["total_size"] == ed2k_size
            assert pdata2["result"]["content_hash"] == ed2k_hash_hex
            print("[PASS] 1b. CLI eD2k probe verified")

            # 2. CLI direct download (HTTP + eD2k)
            d_cli = os.path.join(tmp, "cli_direct")
            os.makedirs(d_cli, exist_ok=True)
            rc, out, err = run_cli(cli_bin, ["download", http_url, "-d", d_cli, "-t", "4", "--json"])
            assert rc == 0, f"CLI HTTP download failed: {out} {err}"
            dl_res = json.loads(out)
            assert dl_res["ok"] is True and dl_res["result"]["status"] == "completed"
            f_http = os.path.join(d_cli, "verified_file.bin")
            assert sha256_file(f_http) == rts.PAYLOAD_SHA256
            print("[PASS] 2a. CLI direct HTTP 4-thread download SHA-256 verified")

            rc, out, err = run_cli(cli_bin, ["get", ed2k_url, "-d", d_cli, "-t", "2", "--json"])
            assert rc == 0, f"CLI eD2k download failed: {out} {err}"
            dl_e = json.loads(out)
            assert dl_e["ok"] is True and dl_e["result"]["status"] == "completed"
            f_ed2k = os.path.join(d_cli, "cli_ed2k.bin")
            assert sha256_file(f_ed2k) == ed2k_sha256
            print("[PASS] 2b. CLI direct eD2k download MD4 & SHA-256 verified")

            # 3. Daemon Named Pipe IPC + CLI task lifecycle
            daemon_proc = subprocess.Popen(
                [cli_bin, "--json", "--pipe", pipe_name, "daemon", "--ephemeral"],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            ready_line = daemon_proc.stdout.readline().decode("utf-8", errors="replace").strip()
            ready_obj = json.loads(ready_line)
            assert ready_obj["ok"] is True and ready_obj["mode"] == "daemon", ready_obj
            time.sleep(0.15)  # allow acceptor to publish pipe

            d_ipc = os.path.join(tmp, "ipc_dl")
            os.makedirs(d_ipc, exist_ok=True)

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json",
                                             "add", http_url, "-d", d_ipc, "-o", "ipc_task.bin",
                                             "-t", "4", "--paused"])
            assert rc == 0, f"IPC add failed: {out} {err}"
            tid = json.loads(out)["result"]["id"]
            assert tid == 1

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "list", "--status", "paused"])
            assert rc == 0 and json.loads(out)["result"]["count"] == 1

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "resume", str(tid)])
            assert rc == 0, f"IPC resume failed: {out} {err}"

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "wait", str(tid), "--timeout", "60"])
            assert rc == 0, f"IPC wait failed: {out} {err}"
            wobj = json.loads(out)
            assert wobj["result"]["status"] == "completed"
            f_ipc = os.path.join(d_ipc, "ipc_task.bin")
            assert sha256_file(f_ipc) == rts.PAYLOAD_SHA256

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json",
                                             "status", str(tid), "--segments", "--threads"])
            assert rc == 0
            sobj = json.loads(out)["result"]
            assert len(sobj["segments"]) >= 1 and len(sobj["threads"]) == 4

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "logs", str(tid), "--tail", "20"])
            assert rc == 0 and len(json.loads(out)["result"]["logs"]) > 0

            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "stats"])
            assert rc == 0
            st_obj = json.loads(out)["result"]
            assert st_obj["mode"] == "daemon" and "HTTP" in st_obj["protocols"] and "eD2k" in st_obj["protocols"]

            # Remove without --delete-files must keep completed file
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "remove", str(tid)])
            assert rc == 0 and os.path.exists(f_ipc)

            # Querying removed task must exit with code 3 (NOT_FOUND)
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "status", str(tid)])
            assert rc == 3, f"Expected exit code 3 for removed task, got {rc}: {out}"

            # CLI config get/set over ephemeral daemon + human-readable formatting + exit code checks (2, 4, 5)
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "--json", "config", "set", "threads", "6"])
            assert rc == 0 and json.loads(out)["result"]["threads"] == 6
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "config"])
            assert rc == 0 and "threads" in out and "6" in out
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", pipe_name, "stats"])
            assert rc == 0 and "Protocols:" in out
            rc, out, err = run_cli(cli_bin, ["unknown-subcmd"])
            assert rc == 2, f"Expected exit code 2 for unknown command, got {rc}"
            rc, out, err = run_cli(cli_bin, ["--ipc", "--pipe", rf"\\.\pipe\AntGet_NoSuch_{os.getpid()}", "stats"])
            assert rc == 4, f"Expected exit code 4 for unreachable IPC pipe, got {rc}"
            rc, out, err = run_cli(cli_bin, ["download", f"http://127.0.0.1:{http_port}/not-found.bin", "-d", d_ipc, "--json"])
            assert rc == 5, f"Expected exit code 5 for HTTP 404 download failure, got {rc}"
            print("[PASS] 3. Daemon Named Pipe IPC + CLI lifecycle, config & exit codes (0/2/3/4/5) verified")

            # 4. MCP Server over stdio connected to Daemon IPC
            mcp = McpClient(cli_bin, ["--mode", "ipc", "--pipe", pipe_name])
            try:
                # 4a. initialize + initialized notification + ping
                init_resp = mcp.call("initialize", {
                    "protocolVersion": "2025-03-26",
                    "capabilities": {},
                    "clientInfo": {"name": "e2e-test-client", "version": "1.0"}
                })
                ires = init_resp["result"]
                assert ires["protocolVersion"] == "2025-03-26"
                assert ires["serverInfo"]["name"] == "antget"
                assert "tools" in ires["capabilities"] and "resources" in ires["capabilities"]

                mcp.send_notification("notifications/initialized")
                ping_resp = mcp.call("ping")
                assert ping_resp["result"] == {}
                print("[PASS] 4a. MCP initialize / notifications/initialized / ping verified")

                # 4b. tools/list
                tl_resp = mcp.call("tools/list")
                tool_names = {t["name"] for t in tl_resp["result"]["tools"]}
                expected_tools = {
                    "antget_probe_url", "antget_add_download", "antget_list_tasks",
                    "antget_get_task", "antget_wait_task", "antget_control_task",
                    "antget_remove_task", "antget_get_task_logs", "antget_get_stats",
                    "antget_check_update",
                }
                assert expected_tools.issubset(tool_names), f"Missing tools: {expected_tools - tool_names}"
                print(f"[PASS] 4b. MCP tools/list verified ({len(tool_names)} tools)")

                # 4c. tools/call -> antget_probe_url
                pr_resp = mcp.call("tools/call", {
                    "name": "antget_probe_url",
                    "arguments": {"url": http_url}
                })
                assert pr_resp["result"]["isError"] is False
                pr_payload = json.loads(pr_resp["result"]["content"][0]["text"])
                assert pr_payload["filename"] == "verified_file.bin" and pr_payload["total_size"] == rts.PAYLOAD_SIZE

                # 4d. tools/call -> antget_add_download (wait=true + UTF-8 Chinese filename!)
                d_mcp = os.path.join(tmp, "mcp_dl")
                os.makedirs(d_mcp, exist_ok=True)
                add_resp = mcp.call("tools/call", {
                    "name": "antget_add_download",
                    "arguments": {
                        "url": http_url,
                        "save_dir": d_mcp,
                        "filename": "mcp_测试文件.bin",
                        "threads": 4,
                        "wait": True,
                        "timeout_sec": 60
                    }
                })
                assert add_resp["result"]["isError"] is False, add_resp
                add_payload = json.loads(add_resp["result"]["content"][0]["text"])
                assert add_payload["status"] == "completed", add_payload
                mcp_tid = add_payload["id"]
                f_mcp = os.path.join(d_mcp, "mcp_测试文件.bin")
                assert os.path.exists(f_mcp), f"Expected UTF-8 file at {f_mcp}"
                assert sha256_file(f_mcp) == rts.PAYLOAD_SHA256
                print("[PASS] 4c. MCP antget_add_download(wait=true, UTF-8 Chinese filename) SHA-256 verified")

                # 4e. tools/call -> antget_get_task, antget_list_tasks, antget_get_task_logs, antget_get_stats
                gt_resp = mcp.call("tools/call", {
                    "name": "antget_get_task",
                    "arguments": {"task_id": mcp_tid, "include_segments": True, "include_threads": True}
                })
                gt_payload = json.loads(gt_resp["result"]["content"][0]["text"])
                assert gt_payload["id"] == mcp_tid and len(gt_payload["threads"]) == 4

                lg_resp = mcp.call("tools/call", {
                    "name": "antget_get_task_logs",
                    "arguments": {"task_id": mcp_tid, "limit": 20}
                })
                lg_payload = json.loads(lg_resp["result"]["content"][0]["text"])
                assert len(lg_payload["logs"]) > 0

                st_resp = mcp.call("tools/call", {"name": "antget_get_stats", "arguments": {}})
                st_payload = json.loads(st_resp["result"]["content"][0]["text"])
                assert st_payload["completed_count"] >= 1

                # 4f. resources/list & resources/read
                rl_resp = mcp.call("resources/list")
                uris = {r["uri"] for r in rl_resp["result"]["resources"]}
                assert "antget://tasks" in uris and "antget://config" in uris
                assert f"antget://tasks/{mcp_tid}" in uris

                rr_tasks = mcp.call("resources/read", {"uri": "antget://tasks"})
                rr_data = json.loads(rr_tasks["result"]["contents"][0]["text"])
                assert rr_data["count"] >= 1

                rr_cfg = mcp.call("resources/read", {"uri": "antget://config"})
                rr_cfg_data = json.loads(rr_cfg["result"]["contents"][0]["text"])
                assert "save_dir" in rr_cfg_data and "threads" in rr_cfg_data
                print("[PASS] 4d. MCP tools/call (get/logs/stats) & resources/list/read verified")

                # 4g. Security guardrail: reject file:// URL with isError=true
                bad_resp = mcp.call("tools/call", {
                    "name": "antget_add_download",
                    "arguments": {"url": "file:///C:/Windows/win.ini"}
                })
                assert bad_resp["result"]["isError"] is True, f"Expected isError=true for file:// URL: {bad_resp}"

                # 4h. antget_remove_task with delete_files=true deletes completed file
                rm_resp = mcp.call("tools/call", {
                    "name": "antget_remove_task",
                    "arguments": {"task_id": mcp_tid, "delete_files": True}
                })
                assert rm_resp["result"]["isError"] is False
                assert not os.path.exists(f_mcp), "File should have been deleted when delete_files=true"

                # 4i. Malformed JSON line resilience + resources/templates/list + control_task + wait_task flow
                mcp.proc.stdin.write(b"{not valid json\n")
                mcp.proc.stdin.flush()
                bad_line = json.loads(mcp.proc.stdout.readline().decode("utf-8"))
                assert bad_line["error"]["code"] == -32700, bad_line

                tpl_resp = mcp.call("resources/templates/list")
                assert len(tpl_resp["result"]["resourceTemplates"]) == 2

                # Add paused -> start via antget_control_task -> wait via antget_wait_task
                p_add = mcp.call("tools/call", {
                    "name": "antget_add_download",
                    "arguments": {
                        "url": http_url,
                        "save_dir": d_mcp,
                        "filename": "mcp_control_wait.bin",
                        "threads": 4,
                        "auto_start": False
                    }
                })
                ctrl_tid = json.loads(p_add["result"]["content"][0]["text"])["id"]
                st_ctrl = mcp.call("tools/call", {
                    "name": "antget_control_task",
                    "arguments": {"action": "start", "task_id": ctrl_tid}
                })
                assert st_ctrl["result"]["isError"] is False
                wt_resp = mcp.call("tools/call", {
                    "name": "antget_wait_task",
                    "arguments": {"task_id": ctrl_tid, "timeout_sec": 60}
                })
                assert wt_resp["result"]["isError"] is False
                wt_data = json.loads(wt_resp["result"]["content"][0]["text"])
                assert wt_data["status"] == "completed"
                assert sha256_file(os.path.join(d_mcp, "mcp_control_wait.bin")) == rts.PAYLOAD_SHA256
                mcp.call("tools/call", {
                    "name": "antget_remove_task",
                    "arguments": {"task_id": ctrl_tid, "delete_files": True}
                })
                print("[PASS] 4e. MCP security guardrail, malformed-line recovery, control_task & wait_task verified")
            finally:
                mcp_rc, mcp_err = mcp.close()
                assert mcp_rc == 0, f"MCP server exited with {mcp_rc}, stderr={mcp_err}"
                print("[PASS] 4f. MCP server clean EOF shutdown verified")

            # 5. MCP standalone mode smoke check (no GUI/daemon required)
            mcp_st = McpClient(cli_bin, ["--mode", "standalone"])
            try:
                r_init = mcp_st.call("initialize", {"protocolVersion": "2024-11-05"})
                assert r_init["result"]["protocolVersion"] == "2024-11-05"
                r_probe = mcp_st.call("tools/call", {
                    "name": "antget_probe_url",
                    "arguments": {"url": ed2k_url}
                })
                assert r_probe["result"]["isError"] is False
                assert json.loads(r_probe["result"]["content"][0]["text"])["protocol"] == "eD2k"

                # 5b. CLI update --check + MCP antget_check_update against mock releases API
                upd_state = uts.MockReleaseState()
                upd_srv = ets.http.server.ThreadingHTTPServer(("127.0.0.1", 0), uts.make_handler(upd_state)) if hasattr(ets, "http") else None
                if upd_srv is None:
                    import http.server as _hs
                    upd_srv = _hs.ThreadingHTTPServer(("127.0.0.1", 0), uts.make_handler(upd_state))
                upd_state.port = upd_srv.server_address[1]
                upd_thread = threading.Thread(target=upd_srv.serve_forever, daemon=True)
                upd_thread.start()
                try:
                    api_url = f"http://127.0.0.1:{upd_state.port}/releases/dual-sums"
                    rc_upd, upd_out, upd_err = run_cli(
                        cli_bin, ["--json", "update", "--check", "--api-url", api_url]
                    )
                    assert rc_upd == 0, f"antget-cli update --check failed: {upd_out} {upd_err}"
                    upd_json = json.loads(upd_out)
                    assert upd_json["ok"] is True
                    assert upd_json["tag_name"] == "v1.6.0"
                    assert upd_json["asset_name"] == "AntGet.exe"
                    assert upd_json["cli_asset_name"] == "antget-cli.exe"

                    mcp_upd = mcp_st.call("tools/call", {
                        "name": "antget_check_update",
                        "arguments": {"api_url": api_url}
                    })
                    assert mcp_upd["result"]["isError"] is False, mcp_upd
                    mcp_upd_data = json.loads(mcp_upd["result"]["content"][0]["text"])
                    assert mcp_upd_data["tag_name"] == "v1.6.0"
                    assert mcp_upd_data["cli_asset"]["name"] == "antget-cli.exe"
                finally:
                    upd_srv.shutdown()
                    upd_srv.server_close()
            finally:
                st_rc, st_err = mcp_st.close()
                assert st_rc == 0, f"MCP standalone exited with {st_rc}: {st_err}"
            print("[PASS] 5. MCP standalone mode & update --check / antget_check_update verified")

            print("\n[ALL PASSED] CLI + Daemon IPC + MCP E2E verification succeeded!")
    finally:
        if daemon_proc is not None:
            daemon_proc.terminate()
            try:
                daemon_proc.wait(timeout=5)
            except Exception:
                daemon_proc.kill()
        http_srv.shutdown()
        ed2k_peer.stop()


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--self-test":
        run_self_test(sys.argv[2])
    else:
        print("Usage: python tests/cli_mcp_test.py --self-test build/antget-cli.exe")
        sys.exit(1)
