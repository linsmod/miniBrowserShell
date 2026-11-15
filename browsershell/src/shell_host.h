/*
 * shell_host.h - the C table a view calls into the shell with.
 *
 * This is the other half of the view contract: AgaveViewOps is what the shell
 * asks the view, ShellHost is what the view asks the shell. It is deliberately
 * flat and rendering-agnostic:
 *
 *   - data: leaf-level settings, collection queries, actions;
 *   - resources: optional default content (internal pages) by URL;
 *   - UI: menus/dialogs (async, the shell draws them as its own surfaces),
 *     panels, popups;
 *   - navigation/misc: tabs, clipboard, status, log.
 *
 * A view may have no page at all (NullEngineOps) and never call anything; a
 * view may also ignore internal pages entirely. Nothing here assumes HTML, a JS
 * engine, or a window.
 *
 * Threading: every function is called on the shell's UI thread. A view that
 * lives on another thread must post its request there itself.
 */

#ifndef AGAVE_SHELL_HOST_H
#define AGAVE_SHELL_HOST_H

#define SHELL_HOST_VERSION 2u

#define SHELL_ERR_BAD_KEY     (-1)
#define SHELL_ERR_READ_ONLY   (-2)
#define SHELL_ERR_DENIED      (-4)
#define SHELL_ERR_UNSUPPORTED (-5)

/* Internal page constants: the shell owns the URL and the data key; how (and
 * whether) the view renders it is the view's business. */
#define SHELL_SETTING_PAGE_URL      "minishell://settings"
#define SHELL_SETTING_PAGE_DATA_KEY "settings"
#define SHELL_SETTING_PAGE_HTML_URL "minishell://settings.html"

#define SHELL_MENU_ITEM_DISABLED 0x1u
#define SHELL_MENU_ITEM_CHECKED  0x2u
/* ShellMenuItem.submenu: index of the first child row in the same array, -1 for
 * a leaf. The children are contiguous (preorder: a parent is immediately
 * followed by its children) and the list ends at the first row whose `submenu`
 * is SHELL_MENU_SUB_END; that terminator row is not shown. Nesting deeper than
 * the shell's menu model allows is refused with SHELL_ERR_BAD_KEY. */
#define SHELL_MENU_SUB_END (-2)

/* panel() numbering is the shell's (a view passes the number, not an enum):
 *   FIND      - the find bar overlay (visible 0/1 toggles it)
 *   DOWNLOADS - the downloads page: visible 1 opens it in the active tab,
 *               visible 0 is a no-op (a page has nothing to "close"). */
#define SHELL_PANEL_FIND      0
#define SHELL_PANEL_DOWNLOADS 1

typedef void (*ShellIntDone)(void* ctx, int value);
typedef void (*ShellTextDone)(void* ctx, const char* text);

typedef struct ShellMenuItem {
    const char* label;      /* UTF-8; NULL = separator */
    const char* shortcut;   /* UTF-8 or NULL */
    int         id;         /* 0 for a separator */
    unsigned    flags;      /* SHELL_MENU_ITEM_* */
    int         submenu;    /* first child index, -1 = leaf, see SUB_END */
} ShellMenuItem;

typedef struct ShellHost {
    unsigned size;          /* sizeof(ShellHost), field-level compatibility */
    unsigned version;
    void*    user;

    /* --- data ------------------------------------------------------------- */
    /* Leaf keys only ("settings.theme", "settings.pages"); a container key
     * ("settings") may be read, never written. Returns bytes written, 0 for an
     * unknown key, <0 for an error. */
    int (*get)(void* user, const char* key, char* out, int cap);
    int (*set)(void* user, const char* key, const char* json);
    int (*del)(void* user, const char* key);
    /* Read-only collections: "history?limit=50&q=foo", "bookmarks", "session",
     * "downloads", "tabs". The result is a JSON array. Download rows carry the
     * stable "id" that downloads.cancel / downloads.reveal take (the engine's
     * job id changes every run, so it is never exposed). */
    int (*query)(void* user, const char* q, char* out, int cap);
    /* Named actions: "history.clear", "bookmarks.clear", "session.save". */
    int (*action)(void* user, const char* name, const char* json);

    /* --- resources ------------------------------------------------------- */
    /* Default content by URL, e.g. "minishell://settings.html".
     * Returns the full length; writes min(cap, len) bytes; cap == 0 asks for the
     * length only. A view that draws its own internal pages never calls this. */
    int (*res)(void* user, const char* url, void* out, int cap);

    /* --- UI (async; the shell draws its own overlay and calls back) ------- */
    int (*menu)(void* user, const ShellMenuItem* items, int count, int x, int y,
                ShellIntDone done, void* ctx);
    /* kind 0 alert / 1 confirm / 2 prompt. done(ctx, text): text is NULL when
     * the dialog was cancelled, "" when accepted without input, otherwise the
     * typed value. */ 
    int (*dialog)(void* user, int kind, const char* text, const char* initial,
                  ShellTextDone done, void* ctx);
    /* SHELL_PANEL_*; returns 0 or SHELL_ERR_*. */
    int (*panel)(void* user, int panel, int visible);
    /* A status bubble. kind: 0 info, 1 warning, 2 error (colour only); ms > 0
     * clears it after that many milliseconds, 0 leaves it until something else
     * replaces the message. */
    int (*popup)(void* user, int kind, const char* text, int ms);

    /* --- navigation / misc ----------------------------------------------- */
    int  (*tabs)(void* user, int action, int index, const char* url);
    int  (*clipboard)(void* user, int action, char* text, int cap);
    void (*status)(void* user, const char* text);
    void (*log)(void* user, int level, const char* text);
} ShellHost;

#endif /* AGAVE_SHELL_HOST_H */
