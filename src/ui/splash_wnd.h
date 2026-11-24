#ifndef ANT_SPLASH_WND_H
#define ANT_SPLASH_WND_H

#include "common.h"

HWND ant_splash_create(HINSTANCE hInst);
void ant_splash_set_progress(HWND hwndSplash, float progress, const wchar_t *status_text);
/* Smoothly animates progress to target over duration_ms while pumping messages.
   Returns false if user dismissed the splash early (click or ESC). */
bool ant_splash_animate_to(HWND hwndSplash, float target_progress, const wchar_t *status_text, DWORD duration_ms);
void ant_splash_close(HWND hwndSplash);

#endif /* ANT_SPLASH_WND_H */
