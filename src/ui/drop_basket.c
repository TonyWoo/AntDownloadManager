#include "ui/drop_basket.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"
#include "util/i18n.h"
#include <ole2.h>

#define BASKET_W 144
#define BASKET_H 64
#define BASKET_HIST 24

typedef struct AntBasketDropTarget AntBasketDropTarget;

typedef struct {
    HWND hwndMain;
    double total_bps;
    int active_tasks;
    double avg_progress;
    double spark[BASKET_HIST];
    int spark_pos;
    bool drag_hover;
    AntBasketDropTarget *drop_target;
} BasketState;

/* ---------- Pure C OLE IDropTarget ---------- */
struct AntBasketDropTarget {
    IDropTarget iface;
    LONG ref_count;
    HWND hwndBasket;
};

static bool extract_url_from_data_object(IDataObject *pDataObj, wchar_t *out, size_t cap) {
    if (!pDataObj || !out) return false;
    out[0] = L'\0';

    FORMATETC fmt = { CF_UNICODETEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM stg;
    memset(&stg, 0, sizeof(stg));
    if (SUCCEEDED(pDataObj->lpVtbl->GetData(pDataObj, &fmt, &stg)) && stg.hGlobal) {
        const wchar_t *txt = (const wchar_t *)GlobalLock(stg.hGlobal);
        if (txt && ant_is_supported_url(txt)) {
            size_t i = 0;
            while (txt[i] && txt[i] != L'\r' && txt[i] != L'\n' && i + 1 < cap) {
                out[i] = txt[i];
                i++;
            }
            out[i] = L'\0';
        }
        if (txt) GlobalUnlock(stg.hGlobal);
        ReleaseStgMedium(&stg);
        if (out[0]) return true;
    }

    UINT cfUrlW = RegisterClipboardFormatW(L"UniformResourceLocatorW");
    if (cfUrlW) {
        FORMATETC fmt2 = { (CLIPFORMAT)cfUrlW, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        memset(&stg, 0, sizeof(stg));
        if (SUCCEEDED(pDataObj->lpVtbl->GetData(pDataObj, &fmt2, &stg)) && stg.hGlobal) {
            const wchar_t *txt = (const wchar_t *)GlobalLock(stg.hGlobal);
            if (txt && ant_is_supported_url(txt)) ant_wstrcpy(out, cap, txt);
            if (txt) GlobalUnlock(stg.hGlobal);
            ReleaseStgMedium(&stg);
            if (out[0]) return true;
        }
    }
    return false;
}

static HRESULT STDMETHODCALLTYPE dt_QueryInterface(IDropTarget *This, REFIID riid, void **ppv) {
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDropTarget)) {
        *ppv = This;
        This->lpVtbl->AddRef(This);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE dt_AddRef(IDropTarget *This) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    return (ULONG)InterlockedIncrement(&dt->ref_count);
}

static ULONG STDMETHODCALLTYPE dt_Release(IDropTarget *This) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    LONG r = InterlockedDecrement(&dt->ref_count);
    if (r == 0) free(dt);
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE dt_DragEnter(IDropTarget *This, IDataObject *pDataObj,
                                              DWORD grfKeyState, POINTL pt, DWORD *pdwEffect) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    wchar_t tmp[ANT_MAX_URL];
    if (extract_url_from_data_object(pDataObj, tmp, ANT_MAX_URL)) {
        *pdwEffect = DROPEFFECT_COPY;
        BasketState *st = (BasketState *)GetWindowLongPtrW(dt->hwndBasket, GWLP_USERDATA);
        if (st) {
            st->drag_hover = true;
            InvalidateRect(dt->hwndBasket, NULL, FALSE);
        }
    } else {
        *pdwEffect = DROPEFFECT_NONE;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_DragOver(IDropTarget *This, DWORD grfKeyState,
                                             POINTL pt, DWORD *pdwEffect) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    BasketState *st = (BasketState *)GetWindowLongPtrW(dt->hwndBasket, GWLP_USERDATA);
    *pdwEffect = (st && st->drag_hover) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_DragLeave(IDropTarget *This) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    BasketState *st = (BasketState *)GetWindowLongPtrW(dt->hwndBasket, GWLP_USERDATA);
    if (st) {
        st->drag_hover = false;
        InvalidateRect(dt->hwndBasket, NULL, FALSE);
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dt_Drop(IDropTarget *This, IDataObject *pDataObj,
                                         DWORD grfKeyState, POINTL pt, DWORD *pdwEffect) {
    AntBasketDropTarget *dt = (AntBasketDropTarget *)This;
    BasketState *st = (BasketState *)GetWindowLongPtrW(dt->hwndBasket, GWLP_USERDATA);
    if (st) {
        st->drag_hover = false;
        InvalidateRect(dt->hwndBasket, NULL, FALSE);
    }

    wchar_t *url_copy = (wchar_t *)calloc(ANT_MAX_URL, sizeof(wchar_t));
    if (url_copy && extract_url_from_data_object(pDataObj, url_copy, ANT_MAX_URL)) {
        *pdwEffect = DROPEFFECT_COPY;
        if (st && st->hwndMain) {
            PostMessageW(st->hwndMain, WM_APP_BASKET_DROP, 0, (LPARAM)url_copy);
        } else {
            free(url_copy);
        }
    } else {
        free(url_copy);
        *pdwEffect = DROPEFFECT_NONE;
    }
    return S_OK;
}

static IDropTargetVtbl g_drop_target_vtbl = {
    dt_QueryInterface, dt_AddRef, dt_Release,
    dt_DragEnter, dt_DragOver, dt_DragLeave, dt_Drop
};

/* ---------- Theme-Aware Floating Ant Basket Rendering ---------- */
static void paint_basket(HWND hwnd, BasketState *st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    const AntThemeColors *c = ant_theme_colors();
    bool dark = ant_theme_is_dark();

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    COLORREF bg_col = st->drag_hover ? c->basket_hover_bg : c->basket_bg;
    COLORREF border_col = st->drag_hover ? c->accent : c->basket_border;
    int bw = (st->drag_hover || dark) ? 2 : 1;

    HBRUSH bgBr = CreateSolidBrush(bg_col);
    HPEN bPen = CreatePen(PS_SOLID, bw, border_col);
    HGDIOBJ ob = SelectObject(memDC, bgBr);
    HGDIOBJ op = SelectObject(memDC, bPen);
    Rectangle(memDC, 0, 0, w, h);
    SelectObject(memDC, ob);
    SelectObject(memDC, op);
    DeleteObject(bgBr);
    DeleteObject(bPen);

    /* Top accent line in light mode */
    if (!dark) {
        RECT topStrip = { 1, 1, w - 1, 5 };
        HBRUSH stripBr = CreateSolidBrush(st->active_tasks > 0 ? c->progress_done : c->accent);
        FillRect(memDC, &topStrip, stripBr);
        DeleteObject(stripBr);
    }

    if (!ant_gfx_draw_app_logo(memDC, 8.0f, 12.0f, 32.0f, 32.0f) && g_app.hIconBig) {
        DrawIconEx(memDC, 10, 14, g_app.hIconBig, 28, 28, 0, NULL, DI_NORMAL);
    }

    SetBkMode(memDC, TRANSPARENT);

    if (st->drag_hover) {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, c->accent);
        RECT tr = { 42, 10, w - 8, 46 };
        DrawTextW(memDC, ant_tr(STR_BASKET_DROP_PROMPT), -1, &tr, DT_CENTER | DT_VCENTER);
        SelectObject(memDC, of);
    } else if (st->active_tasks > 0) {
        wchar_t spd[32], sub[48];
        ant_format_speed(st->total_bps, spd, 32);
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, dark ? c->text_primary : c->status_ok);
        RECT r1 = { 42, 10, w - 8, 28 };
        DrawTextW(memDC, spd, -1, &r1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, g_app.hFontSmall);
        SetTextColor(memDC, c->text_secondary);
        swprintf(sub, 48, ant_tr(STR_BASKET_ACTIVE_FMT), st->active_tasks, st->avg_progress);
        RECT r2 = { 42, 28, w - 8, 45 };
        DrawTextW(memDC, sub, -1, &r2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    } else {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, c->text_primary);
        RECT r1 = { 44, 11, w - 8, 28 };
        DrawTextW(memDC, ant_tr(STR_BASKET_TITLE), -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, g_app.hFontSmall);
        SetTextColor(memDC, c->text_muted);
        RECT r2 = { 44, 29, w - 8, 45 };
        DrawTextW(memDC, ant_tr(STR_BASKET_HINT), -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    }

    /* Bottom mini progress strip */
    RECT barBg = { 10, h - 12, w - 10, h - 6 };
    ant_draw_round_rect(memDC, barBg, dark ? 3 : 0, c->progress_track, c->progress_track, 0);

    if (st->active_tasks > 0 && st->avg_progress > 0.0) {
        int fw = (int)((double)(barBg.right - barBg.left) * st->avg_progress / 100.0);
        if (fw > barBg.right - barBg.left) fw = barBg.right - barBg.left;
        if (fw < 4) fw = 4;
        RECT barFill = { barBg.left, barBg.top, barBg.left + fw, barBg.bottom };
        ant_draw_round_rect(memDC, barFill, dark ? 3 : 0, c->progress_done, c->progress_done, 0);
    }

    BitBlt(hdc, 0, 0, w, h, memDC, 0, 0, SRCCOPY);
    SelectObject(memDC, oldBmp);
    DeleteObject(bmp);
    DeleteDC(memDC);
    EndPaint(hwnd, &ps);
}

static void show_basket_menu(HWND hwnd, BasketState *st) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_NEW, ant_tr(STR_MENU_NEW_TASK));
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_SHOW_MAIN, ant_tr(STR_MENU_SHOW_MAIN));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_THEME_TOGGLE,
                ant_theme_is_dark() ? ant_tr(STR_MENU_THEME_SWITCH_LIGHT) : ant_tr(STR_MENU_THEME_SWITCH_DARK));
    AppendMenuW(hMenu, MF_STRING | (g_app.clipboard_monitor ? MF_CHECKED : 0),
                IDM_TOOLS_CLIPBOARD_MONITOR, ant_tr(STR_MENU_CLIPBOARD_MONITOR));

    HMENU hLang = CreatePopupMenu();
    AntLang cur_lang = ant_i18n_get_lang();
    AppendMenuW(hLang, MF_STRING | (cur_lang == ANT_LANG_ZH_CN ? MF_CHECKED : 0),
                IDM_VIEW_LANG_ZH, ant_tr(STR_MENU_LANG_ZH));
    AppendMenuW(hLang, MF_STRING | (cur_lang == ANT_LANG_EN_US ? MF_CHECKED : 0),
                IDM_VIEW_LANG_EN, ant_tr(STR_MENU_LANG_EN));
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hLang, ant_tr(STR_MENU_LANGUAGE));

    AppendMenuW(hMenu, MF_STRING, IDM_TOOLS_SETTINGS, ant_tr(STR_MENU_SETTINGS));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (g_app.basket_topmost ? MF_CHECKED : 0),
                IDM_VIEW_TOPMOST_BASKET, ant_tr(STR_MENU_ALWAYS_ON_TOP));
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_BASKET, ant_tr(STR_MENU_HIDE_BASKET));
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_EXIT, ant_tr(STR_MENU_EXIT_APP));

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, st->hwndMain, NULL);
    DestroyMenu(hMenu);
}

