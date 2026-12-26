/*
 * ui_tabstrip.h - the tab strip: slot layout, paint, hit testing, mouse state
 * and the post-close slide.
 *
 * A component owns its rects and interaction state and paints from the model
 * snapshot; it never reaches into UiChrome. Split out of ui_widgets.h so the
 * layout rules (compression, the hidden tail, the close slide) have one home.
 */

#ifndef AGAVE_UI_TABSTRIP_H
#define AGAVE_UI_TABSTRIP_H

#include "ui_widgets.h"

typedef struct {
    UiRect rect;
    int    right_reserved;         /* window controls on the title bar */
    UiRect tab[UI_MAX_TABS];       /* slot rect per model index */
    UiRect close[UI_MAX_TABS];     /* close hit rect */
    int    slot_of[UI_MAX_TABS];   /* visual slot -> model index */
    int    count;                  /* tabs that fit on the strip (painted) */
    int    total;                  /* used tabs, including the hidden tail */
    UiRect new_tab;
    UiRect search;                 /* tab-search entry at the left edge */

    int    hover_tab;              /* model index, -1 */
    int    hover_close;
    int    hover_new_tab;
    int    hover_search;
    int    pressed_tab;
    int    pressed_close;
    int    pressed_new_tab;
    int    pressed_search;

    /* Post-close slide (uiChromeBeginCloseSlide): the widths the tabs had before
     * a close-chip click. While `slide` is set, uiTabStripLayout() keeps them
     * (and the active width), so removing one tab slides everything to its
     * right left by one slot and the next tab's close chip lands under the
     * pointer. The shell ends it when the pointer leaves the strip. */
    int    slide;
    int    slide_count;             /* used tabs after the close */
    int    slide_fill;              /* model index that takes the closed slot */
    int    slide_closed_w;          /* width of the closed tab (inherited by fill) */
    int    slide_closed_right;      /* right edge of the closed tab (grow target) */
    int    slide_w[UI_MAX_TABS];    /* tab width per model index before the close */

    /* Hover fades: per-tab pill and close chip, plus the two strip buttons.
     * Zero-initialised is a valid idle state; the tick sets the duration. */
    UiAnimValue fade_tab[UI_MAX_TABS];
    UiAnimValue fade_close[UI_MAX_TABS];
    UiAnimValue fade_new;
    UiAnimValue fade_search;

    /* Painted geometry: layout writes the target rects (tab[]), the tick moves
     * these towards them and paint reads these. Close/hit testing keep using
     * tab[], so a click lands where the tab is going, not where it was. */
    UiAnimRect anim[UI_MAX_TABS];
    unsigned char anim_ready[UI_MAX_TABS];
    /* A tab that is opening is laid out at its final width for its content and
     * clipped to anim[]: from the left edge rightwards when the strip still had
     * free space to the right, or from the right edge leftwards when the "+"
     * was already pinned at its maximum position and the row has to compress. */
    unsigned char opening[UI_MAX_TABS];
    unsigned char opening_right[UI_MAX_TABS]; /* 1: pinned right edge, grows left */
    /* The "+" is painted from here, not from new_tab: while the row closes,
     * slides or a new tab pushes it right, the button follows the row instead
     * of jumping to its final slot. new_tab stays the layout target. */
    UiAnimRect new_anim;
    unsigned char new_anim_ready;
    int layout_w;                  /* strip width at the last layout: resize snaps */
    int close_inset;               /* gap between a tab's right edge and its chip */

    /* Deferred close: the tab stays in the model until this animation ends, so
     * it can be seen collapsing after the next tab took the selection. */
    int        closing_index;
    UiRect     closing_rect;       /* where the tab was when the close started */
    int        closing_w;          /* painted width, shrinks to 0 */
    UiAnimValue closing;           /* 0..1 */
    int        close_finished;     /* 1 on the tick that reached the end */
    int        animate_next;       /* one-shot: the next layout animates (unfreeze) */
    int        layout_hold_ms;     /* one-shot: hold before the next layout's anims move */
    int        seen_total;         /* used tabs at the last layout (-1 = none yet) */
    int        plus_at_max;        /* "+" was pinned at its right limit last layout */
} UiTabStrip;

