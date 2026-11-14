/*
 * ui_statusbar.c - the status bubble's paint.
 *
 * Extracted from ui_chrome.c without changing a single command. Layout still
 * lives in uiChromeLayout.
 */

#include "ui_statusbar.h"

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

    uiText(painter, ctx->status, text, theme->font_small,
           theme->text, UI_ALIGN_LEFT);
}
