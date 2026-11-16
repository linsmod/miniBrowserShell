/*
 * ui_input.h - where an input event goes, as data.
 *
 * One point, one answer. The shell window holds the page, the chrome, the find
 * card and the status bubble (B7 P2/P3), so most of what used to be decided by
 * the Win32 z-order between six windows is a question about rectangles now.
 * The two popups that still have windows of their own (menu, tab search, P4) do
 * not take part: their capture delivers their clicks to themselves first. This
 * module is the decision the shell must ask instead:
 *
 *   surface stack -> chrome hit test -> page -> nothing

 * It is pure logic (no window calls), so the order can be asserted headlessly.
 * Since P3c (docs/task-platform-boundary.md) this chain *is* the router: the
 * shell's pointer callback asks it once per event and dispatches on the answer,
 * so there is no second set of rectangle tests on the wire. The popup windows
 * still exist (P4 merges them), and their capture is what keeps a click on them
 * from reaching the shell at all.
 */

#ifndef AGAVE_UI_INPUT_H
#define AGAVE_UI_INPUT_H

#include "ui_chrome.h"
#include "ui_event.h"     /* UiPointerEvent, UI_MOD_* */

/* UiPointerEvent -> UiMouseEvent, the shape ui_chrome and the widgets take
 * (ui_widgets.h). Two business types, so nothing about the platform leaks;
 * the mapping is here because this module already is the input adapter.
 * Move, press, release and leave have a chrome shape; a double click or the
 * wheel does not (returns 0) - the route decides who gets those, not this. */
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
