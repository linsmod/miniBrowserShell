/*
 * ui_findbar.c - the find bar overlay's paint.
 *
 * Extracted from ui_chrome.c without changing a single command: the dump from
 * --ui-cmdlist stays byte-identical. Layout still lives in uiChromeLayout.
 */

#include "ui_findbar.h"

#include <stdio.h>

void uiFindBarLayout(UiFindBar* bar, const UiTheme* theme, UiRect content,
                     int inset, int visible)
{
    if (!bar || !theme)
        return;

    /* The find bar floats over the top-right of the page: it does not take a row
     * of its own (the page used to shift down by find_h whenever it opened).
     * The rect is in shell-client coordinates; the shell puts an overlay child
     * window exactly there and the native EDIT inside it.
     *
     * Chrome's shape (the reference): a white rounded card, a grey query pill
     * inside it, the "3/12" counter, a hairline, then prev / next / close. The
     * card used to *be* the pill, so the query, the counter and the buttons all
     * shared one grey capsule. */
    if (visible && content.w > uiThemeScale(theme, 160)) {
        int cardPad = uiThemeScale(theme, 8);       /* padding inside the card */
        int gap = uiThemeScale(theme, 8);           /* between the blocks */
        int bs = uiThemeScale(theme, 28);           /* icon button */
        int card_h = theme->find_field_h + cardPad * 2;
        int field_h = card_h - cardPad * 2;
        int count_w = uiThemeScale(theme, 44);      /* "12/34" */
        int card_w;
        int right;

        card_w = cardPad + theme->find_field_w + gap + count_w + gap +
                 uiThemeScale(theme, 1) + gap + bs * 3 + cardPad;

        if (card_w > content.w - inset * 2)
            card_w = content.w - inset * 2;
        if (card_w < uiThemeScale(theme, 200))
            card_w = uiThemeScale(theme, 200);
        if (card_h < uiThemeScale(theme, 32))
            card_h = uiThemeScale(theme, 32);

        bar->rect = uiRectMake(content.x + content.w - inset - card_w,
                               content.y + inset, card_w, card_h);

        if (bar->rect.x < content.x + inset)
            bar->rect.x = content.x + inset;

        /* Right to left: close, next, prev, hairline, counter, then the pill
         * takes whatever is left. */
        right = bar->rect.x + bar->rect.w - cardPad;

        bar->close.rect = uiRectMake(right - bs, bar->rect.y + (card_h - bs) / 2,
                                     bs, bs);
        right -= bs;
        bar->next.rect = uiRectMake(right - bs, bar->rect.y + (card_h - bs) / 2,
                                    bs, bs);
        right -= bs;
        bar->prev.rect = uiRectMake(right - bs, bar->rect.y + (card_h - bs) / 2,
                                    bs, bs);
        right -= bs + gap;

        bar->sep = uiRectMake(right - uiThemeScale(theme, 1),
                              bar->rect.y + cardPad + uiThemeScale(theme, 5),
                              uiThemeScale(theme, 1),
                              card_h - (cardPad + uiThemeScale(theme, 5)) * 2);
        right -= uiThemeScale(theme, 1) + gap;

        bar->count = uiRectMake(right - count_w, bar->rect.y, count_w, card_h);
        right -= count_w + gap;

        bar->field = uiRectMake(bar->rect.x + cardPad,
                                bar->rect.y + cardPad,
                                right - (bar->rect.x + cardPad),
                                field_h);
        if (bar->field.w < uiThemeScale(theme, 60))
            bar->field.w = uiThemeScale(theme, 60);

        /* The native EDIT is placed exactly like the address one: a 20 DIP box
         * centred inside the pill, so the pill's own fill (and its rounded
         * ends) stay visible around it. Filling the whole pill height made the
         * EDIT a square block that covered the pill's shape, which is what read
         * as "a strange colour" as soon as the two fills differed by a state
         * step (hover / focus). */
        bar->edit = uiRectMake(bar->field.x + uiThemeScale(theme, 8),
                               bar->field.y +
                                   (field_h - uiThemeScale(theme, 20)) / 2,
                               bar->field.w - uiThemeScale(theme, 16),
                               uiThemeScale(theme, 20));

        if (bar->edit.w < uiThemeScale(theme, 40))
            bar->edit.w = uiThemeScale(theme, 40);
    } else {
        /* Only the geometry goes away. memset()ing the whole struct also wiped
         * the buttons' id / icon / visible flags, and uiButtonInit() runs once
         * at chrome init - so after the first layout with the bar closed, the
         * prev / next / close buttons stayed "not visible" forever. That is why
         * the three buttons never appeared in the real window while the
         * offscreen shot (which never chained hide-then-show) drew them. */
        bar->rect = uiRectMake(0, 0, 0, 0);
        bar->field = uiRectMake(0, 0, 0, 0);
        bar->edit = uiRectMake(0, 0, 0, 0);
        bar->count = uiRectMake(0, 0, 0, 0);
        bar->sep = uiRectMake(0, 0, 0, 0);
        bar->prev.rect = uiRectMake(0, 0, 0, 0);
        bar->next.rect = uiRectMake(0, 0, 0, 0);
        bar->close.rect = uiRectMake(0, 0, 0, 0);
    }
}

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
        UiRect text_rect = uiRectMake(field.x + pad, field.y,
                                      field.w - uiThemeScale(theme, 16), field.h);

        if (ctx->field_edit) {
            uiTextEditPaint((UiTextEdit*)ctx->field_edit, painter, theme,
                            theme->font_ui, text_rect, "Find in page",
                            theme->text, theme->text_faint);
        } else {
            const char* text = ctx->model->find_text[0] ? ctx->model->find_text
                                                        : "Find in page";

            uiText(painter, text, text_rect, theme->font_ui,
                   ctx->model->find_text[0] ? theme->text : theme->text_faint,
                   UI_ALIGN_LEFT);
        }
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

UiPart uiFindBarHit(const UiFindBar* bar, int visible, int x, int y)
{
    if (!bar || !visible)
        return UI_PART_NONE;

    if (uiButtonHit(&bar->prev, x, y)) return UI_PART_FIND_PREV;
    if (uiButtonHit(&bar->next, x, y)) return UI_PART_FIND_NEXT;
    if (uiButtonHit(&bar->close, x, y)) return UI_PART_FIND_CLOSE;

    if (uiRectContains(bar->field, x, y))
        return UI_PART_FIND_FIELD;

    return UI_PART_NONE;
}

UiRect uiFindBarPartRect(const UiFindBar* bar, UiPart part)
{
    if (!bar)
        return uiRectMake(0, 0, 0, 0);

    switch (part) {
    case UI_PART_FIND_FIELD: return bar->field;
    case UI_PART_FIND_PREV:  return bar->prev.rect;
    case UI_PART_FIND_NEXT:  return bar->next.rect;
    case UI_PART_FIND_CLOSE: return bar->close.rect;
    default:                 break;
    }

    return uiRectMake(0, 0, 0, 0);
}
