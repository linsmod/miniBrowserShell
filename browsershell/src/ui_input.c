/*
 * ui_input.c - pointer messages become UiPointerEvent, and a point becomes a
 * target (see ui_input.h and docs/design-input-routing.md).
 *
 * This file is the platform adapter: it is the one ui_* module that reads WM_*
 * / MK_* constants. Everything it does with them is arithmetic, so the mapping
 * can be asserted in --ui-shot without a mouse.
 */

#include <windows.h>

#include "ui_input.h"

int uiInputEventFromMouse(unsigned msg, unsigned keys, int alt, int x, int y,
                          int wheelDelta, UiPointerEvent* out)
{
    int kind = UI_POINTER_NONE;
    int button = 0;

    if (!out)
        return 0;

    switch (msg) {
    case WM_MOUSEMOVE:      kind = UI_POINTER_MOVE;   break;
    case WM_LBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 1; break;
    case WM_LBUTTONUP:      kind = UI_POINTER_UP;     button = 1; break;
    case WM_LBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 1; break;
    case WM_RBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 2; break;
    case WM_RBUTTONUP:      kind = UI_POINTER_UP;     button = 2; break;
    case WM_RBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 2; break;
    case WM_MBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 3; break;
    case WM_MBUTTONUP:      kind = UI_POINTER_UP;     button = 3; break;
    case WM_MBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 3; break;
    case WM_MOUSEWHEEL:     kind = UI_POINTER_WHEEL;  break;
    default:
        return 0;
    }

    if (!out)
        return 0;

    out->kind = kind;
    out->button = button;
    out->mods = 0;
    if (keys & MK_CONTROL)
        out->mods |= UI_MOD_CTRL;
    if (keys & MK_SHIFT)
        out->mods |= UI_MOD_SHIFT;
    if (alt)
        out->mods |= UI_MOD_ALT;
    out->x = x;
    out->y = y;
    out->wheel = (kind == UI_POINTER_WHEEL) ? wheelDelta / WHEEL_DELTA : 0;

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
