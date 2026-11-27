#include "ui/splash_wnd.h"
#include "ui/theme.h"
#include "ui/gfx.h"
#include "app.h"
#include "resource.h"
#include "util/i18n.h"
#include <math.h>
#include <ole2.h>

#define ANT_SPLASH_CLASS L"AntDownloadManagerSplashWnd"

/* Direct GDI+ Flat API bindings for PixelFormat32bppPARGB layered surface rendering */
typedef int GpStatus;
typedef void GpGraphics;
typedef void GpBrush;
typedef void GpSolidFill;
typedef void GpLineGradient;
typedef void GpPathGradient;
typedef void GpPen;
typedef void GpPath;
typedef void GpImage;
typedef void GpBitmap;
typedef void GpFontFamily;
typedef void GpFont;
typedef void GpStringFormat;
typedef uint32_t ARGB;

typedef struct { float X; float Y; } SpPointF;
typedef struct { float X; float Y; float Width; float Height; } SpRectF;

extern GpStatus WINAPI GdipCreateBitmapFromScan0(int width, int height, int stride, int format, BYTE *scan0, GpBitmap **bitmap);
extern GpStatus WINAPI GdipGetImageGraphicsContext(GpImage *image, GpGraphics **graphics);
extern GpStatus WINAPI GdipDisposeImage(GpImage *image);
extern GpStatus WINAPI GdipDeleteGraphics(GpGraphics *graphics);
extern GpStatus WINAPI GdipSetSmoothingMode(GpGraphics *graphics, int smoothingMode);
extern GpStatus WINAPI GdipSetPixelOffsetMode(GpGraphics *graphics, int pixelOffsetMode);
extern GpStatus WINAPI GdipSetInterpolationMode(GpGraphics *graphics, int interpolationMode);
extern GpStatus WINAPI GdipSetCompositingQuality(GpGraphics *graphics, int compositingQuality);
extern GpStatus WINAPI GdipSetTextRenderingHint(GpGraphics *graphics, int mode);
extern GpStatus WINAPI GdipSetClipPath(GpGraphics *graphics, GpPath *path, int combineMode);
extern GpStatus WINAPI GdipResetClip(GpGraphics *graphics);

extern GpStatus WINAPI GdipCreateSolidFill(ARGB color, GpSolidFill **brush);
extern GpStatus WINAPI GdipCreateLineBrush(const SpPointF *pt1, const SpPointF *pt2,
                                           ARGB color1, ARGB color2, int wrapMode, GpLineGradient **lineGradient);
extern GpStatus WINAPI GdipCreatePathGradientFromPath(const GpPath *path, GpPathGradient **polyGradient);
extern GpStatus WINAPI GdipSetPathGradientCenterColor(GpPathGradient *brush, ARGB colors);
extern GpStatus WINAPI GdipSetPathGradientSurroundColorsWithCount(GpPathGradient *brush, const ARGB *color, int *count);
extern GpStatus WINAPI GdipDeleteBrush(GpBrush *brush);

extern GpStatus WINAPI GdipCreatePen1(ARGB color, float width, int unit, GpPen **pen);
extern GpStatus WINAPI GdipDeletePen(GpPen *pen);

extern GpStatus WINAPI GdipCreatePath(int brushMode, GpPath **path);
extern GpStatus WINAPI GdipDeletePath(GpPath *path);
extern GpStatus WINAPI GdipAddPathArc(GpPath *path, float x, float y, float w, float h, float startAngle, float sweepAngle);
extern GpStatus WINAPI GdipAddPathRectangle(GpPath *path, float x, float y, float w, float h);
extern GpStatus WINAPI GdipAddPathEllipse(GpPath *path, float x, float y, float w, float h);
extern GpStatus WINAPI GdipClosePathFigure(GpPath *path);

