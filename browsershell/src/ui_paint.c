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
#include <stdio.h>
#include <string.h>
#include <wchar.h>

unsigned uiColorScaleAlpha(unsigned argb, float factor)
{
    unsigned alpha;
    unsigned scaled;

    if (factor >= 1.0f)
        return argb;

    if (factor <= 0.0f)
        return argb & 0x00FFFFFFu;

    alpha = (argb >> 24) & 0xFFu;
    scaled = (unsigned)((float)alpha * factor + 0.5f);

    if (scaled > 255u)
        scaled = 255u;

    return (argb & 0x00FFFFFFu) | (scaled << 24);
}

unsigned uiColorMix(unsigned a, unsigned b, float t)
{
    unsigned out = 0;
    int shift;

    if (t <= 0.0f)
        return a;
    if (t >= 1.0f)
        return b;

    for (shift = 0; shift <= 24; shift += 8) {
        unsigned ca = (a >> shift) & 0xFFu;
        unsigned cb = (b >> shift) & 0xFFu;
        unsigned c = (unsigned)((float)ca + ((float)cb - (float)ca) * t + 0.5f);

        if (c > 255u)
            c = 255u;
        out |= c << shift;
    }

    return out;
}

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
    UiTextBlock* block;

    if (!p)
        return;

    for (block = p->text_blocks; block; ) {
        UiTextBlock* next = block->next;

        free(block->data);
        free(block);
        block = next;
    }

    free(p->cmds);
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
    UiTextBlock* block;
    int len;
    int start;

    if (!p || p->failed || !text)
        return NULL;

    len = (int)wcslen(text);

    if (len <= 0)
        return NULL;

    block = p->text_blocks;

    if (!block || block->cap - block->used < len + 1) {
        int cap = 1024;

        while (cap < len + 1)
            cap *= 2;

        block = (UiTextBlock*)calloc(1, sizeof(*block));
        if (!block) {
            p->failed = 1;
            return NULL;
        }

        block->data = (wchar_t*)malloc((size_t)cap * sizeof(wchar_t));
        if (!block->data) {
            free(block);
            p->failed = 1;
            return NULL;
        }

        block->cap = cap;
        block->next = p->text_blocks;
        p->text_blocks = block;
    }

    start = block->used;
    memcpy(block->data + start, text, (size_t)(len + 1) * sizeof(wchar_t));
    block->used += len + 1;

    return block->data + start;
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

/* ------------------------------------------------------------------------- */
/* text dump                                                                 */
/* ------------------------------------------------------------------------- */

static const char* const kIconNames[] = {
    "none", "back", "forward", "reload", "stop", "menu", "plus", "close",
    "search", "chevron-up", "chevron-down", "globe", "lock", "arrow-right",
    "download", "minus", "maximize", "restore"
};

static const char* iconName(int icon)
{
    int count = (int)(sizeof(kIconNames) / sizeof(kIconNames[0]));

    return (icon >= 0 && icon < count) ? kIconNames[icon] : "?";
}

static const char* fontName(const UiPainter* p, const UiFont* font)
{
    if (!p || !p->theme || !font)
        return "-";

    if (font == p->theme->font_ui)
        return "ui";
    if (font == p->theme->font_small)
        return "small";
    if (font == p->theme->font_address)
        return "address";

    return "?";
}

static void dumpReserve(UiPaintDump* d, int extra)
{
    char* grown;
    int need;
    int cap;

    if (!d || d->failed)
        return;

    need = d->len + extra + 1;

    if (need <= d->cap)
        return;

    cap = d->cap ? d->cap : 4096;

    while (cap < need) {
        if (cap > 1 << 22) {
            d->failed = 1;
            return;
        }

        cap *= 2;
    }

    grown = (char*)realloc(d->text, (size_t)cap);

    if (!grown) {
        d->failed = 1;
        return;
    }

    d->text = grown;
    d->cap = cap;
}

static void dumpPuts(UiPaintDump* d, const char* s, int len)
{
    if (!d || d->failed || !s || len <= 0)
        return;

    dumpReserve(d, len);

    if (d->failed)
        return;

    memcpy(d->text + d->len, s, (size_t)len);
    d->len += len;
    d->text[d->len] = 0;
}

static void dumpTextUtf8(UiPaintDump* d, const wchar_t* text)
{
    char utf8[512];
    int len;

    if (!text)
        return;

    len = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, (int)sizeof(utf8),
                              NULL, NULL);

    if (len > 0)
        dumpPuts(d, utf8, len - 1);   /* drop the trailing NUL */
}

