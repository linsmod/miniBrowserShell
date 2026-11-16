/*
 * app_main.c - the lite shell: a second, small shell built on the reusable
 * mechanisms, while src/main.c stays untouched.
 *
 * What it reuses: platform_win32 (window, messages, input translation, popup
 * carrier, timers, clipboard), ui/ (chrome, tab strip, toolbar, menu/dialog/
 * tab-search content, painter, text field), view_backend + view_ops (the engine
 * adapter) and agb_log.
 *
 * What it owns (the point of the exercise): the browser policy - tab slots
 * (app_tabs.c), layout, the address field, navigation, command dispatch, the
 * three popups' orchestration and the message loop. No probe, no --ui-shot, no
 * AGB_TEST hooks: the scope is the mechanism demo, not the test driver.
 *
 * `--unit` runs only the pure model tests (appTabsSelfTest) and exits; there
 * are no UI-level or end-to-end tests for this shell on purpose.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agave_webview.h"
#include "agb_log.h"
#include "app_tabs.h"
#include "gdiplus_c.h"
#include "platform_win32.h"
#include "shell_ops.h"
#include "ui_chrome.h"
#include "ui_dialog.h"
#include "ui_input.h"
#include "ui_menu.h"
#include "ui_paint_gdiplus.h"
#include "ui_tabsearch.h"
#include "ui_textedit.h"
#include "view_backend.h"

#define APP_TITLE          "MiniShell Lite"
#define APP_POLL_TIMER     1u
#define APP_POLL_MS        250u
#define APP_DEFAULT_URL    "https://example.com/"
#define APP_POPUP_MSG_CLOSE (WM_APP + 0x11)

/* --- small surface helper for the popup painters -------------------------- */

typedef struct {
    GpBitmap*  bitmap;
    GpGraphics* graphics;
    UiPainter* painter;
    void*      bits;
    int        width;
    int        height;
} AppSurface;

static int appSurfaceBegin(HWND hwnd, int width, int height,
                           const UiTheme* theme, AppSurface* surface)
{
    memset(surface, 0, sizeof(*surface));

    if (!hwnd || !theme || width <= 0 || height <= 0)
        return 0;

    if (!platformPopupSurface(hwnd, width, height, &surface->bits))
        return 0;

    memset(surface->bits, 0, (size_t)width * (size_t)height * 4);

    if (GdipCreateBitmapFromScan0(width, height, width * 4,
                                  PixelFormat32bppPARGB,
                                  (BYTE*)surface->bits,
                                  &surface->bitmap) != Ok)
        return 0;

    if (GdipGetImageGraphicsContext(surface->bitmap, &surface->graphics) != Ok ||
        !surface->graphics) {
        GdipDisposeImage((GpImage*)surface->bitmap);
        surface->bitmap = NULL;
        return 0;
    }

    surface->painter = uiPaintBeginGraphics(surface->graphics, theme, width,
                                            height);

    if (!surface->painter) {
        GdipDeleteGraphics(surface->graphics);
        surface->graphics = NULL;
        GdipDisposeImage((GpImage*)surface->bitmap);
        surface->bitmap = NULL;
        return 0;
    }

    surface->width = width;
    surface->height = height;
    return 1;
}

static void appSurfaceEnd(AppSurface* surface, HWND hwnd, int x, int y)
{
    if (!surface->painter)
        return;

    uiPaintEnd(surface->painter);        /* deletes the graphics */
    surface->painter = NULL;
    surface->graphics = NULL;

    if (surface->bitmap) {
        GdipDisposeImage((GpImage*)surface->bitmap);
        surface->bitmap = NULL;
    }

    platformPopupPresent(hwnd, x, y, surface->width, surface->height);
}

/* --- application state ---------------------------------------------------- */

typedef struct App App;

typedef struct {
    HWND hwnd;
    HWND previous_focus;   /* saved before the carrier is shown */
    int  visible;
    UiMenuSession session;
    UiMenu menu;
} AppMenu;

typedef struct {
    HWND hwnd;
    HWND previous_focus;
    int  visible;
    int  origin_x;         /* surface origin, screen coords */
    int  origin_y;
    UiDialog content;
} AppDialog;

typedef struct {
    HWND hwnd;
    int  visible;
    int  captured;
    UiTabSearchCallbacks cb;
} AppTabSearch;

struct App {
    HWND hwnd;
    UiChrome chrome;
    AppTabs tabs;
    AgaveWebView* views[UI_MAX_TABS];

    UiTextEdit address;
    int address_active;

    int width;
    int height;
    int minimized;

    AppMenu menu;
    AppDialog dialog;
    AppTabSearch tabsearch;
};

static App g_app;

/* Popup close messages are posted to the carrier; each carrier's appMessage
 * finishes its own popup (defined with the popup pump, used by the openers). */
static void appMenuAppMessage(void* user, unsigned id, WPARAM wp, LPARAM lp);
static void appDialogAppMessage(void* user, unsigned id, WPARAM wp, LPARAM lp);
static void appTabSearchAppMessage(void* user, unsigned id, WPARAM wp,
                                   LPARAM lp);

/* --- helpers -------------------------------------------------------------- */

static AgaveWebView* activeView(const App* app)
{
    int index = app->tabs.active;

    if (index < 0 || index >= UI_MAX_TABS)
        return NULL;

    return app->views[index];
}

static int themeScale(int value)
{
    return uiThemeScale(&g_app.chrome.theme, value);
}