extern GpStatus WINAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
extern GpStatus WINAPI GdipDrawPath(GpGraphics *graphics, GpPen *pen, GpPath *path);
extern GpStatus WINAPI GdipDrawLine(GpGraphics *graphics, GpPen *pen, float x1, float y1, float x2, float y2);
extern GpStatus WINAPI GdipFillEllipse(GpGraphics *graphics, GpBrush *brush, float x, float y, float w, float h);

extern GpStatus WINAPI GdipLoadImageFromStream(IStream *stream, GpImage **image);
extern GpStatus WINAPI GdipDrawImageRect(GpGraphics *graphics, GpImage *image, float x, float y, float width, float height);

extern GpStatus WINAPI GdipCreateFontFamilyFromName(const WCHAR *name, void *fontCollection, GpFontFamily **fontFamily);
extern GpStatus WINAPI GdipDeleteFontFamily(GpFontFamily *fontFamily);
extern GpStatus WINAPI GdipCreateFont(const GpFontFamily *fontFamily, float emSize, int style, int unit, GpFont **font);
extern GpStatus WINAPI GdipDeleteFont(GpFont *font);
extern GpStatus WINAPI GdipCreateStringFormat(int formatAttributes, LANGID language, GpStringFormat **format);
extern GpStatus WINAPI GdipDeleteStringFormat(GpStringFormat *format);
extern GpStatus WINAPI GdipSetStringFormatAlign(GpStringFormat *format, int align);
extern GpStatus WINAPI GdipSetStringFormatLineAlign(GpStringFormat *format, int align);
extern GpStatus WINAPI GdipDrawString(GpGraphics *graphics, const WCHAR *string, int length,
                                      const GpFont *font, const SpRectF *layoutRect,
                                      const GpStringFormat *stringFormat, const GpBrush *brush);

#define SP_PF_32BPP_PARGB      0x000E200B
#define SP_SMOOTH_AA           4
#define SP_PIXEL_HQ            2
#define SP_INTERP_BICUBIC      7
#define SP_COMP_HQ             2
#define SP_TEXT_AA_GRIDFIT     3
#define SP_UNIT_PIXEL          2
#define SP_FILL_ALT            0
#define SP_WRAP_FLIPX          1

typedef struct {
    int win_w;
    int win_h;
    int win_x;
    int win_y;
    float scale;
    float progress;
    float shimmer_phase;
    BYTE alpha;
    bool dismissed;
    wchar_t status_text[160];

    HDC memDC;
    HBITMAP hBmp;
    HGDIOBJ oldBmp;
    void *bits;
    GpImage *logoImg;
} SplashState;

static GpPath *sp_round_rect(float x, float y, float w, float h, float r) {
    GpPath *path = NULL;
    if (GdipCreatePath(SP_FILL_ALT, &path) != 0 || !path) return NULL;
    float max_r = (w < h ? w : h) * 0.5f;
    if (r > max_r) r = max_r;
    if (r <= 0.5f) {
        GdipAddPathRectangle(path, x, y, w, h);
    } else {
        float d = r * 2.0f;
        GdipAddPathArc(path, x,         y,         d, d, 180.0f, 90.0f);
        GdipAddPathArc(path, x + w - d, y,         d, d, 270.0f, 90.0f);
        GdipAddPathArc(path, x + w - d, y + h - d, d, d,   0.0f, 90.0f);
        GdipAddPathArc(path, x,         y + h - d, d, d,  90.0f, 90.0f);
        GdipClosePathFigure(path);
    }
    return path;
}

static void sp_fill_round(GpGraphics *g, float x, float y, float w, float h, float r,
                          ARGB fill, ARGB border, float bw) {
    GpPath *path = sp_round_rect(x, y, w, h, r);
    if (!path) return;
    if ((fill >> 24) > 0) {
        GpSolidFill *br = NULL;
        if (GdipCreateSolidFill(fill, &br) == 0 && br) {
            GdipFillPath(g, (GpBrush *)br, path);
            GdipDeleteBrush((GpBrush *)br);
        }
    }
    if (bw > 0.0f && (border >> 24) > 0) {
        GpPen *pen = NULL;
        if (GdipCreatePen1(border, bw, SP_UNIT_PIXEL, &pen) == 0 && pen) {
            GdipDrawPath(g, pen, path);
            GdipDeletePen(pen);
        }
    }
    GdipDeletePath(path);
}

