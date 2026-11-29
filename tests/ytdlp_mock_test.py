#!/usr/bin/env python3
"""
Offline Mock yt-dlp end-to-end self-test for AntGet:
  1. Single video JSON probe (multi-quality + DASH size addition + audio-only)
  2. Bilibili multi-P / playlist JSON probe
  3. Live stream detection (live_status=is_live)
  4. Download execution with ANTP| progress + ANTF| final UTF-8 path output
  5. Live recording + CTRL_BREAK graceful stop-and-save
Usage:
  python tests/ytdlp_mock_test.py --self-test build/test_core.exe
"""
import os
import subprocess
import sys
import tempfile

MOCK_PY = r'''
import json, os, signal, sys, time

args = sys.argv[1:]
url = args[-1] if args else ""

if "-J" in args:
    if "bilibili.com/video/BV1multi" in url and "--no-playlist" not in args:
        print(json.dumps({
            "_type": "playlist",
            "title": "B站分P教学合集",
            "extractor_key": "BiliBili",
            "entries": [
                {"title": "P1 环境搭建", "duration": 180.0, "webpage_url": "https://www.bilibili.com/video/BV1multi?p=1"},
                {"title": "P2 核心原理", "duration": 420.0, "webpage_url": "https://www.bilibili.com/video/BV1multi?p=2"},
                {"title": "P3 实战部署", "duration": 510.0, "webpage_url": "https://www.bilibili.com/video/BV1multi?p=3"},
            ]
        }, ensure_ascii=False))
        sys.exit(0)
    if "live_stream" in url:
        print(json.dumps({
            "title": "24/7 LoFi Radio Live",
            "extractor_key": "Youtube",
            "live_status": "is_live",
            "formats": [
                {"vcodec": "avc1", "acodec": "mp4a", "width": 1920, "height": 1080, "tbr": 4500.0},
                {"vcodec": "avc1", "acodec": "mp4a", "width": 1280, "height": 720, "tbr": 2200.0},
            ]
        }, ensure_ascii=False))
        sys.exit(0)
    print(json.dumps({
        "title": "AntGet 4K 演示视频",
        "duration": 120.0,
        "width": 3840,
        "height": 2160,
        "extractor_key": "Youtube",
        "live_status": "not_live",
        "formats": [
            {"vcodec": "none", "acodec": "opus", "abr": 160.0, "filesize": 2400000},
            {"vcodec": "av01", "acodec": "none", "width": 3840, "height": 2160, "tbr": 12000.0, "filesize": 180000000},
            {"vcodec": "avc1", "acodec": "none", "width": 1920, "height": 1080, "tbr": 4500.0, "filesize": 65000000},
            {"vcodec": "avc1", "acodec": "mp4a", "width": 1280, "height": 720, "tbr": 2000.0, "filesize": 30000000},
        ]
    }, ensure_ascii=False))
    sys.exit(0)

# Download or live recording mode
home_dir = "."
temp_dir = "."
for i, a in enumerate(args):
    if a == "-P" and i + 1 < len(args):
        v = args[i + 1]
        if v.startswith("home:"):
            home_dir = v[5:]
        elif v.startswith("temp:"):
            temp_dir = v[5:]

if "--hls-use-mpegts" in args:
    # Live recording simulation: write chunks to temp_dir until CTRL_BREAK or 5s
    stop = False
    def handle_break(signum, frame):
        global stop
        stop = True
    try:
        signal.signal(signal.SIGBREAK, handle_break)
    except Exception:
        pass
    signal.signal(signal.SIGINT, handle_break)

    out_file = os.path.join(home_dir, "mock_video.mp4")
    tmp_file = os.path.join(temp_dir, "live_buf.ts")
    with open(tmp_file, "wb") as f:
        for step in range(25):
            if stop:
                break
            f.write(b"TS_LIVE_PACKET_" * 256)
            f.flush()
            print(f"ANTP|{(step + 1) * 3840}|NA|NA|38400|NA", flush=True)
            time.sleep(0.15)
    with open(tmp_file, "rb") as src, open(out_file, "wb") as dst:
        dst.write(src.read())
    print(f"ANTF|{out_file}", flush=True)
    sys.exit(0)

# Normal VOD download simulation
out_file = os.path.join(home_dir, "mock_video.mp4")
payload = b"ANTGET_MOCK_YTDLP_PAYLOAD_" * 2048
total = len(payload)
for frac in (0.25, 0.5, 0.75, 1.0):
    done = int(total * frac)
    print(f"ANTP|{done}|{total}|NA|1048576|1", flush=True)
    time.sleep(0.05)
with open(out_file, "wb") as f:
    f.write(payload)
print(f"ANTF|{out_file}", flush=True)
sys.exit(0)
'''


