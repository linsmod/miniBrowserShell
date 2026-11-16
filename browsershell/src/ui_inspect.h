/*
 * ui_inspect.h - host-side marker for the inspect probe, painted as a layer.
 *
 * The element highlight must not touch the page at all: an injected DOM node can
 * stretch the document, create scrollbars, or get captured by an ancestor's
 * transform. So the page only *reports* the target's getBoundingClientRect();
 * the frame is drawn by the shell into its own surface, above the page
 * (B7 P3 - there is no marker window).
 *
 * The frame is the whole mark: no label is drawn next to it. The element info
 * goes to the shell's bottom-left status bubble, which is sized for text and is
 * never clipped by a tiny target (a 2x2 element used to cut its own label away).
 */

#ifndef UI_INSPECT_H
#define UI_INSPECT_H

#include <windows.h>

#include "ui_theme.h"
#include "ui_paint.h"


typedef struct UiInspect {
    HWND   parent;        /* the shell window: repaints are requested on it */
    UiTheme* theme;       /* borrowed from the shell window */
    int    x, y, w, h;    /* content rect in parent client coords */
    int    mark_x, mark_y, mark_w, mark_h;
    int    has_mark;
    int    shown;
    char   label[256];
    HWND   target;        /* kept for callers; the page is a layer now */
} UiInspect;

int  uiInspectInit(UiInspect* insp, HWND parent, UiTheme* theme);
void uiInspectDestroy(UiInspect* insp);

/* The page area (where marks may be drawn). Marks outside are clipped against
 * it, exactly like overflow:hidden. */
void uiInspectSetContentRect(UiInspect* insp, int x, int y, int w, int h);

/* Target rect is in view (page) coordinates, relative to the content rect. */
void uiInspectSetMark(UiInspect* insp, int x, int y, int w, int h, const char* label);
void uiInspectClear(UiInspect* insp);

void uiInspectShow(UiInspect* insp, int show);
int  uiInspectIsShown(const UiInspect* insp);
/* Ask for a repaint (state changes already do this; call it after a move). */
void uiInspectRefresh(UiInspect* insp);
void uiInspectSetTarget(UiInspect* insp, HWND target);

/* Paints the mark into the shell's painter. `dx`/`dy` are the page-area origin
 * in the painter (0 for the shell's own surface). Returns 1 when it drew. */
int  uiInspectPaint(const UiInspect* insp, UiPainter* painter, int dx, int dy);
/* The mark's rect in painter coordinates; 0 when nothing is visible. */
int  uiInspectMarkRect(const UiInspect* insp, int dx, int dy, UiRect* out);

#endif /* UI_INSPECT_H */