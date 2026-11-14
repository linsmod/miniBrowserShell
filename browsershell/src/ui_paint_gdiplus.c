/*
 * ui_paint_gdiplus.c - the GDI+ backend: paints a command list.
 *
 * A UiPainter records commands (ui_paint.c); this file is the only place that
 * turns them into GDI+ calls. The one-shot factories bind a target to the
 * list, so a caller keeps the old begin/end shape while the drawing itself is
 * recorded first. A second backend (software/record/GL) implements the same
 * walk over ui_paint_cmd.h and needs no component changes.
 */

#include "ui_paint_gdiplus.h"
#include "ui_paint_cmd.h"

#include <stdlib.h>
#include <string.h>

#define UI_ARGB_ALPHA(c) (((unsigned)(c) >> 24) & 0xFFu)

/* The reusable GDI+ state for one run of the list. Like the old immediate
 * painter, brushes/pens/paths are created once and recoloured per command. */
typedef struct {
    GpGraphics*    g;
    const UiTheme* theme;
    GpSolidFill*   fill;
    GpPen*         pen;
    GpPath*        path;
} UiGdiSurface;

static void configureGraphics(GpGraphics* g)
{
    GdipSetSmoothingMode(g, SmoothingModeAntiAlias);
    GdipSetPixelOffsetMode(g, PixelOffsetModeHalf);
    GdipSetTextRenderingHint(g, TextRenderingHintAntiAliasGridFit);
    GdipSetCompositingQuality(g, CompositingQualityHighQuality);
}

static void surfaceFree(UiGdiSurface* s)
{
    if (!s)
        return;

    if (s->fill) { GdipDeleteBrush(s->fill); s->fill = NULL; }
    if (s->pen) { GdipDeletePen(s->pen); s->pen = NULL; }
    if (s->path) { GdipDeletePath(s->path); s->path = NULL; }
    if (s->g) { GdipDeleteGraphics(s->g); s->g = NULL; }
}

static GpSolidFill* fillColor(UiGdiSurface* s, unsigned argb)
{
    if (!s->fill) {
        if (GdipCreateSolidFill(argb, &s->fill) != Ok)
            return NULL;
    } else {
        GdipSetSolidFillColor(s->fill, argb);
    }

    return s->fill;
}

static GpPen* penColor(UiGdiSurface* s, unsigned argb, float width)
{
    if (!s->pen) {
        if (GdipCreatePen1(argb, width, UnitPixel, &s->pen) != Ok)
            return NULL;
    } else {
        GdipSetPenColor(s->pen, argb);
        GdipSetPenWidth(s->pen, width);
    }

    GdipSetPenStartCap(s->pen, LineCapRound);
    GdipSetPenEndCap(s->pen, LineCapRound);
    GdipSetPenLineJoin(s->pen, LineJoinRound);

    return s->pen;
}

