/*
 * shell_tabsearch.h - orchestration for the tab search content
 * (ui_tabsearch.c) on a popup carrier (platform_win32.c, P4d).
 *
 * Same split as the menu and the dialog: the content measures, paints and
 * decides; the carrier is a window; this module knows when the popup opens,
 * what dismisses it, where the caret-blink clock comes from and how the
 * shell's forwarded keys reach the content.
 *
 * The tab search is the one popup that never takes activation: the carrier is
 * WS_EX_NOACTIVATE and the keyboard stays with the shell, which translates
 * keys and IME and calls shellTabSearchKey/Ime here.
 */

#ifndef AGAVE_SHELL_TABSEARCH_H
#define AGAVE_SHELL_TABSEARCH_H

#include <windows.h>

#include "ui_tabsearch.h"   /* items, callbacks, key/IME entry points */
#include "ui_theme.h"

/* Shows the content anchored at screen (x, y) and returns immediately (1 on
 * screen, 0 failed). The caller keeps ownership of the snapshot. */
int  shellTabSearchOpen(HWND owner, const UiTheme* theme,
                        const UiTabSearchItem* items, int count,
                        const UiTabSearchCallbacks* callbacks, int x, int y);

/* The model changed while the popup is open. */
void shellTabSearchRefresh(const UiTabSearchItem* items, int count);

/* Closes the popup and its carrier (Escape / activation / minimize). */
void shellTabSearchClose(void);
int  shellTabSearchIsOpen(void);

/* Headless hook: the carrier's last painted surface (top-down 32bpp
 * premultiplied ARGB). Returns 0 before the first render. */
int  shellTabSearchSurface(const unsigned char** bits, int* width, int* height);

/* Keyboard / IME / text / wheel from the shell's loop (the popup is never
 * focused). Each one repaints the carrier when the content says it changed. */
void shellTabSearchKey(const UiKeyEvent* event);
void shellTabSearchIme(int phase, const char* utf8, int committed);
void shellTabSearchInsertText(const char* utf8);
void shellTabSearchComposition(const char* utf8, int commit);
void shellTabSearchWheel(int delta);

#endif /* AGAVE_SHELL_TABSEARCH_H */
