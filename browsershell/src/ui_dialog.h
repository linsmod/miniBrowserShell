/*
 * ui_dialog.h - the shell's own dialog surface (alert / confirm / prompt).
 *
 * Same shape as the menu host: a layered popup drawn by the shell, shown and
 * returned from immediately, with the answer delivered later. No nested message
 * loop, so a view can ask for a dialog from inside its own call.
 */

#ifndef AGAVE_UI_DIALOG_H
#define AGAVE_UI_DIALOG_H

#include <windows.h>
#include "ui_theme.h"

/* Sent to the owner window when the dialog closes; wParam is 1 for accept,
 * 0 for cancel/dismiss. The owner then calls uiDialogDeliver(). */
#define UI_DIALOG_MSG_DONE (WM_APP + 0x72)

/* kind: 0 alert (OK), 1 confirm (OK/Cancel), 2 prompt (input + OK/Cancel).
 * Returns 1 when the dialog is on screen, 0 when it could not be shown.
 * `done` runs on the owner's stack with the answer text: NULL when cancelled,
 * otherwise the input ("" for alert/confirm). */
int  uiDialogShow(const UiTheme* theme, HWND owner, int kind, const char* text,
                  const char* initial,
                  void (*done)(void* ctx, const char* text), void* ctx);
void uiDialogDeliver(void);
void uiDialogCancel(void);

#endif /* AGAVE_UI_DIALOG_H */