/* "example.com" -> https://example.com/, "how to x" -> a search. */
static void appNormalizeUrl(const char* input, char* out, size_t cap)
{
    size_t used = 0;
    const char* p;
    int has_space = 0;

    if (!out || cap == 0)
        return;

    out[0] = 0;

    while (input && *input == ' ')
        ++input;

    if (!input || !input[0])
        return;

    if (strstr(input, "://") || strncmp(input, "about:", 6) == 0 ||
        strncmp(input, "file:", 5) == 0 ||
        strncmp(input, "minishell:", 10) == 0) {
        _snprintf(out, cap, "%s", input);
        out[cap - 1] = 0;
        return;
    }

    for (p = input; *p; ++p)
        if (*p == ' ')
            has_space = 1;

    if (!has_space && strchr(input, '.')) {
        _snprintf(out, cap, "https://%s", input);
        out[cap - 1] = 0;
        return;
    }

    _snprintf(out, cap, "https://www.bing.com/search?q=");
    used = strlen(out);

    for (p = input; *p && used + 2 < cap; ++p)
        out[used++] = *p == ' ' ? '+' : *p;

    out[used] = 0;
}

static void appInvalidate(void)
{
    if (g_app.hwnd)
        platformWindowInvalidate(g_app.hwnd);
}

/* --- model sync / layout -------------------------------------------------- */

static void appSyncModel(void)
{
    UiChromeModel* model = &g_app.chrome.model;
    AgaveWebView* view = activeView(&g_app);
    int i;

    memset(model->tabs, 0, sizeof(model->tabs));

    for (i = 0; i < UI_MAX_TABS; ++i) {
        AppTab* tab = &g_app.tabs.tab[i];

        if (!tab->used)
            continue;

        model->tabs[i].used = 1;
        model->tabs[i].hung = 0;
        model->tabs[i].icon = NULL;
        _snprintf(model->tabs[i].title, sizeof(model->tabs[i].title), "%s",
                  tab->title);
        _snprintf(model->tabs[i].url, sizeof(model->tabs[i].url), "%s",
                  tab->url);
    }

    model->active = g_app.tabs.active;
    model->can_back = view ? agave_webview_can_back(view) : 0;
    model->can_forward = view ? agave_webview_can_forward(view) : 0;
    model->loading = 0;
    model->progress = 0;
    model->maximized = IsZoomed(g_app.hwnd) ? 1 : 0;

    if (g_app.address_active)
        _snprintf(model->address, sizeof(model->address), "%s",
                  g_app.address.text);
    else {
        const AppTab* tab = g_app.tabs.active >= 0
                                ? &g_app.tabs.tab[g_app.tabs.active]
                                : NULL;

        _snprintf(model->address, sizeof(model->address), "%s",
                  tab ? tab->url : "");
    }

    model->status[0] = 0;
    model->status_kind = 0;
    model->find_visible = 0;
    model->zoom = 100;

    g_app.chrome.address_field = g_app.address_active ? &g_app.address : NULL;
    uiChromeSetFocusField(&g_app.chrome, g_app.address_active ? 1 : 0);

    uiChromeSync(&g_app.chrome);
}

static void appLayout(void)
{
    UiRect content;
    int i;

    if (!g_app.hwnd)
        return;

    g_app.chrome.frame_border = platformFrameBorder(g_app.hwnd);
    uiChromeLayout(&g_app.chrome, g_app.width, g_app.height);
    appSyncModel();

    content = g_app.chrome.content;

    if (content.w < 1)
        content.w = 1;
    if (content.h < 1)
        content.h = 1;

    for (i = 0; i < UI_MAX_TABS; ++i) {
        AgaveWebView* view = g_app.views[i];

        if (!view)
            continue;

        agave_webview_set_rect(view, content.x, content.y, content.w,
                               content.h);
        agave_webview_set_visible(view, i == g_app.tabs.active ? 1 : 0);
    }
}

/* --- views and navigation ------------------------------------------------- */

static AgaveWebView* appCreateView(int index)
{
    UiRect content = g_app.chrome.content;
    AgaveWebView* view;
    unsigned dpi = g_app.chrome.theme.dpi;
    int percent = (int)((dpi * 100u + 48u) / 96u);

    if (content.w < 1)
        content.w = 1;
    if (content.h < 1)
        content.h = 1;

    view = agave_webview_create(g_app.hwnd, content.x, content.y, content.w,
                                content.h, NULL, NULL);

    if (!view) {
        agbLog(AGB_LOG_SHELL, "lite: view create failed (index=%d)", index);
        return NULL;
    }

    agave_webview_set_device_scale(view, percent);
    agave_webview_set_visible(view, 1);
    g_app.views[index] = view;

    agbLog(AGB_LOG_SHELL, "lite: view created index=%d scale=%d%% (pid=%lu)",
           index, percent, agbLogProcessId());
    return view;
}

static void appNavigate(const char* input)
{
    char url[1024];
    int index = g_app.tabs.active;
    AgaveWebView* view;

    if (index < 0) {
        index = appTabsCreate(&g_app.tabs, NULL);

        if (index < 0)
            return;
    }

    appNormalizeUrl(input, url, sizeof(url));

    if (!url[0])
        return;

    view = g_app.views[index];

    if (!view)
        view = appCreateView(index);

    if (!view)
        return;

    appTabsSetUrl(&g_app.tabs, index, url);
    agave_webview_navigate(view, url);
    appTabsSetTitle(&g_app.tabs, index, "");
    appSyncModel();
    appInvalidate();

    agbLog(AGB_LOG_SHELL, "lite: navigate index=%d url=%s (pid=%lu)", index, url,
           agbLogProcessId());
}

static void appActivateTab(int index)
{
    if (!appTabsActivate(&g_app.tabs, index))
        return;

    appLayout();
    appSyncModel();
    appInvalidate();
}

static void appCloseTab(int index)
{
    AgaveWebView* view;
    int next;

    if (index < 0 || index >= UI_MAX_TABS || !g_app.tabs.tab[index].used)
        return;

    view = g_app.views[index];
    g_app.views[index] = NULL;

    if (view) {
        agave_webview_destroy(view);
        agbLog(AGB_LOG_SHELL, "lite: view destroyed index=%d (pid=%lu)", index,
               agbLogProcessId());
    }

    next = appTabsClose(&g_app.tabs, index);

    if (next < 0) {
        PostMessageA(g_app.hwnd, WM_CLOSE, 0, 0);
        return;
    }

    appActivateTab(next);
}

