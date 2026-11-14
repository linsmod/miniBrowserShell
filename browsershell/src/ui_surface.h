/*
 * ui_surface.h - which popup owns the keyboard, in what order, and where focus
 * goes when it closes.
 *
 * Pure bookkeeping: no window, no input, no paint. The menu and the tab search
 * run their own windows today; this is the stack they move onto (see
 * docs/design-surface-manager.md). A surface is declared once with its kind and
 * flags, then opened/closed as the user acts.
 *
 * The stack is what makes dismissal order data instead of if-chains: Escape
 * closes the top, closing a menu closes its submenus with it, and the surface
 * underneath resumes with the focus token it was opened from.
 */

#ifndef AGAVE_UI_SURFACE_H
#define AGAVE_UI_SURFACE_H

#include "ui_focus.h"

#define UI_SURFACE_MAX 8

typedef enum {
    UI_SURFACE_KIND_MAIN = 0,   /* the chrome; always at the bottom */
    UI_SURFACE_KIND_PANEL,      /* coexists, never takes activation (find) */
    UI_SURFACE_KIND_POPUP,      /* takes keyboard/mouse, closes on an outside click */
    UI_SURFACE_KIND_MODAL,      /* also blocks input to the surfaces below */
    UI_SURFACE_KIND_HUD         /* never takes focus (status bubble, inspect) */
} UiSurfaceKind;

/* Declare flags. */
#define UI_SURFACE_BLOCKS_ACCELS 0x1u   /* app shortcuts do not reach the shell
                                         * while this surface is on top */

typedef struct {
    int          surface;
    UiFocusToken restore;      /* what the surface above was showing */
} UiSurfaceEntry;

typedef struct {
    UiSurfaceEntry stack[UI_SURFACE_MAX];
    int            depth;

    /* Declared once (uiSurfaceInit / uiSurfaceDeclare). */
    unsigned char kind[UI_FOCUS_SURFACE_COUNT];
    unsigned char flags[UI_FOCUS_SURFACE_COUNT];
} UiSurfaceManager;

void uiSurfaceInit(UiSurfaceManager* m);

/* Kind + flags for a surface. Declared once, before any open. */
void uiSurfaceDeclare(UiSurfaceManager* m, int surface, int kind, unsigned flags);

/* Push a POPUP/MODAL surface. `restore` is what uiFocusSave() returned before
 * the open. Returns 0 when the surface is not a popup/modal, is already open,
 * or the stack is full. */
int  uiSurfaceOpen(UiSurfaceManager* m, int surface, UiFocusToken restore);

/* Pop down to and including `surface` (so closing a menu also closes the
 * submenu opened from it). Returns 1 and the restore token stored at open when
 * the surface was on the stack. */
int  uiSurfaceClose(UiSurfaceManager* m, int surface, UiFocusToken* out_restore);

int  uiSurfaceTop(const UiSurfaceManager* m);     /* CHROME when the stack is empty */
int  uiSurfaceDepth(const UiSurfaceManager* m);
int  uiSurfaceIsOpen(const UiSurfaceManager* m, int surface);

/* 1 = input for `surface` is blocked by a modal surface above it. */
int  uiSurfaceBlocksMouse(const UiSurfaceManager* m, int surface);

/* 1 = at least one surface above `surface` blocks app shortcuts. */
int  uiSurfaceBlocksAccels(const UiSurfaceManager* m, int surface);

#endif /* AGAVE_UI_SURFACE_H */
