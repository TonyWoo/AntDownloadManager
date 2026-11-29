# AntGet (Multi-Protocol Multi-Threaded Download Manager)

[简体中文](README.md) | [English](README.en.md)

**AntGet (v1.4)** is a lightweight Windows multi-protocol, multi-threaded resumable download manager written in **pure C (C11) + Native Win32 API + GDI+ Flat API + WinHTTP + Winsock2 + Windows CNG (`bcrypt.dll`)**. Inspired by the classic **NetAnts** experience with a modern dark/light dual-theme UI, **the core binaries (`AntGet.exe` and `antget-cli.exe`) have zero third-party runtime DLL dependencies** (Windows 7+).

---

## Core Features

### 1. Multi-Protocol Download & Media Engine (Pluggable Architecture)

- **HTTP / HTTPS Multi-Threaded Resumable Downloads (WinHTTP)**
  - Native TLS connections, automatic redirects, and UTF-8 `Content-Disposition` (including RFC 5987 `filename*=`) filename detection.
  - **1–16 concurrent threads** using HTTP `Range` requests with **Dynamic Work Stealing** (automatically splits remaining byte ranges of slower threads to eliminate long-tail stalls).
  - Lock-free offset disk writes via per-thread file handles + 64 KB write buffers, with `.antpart` preallocation.
  - Binary `.antmeta` checkpoint files protected by **CRC32 checksums** and atomic replacement (`MoveFileExW`) for instant pause and cold-restart resume; validates `If-Range` (`ETag` / `Last-Modified`) and falls back gracefully to single-stream mode when `Range` is unsupported.
  - Per-task speed limits, exponential-backoff auto-retry, and **proxy configuration** (System Proxy / Direct / Manual Proxy).
  - **Encoded Link Decoding**: Automatically decodes `thunder://`, `flashget://`, and `qqdl://` Base64-wrapped links back into real `HTTP/HTTPS` or `eD2k` URLs across the New Task dialog, clipboard monitor, and CLI.

- **eD2k (eDonkey2000) Protocol (Pure C11 Winsock2)**
  - Native parsing of `ed2k://|file|...` links (UTF-8 filenames, AICH, embedded sources & servers) and system `ed2k://` protocol association.
  - Multi-stage source discovery: embedded `|sources,ip:port|` → `|server,ip:port|` → `%LOCALAPPDATA%\AntGet\ed2k_servers.txt` → built-in public server list.
  - Purpose-built for eD2k/eMule networks: per-peer exclusive lease & exponential cooldown to prevent duplicate-IP bans, persistent connection reuse across segments, 3-chunk pipelining (with `>4 GB` extension support), and out-of-order 10 KB frame byte-coverage tracking for hole-free reassembly.
  - Mandatory end-to-end **eD2k MD4 root hash verification** (9,728,000-byte chunked MD4) before finalizing to disk.

- **Native HLS (`.m3u8`) VOD & Live Recording (`proto_hls`)**
  - **Zero-dependency** pure C11 HLS Master/Media playlist parser with multi-threaded TS segment fetching, quality tier detection (`1080p`/`720p`, etc.), and bitrate-based size estimation.
  - Supports fMP4 `#EXT-X-MAP`, `#EXT-X-BYTERANGE`, Windows CNG (`bcrypt.dll`) **AES-128-CBC decryption**, and DRM-protected stream detection (`SAMPLE-AES` / Widevine).
  - **Live Stream Recording**: Automatically detects live playlists (no `#EXT-X-ENDLIST`), supports max recording duration (minutes) or one-click **"Stop & Save"** from the toolbar/context menu to remux and save safely.

