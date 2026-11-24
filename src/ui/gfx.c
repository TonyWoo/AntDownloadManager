#include "ui/gfx.h"
#include "ui/theme.h"
#include "app.h"
#include "resource.h"
#include <ole2.h>
#include <math.h>

/* Minimal pure-C declarations for Windows native gdiplus.dll Flat API */
typedef int GpStatus;
typedef void GpGraphics;
typedef void GpBrush;
typedef void GpSolidFill;
typedef void GpLineGradient;
typedef void GpPathGradient;
typedef void GpPen;
typedef void GpPath;
typedef void GpImage;
typedef void GpFontFamily;
typedef void GpFont;
typedef void GpStringFormat;
typedef uint32_t ARGB;

typedef struct {
    float X;
    float Y;
} GpPointF;

typedef struct {
    float X;
    float Y;
    float Width;
    float Height;
} GpRectF;

typedef struct {
    UINT32 GdiplusVersion;
    void  *DebugEventCallback;
    BOOL   SuppressBackgroundThread;
    BOOL   SuppressExternalCodecs;
} GdiplusStartupInputC;

extern GpStatus WINAPI GdiplusStartup(ULONG_PTR *token, const GdiplusStartupInputC *input, void *output);
extern void     WINAPI GdiplusShutdown(ULONG_PTR token);

extern GpStatus WINAPI GdipCreateFromHDC(HDC hdc, GpGraphics **graphics);
extern GpStatus WINAPI GdipDeleteGraphics(GpGraphics *graphics);
extern GpStatus WINAPI GdipSetSmoothingMode(GpGraphics *graphics, int smoothingMode);
extern GpStatus WINAPI GdipSetPixelOffsetMode(GpGraphics *graphics, int pixelOffsetMode);
extern GpStatus WINAPI GdipSetInterpolationMode(GpGraphics *graphics, int interpolationMode);
extern GpStatus WINAPI GdipSetCompositingQuality(GpGraphics *graphics, int compositingQuality);
extern GpStatus WINAPI GdipSetTextRenderingHint(GpGraphics *graphics, int mode);

extern GpStatus WINAPI GdipCreateSolidFill(ARGB color, GpSolidFill **brush);
extern GpStatus WINAPI GdipCreateLineBrush(const GpPointF *pt1, const GpPointF *pt2,
                                           ARGB color1, ARGB color2, int wrapMode, GpLineGradient **lineGradient);
extern GpStatus WINAPI GdipCreatePathGradientFromPath(const GpPath *path, GpPathGradient **polyGradient);
extern GpStatus WINAPI GdipSetPathGradientCenterColor(GpPathGradient *brush, ARGB colors);
extern GpStatus WINAPI GdipSetPathGradientSurroundColorsWithCount(GpPathGradient *brush, const ARGB *color, int *count);
extern GpStatus WINAPI GdipDeleteBrush(GpBrush *brush);

extern GpStatus WINAPI GdipCreatePen1(ARGB color, float width, int unit, GpPen **pen);
extern GpStatus WINAPI GdipSetPenStartCap(GpPen *pen, int startCap);
extern GpStatus WINAPI GdipSetPenEndCap(GpPen *pen, int endCap);
extern GpStatus WINAPI GdipSetPenLineJoin(GpPen *pen, int lineJoin);
extern GpStatus WINAPI GdipDeletePen(GpPen *pen);

extern GpStatus WINAPI GdipCreatePath(int brushMode, GpPath **path);
extern GpStatus WINAPI GdipDeletePath(GpPath *path);
extern GpStatus WINAPI GdipAddPathArc(GpPath *path, float x, float y, float w, float h, float startAngle, float sweepAngle);
extern GpStatus WINAPI GdipAddPathRectangle(GpPath *path, float x, float y, float w, float h);
extern GpStatus WINAPI GdipAddPathEllipse(GpPath *path, float x, float y, float w, float h);
extern GpStatus WINAPI GdipAddPathBezier(GpPath *path, float x1, float y1, float x2, float y2,
                                         float x3, float y3, float x4, float y4);
extern GpStatus WINAPI GdipClosePathFigure(GpPath *path);

