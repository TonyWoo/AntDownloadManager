cmake_minimum_required(VERSION 3.16)
set(APP_NAME "AntGet")
set(CLI_NAME "antget-cli")
project(${APP_NAME} C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CORE_SOURCES
    src/util/crc32.c
    src/util/md4.c
    src/util/sha256.c
    src/util/ed2k_link.c
    src/util/url_parser.c
    src/util/cookie_util.c
    src/util/media_detect.c
    src/util/m3u8_parser.c
    src/util/ring_log.c
    src/util/i18n.c
    src/util/json.c
    src/core/speed_meter.c
    src/core/task.c
    src/core/storage.c
    src/core/protocol.c
    src/core/http_client.c
    src/core/sidecar.c
    src/core/media_probe.c
    src/core/proto_http.c
    src/core/proto_ed2k.c
    src/core/proto_hls.c
    src/core/proto_ytdlp.c
    src/core/engine.c
    src/core/updater.c
    src/core/task_manager.c
    src/core/rpc_service.c
    src/core/ipc_pipe.c
)

set(UI_SOURCES
    src/main.c
    src/app.c
    src/ui/gfx.c
    src/ui/theme.c
    src/ui/sidebar_ctrl.c
    src/ui/task_list.c
    src/ui/block_map_ctrl.c
    src/ui/thread_view_ctrl.c
    src/ui/speed_graph_ctrl.c
    src/ui/log_panel.c
    src/ui/new_task_dlg.c
    src/ui/settings_dlg.c
    src/ui/cookie_guide_dlg.c
    src/ui/about_dlg.c
    src/ui/update_dlg.c
    src/ui/splash_wnd.c
    src/ui/tray_icon.c
    src/ui/drop_basket.c
    src/ui/main_window.c
    res/app.rc
)

set(CLI_LIB_SOURCES
    src/cli/cli_backend.c
    src/cli/mcp_server.c
)

set(CLI_SOURCES
    src/cli/cli_main.c
    src/cli/cli_cmd.c
    ${CLI_LIB_SOURCES}
    res/cli.rc
)

# GUI Executable: AntGet.exe
add_executable(${APP_NAME} WIN32 ${CORE_SOURCES} ${UI_SOURCES})
target_include_directories(${APP_NAME} PRIVATE src res)
target_compile_definitions(${APP_NAME} PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)
target_link_libraries(${APP_NAME} PRIVATE
    winhttp
    ws2_32
    bcrypt
    comctl32
    comdlg32
    shell32
    ole32
    uuid
    gdi32
    gdiplus
    user32
    advapi32
    shlwapi
)
if(MSVC)
    target_compile_options(${APP_NAME} PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
elseif(MINGW)
    target_compile_options(${APP_NAME} PRIVATE -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8 -municode)
    target_link_options(${APP_NAME} PRIVATE -municode -static-libgcc)
endif()

# CLI + MCP Executable: antget-cli.exe
add_executable(${CLI_NAME} ${CORE_SOURCES} ${CLI_SOURCES})
target_include_directories(${CLI_NAME} PRIVATE src res)
target_compile_definitions(${CLI_NAME} PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)
target_link_libraries(${CLI_NAME} PRIVATE winhttp ws2_32 bcrypt shlwapi shell32 advapi32 user32)
if(MSVC)
    target_compile_options(${CLI_NAME} PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
elseif(MINGW)
    target_compile_options(${CLI_NAME} PRIVATE -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8 -municode)
    target_link_options(${CLI_NAME} PRIVATE -municode -static-libgcc)
endif()

# Unit test executable for core + MCP logic
add_executable(test_core tests/test_core.c ${CORE_SOURCES} ${CLI_LIB_SOURCES})
target_include_directories(test_core PRIVATE src res)
target_compile_definitions(test_core PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)
target_link_libraries(test_core PRIVATE winhttp ws2_32 bcrypt shlwapi shell32 advapi32 user32)
if(MSVC)
    target_compile_options(test_core PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
elseif(MINGW)
    target_compile_options(test_core PRIVATE -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8)
    target_link_options(test_core PRIVATE -static-libgcc)
endif()
