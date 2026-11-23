#ifndef ANT_DROP_BASKET_H
#define ANT_DROP_BASKET_H

#include "common.h"

#define ANT_BASKET_CLASS L"AntDropBasketWnd"

bool ant_basket_register(HINSTANCE hInst);
HWND ant_basket_create(HWND hwndMain, HINSTANCE hInst);
void ant_basket_update(HWND hwndBasket, double total_bps, int active_tasks, double avg_progress);
void ant_basket_set_visible(HWND hwndBasket, bool visible);
void ant_basket_set_topmost(HWND hwndBasket, bool topmost);

#endif /* ANT_DROP_BASKET_H */