void uiPaintDumpBegin(UiPaintDump* d)
{
    if (!d)
        return;

    memset(d, 0, sizeof(*d));
}

void uiPaintDumpFree(UiPaintDump* d)
{
    if (!d)
        return;

    free(d->text);
    memset(d, 0, sizeof(*d));
}

const char* uiPaintDumpWrite(const UiPainter* p, UiPaintDump* d)
{
    static const char* const kAlign[] = { "left", "center", "right" };
    static char empty[1];
    int i;

    if (!d)
        return empty;

    if (!p)
        return d->text ? d->text : empty;

    for (i = 0; i < p->count; ++i) {
        const UiPaintCmd* cmd = &p->cmds[i];
        char line[512];
        const char* align = (cmd->align >= 0 && cmd->align <= 2)
                          ? kAlign[cmd->align] : "?";
        int n = 0;

        switch ((UiPaintOp)cmd->op) {
        case UI_OP_RECT:
            n = snprintf(line, sizeof(line), "rect %d,%d,%d,%d %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h, cmd->argb);
            break;
        case UI_OP_ROUND_RECT:
            n = snprintf(line, sizeof(line), "round %d,%d,%d,%d r=%d %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->radius, cmd->argb);
            break;
        case UI_OP_STROKE_ROUND_RECT:
            n = snprintf(line, sizeof(line), "stroke-round %d,%d,%d,%d r=%d w=%.2f %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->radius, cmd->stroke, cmd->argb);
            break;
        case UI_OP_CIRCLE:
            n = snprintf(line, sizeof(line), "circle %d,%d,%d,%d %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h, cmd->argb);
            break;
        case UI_OP_STROKE_CIRCLE:
            n = snprintf(line, sizeof(line), "stroke-circle %d,%d,%d,%d w=%.2f %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->stroke, cmd->argb);
            break;
        case UI_OP_TAB_SHAPE:
            n = snprintf(line, sizeof(line), "tab %d,%d,%d,%d t=%d b=%d %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->top_radius, cmd->bottom_radius, cmd->argb);
            break;
        case UI_OP_PIE:
            n = snprintf(line, sizeof(line), "pie %d,%d,%d,%d start=%.1f sweep=%.1f %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->start_angle, cmd->sweep, cmd->argb);
            break;
        case UI_OP_LINE:
            n = snprintf(line, sizeof(line), "line %d,%d -> %d,%d w=%.2f %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->x2, cmd->y2,
                         cmd->stroke, cmd->argb);
            break;
        case UI_OP_SHADOW:
            n = snprintf(line, sizeof(line), "shadow %d,%d,%d,%d r=%d spread=%d %08X\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         cmd->radius, (int)cmd->stroke, cmd->argb);
            break;
        case UI_OP_TEXT:
            n = snprintf(line, sizeof(line), "text %d,%d,%d,%d %s font=%s %08X \"",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h,
                         align, fontName(p, cmd->font), cmd->argb);
            break;
        case UI_OP_ICON:
            n = snprintf(line, sizeof(line), "icon %s %d,%d,%d,%d w=%.2f %08X\n",
                         iconName(cmd->icon), cmd->rect.x, cmd->rect.y,
                         cmd->rect.w, cmd->rect.h, cmd->stroke, cmd->argb);
            break;
        case UI_OP_IMAGE:
            n = snprintf(line, sizeof(line), "image %d,%d,%d,%d\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h);
            break;
        case UI_OP_CLIP_RECT:
            n = snprintf(line, sizeof(line), "clip %d,%d,%d,%d\n",
                         cmd->rect.x, cmd->rect.y, cmd->rect.w, cmd->rect.h);
            break;
        case UI_OP_CLIP_RESET:
            n = snprintf(line, sizeof(line), "clip-reset\n");
            break;
        default:
            n = snprintf(line, sizeof(line), "?\n");
            break;
        }

        if (n < 0)
            break;

        if (n >= (int)sizeof(line))
            n = (int)sizeof(line) - 1;

        dumpPuts(d, line, n);

        if ((UiPaintOp)cmd->op == UI_OP_TEXT) {
            dumpTextUtf8(d, cmd->text);
            dumpPuts(d, "\"\n", 2);
        }
    }

    if (d->failed)
        return "";

    return d->text ? d->text : empty;
}
