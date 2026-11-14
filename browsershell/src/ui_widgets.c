/*
 * ui_widgets.c - UiButton and UiTabStrip.
 */

#include "ui_widgets.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* small helpers                                                             */
/* ------------------------------------------------------------------------- */

static int tabVisible(const UiChromeModel* model, int index)
{
    return index >= 0 && index < UI_MAX_TABS && model->tabs[index].used;
}

static wchar_t firstCharacter(const char* utf8)
{
    wchar_t wide[8];
    int n;
    int i;

    if (!utf8 || !utf8[0])
        return L'?';

    n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, 8);

    if (n <= 0)
        return L'?';

    for (i = 0; i < n - 1; ++i) {
        if (wide[i] != L' ' && wide[i] != L'\t')
            return wide[i];
    }

    return L'?';
}

/* Stable, pleasant color per site: same URL -> same chip color. */
static unsigned faviconColor(const char* url)
{
    static const unsigned palette[] = {
        0xFF1A73E8, 0xFFD93025, 0xFF188038, 0xFFE37400,
        0xFF9334E6, 0xFF00897B, 0xFF3949AB, 0xFFC5221F,
        0xFF6D4C41, 0xFF00838F
    };
    unsigned hash = 2166136261u;
    const char* p;

    for (p = url ? url : ""; *p; ++p) {
        hash ^= (unsigned char)*p;
        hash *= 16777619u;
    }

    return palette[hash % (sizeof(palette) / sizeof(palette[0]))];
}

void uiFaviconChipEx(UiPainter* painter, const UiTheme* theme,
                     UiRect rect, const UiFavicon* icon, const char* url,
                     const char* title)
{
    unsigned color = faviconColor(url);
    wchar_t letter[2];
    UiRect text;

    if (icon) {
        uiFaviconPaint(painter, icon, rect);
        return;
    }

    uiFillRoundRect(painter, rect, uiThemeScale(theme, 4), color);

    letter[0] = firstCharacter(title && title[0] ? title : url);
    letter[1] = 0;

    text = uiRectMake(rect.x, rect.y, rect.w, rect.h);
    uiTextW(painter, letter, text, theme->font_small, 0xFFFFFFFF, UI_ALIGN_CENTER);
}

/* Public for the tab-search popup, which lists tabs that are not in the strip. */
void uiFaviconChip(UiPainter* painter, const UiTheme* theme,
                   UiRect rect, const char* url, const char* title)
{
    uiFaviconChipEx(painter, theme, rect, NULL, url, title);
}

/* ------------------------------------------------------------------------- */
/* UiButton                                                                  */
/* ------------------------------------------------------------------------- */

void uiButtonInit(UiButton* button, int id, UiIcon icon)
{
    if (!button)
        return;

    memset(button, 0, sizeof(*button));
    button->id = id;
    button->icon = icon;
    button->enabled = 1;
    button->visible = 1;
    uiAnimInit(&button->hover_fade, 0.0f);
}

void uiButtonReset(UiButton* button)
{
    if (!button)
        return;

    button->hover = 0;
    button->pressed = 0;
    uiAnimInit(&button->hover_fade, 0.0f);
}

/* Pointer left the button: the state change starts a fade out at `now_ms`, so
 * the tint drains instead of vanishing. */
void uiButtonLeave(UiButton* button, unsigned now_ms)
{
    if (!button)
        return;

    button->hover = 0;
    button->pressed = 0;

    if (button->hover_fade.target != 0.0f)
        uiAnimTarget(&button->hover_fade, 0.0f, now_ms);
}

int uiButtonTick(UiButton* button, unsigned now_ms)
{
    if (!button)
        return 0;

    return uiAnimTick(&button->hover_fade, now_ms);
}

void uiButtonSnapHover(UiButton* button)
{
    if (!button)
        return;

    button->hover_fade.value = (button->hover && button->enabled) ? 1.0f : 0.0f;
    button->hover_fade.from = button->hover_fade.value;
    button->hover_fade.target = button->hover_fade.value;
    button->hover_fade.active = 0;
}