- **Online Video Parsing, Playlist Batching & Sidecar Tools (`yt-dlp` / `ffmpeg` / `deno`)**
  - **30+ Video & Audio Sites**: Built-in recognition for YouTube (videos, playlists, live), Bilibili (`b23.tv`, multi-part `BV`, live), X (Twitter), Douyin, TikTok, Instagram, Vimeo, Twitch, Dailymotion, Xiaohongshu, Weibo, AcFun, Niconico, SoundCloud, Facebook, Reddit, Tencent Video, Youku, iQIYI, MangoTV, DouYu, Huya, Kuaishou, and common redirect unwrapping.
  - **Original-Title Naming, Quality Selection & Live Remuxing**: The New Task dialog probes media metadata asynchronously, **auto-fills a sanitized filename from the original video title** (with an **Original** one-click restore button and live `.mp4` / `.m4a` sync when switching to Audio Only), supports quality/audio-only selection, batch selection for **YouTube playlists & Bilibili multi-part videos**, lossless `ffmpeg` muxing (`-c copy`), and MPEG-TS live recording with auto-remux to MP4 on stop.
  - **Supported Types Hint**: Built-in URL cue banner, compact summary bar, and a collapsible 4-category **Supported Links & File Types** card in the New Task dialog.
  - **Built-in Sidecar Tool Manager**: Auto-detects `yt-dlp.exe`, `ffmpeg.exe`, and `deno.exe` in `PATH` or `%LOCALAPPDATA%\AntGet\tools\`, with one-click GUI download/update and custom path support.
  - **Cookie Export & Setup Wizard**: Built-in wizard to handle Windows Chrome/Edge DPAPI-locked cookie databases—auto-scans Downloads/Desktop for `*cookie*.txt/.json`, supports clipboard paste or file import (Netscape `cookies.txt` & Cookie-Editor JSON) with multi-site merging, or one-click switching to Firefox cookie reading.

### 2. Dual-Theme Bilingual Native Win32 UI

- **Layered Splash Screen & Themed About Dialog**: GDI+ `UpdateLayeredWindow` rounded splash screen with high-DPI scaling.
- **One-Click Light / Dark Theme (`Ctrl+T`)**: Classic NetAnts light aesthetic alongside a modern dark flat theme (Windows 10/11 immersive dark titlebar, owner-drawn toolbar, dark headers, and custom-drawn checkboxes).
- **Live Chinese / English Switching**: Instant hot-switching across all windows, menus, tray, dialogs, and status messages.
- **Classic NetAnts Visual Inspectors**:
  - Vector-icon sidebar (All / Downloading / Paused / Completed / Errors with live badge counts).
  - **Ant Block Map**: Real-time segment grid with per-thread colors and byte-offset hover tooltips.
  - **Per-Thread Progress Cards (`Ant #1` – `Ant #16`)**, **60-second gradient speed graph**, and **thread-filterable engine logs**.
- **Desktop Productivity**:
  - **Smart Clipboard Monitor**: Startup snapshot + 120 ms debounce + self-copy suppression + modal guard, with separate toggles for direct files and video/M3U8 links.
  - **Floating Ant Basket**: Draggable desktop drop target (always-on-top toggle + OLE `IDropTarget` URL drop).
  - **Single-Instance & System Tray**: Command-line URL handoff to the active instance, minimize-to-tray background downloading, and completion notifications.

### 3. CLI (`antget-cli.exe`), Named Pipe IPC & MCP Server

- **`antget-cli.exe`**: Standalone zero-dependency CLI supporting direct multi-threaded downloads (`download` / `get` with `Ctrl+C` `.antmeta` checkpointing), metadata probing (`probe`), full queue control (`add` / `list` / `status` / `wait` / `pause` / `resume` / `restart` / `remove` / `logs` / `stats` / `config`), self-update (`update`), headless background daemon (`daemon`), and `--json` output.
- **User-Isolated Named Pipe IPC**: Current-user SID DACL-protected pipe (`\\.\pipe\AntGet_IPC_S<SessionId>`) syncing live with `AntGet.exe` or `daemon`.
- **Built-in MCP stdio Server (`antget-cli mcp`)**: Implements MCP JSON-RPC 2.0 (`2024-11-05` / `2025-03-26` / `2025-06-18`) with **10 Tools** and **4 read-only Resources** for Claude Desktop, Cursor, VS Code, and Antigravity.

### 4. Auto-Update & Windows Installer

- **GitHub Releases Auto-Update**: Available in both GUI (**Help -> Check for Updates...**) and CLI (`antget-cli update --check / --apply`), enforcing **PE binary validation** and **SHA-256 verification** (`SHA256SUMS.txt` / Release API `digest`) with atomic dual-binary replacement (`AntGet.exe` + `antget-cli.exe`) and rollback on failure.
- **Windows x64 Installer & Portable ZIP**: Bilingual Inno Setup 6 installer (per-user or all-users, `ed2k://` association, optional `--minimized` autostart, clean `PATH` registration/removal) plus portable ZIP with `SHA256SUMS.txt`.

---

## CLI & MCP Quick Start

```bat
:: 1. Direct multi-threaded download (HTTP/HTTPS, eD2k, or thunder://; Ctrl+C saves checkpoint)
build\antget-cli.exe download https://example.com/file.zip -d C:\Downloads -t 8

:: 2. Probe URL metadata (protocol, filename, size, Range support, eD2k hash)
build\antget-cli.exe probe https://example.com/file.zip --json

:: 3. Add a task to the running AntGet GUI (or daemon) and wait for completion
build\antget-cli.exe add https://example.com/file.zip --wait
build\antget-cli.exe list

:: 4. Check or apply GitHub Releases updates
build\antget-cli.exe update --check --json
build\antget-cli.exe update --apply
```

### Execution Modes (Standalone vs. GUI/Daemon IPC)

