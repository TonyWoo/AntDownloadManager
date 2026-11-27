cmake_minimum_required(VERSION 3.16)
project(AntDownloadManager C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(APP_SOURCES
    src/main.c
    src/app.c
    src/util/crc32.c
    src/util/url_parser.c
    src/util/ring_log.c
    src/util/i18n.c
    src/core/speed_meter.c
    src/core/task.c
    src/core/storage.c
    src/core/http_client.c
    src/core/engine.c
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
    src/ui/about_dlg.c
    src/ui/splash_wnd.c
    src/ui/tray_icon.c
    src/ui/drop_basket.c
    src/ui/main_window.c
    res/app.rc
)

add_executable(AntDownloadManager WIN32 ${APP_SOURCES})
target_include_directories(AntDownloadManager PRIVATE src res)
target_compile_definitions(AntDownloadManager PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)

target_link_libraries(AntDownloadManager PRIVATE
    winhttp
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
    target_compile_options(AntDownloadManager PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
elseif(MINGW)
    target_compile_options(AntDownloadManager PRIVATE -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8 -municode)
    target_link_options(AntDownloadManager PRIVATE -municode -static-libgcc)
endif()

# Unit test executable for core logic
add_executable(test_core
    tests/test_core.c
    src/util/crc32.c
    src/util/url_parser.c
    src/util/ring_log.c
    src/util/i18n.c
    src/core/speed_meter.c
    src/core/task.c
    src/core/storage.c
    src/core/http_client.c
    src/core/engine.c
)
target_include_directories(test_core PRIVATE src res)
target_compile_definitions(test_core PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)
target_link_libraries(test_core PRIVATE winhttp shlwapi shell32 advapi32 user32)
if(MSVC)
    target_compile_options(test_core PRIVATE /W4 /utf-8 /D_CRT_SECURE_NO_WARNINGS)
elseif(MINGW)
    target_compile_options(test_core PRIVATE -Wall -Wextra -Wno-unused-parameter -finput-charset=UTF-8)
    target_link_options(test_core PRIVATE -static-libgcc)
endif()
