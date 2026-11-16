/*
 * shell_menu.h - orchestration for the menu content (ui_menu.c) on a popup
 * carrier (platform_win32.c, P4d).
 *
 * The menu is content, not a window: ui_menu.c owns layout, painting and the
 * key/click semantics; the platform owns the owned-popup window, its capture,
 * focus and layered presentation. This module is the shell's half - when a
 * menu is up, who dismisses it, and where the choice lands.
 *
 * One non-modal menu at a time. The choice is never delivered on the stack
 * that dismissed it: the carrier posts UI_MENU_MSG_DONE to the owner window,
 * and the shell runs the completion there (a click handler must not destroy
 * the window it is running on).
 */

#ifndef AGAVE_SHELL_MENU_H
#define AGAVE_SHELL_MENU_H

#include <windows.h>

#include "ui_menu.h"

/* The owner window receives this when a menu finished; wParam is the chosen id
 * (0, a command id, or UI_MENU_REOPEN). The shell answers it with
 * shellMenuDeliver(). */
#define UI_MENU_MSG_DONE (WM_APP + 0x71)
/* A right-click dismissal asks the caller to re-open at the same point. */
#define UI_MENU_REOPEN (-1)
/* Posted to the carrier by the AGB_TEST_MENU_PICK hook: choose a row without
 * a real mouse. */
#define UI_MENU_MSG_PICK (WM_APP + 0x72)

/* Shows `root` anchored at screen (x, y) and returns immediately (1 shown,
 * 0 failed). `done(ctx, id)` runs once, from the owner's UI_MENU_MSG_DONE
 * turn. `align` picks which panel edge sits at the anchor: LEFT for context
 * menus at the pointer, RIGHT for the app menu under the toolbar button. */
int  shellMenuShow(const UiTheme* theme, const UiMenu* root, int x, int y,
                   UiMenuAlign align, HWND owner,
                   void (*done)(void* ctx, int id), void* ctx);

/* Closes the menu without a choice (Escape / test teardown). */
void shellMenuCancel(void);

/* Runs the completion recorded at show time (the owner's DONE turn). */
void shellMenuDeliver(int id);

/* Test hook: pick the row whose command id is `id`, exactly as a click on it
 * would. Returns 1 when a menu was up and the row was reachable. */
int  shellMenuPick(int id);

/* Screen point of the right click that dismissed the last menu with
 * UI_MENU_REOPEN: the click was captured by the carrier, so it never reached
 * the window below, and "right click twice" means show + show. */
void shellMenuReopenPoint(POINT* out);

#endif /* AGAVE_SHELL_MENU_H */
