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

/* Enabled state + the maximize/restore icon, from the chrome model. */
void uiWindowCtrlSync(UiWindowCtrl* ctrl, int maximized);

/* Re-evaluates each button's hover from the pointer state (after a tab switch
 * or layout that moved the buttons under a still pointer). */
void uiWindowCtrlSyncHover(UiWindowCtrl* ctrl, unsigned now_ms);

/* Advances the hover fades; 1 while a frame still changes. Every rect that
 * needs repainting is unioned into *dirty (never cleared here). */
int uiWindowCtrlTick(UiWindowCtrl* ctrl, unsigned now_ms, UiRect* dirty);

/* 1 = the event belonged to a caption button; *command gets the UI_CMD_* of a
 * completed click, 0 when only hover/press changed. */
int uiWindowCtrlMouse(UiWindowCtrl* ctrl, const UiMouseEvent* event,
                      unsigned now_ms, int* command);

void uiWindowCtrlSnap(UiWindowCtrl* ctrl);
void uiWindowCtrlLeave(UiWindowCtrl* ctrl, unsigned now_ms);

/* Rect of a caption button; empty for parts of other components. */
UiRect uiWindowCtrlPartRect(const UiWindowCtrl* ctrl, UiPart part);

#endif /* AGAVE_UI_WINDOWCTRL_H */