static LRESULT CALLBACK basket_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    BasketState *st = (BasketState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lParam;
            st = (BasketState *)calloc(1, sizeof(BasketState));
            st->hwndMain = (HWND)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);

            AntBasketDropTarget *dt = (AntBasketDropTarget *)calloc(1, sizeof(AntBasketDropTarget));
            if (dt) {
                dt->iface.lpVtbl = &g_drop_target_vtbl;
                dt->ref_count = 1;
                dt->hwndBasket = hwnd;
                st->drop_target = dt;
                RegisterDragDrop(hwnd, &dt->iface);
            }
            return 0;
        }
        case WM_NCHITTEST:
            return HTCAPTION;
        case WM_NCLBUTTONDBLCLK:
            if (st && st->hwndMain) PostMessageW(st->hwndMain, WM_APP_SHOW_MAIN, 0, 0);
            return 0;
        case WM_NCRBUTTONUP:
            if (st) show_basket_menu(hwnd, st);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (st) paint_basket(hwnd, st);
            return 0;
        case WM_DESTROY:
            if (st) {
                RevokeDragDrop(hwnd);
                if (st->drop_target) {
                    st->drop_target->iface.lpVtbl->Release(&st->drop_target->iface);
                    st->drop_target = NULL;
                }
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ant_basket_register(HINSTANCE hInst) {
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = basket_wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_SIZEALL);
    wc.lpszClassName = ANT_BASKET_CLASS;
    return RegisterClassExW(&wc) != 0;
}

