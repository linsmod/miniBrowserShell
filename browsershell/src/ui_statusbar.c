/*
 * ui_statusbar.c - the status bubble's paint.
 *
 * Extracted from ui_chrome.c without changing a single command. Layout still
 * lives in uiChromeLayout.
 */

#include "ui_statusbar.h"

#include <string.h>

void uiStatusBarLayout(UiStatusBar* bar, const UiTheme* theme,
                       const UiChromeModel* model, UiRect content, int height)
{
    int has_message;
    int bubble_h;
    int pad;
    int max_w;
    int text_w = 0;
    int text_h = 0;
    int w;

    if (!bar || !theme || !model)
        return;

    /* Only rect/text live in the bubble, so a full clear is safe here - unlike
     * the find bar, whose buttons carry ids/flags. */
    memset(bar, 0, sizeof(*bar));

    has_message = model->status[0] != 0 && strcmp(model->status, "Ready") != 0;
    bubble_h = theme->status_h;
    max_w = content.w - uiThemeScale(theme, 24);

    /* The bubble exists for its message only: the zoom pill that used to ride on
     * it is gone, so a non-100% zoom no longer keeps an empty bubble on screen. */
    if (!has_message || max_w <= uiThemeScale(theme, 90))
        return;

    uiMeasureText(theme, theme->font_small, model->status, &text_w, &text_h);

    /* Left/right padding mirrors the vertical one: the text is centred in the
     * bubble, so the air above it is the air that belongs beside it. A fixed
     * 8-12 DIP padding was visibly wider than the top/bottom. */
    if (text_h <= 0 || text_h > bubble_h - uiThemeScale(theme, 4))
        text_h = bubble_h - uiThemeScale(theme, 4);

    pad = (bubble_h - text_h) / 2;
    if (pad < uiThemeScale(theme, 2))
        pad = uiThemeScale(theme, 2);

    w = pad * 2 + text_w;

    if (w > max_w)
        w = max_w;
    if (w < uiThemeScale(theme, 90))
        w = uiThemeScale(theme, 90);

    bar->rect = uiRectMake(content.x + uiThemeScale(theme, 8),
                           height - bubble_h - uiThemeScale(theme, 8), w, bubble_h);
    bar->text = uiRectMake(bar->rect.x + pad, bar->rect.y + pad,
                           w - pad * 2, bubble_h - pad * 2);
}

void uiStatusBarPaint(const UiStatusBarPaint* ctx, UiPainter* painter)
{
    const UiTheme* theme;
    UiStatusBar* bar;
    UiRect rect;
    UiRect text;

    if (!ctx || !ctx->bar || !ctx->theme || !painter)
        return;

    theme = ctx->theme;
    bar = ctx->bar;

    if (bar->rect.w <= 0 || bar->rect.h <= 0)
        return;

    rect = uiRectMake(bar->rect.x + ctx->dx, bar->rect.y + ctx->dy,
                      bar->rect.w, bar->rect.h);
    text = uiRectMake(bar->text.x + ctx->dx, bar->text.y + ctx->dy,
                      bar->text.w, bar->text.h);

    /* Same colours as the active tab (surface + text): the bubble is part of the
     * shell's own chrome, not a page overlay, and it should read as one family
     * with the tab it belongs to. */
    uiFillRoundRect(painter, rect, uiThemeScale(theme, 8), theme->surface);
    uiStrokeRoundRect(painter, rect, uiThemeScale(theme, 8), theme->border, 1.0f);

    /* A view can ask for a warning/error colour; everything else (hovered
     * links, downloads, the shell's own messages) stays plain text. */
    uiText(painter, ctx->status, text, theme->font_small,
           ctx->kind == 1 ? theme->accent : ctx->kind == 2 ? theme->danger
                                                           : theme->text,
           UI_ALIGN_LEFT);
}

UiPart uiStatusBarHit(const UiStatusBar* bar, int x, int y)
{
    if (bar && uiRectContains(bar->rect, x, y))
        return UI_PART_STATUS;

    return UI_PART_NONE;
}

UiRect uiStatusBarPartRect(const UiStatusBar* bar)
{
    return bar ? bar->rect : uiRectMake(0, 0, 0, 0);
}
