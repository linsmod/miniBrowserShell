/*
 * ui_windowctrl.h - the caption buttons (minimize / maximize-restore / close).
 *
 * The three buttons own their geometry, images and paint. They are the right
 * end of the tab strip's row, so the strip reserves their width and never lays
 * a tab under them.
 *
 * Input and the dirty bookkeeping still live in ui_chrome.c: this slice moves
 * the geometry and the paint only, and the buttons are read through the public
 * struct (same convention as UiToolbar / UiFindBar).
 */

#ifndef AGAVE_UI_WINDOWCTRL_H
#define AGAVE_UI_WINDOWCTRL_H

#include "ui_paint.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_command.h"

typedef struct {
    UiButton min;
    UiButton max;
    UiButton close;
} UiWindowCtrl;

/* Width the three buttons reserve at the right edge of the strip. */
int uiWindowCtrlWidth(const UiTheme* theme);

void uiWindowCtrlInit(UiWindowCtrl* ctrl);

/* Places the buttons at the right edge of a strip that is `strip_h` tall. */
void uiWindowCtrlLayout(UiWindowCtrl* ctrl, const UiTheme* theme, int width,
                        int strip_h);

void uiWindowCtrlPaint(UiWindowCtrl* ctrl, const UiTheme* theme,
                       UiPainter* painter);

/* UI_PART_WINDOW_MIN/MAX/CLOSE over the buttons, UI_PART_NONE elsewhere. */
UiPart uiWindowCtrlHit(const UiWindowCtrl* ctrl, int x, int y);

#endif /* AGAVE_UI_WINDOWCTRL_H */
