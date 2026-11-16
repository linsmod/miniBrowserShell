/*
 * shell_dialog.h - orchestration for the dialog content (ui_dialog.c) on a
 * popup carrier (platform_win32.c, P4d).
 *
 * Same split as the menu (shell_menu.h): the content measures, paints and
 * decides; the carrier is a window; this module knows when a dialog opens,
 * what dismisses it and where the answer goes. One dialog at a time, and the
 * completion never runs on the stack that dismissed it - the carrier posts
 * UI_DIALOG_MSG_DONE to the owner and the shell runs it there.
 */

#ifndef AGAVE_SHELL_DIALOG_H
#define AGAVE_SHELL_DIALOG_H

#include <windows.h>

#include "ui_theme.h"

/* Sent to the owner window when the dialog closed; wParam is 1 for accept,
 * 0 for cancel/dismiss. The shell answers it with shellDialogDeliver(). */
#define UI_DIALOG_MSG_DONE (WM_APP + 0x73)

/* Posted to the carrier itself by the orchestration: close from a message, so
 * a click handler never tears down the window it runs on (same shape as the
 * menu's DONE). */
#define UI_DIALOG_MSG_CLOSE (WM_APP + 0x74)

/* kind: 0 alert (OK), 1 confirm (OK/Cancel), 2 prompt (input + OK/Cancel).
 * Returns 1 when the dialog is on screen, 0 when it could not be shown.
 * `done` runs on the owner's stack with the answer text: NULL when cancelled,
 * otherwise the input ("" for alert/confirm). */
int  shellDialogShow(const UiTheme* theme, HWND owner, int kind,
                     const char* text, const char* initial,
                     void (*done)(void* ctx, const char* text), void* ctx);

/* Closes the dialog without an answer (Escape / test teardown). */
void shellDialogCancel(void);

/* Runs the completion recorded at show time (the owner's DONE turn). */
void shellDialogDeliver(void);

#endif /* AGAVE_SHELL_DIALOG_H */
