/*
 * ui_surface.c - the activation stack.
 */

#include "ui_surface.h"

#include <string.h>

void uiSurfaceInit(UiSurfaceManager* m)
{
    if (!m)
        return;

    memset(m, 0, sizeof(*m));
    m->depth = 0;

    /* Undeclared surfaces are HUDs: uiSurfaceOpen() refuses them until the shell
     * says what they are. */
    {
        int i;

        for (i = 0; i < UI_FOCUS_SURFACE_COUNT; ++i)
            m->kind[i] = UI_SURFACE_KIND_HUD;
    }

    m->kind[UI_FOCUS_SURFACE_CHROME] = UI_SURFACE_KIND_MAIN;
    m->kind[UI_FOCUS_SURFACE_FIND] = UI_SURFACE_KIND_PANEL;
}

void uiSurfaceDeclare(UiSurfaceManager* m, int surface, int kind, unsigned flags)
{
    if (!m || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return;

    m->kind[surface] = (unsigned char)kind;
    m->flags[surface] = (unsigned char)flags;
}

static int surfaceKind(const UiSurfaceManager* m, int surface)
{
    if (!m || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return UI_SURFACE_KIND_HUD;

    return m->kind[surface];
}

int uiSurfaceOpen(UiSurfaceManager* m, int surface, UiFocusToken restore)
{
    int kind;

    if (!m || surface < 0 || surface >= UI_FOCUS_SURFACE_COUNT)
        return 0;

    kind = surfaceKind(m, surface);

    if (kind != UI_SURFACE_KIND_POPUP && kind != UI_SURFACE_KIND_MODAL)
        return 0;

    if (m->depth >= UI_SURFACE_MAX || uiSurfaceIsOpen(m, surface))
        return 0;

    m->stack[m->depth].surface = surface;
    m->stack[m->depth].restore = restore;
    ++m->depth;

    return 1;
}

int uiSurfaceClose(UiSurfaceManager* m, int surface, UiFocusToken* out_restore)
{
    int i;

    if (!m)
        return 0;

    for (i = m->depth - 1; i >= 0; --i) {
        if (m->stack[i].surface == surface)
            break;
    }

    if (i < 0)
        return 0;

    if (out_restore)
        *out_restore = m->stack[i].restore;

    /* Pop the surface and everything above it: closing a menu closes the
     * submenu that was opened from it. */
    m->depth = i;

    return 1;
}

int uiSurfaceTop(const UiSurfaceManager* m)
{
    if (!m || m->depth <= 0)
        return UI_FOCUS_SURFACE_CHROME;

    return m->stack[m->depth - 1].surface;
}

int uiSurfaceDepth(const UiSurfaceManager* m)
{
    return m ? m->depth : 0;
}

int uiSurfaceIsOpen(const UiSurfaceManager* m, int surface)
{
    int i;

    if (!m)
        return 0;

    for (i = 0; i < m->depth; ++i) {
        if (m->stack[i].surface == surface)
            return 1;
    }

    return 0;
}

int uiSurfaceBlocksMouse(const UiSurfaceManager* m, int surface)
{
    int i;
    int start = -1;

    if (!m)
        return 0;

    /* When the surface is not on the stack it is below it (the chrome). */
    for (i = 0; i < m->depth; ++i) {
        if (m->stack[i].surface == surface) {
            start = i;
            break;
        }
    }

    for (i = start + 1; i < m->depth; ++i) {
        if (surfaceKind(m, m->stack[i].surface) == UI_SURFACE_KIND_MODAL)
            return 1;
    }

    return 0;
}

int uiSurfaceBlocksAccels(const UiSurfaceManager* m, int surface)
{
    int i;
    int start = -1;

    if (!m)
        return 0;

    for (i = 0; i < m->depth; ++i) {
        if (m->stack[i].surface == surface) {
            start = i;
            break;
        }
    }

    for (i = start + 1; i < m->depth; ++i) {
        int s = m->stack[i].surface;

        if (s >= 0 && s < UI_FOCUS_SURFACE_COUNT && (m->flags[s] & UI_SURFACE_BLOCKS_ACCELS))
            return 1;
    }

    return 0;
}
