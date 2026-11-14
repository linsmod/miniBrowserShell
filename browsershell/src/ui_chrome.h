/*
 * ui_chrome.h - browser chrome composition: tab strip + toolbar + find bar +
 * status bar. The shell fills a UiChromeModel snapshot and forwards
 * layout/paint/mouse; commands come back as UI_CMD_* (same numeric IDs as the
 * old native buttons, so logs and WM_COMMAND handling stay compatible).
 */

#ifndef AGAVE_UI_CHROME_H
#define AGAVE_UI_CHROME_H

#include "ui_widgets.h"
#include "ui_focus.h"
#include "ui_surface.h"
#include "ui_toolbar.h"
#include "ui_findbar.h"
#include "ui_statusbar.h"
#include "ui_tabstrip.h"

/* Command IDs. main.c aliases ID_* to these; the numbers are the historical
 * WM_COMMAND IDs and must not change (menu handlers/probes grep them). */
#define UI_CMD_BACK       1001
#define UI_CMD_FORWARD    1002
#define UI_CMD_RELOAD     1003
#define UI_CMD_STOP       1004
#define UI_CMD_ADDRESS    1005
#define UI_CMD_GO         1006
#define UI_CMD_NEWTAB     1007
#define UI_CMD_MENU       1009
#define UI_CMD_FIND_EDIT  1010
#define UI_CMD_FIND_NEXT  1011
#define UI_CMD_FIND_PREV  1012
#define UI_CMD_FIND_CLOSE 1013
#define UI_CMD_MINIMIZE   1014
#define UI_CMD_MAXIMIZE   1015
#define UI_CMD_CLOSE_WINDOW 1016

typedef struct {
    void* user;
    void (*command)(void* user, int command_id);
    void (*activate_tab)(void* user, int index);
    void (*close_tab)(void* user, int index);
    void (*new_tab)(void* user);
    void (*tab_search)(void* user);
    /* A click landed on the address/find field chrome; 1 = address, 2 = find. */
    void (*focus_field)(void* user, int field);
} UiChromeCallbacks;

typedef struct UiChrome {
    UiTheme theme;
    UiChromeModel model;
    UiChromeCallbacks cb;

    int width;
    int height;
    /* Thin shell-owned strip around the page (device px), so the window's
     * resize border is reachable: the page is a child control that swallows the
     * mouse, and a cross-thread child cannot hand WM_NCHITTEST back. Two DIPs
     * cost no visible rendering area and keep the edge draggable; 0 when
     * maximized (no resize). Set by the shell. */
    int frame_border;
    int offscreen;          /* no native EDITs: paint field text ourselves */

    void* parent_hwnd;
    void* address_hwnd;
    void* find_hwnd;

    int focus_field;        /* 0 none, 1 address, 2 find */
    UiFocus focus;          /* the ring position, per surface */
    UiSurfaceManager surfaces;  /* which popup owns the keyboard, in order */
    int hover_part;         /* UiPart */
    int mouse_inside;

    /* Union of the chrome areas whose pixels the last uiChromeMouse() changed.
     * The shell turns this into one InvalidateRect() instead of repainting the
     * whole window on every mouse move (the chrome is HTCLIENT, so WM_MOUSEMOVE
     * used to change hover state with nothing invalidated at all). */
    UiRect dirty;
    int    dirty_pending;

    /* Hover fades. `animate` is 0 for offscreen/headless paints, which then
     * snap to the target (so a shot shows the settled state). */
    int      animate;
    int      animating;
    unsigned anim_now;

    UiTabStrip tabstrip;
    UiToolbar toolbar;
    UiFindBar findbar;
    UiStatusBar statusbar;

    /* Title-bar controls, drawn at the top-right of the tab strip. The tab
     * layout reserves their width so a shrinking tab never runs under them. */
    UiButton win_min;
    UiButton win_max;
    UiButton win_close;

    UiRect content;
    UiRect address_edit;    /* where the native EDIT goes */
    UiRect find_edit;
} UiChrome;

void uiChromeInit(UiChrome* chrome, UiThemeKind kind, unsigned dpi,
                  int offscreen, const UiChromeCallbacks* callbacks);
void uiChromeFree(UiChrome* chrome);
void uiChromeSetDpi(UiChrome* chrome, unsigned dpi);
void uiChromeSetNative(UiChrome* chrome, void* parent, void* address, void* find);
void uiChromeSetFocusField(UiChrome* chrome, int field);

/* Popup surfaces (docs/design-surface-manager.md, S3). The popup window still
 * owns drawing and keys; the manager records that it is on top and whose focus
 * token the surface was opened from. Closing is idempotent. */
int uiChromePopupOpen(UiChrome* chrome, int surface);
int uiChromePopupClose(UiChrome* chrome, int surface);
int uiChromePopupIsOpen(const UiChrome* chrome, int surface);
int uiChromePopupTop(const UiChrome* chrome);