static int appNewTabEx(const char* url)
{
    const char* target = url && url[0] ? url : APP_DEFAULT_URL;
    int index = appTabsCreate(&g_app.tabs, target);

    if (index < 0)
        return 0;

    appCreateView(index);
    appTabsActivate(&g_app.tabs, index);
    appLayout();
    appNavigate(target);
    return 1;
}

static int appNewTab(void)
{
    return appNewTabEx(NULL);
}

/* --- address field -------------------------------------------------------- */

static void appFocusAddress(void)
{
    int index = g_app.tabs.active;

    uiTextEditSetText(&g_app.address,
                      index >= 0 ? g_app.tabs.tab[index].url : "");
    uiTextEditSelectAll(&g_app.address);
    g_app.address_active = 1;
    appSyncModel();
    appInvalidate();
}

static void appBlurAddress(void)
{
    g_app.address_active = 0;
    appSyncModel();
    appInvalidate();
}

static void appSubmitAddress(void)
{
    char text[UI_TEXTEDIT_CAP];
    size_t len = (size_t)g_app.address.len;

    if (len >= sizeof(text))
        len = sizeof(text) - 1;

    memcpy(text, g_app.address.text, len);
    text[len] = 0;

    appBlurAddress();
    appNavigate(text);
}

/* --- commands ------------------------------------------------------------- */

static void appRunCommand(int command);

/* --- menu popup ----------------------------------------------------------- */

static void appMenuFinish(int chosen);

static void appMenuRender(void)
{
    UiRect bounds;
    int margin;
    int width;
    int height;
    int x;
    int y;
    AppSurface surface;

    if (!g_app.menu.hwnd)
        return;

    bounds = uiMenuSessionBounds(&g_app.menu.session);
    margin = themeScale(2);
    width = bounds.w + margin * 2;
    height = bounds.h + margin * 2;
    x = bounds.x - margin;
    y = bounds.y - margin;

    if (!appSurfaceBegin(g_app.menu.hwnd, width, height, &g_app.chrome.theme,
                         &surface))
        return;

    uiMenuSessionPaint(&g_app.menu.session, &g_app.chrome.theme, surface.painter,
                       -x, -y);
    appSurfaceEnd(&surface, g_app.menu.hwnd, x, y);
}

static int appMenuPointer(void* user, const UiPointerEvent* event)
{
    POINT point;
    int chosen = 0;

    (void)user;

    point.x = event->x;
    point.y = event->y;
    platformClientToScreen(g_app.menu.hwnd, &point.x, &point.y);

    if (event->kind == UI_POINTER_MOVE) {
        unsigned before = uiMenuSessionSignature(&g_app.menu.session);

        uiMenuSessionMove(&g_app.menu.session, &g_app.chrome.theme, point.x,
                          point.y);

        if (before != uiMenuSessionSignature(&g_app.menu.session))
            appMenuRender();
    } else if (event->kind == UI_POINTER_UP) {
        if (event->button == 1) {
            if (uiMenuSessionClick(&g_app.menu.session, &g_app.chrome.theme,
                                   point.x, point.y, &chosen))
                PostMessageA(g_app.menu.hwnd, APP_POPUP_MSG_CLOSE,
                             (WPARAM)chosen, 0);
        } else {
            PostMessageA(g_app.menu.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);
        }
    } else if (event->kind == UI_POINTER_WHEEL) {
        PostMessageA(g_app.menu.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);
    }

    return 1;
}

static int appMenuKey(void* user, const UiKeyEvent* event)
{
    int chosen = 0;
    int result;

    (void)user;

    if (!event || !event->down || event->typed)
        return 1;

    result = uiMenuSessionKey(&g_app.menu.session, &g_app.chrome.theme,
                              event->key, &chosen);

    if (result == 1)
        PostMessageA(g_app.menu.hwnd, APP_POPUP_MSG_CLOSE, (WPARAM)chosen, 0);
    else if (result == 0)
        appMenuRender();

    return 1;
}

static void appMenuOpen(int screen_x, int screen_y)
{
    UiPopupOps ops;
    UiRect work;
    UiRect bounds;
    int margin;

    if (g_app.menu.hwnd)
        appMenuFinish(0);

    uiMenuInit(&g_app.menu.menu);
    uiMenuAdd(&g_app.menu.menu, "Back", "Alt+Left", UI_CMD_BACK, 0,
              UI_MENU_ICON_NONE, NULL);
    uiMenuAdd(&g_app.menu.menu, "Forward", "Alt+Right", UI_CMD_FORWARD, 0,
              UI_MENU_ICON_NONE, NULL);
    uiMenuAdd(&g_app.menu.menu, "Reload", "F5", UI_CMD_RELOAD, 0,
              UI_MENU_ICON_NONE, NULL);
    uiMenuAddSeparator(&g_app.menu.menu);
    uiMenuAdd(&g_app.menu.menu, "New tab", "Ctrl+T", UI_CMD_NEWTAB, 0,
              UI_MENU_ICON_NONE, NULL);
    uiMenuAdd(&g_app.menu.menu, "Search tabs", "Ctrl+Shift+A", 2001, 0,
              UI_MENU_ICON_LENS, NULL);
    uiMenuAddSeparator(&g_app.menu.menu);
    uiMenuAdd(&g_app.menu.menu, "About MiniShell Lite", NULL, 2002, 0,
              UI_MENU_ICON_NONE, NULL);
    uiMenuTrim(&g_app.menu.menu);

    work = platformWorkAreaAt(screen_x, screen_y);
    uiMenuSessionBegin(&g_app.menu.session, &g_app.menu.menu,
                       &g_app.chrome.theme, screen_x, screen_y,
                       UI_MENU_ALIGN_LEFT, &work);

    if (g_app.menu.session.count <= 0)
        return;

    memset(&ops, 0, sizeof(ops));
    ops.user = &g_app;
    ops.pointer = appMenuPointer;
    ops.key = appMenuKey;
    ops.appMessage = appMenuAppMessage;
    ops.activate = NULL;
    ops.captureLost = NULL;

    bounds = uiMenuSessionBounds(&g_app.menu.session);
    margin = themeScale(2);

    g_app.menu.hwnd = platformPopupCreate(&ops, g_app.hwnd,
                                          bounds.x - margin, bounds.y - margin,
                                          bounds.w + margin * 2,
                                          bounds.h + margin * 2);

    if (!g_app.menu.hwnd)
        return;

    appMenuRender();
    g_app.menu.visible = 1;
    g_app.menu.previous_focus = platformPopupFocusSave();
    platformPopupShow(g_app.menu.hwnd, 1);
    platformPopupCapture(g_app.menu.hwnd, 1);
    platformPopupFocus(g_app.menu.hwnd);
    uiChromePopupOpen(&g_app.chrome, UI_FOCUS_SURFACE_MENU);
}