static void sp_fill_grad_round(GpGraphics *g, float x, float y, float w, float h, float r,
                               ARGB c1, ARGB c2, bool horiz, ARGB border, float bw) {
    GpPath *path = sp_round_rect(x, y, w, h, r);
    if (!path) return;
    SpPointF p1 = { x, y };
    SpPointF p2 = horiz ? (SpPointF){ x + w, y } : (SpPointF){ x, y + h };
    GpLineGradient *grad = NULL;
    if (GdipCreateLineBrush(&p1, &p2, c1, c2, SP_WRAP_FLIPX, &grad) == 0 && grad) {
        GdipFillPath(g, (GpBrush *)grad, path);
        GdipDeleteBrush((GpBrush *)grad);
    }
    if (bw > 0.0f && (border >> 24) > 0) {
        GpPen *pen = NULL;
        if (GdipCreatePen1(border, bw, SP_UNIT_PIXEL, &pen) == 0 && pen) {
            GdipDrawPath(g, pen, path);
            GdipDeletePen(pen);
        }
    }
    GdipDeletePath(path);
}

static void sp_radial_glow(GpGraphics *g, float cx, float cy, float rx, float ry, ARGB center, ARGB edge) {
    GpPath *path = NULL;
    if (GdipCreatePath(SP_FILL_ALT, &path) != 0 || !path) return;
    GdipAddPathEllipse(path, cx - rx, cy - ry, rx * 2.0f, ry * 2.0f);
    GpPathGradient *pg = NULL;
    if (GdipCreatePathGradientFromPath(path, &pg) == 0 && pg) {
        GdipSetPathGradientCenterColor(pg, center);
        ARGB sur[1] = { edge };
        int cnt = 1;
        GdipSetPathGradientSurroundColorsWithCount(pg, sur, &cnt);
        GdipFillPath(g, (GpBrush *)pg, path);
        GdipDeleteBrush((GpBrush *)pg);
    }
    GdipDeletePath(path);
}

static void sp_draw_text(GpGraphics *g, const wchar_t *txt, float x, float y, float w, float h,
                         const wchar_t *family, float px, bool bold, ARGB color, int h_align, int v_align) {
    if (!txt || !txt[0]) return;
    GpFontFamily *fam = NULL;
    if (GdipCreateFontFamilyFromName(family, NULL, &fam) != 0 || !fam) {
        GdipCreateFontFamilyFromName(L"Microsoft YaHei UI", NULL, &fam);
    }
    if (!fam) return;
    GpFont *font = NULL;
    if (GdipCreateFont(fam, px, bold ? 1 : 0, SP_UNIT_PIXEL, &font) == 0 && font) {
        GpStringFormat *fmt = NULL;
        if (GdipCreateStringFormat(0, 0, &fmt) == 0 && fmt) {
            GdipSetStringFormatAlign(fmt, h_align);
            GdipSetStringFormatLineAlign(fmt, v_align);
            GpSolidFill *br = NULL;
            if (GdipCreateSolidFill(color, &br) == 0 && br) {
                SpRectF rect = { x, y, w, h };
                GdipDrawString(g, txt, -1, font, &rect, fmt, (GpBrush *)br);
                GdipDeleteBrush((GpBrush *)br);
            }
            GdipDeleteStringFormat(fmt);
        }
        GdipDeleteFont(font);
    }
    GdipDeleteFontFamily(fam);
}

