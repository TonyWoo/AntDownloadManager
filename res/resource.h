#ifndef ANT_RESOURCE_H
#define ANT_RESOURCE_H

#define IDI_APP_ICON            101

/* Menu & Toolbar Command IDs */
#define IDM_FILE_NEW            1001
#define IDM_FILE_EXIT           1002

#define IDM_TASK_START          1101
#define IDM_TASK_PAUSE          1102
#define IDM_TASK_START_ALL      1103
#define IDM_TASK_PAUSE_ALL      1104
#define IDM_TASK_DELETE         1105
#define IDM_TASK_DELETE_FILE    1106
#define IDM_TASK_OPEN_DIR       1107
#define IDM_TASK_OPEN_FILE      1108
#define IDM_TASK_COPY_URL       1109
#define IDM_TASK_RESTART        1110

#define IDM_VIEW_BASKET         1201
#define IDM_VIEW_TOPMOST_BASKET 1202
#define IDM_VIEW_SHOW_MAIN      1203
#define IDM_VIEW_THEME_LIGHT    1204
#define IDM_VIEW_THEME_DARK     1205
#define IDM_VIEW_THEME_TOGGLE   1206
#define IDM_VIEW_MENU_POPUP     1207

#define IDM_HELP_ABOUT          1301

/* Control IDs */
#define IDC_TOOLBAR             2001
#define IDC_SIDEBAR             2002
#define IDC_TASK_LIST           2003
#define IDC_DETAIL_TAB          2004
#define IDC_BLOCK_MAP           2005
#define IDC_THREAD_VIEW         2006
#define IDC_SPEED_GRAPH         2007
#define IDC_LOG_PANEL           2008
#define IDC_STATUSBAR           2009

/* Log Panel Child IDs */
#define IDC_LOG_FILTER          2101
#define IDC_LOG_CLEAR           2102
#define IDC_LOG_LIST            2103

/* New Task Dialog Control IDs */
#define IDC_NEW_URL             2201
#define IDC_NEW_DIR             2202
#define IDC_NEW_BROWSE          2203
#define IDC_NEW_FILENAME        2204
#define IDC_NEW_THREADS         2205
#define IDC_NEW_LIMIT           2206
#define IDC_NEW_AUTOSTART       2207
#define IDC_NEW_OK              IDOK
#define IDC_NEW_CANCEL          IDCANCEL

#endif /* ANT_RESOURCE_H */