static void appMenuFinish(int chosen)
{
    HWND hwnd = g_app.menu.hwnd;
    HWND previous;

    if (!hwnd)
        return;

    previous = g_app.menu.previous_focus;
    g_app.menu.hwnd = NULL;
    g_app.menu.visible = 0;
    g_app.menu.previous_focus = NULL;
    platformPopupCapture(hwnd, 0);
    platformPopupDestroy(hwnd);
    platformPopupFocusRestore(previous);
    uiChromePopupClose(&g_app.chrome, UI_FOCUS_SURFACE_MENU);

    if (chosen)
        appRunCommand(chosen);
}

/* --- dialog popup --------------------------------------------------------- */

static void appDialogFinish(void);

static void appDialogRender(void)
{
    int width;
    int height;
    AppSurface surface;

    if (!g_app.dialog.hwnd)
        return;

    uiDialogMeasure(&g_app.dialog.content, &width, &height);

    if (!appSurfaceBegin(g_app.dialog.hwnd, width, height, &g_app.chrome.theme,
                         &surface))
        return;

    uiDialogPaint(&g_app.dialog.content, surface.painter);
    appSurfaceEnd(&surface, g_app.dialog.hwnd, g_app.dialog.origin_x,
                  g_app.dialog.origin_y);
}

static int appDialogPointer(void* user, const UiPointerEvent* event)
{
    UiDialogAction action;

    (void)user;
    action = uiDialogPointer(&g_app.dialog.content, event);

    if (action == UI_DIALOG_ACTION_PAINT)
        appDialogRender();
    else if (action == UI_DIALOG_ACTION_CLOSE)
        PostMessageA(g_app.dialog.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);

    return 1;
}

static int appDialogKey(void* user, const UiKeyEvent* event)
{
    UiDialogAction action;

    (void)user;
    action = uiDialogKey(&g_app.dialog.content, event);

    if (action == UI_DIALOG_ACTION_PAINT)
        appDialogRender();
    else if (action == UI_DIALOG_ACTION_CLOSE)
        PostMessageA(g_app.dialog.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);

    return 1;
}

static void appDialogOpen(int kind, const char* text, const char* initial)
{
    UiPopupOps ops;
    UiRect work;
    int width;
    int height;
    int x;
    int y;

    if (g_app.dialog.hwnd)
        appDialogFinish();

    uiDialogInit(&g_app.dialog.content, &g_app.chrome.theme, kind, text,
                 initial);
    uiDialogMeasure(&g_app.dialog.content, &width, &height);

    work = platformWorkAreaForWindow(g_app.hwnd);
    x = work.x + (work.w - width) / 2;
    y = work.y + (work.h - height) / 2;

    memset(&ops, 0, sizeof(ops));
    ops.user = &g_app;
    ops.pointer = appDialogPointer;
    ops.key = appDialogKey;
    ops.appMessage = appDialogAppMessage;

    g_app.dialog.hwnd = platformPopupCreate(&ops, g_app.hwnd, x, y, width,
                                            height);

    if (!g_app.dialog.hwnd)
        return;

    g_app.dialog.origin_x = x;
    g_app.dialog.origin_y = y;
    appDialogRender();
    g_app.dialog.visible = 1;
    g_app.dialog.previous_focus = platformPopupFocusSave();
    platformPopupShow(g_app.dialog.hwnd, 1);
    platformPopupCapture(g_app.dialog.hwnd, 1);
    platformPopupFocus(g_app.dialog.hwnd);
}

static void appDialogFinish(void)
{
    HWND hwnd = g_app.dialog.hwnd;
    HWND previous;

    if (!hwnd)
        return;

    previous = g_app.dialog.previous_focus;
    g_app.dialog.hwnd = NULL;
    g_app.dialog.visible = 0;
    g_app.dialog.previous_focus = NULL;
    platformPopupCapture(hwnd, 0);
    platformPopupDestroy(hwnd);
    platformPopupFocusRestore(previous);
}

/* --- tab search popup ----------------------------------------------------- */

static void appTabSearchFinish(void);
static void appTabSearchRender(void);

static int appTabSearchPointer(void* user, const UiPointerEvent* event)
{
    UiTabSearchAction action = uiTabSearchPointer(event);

    (void)user;

    if (action == UI_TABSEARCH_ACTION_PAINT)
        appTabSearchRender();
    else if (action == UI_TABSEARCH_ACTION_CLOSE)
        PostMessageA(g_app.tabsearch.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);

    return 1;
}

static void appTabSearchTick(void* user, unsigned id)
{
    (void)user;
    (void)id;

    if (uiTabSearchTick())
        appTabSearchRender();
}

static void appTabSearchCaptureLost(void* user)
{
    (void)user;

    if (g_app.tabsearch.captured)
        g_app.tabsearch.captured = 0;
}

