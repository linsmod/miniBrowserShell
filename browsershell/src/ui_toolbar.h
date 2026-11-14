/*
 * ui_toolbar.h - the toolbar row: back/forward/reload, the address pill and
 * the app-menu button.
 *
 * The component takes everything it needs from a UiToolbarPaint instead of
 * reaching into UiChrome, so it can be laid out, painted and tested on its own.
 * First slice of the component split (docs/task-ui-compositor.md, B1): the
 * recorded command sequence must stay identical.
 */

#ifndef AGAVE_UI_TOOLBAR_H
#define AGAVE_UI_TOOLBAR_H

#include "ui_widgets.h"
#include "ui_textedit.h"

/* Toolbar geometry: the row itself, the three nav buttons, the address pill
 * (+ its icon) and the separator before the menu button. Filled by
 * uiChromeLayout; owned by the component so the paint does not need UiChrome. */
typedef struct {
    UiRect rect;
    UiButton back;
    UiButton forward;
    UiButton reload;
    UiButton go;
    UiButton menu;
    UiRect address;        /* address pill */
    UiRect address_icon;
    UiRect edit;           /* where the native EDIT goes */
    UiRect separator;
} UiToolbar;

typedef struct {
    UiToolbar* bar;
    const UiTheme* theme;
    const UiChromeModel* model;

    /* The page's rect: the hairline under the toolbar and the progress line
     * stop at its edges instead of cutting the window's resize border. */
    UiRect content;

    /* 0 normal, 1 hovered, 2 focused (uiChromeFieldState). */
    int address_state;

    /* 1 = a native EDIT owns the address text, so only the pill is painted. */
    int native_address;

    /* Non-NULL while the offscreen address field owns the text: the pill is
     * painted from it (text + selection + caret) instead of model->address. */
    const UiTextEdit* address_edit;
} UiToolbarPaint;

void uiToolbarPaint(const UiToolbarPaint* ctx, UiPainter* painter);

/* Lay the row out: `top` is the strip height, `width` the client width. Fills
 * every button/pill rect including the address EDIT box (bar->edit). */
void uiToolbarLayout(UiToolbar* bar, const UiTheme* theme, int width, int top);

/* Which part of the row is at (x,y): the five buttons, then the address pill.
 * UI_PART_NONE outside the row. */
UiPart uiToolbarHit(const UiToolbar* bar, int x, int y);

/* Rect of a row part (buttons, address pill); empty for parts of other
 * components. */
UiRect uiToolbarPartRect(const UiToolbar* bar, UiPart part);

#endif /* AGAVE_UI_TOOLBAR_H */
