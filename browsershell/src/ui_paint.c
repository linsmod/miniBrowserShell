/*
 * ui_paint.c - the drawing primitives as recorded commands.
 *
 * No device context and no GDI+ call in this file: the appenders record what
 * to draw, and ui_paint_gdiplus.c (or the record backend, or a future GL
 * backend) decides how. That split is what lets the headless checks assert
 * geometry instead of pixels, and it is the seam a second backend plugs into.
 */

#include "ui_paint_cmd.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define UI_CMD_INITIAL_CAPACITY 256

UiPainter* uiPaintBegin(const UiTheme* theme, int width, int height)
{
    UiPainter* p = (UiPainter*)calloc(1, sizeof(*p));

    if (!p)
        return NULL;

    p->theme = theme;
    p->width = width;
    p->height = height;

    return p;
}

void uiPaintFree(UiPainter* p)
{
    if (!p)
        return;

    free(p->cmds);
    free(p->text_arena);
    free(p);
}

int uiPaintCommandCount(const UiPainter* p)
{
    return p ? p->count : 0;
}

const UiPaintCmd* uiPaintCommandAt(const UiPainter* p, int index)
{
    if (!p || index < 0 || index >= p->count)
        return NULL;

    return &p->cmds[index];
}

static int paintReserve(UiPainter* p)
{
    UiPaintCmd* grown;
    int capacity;

    if (p->count < p->capacity)
        return 1;

    capacity = p->capacity ? p->capacity * 2 : UI_CMD_INITIAL_CAPACITY;
    grown = (UiPaintCmd*)realloc(p->cmds, (size_t)capacity * sizeof(*grown));

    if (!grown) {
        p->failed = 1;
        return 0;
    }

    p->cmds = grown;
    p->capacity = capacity;

    return 1;
}

