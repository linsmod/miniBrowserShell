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
        UiRect text_rect = uiRectMake(icon.x + icon.w + pad, pill.y,
                                      bar->go.rect.x - (icon.x + icon.w + pad) -
                                          uiThemeScale(theme, 6),
                                      pill.h);

        if (ctx->address_edit) {
            /* Offscreen field: selection, text and caret are part of the pill. */
            uiTextEditPaint((UiTextEdit*)ctx->address_edit, painter, theme,
                            theme->font_address, text_rect,
                            "Search or enter address", theme->text,
                            theme->text_faint);
        } else {
            const char* text = ctx->model->address[0] ? ctx->model->address
                                                      : "Search or enter address";

            uiText(painter, text, text_rect, theme->font_address,
                   ctx->model->address[0] ? theme->text : theme->text_faint,
                   UI_ALIGN_LEFT);
        }
    }

    uiButtonPaint(&bar->go, theme, painter);
}

void uiToolbarLayout(UiToolbar* bar, const UiTheme* theme, int width, int top)
{
    int pad;
    int gap;
    int button_w;
    int button_h;
    int toolbar_h;
    int y;
    int x;

    if (!bar || !theme)
        return;

    pad = uiThemeScale(theme, 6);
    gap = uiThemeScale(theme, 2);
    button_w = theme->button_w;
    button_h = theme->button_h;
    toolbar_h = theme->toolbar_h;

    bar->rect = uiRectMake(0, top, width, toolbar_h);

    y = top + (toolbar_h - button_h) / 2;
    x = pad;

    bar->back.rect = uiRectMake(x, y, button_w, button_h);
    x += button_w + gap;
    bar->forward.rect = uiRectMake(x, y, button_w, button_h);
    x += button_w + gap;
    bar->reload.rect = uiRectMake(x, y, button_w, button_h);
    x += button_w + gap;

    /* Chrome has no divider between the nav buttons and the omnibox; the
     * gap alone groups them. */
    bar->separator = uiRectMake(0, 0, 0, 0);
    x += uiThemeScale(theme, 8);

    {
        int menu_x = width - pad - button_w;
        int address_x = x + uiThemeScale(theme, 4);
        int address_right = menu_x - uiThemeScale(theme, 8);
        int address_h = theme->address_h;
        int address_y = top + (toolbar_h - address_h) / 2;
        int go_size = uiThemeScale(theme, 28);
        int edit_x;
        int edit_w;

        bar->menu.rect = uiRectMake(menu_x, y, button_w, button_h);

        if (address_right < address_x + uiThemeScale(theme, 120))
            address_right = address_x + uiThemeScale(theme, 120);
        if (address_right > width - pad)
            address_right = width - pad;

        bar->address = uiRectMake(address_x, address_y,
                                  address_right - address_x, address_h);
        bar->address_icon = uiRectMake(address_x + uiThemeScale(theme, 11),
                                       address_y + (address_h - uiThemeScale(theme, 16)) / 2,
                                       uiThemeScale(theme, 16), uiThemeScale(theme, 16));

        bar->go.rect = uiRectMake(
            bar->address.x + bar->address.w - uiThemeScale(theme, 4) - go_size,
            address_y + (address_h - go_size) / 2,
            go_size, go_size);
        bar->go.icon = UI_ICON_ARROW_RIGHT;

        edit_x = bar->address_icon.x + bar->address_icon.w + uiThemeScale(theme, 8);
        edit_w = bar->go.rect.x - edit_x - uiThemeScale(theme, 6);

        if (edit_w < uiThemeScale(theme, 40))
            edit_w = uiThemeScale(theme, 40);

        bar->edit = uiRectMake(edit_x,
                               address_y + (address_h - uiThemeScale(theme, 20)) / 2,
                               edit_w, uiThemeScale(theme, 20));
    }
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

UiPart uiToolbarHit(const UiToolbar* bar, int x, int y)
{
    if (!bar)
        return UI_PART_NONE;

    if (uiButtonHit(&bar->back, x, y)) return UI_PART_BACK;
    if (uiButtonHit(&bar->forward, x, y)) return UI_PART_FORWARD;
    if (uiButtonHit(&bar->reload, x, y)) return UI_PART_RELOAD;
    if (uiButtonHit(&bar->go, x, y)) return UI_PART_GO;
    if (uiButtonHit(&bar->menu, x, y)) return UI_PART_MENU;

    if (uiRectContains(bar->address, x, y))
        return UI_PART_ADDRESS;

    return UI_PART_NONE;
}

UiRect uiToolbarPartRect(const UiToolbar* bar, UiPart part)
{
    if (!bar)
        return uiRectMake(0, 0, 0, 0);

    switch (part) {
    case UI_PART_BACK:    return bar->back.rect;
    case UI_PART_FORWARD: return bar->forward.rect;
    case UI_PART_RELOAD:  return bar->reload.rect;
    /* The Go button lives inside the pill and hovering it also tints the pill,
     * so the pill is the unit. */
    case UI_PART_GO:      return bar->address;
    case UI_PART_MENU:    return bar->menu.rect;
    case UI_PART_ADDRESS: return bar->address;
    default:              break;
    }

    return uiRectMake(0, 0, 0, 0);
}
