/*
 * ui_command.h - the command IDs the chrome's buttons emit.
 *
 * A component that owns buttons (window controls, toolbar, find bar) needs the
 * ids it hands to uiButtonInit, and it must not include ui_chrome.h, so the ids
 * live here. main.c aliases ID_* to these; the numbers are the historical
 * WM_COMMAND IDs and must not change (menu handlers and probes grep them).
 */

#ifndef AGAVE_UI_COMMAND_H
#define AGAVE_UI_COMMAND_H

#define UI_CMD_BACK       1001
#define UI_CMD_FORWARD    1002
#define UI_CMD_RELOAD     1003
#define UI_CMD_STOP       1004
#define UI_CMD_ADDRESS    1005
#define UI_CMD_GO         1006
#define UI_CMD_NEWTAB     1007
#define UI_CMD_MENU       1009
#define UI_CMD_FIND_EDIT  1010
#define UI_CMD_FIND_NEXT  1011
#define UI_CMD_FIND_PREV  1012
#define UI_CMD_FIND_CLOSE 1013
#define UI_CMD_MINIMIZE   1014
#define UI_CMD_MAXIMIZE   1015
#define UI_CMD_CLOSE_WINDOW 1016

#endif /* AGAVE_UI_COMMAND_H */
