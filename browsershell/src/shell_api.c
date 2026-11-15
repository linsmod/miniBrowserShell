/*
 * shell_api.c - ShellHost implementation.
 *
 * Thin: every entry forwards to main.c's shellState*() so there is one copy of
 * the shell's state. The exceptions are documented below (res() has no pages yet
 * in S1, menu/dialog are not implemented until the non-modal surfaces land).
 */

#include <stdio.h>
#include <string.h>

#include <windows.h>

#include "agb_log.h"
#include "shell_api.h"
#include "shell_host.h"
#include "shell_pages.h"
#include "ui_menu_host.h"
#include "ui_dialog.h"

static int host_get(void* user, const char* key, char* out, int cap)
{
    (void)user;
    return shellStateGet(key, out, cap);
}

static int host_set(void* user, const char* key, const char* json)
{
    (void)user;
    return shellStateSet(key, json);
}

static int host_del(void* user, const char* key)
{
    (void)user;
    return shellStateDel(key);
}

static int host_query(void* user, const char* q, char* out, int cap)
{
    (void)user;
    return shellStateQuery(q, out, cap);
}

static int host_action(void* user, const char* name, const char* json)
{
    (void)user;
    return shellStateAction(name, json);
}

/* S1: the default internal pages are still generated inside the adapter; the
 * resource table moves here in S2. Until then nothing is served, which is a
 * legitimate answer for a view that draws its own pages. */
static int host_res(void* user, const char* url, void* out, int cap)
{
    (void)user;

    if (!url || !url[0])
        return 0;

    return shellPageFetch(url, out, cap);
}

/* One menu at a time; the shell's non-modal popup borrows these labels and the
 * UiMenu itself, so they must outlive the call. */
static UiMenu s_hostMenu;
static char   s_hostMenuLabels[64][128];
static ShellIntDone s_menuDone;
static void*        s_menuCtx;

/* Runs on the shell's message handling once the popup closes. The reopen
 * sentinel is an internal shell gesture, not a menu choice. */
static void hostMenuFinished(void* ctx, int id)
{
    ShellIntDone done = s_menuDone;
    void* user = s_menuCtx;

    (void)ctx;

    s_menuDone = NULL;
    s_menuCtx = NULL;

    if (done)
        done(user, id == UI_MENU_REOPEN ? 0 : id);
}

static int host_menu(void* user, const ShellMenuItem* items, int count, int x,
                     int y, ShellIntDone done, void* ctx)
{
    (void)user;

    if (!items || count <= 0 ||
        count > (int)(sizeof(s_hostMenuLabels) / sizeof(s_hostMenuLabels[0])))
        return SHELL_ERR_BAD_KEY;

    uiMenuInit(&s_hostMenu);

    {
        int i;

        for (i = 0; i < count; ++i) {
            int id = items[i].id;
            unsigned flags = 0;

            if (!items[i].label || !items[i].label[0] || id == 0) {
                uiMenuAddSeparator(&s_hostMenu);
                continue;
            }

            _snprintf(s_hostMenuLabels[i], sizeof(s_hostMenuLabels[i]), "%s",
                      items[i].label);
            s_hostMenuLabels[i][sizeof(s_hostMenuLabels[i]) - 1] = 0;

            if (items[i].flags & SHELL_MENU_ITEM_DISABLED)
                flags |= UI_MENU_ITEM_DISABLED;

            uiMenuAdd(&s_hostMenu, s_hostMenuLabels[i], items[i].shortcut, id, flags,
                      (items[i].flags & SHELL_MENU_ITEM_CHECKED) ? UI_MENU_ICON_CHECK
                                                                 : UI_MENU_ICON_NONE,
                      NULL);
        }
    }

    uiMenuTrim(&s_hostMenu);

    if (s_hostMenu.count <= 0)
        return SHELL_ERR_BAD_KEY;

    s_menuDone = done;
    s_menuCtx = ctx;

    if (shellStateMenuShow(&s_hostMenu, x, y, hostMenuFinished, NULL) != 0) {
        s_menuDone = NULL;
        s_menuCtx = NULL;
        return SHELL_ERR_UNSUPPORTED;
    }

    return 0;
}

static ShellTextDone s_dialogDone;
static void*         s_dialogCtx;

static void hostDialogFinished(void* ctx, const char* text)
{
    ShellTextDone done = s_dialogDone;
    void* user = s_dialogCtx;

    (void)ctx;

    s_dialogDone = NULL;
    s_dialogCtx = NULL;

    /* NULL means the user cancelled; the ABI keeps that distinct from "". */ 
    if (done)
        done(user, text);
}

