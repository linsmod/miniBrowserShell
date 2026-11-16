/*
 * ui_dialog.h - the shell's alert / confirm / prompt panel, as content.
 *
 * Like ui_menu.h this module knows nothing about a window: it measures itself,
 * paints into a UiPainter and answers already-translated business events
 * (UiPointerEvent / UiKeyEvent). The layered popup carrier and the delivery of
 * the answer belong to the shell (shell_dialog.h, P4d).
 *
 * The prompt reuses UiTextEdit, so typing, selection and the caret behave
 * exactly like the address bar.
 */

#ifndef AGAVE_UI_DIALOG_H
#define AGAVE_UI_DIALOG_H

#include "ui_event.h"
#include "ui_paint.h"
#include "ui_textedit.h"
#include "ui_theme.h"

#define UI_DIALOG_TEXT_MAX 512

/* kind: 0 alert (OK), 1 confirm (OK/Cancel), 2 prompt (input + OK/Cancel). */
typedef enum {
    UI_DIALOG_ALERT = 0,
    UI_DIALOG_CONFIRM = 1,
    UI_DIALOG_PROMPT = 2
} UiDialogKind;

/* What one event did: the carrier repaints on PAINT and tears the popup down
 * on CLOSE (reading `accepted`; the answer text is the prompt's edit buffer). */
typedef enum {
    UI_DIALOG_ACTION_NONE = 0,   /* nothing changed */
    UI_DIALOG_ACTION_PAINT,      /* repaint the same surface */
    UI_DIALOG_ACTION_CLOSE       /* dismiss; `accepted` says which button */
} UiDialogAction;

typedef struct UiDialog {
    const UiTheme* theme;
    int  kind;
    char text[UI_DIALOG_TEXT_MAX];
    UiTextEdit edit;
    int  hot;        /* 0 none, 1 ok, 2 cancel - hover state */
    int  accepted;   /* valid once an event returned CLOSE */
} UiDialog;

/* Sets the content up. `initial` seeds the prompt (ignored for alert/confirm).
 * The prompt starts fully selected, like a browser prompt. */
void uiDialogInit(UiDialog* dialog, const UiTheme* theme, int kind,
                  const char* text, const char* initial);

/* The surface size the content wants, in DIPs scaled by the theme. */
void uiDialogMeasure(const UiDialog* dialog, int* width, int* height);

/* Paints at the surface origin (the painter already spans width x height). */
void uiDialogPaint(UiDialog* dialog, UiPainter* painter);

/* Hover / click / keyboard. `event` coordinates are surface client pixels. */
UiDialogAction uiDialogPointer(UiDialog* dialog, const UiPointerEvent* event);
UiDialogAction uiDialogKey(UiDialog* dialog, const UiKeyEvent* event);

#endif /* AGAVE_UI_DIALOG_H */
