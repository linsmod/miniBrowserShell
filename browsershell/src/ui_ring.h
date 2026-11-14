/*
 * ui_ring.h - a focus ring as data, plus the one walk that steps through it.
 *
 * A ring is an ordered list of stops. The chrome has one (tab search, new tab,
 * back/forward/reload, address, menu) that intentionally runs off its ends: the
 * page is the next node and the shell decides. The find bar has another that
 * wraps inside the bar, so Tab never leaks between the two.
 *
 * The walker is pure: it takes the current stop, an anchor for when nothing is
 * focused, and the direction. The caller owns the state and the repaint.
 */

#ifndef AGAVE_UI_RING_H
#define AGAVE_UI_RING_H

#include "ui_widgets.h"

typedef struct {
    const int* order;              /* UiPart stops, in walk order */
    int        count;

    /* 1 = stay inside the ring (wrap); 0 = run off an end and report
     * UI_PART_NONE so the caller can hand focus to the page. */
    int        wrap;

    /* Where to start when neither the current stop nor the caller's anchor is
     * in the ring. UI_PART_NONE = start outside the ring (before the first stop
     * going forward, after the last going backward). */
    int        empty_anchor_forward;
    int        empty_anchor_backward;
} UiRing;

/* 1 = the stop can take focus right now (buttons can be hidden or disabled). */
typedef int (*UiRingVisibleFn)(void* user, int part);

/* The stop a step would land on, or UI_PART_NONE when the walk left the ring.
 * Does not modify anything. */
int uiRingStep(const UiRing* ring, UiRingVisibleFn visible, void* user,
               int current, int anchor, int forward);

/* Paints the keyboard ring inside `rect`: 2 DIP inset, rounded like a tab, 2 px
 * stroke. (dx,dy) is the overlay origin offset for the surfaces that paint into
 * their own window (the find bar, the status bubble); pass 0,0 for the chrome. */
void uiRingPaint(UiPainter* painter, const UiTheme* theme, UiRect rect, int dx,
                 int dy);

#endif /* AGAVE_UI_RING_H */
