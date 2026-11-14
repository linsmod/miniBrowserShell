/*
 * ui_toolbar.c - the toolbar row's paint.
 *
 * Extracted from ui_chrome.c without changing a single command: the dump from
 * --ui-cmdlist must stay byte-identical. Layout still lives in uiChromeLayout
 * for now; it moves here in the next slice.
 */

#include "ui_toolbar.h"

#include <string.h>

#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))

/* The accent progress line under the toolbar is kept but not shown: the engine's
 * progress callback is too coarse to look like real progress (it jumps 10% at a
 * time and sat at 8% on every start), so the bar read as animation, not data.
 * The loading state is still visible through the reload button turning into a
 * stop button. */
#define CHROME_SHOW_PROGRESS 0

static int startsWithNoCase(const char* text, const char* prefix)
{
    size_t n;

    if (!text || !prefix)
        return 0;

    n = strlen(prefix);

    return _strnicmp(text, prefix, n) == 0;
}

static void paintAddress(const UiToolbarPaint* ctx, UiPainter* painter)
{
    const UiTheme* theme = ctx->theme;
    UiToolbar* bar = ctx->bar;
    UiRect pill = bar->address;
    int state = ctx->address_state;
    int focused = state == 2;
    int hovered = state == 1;
    unsigned fill = focused ? theme->field_focus
                            : (hovered ? theme->field_hover : theme->field);
    UiRect icon = bar->address_icon;
    int secure = startsWithNoCase(ctx->model->address, "https://");

    if (pill.w <= 0)
        return;

    uiFillRoundRect(painter, pill, theme->address_radius, fill);

    if (focused)
        uiStrokeRoundRect(painter, pill, theme->address_radius, theme->focus_ring,
                          (float)uiThemeScale(theme, 2));
    else if (hovered)
        uiStrokeRoundRect(painter, pill, theme->address_radius, theme->border_strong, 1.0f);
    else
        uiStrokeRoundRect(painter, pill, theme->address_radius, theme->border, 1.0f);

    uiIcon(painter, secure ? UI_ICON_LOCK : UI_ICON_GLOBE, icon,
           theme->icon, (1.5f * theme->scale));

    if (!ctx->native_address) {
        int pad = uiThemeScale(theme, 8);
        const char* text = ctx->model->address[0] ? ctx->model->address
                                                  : "Search or enter address";
        UiRect text_rect = uiRectMake(icon.x + icon.w + pad, pill.y,
                                      bar->go.rect.x - (icon.x + icon.w + pad) -
                                          uiThemeScale(theme, 6),
                                      pill.h);

        uiText(painter, text, text_rect, theme->font_address,
               ctx->model->address[0] ? theme->text : theme->text_faint, UI_ALIGN_LEFT);
    }

    uiButtonPaint(&bar->go, theme, painter);
}

void uiToolbarPaint(const UiToolbarPaint* ctx, UiPainter* painter)
{
    const UiTheme* theme;
    UiToolbar* bar;
    int percent;

    if (!ctx || !ctx->bar || !ctx->theme || !ctx->model || !painter)
        return;

    theme = ctx->theme;
    bar = ctx->bar;

    uiFillRect(painter, bar->rect, theme->toolbar);

    uiButtonPaint(&bar->back, theme, painter);
    uiButtonPaint(&bar->forward, theme, painter);
    bar->reload.icon = ctx->model->loading ? UI_ICON_STOP : UI_ICON_RELOAD;
    uiButtonPaint(&bar->reload, theme, painter);

    if (bar->separator.w > 0)
        uiFillRect(painter, bar->separator, theme->border);

    paintAddress(ctx, painter);
    uiButtonPaint(&bar->menu, theme, painter);

    /* A hairline separates the toolbar from the page; progress rides on it.
     * Both stop at the page's edges (content is inset by the shell-owned resize
     * strip): drawn across the full window the hairline cut the vertical border
     * in two at this corner. */
    uiFillRect(painter, uiRectMake(ctx->content.x,
                                   bar->rect.y + bar->rect.h - uiThemeScale(theme, 1),
                                   ctx->content.w, uiThemeScale(theme, 1)), theme->border);

    if (CHROME_SHOW_PROGRESS && ctx->model->loading) {
        percent = CLAMP(ctx->model->progress, 0, 100);

        if (percent <= 0)
            percent = 8;

        uiFillRect(painter, uiRectMake(ctx->content.x,
                                       bar->rect.y + bar->rect.h - uiThemeScale(theme, 2),
                                       ctx->content.w * percent / 100,
                                       uiThemeScale(theme, 2)),
                   theme->accent);
    }
}
