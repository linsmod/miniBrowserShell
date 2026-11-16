/*
 * ui_dialog.c - alert / confirm / prompt as content (P4d).
 *
 * No window, no capture, no layered present: the shell puts this panel on a
 * popup carrier (platform_win32.c) and feeds it UiPointerEvent / UiKeyEvent.
 * The content owns layout, painting and the dismiss decision; the shell owns
 * the answer's delivery.
 */

#include <stdio.h>
#include <string.h>

#include "ui_dialog.h"

/* The panel's fixed metrics, in theme-scaled DIPs. */
#define DIALOG_WIDTH      420
#define DIALOG_HEIGHT     160
#define DIALOG_HEIGHT_IN  190
#define DIALOG_MARGIN     16
#define DIALOG_PAD        18
#define DIALOG_BUTTON_W   88
#define DIALOG_BUTTON_H   32
#define DIALOG_TITLE_H    58
#define DIALOG_FIELD_H    30
#define DIALOG_ROUND      12
#define DIALOG_CORNER     6

/* --- layout --------------------------------------------------------------- */

static void dialogLayout(const UiDialog* d, UiRect* field, UiRect* ok,
                         UiRect* cancel)
{
    int margin = uiThemeScale(d->theme, DIALOG_MARGIN);
    int pad = uiThemeScale(d->theme, DIALOG_PAD);
    int buttonW = uiThemeScale(d->theme, DIALOG_BUTTON_W);
    int buttonH = uiThemeScale(d->theme, DIALOG_BUTTON_H);
    int width = uiThemeScale(d->theme, DIALOG_WIDTH);
    int height = uiThemeScale(d->theme, d->kind == UI_DIALOG_PROMPT
                                           ? DIALOG_HEIGHT_IN
                                           : DIALOG_HEIGHT);
    int buttonsY = height - margin - buttonH;

    field->x = pad;
    field->y = pad + uiThemeScale(d->theme, DIALOG_TITLE_H);
    field->w = width - pad * 2;
    field->h = uiThemeScale(d->theme, DIALOG_FIELD_H);

    ok->x = width - pad - buttonW;
    ok->y = buttonsY;
    ok->w = buttonW;
    ok->h = buttonH;

    cancel->x = ok->x - uiThemeScale(d->theme, 8) - buttonW;
    cancel->y = buttonsY;
    cancel->w = buttonW;
    cancel->h = buttonH;
}

/* --- model ---------------------------------------------------------------- */

void uiDialogInit(UiDialog* dialog, const UiTheme* theme, int kind,
                  const char* text, const char* initial)
{
    memset(dialog, 0, sizeof(*dialog));
    dialog->theme = theme;
    dialog->kind = kind < UI_DIALOG_ALERT ? UI_DIALOG_ALERT
                   : (kind > UI_DIALOG_PROMPT ? UI_DIALOG_PROMPT : kind);

    _snprintf(dialog->text, sizeof(dialog->text), "%s", text ? text : "");
    dialog->text[sizeof(dialog->text) - 1] = 0;

    uiTextEditInit(&dialog->edit);

    if (initial && initial[0])
        uiTextEditSetText(&dialog->edit, initial);

    uiTextEditSelectAll(&dialog->edit);
}

void uiDialogMeasure(const UiDialog* dialog, int* width, int* height)
{
    if (width)
        *width = uiThemeScale(dialog->theme, DIALOG_WIDTH);
    if (height)
        *height = uiThemeScale(dialog->theme, dialog->kind == UI_DIALOG_PROMPT
                                                 ? DIALOG_HEIGHT_IN
                                                 : DIALOG_HEIGHT);
}

/* --- painting ------------------------------------------------------------- */