/* Deferred close of one tab: the strip paints it collapsing and reports the end
 * on a tick, the shell then removes it. */
void uiChromeBeginCloseTab(UiChrome* chrome, int index, int fill);
int  uiChromeCloseFinished(const UiChrome* chrome);
void uiChromeEndCloseTab(UiChrome* chrome);

/* Hover fades are time based: tick while animating, settle when not. The shell
 * runs one 16 ms timer, feeds it the clock, and stops when the tick returns 0. */
int  uiChromeTick(UiChrome* chrome, unsigned now_ms);
void uiChromeSettle(UiChrome* chrome);

/* Stamp the clock the next layout will use to start transitions. The shell
 * calls this before layoutAll(), so a state change starts its animation at the
 * moment it happens instead of when a tick notices (docs: B6). */
void uiChromeStamp(UiChrome* chrome, unsigned now_ms);

/* Reference geometry for the shell (device px). The shell also fills
 * address_edit / find_edit so it can move its two native controls. */
void uiChromeLayout(UiChrome* chrome, int width, int height);
void uiChromePaint(UiChrome* chrome, UiPainter* painter);

/* A close-chip click: capture the strip's current widths so the next layout
 * closes the hole by sliding the tabs to the right one slot left (the next tab,
 * promoted if the closed one was active, keeps the active width, so its close
 * chip stays under the pointer). The shell calls uiChromeEndCloseSlide() when
 * the pointer leaves the tab strip. */
void uiChromeBeginCloseSlide(UiChrome* chrome, int closed, int fill);
void uiChromeEndCloseSlide(UiChrome* chrome);
int  uiChromeCloseSliding(const UiChrome* chrome);

/* The find bar floats over the page (Chrome's overlay), so it lives in its own
 * child window instead of a chrome row: this paints the card into that
 * window's painter. The shell positions the window at chrome->findbar.rect and
 * the native EDIT at chrome->find_edit. */
void uiChromePaintFindOverlay(UiChrome* chrome, UiPainter* painter);

/* Same pattern for the status bubble: a bottom-left overlay that only exists
 * while the model has a message (or the page is zoomed). A zero statusbar rect
 * means "hidden". */
void uiChromePaintStatusOverlay(UiChrome* chrome, UiPainter* painter);

/* Refresh derived widget state (enabled back/forward) after the model changed. */
void uiChromeSync(UiChrome* chrome);

/* Which fill a text field's pill is painted with: 0 normal, 1 hovered,
 * 2 focused. `field` is 1 (address) or 2 (find). The shell asks for this when
 * it answers WM_CTLCOLOREDIT, so the native EDIT's background always matches the
 * pill it sits in. */
int uiChromeFieldState(const UiChrome* chrome, int field);

/* 1 = the event was consumed by the chrome. */
int uiChromeMouse(UiChrome* chrome, const UiMouseEvent* event);

/* Keyboard tab stops over the painted chrome. Every toolbar / find-bar button
 * is paint, not a native control, so the chrome owns the focus ring and the
 * shell only forwards Tab / Shift+Tab / Enter / Space / Escape.
 *
 * uiChromeFocusStep() walks the ring: forward=1 next, 0 previous. It returns
 * the new part, or UI_PART_NONE when the walk left the chrome (the shell then
 * hands the keyboard to the page or to the address field). */
int  uiChromeFocusStep(UiChrome* chrome, int forward);
/* The find bar's own ring (field, prev, next, close), which wraps inside the bar
 * and never mixes with the chrome ring above. */
int  uiChromeFindFocusStep(UiChrome* chrome, int forward);
int  uiChromeFindFocusStepFrom(UiChrome* chrome, int anchor, int forward);
/* Same walk, but starting from `anchor` (a UiPart such as UI_PART_ADDRESS that
 * is not itself a stop) instead of from the current ring position. */
int  uiChromeFocusStepFrom(UiChrome* chrome, int anchor, int forward);
int  uiChromeFocusPart(const UiChrome* chrome);
void uiChromeFocusClear(UiChrome* chrome);
/* Enter/Space on the focused part: runs the same command a click would. */
int  uiChromeActivateFocus(UiChrome* chrome);

/* Areas the last event needs repainted: 1 = *dirty is valid (the call clears
 * it, so a caller that ignores it never accumulates stale rectangles). */
int uiChromeTakeDirty(UiChrome* chrome, UiRect* dirty);

/* For tests: which part is at (x,y), and which tab (model index, -1 if none). */
UiPart uiChromeHitTest(UiChrome* chrome, int x, int y);
int    uiChromeTabAt(UiChrome* chrome, int x, int y);

#endif /* AGAVE_UI_CHROME_H */
