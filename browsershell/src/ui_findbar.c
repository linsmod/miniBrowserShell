/*
 * ui_findbar.c - the find bar overlay's paint.
 *
 * Extracted from ui_chrome.c without changing a single command: the dump from
 * --ui-cmdlist stays byte-identical. Layout still lives in uiChromeLayout.
 */

#include "ui_findbar.h"

#include <stdio.h>

void uiFindBarPaint(const UiFindBarPaint* ctx, UiPainter* painter)
{
    const UiTheme* theme;
    UiFindBar* bar;
    UiButton prev;
    UiButton next;
    UiButton close;
    int focused;
    int hovered;
    int radius;
    int field_radius;
    int dx;
    int dy;
    UiRect card;
    UiRect field;
    UiRect count;
    char label[32];

    if (!ctx || !ctx->bar || !ctx->theme || !ctx->model || !painter)
        return;

    theme = ctx->theme;
    bar = ctx->bar;
    dx = ctx->dx;
    dy = ctx->dy;

    if (!ctx->model->find_visible || bar->rect.w <= 0 || bar->rect.h <= 0)
        return;

    prev = bar->prev;
    next = bar->next;
    close = bar->close;

    focused = ctx->field_state == 2;
    hovered = ctx->field_state == 1;

    card = uiRectMake(bar->rect.x + dx, bar->rect.y + dy, bar->rect.w, bar->rect.h);
    field = uiRectMake(bar->field.x + dx, bar->field.y + dy, bar->field.w, bar->field.h);
    count = uiRectMake(bar->count.x + dx, bar->count.y + dy, bar->count.w, bar->count.h);
    radius = uiThemeScale(theme, 8);
    field_radius = uiThemeScale(theme, 4);

    /* The card follows the active tab's surface, like the status bubble. */
    uiFillRoundRect(painter, card, radius, theme->surface);
    uiStrokeRoundRect(painter, card, radius, theme->border, 1.0f);

    uiFillRoundRect(painter, field, field_radius,
                    focused ? theme->field_focus
                            : (hovered ? theme->field_hover : theme->field));

    /* Same stroke logic as the address pill: a hairline when idle, the stronger
     * border on hover, the focus ring when the native EDIT owns the keyboard.
     * Without it a focused field turned white on a white card and read as a
     * hole rather than an input. */
    if (focused)
        uiStrokeRoundRect(painter, field, field_radius, theme->focus_ring,
                          (float)uiThemeScale(theme, 2));
    else
        uiStrokeRoundRect(painter, field, field_radius,
                          hovered ? theme->border_strong : theme->border, 1.0f);

    if (!ctx->native_edit) {
        int pad = uiThemeScale(theme, 8);
        const char* text = ctx->model->find_text[0] ? ctx->model->find_text
                                                    : "Find in page";
        UiRect text_rect = uiRectMake(field.x + pad, field.y,
                                      field.w - uiThemeScale(theme, 16), field.h);

        uiText(painter, text, text_rect, theme->font_ui,
               ctx->model->find_text[0] ? theme->text : theme->text_faint,
               UI_ALIGN_LEFT);
    }

    /* "3/12", or "0/0" while nothing matches - the same shape Chrome shows. */
    if (ctx->model->find_total > 0) {
        int index = ctx->model->find_index;

        if (index < 1)
            index = 1;
        if (index > ctx->model->find_total)
            index = ctx->model->find_total;

        _snprintf(label, sizeof(label), "%d/%d", index, ctx->model->find_total);
    } else {
        _snprintf(label, sizeof(label), "0/0");
    }
    label[sizeof(label) - 1] = 0;

    uiText(painter, label, count, theme->font_ui, theme->text_muted, UI_ALIGN_CENTER);

    if (bar->sep.w > 0)
        uiFillRect(painter, uiRectMake(bar->sep.x + dx, bar->sep.y + dy,
                                       bar->sep.w, bar->sep.h), theme->border);

    prev.rect.x += dx;  prev.rect.y += dy;
    next.rect.x += dx;  next.rect.y += dy;
    close.rect.x += dx; close.rect.y += dy;

    uiButtonPaint(&prev, theme, painter);
    uiButtonPaint(&next, theme, painter);
    uiButtonPaint(&close, theme, painter);
}
