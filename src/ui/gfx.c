#include "ui/gfx.h"

/* Minimal pure-C declarations for Windows native gdiplus.dll Flat API */
typedef int GpStatus;
typedef void GpGraphics;
typedef void GpBrush;
typedef void GpSolidFill;
typedef void GpLineGradient;
typedef void GpPen;
typedef void GpPath;
typedef uint32_t ARGB;

typedef struct {
    float X;
    float Y;
} GpPointF;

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

extern GpStatus WINAPI GdipCreateSolidFill(ARGB color, GpSolidFill **brush);
extern GpStatus WINAPI GdipCreateLineBrush(const GpPointF *pt1, const GpPointF *pt2,
                                           ARGB color1, ARGB color2, int wrapMode, GpLineGradient **lineGradient);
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
extern GpStatus WINAPI GdipClosePathFigure(GpPath *path);

extern GpStatus WINAPI GdipFillPath(GpGraphics *graphics, GpBrush *brush, GpPath *path);
extern GpStatus WINAPI GdipDrawPath(GpGraphics *graphics, GpPen *pen, GpPath *path);
extern GpStatus WINAPI GdipFillEllipse(GpGraphics *graphics, GpBrush *brush, float x, float y, float w, float h);
extern GpStatus WINAPI GdipDrawEllipse(GpGraphics *graphics, GpPen *pen, float x, float y, float w, float h);
extern GpStatus WINAPI GdipDrawLine(GpGraphics *graphics, GpPen *pen, float x1, float y1, float x2, float y2);
extern GpStatus WINAPI GdipFillPolygon(GpGraphics *graphics, GpBrush *brush, const GpPointF *points, int count, int fillMode);
extern GpStatus WINAPI GdipDrawLines(GpGraphics *graphics, GpPen *pen, const GpPointF *points, int count);

#define GP_SMOOTH_AA          4  /* SmoothingModeAntiAlias */
#define GP_PIXEL_HIGH_QUALITY 2  /* PixelOffsetModeHighQuality */
#define GP_UNIT_PIXEL         2  /* UnitPixel */
#define GP_LINECAP_ROUND      2  /* LineCapRound */
#define GP_LINEJOIN_ROUND     2  /* LineJoinRound */
#define GP_FILL_ALTERNATE     0
#define GP_WRAP_TILE_FLIP_X   1

static ULONG_PTR g_gdip_token = 0;

bool ant_gfx_init(void) {
    if (g_gdip_token) return true;
    GdiplusStartupInputC in;
    memset(&in, 0, sizeof(in));
    in.GdiplusVersion = 1;
    return GdiplusStartup(&g_gdip_token, &in, NULL) == 0;
}

void ant_gfx_shutdown(void) {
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

void ant_gfx_fill_circle(HDC hdc, float cx, float cy, float radius, COLORREF col) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpSolidFill *br = NULL;
    if (GdipCreateSolidFill(ant_argb(255, col), &br) == 0 && br) {
        GdipFillEllipse(g, (GpBrush *)br, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        GdipDeleteBrush((GpBrush *)br);
    }
    GdipDeleteGraphics(g);
}

void ant_gfx_draw_line(HDC hdc, float x1, float y1, float x2, float y2, COLORREF col, float stroke_w) {
    GpGraphics *g = begin_aa(hdc);
    if (!g) return;
    GpPen *pen = NULL;
    if (GdipCreatePen1(ant_argb(255, col), stroke_w, GP_UNIT_PIXEL, &pen) == 0 && pen) {
        GdipSetPenStartCap(pen, GP_LINECAP_ROUND);
        GdipSetPenEndCap(pen, GP_LINECAP_ROUND);
        GdipDrawLine(g, pen, x1, y1, x2, y2);
        GdipDeletePen(pen);
    }
    GdipDeleteGraphics(g);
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
