/*
 * ui_tabsearch.h - Chrome's "Search tabs" popup, as content.
 *
 * This module knows nothing about a window: it owns the snapshot, the filter
 * field, the focus ring, the scroll model and the painting, and answers
 * already-translated UiPointerEvent / UiKeyEvent / UiImeEvent. It is
 * deliberately *not* modal: the carrier takes the mouse (an outside click
 * dismisses), while the keyboard stays with the shell, which forwards keys to
 * uiTabSearchKey(). The filter is the same offscreen UiTextEdit as the address
 * and find boxes, so selection, drag, clipboard and IME behave alike.
 *
 * The content measures itself and paints into a UiPainter; the layered popup
 * carrier, its capture and its caret-blink clock belong to the shell
 * (shell_tabsearch.h, P4d). The caller owns the data: it hands over a snapshot
 * array (open tabs first, then recently closed) whenever the model changes,
 * and gets callbacks for "activate tab" / "close tab" / "reopen closed tab".
 */

#ifndef AGAVE_UI_TABSEARCH_H
#define AGAVE_UI_TABSEARCH_H

#include "ui_event.h"     /* UiKeyEvent, UiImePhase */
#include "ui_paint.h"     /* UiPainter, UiRect */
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
     * its caret and the surface origin; the platform owns the
     * ImmSetCompositionWindow call). */
    void (*ime_anchor)(void* user, int screen_x, int screen_y);
} UiTabSearchCallbacks;

/* What one pointer event means for the carrier: repaint, or tear down (the
 * content already ran the business callback). */
typedef enum {
    UI_TABSEARCH_ACTION_NONE = 0,
    UI_TABSEARCH_ACTION_PAINT,
    UI_TABSEARCH_ACTION_CLOSE
} UiTabSearchAction;

/* Opens the content anchored at screen (x, y), replacing any previous snapshot.
 * `work_area` is the monitor rectangle the surface must stay inside (the
 * orchestration asks the platform; the content only clamps). Returns 1 when the
 * content is open. */
int  uiTabSearchOpen(const UiTheme* theme, const UiTabSearchItem* items,
                     int count, const UiTabSearchCallbacks* callbacks,
                     int x, int y, const UiRect* work_area);

/* The model changed while the popup is open: swap the snapshot and re-filter.
 * Selection survives when the same item is still in the list. */
void uiTabSearchRefresh(const UiTabSearchItem* items, int count);

/* Logical close: stops being open, runs cb.closed. The carrier teardown is the
 * orchestration's (it calls this when the popup must go away). */
void uiTabSearchClose(void);
int  uiTabSearchIsOpen(void);

/* The surface the content wants (panel plus its 2 px margin) and its screen
 * origin. The orchestration sizes its carrier with these. */
void uiTabSearchSize(int* width, int* height);
void uiTabSearchOrigin(int* x, int* y);

/* Paints the whole surface; the painter spans uiTabSearchSize(). */
void uiTabSearchPaint(UiPainter* painter);

/* Pointer in carrier client coordinates. The content owns hover, scrollbar
 * dragging, click-to-focus and the outside-click decision. */
UiTabSearchAction uiTabSearchPointer(const UiPointerEvent* event);

/* Caret blink phase: 1 when it flipped and the surface needs a repaint. */
int  uiTabSearchTick(void);

/* 1 when an internal state change wants a repaint; clears the flag. The
 * orchestration calls this after key / IME / wheel / text insertion, which do
 * not return an action. */
int  uiTabSearchTakeDirty(void);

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

/* Wheel from the shell's loop (the popup is never focused, so the wheel can
 * land on the page instead of the list). delta is WHEEL_DELTA units. */
void uiTabSearchWheel(int delta);

#endif /* AGAVE_UI_TABSEARCH_H */