HWND ant_basket_create(HWND hwndMain, HINSTANCE hInst) {
    RECT workArea;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int x = workArea.right - BASKET_W - 28;
    int y = workArea.top + 86;

    DWORD exStyle = WS_EX_TOOLWINDOW | (g_app.basket_topmost ? WS_EX_TOPMOST : 0);
    return CreateWindowExW(exStyle, ANT_BASKET_CLASS, ant_tr(STR_BASKET_WIN_TITLE),
                           WS_POPUP,
                           x, y, BASKET_W, BASKET_H, NULL, NULL, hInst, hwndMain);
}

void ant_basket_update(HWND hwndBasket, double total_bps, int active_tasks, double avg_progress) {
    if (!hwndBasket || !IsWindow(hwndBasket)) return;
    BasketState *st = (BasketState *)GetWindowLongPtrW(hwndBasket, GWLP_USERDATA);
    if (!st) return;

    bool changed = (st->active_tasks != active_tasks) ||
                   (active_tasks > 0) ||
                   (st->total_bps != total_bps);
    st->total_bps = total_bps;
    st->active_tasks = active_tasks;
    st->avg_progress = avg_progress;
    st->spark[st->spark_pos] = total_bps;
    st->spark_pos = (st->spark_pos + 1) % BASKET_HIST;

    if (changed && IsWindowVisible(hwndBasket)) {
        InvalidateRect(hwndBasket, NULL, FALSE);
    }
}

void ant_basket_set_visible(HWND hwndBasket, bool visible) {
    if (!hwndBasket) return;
    g_app.basket_visible = visible;
    ShowWindow(hwndBasket, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void ant_basket_set_topmost(HWND hwndBasket, bool topmost) {
    if (!hwndBasket) return;
    g_app.basket_topmost = topmost;
    SetWindowPos(hwndBasket, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