static void appTabSearchRender(void)
{
    int width;
    int height;
    int x;
    int y;
    AppSurface surface;

    if (!g_app.tabsearch.hwnd)
        return;

    uiTabSearchSize(&width, &height);
    uiTabSearchOrigin(&x, &y);

    if (!appSurfaceBegin(g_app.tabsearch.hwnd, width, height,
                         &g_app.chrome.theme, &surface))
        return;

    uiTabSearchPaint(surface.painter);
    appSurfaceEnd(&surface, g_app.tabsearch.hwnd, x, y);
}

static void appTabSearchActivate(void* user, int index)
{
    (void)user;
    appActivateTab(index);
}

static void appTabSearchCloseTab(void* user, int index)
{
    (void)user;
    appCloseTab(index);
}

static void appTabSearchClosed(void* user)
{
    (void)user;
}

static void appTabSearchFill(UiTabSearchItem* items, int* count)
{
    int n = 0;
    int i;

    for (i = 0; i < UI_MAX_TABS && n < UI_TABSEARCH_MAX_ITEMS; ++i) {
        AppTab* tab = &g_app.tabs.tab[i];

        if (!tab->used)
            continue;

        memset(&items[n], 0, sizeof(items[n]));
        _snprintf(items[n].title, sizeof(items[n].title), "%s", tab->title);
        _snprintf(items[n].url, sizeof(items[n].url), "%s", tab->url);
        items[n].kind = UI_TABSEARCH_OPEN;
        items[n].tab = i;
        items[n].closed = -1;
        ++n;
    }

    *count = n;
}

static void appTabSearchOpen(void)
{
    UiPopupOps ops;
    UiTabSearchItem items[UI_TABSEARCH_MAX_ITEMS];
    UiRect work;
    int count = 0;
    int width;
    int height;
    int x;
    int y;

    if (g_app.tabsearch.hwnd)
        appTabSearchFinish();

    appTabSearchFill(items, &count);

    if (count <= 0)
        return;

    memset(&g_app.tabsearch.cb, 0, sizeof(g_app.tabsearch.cb));
    g_app.tabsearch.cb.user = &g_app;
    g_app.tabsearch.cb.activate = appTabSearchActivate;
    g_app.tabsearch.cb.close = appTabSearchCloseTab;
    g_app.tabsearch.cb.closed = appTabSearchClosed;

    work = platformWorkAreaForWindow(g_app.hwnd);
    x = work.x + (work.w - themeScale(360)) / 2;
    y = work.y + themeScale(80);

    if (!uiTabSearchOpen(&g_app.chrome.theme, items, count,
                         &g_app.tabsearch.cb, x, y, &work))
        return;

    uiTabSearchSize(&width, &height);
    uiTabSearchOrigin(&x, &y);

    memset(&ops, 0, sizeof(ops));
    ops.user = &g_app;
    ops.pointer = appTabSearchPointer;
    ops.tick = appTabSearchTick;
    ops.captureLost = appTabSearchCaptureLost;
    ops.appMessage = appTabSearchAppMessage;

    g_app.tabsearch.hwnd = platformPopupCreateEx(
        &ops, g_app.hwnd, x, y, width, height,
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE);

    if (!g_app.tabsearch.hwnd) {
        uiTabSearchClose();
        return;
    }

    appTabSearchRender();
    g_app.tabsearch.visible = 1;
    platformPopupShow(g_app.tabsearch.hwnd, 1);
    platformPopupCapture(g_app.tabsearch.hwnd, 1);
    g_app.tabsearch.captured = 1;
    platformTimerStart(g_app.tabsearch.hwnd, 1u, platformCaretBlinkMs());
    uiChromePopupOpen(&g_app.chrome, UI_FOCUS_SURFACE_TABSEARCH);
}

static void appTabSearchFinish(void)
{
    HWND hwnd = g_app.tabsearch.hwnd;

    if (!hwnd)
        return;

    uiTabSearchClose();
    platformTimerStop(hwnd, 1u);
    g_app.tabsearch.captured = 0;
    g_app.tabsearch.hwnd = NULL;
    g_app.tabsearch.visible = 0;
    platformPopupCapture(hwnd, 0);
    platformPopupDestroy(hwnd);
    uiChromePopupClose(&g_app.chrome, UI_FOCUS_SURFACE_TABSEARCH);
}

/* --- popup message pump --------------------------------------------------- */

/* Each carrier needs its own appMessage, with its own HWND in hand. */
static void appMenuAppMessage(void* user, unsigned id, WPARAM wp, LPARAM lp)
{
    (void)user;
    (void)lp;

    if (id == APP_POPUP_MSG_CLOSE)
        appMenuFinish((int)wp);
}

static void appDialogAppMessage(void* user, unsigned id, WPARAM wp, LPARAM lp)
{
    (void)user;
    (void)wp;
    (void)lp;

    if (id == APP_POPUP_MSG_CLOSE)
        appDialogFinish();
}

static void appTabSearchAppMessage(void* user, unsigned id, WPARAM wp, LPARAM lp)
{
    (void)user;
    (void)wp;
    (void)lp;

    if (id == APP_POPUP_MSG_CLOSE)
        appTabSearchFinish();
}

/* --- commands ------------------------------------------------------------- */