UiPaintCmd* uiPaintPush(UiPainter* p, int op)
{
    UiPaintCmd* cmd;

    if (!p || p->failed || !paintReserve(p))
        return NULL;

    cmd = &p->cmds[p->count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->op = op;

    return cmd;
}

const wchar_t* uiPaintCopyText(UiPainter* p, const wchar_t* text)
{
    wchar_t* grown;
    const wchar_t* copy;
    int len;
    int capacity;
    int start;

    if (!p || p->failed || !text)
        return NULL;

    len = (int)wcslen(text);

    if (len <= 0)
        return NULL;

    if (p->text_len + len + 1 > p->text_cap) {
        capacity = p->text_cap ? p->text_cap : 256;

        while (capacity < p->text_len + len + 1) {
            if (capacity > 1 << 20) {
                p->failed = 1;
                return NULL;
            }

            capacity *= 2;
        }

        grown = (wchar_t*)realloc(p->text_arena, (size_t)capacity * sizeof(*grown));

        if (!grown) {
            p->failed = 1;
            return NULL;
        }

        p->text_arena = grown;
        p->text_cap = capacity;
    }

    start = p->text_len;
    memcpy(p->text_arena + start, text, (size_t)(len + 1) * sizeof(wchar_t));
    p->text_len += len + 1;
    copy = p->text_arena + start;

    return copy;
}

/* ------------------------------------------------------------------------- */
/* clip                                                                      */
/* ------------------------------------------------------------------------- */

void uiPainterClipRect(UiPainter* p, UiRect r)
{
    UiPaintCmd* cmd = uiPaintPush(p, UI_OP_CLIP_RECT);

    if (cmd)
        cmd->rect = r;
}

void uiPainterClipReset(UiPainter* p)
{
    uiPaintPush(p, UI_OP_CLIP_RESET);
}

/* ------------------------------------------------------------------------- */
/* shapes                                                                    */
/* ------------------------------------------------------------------------- */

void uiFillRect(UiPainter* p, UiRect r, unsigned argb)
{
    UiPaintCmd* cmd = uiPaintPush(p, UI_OP_RECT);

    if (cmd) {
        cmd->rect = r;
        cmd->argb = argb;
    }
}

void uiFillRoundRect(UiPainter* p, UiRect r, int radius, unsigned argb)
{
    UiPaintCmd* cmd = uiPaintPush(p, UI_OP_ROUND_RECT);

    if (cmd) {
        cmd->rect = r;
        cmd->radius = radius;
        cmd->argb = argb;
    }
}

void uiStrokeRoundRect(UiPainter* p, UiRect r, int radius, unsigned argb, float stroke)
{
    UiPaintCmd* cmd = uiPaintPush(p, UI_OP_STROKE_ROUND_RECT);

    if (cmd) {
        cmd->rect = r;
        cmd->radius = radius;
        cmd->argb = argb;
        cmd->stroke = stroke;
    }
}

void uiFillCircle(UiPainter* p, int cx, int cy, int radius, unsigned argb)
{
    UiPaintCmd* cmd;

    if (radius <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_CIRCLE);

    if (cmd) {
        cmd->rect = uiRectMake(cx - radius, cy - radius, radius * 2, radius * 2);
        cmd->argb = argb;
    }
}

void uiFillTabShape(UiPainter* p, UiRect r, int topRadius, int bottomRadius,
                    unsigned argb)
{
    UiPaintCmd* cmd;

    if (r.w <= 0 || r.h <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_TAB_SHAPE);

    if (cmd) {
        cmd->rect = r;
        cmd->top_radius = topRadius;
        cmd->bottom_radius = bottomRadius;
        cmd->argb = argb;
    }
}

void uiFillPie(UiPainter* p, int cx, int cy, int radius, float startAngle,
               float sweep, unsigned argb)
{
    UiPaintCmd* cmd;

    if (radius <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_PIE);

    if (cmd) {
        cmd->rect = uiRectMake(cx - radius, cy - radius, radius * 2, radius * 2);
        cmd->start_angle = startAngle;
        cmd->sweep = sweep;
        cmd->argb = argb;
    }
}

void uiStrokeCircle(UiPainter* p, int cx, int cy, int radius, unsigned argb, float stroke)
{
    UiPaintCmd* cmd;

    if (radius <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_STROKE_CIRCLE);

    if (cmd) {
        cmd->rect = uiRectMake(cx - radius, cy - radius, radius * 2, radius * 2);
        cmd->argb = argb;
        cmd->stroke = stroke;
    }
}

void uiLine(UiPainter* p, int x1, int y1, int x2, int y2, unsigned argb, float stroke)
{
    UiPaintCmd* cmd = uiPaintPush(p, UI_OP_LINE);

    if (cmd) {
        cmd->rect = uiRectMake(x1, y1, 0, 0);
        cmd->x2 = x2;
        cmd->y2 = y2;
        cmd->argb = argb;
        cmd->stroke = stroke;
    }
}

void uiShadow(UiPainter* p, UiRect r, int radius, int spread, unsigned argb)
{
    UiPaintCmd* cmd;

    if (spread <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_SHADOW);

    if (cmd) {
        cmd->rect = r;
        cmd->radius = radius;
        cmd->stroke = (float)spread;
        cmd->argb = argb;
    }
}

/* ------------------------------------------------------------------------- */
/* text and images                                                           */
/* ------------------------------------------------------------------------- */

void uiTextW(UiPainter* p, const wchar_t* text, UiRect r, const UiFont* font,
             unsigned argb, UiAlign align)
{
    UiPaintCmd* cmd;

    if (!p || p->failed || !text || !text[0] || !font)
        return;

    cmd = uiPaintPush(p, UI_OP_TEXT);

    if (!cmd)
        return;

    cmd->text = uiPaintCopyText(p, text);

    if (!cmd->text) {
        --p->count;
        return;
    }

    cmd->rect = r;
    cmd->font = font;
    cmd->argb = argb;
    cmd->align = align;
}

void uiText(UiPainter* p, const char* utf8, UiRect r, const UiFont* font,
            unsigned argb, UiAlign align)
{
    wchar_t wide[1024];

    if (!utf8)
        return;

    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, 1024) <= 0)
        wide[0] = 0;

    uiTextW(p, wide, r, font, argb, align);
}

void uiIcon(UiPainter* p, UiIcon icon, UiRect r, unsigned argb, float stroke)
{
    UiPaintCmd* cmd;

    if (!p || p->failed || icon == UI_ICON_NONE)
        return;

    cmd = uiPaintPush(p, UI_OP_ICON);

    if (cmd) {
        cmd->rect = r;
        cmd->icon = (int)icon;
        cmd->argb = argb;
        cmd->stroke = stroke;
    }
}

void uiPaintImage(UiPainter* p, const UiImage* image, UiRect r)
{
    UiPaintCmd* cmd;

    if (!p || p->failed || !image || r.w <= 0 || r.h <= 0)
        return;

    cmd = uiPaintPush(p, UI_OP_IMAGE);

    if (cmd) {
        cmd->rect = r;
        cmd->image = image;
    }
}