void uiButtonPaint(UiButton* button, const UiTheme* theme, UiPainter* painter)
{
    UiRect icon;
    unsigned background = 0;
    unsigned color;
    int hovered;
    float fade;

    if (!button || !button->visible || button->rect.w <= 0 || button->rect.h <= 0)
        return;

    hovered = button->hover && button->enabled;
    fade = button->hover_fade.value;

    if (button->window_control) {
        unsigned hover_bg = button->danger ? theme->window_close_hover
                                          : theme->button_hover;

        /* Title-bar buttons run the full tab-strip height, like Chrome's. */
        if (button->danger && (button->pressed || hovered))
            background = theme->window_close_hover;
        else if (button->pressed && button->enabled)
            background = theme->button_pressed;
        else if (fade > 0.0f)
            background = uiColorScaleAlpha(hover_bg, fade);

        if (background)
            uiFillRect(painter, button->rect, background);

        if (button->danger && (button->pressed || hovered))
            color = 0xFFFFFFFFu;
        else if (!button->enabled)
            color = theme->text_faint;
        else
            color = theme->icon;

        {
            int size = uiThemeScale(theme, 16);
            int cx = button->rect.x + button->rect.w / 2;
            int cy = button->rect.y + button->rect.h / 2;

            icon = uiRectMake(cx - size / 2, cy - size / 2, size, size);
        }

        uiIcon(painter, button->icon, icon, color, (1.4f * theme->scale));
        return;
    }

    /* Chrome's toolbar icon buttons get a circular tint, not a rounded
     * square; the radius is the full button so the shape reads as a circle
     * even at 125%/150%. */
    if (button->pressed && button->enabled)
        background = theme->button_pressed;
    else if (button->toggled)
        background = theme->button_pressed;
    else if (fade > 0.0f)
        background = uiColorScaleAlpha(theme->button_hover, fade);

    if (background) {
        int cx = button->rect.x + button->rect.w / 2;
        int cy = button->rect.y + button->rect.h / 2;
        int radius = (button->rect.w < button->rect.h ? button->rect.w
                                                      : button->rect.h) / 2;

        uiFillCircle(painter, cx, cy, radius, background);
    }

    if (!button->enabled)
        color = theme->text_faint;
    else if (button->toggled)
        color = theme->text;
    else
        color = theme->icon;

    /* A fixed 8 px inset was only right for the 32 px toolbar buttons; the
     * 24 px find-bar buttons were left with an 8 px glyph box (chevrons ~3 px
     * wide). Size the box off the button instead, capped at Chrome's 16 px. */
    {
        int side = button->rect.w < button->rect.h ? button->rect.w : button->rect.h;
        int box = side - uiThemeScale(theme, 8);
        int cx = button->rect.x + button->rect.w / 2;
        int cy = button->rect.y + button->rect.h / 2;

        if (box > uiThemeScale(theme, 16))
            box = uiThemeScale(theme, 16);
        if (box < uiThemeScale(theme, 10))
            box = uiThemeScale(theme, 10);

        icon = uiRectMake(cx - box / 2, cy - box / 2, box, box);
    }

    uiIcon(painter, button->icon, icon, color, (1.7f * theme->scale));

    /* Enabled glyphs are stamped a second time at the very same spot: the
     * antialiased edge pixels accumulate, so the stroke reads darker and bolder
     * than a single pass. That is all the "can go back" cue needs - no second
     * palette entry and no per-state stroke width. Disabled stays one faint
     * pass, which is what makes the two states tell apart in the light theme. */
    if (button->enabled)
        uiIcon(painter, button->icon, icon, color, (1.7f * theme->scale));
}

int uiButtonHit(const UiButton* button, int x, int y)
{
    return button && button->visible && button->enabled &&
           uiRectContains(button->rect, x, y);
}

static int buttonMouseUpdate(UiButton* button, const UiMouseEvent* event, int* fire)
{
    int inside;

    if (fire)
        *fire = 0;

    if (!button || !button->visible || !event)
        return 0;

    inside = button->enabled && uiRectContains(button->rect, event->x, event->y);

    switch (event->type) {
    case UI_MOUSE_MOVE:
        button->hover = inside;
        return inside;

    case UI_MOUSE_DOWN:
        if (!inside)
            return 0;
        button->pressed = 1;
        button->hover = 1;
        return 1;

    case UI_MOUSE_UP: {
        int wasPressed = button->pressed;

        button->pressed = 0;
        button->hover = inside;

        if (wasPressed && inside) {
            if (fire)
                *fire = 1;
            return 1;
        }

        return inside;
    }

    case UI_MOUSE_LEAVE:
        button->hover = 0;
        button->pressed = 0;
        return 0;

    default:
        return 0;
    }
}

void uiButtonSyncHover(UiButton* button, unsigned now_ms)
{
    float want;

    if (!button)
        return;

    want = (button->hover && button->enabled) ? 1.0f : 0.0f;

    if (button->hover_fade.target != want)
        uiAnimTarget(&button->hover_fade, want, now_ms);
}

int uiButtonMouse(UiButton* button, const UiMouseEvent* event, unsigned now_ms,
                  int* fire)
{
    int handled = buttonMouseUpdate(button, event, fire);

    /* The state change starts the fade right here, at the event's timestamp. */
    uiButtonSyncHover(button, now_ms);

    return handled;
}
