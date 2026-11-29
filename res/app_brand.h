#ifndef ANT_APP_BRAND_H
#define ANT_APP_BRAND_H

/* ============================================================================
 * Single Source of Truth for Application Branding
 *
 * Update the brand constants below to rename the app across all C source
 * files, i18n strings, dialogs, splash screen, storage path, mutex, window
 * classes, User-Agent, and Win32 VERSIONINFO resources in one place.
 * (Also update APP_NAME at the top of build.bat, Makefile, and CMakeLists.txt
 *  if changing the output executable filename.)
 * ============================================================================ */

/* Primary Brand Names (UTF-16 wide literals for C / Win32 API) */
#define ANT_BRAND_EN              L"AntGet"
#define ANT_BRAND_ZH              L"网络蚂蚁"

/* Version Metadata */
#define ANT_BRAND_VERSION         L"1.4"
#define ANT_BRAND_VERSION_A       "1.4"
#define ANT_BRAND_VERSION_FULL_A  "1.4.0.0"
#define ANT_BRAND_VERSION_NUM     1,4,0,0
#define ANT_BRAND_BADGE           L"v" ANT_BRAND_VERSION L" Pro"

/* Derived Wide Branding Constants (auto-composed at compile time) */
#define ANT_BRAND_TITLE_ZH        ANT_BRAND_EN L" - " ANT_BRAND_ZH
#define ANT_BRAND_TITLE_EN        ANT_BRAND_EN
#define ANT_BRAND_USER_AGENT      ANT_BRAND_EN L"/" ANT_BRAND_VERSION L" (Windows NT; Win32)"
#define ANT_BRAND_MUTEX           L"Local\\" ANT_BRAND_EN L"_SingleInstance_Mutex"
#define ANT_BRAND_DATA_DIR        ANT_BRAND_EN
#define ANT_BRAND_MAIN_CLASS      ANT_BRAND_EN L"MainWnd"
#define ANT_BRAND_SPLASH_CLASS    ANT_BRAND_EN L"SplashWnd"

/* ANSI literals for Win32 VERSIONINFO resource (res/app.rc & res/cli.rc) */
#define ANT_BRAND_EN_A            "AntGet"
#define ANT_BRAND_EXE_A           "AntGet.exe"
#define ANT_BRAND_DESC_A          "AntGet - High-Speed Multi-threaded Downloader"
#define ANT_BRAND_CLI_NAME_A      "antget-cli"
#define ANT_BRAND_CLI_EXE_A       "antget-cli.exe"
#define ANT_BRAND_CLI_DESC_A      "AntGet CLI & MCP Server"

/* GitHub Releases Auto-Update Source */
#define ANT_BRAND_GITHUB_OWNER    L"TonyWoo"
#define ANT_BRAND_GITHUB_REPO     L"AntDownloadManager"
#define ANT_BRAND_GITHUB_SLUG     ANT_BRAND_GITHUB_OWNER L"/" ANT_BRAND_GITHUB_REPO
#define ANT_BRAND_RELEASES_API    L"https://api.github.com/repos/" ANT_BRAND_GITHUB_SLUG L"/releases/latest"
#define ANT_BRAND_RELEASES_PAGE   L"https://github.com/" ANT_BRAND_GITHUB_SLUG L"/releases"
#define ANT_BRAND_EXE_W           ANT_BRAND_EN L".exe"
#define ANT_BRAND_CLI_NAME_W      L"antget-cli"
#define ANT_BRAND_CLI_EXE_W       L"antget-cli.exe"

#endif /* ANT_APP_BRAND_H */