static GpImage *sp_load_logo_png(HINSTANCE hi) {
    HRSRC hRes = FindResourceW(hi, MAKEINTRESOURCEW(IDB_APP_LOGO), RT_RCDATA);
    if (!hRes) return NULL;
    DWORD sz = SizeofResource(hi, hRes);
    HGLOBAL hLoaded = LoadResource(hi, hRes);
    if (!hLoaded || sz == 0) return NULL;
    void *data = LockResource(hLoaded);
    if (!data) return NULL;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hMem) return NULL;
    void *dst = GlobalLock(hMem);
    if (!dst) { GlobalFree(hMem); return NULL; }
    memcpy(dst, data, sz);
    GlobalUnlock(hMem);

    GpImage *img = NULL;
    IStream *stream = NULL;
    if (SUCCEEDED(CreateStreamOnHGlobal(hMem, TRUE, &stream)) && stream) {
        GdipLoadImageFromStream(stream, &img);
        stream->lpVtbl->Release(stream);
    } else {
        GlobalFree(hMem);
    }
    return img;
}

static void render_splash(HWND hwnd, SplashState *st) {
    if (!st || !st->bits || !st->memDC) return;

    memset(st->bits, 0, (size_t)st->win_w * (size_t)st->win_h * 4);

    GpBitmap *gpBmp = NULL;
    if (GdipCreateBitmapFromScan0(st->win_w, st->win_h, st->win_w * 4,
                                  SP_PF_32BPP_PARGB, (BYTE *)st->bits, &gpBmp) != 0 || !gpBmp) {
        return;
    }

    GpGraphics *g = NULL;
    if (GdipGetImageGraphicsContext((GpImage *)gpBmp, &g) == 0 && g) {
        GdipSetSmoothingMode(g, SP_SMOOTH_AA);
        GdipSetPixelOffsetMode(g, SP_PIXEL_HQ);
        GdipSetInterpolationMode(g, SP_INTERP_BICUBIC);
        GdipSetCompositingQuality(g, SP_COMP_HQ);
        GdipSetTextRenderingHint(g, SP_TEXT_AA_GRIDFIT);

        float s = st->scale;
        bool dark = ant_theme_is_dark();

        float pad = 20.0f * s;
        float cx = pad;
        float cy = pad;
        float cw = (float)st->win_w - pad * 2.0f;
        float ch = (float)st->win_h - pad * 2.0f;
        float radius = 16.0f * s;

        /* 1. Multi-layer soft ambient drop shadow */
        static const float sh_expand[6] = { 14.0f, 11.0f, 8.0f, 5.5f, 3.5f, 1.5f };
        static const uint8_t sh_alpha[6] = { 6, 10, 14, 18, 22, 26 };
        for (int i = 0; i < 6; i++) {
            float e = sh_expand[i] * s;
            float dy = (3.0f + (float)(5 - i) * 0.45f) * s;
            ARGB sc = ((ARGB)sh_alpha[i] << 24) | 0x00050914U;
            sp_fill_round(g, cx - e, cy - e + dy, cw + e * 2.0f, ch + e * 2.0f,
                          radius + e * 0.65f, sc, 0, 0.0f);
        }

        /* 2. Main card background gradient */
        ARGB bg_top    = dark ? 0xFF151C2CU : 0xFFFFFFFFU;
        ARGB bg_bot    = dark ? 0xFF0C1019U : 0xFFF1F5FAU;
        ARGB bd_col    = dark ? 0xFF2B3A55U : 0xFFCBD5E1U;
        sp_fill_grad_round(g, cx, cy, cw, ch, radius, bg_top, bg_bot, false, 0, 0.0f);

        /* 3. Clip ambient glows and top shimmer strictly inside the rounded card */
        GpPath *clipPath = sp_round_rect(cx, cy, cw, ch, radius);
        if (clipPath) {
            GdipSetClipPath(g, clipPath, 0 /* CombineModeReplace */);
        }

        sp_radial_glow(g, cx + 82.0f * s, cy + 86.0f * s, 96.0f * s, 90.0f * s,
                       dark ? 0x3638BDF8U : 0x260078D7U, 0x0038BDF8U);
        sp_radial_glow(g, cx + cw - 70.0f * s, cy + ch - 45.0f * s, 110.0f * s, 72.0f * s,
                       dark ? 0x2222C55EU : 0x1A22C55EU, 0x0022C55EU);

        /* 4. Top accent bar shimmer stripe */
        sp_fill_grad_round(g, cx + 28.0f * s, cy + 1.0f * s, cw - 56.0f * s, 2.5f * s, 1.25f * s,
                           0x0038BDF8U, dark ? 0xCC38BDF8U : 0xAA0078D7U, true, 0, 0.0f);

        if (clipPath) {
            GdipResetClip(g);
            GdipDeletePath(clipPath);
        }

        /* Crisp rim border drawn cleanly on top of clipped glows */
        sp_fill_round(g, cx, cy, cw, ch, radius, 0, bd_col, 1.25f * s);

        /* 5. High-resolution Ant Logo */
        float logo_sz = 92.0f * s;
        float logo_x  = cx + 34.0f * s;
        float logo_y  = cy + 38.0f * s;
        if (st->logoImg) {
            GdipDrawImageRect(g, st->logoImg, logo_x, logo_y, logo_sz, logo_sz);
        } else {
            sp_fill_grad_round(g, logo_x, logo_y, logo_sz, logo_sz, 20.0f * s,
                               0xFF1D4ED8U, 0xFF0F172AU, false, 0xFF38BDF8U, 1.5f * s);
        }

        /* 6. App Brand Title + Version Pill + Subtitle */
        float tx = cx + 144.0f * s;
        float tw = cw - 176.0f * s;

        ARGB title_col = dark ? 0xFFF1F5F9U : 0xFF0F172AU;
        ARGB sub_col   = dark ? 0xFF94A3B8U : 0xFF475569U;
        ARGB mute_col  = dark ? 0xFF64748BU : 0xFF94A3B8U;

        sp_draw_text(g, L"AntDownloadManager", tx, cy + 40.0f * s, tw, 32.0f * s,
                     L"Segoe UI", 23.0f * s, true, title_col, 0, 1);

        /* Version badge pill */
        float pill_x = tx;
        float pill_y = cy + 75.0f * s;
        sp_fill_round(g, pill_x, pill_y, 64.0f * s, 20.0f * s, 10.0f * s,
                      dark ? 0x2E38BDF8U : 0x1F0078D7U,
                      dark ? 0x6638BDF8U : 0x550078D7U, 1.0f * s);
        sp_draw_text(g, L"v1.3 Pro", pill_x, pill_y, 64.0f * s, 20.0f * s,
                     L"Segoe UI", 10.5f * s, true, dark ? 0xFF38BDF8U : 0xFF0078D7U, 1, 1);

        sp_draw_text(g, ant_tr(STR_SPLASH_SUBTITLE),
                     pill_x + 72.0f * s, pill_y - 1.0f * s, tw - 72.0f * s, 22.0f * s,
                     L"Microsoft YaHei UI", 12.5f * s, false, sub_col, 0, 1);

        /* 7. Feature Highlight Micro-Pills */
        const wchar_t *tags[3] = {
            ant_tr(STR_SPLASH_TAG_THREADS),
            ant_tr(STR_SPLASH_TAG_STEAL),
            ant_tr(STR_SPLASH_TAG_CLIPBOARD)
        };
        static const float tag_ws_zh[3] = { 82.0f, 92.0f, 106.0f };
        static const float tag_ws_en[3] = { 96.0f, 90.0f, 100.0f };
        const float *tag_ws = (ant_i18n_get_lang() == ANT_LANG_EN_US) ? tag_ws_en : tag_ws_zh;
        float fx = tx;
        float fy = cy + 108.0f * s;
        ARGB tag_bg = dark ? 0xFF1C2538U : 0xFFE8EFF8U;
        ARGB tag_bd = dark ? 0xFF2B3852U : 0xFFCBD8E8U;
        ARGB tag_fg = dark ? 0xFFCBD5E1U : 0xFF334155U;
        for (int i = 0; i < 3; i++) {
            float bw = tag_ws[i] * s;
            sp_fill_round(g, fx, fy, bw, 22.0f * s, 6.0f * s, tag_bg, tag_bd, 1.0f * s);
            sp_draw_text(g, tags[i], fx, fy, bw, 22.0f * s,
                         L"Microsoft YaHei UI", 10.5f * s, false, tag_fg, 1, 1);
            fx += bw + 8.0f * s;
        }

        /* 8. Subtle horizontal separator */
        {
            GpPen *dpen = NULL;
            ARGB div_col = dark ? 0x552B3A55U : 0x88CBD5E1U;
            if (GdipCreatePen1(div_col, 1.0f * s, SP_UNIT_PIXEL, &dpen) == 0 && dpen) {
                GdipDrawLine(g, dpen, cx + 34.0f * s, cy + 158.0f * s,
                             cx + cw - 34.0f * s, cy + 158.0f * s);
                GdipDeletePen(dpen);
            }
        }

        /* 9. Status Message + Percentage */
        float bar_x = cx + 34.0f * s;
        float bar_w = cw - 68.0f * s;
        float st_y  = cy + 172.0f * s;

        sp_draw_text(g, st->status_text, bar_x, st_y, bar_w - 58.0f * s, 20.0f * s,
                     L"Microsoft YaHei UI", 12.0f * s, false, sub_col, 0, 1);

        int pct = (int)(st->progress * 100.0f + 0.5f);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        wchar_t pct_buf[16];
        swprintf(pct_buf, 16, L"%d%%", pct);
        sp_draw_text(g, pct_buf, bar_x + bar_w - 54.0f * s, st_y, 54.0f * s, 20.0f * s,
                     L"Consolas", 12.5f * s, true, dark ? 0xFF38BDF8U : 0xFF0078D7U, 2, 1);

        /* 10. Sleek Animated Progress Bar */
        float bar_y = cy + 200.0f * s;
        float bar_h = 8.0f * s;
        float bar_r = bar_h * 0.5f;
        ARGB track_col = dark ? 0xFF1F2A3EU : 0xFFE2E8F0U;
        sp_fill_round(g, bar_x, bar_y, bar_w, bar_h, bar_r, track_col, 0, 0.0f);

        float prog = st->progress;
        if (prog < 0.0f) prog = 0.0f;
        if (prog > 1.0f) prog = 1.0f;
        float fill_w = bar_w * prog;
        if (fill_w >= bar_h) {
            sp_fill_grad_round(g, bar_x, bar_y, fill_w, bar_h, bar_r,
                               dark ? 0xFF38BDF8U : 0xFF0284C7U,
                               0xFF22C55EU, true, 0, 0.0f);

            /* Travelling glossy shimmer inside progress bar */
            float sh_w = 56.0f * s;
            float sh_x = bar_x + fmodf(st->shimmer_phase, fill_w + sh_w) - sh_w;
            if (sh_x < bar_x) { sh_w -= (bar_x - sh_x); sh_x = bar_x; }
            if (sh_x + sh_w > bar_x + fill_w) { sh_w = (bar_x + fill_w) - sh_x; }
            if (sh_w > 4.0f * s) {
                sp_fill_round(g, sh_x, bar_y + 1.0f * s, sh_w, bar_h - 2.0f * s,
                              bar_r, 0x48FFFFFFU, 0, 0.0f);
            }

            /* Glowing leading edge tip */
            float tip_x = bar_x + fill_w - bar_r;
            float tip_y = bar_y + bar_r;
            sp_radial_glow(g, tip_x, tip_y, 12.0f * s, 10.0f * s, 0x704ADE80U, 0x004ADE80U);
        }

        /* 11. Subtle Footer Metadata */
        float foot_y = cy + ch - 30.0f * s;
        sp_draw_text(g, L"Pure C11 · Native Win32 · GDI+ Accelerated",
                     bar_x, foot_y, bar_w * 0.65f, 18.0f * s,
                     L"Segoe UI", 10.5f * s, false, mute_col, 0, 1);
        sp_draw_text(g, ant_tr(STR_SPLASH_SKIP_HINT),
                     bar_x + bar_w * 0.65f, foot_y, bar_w * 0.35f, 18.0f * s,
                     L"Microsoft YaHei UI", 10.5f * s, false, mute_col, 2, 1);

        GdipDeleteGraphics(g);
    }

    GdipDisposeImage((GpImage *)gpBmp);

    POINT ptDst = { st->win_x, st->win_y };
    SIZE  sz    = { st->win_w, st->win_h };
    POINT ptSrc = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = st->alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd, NULL, &ptDst, &sz, st->memDC, &ptSrc, 0, &bf, ULW_ALPHA);
}

