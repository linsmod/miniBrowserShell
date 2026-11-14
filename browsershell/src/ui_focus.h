/*
 * ui_focus.h - which surface owns the keyboard, and where the ring sits in it.
 *
 * Today there are two rings in one window: the chrome's (toolbar, tab strip)
 * and the find bar's. They never hand focus to each other, but they must not
 * forget it either: stepping back into a surface restores the stop it had.
 *
 * This is the seam the dialog work grows on. A surface is a ring plus a focus
 * memory; the manager owns the active one. Activating another surface keeps the
 * old one's memory intact, which is exactly what "close the dialog, focus goes
 * back where it was" needs.
 */

#ifndef AGAVE_UI_FOCUS_H
#define AGAVE_UI_FOCUS_H

#include "ui_ring.h"

typedef enum {
    UI_FOCUS_SURFACE_CHROME = 0,   /* toolbar + tab strip */
    UI_FOCUS_SURFACE_FIND,         /* the find bar overlay */
    UI_FOCUS_SURFACE_COUNT
} UiFocusSurface;

typedef struct {
    const UiRing* ring;
    int last;                      /* focus memory: the stop last focused here */
} UiFocusSurfaceState;

typedef struct {
    UiFocusSurfaceState surface[UI_FOCUS_SURFACE_COUNT];
    int active;                    /* UiFocusSurface */
} UiFocus;

void uiFocusInit(UiFocus* focus, const UiRing* chrome_ring, const UiRing* find_ring);

/* The focused stop in the active surface, or UI_PART_NONE. */
int  uiFocusCurrent(const UiFocus* focus);
int  uiFocusActive(const UiFocus* focus);

/* Step `surface`'s ring and make it the active surface. Returns the new stop
 * (UI_PART_NONE when the walk left the ring). */
int  uiFocusStepFrom(UiFocus* focus, int surface, int anchor, int forward,
                     UiRingVisibleFn visible, void* user);

/* Drop the active surface's focus memory (Escape, or the shell taking the
 * keyboard away). */
void uiFocusClear(UiFocus* focus);

#endif /* AGAVE_UI_FOCUS_H */