extern GpStatus WINAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
extern GpStatus WINAPI GdipDrawPath(GpGraphics *graphics, GpPen *pen, GpPath *path);
extern GpStatus WINAPI GdipFillEllipse(GpGraphics *graphics, GpBrush *brush, float x, float y, float w, float h);
extern GpStatus WINAPI GdipDrawEllipse(GpGraphics *graphics, GpPen *pen, float x, float y, float w, float h);
extern GpStatus WINAPI GdipDrawLine(GpGraphics *graphics, GpPen *pen, float x1, float y1, float x2, float y2);
extern GpStatus WINAPI GdipFillPolygon(GpGraphics *graphics, GpBrush *brush, const GpPointF *points, int count, int fillMode);
extern GpStatus WINAPI GdipDrawLines(GpGraphics *graphics, GpPen *pen, const GpPointF *points, int count);

extern GpStatus WINAPI GdipLoadImageFromStream(IStream *stream, GpImage **image);
extern GpStatus WINAPI GdipDisposeImage(GpImage *image);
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
                                      const GpFont *font, const GpRectF *layoutRect,
                                      const GpStringFormat *stringFormat, const GpBrush *brush);

#define GP_SMOOTH_AA              4  /* SmoothingModeAntiAlias */
#define GP_PIXEL_HIGH_QUALITY     2  /* PixelOffsetModeHighQuality */
#define GP_INTERP_HIGH_BICUBIC    7  /* InterpolationModeHighQualityBicubic */
#define GP_COMP_HIGH_QUALITY      2  /* CompositingQualityHighQuality */
#define GP_TEXT_AA_GRIDFIT        3  /* TextRenderingHintAntiAliasGridFit */
#define GP_UNIT_PIXEL             2  /* UnitPixel */
#define GP_LINECAP_ROUND          2  /* LineCapRound */
#define GP_LINEJOIN_ROUND         2  /* LineJoinRound */
#define GP_FILL_ALTERNATE         0
#define GP_WRAP_TILE_FLIP_X       1
#define GP_FONT_REGULAR           0
#define GP_FONT_BOLD              1

static ULONG_PTR g_gdip_token = 0;
static GpImage  *g_logo_image = NULL;
static bool      g_logo_load_tried = false;

bool ant_gfx_init(void) {
    if (g_gdip_token) return true;
    GdiplusStartupInputC in;
    memset(&in, 0, sizeof(in));
    in.GdiplusVersion = 1;
    g_logo_image = NULL;
    g_logo_load_tried = false;
    return GdiplusStartup(&g_gdip_token, &in, NULL) == 0;
}

void ant_gfx_shutdown(void) {
    if (g_logo_image) {
        GdipDisposeImage(g_logo_image);
        g_logo_image = NULL;
    }
    g_logo_load_tried = false;
    if (g_gdip_token) {
        GdiplusShutdown(g_gdip_token);
        g_gdip_token = 0;
    }
}

static GpGraphics *begin_aa(HDC hdc) {
    GpGraphics *g = NULL;
    if (GdipCreateFromHDC(hdc, &g) == 0 && g) {
        GdipSetSmoothingMode(g, GP_SMOOTH_AA);
        GdipSetPixelOffsetMode(g, GP_PIXEL_HIGH_QUALITY);
        GdipSetCompositingQuality(g, GP_COMP_HIGH_QUALITY);
    }
    return g;
}

