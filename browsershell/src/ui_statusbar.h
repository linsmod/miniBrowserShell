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
    int kind;               /* 0 info, 1 warning, 2 error */
    int dx;
    int dy;
} UiStatusBarPaint;

void uiStatusBarPaint(const UiStatusBarPaint* ctx, UiPainter* painter);

/* Size the bubble to its text and pin it to the bottom-left of `content`.
 * "Ready" is not a message, and a zero rect means "not shown, nothing to hit". */
void uiStatusBarLayout(UiStatusBar* bar, const UiTheme* theme,
                       const UiChromeModel* model, UiRect content, int height);

/* UI_PART_STATUS inside the bubble, UI_PART_NONE outside it (a zero rect is
 * never hit). */
UiPart uiStatusBarHit(const UiStatusBar* bar, int x, int y);

/* The bubble's rect (empty when it is not shown). */
UiRect uiStatusBarPartRect(const UiStatusBar* bar);

#endif /* AGAVE_UI_STATUSBAR_H */
