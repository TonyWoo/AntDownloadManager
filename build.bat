@echo off
setlocal

set "APP_NAME=AntGet"
set "CLI_NAME=antget-cli"

where gcc >nul 2>nul
if %errorlevel% neq 0 (
    if exist "C:\msys64\mingw64\bin\gcc.exe" (
        set "PATH=C:\msys64\mingw64\bin;C:\msys64\usr\bin;%PATH%"
    )
)

where gcc >nul 2>nul
if %errorlevel% neq 0 (
    echo [ERROR] MinGW-w64 gcc not found. Please add MinGW-w64 bin directory to PATH.
    exit /b 1
)

if not exist build mkdir build
if not exist build\res mkdir build\res

set "CFLAGS=-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 -finput-charset=UTF-8 -Isrc -Ires"
set "CORE_SRCS=src\util\crc32.c src\util\md4.c src\util\sha256.c src\util\ed2k_link.c src\util\url_parser.c src\util\cookie_util.c src\util\media_detect.c src\util\m3u8_parser.c src\util\ring_log.c src\util\i18n.c src\util\json.c src\core\speed_meter.c src\core\task.c src\core\storage.c src\core\protocol.c src\core\http_client.c src\core\sidecar.c src\core\media_probe.c src\core\proto_http.c src\core\proto_ed2k.c src\core\proto_hls.c src\core\proto_ytdlp.c src\core\engine.c src\core\updater.c src\core\task_manager.c src\core\rpc_service.c src\core\ipc_pipe.c"
set "UI_SRCS=src\main.c src\app.c src\ui\gfx.c src\ui\theme.c src\ui\sidebar_ctrl.c src\ui\task_list.c src\ui\block_map_ctrl.c src\ui\thread_view_ctrl.c src\ui\speed_graph_ctrl.c src\ui\log_panel.c src\ui\new_task_dlg.c src\ui\settings_dlg.c src\ui\cookie_guide_dlg.c src\ui\about_dlg.c src\ui\update_dlg.c src\ui\splash_wnd.c src\ui\tray_icon.c src\ui\drop_basket.c src\ui\main_window.c"
set "CLI_LIB_SRCS=src\cli\cli_backend.c src\cli\mcp_server.c"
set "CLI_SRCS=src\cli\cli_main.c src\cli\cli_cmd.c %CLI_LIB_SRCS%"
set "CORE_LIBS=-lwinhttp -lws2_32 -lbcrypt -lshlwapi -lshell32 -ladvapi32 -luser32"

echo [1/4] Compiling resources...
windres -Ires -O coff res\app.rc -o build\res\app.o
if %errorlevel% neq 0 exit /b 1
windres -Ires -O coff res\cli.rc -o build\res\cli.o
if %errorlevel% neq 0 exit /b 1

echo [2/4] Compiling %APP_NAME%.exe...
gcc %CFLAGS% -municode -mwindows -static-libgcc %UI_SRCS% %CORE_SRCS% build\res\app.o -o build\%APP_NAME%.exe -lwinhttp -lws2_32 -lbcrypt -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -lgdiplus -luser32 -ladvapi32 -lshlwapi
if %errorlevel% neq 0 exit /b 1

echo [3/4] Compiling %CLI_NAME%.exe...
gcc %CFLAGS% -municode -static-libgcc %CLI_SRCS% %CORE_SRCS% build\res\cli.o -o build\%CLI_NAME%.exe %CORE_LIBS%
if %errorlevel% neq 0 exit /b 1

echo [4/4] Compiling test_core.exe...
gcc %CFLAGS% -static-libgcc tests\test_core.c %CORE_SRCS% %CLI_LIB_SRCS% -o build\test_core.exe %CORE_LIBS%
if %errorlevel% neq 0 exit /b 1

echo [OK] Build succeeded: build\%APP_NAME%.exe, build\%CLI_NAME%.exe
endlocal
