/*
 * ui_findbar.h - the find bar overlay: a rounded card with the query pill, the
 * match counter, a hairline and the three icon buttons.
 *
 * It floats over the page in its own child window, so the component paints
 * with an (dx, dy) origin offset that maps its shell-client rects onto that
 * window. Second slice of the component split; the recorded command sequence
 * must stay identical to ui_chrome.c's.
 */

#ifndef AGAVE_UI_FINDBAR_H
#define AGAVE_UI_FINDBAR_H

#include "ui_widgets.h"
#include "ui_textedit.h"

typedef struct {
    UiRect rect;        /* the card */
    UiRect field;       /* the query pill inside it */
    UiRect edit;        /* where the native EDIT goes */
    UiRect count;       /* "3/12" */
    UiRect sep;         /* hairline between the count and the buttons */
    UiButton prev;
    UiButton next;
    UiButton close;
} UiFindBar;

typedef struct {
    UiFindBar* bar;
    const UiTheme* theme;
    const UiChromeModel* model;

    /* 0 normal, 1 hovered, 2 focused (uiChromeFieldState). */
    int field_state;

    /* 1 = a native EDIT owns the query text, so only the pill is painted. */
    int native_edit;

    /* Non-NULL while the offscreen find field owns the text: the pill is painted
     * from it (text + selection + caret) instead of model->find_text. */
    const UiTextEdit* field_edit;

    /* Overlay origin offset: pass -bar->rect.x / -bar->rect.y to paint the
     * card at the overlay window's 0,0. */
    int dx;
    int dy;
} UiFindBarPaint;

void uiFindBarPaint(const UiFindBarPaint* ctx, UiPainter* painter);

/* Place the card inside `content` (top-right, `inset` from the edges). A
 * non-visible bar zeroes only its geometry: the buttons keep their ids, icons
 * and visible flags, because uiButtonInit runs once at chrome init. */
void uiFindBarLayout(UiFindBar* bar, const UiTheme* theme, UiRect content,
                     int inset, int visible);

/* Which part of the bar is at (x,y). `visible` gates the whole bar: a hidden
 * bar keeps stale geometry that must not take a hit. */
UiPart uiFindBarHit(const UiFindBar* bar, int visible, int x, int y);

/* Rect of a bar part (pill, prev/next/close); empty for parts of other
 * components. */
UiRect uiFindBarPartRect(const UiFindBar* bar, UiPart part);

#endif /* AGAVE_UI_FINDBAR_H */
