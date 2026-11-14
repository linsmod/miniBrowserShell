/*
 * ui_paint_cmd.h - the recorded drawing commands behind a UiPainter.
 *
 * Component code never includes this: it only calls ui_paint.h. A painter is a
 * command list; a backend walks it (ui_paint_gdiplus.c) and paints. The record
 * backend and the headless UI checks walk the same list, which is what makes
 * geometry assertable without a device context.
 *
 * One list per frame. Text is copied into the painter's arena, so a caller's
 * stack buffer (uiText's UTF-8 -> UTF-16 conversion) is safe after it returns.
 */

#ifndef AGAVE_UI_PAINT_CMD_H
#define AGAVE_UI_PAINT_CMD_H

#include "ui_theme.h"

typedef enum {
    UI_OP_RECT = 0,
    UI_OP_ROUND_RECT,
    UI_OP_STROKE_ROUND_RECT,
    UI_OP_CIRCLE,
    UI_OP_STROKE_CIRCLE,
    UI_OP_TAB_SHAPE,
    UI_OP_PIE,
    UI_OP_LINE,
    UI_OP_SHADOW,
    UI_OP_TEXT,
    UI_OP_ICON,
    UI_OP_IMAGE,
    UI_OP_CLIP_RECT,
    UI_OP_CLIP_RESET
} UiPaintOp;

typedef struct {
    int      op;             /* UiPaintOp */

    UiRect   rect;           /* rect / text box / image box / tab shape    */
    int      x2, y2;         /* line end point                             */
    int      radius;         /* round rect / shadow                        */
    int      top_radius;     /* tab shape                                  */
    int      bottom_radius;  /* tab shape                                  */

    float    stroke;
    float    start_angle;    /* pie                                        */
    float    sweep;          /* pie                                        */

    unsigned argb;
    int      icon;           /* UiIcon                                     */
    int      align;          /* UiAlign                                    */
    int      wide;           /* unused by the ops that take text now       */

    const UiFont*  font;
    const UiImage* image;
    const wchar_t* text;     /* owned by the painter's text arena          */
} UiPaintCmd;

/* Text lives in fixed blocks that are never moved or reallocated: every command
 * already recorded keeps a pointer into one of them, so growing the arena in
 * place (realloc) would leave the earlier commands pointing at freed memory
 * and the frame painted garbage glyphs. */
typedef struct UiTextBlock {
    struct UiTextBlock* next;
    int used;               /* wchar_t used in data (NULs included) */
    int cap;                /* wchar_t allocated */
    wchar_t* data;
} UiTextBlock;

struct UiPainter {
    const UiTheme* theme;
    int width;
    int height;

    UiPaintCmd* cmds;
    int count;
    int capacity;

    UiTextBlock* text_blocks;

    int failed;

    /* Backend binding for the one-shot factories (uiPaintBeginHdc /
     * uiPaintBeginGraphics). NULL for a painter that is only recorded. */
    void* target;
};

/* A command list with no target: backends and tests build one, components
 * never create painters themselves. */
UiPainter* uiPaintBegin(const UiTheme* theme, int width, int height);
void       uiPaintFree(UiPainter* p);

int                uiPaintCommandCount(const UiPainter* p);
const UiPaintCmd*  uiPaintCommandAt(const UiPainter* p, int index);

/* Append one command (zeroed). NULL when the list is out of memory. */
UiPaintCmd* uiPaintPush(UiPainter* p, int op);

/* Copy `text` into the painter's arena and return the stable pointer
 * (NULL for empty text or allocation failure). */
const wchar_t* uiPaintCopyText(UiPainter* p, const wchar_t* text);

/* -------------------------------------------------------------------------
 * Text dump: a second "backend" that draws nothing.
 *
 * One canonical line per command, no pointers (fonts are named ui/small/
 * address), so two builds can be diffed: a refactor that is supposed to keep
 * the drawing identical must keep the dump identical. Use it as the golden for
 * component splits and as a debugging tool when a pixel check says "something
 * moved".
 * ---------------------------------------------------------------------- */

typedef struct {
    char* text;
    int   len;
    int   cap;
    int   failed;
} UiPaintDump;

void        uiPaintDumpBegin(UiPaintDump* d);
void        uiPaintDumpFree(UiPaintDump* d);
/* Append the whole list; returns d->text ("" when the list is empty/NULL). */
const char* uiPaintDumpWrite(const UiPainter* p, UiPaintDump* d);

#endif /* AGAVE_UI_PAINT_CMD_H */
