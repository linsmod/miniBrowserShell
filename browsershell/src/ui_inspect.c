/*
 * ui_inspect.c - the inspector's element marker, painted as a layer.
 *
 * B7 P3 removed the marker's window. The shell paints the box into its own
 * surface, above the page (`paintShell` -> `paintOverlays`), which makes three
 * old problems disappear at once:
 *
 *  - nothing is above the page any more, so the page keeps every input event by
 *    construction (the old click-through layered popup had to answer
 *    WM_NCHITTEST for that, and an overlay window over a page control used to
 *    stop it from repainting on resize);
 *  - no screen coordinates: the mark is drawn in shell client coordinates, so
 *    moving/scrolling the window cannot leave a stale box behind;
 *  - no per-window surface: the box is four rectangles plus a wash, drawn with
 *    the same painter commands as the chrome.
 *
 * The page half (inspect.js) only reports getBoundingClientRect(); nothing is
 * inserted into the document, so its size - and the scrollbars - cannot change.
 */

#include "ui_inspect.h"
#include "ui_paint.h"
#include "agb_log.h"

#include <string.h>

/* Highlight colours, straight from the reference inspector.js (sky-400,
 * #38BDF8): a 16% wash plus a 95% ring. The theme accent turned muddy on pages
 * whose own design is blue, and the cyan reads as "this is the inspector" rather
 * than "this is a selected control". */
#define INSPECT_FILL_ARGB   0x2938BDF8u
#define INSPECT_BORDER_ARGB 0xF238BDF8u

static int inspScale(const UiInspect* insp, int dip)
{
    return insp->theme ? uiThemeScale(insp->theme, dip) : dip;
}

/* The element box in painter coordinates, clipped to the page area. `dx`/`dy`
 * are the page-area origin in the painter (0 for the shell's own surface).
 * 0 = nothing visible. */
int uiInspectMarkRect(const UiInspect* insp, int dx, int dy, UiRect* out)
{
    int areaLeft;
    int areaTop;
    int areaRight;
    int areaBottom;
    int left;
    int top;
    int right;
    int bottom;

    if (!insp || !out || !insp->shown || !insp->has_mark)
        return 0;

    areaLeft = dx + insp->x;
    areaTop = dy + insp->y;
    areaRight = areaLeft + insp->w;
    areaBottom = areaTop + insp->h;

    left = areaLeft + insp->mark_x;
    top = areaTop + insp->mark_y;
    right = left + insp->mark_w;
    bottom = top + insp->mark_h;

    if (left < areaLeft) left = areaLeft;
    if (top < areaTop) top = areaTop;
    if (right > areaRight) right = areaRight;
    if (bottom > areaBottom) bottom = areaBottom;

    if (right - left < 1 || bottom - top < 1)
        return 0;

    /* No outward expansion: the ring sits *on* the element's box, the way
     * Chrome's own inspector draws it, so the mark and the element line up
     * exactly. */
    *out = uiRectMake(left, top, right - left, bottom - top);
    return 1;
}

int uiInspectPaint(const UiInspect* insp, UiPainter* painter, int dx, int dy)
{
    UiRect box;
    int border;

    if (!insp || !painter)
        return 0;

    if (!uiInspectMarkRect(insp, dx, dy, &box))
        return 0;

    /* Ring thickness: 1.5 DIP rounded, i.e. 2 device pixels at 100-125% and 3 at
     * 150%. Four integer rects instead of an antialiased stroke: a GDI+ stroke
     * on a 2.5 px pen smears over ~4 px of edge, which is what read as "too
     * thick". */
    border = (inspScale(insp, 3) + 1) / 2;

    if (border < 1)
        border = 1;

    if (border * 2 >= box.w || border * 2 >= box.h) {
        uiFillRect(painter, box, INSPECT_BORDER_ARGB);
        return 1;
    }

    uiFillRect(painter, box, INSPECT_FILL_ARGB);

    uiFillRect(painter, uiRectMake(box.x, box.y, box.w, border), INSPECT_BORDER_ARGB);
    uiFillRect(painter, uiRectMake(box.x, box.y + box.h - border, box.w, border),
               INSPECT_BORDER_ARGB);
    uiFillRect(painter, uiRectMake(box.x, box.y + border, border, box.h - border * 2),
               INSPECT_BORDER_ARGB);
    uiFillRect(painter, uiRectMake(box.x + box.w - border, box.y + border, border,
                                   box.h - border * 2),
               INSPECT_BORDER_ARGB);

    return 1;
}

/* State changes ask the shell for a repaint; the mark has no window of its own
 * to invalidate. */
static void inspectInvalidate(UiInspect* insp)
{
    if (insp && insp->parent)
        InvalidateRect(insp->parent, NULL, FALSE);
}

int uiInspectInit(UiInspect* insp, HWND parent, UiTheme* theme)
{
    if (!insp)
        return 0;

    memset(insp, 0, sizeof(*insp));
    insp->parent = parent;
    insp->theme = theme;

    agbLog(AGB_LOG_SHELL, "inspect overlay: layer in the shell surface (no window)");
    return 1;
}

void uiInspectDestroy(UiInspect* insp)
{
    if (!insp)
        return;

    memset(insp, 0, sizeof(*insp));
}

void uiInspectSetContentRect(UiInspect* insp, int x, int y, int w, int h)
{
    if (!insp)
        return;

    insp->x = x;
    insp->y = y;
    insp->w = w > 0 ? w : 1;
    insp->h = h > 0 ? h : 1;

    if (insp->has_mark)
        inspectInvalidate(insp);
}

void uiInspectSetMark(UiInspect* insp, int x, int y, int w, int h, const char* label)
{
    if (!insp)
        return;

    insp->has_mark = 1;
    insp->mark_x = x;
    insp->mark_y = y;
    insp->mark_w = w;
    insp->mark_h = h;

    if (label)
        _snprintf(insp->label, sizeof(insp->label) - 1, "%s", label);
    else
        insp->label[0] = 0;
    insp->label[sizeof(insp->label) - 1] = 0;

    insp->shown = 1;
    inspectInvalidate(insp);
}

void uiInspectClear(UiInspect* insp)
{
    if (!insp)
        return;

    insp->has_mark = 0;
    insp->label[0] = 0;
    inspectInvalidate(insp);
}

void uiInspectShow(UiInspect* insp, int show)
{
    if (!insp)
        return;

    if (insp->shown == (show ? 1 : 0))
        return;

    insp->shown = show ? 1 : 0;
    inspectInvalidate(insp);
}

int uiInspectIsShown(const UiInspect* insp)
{
    return insp ? insp->shown : 0;
}

void uiInspectRefresh(UiInspect* insp)
{
    if (!insp || !insp->shown)
        return;

    inspectInvalidate(insp);
}

/* Kept for callers that used to invalidate the control under the old box: the
 * page is a layer now, so the shell repaints the whole area once. */
void uiInspectSetTarget(UiInspect* insp, HWND target)
{
    if (!insp)
        return;

    insp->target = target;
}
