/*
 * ui_ring.c - the ring walk.
 *
 * One implementation for both rings: the only differences are the stop list,
 * whether the walk wraps, and where an empty ring starts. Keeping it in one
 * place is what makes adding a per-surface ring (menu, tab search, dialogs)
 * a data change instead of another hand-written cycle.
 */

#include "ui_ring.h"

int uiRingStep(const UiRing* ring, UiRingVisibleFn visible, void* user,
               int current, int anchor, int forward)
{
    int count;
    int start = -1;
    int i;
    int step;

    if (!ring || !ring->order || ring->count <= 0)
        return UI_PART_NONE;

    count = ring->count;

    /* The focused stop wins; the caller's anchor is the fallback (Tab leaving
     * the native address field arrives with an anchor and no current stop). */
    if (current == UI_PART_NONE)
        current = anchor;
    if (current == UI_PART_NONE)
        current = forward ? ring->empty_anchor_forward : ring->empty_anchor_backward;

    for (i = 0; i < count; ++i) {
        if (ring->order[i] == current) {
            start = i;
            break;
        }
    }

    i = (start >= 0) ? start : (forward ? -1 : count);

    for (step = 0; step < count; ++step) {
        i += forward ? 1 : -1;

        if (ring->wrap) {
            if (i < 0)
                i = count - 1;
            else if (i >= count)
                i = 0;
        } else if (i < 0 || i >= count) {
            break;
        }

        if (!visible || visible(user, ring->order[i]))
            return ring->order[i];
    }

    return UI_PART_NONE;
}

void uiRingPaint(UiPainter* painter, const UiTheme* theme, UiRect rect, int dx,
                 int dy)
{
    int inset;

    if (!painter || !theme)
        return;

    inset = uiThemeScale(theme, 2);
    rect = uiRectMake(rect.x + dx + inset, rect.y + dy + inset,
                      rect.w - inset * 2, rect.h - inset * 2);

    if (rect.w <= 0 || rect.h <= 0)
        return;

    uiStrokeRoundRect(painter, rect, uiThemeScale(theme, 8), theme->focus_ring,
                      2.0f);
}