| Command | Default Mode | Behavior |
| :--- | :--- | :--- |
| `download` / `get` | **Standalone** | Runs the engine directly inside `antget-cli.exe` without starting or modifying the GUI queue. |
| `probe` | **Standalone** | Probes protocol, filename, size, Range support, and eD2k hash in-process. |
| `add` / `list` / `status` / `wait` / `pause` / `resume` / `restart` / `remove` / `logs` / `stats` / `config` / `mcp` | **GUI/Daemon IPC First** | 1. Connects to running `AntGet.exe` or `daemon` via Named Pipe;<br>2. If offline, silently launches `AntGet.exe --tray` from the same folder;<br>3. If `AntGet.exe` is absent, falls back to standalone in-process engine. |
| `update` | **In-Place Check/Apply** | Queries latest GitHub Release; `--apply` downloads, verifies both binaries, and coordinates restart replacement. |
| `daemon` | **Headless Daemon** | Runs a windowless background queue manager exposing the Named Pipe for CLI/MCP clients. |

Common global flags:
- `--standalone`: Force in-process execution without connecting to or launching GUI.
- `--ipc`: Require an active `AntGet.exe` / `daemon` pipe (exit code `4` if offline).
- `--no-auto-launch`: Fall back to standalone instead of launching `AntGet.exe --tray`.
- `--json` / `--pipe <name>`: Switch to structured JSON output or a custom Named Pipe name.

### MCP Server Tools & Resources

- **10 MCP Tools**: `antget_probe_url`, `antget_add_download`, `antget_list_tasks`, `antget_get_task`, `antget_wait_task`, `antget_control_task`, `antget_remove_task`, `antget_get_task_logs`, `antget_get_stats`, `antget_check_update`.
- **4 MCP Resources**: `antget://tasks`, `antget://config`, `antget://tasks/{id}`, `antget://tasks/{id}/logs`.

**Example MCP Client Config (Claude Desktop / Cursor / VS Code / Antigravity)**:

```json
{
  "mcpServers": {
    "antget": {
      "command": "C:\\Path\\To\\antget-cli.exe",
      "args": ["mcp"]
    }
  }
}
```

> Use `["mcp", "--mode", "standalone"]` to run without a GUI in headless environments.

---

## Building from Source

Compatible with **MinGW-w64 (GCC)** (recommended) and **Visual Studio (MSVC)**, producing `AntGet.exe`, `antget-cli.exe`, and `test_core.exe`:

### Option 1: Batch Script (MinGW-w64)

```bat
cmd /c build.bat
```

Outputs are placed in `build\AntGet.exe`, `build\antget-cli.exe`, and `build\test_core.exe`.

### Option 2: Makefile (MSYS2 / MinGW-w64)

```bash
make
make test
```

### Option 3: CMake (MinGW-w64 & MSVC)

```bash
cmake -B build
cmake --build build --config Release
```

---

## Automated Verification (Offline Unit & E2E Tests)

All tests run **100% offline** with no external network required:

```bat
:: 1. Pure C11 core unit tests (359 assertions)
build\test_core.exe

:: 2. HTTP Range multi-threaded concurrency, cold resume, fallback & SHA-256 (3 scenarios)
python tests\range_test_server.py --self-test build\test_core.exe

:: 3. eD2k Mock Server/Peer discovery, out-of-order reassembly, MD4 tamper rejection & 8-thread stress (4 scenarios)
python tests\ed2k_test_server.py --self-test build\test_core.exe

:: 4. HLS Master/VOD TS, fMP4 BYTERANGE/MAP, DRM rejection & live recording (5 scenarios)
python tests\hls_test_server.py --self-test build\test_core.exe

:: 5. Offline Mock yt-dlp quality/DASH size estimation, Bilibili multi-part & live muxing (5 scenarios)
python tests\ytdlp_mock_test.py --self-test build\test_core.exe

:: 6. Offline Mock GitHub Releases API, PE+SHA256 verification & dual-binary update (8 scenarios)
python tests\update_test_server.py --self-test build\test_core.exe

:: 7. CLI download/probe, Daemon Named Pipe IPC, MCP stdio & CLI update E2E
python tests\cli_mcp_test.py --self-test build\antget-cli.exe
```

---

## Windows Installer & CI Releases

Local packaging requires [Inno Setup 6](https://jrsoftware.org/isinfo.php) (or `winget install JRSoftware.InnoSetup`):

```bat
cmd /c build.bat
python installer\package.py --check-imports --out-dir dist
```

- `--check-imports` verifies that `AntGet.exe` and `antget-cli.exe` only import built-in Windows system DLLs (zero third-party runtime dependencies).
- Artifacts generated in `dist\`:
  - `AntGet-<ver>-win64-setup.exe`: Bilingual Windows x64 installer
  - `AntGet-<ver>-win64-portable.zip`: Portable archive (`AntGet.exe`, `antget-cli.exe`, `README.md`)
  - `AntGet.exe`, `antget-cli.exe`, and `SHA256SUMS.txt`

Pushing a `v*` tag (e.g. `git tag v1.4.0 && git push origin v1.4.0`) triggers GitHub Actions (`.github/workflows/build.yml`) to build, run all unit/E2E tests, verify PE imports, package the installer/portable ZIP, run silent install/uninstall smoke tests, and publish the GitHub Release.
