/*
 * ui_focus.c - the surface focus memory and the ring step that feeds it.
 */

#include "ui_focus.h"

#include <string.h>

void uiFocusInit(UiFocus* focus, const UiRing* chrome_ring, const UiRing* find_ring)
{
    int i;

    if (!focus)
        return;

    memset(focus, 0, sizeof(*focus));

    for (i = 0; i < UI_FOCUS_SURFACE_COUNT; ++i)
        focus->surface[i].last = UI_PART_NONE;

    focus->surface[UI_FOCUS_SURFACE_CHROME].ring = chrome_ring;
    focus->surface[UI_FOCUS_SURFACE_FIND].ring = find_ring;
    focus->active = UI_FOCUS_SURFACE_CHROME;
}

void uiFocusSetRing(UiFocus* focus, int surface, const UiRing* ring)
{
    if (!focus || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return;

    focus->surface[surface].ring = ring;
}

int uiFocusCurrent(const UiFocus* focus)
{
    if (!focus || focus->active < 0 || focus->active >= UI_FOCUS_SURFACE_COUNT)
        return UI_PART_NONE;

    return focus->surface[focus->active].last;
}

int uiFocusActive(const UiFocus* focus)
{
    return focus ? focus->active : UI_FOCUS_SURFACE_CHROME;
}

void uiFocusActivate(UiFocus* focus, int surface)
{
    if (!focus || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return;

    focus->active = surface;
}

int uiFocusStepFrom(UiFocus* focus, int surface, int anchor, int forward,
                    UiRingVisibleFn visible, void* user)
{
    UiFocusSurfaceState* state;
    int next;

    if (!focus || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return UI_PART_NONE;

    state = &focus->surface[surface];

    if (!state->ring)
        return UI_PART_NONE;

    /* Switching surfaces keeps the old one's memory: that is the whole point. */
    focus->active = surface;

    next = uiRingStep(state->ring, visible, user, state->last, anchor, forward);
    state->last = next;

    return next;
}

void uiFocusClear(UiFocus* focus)
{
    if (!focus || focus->active < 0 || focus->active >= UI_FOCUS_SURFACE_COUNT)
        return;

    focus->surface[focus->active].last = UI_PART_NONE;
}

UiFocusToken uiFocusSave(const UiFocus* focus)
{
    UiFocusToken token;

    token.surface = uiFocusActive(focus);
    token.part = uiFocusCurrent(focus);

    return token;
}

void uiFocusRestore(UiFocus* focus, UiFocusToken token)
{
    if (!focus || token.surface < 0 || token.surface >= UI_FOCUS_SURFACE_COUNT)
        return;

    focus->active = token.surface;
    focus->surface[token.surface].last = token.part;
}
