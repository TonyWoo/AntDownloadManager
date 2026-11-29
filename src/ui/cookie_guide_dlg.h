#ifndef ANT_COOKIE_GUIDE_DLG_H
#define ANT_COOKIE_GUIDE_DLG_H

#include "common.h"

/* Modal dual-theme Cookie Export & Setup Guide dialog.
 * context_url may be NULL, or the failing URL to show site-specific status.
 * Returns true if cookies.txt was imported or the Cookies mode was updated. */
bool ant_show_cookie_guide_dialog(HWND hwndParent, const wchar_t *context_url);

#endif /* ANT_COOKIE_GUIDE_DLG_H */