static GpPath *create_round_rect_path(float x, float y, float w, float h, float r) {
    GpPath *path = NULL;
    if (GdipCreatePath(GP_FILL_ALTERNATE, &path) != 0 || !path) return NULL;

    if (w <= 0.5f || h <= 0.5f) return path;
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

void ant_gfx_round_rect_alpha(HDC hdc, RECT rc, float radius, uint32_t argb_fill, uint32_t argb_border, float border_w) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    float inset = (border_w > 0.0f) ? (border_w * 0.5f) : 0.0f;
    float x = (float)rc.left + inset;
    float y = (float)rc.top + inset;
    float w = (float)(rc.right - rc.left) - inset * 2.0f;
    float h = (float)(rc.bottom - rc.top) - inset * 2.0f;
    if (w > 0.5f && h > 0.5f) {
        GpPath *path = create_round_rect_path(x, y, w, h, radius);
        if (path) {
            if ((argb_fill >> 24) > 0) {
                GpSolidFill *br = NULL;
                if (GdipCreateSolidFill(argb_fill, &br) == 0 && br) {
                    GdipFillPath(g, (GpBrush *)br, path);
                    GdipDeleteBrush((GpBrush *)br);
                }
            }
            if (border_w > 0.0f && (argb_border >> 24) > 0) {
                GpPen *pen = NULL;
                if (GdipCreatePen1(argb_border, border_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
                    GdipDrawPath(g, pen, path);
                    GdipDeletePen(pen);
                }
            }
            GdipDeletePath(path);
        }
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_round_rect(HDC hdc, RECT rc, float radius, COLORREF fill, COLORREF border, float border_w) {
    ant_gfx_round_rect_alpha(hdc, rc, radius,
                             ant_argb(255, fill),
                             (border_w > 0.0f) ? ant_argb(255, border) : 0,
                             border_w);
}

void ant_gfx_gradient_round_rect(HDC hdc, RECT rc, float radius,
                                 uint32_t argb_start, uint32_t argb_end, bool horizontal,
                                 uint32_t argb_border, float border_w) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    float inset = (border_w > 0.0f) ? (border_w * 0.5f) : 0.0f;
    float x = (float)rc.left + inset;
    float y = (float)rc.top + inset;
    float w = (float)(rc.right - rc.left) - inset * 2.0f;
    float h = (float)(rc.bottom - rc.top) - inset * 2.0f;
    if (w > 0.5f && h > 0.5f) {
        GpPath *path = create_round_rect_path(x, y, w, h, radius);
        if (path) {
            GpPointF p1 = { x, y };
            GpPointF p2 = horizontal ? (GpPointF){ x + w, y } : (GpPointF){ x, y + h };
            GpLineGradient *grad = NULL;
            if (GdipCreateLineBrush(&p1, &p2, argb_start, argb_end, GP_WRAP_TILE_FLIP_X, &grad) == 0 && grad) {
                GdipFillPath(g, (GpBrush *)grad, path);
                GdipDeleteBrush((GpBrush *)grad);
            }
            if (border_w > 0.0f && (argb_border >> 24) > 0) {
                GpPen *pen = NULL;
                if (GdipCreatePen1(argb_border, border_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
                    GdipDrawPath(g, pen, path);
                    GdipDeletePen(pen);
                }
            }
            GdipDeletePath(path);
        }
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_fill_radial_glow(HDC hdc, float cx, float cy, float rx, float ry,
                              uint32_t center_argb, uint32_t edge_argb) {
    if (rx <= 0.5f || ry <= 0.5f) return;
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    GpPath *path = NULL;
    if (GdipCreatePath(GP_FILL_ALTERNATE, &path) == 0 && path) {
        GdipAddPathEllipse(path, cx - rx, cy - ry, rx * 2.0f, ry * 2.0f);
        GpPathGradient *pg = NULL;
        if (GdipCreatePathGradientFromPath(path, &pg) == 0 && pg) {
            GdipSetPathGradientCenterColor(pg, center_argb);
            ARGB surround[1] = { edge_argb };
            int count = 1;
            GdipSetPathGradientSurroundColorsWithCount(pg, surround, &count);
            GdipFillPath(g, (GpBrush *)pg, path);
            GdipDeleteBrush((GpBrush *)pg);
        }
        GdipDeletePath(path);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_circle(HDC hdc, float cx, float cy, float radius, COLORREF col, float stroke_w) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpPen *pen = NULL;
    if (GdipCreatePen1(ant_argb(255, col), stroke_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipDrawEllipse(g, pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_fill_circle_alpha(HDC hdc, float cx, float cy, float radius, uint32_t argb) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpSolidFill *br = NULL;
    if (GdipCreateSolidFill(argb, &br) == 0 && br) {
        GdipFillEllipse(g, (GpBrush *)br, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        GdipDeleteBrush((GpBrush *)br);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_fill_circle(HDC hdc, float cx, float cy, float radius, COLORREF col) {
    ant_gfx_fill_circle_alpha(hdc, cx, cy, radius, ant_argb(255, col));
}

void ant_gfx_draw_line_alpha(HDC hdc, float x1, float y1, float x2, float y2, uint32_t argb, float stroke_w) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpPen *pen = NULL;
    if (GdipCreatePen1(argb, stroke_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipSetPenStartCap(pen, GP_LINECAP_ROUND);
        GdipSetPenEndCap(pen, GP_LINECAP_ROUND);
        GdipDrawLine(g, pen, x1, y1, x2, y2);
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_line(HDC hdc, float x1, float y1, float x2, float y2, COLORREF col, float stroke_w) {
    ant_gfx_draw_line_alpha(hdc, x1, y1, x2, y2, ant_argb(255, col), stroke_w);
}

void ant_gfx_fill_triangle(HDC hdc, float x1, float y1, float x2, float y2, float x3, float y3, COLORREF col) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpPointF pts[3] = { {x1, y1}, {x2, y2}, {x3, y3} };
    GpSolidFill *br = NULL;
    if (GdipCreateSolidFill(ant_argb(255, col), &br) == 0 && br) {
        GdipFillPolygon(g, (GpBrush *)br, pts, 3, GP_FILL_ALTERNATE);
        GdipDeleteBrush((GpBrush *)br);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_speed_area(HDC hdc, const POINT *pts, int count, int top_y, int bottom_y,
                             uint32_t top_argb, uint32_t bot_argb, COLORREF line_col, float line_w) {
    if (!pts || count < 2) return;
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    GpPointF poly[ANT_SPEED_HISTORY + 4];
    int n = count;
    if (n > ANT_SPEED_HISTORY) n = ANT_SPEED_HISTORY;
    for (int i = 0; i < n; i++) {
        poly[i].X = (float)pts[i].x;
        poly[i].Y = (float)pts[i].y;
    }
    poly[n].X = poly[n - 1].X;
    poly[n].Y = (float)bottom_y;
    poly[n + 1].X = poly[0].X;
    poly[n + 1].Y = (float)bottom_y;

    GpPointF p1 = { 0.0f, (float)top_y };
    GpPointF p2 = { 0.0f, (float)bottom_y };
    GpLineGradient *grad = NULL;
    if (GdipCreateLineBrush(&p1, &p2, top_argb, bot_argb, GP_WRAP_TILE_FLIP_X, &grad) == 0 && grad) {
        GdipFillPolygon(g, (GpBrush *)grad, poly, n + 2, GP_FILL_ALTERNATE);
        GdipDeleteBrush((GpBrush *)grad);
    }

    GpPen *pen = NULL;
    if (GdipCreatePen1(ant_argb(255, line_col), line_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipSetPenLineJoin(pen, GP_LINEJOIN_ROUND);
        GdipDrawLines(g, pen, poly, n);
        GdipDeletePen(pen);
    }

    GdipDeleteGraphics(g);
}

void ant_gfx_draw_moon_icon(HDC hdc, float cx, float cy, float radius, COLORREF col) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    /* Smooth crescent moon drawn with outer arc + inner concave Bezier cutout */
    float r = radius;
    GpPath *path = NULL;
    if (GdipCreatePath(GP_FILL_ALTERNATE, &path) == 0 && path) {
        /* Outer circular arc from ~-52 deg counterclockwise around left/bottom to ~+62 deg */
        GdipAddPathArc(path, cx - r, cy - r, r * 2.0f, r * 2.0f, 38.0f, 250.0f);
        /* Inner crescent sweep back from top tip (~288 deg) to bottom-right tip (~38 deg) */
        float x_top = cx + r * cosf(288.0f * 3.14159265f / 180.0f);
        float y_top = cy + r * sinf(288.0f * 3.14159265f / 180.0f);
        float x_bot = cx + r * cosf(38.0f * 3.14159265f / 180.0f);
        float y_bot = cy + r * sinf(38.0f * 3.14159265f / 180.0f);
        GdipAddPathBezier(path,
                          x_top, y_top,
                          cx - r * 0.25f, cy - r * 0.15f,
                          cx - r * 0.05f, cy + r * 0.55f,
                          x_bot, y_bot);
        GdipClosePathFigure(path);

        GpSolidFill *br = NULL;
        if (GdipCreateSolidFill(ant_argb(255, col), &br) == 0 && br) {
            GdipFillPath(g, (GpBrush *)br, path);
            GdipDeleteBrush((GpBrush *)br);
        }
        GdipDeletePath(path);
    }

    /* Tiny accent star nestled inside the upper-right crescent bay */
    float sx = cx + r * 0.55f;
    float sy = cy - r * 0.42f;
    float sr = r * 0.22f;
    GpPen *spen = NULL;
    if (GdipCreatePen1(ant_argb(220, col), 1.25f, GP_UNIT_PIXEL, &spen) == 0 && spen) {
        GdipSetPenStartCap(spen, GP_LINECAP_ROUND);
        GdipSetPenEndCap(spen, GP_LINECAP_ROUND);
        GdipDrawLine(g, spen, sx - sr, sy, sx + sr, sy);
        GdipDrawLine(g, spen, sx, sy - sr, sx, sy + sr);
        GdipDeletePen(spen);
    }

    GdipDeleteGraphics(g);
}

void ant_gfx_draw_sun_icon(HDC hdc, float cx, float cy, float radius, COLORREF col) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    float core_r = radius * 0.48f;
    float r_in   = radius * 0.78f;
    float r_out  = radius * 1.05f;

    GpPen *pen = NULL;
    if (GdipCreatePen1(ant_argb(255, col), 1.65f, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipSetPenStartCap(pen, GP_LINECAP_ROUND);
        GdipSetPenEndCap(pen, GP_LINECAP_ROUND);

        /* Crisp hollow sun disc */
        GdipDrawEllipse(g, pen, cx - core_r, cy - core_r, core_r * 2.0f, core_r * 2.0f);

        /* 8 evenly spaced radial rays */
        for (int i = 0; i < 8; i++) {
            float ang = (float)i * (3.14159265f / 4.0f);
            float ca = cosf(ang);
            float sa = sinf(ang);
            GdipDrawLine(g, pen, cx + ca * r_in, cy + sa * r_in, cx + ca * r_out, cy + sa * r_out);
        }
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_menu_icon(HDC hdc, float cx, float cy, COLORREF col) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;

    GpPen *pen = NULL;
    if (GdipCreatePen1(ant_argb(255, col), 1.85f, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipSetPenStartCap(pen, GP_LINECAP_ROUND);
        GdipSetPenEndCap(pen, GP_LINECAP_ROUND);
        GdipDrawLine(g, pen, cx - 6.5f, cy - 4.6f, cx + 6.5f, cy - 4.6f);
        GdipDrawLine(g, pen, cx - 6.5f, cy,        cx + 6.5f, cy);
        GdipDrawLine(g, pen, cx - 6.5f, cy + 4.6f, cx + 6.5f, cy + 4.6f);
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_checkbox(HDC hdc, RECT rc, const wchar_t *label, bool checked, bool hover, HFONT hFont) {
    const AntThemeColors *c = ant_theme_colors();
    HBRUSH bgBr = CreateSolidBrush(c->bg_window);
    FillRect(hdc, &rc, bgBr);
    DeleteObject(bgBr);

    int box_sz = 16;
    int by = rc.top + ((rc.bottom - rc.top) - box_sz) / 2;
    RECT boxRc = { rc.left + 1, by, rc.left + 1 + box_sz, by + box_sz };

    if (checked) {
        ant_gfx_round_rect(hdc, boxRc, 4.0f, hover ? c->accent_hover : c->accent,
                           hover ? c->accent_hover : c->accent, 0.0f);
        float bx = (float)boxRc.left;
        float bty = (float)boxRc.top;
        ant_gfx_draw_line(hdc, bx + 4.0f, bty + 8.3f, bx + 6.8f, bty + 11.3f, c->accent_text, 2.0f);
        ant_gfx_draw_line(hdc, bx + 6.8f, bty + 11.3f, bx + 12.2f, bty + 5.0f, c->accent_text, 2.0f);
    } else {
        ant_gfx_round_rect(hdc, boxRc, 4.0f, c->bg_surface, hover ? c->accent : c->btn_border, 1.4f);
    }

    if (label && label[0]) {
        SetBkMode(hdc, TRANSPARENT);
        HGDIOBJ of = hFont ? SelectObject(hdc, hFont) : NULL;
        SetTextColor(hdc, c->text_primary);
        RECT txtRc = { boxRc.right + 8, rc.top, rc.right, rc.bottom };
        DrawTextW(hdc, label, -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (of) SelectObject(hdc, of);
    }
}

static bool ensure_logo_loaded(void) {
    if (g_logo_image) return true;
    if (g_logo_load_tried || !g_gdip_token) return false;
    g_logo_load_tried = true;

    HINSTANCE hi = g_app.hInstance ? g_app.hInstance : GetModuleHandleW(NULL);
    HRSRC hRes = FindResourceW(hi, MAKEINTRESOURCEW(IDB_APP_LOGO), RT_RCDATA);
    if (!hRes) return false;
    DWORD sz = SizeofResource(hi, hRes);
    HGLOBAL hLoaded = LoadResource(hi, hRes);
    if (!hLoaded || sz == 0) return false;
    void *data = LockResource(hLoaded);
    if (!data) return false;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!hMem) return false;
    void *dst = GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        return false;
    }
    memcpy(dst, data, sz);
    GlobalUnlock(hMem);

    IStream *stream = NULL;
    if (SUCCEEDED(CreateStreamOnHGlobal(hMem, TRUE, &stream)) && stream) {
        GpImage *img = NULL;
        if (GdipLoadImageFromStream(stream, &img) == 0 && img) {
            g_logo_image = img;
        }
        stream->lpVtbl->Release(stream);
    } else {
        GlobalFree(hMem);
    }
    return g_logo_image != NULL;
}

bool ant_gfx_draw_app_logo(HDC hdc, float x, float y, float w, float h) {
    if (!ensure_logo_loaded()) return false;
    GpGraphics *g = begin_aa(hdc);
    if (!g) return false;
    GdipSetInterpolationMode(g, GP_INTERP_HIGH_BICUBIC);
    GdipDrawImageRect(g, g_logo_image, x, y, w, h);
    GdipDeleteGraphics(g);
    return true;
}

void ant_gfx_draw_text(HDC hdc, const wchar_t *text, RECT rc,
                       const wchar_t *font_name, float font_px, bool bold,
                       uint32_t argb_color, int h_align, int v_align) {
    if (!text || !text[0]) return;
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GdipSetTextRenderingHint(g, GP_TEXT_AA_GRIDFIT);

    GpFontFamily *fam = NULL;
    if (GdipCreateFontFamilyFromName(font_name ? font_name : L"Microsoft YaHei UI", NULL, &fam) != 0 || !fam) {
        GdipCreateFontFamilyFromName(L"Segoe UI", NULL, &fam);
    }
    if (fam) {
        GpFont *font = NULL;
        if (GdipCreateFont(fam, font_px, bold ? GP_FONT_BOLD : GP_FONT_REGULAR, GP_UNIT_PIXEL, &font) == 0 && font) {
            GpStringFormat *fmt = NULL;
            if (GdipCreateStringFormat(0, 0, &fmt) == 0 && fmt) {
                GdipSetStringFormatAlign(fmt, h_align);
                GdipSetStringFormatLineAlign(fmt, v_align);
                GpSolidFill *br = NULL;
                if (GdipCreateSolidFill(argb_color, &br) == 0 && br) {
                    GpRectF layout = {
                        (float)rc.left,
                        (float)rc.top,
                        (float)(rc.right - rc.left),
                        (float)(rc.bottom - rc.top)
                    };
                    GdipDrawString(g, text, -1, font, &layout, fmt, (GpBrush *)br);
                    GdipDeleteBrush((GpBrush *)br);
                }
                GdipDeleteStringFormat(fmt);
            }
            GdipDeleteFont(font);
        }
        GdipDeleteFontFamily(fam);
    }
    GdipDeleteGraphics(g);
}
