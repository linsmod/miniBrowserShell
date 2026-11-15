/*
 * shell_api.h - the shell's implementation of ShellHost, and the hooks main.c
 * provides for it.
 *
 * The table is the one object a view receives via agave_webview_set_host(). It
 * forwards to shellState*() so the shell's own state (prefs, history arrays,
 * the SQLite store) stays authoritative: the API is a skin, not a second copy.
 */

#ifndef AGAVE_SHELL_API_H
#define AGAVE_SHELL_API_H

#include "shell_host.h"

/* The process-wide table (stateless; `user` is unused for now). */
const ShellHost* shellHostTable(void);

/* --- implemented by main.c ------------------------------------------------
 * JSON in / JSON out. Return conventions match ShellHost:
 *   get/set/del: bytes written, 0 unknown key, <0 error
 *   query:       bytes written, 0 nothing, <0 error
 *   action:      0 ok, <0 error
 */
int  shellStateGet(const char* key, char* out, int cap);
int  shellStateSet(const char* key, const char* json);
int  shellStateDel(const char* key);
int  shellStateQuery(const char* q, char* out, int cap);
int  shellStateAction(const char* name, const char* json);

/* UI hooks: implemented in main.c, callable from the host table. */
int  shellStatePanel(const char* panel, int visible);
int  shellStatePopup(const char* text, int kind, int ms);
int  shellStateTabs(const char* action, int index, const char* url);
int  shellStateClipboard(int get, char* text, int cap);
void shellStateStatus(const char* text);

/* Shows a menu non-modally (the UiMenu built by shell_api.c) and returns 0 when
 * it is on screen. The completion arrives through uiMenuHostDeliver(). */
int  shellStateMenuShow(void* uiMenu, int x, int y,
                        void (*done)(void* ctx, int id), void* ctx);

/* Shows the shell dialog surface (alert/confirm/prompt) non-modally. */
int  shellStateDialogShow(int kind, const char* text, const char* initial,
                          void (*done)(void* ctx, const char* text), void* ctx);

/* Test seam (AGB_TEST_SHELL_API): exercises the table and logs results. */
void shellApiSelfTest(void);

#endif /* AGAVE_SHELL_API_H */
