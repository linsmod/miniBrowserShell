/*
 * ui_windowctrl.c - caption buttons: geometry, images, paint.
 *
 * Chrome's caption controls are self-drawn at the right edge of the title bar;
 * they are just three UiButtons, so hover/press/disabled come from the shared
 * button widget and only the placement is this component's job.
 */

#include "ui_windowctrl.h"

int uiWindowCtrlWidth(const UiTheme* theme)
{
    return theme ? theme->window_btn_w : 0;
}

void uiWindowCtrlInit(UiWindowCtrl* ctrl)
{
    if (!ctrl)
        return;

    uiButtonInit(&ctrl->min, UI_CMD_MINIMIZE, UI_ICON_MINUS);
    uiButtonInit(&ctrl->max, UI_CMD_MAXIMIZE, UI_ICON_MAXIMIZE);
    uiButtonInit(&ctrl->close, UI_CMD_CLOSE_WINDOW, UI_ICON_CLOSE);

    /* Caption buttons use the flush, square hover look, and close is the one
     * that turns red. */
    ctrl->min.window_control = 1;
    ctrl->max.window_control = 1;
    ctrl->close.window_control = 1;
    ctrl->close.danger = 1;
}

void uiWindowCtrlLayout(UiWindowCtrl* ctrl, const UiTheme* theme, int width,
                        int strip_h)
{
    int w;

    if (!ctrl || !theme)
        return;

    w = theme->window_btn_w;

    ctrl->min.rect = uiRectMake(width - w * 3, 0, w, strip_h);
    ctrl->max.rect = uiRectMake(width - w * 2, 0, w, strip_h);
    ctrl->close.rect = uiRectMake(width - w, 0, w, strip_h);
}

void uiWindowCtrlPaint(UiWindowCtrl* ctrl, const UiTheme* theme,
                       UiPainter* painter)
{
    if (!ctrl || !theme || !painter)
        return;

    uiButtonPaint(&ctrl->min, theme, painter);
    uiButtonPaint(&ctrl->max, theme, painter);
    uiButtonPaint(&ctrl->close, theme, painter);
}

UiPart uiWindowCtrlHit(const UiWindowCtrl* ctrl, int x, int y)
{
    if (!ctrl)
        return UI_PART_NONE;

    if (uiButtonHit(&ctrl->min, x, y)) return UI_PART_WINDOW_MIN;
    if (uiButtonHit(&ctrl->max, x, y)) return UI_PART_WINDOW_MAX;
    if (uiButtonHit(&ctrl->close, x, y)) return UI_PART_WINDOW_CLOSE;

    return UI_PART_NONE;
}

void uiWindowCtrlSync(UiWindowCtrl* ctrl, int maximized)
{
    if (!ctrl)
        return;

    ctrl->min.enabled = 1;
    ctrl->max.enabled = 1;
    ctrl->max.icon = maximized ? UI_ICON_RESTORE : UI_ICON_MAXIMIZE;
    ctrl->close.enabled = 1;
}

void uiWindowCtrlSyncHover(UiWindowCtrl* ctrl, unsigned now_ms)
{
    if (!ctrl)
        return;

    uiButtonSyncHover(&ctrl->min, now_ms);
    uiButtonSyncHover(&ctrl->max, now_ms);
    uiButtonSyncHover(&ctrl->close, now_ms);
}

/* Same contract as ui_chrome.c's button tick: the landing frame still has to be
 * painted, so a fade that just ended also marks its rect. */
static int tickButton(UiButton* button, unsigned now_ms, UiRect* dirty)
{
    int was;

    if (!button || !button->visible)
        return 0;

    was = uiAnimActive(&button->hover_fade);

    if (uiButtonTick(button, now_ms)) {
        *dirty = uiRectUnion(*dirty, button->rect);
        return 1;
    }

    if (was)
        *dirty = uiRectUnion(*dirty, button->rect);

    return 0;
}

int uiWindowCtrlTick(UiWindowCtrl* ctrl, unsigned now_ms, UiRect* dirty)
{
    UiRect local = uiRectMake(0, 0, 0, 0);
    int active = 0;

    if (!ctrl)
        return 0;

    if (!dirty)
        dirty = &local;

    active |= tickButton(&ctrl->min, now_ms, dirty);
    active |= tickButton(&ctrl->max, now_ms, dirty);
    active |= tickButton(&ctrl->close, now_ms, dirty);

    return active;
}

int uiWindowCtrlMouse(UiWindowCtrl* ctrl, const UiMouseEvent* event,
                      unsigned now_ms, int* command)
{
    int handled = 0;
    int fire = 0;

    if (!ctrl)
        return 0;

    if (command)
        *command = 0;

    if (uiButtonMouse(&ctrl->min, event, now_ms, &fire)) {
        if (fire && command)
            *command = UI_CMD_MINIMIZE;
        handled = 1;
    }

    if (uiButtonMouse(&ctrl->max, event, now_ms, &fire)) {
        if (fire && command)
            *command = UI_CMD_MAXIMIZE;
        handled = 1;
    }

    if (uiButtonMouse(&ctrl->close, event, now_ms, &fire)) {
        if (fire && command)
            *command = UI_CMD_CLOSE_WINDOW;
        handled = 1;
    }

    return handled;
}

void uiWindowCtrlSnap(UiWindowCtrl* ctrl)
{
    if (!ctrl)
        return;

    uiButtonSnapHover(&ctrl->min);
    uiButtonSnapHover(&ctrl->max);
    uiButtonSnapHover(&ctrl->close);
}

void uiWindowCtrlLeave(UiWindowCtrl* ctrl, unsigned now_ms)
{
    if (!ctrl)
        return;

    uiButtonLeave(&ctrl->min, now_ms);
    uiButtonLeave(&ctrl->max, now_ms);
    uiButtonLeave(&ctrl->close, now_ms);
}

UiRect uiWindowCtrlPartRect(const UiWindowCtrl* ctrl, UiPart part)
{
    if (!ctrl)
        return uiRectMake(0, 0, 0, 0);

    switch (part) {
    case UI_PART_WINDOW_MIN:   return ctrl->min.rect;
    case UI_PART_WINDOW_MAX:   return ctrl->max.rect;
    case UI_PART_WINDOW_CLOSE: return ctrl->close.rect;
    default:                   break;
    }

    return uiRectMake(0, 0, 0, 0);
}
