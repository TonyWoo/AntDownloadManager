#ifndef ANT_COMMON_H
#define ANT_COMMON_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <process.h>

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "app_brand.h"

/* Core Limits & Tuning */
#define ANT_APP_NAME            ANT_BRAND_TITLE_ZH
#define ANT_USER_AGENT          ANT_BRAND_USER_AGENT

#define ANT_MAX_THREADS         16
#define ANT_DEFAULT_THREADS     8
#define ANT_MAX_SEGMENTS        128
#define ANT_MAX_TASKS           256
#define ANT_MAX_URL             2048
#define ANT_MIN_SPLIT_SIZE      (256ULL * 1024ULL)   /* 256 KB minimum segment */
#define ANT_WRITE_BUF_SIZE      (64U * 1024U)        /* 64 KB per-thread write buffer */
#define ANT_MAX_RETRIES         5
#define ANT_SPEED_HISTORY       60                   /* 60 seconds graph history */
#define ANT_UI_TIMER_MS         150                  /* 150ms UI refresh cadence */

/* Custom Application Window Messages */
#define WM_APP_TASK_EVENT         (WM_APP + 1)
#define WM_APP_TRAY_ICON          (WM_APP + 2)
#define WM_APP_BASKET_DROP        (WM_APP + 3)
#define WM_APP_SHOW_MAIN          (WM_APP + 4)
#define WM_APP_OPEN_URL           (WM_APP + 5)
#define WM_APP_UPDATE_CHECK_DONE  (WM_APP + 6)
#define WM_APP_UPDATE_DL_PROGRESS (WM_APP + 7)
#define WM_APP_UPDATE_DL_DONE     (WM_APP + 8)
#define WM_APP_IPC_SYNC           (WM_APP + 9)

/* WM_COPYDATA payload identifier for cross-process URL handoff */
#define ANT_COPYDATA_OPEN_URL   0x414E5431UL /* 'ANT1' */

/* Task Event Sub-codes (wParam of WM_APP_TASK_EVENT) */
#define ANT_EVT_STATE_CHANGED   1
#define ANT_EVT_COMPLETED       2
#define ANT_EVT_ERROR           3
#define ANT_EVT_FILENAME_READY  4

/* Category Filter IDs */
typedef enum {
    CAT_ALL = 0,
    CAT_DOWNLOADING = 1,
    CAT_PAUSED = 2,
    CAT_COMPLETED = 3,
    CAT_ERROR = 4
} AntCategory;

/* Distinct colors for up to 16 Ant threads (bright & readable on light NetAnts UI) */
static inline COLORREF ant_thread_color(int idx) {
    static const COLORREF palette[ANT_MAX_THREADS] = {
        RGB(0, 120, 215),   /* #1  Blue */
        RGB(230, 126, 34),  /* #2  Orange */
        RGB(142, 68, 173),  /* #3  Purple */
        RGB(0, 168, 150),   /* #4  Teal */
        RGB(214, 48, 49),   /* #5  Crimson */
        RGB(22, 160, 133),  /* #6  Green Sea */
        RGB(41, 128, 185),  /* #7  Belize Blue */
        RGB(192, 57, 43),   /* #8  Pomegranate */
        RGB(155, 89, 182),  /* #9  Amethyst */
        RGB(211, 84, 0),    /* #10 Pumpkin */
        RGB(52, 73, 94),    /* #11 Wet Asphalt */
        RGB(39, 174, 96),   /* #12 Nephritis */
        RGB(232, 67, 147),  /* #13 Pink */
        RGB(9, 132, 227),   /* #14 Electron Blue */
        RGB(108, 92, 231),  /* #15 Exodus Fruit */
        RGB(181, 52, 113)   /* #16 Berry */
    };
    if (idx < 0) return RGB(100, 100, 100);
    return palette[idx % ANT_MAX_THREADS];
}

/* Safe string copy helper */
static inline void ant_wstrcpy(wchar_t *dst, size_t dst_cap, const wchar_t *src) {
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = L'\0';
        return;
    }
    wcsncpy(dst, src, dst_cap - 1);
    dst[dst_cap - 1] = L'\0';
}

static inline void ant_strcpy(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_cap) len = dst_cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

#endif /* ANT_COMMON_H */