static void appRunCommand(int command)
{
    AgaveWebView* view = activeView(&g_app);

    switch (command) {
    case UI_CMD_BACK:
        if (view)
            agave_webview_back(view);
        break;
    case UI_CMD_FORWARD:
        if (view)
            agave_webview_forward(view);
        break;
    case UI_CMD_RELOAD:
        if (view)
            agave_webview_reload(view);
        break;
    case UI_CMD_STOP:
        if (view)
            agave_webview_stop(view);
        break;
    case UI_CMD_NEWTAB:
        appNewTab();
        break;
    case UI_CMD_MENU:
        {
            int x = g_app.width - themeScale(60);
            int y = g_app.chrome.toolbar.rect.y + themeScale(20);

            platformClientToScreen(g_app.hwnd, &x, &y);
            appMenuOpen(x, y);
        }
        break;
    case UI_CMD_MINIMIZE:
        ShowWindow(g_app.hwnd, SW_MINIMIZE);
        break;
    case UI_CMD_MAXIMIZE:
        ShowWindow(g_app.hwnd, IsZoomed(g_app.hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        break;
    case UI_CMD_CLOSE_WINDOW:
        PostMessageA(g_app.hwnd, WM_CLOSE, 0, 0);
        break;
    case 2001:
        appTabSearchOpen();
        break;
    case 2002:
        appDialogOpen(UI_DIALOG_ALERT,
                      "MiniShell Lite\n\nA second shell built on the reusable "
                      "mechanisms: platform layer, ui/ components and the "
                      "popup carrier. The full shell in main.c is untouched.",
                      NULL);
        break;
    default:
        break;
    }
}

/* --- chrome callbacks ----------------------------------------------------- */

static void appChromeCommand(void* user, int command_id)
{
    (void)user;
    appRunCommand(command_id);
}

static void appChromeActivateTab(void* user, int index)
{
    (void)user;
    appActivateTab(index);
}

static void appChromeCloseTab(void* user, int index)
{
    (void)user;
    appCloseTab(index);
}

static void appChromeNewTab(void* user)
{
    (void)user;
    appNewTab();
}

static void appChromeTabSearch(void* user)
{
    (void)user;
    appTabSearchOpen();
}

static void appChromeFocusField(void* user, int field)
{
    (void)user;

    if (field == 1)
        appFocusAddress();
}

/* --- input ---------------------------------------------------------------- */

static int appPointer(void* user, HWND hwnd, const UiPointerEvent* event)
{
    UiInputHit hit;
    UiMouseEvent mouse;

    (void)user;
    (void)hwnd;

    uiInputHitTest(&g_app.chrome, g_app.chrome.content, event->x, event->y,
                   &hit);

    if (hit.target == UI_INPUT_TARGET_PAGE) {
        AgaveWebView* view = activeView(&g_app);
        PlatformViewPointer pv;

        if (view && platformPointerToView(event, &pv))
            agave_webview_input_mouse(view, pv.msg, hit.page_x, hit.page_y,
                                      pv.keys, event->mods, pv.wheel);

        /* A page right-click opens the lite shell's menu. */
        if (event->kind == UI_POINTER_UP && event->button == 2) {
            int x = event->x;
            int y = event->y;

            platformClientToScreen(g_app.hwnd, &x, &y);
            appMenuOpen(x, y);
        }

        return 1;
    }

    if (hit.target == UI_INPUT_TARGET_SURFACE ||
        hit.target == UI_INPUT_TARGET_BLOCKED)
        return 1;

    if (hit.target == UI_INPUT_TARGET_CHROME) {
        if (!uiMouseEventFromPointer(event, &mouse))
            return 1;

        if (uiChromeMouse(&g_app.chrome, &mouse)) {
            UiRect dirty;

            if (uiChromeTakeDirty(&g_app.chrome, &dirty))
                appInvalidate();

            if (mouse.type == UI_MOUSE_DOWN && hit.part == UI_PART_ADDRESS)
                appFocusAddress();

            return 1;
        }
    }

    return 0;
}

static void appCaptureLost(void* user)
{
    (void)user;
}

static int appCursor(void* user, HWND hwnd, int x, int y)
{
    UiPart part;

    (void)user;
    (void)hwnd;

    part = uiChromeHitTest(&g_app.chrome, x, y);
    return (int)uiPartCursor(part);
}

/* --- keys ----------------------------------------------------------------- */

static int appAddressKey(const UiKeyEvent* event)
{
    UiTextEditAction action;

    if (!event || !event->down)
        return 1;

    switch (event->key) {
    case UI_KEY_ENTER:
        appSubmitAddress();
        return 1;
    case UI_KEY_ESCAPE:
        appBlurAddress();
        return 1;
    default:
        break;
    }

    action = uiTextEditKey(&g_app.address, event->key, event->text,
                           event->mods);

    if (action == UI_TEXTEDIT_ACTION_COPY ||
        action == UI_TEXTEDIT_ACTION_CUT) {
        char selected[UI_TEXTEDIT_CAP];
        int from = g_app.address.caret < g_app.address.anchor
                       ? g_app.address.caret
                       : g_app.address.anchor;
        int to = g_app.address.caret < g_app.address.anchor
                     ? g_app.address.anchor
                     : g_app.address.caret;

        if (to > from) {
            size_t len = (size_t)(to - from);

            if (len >= sizeof(selected))
                len = sizeof(selected) - 1;
            memcpy(selected, g_app.address.text + from, len);
            selected[len] = 0;
            platformClipboardSet(g_app.hwnd, selected, -1);
        }

        if (action == UI_TEXTEDIT_ACTION_CUT) {
            uiTextEditDelete(&g_app.address);
            appSyncModel();
            appInvalidate();
        }

        return 1;
    }

    if (action == UI_TEXTEDIT_ACTION_PASTE) {
        char text[UI_TEXTEDIT_CAP];

        if (platformClipboardGet(g_app.hwnd, text, sizeof(text)) > 0)
            uiTextEditInsert(&g_app.address, text);

        appSyncModel();
        appInvalidate();
        return 1;
    }

    if (action != UI_TEXTEDIT_ACTION_NONE) {
        appSyncModel();
        appInvalidate();
    }

    return 1;
}

static int appKey(void* user, HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                  LRESULT* result)
{
    UiKeyEvent event;

    (void)user;
    (void)hwnd;

    if (!platformKeyEvent(message, wp, lp, &event))
        return 0;

    /* Popups own the keyboard while they are up (tab search never takes
     * activation, so its keys arrive here). */
    if (g_app.tabsearch.hwnd) {
        if (!event.down) {
            *result = 0;
            return 1;
        }

        uiTabSearchKey(&event);

        if (!uiTabSearchIsOpen())
            appTabSearchFinish();
        else if (uiTabSearchTakeDirty())
            appTabSearchRender();

        *result = 0;
        return 1;
    }

    if (g_app.dialog.hwnd) {
        UiDialogAction action = uiDialogKey(&g_app.dialog.content, &event);

        if (action == UI_DIALOG_ACTION_PAINT)
            appDialogRender();
        else if (action == UI_DIALOG_ACTION_CLOSE)
            PostMessageA(g_app.dialog.hwnd, APP_POPUP_MSG_CLOSE, 0, 0);

        *result = 0;
        return 1;
    }

    if (g_app.menu.hwnd) {
        int chosen = 0;

        if (event.down &&
            uiMenuSessionKey(&g_app.menu.session, &g_app.chrome.theme,
                             event.key, &chosen) == 1)
            PostMessageA(g_app.menu.hwnd, APP_POPUP_MSG_CLOSE, (WPARAM)chosen,
                         0);
        else
            appMenuRender();

        *result = 0;
        return 1;
    }

    if (!event.down && !event.typed) {
        AgaveWebView* view = activeView(&g_app);
        PlatformViewKey pk;

        if (view && platformKeyToView(&event, &pk))
            agave_webview_input_key(view, pk.msg, pk.vk, event.mods);

        return 1;
    }

    /* Shortcuts first, so Ctrl+L works while the page has focus. */
    if (event.down && !event.typed) {
        /* Escape while editing the address means "leave the field", not
         * "stop the page". */
        if (g_app.address_active && event.key == UI_KEY_ESCAPE) {
            appBlurAddress();
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_CTRL) && event.key == UI_KEY_L) {
            appFocusAddress();
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_CTRL) && event.key == UI_KEY_T) {
            appNewTab();
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_CTRL) && event.key == UI_KEY_W) {
            appCloseTab(g_app.tabs.active);
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_CTRL) && event.key == UI_KEY_TAB) {
            appTabsStep(&g_app.tabs,
                        (event.mods & UI_MOD_SHIFT) ? -1 : 1);
            appActivateTab(g_app.tabs.active);
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_CTRL) && (event.mods & UI_MOD_SHIFT) &&
            event.key == UI_KEY_A) {
            appTabSearchOpen();
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_ALT) && event.key == UI_KEY_LEFT) {
            AgaveWebView* view = activeView(&g_app);

            if (view)
                agave_webview_back(view);
            *result = 0;
            return 1;
        }

        if ((event.mods & UI_MOD_ALT) && event.key == UI_KEY_RIGHT) {
            AgaveWebView* view = activeView(&g_app);

            if (view)
                agave_webview_forward(view);
            *result = 0;
            return 1;
        }

        if (event.key == UI_KEY_F5) {
            AgaveWebView* view = activeView(&g_app);

            if (view)
                agave_webview_reload(view);
            *result = 0;
            return 1;
        }

        if (event.key == UI_KEY_ESCAPE) {
            AgaveWebView* view = activeView(&g_app);

            if (view)
                agave_webview_stop(view);
            *result = 0;
            return 1;
        }
    }

    if (g_app.address_active) {
        appAddressKey(&event);
        *result = 0;
        return 1;
    }

    {
        AgaveWebView* view = activeView(&g_app);
        PlatformViewKey pk;

        if (view && platformKeyToView(&event, &pk))
            agave_webview_input_key(view, pk.msg, pk.vk, event.mods);
    }

    return 1;
}

