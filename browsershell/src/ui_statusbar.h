/*
 * ui_statusbar.h - the status bubble: a bottom-left rounded card that only
 * exists while the model has a message (or the page is zoomed).
 *
 * Like the find bar it paints into its own layered window, so it takes the
 * overlay origin offset. Last of the overlay components in the split; the
 * recorded commands must stay identical.
 */

#ifndef AGAVE_UI_STATUSBAR_H
#define AGAVE_UI_STATUSBAR_H

#include "ui_widgets.h"

typedef struct {
    UiRect rect;
    UiRect text;
} UiStatusBar;

typedef struct {
    UiStatusBar* bar;
    const UiTheme* theme;
    const char* status;
    int dx;
    int dy;
} UiStatusBarPaint;

void uiStatusBarPaint(const UiStatusBarPaint* ctx, UiPainter* painter);

#endif /* AGAVE_UI_STATUSBAR_H */