static GpPath* roundPath(UiGdiSurface* s, UiRect r, int radius)
{
    int diameter = radius * 2;
    REAL x = (REAL)r.x, y = (REAL)r.y, w = (REAL)r.w, h = (REAL)r.h;
    REAL d;

    if (!s->path) {
        if (GdipCreatePath(FillModeWinding, &s->path) != Ok)
            return NULL;
    } else {
        GdipResetPath(s->path);
    }

    if (diameter > r.w)
        diameter = r.w;
    if (diameter > r.h)
        diameter = r.h;

    if (diameter <= 1) {
        GdipAddPathRectangle(s->path, x, y, w, h);
        return s->path;
    }

    d = (REAL)diameter;

    GdipAddPathArc(s->path, x, y, d, d, 180.0f, 90.0f);
    GdipAddPathArc(s->path, x + w - d, y, d, d, 270.0f, 90.0f);
    GdipAddPathArc(s->path, x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    GdipAddPathArc(s->path, x, y + h - d, d, d, 90.0f, 90.0f);
    GdipClosePathFigure(s->path);

    return s->path;
}

static void fillRoundRect(UiGdiSurface* s, UiRect r, int radius, unsigned argb)
{
    GpSolidFill* brush = fillColor(s, argb);
    GpPath* path = roundPath(s, r, radius);

    if (brush && path)
        GdipFillPath(s->g, brush, path);
}

/* Tab silhouette: rounded top corners (radius `topRadius`), rounded bottom
 * corners (`bottomRadius`, 0 = classic squared base that merges into the
 * toolbar) and straight sides. Built as one path so the bottom corners are real
 * arcs - erasing a square corner with a pie leaves a visible blob. */
static void fillTabShape(UiGdiSurface* s, UiRect r, int topRadius, int bottomRadius,
                         unsigned argb)
{
    GpSolidFill* brush = fillColor(s, argb);
    GpPath* path;
    REAL x, y, w, h, dt, db;

    if (!brush)
        return;

    if (topRadius < 0)
        topRadius = 0;
    if (bottomRadius < 0)
        bottomRadius = 0;
    if (topRadius * 2 > r.w)
        topRadius = r.w / 2;
    if (bottomRadius * 2 > r.w)
        bottomRadius = r.w / 2;
    if (topRadius + bottomRadius > r.h) {
        int total = topRadius + bottomRadius;

        topRadius = total ? topRadius * r.h / total : 0;
        bottomRadius = r.h - topRadius;
    }

    if (!s->path) {
        if (GdipCreatePath(FillModeWinding, &s->path) != Ok)
            return;
    } else {
        GdipResetPath(s->path);
    }

    path = s->path;
    x = (REAL)r.x;
    y = (REAL)r.y;
    w = (REAL)r.w;
    h = (REAL)r.h;
    dt = (REAL)topRadius * 2.0f;
    db = (REAL)bottomRadius * 2.0f;

    /* Walk the outline clockwise with the straight edges spelled out. Adding
     * only the arcs and closing the figure draws a line across the middle of the
     * shape (that is how "rounded top + square base" turned into a sliver). */
    if (topRadius > 0) {
        GdipAddPathArc(path, x, y, dt, dt, 180.0f, 90.0f);            /* → (x + r, y) */
        GdipAddPathArc(path, x + w - dt, y, dt, dt, 270.0f, 90.0f);   /* → (x + w, y + r) */
        GdipAddPathLine(path, x + w, y + (REAL)topRadius,
                        x + w, y + h - (REAL)bottomRadius);
    } else {
        GdipStartPathFigure(path);
        GdipAddPathLine(path, x, y, x + w, y);
        GdipAddPathLine(path, x + w, y, x + w, y + h - (REAL)bottomRadius);
    }

    if (bottomRadius > 0) {
        GdipAddPathArc(path, x + w - db, y + h - db, db, db, 0.0f, 90.0f);
        GdipAddPathLine(path, x + w - (REAL)bottomRadius, y + h,
                        x + (REAL)bottomRadius, y + h);
        GdipAddPathArc(path, x, y + h - db, db, db, 90.0f, 90.0f);
        GdipAddPathLine(path, x, y + h - (REAL)bottomRadius,
                        x, y + (REAL)topRadius);
    } else {
        GdipAddPathLine(path, x + w, y + h, x, y + h);
        GdipAddPathLine(path, x, y + h, x, y + (REAL)topRadius);
    }

    GdipClosePathFigure(path);

    GdipFillPath(s->g, brush, path);
}

static void drawText(UiGdiSurface* s, const UiPaintCmd* cmd)
{
    GpSolidFill* brush;
    GpStringFormat* format;
    RectF box;

    if (!cmd->text || !cmd->text[0] || !cmd->font)
        return;

    brush = fillColor(s, cmd->argb);

    if (!brush)
        return;

    format = cmd->align == UI_ALIGN_CENTER ? (GpStringFormat*)s->theme->fmt_center
           : cmd->align == UI_ALIGN_RIGHT  ? (GpStringFormat*)s->theme->fmt_right
                                           : (GpStringFormat*)s->theme->fmt_left;
    if (!format)
        return;

    box.X = (REAL)cmd->rect.x;
    box.Y = (REAL)cmd->rect.y;
    box.Width = (REAL)cmd->rect.w;
    box.Height = (REAL)cmd->rect.h;

    /* Two things decide how crisp chrome text looks, and both were wrong:
     *
     *  - PixelOffsetModeHalf (which the shapes use so their edges land on pixel
     *    centres) shifts every glyph by half a pixel. That defeats grid fitting
     *    and produces the uniform grey halo that reads as "fuzzy" - painfully so
     *    in light mode, where dark-on-light fringes are far more visible than
     *    bright-on-dark (2026-11-12).
     *  - The hint was AntiAliasGridFit (grayscale). Windows itself draws this
     *    text with ClearType, and so does Chrome; grayscale leaves the stems
     *    thin/faded next to the native EDIT controls. ClearTypeGridFit gives the
     *    subpixel-sharp stems, which is what a user compares against Chrome.
     *
     * Shapes keep Half + AntiAlias (the painter's defaults); restore both after
     * the glyphs so a row's text cannot change how the next icon is drawn. */
    {
        GpPixelOffsetMode savedOffset = PixelOffsetModeHalf;
        TextRenderingHint savedHint = TextRenderingHintAntiAliasGridFit;

        GdipGetPixelOffsetMode(s->g, &savedOffset);
        GdipGetTextRenderingHint(s->g, &savedHint);
        GdipSetPixelOffsetMode(s->g, PixelOffsetModeNone);
        GdipSetTextRenderingHint(s->g, TextRenderingHintClearTypeGridFit);
        GdipDrawString(s->g, cmd->text, -1, (GpFont*)cmd->font, &box, format,
                       (GpBrush*)brush);
        GdipSetTextRenderingHint(s->g, savedHint);
        GdipSetPixelOffsetMode(s->g, savedOffset);
    }
}

static void drawImage(UiGdiSurface* s, const UiPaintCmd* cmd)
{
    GpInterpolationMode saved;

    if (!cmd->image || cmd->rect.w <= 0 || cmd->rect.h <= 0)
        return;

    if (GdipGetInterpolationMode(s->g, &saved) != Ok)
        saved = InterpolationModeDefault;

    GdipSetInterpolationMode(s->g, InterpolationModeHighQualityBicubic);
    GdipDrawImageRectI(s->g, (GpImage*)cmd->image, cmd->rect.x, cmd->rect.y,
                       cmd->rect.w, cmd->rect.h);
    GdipSetInterpolationMode(s->g, saved);
}

/* ------------------------------------------------------------------------- */
/* vector icons                                                              */
/* ------------------------------------------------------------------------- */

static void polyline(UiGdiSurface* s, GpPen* pen, const float* points, int count)
{
    GpPath* path;

    if (count < 4)
        return;

    path = roundPath(s, uiRectMake(0, 0, 0, 0), 0);

    if (!path)
        return;

    GdipResetPath(path);
    GdipStartPathFigure(path);

    {
        int i;

        for (i = 1; i < count / 2; ++i)
            GdipAddPathLine(path, points[(i - 1) * 2], points[(i - 1) * 2 + 1],
                            points[i * 2], points[i * 2 + 1]);
    }

    GdipDrawPath(s->g, pen, path);
}

static void filledTriangle(UiGdiSurface* s, unsigned argb,
                           float x1, float y1, float x2, float y2, float x3, float y3)
{
    GpSolidFill* brush = fillColor(s, argb);
    GpPointF points[3];

    if (!brush)
        return;

    points[0].X = x1; points[0].Y = y1;
    points[1].X = x2; points[1].Y = y2;
    points[2].X = x3; points[2].Y = y3;

    GdipFillPolygon(s->g, brush, points, 3, FillModeWinding);
}

static void drawIcon(UiGdiSurface* s, const UiPaintCmd* cmd)
{
    float cx, cy, u, stroke;
    GpPen* pen;

    if (!cmd || (UiIcon)cmd->icon == UI_ICON_NONE)
        return;

    cx = (float)cmd->rect.x + (float)cmd->rect.w / 2.0f;
    cy = (float)cmd->rect.y + (float)cmd->rect.h / 2.0f;
    u = (float)(cmd->rect.w < cmd->rect.h ? cmd->rect.w : cmd->rect.h) / 2.0f;
    stroke = cmd->stroke > 0.5f ? cmd->stroke : u * 0.14f;

    if (stroke < 1.0f)
        stroke = 1.0f;

    pen = penColor(s, cmd->argb, stroke);

    if (!pen)
        return;

    switch ((UiIcon)cmd->icon) {
    case UI_ICON_BACK: {
        float points[] = { cx + u * 0.35f, cy - u * 0.52f,
                           cx - u * 0.35f, cy,
                           cx + u * 0.35f, cy + u * 0.52f };
        polyline(s, pen, points, 6);
        break;
    }
    case UI_ICON_FORWARD: {
        float points[] = { cx - u * 0.35f, cy - u * 0.52f,
                           cx + u * 0.35f, cy,
                           cx - u * 0.35f, cy + u * 0.52f };
        polyline(s, pen, points, 6);
        break;
    }
    case UI_ICON_RELOAD: {
        float radius = u * 0.64f;

        GdipDrawArc(s->g, pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f,
                    40.0f, 285.0f);
        filledTriangle(s, cmd->argb,
                       cx + radius * 0.95f, cy - radius * 0.75f,
                       cx + radius * 0.15f, cy - radius * 1.05f,
                       cx + radius * 0.05f, cy - radius * 0.30f);
        break;
    }
    case UI_ICON_STOP: {
        float d = u * 0.55f;
        float points1[] = { cx - d, cy - d, cx + d, cy + d };
        float points2[] = { cx + d, cy - d, cx - d, cy + d };

        polyline(s, pen, points1, 4);
        polyline(s, pen, points2, 4);
        break;
    }
    case UI_ICON_MENU: {
        float half = u * 0.66f;
        float gap = u * 0.44f;
        int i;

        for (i = -1; i <= 1; ++i)
            GdipDrawLine(s->g, pen, cx - half, cy + gap * (float)i,
                         cx + half, cy + gap * (float)i);
        break;
    }
    case UI_ICON_PLUS: {
        float half = u * 0.62f;

        GdipDrawLine(s->g, pen, cx - half, cy, cx + half, cy);
        GdipDrawLine(s->g, pen, cx, cy - half, cx, cy + half);
        break;
    }
    case UI_ICON_CLOSE: {
        /* 0.55u: a 16 px icon box then spans ~8.8 px, like Chrome's tab close.
         * 0.50u read as a speck once the tab chip was already small. */
        float d = u * 0.55f;
        float points1[] = { cx - d, cy - d, cx + d, cy + d };
        float points2[] = { cx + d, cy - d, cx - d, cy + d };

        polyline(s, pen, points1, 4);
        polyline(s, pen, points2, 4);
        break;
    }
    case UI_ICON_SEARCH: {
        float radius = u * 0.52f;
        float ox = cx - u * 0.18f;
        float oy = cy - u * 0.18f;

        GdipDrawEllipse(s->g, pen, ox - radius, oy - radius, radius * 2.0f, radius * 2.0f);
        GdipDrawLine(s->g, pen, ox + radius * 0.62f, oy + radius * 0.62f,
                     cx + u * 0.68f, cy + u * 0.68f);
        break;
    }
    case UI_ICON_CHEVRON_UP: {
        float points[] = { cx - u * 0.42f, cy + u * 0.20f,
                           cx, cy - u * 0.24f,
                           cx + u * 0.42f, cy + u * 0.20f };
        polyline(s, pen, points, 6);
        break;
    }
    case UI_ICON_CHEVRON_DOWN: {
        float points[] = { cx - u * 0.42f, cy - u * 0.20f,
                           cx, cy + u * 0.24f,
                           cx + u * 0.42f, cy - u * 0.20f };
        polyline(s, pen, points, 6);
        break;
    }
    case UI_ICON_GLOBE: {
        float radius = u * 0.66f;
        float meridianW = radius * 0.72f;

        GdipDrawEllipse(s->g, pen, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        GdipDrawEllipse(s->g, pen, cx - meridianW, cy - radius,
                        meridianW * 2.0f, radius * 2.0f);
        GdipDrawLine(s->g, pen, cx - radius, cy, cx + radius, cy);
        break;
    }
    case UI_ICON_LOCK: {
        /* Material-style padlock: a rounded body with the shackle arch springing
         * from its top edge. The old one drew the arch from a circle whose box
         * did not touch the body, so the two parts read as separate shapes. */
        float bodyW = u * 1.02f;
        float bodyH = u * 0.74f;
        float bodyTop = cy + u * 0.02f;
        float shackleW = u * 0.62f;
        float shackleH = u * 0.58f;

        fillRoundRect(s, uiRectMake((int)(cx - bodyW / 2.0f + 0.5f),
                                    (int)(bodyTop + 0.5f),
                                    (int)(bodyW + 0.5f), (int)(bodyH + 0.5f)),
                      (int)(u * 0.16f), cmd->argb);

        GdipDrawArc(s->g, pen, cx - shackleW / 2.0f, bodyTop - shackleH,
                    shackleW, shackleH * 2.0f, 180.0f, 180.0f);
        break;
    }
    case UI_ICON_ARROW_RIGHT: {
        /* The shaft ends *at* the tip: the old version drew it half a glyph
         * further right than the head, so the arrow looked like a line with a
         * hook on it. */
        float tailX = cx - u * 0.58f;
        float tipX = cx + u * 0.56f;
        float headX = tipX - u * 0.36f;
        float points[] = { headX, cy - u * 0.38f,
                           tipX, cy,
                           headX, cy + u * 0.38f };

        GdipDrawLine(s->g, pen, tailX, cy, tipX - u * 0.05f, cy);
        polyline(s, pen, points, 6);
        break;
    }
    case UI_ICON_DOWNLOAD: {
        float half = u * 0.55f;
        float points[] = { cx - u * 0.34f, cy + u * 0.02f,
                           cx, cy + u * 0.36f,
                           cx + u * 0.34f, cy + u * 0.02f };

        GdipDrawLine(s->g, pen, cx, cy - u * 0.62f, cx, cy + u * 0.36f);
        polyline(s, pen, points, 6);
        GdipDrawLine(s->g, pen, cx - half, cy + u * 0.66f, cx + half, cy + u * 0.66f);
        break;
    }
    case UI_ICON_MINUS: {
        float half = u * 0.62f;

        GdipDrawLine(s->g, pen, cx - half, cy, cx + half, cy);
        break;
    }
    case UI_ICON_MAXIMIZE: {
        float half = u * 0.44f;

        GdipDrawRectangle(s->g, pen, cx - half, cy - half, half * 2.0f, half * 2.0f);
        break;
    }
    case UI_ICON_RESTORE: {
        float half = u * 0.44f;
        float dx = u * 0.16f;
        float dy = u * 0.16f;

        GdipDrawRectangle(s->g, pen, cx - half + dx, cy - half - dy,
                          half * 2.0f, half * 2.0f);
        GdipDrawRectangle(s->g, pen, cx - half - dx, cy - half + dy,
                          half * 2.0f, half * 2.0f);
        break;
    }
    default:
        break;
    }
}

static void drawShadow(UiGdiSurface* s, const UiPaintCmd* cmd)
{
    int spread = (int)cmd->stroke;
    unsigned baseAlpha = UI_ARGB_ALPHA(cmd->argb);
    int i;

    for (i = spread; i >= 1; --i) {
        UiRect layer = uiRectMake(cmd->rect.x - i, cmd->rect.y - i + spread / 2,
                                  cmd->rect.w + i * 2, cmd->rect.h + i * 2);
        unsigned alpha = baseAlpha / (unsigned)(i + 1);
        unsigned color = (cmd->argb & 0x00FFFFFFu) | (alpha << 24);

        fillRoundRect(s, layer, cmd->radius + i, color);
    }
}

/* ------------------------------------------------------------------------- */
/* executor                                                                  */
/* ------------------------------------------------------------------------- */

static void runList(const UiPainter* p, UiGdiSurface* s)
{
    int i;

    for (i = 0; i < p->count; ++i) {
        const UiPaintCmd* cmd = &p->cmds[i];
        GpSolidFill* brush;
        GpPen* pen;

        switch ((UiPaintOp)cmd->op) {
        case UI_OP_RECT:
            brush = fillColor(s, cmd->argb);
            if (brush)
                GdipFillRectangleI(s->g, brush, cmd->rect.x, cmd->rect.y,
                                   cmd->rect.w, cmd->rect.h);
            break;
        case UI_OP_ROUND_RECT:
            fillRoundRect(s, cmd->rect, cmd->radius, cmd->argb);
            break;
        case UI_OP_STROKE_ROUND_RECT:
            pen = penColor(s, cmd->argb, cmd->stroke);
            {
                GpPath* path = roundPath(s, cmd->rect, cmd->radius);

                if (pen && path)
                    GdipDrawPath(s->g, pen, path);
            }
            break;
        case UI_OP_CIRCLE:
            brush = fillColor(s, cmd->argb);
            if (brush)
                GdipFillEllipseI(s->g, brush, cmd->rect.x, cmd->rect.y,
                                 cmd->rect.w, cmd->rect.h);
            break;
        case UI_OP_STROKE_CIRCLE:
            pen = penColor(s, cmd->argb, cmd->stroke);
            if (pen)
                GdipDrawEllipseI(s->g, pen, cmd->rect.x, cmd->rect.y,
                                 cmd->rect.w, cmd->rect.h);
            break;
        case UI_OP_TAB_SHAPE:
            fillTabShape(s, cmd->rect, cmd->top_radius, cmd->bottom_radius, cmd->argb);
            break;
        case UI_OP_PIE:
            brush = fillColor(s, cmd->argb);
            if (brush)
                GdipFillPie(s->g, brush, (REAL)cmd->rect.x, (REAL)cmd->rect.y,
                            (REAL)cmd->rect.w, (REAL)cmd->rect.h,
                            cmd->start_angle, cmd->sweep);
            break;
        case UI_OP_LINE:
            pen = penColor(s, cmd->argb, cmd->stroke);
            if (pen)
                GdipDrawLineI(s->g, pen, cmd->rect.x, cmd->rect.y,
                              cmd->x2, cmd->y2);
            break;
        case UI_OP_SHADOW:
            drawShadow(s, cmd);
            break;
        case UI_OP_TEXT:
            drawText(s, cmd);
            break;
        case UI_OP_ICON:
            drawIcon(s, cmd);
            break;
        case UI_OP_IMAGE:
            drawImage(s, cmd);
            break;
        case UI_OP_CLIP_RECT:
            GdipSetClipRectI(s->g, cmd->rect.x, cmd->rect.y, cmd->rect.w,
                             cmd->rect.h, CombineModeReplace);
            break;
        case UI_OP_CLIP_RESET:
            GdipResetClip(s->g);
            break;
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* targets                                                                   */
/* ------------------------------------------------------------------------- */

static UiPainter* bindPainter(UiPainter* p, UiGdiSurface* s)
{
    if (!p || !s) {
        if (s) {
            surfaceFree(s);
            free(s);
        }

        uiPaintFree(p);
        return NULL;
    }

    configureGraphics(s->g);
    p->target = s;

    return p;
}

UiPainter* uiPaintBeginHdc(HDC hdc, const UiTheme* theme, int width, int height)
{
    UiPainter* p;
    UiGdiSurface* s;

    if (!hdc || !theme)
        return NULL;

    if (!uiSpaceInit())
        return NULL;

    p = uiPaintBegin(theme, width, height);

    if (!p)
        return NULL;

    s = (UiGdiSurface*)calloc(1, sizeof(*s));

    if (!s) {
        uiPaintFree(p);
        return NULL;
    }

    s->theme = theme;

    if (GdipCreateFromHDC(hdc, &s->g) != Ok || !s->g)
        return bindPainter(NULL, s);

    return bindPainter(p, s);
}

UiPainter* uiPaintBeginGraphics(GpGraphics* graphics, const UiTheme* theme,
                                int width, int height)
{
    UiPainter* p;
    UiGdiSurface* s;

    if (!graphics || !theme)
        return NULL;

    p = uiPaintBegin(theme, width, height);

    if (!p)
        return NULL;

    s = (UiGdiSurface*)calloc(1, sizeof(*s));

    if (!s) {
        uiPaintFree(p);
        return NULL;
    }

    s->g = graphics;
    s->theme = theme;

    return bindPainter(p, s);
}

void uiPaintEnd(UiPainter* p)
{
    UiGdiSurface* s;

    if (!p)
        return;

    s = (UiGdiSurface*)p->target;

    if (s) {
        if (s->g && p->count > 0)
            runList(p, s);

        surfaceFree(s);
        free(s);
    }

    uiPaintFree(p);
}
