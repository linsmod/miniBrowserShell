/*
 * ui_input.h - where an input event goes, as data.
 *
 * Today six windows receive input and the Win32 z-order decides the winner (see
 * docs/design-input-routing.md): the shell window (chrome), the framebuffer page
 * host, the find bar, the tab search popup, the app menu popup and the status
 * bubble. This module is the decision those windows should be asking instead:
 *
 *   surface stack -> chrome hit test -> page -> nothing
 *
 * It is pure logic (no window calls), so the order can be asserted headlessly
 * while the windows are still separate; wiring lands with the single-window
 * compositor (B3b in that document).
 */

#ifndef AGAVE_UI_INPUT_H
#define AGAVE_UI_INPUT_H

#include "ui_chrome.h"
#include "ui_event.h"     /* UiPointerEvent, UI_MOD_* */

/* UiPointerEvent -> UiMouseEvent, the shape ui_chrome and the widgets take
 * (ui_widgets.h). Two business types, so nothing about the platform leaks;
 * the mapping is here because this module already is the input adapter.
 * Wheel and leave have no chrome meaning (returns 0). */
int uiMouseEventFromPointer(const UiPointerEvent* in, UiMouseEvent* out);

/* Where the event goes. */
typedef enum {
    UI_INPUT_TARGET_NONE = 0, /* outside every area (the shell-owned frame strip) */
    UI_INPUT_TARGET_CHROME,   /* hit->part says which component */
    UI_INPUT_TARGET_PAGE,     /* hit->page_x / page_y are page-local */
    UI_INPUT_TARGET_SURFACE,  /* a popup above the page owns the pointer */
    UI_INPUT_TARGET_BLOCKED   /* a modal surface swallows it */
} UiInputTarget;

typedef struct {
    int target;    /* UiInputTarget */
    int part;      /* UiPart when target == CHROME, else UI_PART_NONE */
    int surface;   /* UiFocusSurface when target == SURFACE / BLOCKED, else -1 */
    int page_x;    /* page-local coordinates when target == PAGE */
    int page_y;
} UiInputHit;

/* The hit chain above, for a client point. `page` is the page rect in client
 * coordinates (the shell passes chrome->content). Results are always written,
 * so `out` never keeps a stale target. */
void uiInputHitTest(UiChrome* chrome, UiRect page, int x, int y,
                    UiInputHit* out);

#endif /* AGAVE_UI_INPUT_H */
