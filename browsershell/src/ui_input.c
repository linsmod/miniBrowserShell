/*
 * ui_input.c - where a pointer event goes and which shape the chrome takes it
 * in (see ui_input.h and docs/design-input-routing.md).
 *
 * Pure logic only: the platform layer turns messages into UiPointerEvent
 * (docs/task-platform-boundary.md, P3), and this file never sees a WM_*.
 */

#include "ui_input.h"

int uiMouseEventFromPointer(const UiPointerEvent* in, UiMouseEvent* out)
{
    if (!in || !out)
        return 0;

    switch (in->kind) {
    case UI_POINTER_MOVE:  out->type = UI_MOUSE_MOVE;  break;
    case UI_POINTER_DOWN:  out->type = UI_MOUSE_DOWN;  break;
    case UI_POINTER_UP:    out->type = UI_MOUSE_UP;    break;
    case UI_POINTER_LEAVE: out->type = UI_MOUSE_LEAVE; break;

    /* The chrome has nothing to say about a double click or the wheel; the
     * page (and the tab strip, through the shell) handle those. */
    default:
        return 0;
    }

    out->x = in->x;
    out->y = in->y;
    return 1;
}

void uiInputHitTest(UiChrome* chrome, UiRect page, int x, int y,
                    UiInputHit* out)
{
    int top;
    UiPart part;

    if (!out)
        return;

    out->target = UI_INPUT_TARGET_NONE;
    out->part = UI_PART_NONE;
    out->surface = -1;
    out->page_x = 0;
    out->page_y = 0;

    if (!chrome)
        return;

    /* A popup/modal above the chrome owns the pointer before anything below it:
     * its own window holds capture today, and a modal takes the click even
     * where its rect is not (that is what "modal" buys). */
    top = uiSurfaceTop(&chrome->surfaces);

    if (top != UI_FOCUS_SURFACE_CHROME) {
        out->surface = top;
        out->target = uiSurfaceBlocksMouse(&chrome->surfaces,
                                           UI_FOCUS_SURFACE_CHROME)
                          ? UI_INPUT_TARGET_BLOCKED
                          : UI_INPUT_TARGET_SURFACE;
        return;
    }

    /* Chrome wins over the page: it is painted above, and the find bar floats
     * inside the page rect but belongs to the chrome (uiFindBarHit). */
    part = uiChromeHitTest(chrome, x, y);

    /* The status bubble is a HUD the chrome paints over the page, not a
     * control: it never took the pointer, so the point stays the page's. */
    if (part == UI_PART_STATUS)
        part = UI_PART_NONE;

    if (part != UI_PART_NONE) {
        out->target = UI_INPUT_TARGET_CHROME;
        out->part = part;
        return;
    }

    if (page.w > 0 && page.h > 0 &&
        x >= page.x && x < page.x + page.w &&
        y >= page.y && y < page.y + page.h) {
        out->target = UI_INPUT_TARGET_PAGE;
        out->page_x = x - page.x;
        out->page_y = y - page.y;
        return;
    }

    /* Neither: the shell-owned frame strip that keeps the resize border alive. */
}