static LRESULT CALLBACK splash_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SplashState *st = (SplashState *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            if (st) st->dismissed = true;
            return 0;
        case WM_KEYDOWN:
            if (st && (wParam == VK_ESCAPE || wParam == VK_SPACE || wParam == VK_RETURN)) {
                st->dismissed = true;
            }
            return 0;
        case WM_DESTROY:
            if (st) {
                if (st->logoImg) { GdipDisposeImage(st->logoImg); st->logoImg = NULL; }
                if (st->memDC) {
                    if (st->oldBmp) SelectObject(st->memDC, st->oldBmp);
                    DeleteDC(st->memDC);
                    st->memDC = NULL;
                }
                if (st->hBmp) { DeleteObject(st->hBmp); st->hBmp = NULL; }
                free(st);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void pump_splash_messages(HWND hwnd) {
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            PostQuitMessage((int)msg.wParam);
            return;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    (void)hwnd;
}

HWND ant_splash_create(HINSTANCE hInst) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = splash_wndproc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.lpszClassName = ANT_SPLASH_CLASS;
        RegisterClassExW(&wc);
        registered = true;
    }

    HDC scrDC = GetDC(NULL);
    int dpi = GetDeviceCaps(scrDC, LOGPIXELSY);
    float scale = (dpi > 0) ? ((float)dpi / 96.0f) : 1.0f;
    if (scale < 1.0f) scale = 1.0f;
    if (scale > 2.5f) scale = 2.5f;

    int win_w = (int)(520.0f * scale + 0.5f);
    int win_h = (int)(308.0f * scale + 0.5f);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int win_x = wa.left + ((wa.right - wa.left) - win_w) / 2;
    int win_y = wa.top  + ((wa.bottom - wa.top) - win_h) / 2;

    SplashState *st = (SplashState *)calloc(1, sizeof(SplashState));
    if (!st) {
        ReleaseDC(NULL, scrDC);
        return NULL;
    }
    st->win_w = win_w;
    st->win_h = win_h;
    st->win_x = win_x;
    st->win_y = win_y;
    st->scale = scale;
    st->progress = 0.04f;
    st->alpha = 0;
    ant_wstrcpy(st->status_text, 160, ant_tr(STR_SPLASH_STARTING));

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = win_w;
    bmi.bmiHeader.biHeight = -win_h; /* Top-down 32-bit DIB */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    st->memDC = CreateCompatibleDC(scrDC);
    st->hBmp = CreateDIBSection(scrDC, &bmi, DIB_RGB_COLORS, &st->bits, NULL, 0);
    ReleaseDC(NULL, scrDC);

    if (!st->memDC || !st->hBmp || !st->bits) {
        if (st->memDC) DeleteDC(st->memDC);
        if (st->hBmp) DeleteObject(st->hBmp);
        free(st);
        return NULL;
    }
    st->oldBmp = SelectObject(st->memDC, st->hBmp);
    st->logoImg = sp_load_logo_png(hInst);

    HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                ANT_SPLASH_CLASS, L"AntDownloadManager",
                                WS_POPUP,
                                win_x, win_y, win_w, win_h,
                                NULL, NULL, hInst, NULL);
    if (!hwnd) {
        if (st->logoImg) GdipDisposeImage(st->logoImg);
        SelectObject(st->memDC, st->oldBmp);
        DeleteDC(st->memDC);
        DeleteObject(st->hBmp);
        free(st);
        return NULL;
    }

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
    ShowWindow(hwnd, SW_SHOW);

    /* Smooth fade-in over ~180ms */
    DWORD start = GetTickCount();
    const DWORD fade_ms = 180;
    while (!st->dismissed && IsWindow(hwnd)) {
        DWORD elapsed = GetTickCount() - start;
        float t = (elapsed >= fade_ms) ? 1.0f : ((float)elapsed / (float)fade_ms);
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        st->alpha = (BYTE)(ease * 255.0f + 0.5f);
        st->shimmer_phase += 5.0f * st->scale;
        render_splash(hwnd, st);
        pump_splash_messages(hwnd);
        if (t >= 1.0f) break;
        Sleep(15);
    }
    st->alpha = 255;
    render_splash(hwnd, st);
    return hwnd;
}

