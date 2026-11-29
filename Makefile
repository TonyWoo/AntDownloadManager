# Makefile for MinGW-w64 GCC (MSYS2 / standalone MinGW-w64)
APP_NAME := AntGet
CC       ?= gcc
WINDRES  ?= windres

CFLAGS  := -std=c11 -O2 -Wall -Wextra -Wno-unused-parameter \
           -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0601 \
           -finput-charset=UTF-8 -Isrc -Ires

LDFLAGS := -mwindows -municode -static-libgcc
LIBS    := -lwinhttp -lws2_32 -lbcrypt -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lgdi32 -lgdiplus -luser32 -ladvapi32 -lshlwapi

CORE_SRCS := \
	src/util/crc32.c \
	src/util/md4.c \
	src/util/ed2k_link.c \
	src/util/url_parser.c \
	src/util/json_min.c \
	src/util/cookie_util.c \
	src/util/media_detect.c \
	src/util/m3u8_parser.c \
	src/util/ring_log.c \
	src/util/i18n.c \
	src/core/speed_meter.c \
	src/core/task.c \
	src/core/storage.c \
	src/core/protocol.c \
	src/core/http_client.c \
	src/core/sidecar.c \
	src/core/media_probe.c \
	src/core/proto_http.c \
	src/core/proto_ed2k.c \
	src/core/proto_hls.c \
	src/core/proto_ytdlp.c \
	src/core/engine.c

UI_SRCS := \
	src/main.c \
	src/app.c \
	src/ui/gfx.c \
	src/ui/theme.c \
	src/ui/sidebar_ctrl.c \
	src/ui/task_list.c \
	src/ui/block_map_ctrl.c \
	src/ui/thread_view_ctrl.c \
	src/ui/speed_graph_ctrl.c \
	src/ui/log_panel.c \
	src/ui/new_task_dlg.c \
	src/ui/settings_dlg.c \
	src/ui/cookie_guide_dlg.c \
	src/ui/about_dlg.c \
	src/ui/splash_wnd.c \
	src/ui/tray_icon.c \
	src/ui/drop_basket.c \
	src/ui/main_window.c

SRCS := $(CORE_SRCS) $(UI_SRCS)
OBJS := $(patsubst %.c,build/%.o,$(SRCS))
RES_OBJ := build/res/app.o

TARGET := build/$(APP_NAME).exe
TEST_BIN := build/test_core.exe

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS) $(RES_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) $(RES_OBJ) -o $@ $(LDFLAGS) $(LIBS)

build/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(RES_OBJ): res/app.rc res/resource.h res/app_brand.h res/app.manifest res/ant.ico res/logo.png
	@mkdir -p $(dir $@)
	$(WINDRES) -Ires -O coff res/app.rc -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

$(TEST_BIN): tests/test_core.c $(CORE_SRCS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_core.c $(CORE_SRCS) -o $@ -static-libgcc -lwinhttp -lws2_32 -lbcrypt -lshlwapi -lshell32 -ladvapi32 -luser32

clean:
	rm -rf build
