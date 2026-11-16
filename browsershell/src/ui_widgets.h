/*
 * ui_widgets.h - reusable chrome widgets: UiButton and UiTabStrip.
 *
 * A widget owns its rect and interaction state and is painted from the model
 * snapshot; it never reaches into ShellWindow. The chrome composition lives in
 * ui_chrome.h.
 */

#ifndef AGAVE_UI_WIDGETS_H
#define AGAVE_UI_WIDGETS_H

#include "ui_theme.h"
#include "ui_favicon.h"
#include "ui_anim.h"

/* Chrome keeps all tabs in the strip (it scrolls); we keep all of them too and
 * reach the ones that no longer fit through the tab-search popup. */
#define UI_MAX_TABS 128

typedef struct {
    int  used;
    char title[256];
    char url[512];
    int  hung;
    /* The decoded favicon the shell keeps for this tab, or NULL: the strip then
     * falls back to the letter chip. The model never owns it (tab close/navigation
     * frees it), so it is only valid during this snapshot. */
    const UiFavicon* icon;
} UiTabModel;

/* Snapshot filled by the shell's syncChrome() once per frame/event. */
typedef struct {
    UiTabModel tabs[UI_MAX_TABS];
    int        active;          /* model index, -1 when empty */
    int        can_back;
    int        can_forward;
    int        loading;
    int        progress;        /* 0..100 */
    char       address[512];
    char       status[1024];
    int        status_kind;     /* 0 info, 1 warning, 2 error (bubble colour) */
    int        zoom;            /* percent */
    int        find_visible;
    char       find_text[256];
    int        find_index;      /* 1-based current match, 0 = none */
    int        find_total;      /* matches in the page, 0 = none */
    int        maximized;       /* paint restore instead of maximize */
} UiChromeModel;

typedef enum {
    UI_PART_NONE = 0,
    UI_PART_TAB,
    UI_PART_TAB_CLOSE,
    UI_PART_TAB_NEW,
    UI_PART_BACK,
    UI_PART_FORWARD,
    UI_PART_RELOAD,
    UI_PART_GO,
    UI_PART_MENU,
    UI_PART_ADDRESS,
    UI_PART_FIND_FIELD,
    UI_PART_FIND_PREV,
    UI_PART_FIND_NEXT,
    UI_PART_FIND_CLOSE,
    UI_PART_STATUS,
    UI_PART_WINDOW_MIN,
    UI_PART_WINDOW_MAX,
    UI_PART_WINDOW_CLOSE,
    UI_PART_TAB_SEARCH
} UiPart;

typedef enum {
    UI_MOUSE_MOVE = 0,
    UI_MOUSE_DOWN = 1,
    UI_MOUSE_UP = 2,
    UI_MOUSE_LEAVE = 3
} UiMouseType;

/* What the pointer over a chrome part should look like. The shell answers this
 * from the part the hit chain named; the platform layer picks the system
 * cursor (LoadCursor/SetCursor live there, P4b). DEFAULT means the chrome has
 * no opinion and the point keeps whatever cursor it had. */
typedef enum {
    UI_CURSOR_DEFAULT = 0,
    UI_CURSOR_ARROW,
    UI_CURSOR_IBEAM,
    UI_CURSOR_CROSS     /* inspect mode: pick an element */
} UiCursor;

/* The chrome is not a web page: toolbar buttons and tabs keep the arrow, and
 * only the two text fields ask for a caret (a hand cursor over an input read
 * as a link). */
UiCursor uiPartCursor(int part);

typedef struct {
    int type;
    int x;
    int y;
} UiMouseEvent;

/* ------------------------------------------------------------------------- */
/* UiButton                                                                  */
/* ------------------------------------------------------------------------- */

typedef struct {
    int    id;            /* command ID passed back on click */
    UiIcon icon;
    UiRect rect;
    int    enabled;
    int    visible;
    int    toggled;
    int    hover;
    int    pressed;
    int    window_control;  /* full-height title-bar button, no rounding */
    int    danger;          /* close: red hover */
    UiAnimValue hover_fade; /* 0..1, so the tint fades instead of popping */
} UiButton;

void uiButtonInit(UiButton* button, int id, UiIcon icon);
void uiButtonPaint(UiButton* button, const UiTheme* theme, UiPainter* painter);
int  uiButtonHit(const UiButton* button, int x, int y);
/* 1 = the event belonged to the button; *fire = 1 on a completed click.
 * `now_ms` is the event time: the hover fade starts there. */
int  uiButtonMouse(UiButton* button, const UiMouseEvent* event, unsigned now_ms,
                   int* fire);
void uiButtonReset(UiButton* button);

/* Pointer left the button: the state change starts a fade out at `now_ms`. */
void uiButtonLeave(UiButton* button, unsigned now_ms);

void uiButtonSyncHover(UiButton* button, unsigned now_ms);
/* Advance the hover fade; 1 while it still needs frames. Retargeting happens
 * where the state changes (uiButtonMouse / uiButtonSyncHover), not here. */
int  uiButtonTick(UiButton* button, unsigned now_ms);
/* Jump the fade to its target (animation disabled / offscreen shots). */
void uiButtonSnapHover(UiButton* button);

/* The letter chip used for favicons (url determines the colour, title the
 * letter) - the tab-search popup lists tabs that are not in the strip. */
void    uiFaviconChip(UiPainter* painter, const UiTheme* theme, UiRect rect,
                      const char* url, const char* title);

/* Same, but with a decoded icon: the tab strip passes the model icon and falls
 * back to the letter chip when it is NULL. */
void    uiFaviconChipEx(UiPainter* painter, const UiTheme* theme, UiRect rect,
                        const UiFavicon* icon, const char* url, const char* title);

#endif /* AGAVE_UI_WIDGETS_H */