void ant_splash_set_progress(HWND hwndSplash, float progress, const wchar_t *status_text) {
    if (!hwndSplash || !IsWindow(hwndSplash)) return;
    SplashState *st = (SplashState *)GetWindowLongPtrW(hwndSplash, GWLP_USERDATA);
    if (!st) return;
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    st->progress = progress;
    if (status_text) ant_wstrcpy(st->status_text, 160, status_text);
    st->shimmer_phase += 6.0f * st->scale;
    render_splash(hwndSplash, st);
    pump_splash_messages(hwndSplash);
}

bool ant_splash_animate_to(HWND hwndSplash, float target_progress, const wchar_t *status_text, DWORD duration_ms) {
    if (!hwndSplash || !IsWindow(hwndSplash)) return false;
    SplashState *st = (SplashState *)GetWindowLongPtrW(hwndSplash, GWLP_USERDATA);
    if (!st || st->dismissed) return false;

    if (status_text) ant_wstrcpy(st->status_text, 160, status_text);
    if (target_progress < 0.0f) target_progress = 0.0f;
    if (target_progress > 1.0f) target_progress = 1.0f;

    float start_prog = st->progress;
    DWORD start = GetTickCount();
    if (duration_ms == 0) duration_ms = 1;

    while (!st->dismissed && IsWindow(hwndSplash)) {
        DWORD elapsed = GetTickCount() - start;
        float t = (elapsed >= duration_ms) ? 1.0f : ((float)elapsed / (float)duration_ms);
        /* Cubic ease-out */
        float inv = 1.0f - t;
        float ease = 1.0f - inv * inv * inv;
        st->progress = start_prog + (target_progress - start_prog) * ease;
        st->shimmer_phase += 7.5f * st->scale;
        render_splash(hwndSplash, st);
        pump_splash_messages(hwndSplash);
        if (t >= 1.0f) break;
        Sleep(15);
    }
    return !st->dismissed;
}

void ant_splash_close(HWND hwndSplash) {
    if (!hwndSplash || !IsWindow(hwndSplash)) return;
    SplashState *st = (SplashState *)GetWindowLongPtrW(hwndSplash, GWLP_USERDATA);
    if (st && !st->dismissed) {
        DWORD start = GetTickCount();
        const DWORD fade_ms = 170;
        BYTE start_alpha = st->alpha;
        while (IsWindow(hwndSplash)) {
            DWORD elapsed = GetTickCount() - start;
            float t = (elapsed >= fade_ms) ? 1.0f : ((float)elapsed / (float)fade_ms);
            st->alpha = (BYTE)((1.0f - t) * (float)start_alpha + 0.5f);
            render_splash(hwndSplash, st);
            pump_splash_messages(hwndSplash);
            if (t >= 1.0f) break;
            Sleep(15);
        }
    }
    if (IsWindow(hwndSplash)) {
        DestroyWindow(hwndSplash);
    }
}