static int host_dialog(void* user, int kind, const char* text, const char* initial,
                       ShellTextDone done, void* ctx)
{
    (void)user;

    if (!done)
        return SHELL_ERR_BAD_KEY;

    s_dialogDone = done;
    s_dialogCtx = ctx;

    if (shellStateDialogShow(kind < 0 ? 0 : (kind > 2 ? 2 : kind), text, initial,
                             hostDialogFinished, NULL) != 0) {
        s_dialogDone = NULL;
        s_dialogCtx = NULL;
        return SHELL_ERR_UNSUPPORTED;
    }

    return 0;
}

static int host_panel(void* user, int panel, int visible)
{
    (void)user;

    switch (panel) {
    case 0: return shellStatePanel("find", visible);
    case 1: return shellStatePanel("downloads", visible);
    default: return SHELL_ERR_BAD_KEY;
    }
}

static int host_popup(void* user, int kind, const char* text, int ms)
{
    (void)user;
    (void)ms;
    return shellStatePopup(text, kind);
}

static int host_tabs(void* user, int action, int index, const char* url)
{
    static const char* names[] = { "new", "close", "activate", "navigate" };

    (void)user;

    if (action < 0 || action > 3)
        return SHELL_ERR_BAD_KEY;

    return shellStateTabs(names[action], index, url);
}

static int host_clipboard(void* user, int action, char* text, int cap)
{
    (void)user;
    return shellStateClipboard(action, text, cap);
}

static void host_status(void* user, const char* text)
{
    (void)user;
    shellStateStatus(text);
}

static void host_log(void* user, int level, const char* text)
{
    (void)user;
    (void)level;
    agbLog(AGB_LOG_SHELL, "view: %s", text ? text : "");
}

static const ShellHost kShellHost = {
    sizeof(ShellHost),
    SHELL_HOST_VERSION,
    NULL,
    host_get,
    host_set,
    host_del,
    host_query,
    host_action,
    host_res,
    host_menu,
    host_dialog,
    host_panel,
    host_popup,
    host_tabs,
    host_clipboard,
    host_status,
    host_log,
};

const ShellHost* shellHostTable(void)
{
    return &kShellHost;
}

/* A headless sanity pass over the table (AGB_TEST_SHELL_API=1). It only uses
 * public entries, so it doubles as documentation of the call order a view uses. */
void shellApiSelfTest(void)
{
    const ShellHost* host = shellHostTable();
    char buf[1024];
    int n;

    if (!host) {
        agbLog(AGB_LOG_SHELL, "shell-api: no table");
        return;
    }

    n = host->get(host->user, "settings.theme", buf, (int)sizeof(buf));
    agbLog(AGB_LOG_SHELL, "shell-api: get theme -> %d %s (pid=%lu)", n,
           n > 0 ? buf : "", (unsigned long)GetCurrentProcessId());

    n = host->get(host->user, "settings", buf, (int)sizeof(buf));
    agbLog(AGB_LOG_SHELL, "shell-api: get container -> %d (pid=%lu)", n,
           (unsigned long)GetCurrentProcessId());

    n = host->set(host->user, "settings", "{}");
    agbLog(AGB_LOG_SHELL, "shell-api: set container (should be read-only) -> %d (pid=%lu)",
           n, (unsigned long)GetCurrentProcessId());

    n = host->query(host->user, "history?limit=5", buf, (int)sizeof(buf));
    agbLog(AGB_LOG_SHELL, "shell-api: query history -> %d %.120s (pid=%lu)", n,
           n > 0 ? buf : "", (unsigned long)GetCurrentProcessId());

    n = host->query(host->user, "bookmarks", buf, (int)sizeof(buf));
    agbLog(AGB_LOG_SHELL, "shell-api: query bookmarks -> %d (pid=%lu)", n,
           (unsigned long)GetCurrentProcessId());

    n = host->action(host->user, "session.save", NULL);
    agbLog(AGB_LOG_SHELL, "shell-api: action session.save -> %d (pid=%lu)", n,
           (unsigned long)GetCurrentProcessId());

    n = host->res(host->user, SHELL_SETTING_PAGE_HTML_URL, NULL, 0);
    agbLog(AGB_LOG_SHELL, "shell-api: res settings.html -> %d (pid=%lu)", n,
           (unsigned long)GetCurrentProcessId());

    n = host->res(host->user, "minishell://downloads.html", NULL, 0);
    agbLog(AGB_LOG_SHELL, "shell-api: res downloads.html -> %d (pid=%lu)", n,
           (unsigned long)GetCurrentProcessId());

    n = host->query(host->user, "downloads", buf, (int)sizeof(buf));
    agbLog(AGB_LOG_SHELL, "shell-api: query downloads -> %d %.80s (pid=%lu)", n,
           n > 0 ? buf : "", (unsigned long)GetCurrentProcessId());
}