/* --- platform ops --------------------------------------------------------- */

static void appMeasure(void* user, int* width, int* height)
{
    (void)user;
    *width = g_app.width;
    *height = g_app.height;
}

static const UiTheme* appTheme(void* user)
{
    (void)user;
    return &g_app.chrome.theme;
}

static void appPaintChrome(void* user, UiPainter* painter)
{
    (void)user;

    if (!painter)
        return;

    appSyncModel();
    uiChromePaint(&g_app.chrome, painter);
}

static void appPaintPage(void* user, HDC dc, const UiRect* clip)
{
    AgaveWebView* view = activeView(&g_app);
    UiRect content;
    RECT r;
    int saved;

    (void)user;

    if (!view || !dc || !clip)
        return;

    content = g_app.chrome.content;

    if (content.w < 1 || content.h < 1)
        return;

    r.left = clip->x > content.x ? clip->x : content.x;
    r.top = clip->y > content.y ? clip->y : content.y;
    r.right = clip->x + clip->w < content.x + content.w
                  ? clip->x + clip->w
                  : content.x + content.w;
    r.bottom = clip->y + clip->h < content.y + content.h
                   ? clip->y + clip->h
                   : content.y + content.h;

    if (r.left >= r.right || r.top >= r.bottom)
        return;

    saved = SaveDC(dc);

    if (saved) {
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        SetViewportOrgEx(dc, content.x, content.y, NULL);
        agave_webview_paint_to(view, dc, content.w, content.h);
        RestoreDC(dc, saved);
    }
}

static void appPaintOverlays(void* user, HDC dc, const UiRect* clip)
{
    (void)user;
    (void)dc;
    (void)clip;
}

static int appWindowMessage(void* user, HWND hwnd, UINT message, WPARAM wp,
                            LPARAM lp, LRESULT* result)
{
    (void)user;
    (void)hwnd;

    /* The popup carriers answer WM_APP themselves (their own appMessage); only
     * shell-window messages reach this point. */
    if (message == WM_ACTIVATEAPP) {
        if (!wp) {
            if (g_app.tabsearch.hwnd)
                appTabSearchFinish();
            if (g_app.menu.hwnd)
                appMenuFinish(0);
        }
        *result = 0;
        return 1;
    }

    if (message == WM_KEYDOWN || message == WM_KEYUP ||
        message == WM_SYSKEYDOWN || message == WM_SYSKEYUP ||
        message == WM_CHAR || message == WM_SYSCHAR) {
        return appKey(user, hwnd, message, wp, lp, result);
    }

    return 0;
}

