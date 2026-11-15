/*
 * ui_menu_host.h - the Win32 host for ui_menu: a layered popup, no modal loop.
 */
#ifndef AGAVE_UI_MENU_HOST_H
#define AGAVE_UI_MENU_HOST_H

#include "ui_menu.h"

/*
 * uiMenuHostShow shows `root` as a layered top-level popup anchored at screen
 * (x, y) and returns immediately (1 shown, 0 failed): the menu lives on its own
 * window and the shell keeps pumping. `done(ctx, id)` is called once from the
 * owner window's message handling with the chosen id: 0 when dismissed,
 * UI_MENU_REOPEN when a right click dismissed it.
 *
 * A right click never reaches the window below (the popup owns the capture), so
 * a caller that wants Chrome's "second right click re-opens it" asks
 * uiMenuHostReopenPoint() where that click was and replays it.
 *
 * `align` picks which panel edge sits at the anchor: LEFT for context menus at
 * the pointer, RIGHT for the app menu under the toolbar button.
 *
 * Only one menu may be up at a time; uiMenuHostCancel() closes it without a
 * choice (Escape / test teardown).
 */
int uiMenuHostShow(const UiTheme* theme, const UiMenu* root, int x, int y,
                   UiMenuAlign align, HWND owner,
                   void (*done)(void* ctx, int id), void* ctx);
void uiMenuHostCancel(void);

/*
 * The reopen sentinel: negative, so it can never collide with a command id.
 */
#define UI_MENU_REOPEN (-1)

/* Called by the owner when UI_MENU_MSG_DONE arrives: runs the completion. */
void uiMenuHostDeliver(int id);

/* Test hook: pick the row whose command id is `id`, exactly as a click on it
 * would. Returns 1 when a menu was up and the row was reachable. Set
 * AGB_TEST_MENU_PICK=<id> to have uiMenuHostShow do this by itself. */
int uiMenuHostPick(int id);

/* Screen point of the right click that dismissed the last menu with
 * UI_MENU_REOPEN. */
void uiMenuHostReopenPoint(POINT* out);

/* The owner window receives this when a menu finished; wParam is the chosen id
 * (0, a command id, or UI_MENU_REOPEN). */
#define UI_MENU_MSG_DONE (WM_APP + 0x71)

#endif /* AGAVE_UI_MENU_HOST_H */