void uiDialogPaint(UiDialog* d, UiPainter* p)
{
    UiRect field;
    UiRect ok;
    UiRect cancel;
    UiRect r;
    int width;
    int height;

    if (!d || !p)
        return;

    dialogLayout(d, &field, &ok, &cancel);
    uiDialogMeasure(d, &width, &height);

    r = uiRectMake(0, 0, width, height);
    uiFillRoundRect(p, r, uiThemeScale(d->theme, DIALOG_ROUND),
                    d->theme->menu_bg);
    uiStrokeRoundRect(p, r, uiThemeScale(d->theme, DIALOG_ROUND),
                      d->theme->menu_border, 1.0f);

    r = uiRectMake(uiThemeScale(d->theme, DIALOG_PAD),
                   uiThemeScale(d->theme, 16),
                   width - uiThemeScale(d->theme, DIALOG_PAD) * 2,
                   uiThemeScale(d->theme, 26));
    uiText(p, d->text, r, d->theme->font_ui, d->theme->text, UI_ALIGN_LEFT);

    if (d->kind == UI_DIALOG_PROMPT) {
        UiRect box = field;

        uiFillRoundRect(p, box, uiThemeScale(d->theme, DIALOG_CORNER),
                        d->theme->window);
        uiStrokeRoundRect(p, box, uiThemeScale(d->theme, DIALOG_CORNER),
                          d->theme->border, 1.0f);
        uiTextEditPaint(&d->edit, p, d->theme, d->theme->font_ui,
                        box, "", d->theme->text, d->theme->hover, 1);
    }

    uiFillRoundRect(p, ok, uiThemeScale(d->theme, DIALOG_CORNER),
                    d->hot == 1 ? d->theme->accent : d->theme->menu_hover);
    uiText(p, "OK", ok, d->theme->font_ui,
           d->hot == 1 ? d->theme->window : d->theme->text, UI_ALIGN_CENTER);

    if (d->kind != UI_DIALOG_ALERT) {
        uiFillRoundRect(p, cancel, uiThemeScale(d->theme, DIALOG_CORNER),
                        d->hot == 2 ? d->theme->menu_hover
                                    : d->theme->menu_bg);
        uiText(p, "Cancel", cancel, d->theme->font_ui, d->theme->text,
               UI_ALIGN_CENTER);
    }
}

/* --- input ---------------------------------------------------------------- */

static int pointInside(const UiRect* r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

UiDialogAction uiDialogPointer(UiDialog* d, const UiPointerEvent* event)
{
    UiRect field;
    UiRect ok;
    UiRect cancel;

    if (!d || !event)
        return UI_DIALOG_ACTION_NONE;

    dialogLayout(d, &field, &ok, &cancel);

    switch (event->kind) {
    case UI_POINTER_MOVE: {
        int hot = 0;

        if (pointInside(&ok, event->x, event->y))
            hot = 1;
        else if (d->kind != UI_DIALOG_ALERT &&
                 pointInside(&cancel, event->x, event->y))
            hot = 2;

        if (hot != d->hot) {
            d->hot = hot;
            return UI_DIALOG_ACTION_PAINT;
        }

        return UI_DIALOG_ACTION_NONE;
    }

    case UI_POINTER_DOWN:
        if (event->button != 1)
            return UI_DIALOG_ACTION_NONE;

        if (pointInside(&ok, event->x, event->y)) {
            d->accepted = 1;
            return UI_DIALOG_ACTION_CLOSE;
        }

        if (d->kind != UI_DIALOG_ALERT &&
            pointInside(&cancel, event->x, event->y)) {
            d->accepted = 0;
            return UI_DIALOG_ACTION_CLOSE;
        }

        if (d->kind == UI_DIALOG_PROMPT &&
            pointInside(&field, event->x, event->y)) {
            uiTextEditClick(&d->edit, d->theme, d->theme->font_ui,
                            event->x - field.x -
                                uiThemeScale(d->theme, 8),
                            (event->mods & UI_MOD_SHIFT) != 0);
            return UI_DIALOG_ACTION_PAINT;
        }

        return UI_DIALOG_ACTION_NONE;

    default:
        return UI_DIALOG_ACTION_NONE;
    }
}

UiDialogAction uiDialogKey(UiDialog* d, const UiKeyEvent* event)
{
    UiTextEditAction action;

    if (!d || !event || !event->down)
        return UI_DIALOG_ACTION_NONE;

    if (d->kind == UI_DIALOG_PROMPT && event->typed) {
        action = uiTextEditKey(&d->edit, UI_KEY_NONE, event->text,
                               event->mods);

        return action == UI_TEXTEDIT_ACTION_CHANGED ? UI_DIALOG_ACTION_PAINT
                                                    : UI_DIALOG_ACTION_NONE;
    }

    if (event->typed)
        return UI_DIALOG_ACTION_NONE;

    if (event->key == UI_KEY_ESCAPE) {
        d->accepted = 0;
        return UI_DIALOG_ACTION_CLOSE;
    }

    if (event->key == UI_KEY_ENTER) {
        d->accepted = 1;
        return UI_DIALOG_ACTION_CLOSE;
    }

    if (d->kind == UI_DIALOG_PROMPT) {
        action = uiTextEditKey(&d->edit, (UiKey)event->key, 0, event->mods);

        return action != UI_TEXTEDIT_ACTION_NONE ? UI_DIALOG_ACTION_PAINT
                                                 : UI_DIALOG_ACTION_NONE;
    }

    return UI_DIALOG_ACTION_NONE;
}