static int appTick(void* user, HWND hwnd, unsigned id)
{
    int index = g_app.tabs.active;
    AgaveWebView* view;

    (void)user;
    (void)hwnd;

    if (id != APP_POLL_TIMER || index < 0)
        return 1;

    view = g_app.views[index];

    if (!view)
        return 1;

    {
        const char* url = agave_webview_url(view);
        const char* title = agave_webview_title(view);
        int changed = 0;

        if (url && strcmp(url, g_app.tabs.tab[index].url) != 0) {
            appTabsSetUrl(&g_app.tabs, index, url);
            changed = 1;
        }

        if (title && strcmp(title, g_app.tabs.tab[index].title) != 0) {
            char buffer[APP_TAB_TITLE_MAX];

            _snprintf(buffer, sizeof(buffer), "%s", title);
            buffer[sizeof(buffer) - 1] = 0;
            appTabsSetTitle(&g_app.tabs, index, buffer);
            changed = 1;
        }

        if (changed) {
            appSyncModel();
            appInvalidate();
        }
    }

    return 1;
}

static void appResize(void* user, HWND hwnd, int width, int height,
                      int minimized)
{
    (void)user;

    g_app.hwnd = hwnd;
    g_app.width = width;
    g_app.height = height;
    g_app.minimized = minimized ? 1 : 0;

    if (minimized) {
        if (g_app.tabsearch.hwnd)
            appTabSearchFinish();
        return;
    }

    appLayout();
    appInvalidate();
}

static void appMove(void* user, HWND hwnd)
{
    (void)user;
    (void)hwnd;
}

static LRESULT appHitTest(void* user, int x, int y)
{
    (void)user;
    (void)x;
    (void)y;
    return HTCLIENT;
}

static int appDestroying(void* user)
{
    int i;

    (void)user;

    if (g_app.tabsearch.hwnd)
        appTabSearchFinish();
    if (g_app.menu.hwnd)
        appMenuFinish(0);
    if (g_app.dialog.hwnd)
        appDialogFinish();

    for (i = 0; i < UI_MAX_TABS; ++i) {
        if (g_app.views[i]) {
            agave_webview_destroy(g_app.views[i]);
            g_app.views[i] = NULL;
        }
    }

    return 1;
}

static const ShellPlatformOps kAppOps = {
    NULL,
    appMeasure,
    appTheme,
    appPaintChrome,
    appPaintPage,
    appPaintOverlays,
    appPointer,
    appCaptureLost,
    appCursor,
    appTick,
    appWindowMessage,
    appResize,
    appMove,
    appHitTest,
    appDestroying
};

/* --- boot ----------------------------------------------------------------- */

static int appUnitMode(void)
{
    int failures = appTabsSelfTest();

    if (failures == 0)
        printf("lite unit: PASS (app_tabs)\n");
    else
        printf("lite unit: FAIL %d assertion(s)\n", failures);

    return failures == 0 ? 0 : 1;
}

static void appShutdown(void)
{
    agave_webview_shutdown();
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command_line,
                   int show)
{
    ShellPlatformOps ops;
    UiChromeCallbacks callbacks;
    MSG message;
    const char* url = NULL;
    const char* log_file;
    char profile[1024];
    int hidden;
    int i;

    (void)previous;
    (void)command_line;
    (void)show;

    if (__argc > 1) {
        for (i = 1; i < __argc; ++i) {
            if (strcmp(__argv[i], "--unit") == 0)
                return appUnitMode();
            if (__argv[i][0] != '-' && !url)
                url = __argv[i];
        }
    }

    log_file = getenv("AGB_LOG_FILE");

    if (log_file && log_file[0])
        agbLogSetFile(log_file);

    memset(&g_app, 0, sizeof(g_app));
    g_app.tabs.active = -1;

    shellOps()->enable_dpi_awareness(NULL);

    if (shellOps()->profile_root(NULL, profile, sizeof(profile)))
        agave_webview_set_profile_dir(profile);

    viewBackendResolveEnv();

    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.user = &g_app;
    callbacks.command = appChromeCommand;
    callbacks.activate_tab = appChromeActivateTab;
    callbacks.close_tab = appChromeCloseTab;
    callbacks.new_tab = appChromeNewTab;
    callbacks.tab_search = appChromeTabSearch;
    callbacks.focus_field = appChromeFocusField;

    uiChromeInit(&g_app.chrome,
                 shellOps()->system_is_dark(NULL) ? UI_THEME_DARK
                                                  : UI_THEME_LIGHT,
                 shellOps()->dpi_for_window(NULL, NULL), 1, &callbacks);

    g_app.chrome.animate = 1;

    if (!platformClassRegister(instance))
        return 1;

    ops = kAppOps;
    ops.user = &g_app;

    g_app.hwnd = platformWindowCreate(&ops, APP_TITLE, 1100, 800);

    if (!g_app.hwnd)
        return 1;

    platformWindowApplyFrame(g_app.hwnd);
    platformWindowUpdateRegion(g_app.hwnd);

    /* Same convention as the full shell: a hidden run builds and drives the
     * window but never puts it on the user's desktop. */
    hidden = uiHiddenRun();

    if (hidden)
        agbLog(AGB_LOG_SHELL, "lite: hidden run, window not shown (pid=%lu)",
               agbLogProcessId());
    else
        platformWindowShow(g_app.hwnd, 1);

    /* Lay out once before the first tab. A hidden run never shows the window,
     * so the WM_SIZE that would normally size the client may not have arrived
     * yet; read the client rect ourselves. */
    {
        RECT client;

        if (GetClientRect(g_app.hwnd, &client)) {
            g_app.width = client.right;
            g_app.height = client.bottom;
        }
    }

    appLayout();

    appNewTabEx(url);

    platformTimerStart(g_app.hwnd, APP_POLL_TIMER, APP_POLL_MS);

    agbLog(AGB_LOG_SHELL, "lite: ready (pid=%lu)", agbLogProcessId());

    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    appShutdown();
    uiChromeFree(&g_app.chrome);
    return 0;
}