def build_mock_exe(tmp, py_path):
    """Compile a tiny real Win32 .exe shim that forwards raw command-line args to python mock_ytdlp.py."""
    c_path = os.path.join(tmp, "mock_shim.c")
    exe_path = os.path.join(tmp, "mock_ytdlp.exe")
    py_exe = sys.executable.replace("\\", "\\\\")
    py_scr = py_path.replace("\\", "\\\\")
    with open(c_path, "w", encoding="utf-8") as f:
        f.write(
            '#define UNICODE\n#define _UNICODE\n'
            '#include <windows.h>\n#include <stdio.h>\n#include <wchar.h>\n'
            'int main(void) {\n'
            '    const wchar_t *raw = GetCommandLineW();\n'
            '    /* Skip argv[0] */\n'
            '    if (*raw == L\'"\') { raw++; while (*raw && *raw != L\'"\') raw++; if (*raw == L\'"\') raw++; }\n'
            '    else { while (*raw && *raw != L\' \' && *raw != L\'\\t\') raw++; }\n'
            '    wchar_t cmd[8192];\n'
            f'    swprintf(cmd, 8192, L"\\"{py_exe}\\" \\"{py_scr}\\"%ls", raw);\n'
            '    STARTUPINFOW si = {0}; si.cb = sizeof(si);\n'
            '    PROCESS_INFORMATION pi = {0};\n'
            '    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return 99;\n'
            '    WaitForSingleObject(pi.hProcess, INFINITE);\n'
            '    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);\n'
            '    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);\n'
            '    return (int)code;\n'
            '}\n'
        )
    env = os.environ.copy()
    gcc = "gcc"
    if os.path.exists(r"C:\msys64\mingw64\bin\gcc.exe"):
        env["PATH"] = r"C:\msys64\mingw64\bin;C:\msys64\usr\bin;" + env.get("PATH", "")
        gcc = r"C:\msys64\mingw64\bin\gcc.exe"
    subprocess.run([gcc, c_path, "-o", exe_path, "-static-libgcc"], env=env, check=True)
    return exe_path


def run_self_test(test_exe):
    with tempfile.TemporaryDirectory(prefix="antget_ytdlp_mock_") as tmp:
        py_path = os.path.join(tmp, "mock_ytdlp.py")
        with open(py_path, "w", encoding="utf-8") as f:
            f.write(MOCK_PY)
        mock_exe = build_mock_exe(tmp, py_path)

        # 1. Single video probe
        r1 = subprocess.run(
            [test_exe, "--ytdlp-mock-probe", mock_exe, "https://www.youtube.com/watch?v=dQw4w9WgXcQ"],
            capture_output=True, text=True, timeout=30
        )
        if r1.returncode != 0 or "QUALS=4" not in r1.stdout or "TOP=2160p:182400000" not in r1.stdout:
            print(f"[FAIL] Mock video probe:\n{r1.stdout}\n{r1.stderr}")
            return 1
        print(f"[PASS] Mock video probe: {r1.stdout.strip()}")

        # 2. Bilibili multi-P playlist probe
        r2 = subprocess.run(
            [test_exe, "--ytdlp-mock-probe", mock_exe, "https://www.bilibili.com/video/BV1multi"],
            capture_output=True, text=True, timeout=30
        )
        if r2.returncode != 0 or "KIND=3" not in r2.stdout or "ENTRIES=3" not in r2.stdout:
            print(f"[FAIL] Mock Bilibili multi-P probe:\n{r2.stdout}\n{r2.stderr}")
            return 1
        print(f"[PASS] Mock Bilibili multi-P probe: {r2.stdout.strip()}")

        # 3. Live stream detection
        r3 = subprocess.run(
            [test_exe, "--ytdlp-mock-probe", mock_exe, "https://www.youtube.com/watch?v=live_stream"],
            capture_output=True, text=True, timeout=30
        )
        if r3.returncode != 0 or "LIVE=1" not in r3.stdout:
            print(f"[FAIL] Mock live probe:\n{r3.stdout}\n{r3.stderr}")
            return 1
        print(f"[PASS] Mock live detection: {r3.stdout.strip()}")

        # 4. VOD download + ANTP progress + ANTF output
        dl_dir = os.path.join(tmp, "dl")
        os.makedirs(dl_dir, exist_ok=True)
        r4 = subprocess.run(
            [test_exe, "--ytdlp-mock-dl", mock_exe, "https://www.youtube.com/watch?v=dQw4w9WgXcQ", dl_dir],
            capture_output=True, text=True, timeout=30
        )
        out_vod = os.path.join(dl_dir, "mock_video.mp4")
        if r4.returncode != 0 or not os.path.exists(out_vod) or os.path.getsize(out_vod) < 40000:
            print(f"[FAIL] Mock VOD download:\n{r4.stdout}\n{r4.stderr}")
            return 1
        print(f"[PASS] Mock VOD download: {r4.stdout.strip()}")

        # 5. Live recording + stop-and-save
        live_dir = os.path.join(tmp, "live")
        os.makedirs(live_dir, exist_ok=True)
        r5 = subprocess.run(
            [test_exe, "--ytdlp-mock-live", mock_exe, "https://www.youtube.com/watch?v=live_stream", live_dir],
            capture_output=True, text=True, timeout=30
        )
        if r5.returncode != 0 or "SAVED=" not in r5.stdout:
            print(f"[FAIL] Mock live record & stop-and-save:\n{r5.stdout}\n{r5.stderr}")
            return 1
        print(f"[PASS] Mock live record & stop-and-save: {r5.stdout.strip()}")

    print("ALL MOCK YT-DLP SELF-TESTS PASSED!")
    return 0


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--self-test":
        sys.exit(run_self_test(sys.argv[2]))
    print("Usage: python tests/ytdlp_mock_test.py --self-test build/test_core.exe")
    sys.exit(2)