typedef struct {
    int activate;   /* model index or -1 */
    int close;      /* model index or -1 */
    int new_tab;    /* 1 = the + button completed */
    int open_search;/* 1 = the tab-search entry completed */
} UiTabAction;

/* Width (device px) of the hairline painted between two resting tabs. */
int     uiTabStripSeparatorWidth(const UiTheme* theme);

/* Favicon size for a tab of width `tab_w` with a close chip of `close_w`.
 * The icon never shrinks (it is already 16 px, its minimum), so this only
 * answers "does it fit": 0 = the active tab dropped it for the close button.
 * A background tab always keeps a full-size icon - its 16 px minimum is
 * exactly the icon. */
int     uiTabFaviconSize(const UiTheme* theme, int tab_w, int close_w, int active);

/* Lays the strip out. While compressed (the tabs no longer fit at tab_max_w)
 * the visible tab rects plus their gaps fill the strip's usable width exactly,
 * so the "+" keeps the same right edge whatever the tab count is - clicking
 * that spot never lands on a different control. Widths that would fall below
 * the per-item minimums are not squeezed further: the tabs that do not fit are
 * left out (strip->count < strip->total) and are reached through the tab-search
 * popup.
 *
 * `now_ms` is the frame clock: a layout that moves tabs starts the slide here.
 * The tick only advances it. A layout that changes the strip's width snaps,
 * so a live resize tracks the edge instead of trailing it. */
void    uiTabStripLayout(UiTabStrip* strip, const UiTheme* theme,
                         const UiChromeModel* model, UiRect area,
                         unsigned now_ms);
void    uiTabStripPaint(UiTabStrip* strip, const UiTheme* theme,
                        const UiChromeModel* model, UiPainter* painter);
UiPart  uiTabStripHit(UiTabStrip* strip, int x, int y, int* model_index);
void    uiTabStripMouse(UiTabStrip* strip, const UiChromeModel* model,
                        const UiMouseEvent* event, unsigned now_ms,
                        UiTabAction* action);
void    uiTabStripLeave(UiTabStrip* strip, unsigned now_ms);

/* Advance the hover fades; 1 while any still needs frames. */
int     uiTabStripTick(UiTabStrip* strip, unsigned now_ms);
/* Jump every fade to its target (animation disabled / offscreen shots). */
void    uiTabStripSettle(UiTabStrip* strip);

/* Deferred close. The strip keeps the tab in the model and paints it collapsing
 * to zero width; when uiTabStripCloseFinished() reports 1, the shell removes the
 * tab (and only then does the row re-flow). */
void    uiTabStripBeginClose(UiTabStrip* strip, int index, unsigned now_ms);
int     uiTabStripCloseFinished(const UiTabStrip* strip);   /* 1 once, then clears */
int     uiTabStripClosingTab(const UiTabStrip* strip);      /* model index, -1 */
void    uiTabStripEndClose(UiTabStrip* strip);              /* after removal */

/* Freeze the strip's widths for the close slide: call right before the tab at
 * `closed` is removed from the model (the model still has it). `fill` is the
 * model index of the used tab that will take the hole (the nearest one to its
 * right). The next uiTabStripLayout() lays the remaining tabs out with the
 * stored widths and gives the fill tab the closed one's width, so its close
 * chip lands exactly where the clicked one was; everything right of the hole
 * slides left by one slot. uiTabStripSlideEnd() drops it again. */
void    uiTabStripSlideAfterClose(UiTabStrip* strip, int closed, int fill);
void    uiTabStripSlideEnd(UiTabStrip* strip);
/* Same, but the reflow animation holds the frozen geometry for `hold_ms`
 * before moving (the hold lives inside the animation's own timeline). */
void    uiTabStripSlideEndDelayed(UiTabStrip* strip, int hold_ms);
int     uiTabStripSliding(const UiTabStrip* strip);
/* 1 while a tab/closing/"+" geometry transition is still in flight (hover
 * fades are not included): the shell waits for this before re-flowing the
 * strip after the pointer leaves a close slide. */
int     uiTabStripAnimating(const UiTabStrip* strip);

/* Rect of a strip part (tab slot, "+" or the search entry), grown by the
 * separator gap for tabs; empty for parts of other components. */
UiRect uiTabStripPartRect(const UiTabStrip* strip, const UiTheme* theme,
                          UiPart part, int index);

#endif /* AGAVE_UI_TABSTRIP_H */
