/*
 * ui_tabsearch.[ch] - Chrome's "Search tabs" popup (Ctrl+Shift+A).
 *
 * A layered top-level popup that lists the open tabs and the recently closed
 * ones in a filter field (typed query + caret), with a scrollbar when the list
 * is taller than the popup. Tab/Shift+Tab walk an internal focus ring (field,
 * item, the item's close chip, next item, ...); up/down move between items only,
 * and mouse hover is visual only. It is deliberately *not* modal: the popup takes
 * the mouse (capture) so an outside click dismisses it, while the keyboard stays
 * with the shell, which forwards WM_CHAR / WM_KEYDOWN to uiTabSearchKey().
 *
 * The caller owns the data: it hands over a snapshot array (open tabs first,
 * then recently closed) whenever the model changes, and gets callbacks for
 * "activate tab" / "close tab" / "reopen closed tab".
 */

#ifndef AGAVE_UI_TABSEARCH_H
#define AGAVE_UI_TABSEARCH_H

#include <windows.h>

#include "ui_event.h"     /* UiKeyEvent */
#include "ui_theme.h"
#include "ui_widgets.h"   /* UI_MAX_TABS */

/* open tabs + recently closed, both capped by UI_MAX_TABS */
#define UI_TABSEARCH_MAX_ITEMS (UI_MAX_TABS * 2)

enum {
    UI_TABSEARCH_OPEN = 0,     /* an open tab: activate / close it */
    UI_TABSEARCH_CLOSED = 1    /* a recently closed tab: reopen it */
};

typedef struct {
    char title[256];
    char url[512];
    int  kind;                /* UI_TABSEARCH_OPEN / UI_TABSEARCH_CLOSED */
    int  tab;                 /* model index for an open tab, -1 for a closed one */
    int  closed;              /* index into the recently-closed list, -1 otherwise */
    int  age_ms;              /* for the "2h ago" column */
} UiTabSearchItem;

typedef struct {
    void* user;
    /* `index` is the index into the snapshot array that was last handed over. */
    void (*activate)(void* user, int index);
    void (*close)(void* user, int index);
    /* The popup closed (Escape, outside click, activation, deactivation...).
     * Hosts use it to drop any "pressed" look the open button kept: the popup
     * holds the mouse, so the shell sees no mouse-up/move for it. */
    void (*closed)(void* user);

    /* Clipboard for the filter's copy/cut/paste: the popup has none of its own
     * and the platform layer owns CF_UNICODETEXT (P4 of the task doc). Get
     * answers the bytes copied and NUL-terminates; Set takes `bytes` of UTF-8. */
    int  (*clipboard_get)(void* user, char* utf8, int cap);
    void (*clipboard_set)(void* user, const char* utf8, int bytes);

    /* The IME candidate window at a screen point (the popup computes it from
     * its caret; the platform owns the ImmSetCompositionWindow call). */
    void (*ime_anchor)(void* user, int screen_x, int screen_y);
} UiTabSearchCallbacks;

/* Shows the popup anchored at screen (x, y), replacing any previous snapshot. */
int  uiTabSearchOpen(HWND owner, const UiTheme* theme,
                     const UiTabSearchItem* items, int count,
                     const UiTabSearchCallbacks* callbacks, int x, int y);

/* The model changed while the popup is open: swap the snapshot and re-filter.
 * Selection survives when the same item is still in the list. */
void uiTabSearchRefresh(const UiTabSearchItem* items, int count);

void uiTabSearchClose(void);
int  uiTabSearchIsOpen(void);

/* Headless hook: the popup's rendered surface (top-down 32bpp premultiplied
 * ARGB) from the last paint. Returns 0 before the first render. */
int  uiTabSearchSurface(const unsigned char** bits, int* width, int* height);

/* Keyboard from the shell's loop: a key press or typed text (ui_event.h). The
 * popup is never focused, so the shell forwards what it translated. */
void uiTabSearchKey(const UiKeyEvent* event);

/* IME from the shell's loop, already translated (P4c): a UiImePhase, the
 * composition text (NULL/empty = the user cleared it) and whether it commits.
 * The popup is never focused, so the candidate window is anchored to the
 * field's caret through the host's ime_anchor callback. */
void uiTabSearchIme(int phase, const char* utf8, int committed);

/* Insert UTF-8 at the caret through the same path typing and paste use (the
 * headless hook uses it too). */
void uiTabSearchInsertText(const char* utf8);

/* Drive the composition preview (commit = 0) or commit it (commit = 1) without
 * a real IME; the headless hook uses this. */
void uiTabSearchComposition(const char* utf8, int commit);

/* Wheel from the shell's loop (the layered popup is never focused, so the
 * wheel can land on the page instead of the list). delta is WHEEL_DELTA units. */
void uiTabSearchWheel(int delta);

#endif /* AGAVE_UI_TABSEARCH_H */
