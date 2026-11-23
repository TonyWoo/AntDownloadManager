#include "ui/drop_basket.h"
#include "app.h"
#include "resource.h"
#include "util/url_parser.h"
#include <ole2.h>

#define BASKET_W 136
#define BASKET_H 58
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

/* ---------- Pure C OLE IDropTarget for dragging browser links into Ant Basket ---------- */
struct AntBasketDropTarget {
    IDropTarget iface;
    LONG ref_count;
    HWND hwndBasket;
};

static bool extract_url_from_data_object(IDataObject *pDataObj, wchar_t *out, size_t cap) {
    if (!pDataObj || !out) return false;
    out[0] = L'\0';

    /* Try CF_UNICODETEXT first (Chrome/Edge/Firefox all provide URL as Unicode text) */
    FORMATETC fmt = { CF_UNICODETEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM stg;
    memset(&stg, 0, sizeof(stg));
    if (SUCCEEDED(pDataObj->lpVtbl->GetData(pDataObj, &fmt, &stg)) && stg.hGlobal) {
        const wchar_t *txt = (const wchar_t *)GlobalLock(stg.hGlobal);
        if (txt && ant_is_http_url(txt)) {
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

    /* Fallback to UniformResourceLocatorW registered clipboard format */
    UINT cfUrlW = RegisterClipboardFormatW(L"UniformResourceLocatorW");
    if (cfUrlW) {
        FORMATETC fmt2 = { (CLIPFORMAT)cfUrlW, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        memset(&stg, 0, sizeof(stg));
        if (SUCCEEDED(pDataObj->lpVtbl->GetData(pDataObj, &fmt2, &stg)) && stg.hGlobal) {
            const wchar_t *txt = (const wchar_t *)GlobalLock(stg.hGlobal);
            if (txt && ant_is_http_url(txt)) {
                ant_wstrcpy(out, cap, txt);
            }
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
    dt_QueryInterface,
    dt_AddRef,
    dt_Release,
    dt_DragEnter,
    dt_DragOver,
    dt_DragLeave,
    dt_Drop
};

/* ---------- Floating Ant Basket Rendering ---------- */
static void paint_basket(HWND hwnd, BasketState *st) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HDC memDC = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDC, bmp);

    /* Classic NetAnts light metallic card look */
    COLORREF bg_col = st->drag_hover ? RGB(232, 245, 255) : RGB(246, 248, 251);
    COLORREF border_col = st->drag_hover ? RGB(0, 120, 215) : RGB(155, 168, 184);

    HBRUSH bgBr = CreateSolidBrush(bg_col);
    HPEN bPen = CreatePen(PS_SOLID, st->drag_hover ? 2 : 1, border_col);
    HGDIOBJ ob = SelectObject(memDC, bgBr);
    HGDIOBJ op = SelectObject(memDC, bPen);
    Rectangle(memDC, 0, 0, w, h);
    SelectObject(memDC, ob);
    SelectObject(memDC, op);
    DeleteObject(bgBr);
    DeleteObject(bPen);

    /* Top accent strip (classic NetAnts green/blue bar) */
    RECT topStrip = { 1, 1, w - 1, 5 };
    HBRUSH stripBr = CreateSolidBrush(st->active_tasks > 0 ? RGB(46, 184, 92) : RGB(0, 120, 215));
    FillRect(memDC, &topStrip, stripBr);
    DeleteObject(stripBr);

    /* Left mini Ant icon */
    if (g_app.hIconBig) {
        DrawIconEx(memDC, 8, 12, g_app.hIconBig, 28, 28, 0, NULL, DI_NORMAL);
    }

    SetBkMode(memDC, TRANSPARENT);

    if (st->drag_hover) {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, RGB(0, 102, 204));
        RECT tr = { 40, 10, w - 6, 42 };
        DrawTextW(memDC, L"松开鼠标\n新建下载!", -1, &tr, DT_CENTER | DT_VCENTER);
        SelectObject(memDC, of);
    } else if (st->active_tasks > 0) {
        /* Line 1: Live Speed */
        wchar_t spd[32], sub[48];
        ant_format_speed(st->total_bps, spd, 32);
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, RGB(24, 132, 62));
        RECT r1 = { 40, 9, w - 6, 26 };
        DrawTextW(memDC, spd, -1, &r1, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        /* Line 2: Active count + Avg % */
        SelectObject(memDC, g_app.hFontSmall);
        SetTextColor(memDC, RGB(70, 82, 96));
        swprintf(sub, 48, L"%d 任务 · %.0f%%", st->active_tasks, st->avg_progress);
        RECT r2 = { 40, 26, w - 6, 42 };
        DrawTextW(memDC, sub, -1, &r2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    } else {
        HGDIOBJ of = SelectObject(memDC, g_app.hFontBold);
        SetTextColor(memDC, RGB(45, 58, 72));
        RECT r1 = { 40, 10, w - 6, 27 };
        DrawTextW(memDC, L"网络蚂蚁篮", -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(memDC, g_app.hFontSmall);
        SetTextColor(memDC, RGB(115, 128, 142));
        RECT r2 = { 40, 27, w - 6, 42 };
        DrawTextW(memDC, L"拖入链接下载", -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(memDC, of);
    }

    /* Bottom mini progress strip */
    RECT barBg = { 8, h - 11, w - 8, h - 5 };
    HBRUSH bb = CreateSolidBrush(RGB(224, 230, 238));
    FillRect(memDC, &barBg, bb);
    DeleteObject(bb);

    if (st->active_tasks > 0 && st->avg_progress > 0.0) {
        int fw = (int)((double)(barBg.right - barBg.left) * st->avg_progress / 100.0);
        if (fw > barBg.right - barBg.left) fw = barBg.right - barBg.left;
        if (fw < 2) fw = 2;
        RECT barFill = { barBg.left, barBg.top, barBg.left + fw, barBg.bottom };
        HBRUSH fb = CreateSolidBrush(RGB(46, 184, 92));
        FillRect(memDC, &barFill, fb);
        DeleteObject(fb);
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
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_NEW, L"新建下载任务...");
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_SHOW_MAIN, L"显示主窗口");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING | (g_app.basket_topmost ? MF_CHECKED : 0),
                IDM_VIEW_TOPMOST_BASKET, L"始终置顶");
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_BASKET, L"隐藏悬浮蚂蚁篮");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_EXIT, L"退出网络蚂蚁");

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

            /* Register OLE DropTarget so links dragged from browsers drop cleanly */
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
            /* Allows smooth native dragging from anywhere on the basket */
            return HTCAPTION;
        case WM_NCLBUTTONDBLCLK:
            if (st && st->hwndMain) {
                PostMessageW(st->hwndMain, WM_APP_SHOW_MAIN, 0, 0);
            }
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
    HWND hwnd = CreateWindowExW(exStyle, ANT_BASKET_CLASS, L"蚂蚁篮",
                                WS_POPUP | (g_app.basket_visible ? WS_VISIBLE : 0),
                                x, y, BASKET_W, BASKET_H, NULL, NULL, hInst, hwndMain);
    return hwnd;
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
