/*
 * mb_view.c - the mbv_* control API implemented on miniblink 132.
 *
 * One view == one host child window plus a windowless miniblink webview. The
 * engine renders into its own surface and hands frames over through the paint
 * callback (docs/arch-mb-offscreen.md); this file owns the host window, the DIB
 * the frames land in, and translates input/focus into the engine's fire/focus
 * calls. The shell UI speaks the callbacks this file forwards (title/url/progress/
 * dialog/download/...).
 */

#include "agave_webview.h"
#include "agb_log.h"
#include "shot_png.h"
#include "view_backend.h"
#include "view_impl.h"
#include "shell_downloads.h"

#include <windows.h>
#include <windowsx.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winhttp.h>

/* mb.h's own loader path is C++; we link the import library directly. */
#ifndef ENABLE_MB
#define ENABLE_MB 1
#endif
#include "mb.h"

/* Declared in the DLL but missing from mb.h's ITERATOR list. */
MB_EXTERN_C void MB_CALL_TYPE mbOnMouseOverUrlChanged(mbWebView webView,
                                                      mbMouseOverUrlChangedCallback callback,
                                                      void* param);

/* Context-menu executor: runs one mbMenuItemId through the engine's own menu
 * command path (see mbMenuItemId). Exported by the DLL, not in mb.h. */
MB_EXTERN_C void MB_CALL_TYPE mbExecuteContextMenu(mbWebView webView, int itemId);

/* Engine -> host context-menu notification: not used. Its argument layout is
 * undeclared and the values it hands over do not look like coordinates, and the
 * control's own WM_RBUTTONUP (below) is a cleaner trigger. The setter exists in
 * the export table if this ever needs revisiting. */

#define MBV_CTX_MESSAGE   (WM_APP + 0x210)
#define MBV_DL_MESSAGE    (WM_APP + 0x211)
#define MBV_CB_MESSAGE    (WM_APP + 0x212)
/* Posted by mbv_set_focus/kill_focus: the engine focus call runs on
 * the host window's message turn instead of in the caller's stack. */
#define MBV_FOCUS_MSG     (WM_APP + 0x213)
#define MBV_CTX_TIMER     2     /* id 1 is the engine's own frame-pump timer */

enum {
    MBV_EV_TITLE = 1,
    MBV_EV_URL,
    MBV_EV_PROGRESS,
    MBV_EV_STATUS,
    MBV_EV_ERROR,
    MBV_EV_DOCREADY,
    MBV_EV_MESSAGE,
    /* Encoded favicon bytes (`bin`), see mbvOnFavicon. */
    MBV_EV_FAVICON,
    /* A host fetch finished (`p` = MvFetch*, owned by the dispatcher). */
    MBV_EV_FETCH,
    /* A popup the shell refused: destroyed later, never from inside the engine's
     * onCreateView callback (that crashed the next window.open). */
    MBV_EV_DESTROY,
    /* A view whose host asked for destroy while a load was in flight: the load
     * has settled and the engine can be torn down now (see mbv_destroy). */
    MBV_EV_FINALIZE
};

typedef struct MbEvent {
    int   type;
    char* a;
    char* b;
    int   n1;
    int   n2;
    /* Binary payload (favicon bytes): copied by postEventBin, freed by the
     * dispatcher after the callback returns. */
    void* bin;
    int   binLen;
    /* Opaque payload handed to the dispatcher (a finished host fetch). */
    void* ptr;
} MbEvent;

/* A host-initiated request (mbv_fetch) still in flight. It has no
 * relationship to the document, so it survives a navigation; only destroying
 * the control cancels it. */
typedef struct MvFetch {
    struct MbView* v;            /* NULL once the control is being destroyed */
    AgaveWebViewFetchFn done;
    void* user;
    char  url[2048];
    char* data;
    int   len;
    int   failed;
    int   cancelled;
} MvFetch;

#define MBV_PROFILE_MAX   MAX_PATH

typedef struct MbView MbView;
typedef struct MbDownload MbDownload;

struct MbView {
    mbWebView            wv;
    HWND                 hwnd;       /* our host window; the engine has none */
    HWND                 backdrop;   /* opaque fill until the first frame */
    const ShellHost*     host;       /* shell services, may be NULL */
    HWND                 parent;
    AgaveWebViewCallback cb;
    void*                user;

    /* The engine's frames are blitted into this DIB and the host window paints
     * from it (docs/arch-mb-offscreen.md). */
    HDC                  fbDc;
    HBITMAP              fbBitmap;
    HGDIOBJ              fbOldBitmap;
    void*                fbBits;
    int                  fbW, fbH;
    int                  fbPainted;      /* a frame for the current size arrived */
    int                  fbLogged;       /* first-frame log/dump already done */
    int                  engineFocused;   /* mbSetFocus was applied, not killed */

    char                 url[4096];
    char                 title[1024];
    /* The one host fetch in flight (mbv_fetch), cancelled on destroy. */
    MvFetch*             fetch;
    int                  canBack;
    int                  canForward;
    int                  loading;
    int                  progress;
    /* 1 once the control has committed a document (first mbOnURLChanged).
     * mbReload() needs one: called while the first navigation is still in
     * flight it drops that load and starts nothing. */
    int                  committed;
    /* A document exists and its main frame can take mbRunJs. Set on
     * document-ready and never cleared: applying zoom during a navigation
     * (before the new document exists) can queue JS for a frame the engine is
     * about to replace, which faults inside mb132. */
    int                  docReady;
int                  restoreCache;   /* a hard reload turned the caches off */
    /* Context menu: one request at a time (the control delivers bursts of
     * WM_RBUTTONUP), and none while our menu is on screen. The menu must open
     * even when the page cannot answer the element probe, so a timer opens it
     * with the basic items and the probe answer only *enriches* it. */
    int                  ctxPending;
    int                  ctxOpen;
    unsigned long        ctxTick;
    int                  ctxX, ctxY;
    int                  zoom;
    int                  visible;
    /* Resize -> painted timing: set_rect records the size it asked for; the
     * control's next WM_PAINT reports how long that took. has_frame() only says
     * yes once a paint arrived for the current size (switchTabWarm uses it). */
    int                  paintPending;
    int                  paintW, paintH;
    unsigned long long   paintTick;
    int                  paintedW, paintedH;
    /* Device pixels at the parent window's left/right/bottom edge that resize
     * the window instead of reaching the page (0 = off). */
    int                  resizeEdge;
    int                  destroying;
    /* Destroy requested while the engine still has a request in flight: the
     * control stays alive (hidden) until the load settles, then finalizes. */
    int                  destroyPending;
    int                  deviceScale;
    /* Element inspector: host owns the mouse while this is set (see
     * mbv_set_input_capture). */
    int                  inputCapture;
    AgaveWebViewInputFn  inputFn;
    void*                inputUser;

    LONG                 refs;
    DWORD                uiThread;

    RECT                 rect;
    char                 downloadDir[MBV_PROFILE_MAX];
    char                 profileDir[MBV_PROFILE_MAX];
};

struct MbDownload {
    MbDownload* next;
    MbView*     view;
    int         id;
    int         done;
    char        url[2048];
    char        path[MBV_PROFILE_MAX];   /* display path (resolved on finish) */
    char        dir[MBV_PROFILE_MAX];    /* directory handed to miniblink */
    char        stem[MAX_PATH];          /* base name without extension */
    double      total;
    double      received;
    int         error;
};

static void registerBackdropClass(void)
{
    static int registered;
    WNDCLASSEXW wc;

    if (registered)
        return;
    registered = 1;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(NULL);
    /* Debug colour: a tab whose page has not painted its first frame shows this
     * vivid magenta, so the backdrop is easy to spot. */
    wc.hbrBackground = CreateSolidBrush(RGB(255, 0, 255));
    wc.lpszClassName = L"MiniShellViewBackdrop";
    RegisterClassExW(&wc);
}

static char        g_profileDir[MBV_PROFILE_MAX];
static mbSettings* g_mbSettings;
static LONG        g_mbInitOnce;
static LONG        g_nextDownloadId = 1;
static CRITICAL_SECTION g_dlLock;
static int         g_dlLockReady;
static MbDownload* g_downloads;

/* Windows' proxy is the only one the engine will use: miniblink does not read
 * the Internet Settings itself and has no PAC / bypass-list support, so on a
 * machine where the proxy is mandatory every navigation just hangs (no
 * response, no error, the tab stays at 5%).  The adapter therefore reads the
 * system proxy and hands it to the engine before the first navigation. */
static mbProxy g_systemProxy;
static int     g_systemProxySet;
static int     g_systemProxyLoaded;

/* Feeds the engine the page's device scale (page zoom * display scale). Defined
 * with the rest of the zoom API further down, needed by the callbacks above it. */
static void viewApplyEngineScale(MbView* v);

/* ------------------------------------------------------------------------- */
/* small helpers                                                             */
/* ------------------------------------------------------------------------- */

static void wideFromUtf8(const char* src, wchar_t* dst, int cap)
{
    if (!dst || cap <= 0)
        return;
    dst[0] = 0;
    if (!src)
        return;
    MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, cap);
    dst[cap - 1] = 0;
}

static void copyStr(char* dst, size_t cap, const char* src)
{
    if (!dst || cap == 0)
        return;
    if (!src)
        src = "";
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = 0;
}

static void ensureDownloadLock(void)
{
    if (!g_dlLockReady) {
        InitializeCriticalSection(&g_dlLock);
        g_dlLockReady = 1;
    }
}

/* Opt-in engine timeline: MBV_TRACE=1 writes one [nav] line per miniblink
 * call and callback, so a load that never commits can be compared against one
 * that does (which callback stopped arriving, and when). */
static int g_traceOn = -1;

/* Opt-in engine timeline (MBV_TRACE=1).  Logging every callback is cheap in
 * isolation but the log flushes per line, and a callback per console message
 * from an ad-heavy page is exactly the kind of UI-thread stall this shell does
 * not need by default. */
static void trace(const char* fmt, ...)
{
    char text[512];
    va_list args;

    if (g_traceOn < 0) {
        const char* env = getenv("MBV_TRACE");

        g_traceOn = (env && env[0] && !(env[0] == '0' && env[1] == 0)) ? 1 : 0;
    }

    if (!g_traceOn)
        return;

    va_start(args, fmt);
    _vsnprintf(text, sizeof(text) - 1, fmt ? fmt : "", args);
    va_end(args);
    text[sizeof(text) - 1] = 0;

    agbLog(AGB_LOG_NAV, "mbv[tid=%lu]: %s", (unsigned long)GetCurrentThreadId(), text);
}

static void trace(const char* fmt, ...);
static void stripJsonString(const char* json, const char* key, char* out, size_t cap);

/* ------------------------------------------------------------------------- */
/* system proxy                                                              */
/* ------------------------------------------------------------------------- */

static int proxyParseEntry(const char* entry, mbProxy* out)
{
    const char* host = entry;
    const char* colon;
    size_t n;

    while (*host == ' ' || *host == '\t')
        ++host;

    colon = strrchr(host, ':');
    if (!colon || colon == host)
        return 0;

    n = (size_t)(colon - host);
    if (n >= sizeof(out->hostname))
        n = sizeof(out->hostname) - 1;
    memcpy(out->hostname, host, n);
    out->hostname[n] = 0;
    out->port = (unsigned short)atoi(colon + 1);

    return out->port != 0;
}

/* "http=1.2.3.4:8080;https=1.2.3.4:8081" or "1.2.3.4:8080".  miniblink has one
 * proxy for every scheme, so https wins, then http, then a bare entry. */
static void proxyFromSpec(const char* spec, mbProxy* out)
{
    char buffer[512];
    char* entries[16];
    char* save = NULL;
    char* token;
    int count = 0;
    int i;

    memset(out, 0, sizeof(*out));
    out->type = MB_PROXY_HTTP;

    _snprintf(buffer, sizeof(buffer) - 1, "%s", spec ? spec : "");
    buffer[sizeof(buffer) - 1] = 0;

    token = strtok_s(buffer, ";", &save);
    while (token && count < (int)(sizeof(entries) / sizeof(entries[0]))) {
        entries[count++] = token;
        token = strtok_s(NULL, ";", &save);
    }

    for (i = 0; i < count; ++i)
        if (!_strnicmp(entries[i], "https=", 6) && proxyParseEntry(entries[i] + 6, out))
            return;

    for (i = 0; i < count; ++i)
        if (!_strnicmp(entries[i], "http=", 5) && proxyParseEntry(entries[i] + 5, out))
            return;

    for (i = 0; i < count; ++i)
        if (!_strnicmp(entries[i], "socks=", 6)) {
            out->type = MB_PROXY_SOCKS5;
            if (proxyParseEntry(entries[i] + 6, out))
                return;
        }

    for (i = 0; i < count; ++i)
        if (!strchr(entries[i], '=') && proxyParseEntry(entries[i], out))
            return;
}

/* Read the proxy once, before the first navigation.  `AGB_PROXY=host:port`
 * overrides it, `AGB_PROXY=none` forces direct connections. */
static void ensureSystemProxy(void)
{
    const char* env;
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config;
    char spec[512];

    if (g_systemProxyLoaded)
        return;
    g_systemProxyLoaded = 1;

    env = getenv("AGB_PROXY");
    if (env && env[0]) {
        if (!_stricmp(env, "none") || !_stricmp(env, "off") || !strcmp(env, "0")) {
            agbLog(AGB_LOG_SHELL, "proxy: direct (AGB_PROXY)");
            return;
        }

        proxyFromSpec(env, &g_systemProxy);
        g_systemProxySet = g_systemProxy.port != 0;
        agbLog(AGB_LOG_SHELL, "proxy: %s:%u (AGB_PROXY)", g_systemProxy.hostname,
               (unsigned)g_systemProxy.port);
        return;
    }

    memset(&config, 0, sizeof(config));
    if (!WinHttpGetIEProxyConfigForCurrentUser(&config)) {
        agbLog(AGB_LOG_SHELL, "proxy: cannot read the Windows settings (err %lu)",
               (unsigned long)GetLastError());
        return;
    }

    if (config.lpszProxy && config.lpszProxy[0]) {
        spec[0] = 0;
        WideCharToMultiByte(CP_UTF8, 0, config.lpszProxy, -1, spec, sizeof(spec), NULL, NULL);
        proxyFromSpec(spec, &g_systemProxy);
        g_systemProxySet = g_systemProxy.port != 0;
        agbLog(AGB_LOG_SHELL, "proxy: %s:%u (windows%s)", g_systemProxy.hostname,
               (unsigned)g_systemProxy.port,
               config.lpszProxyBypass ? ", bypass list ignored" : "");
    } else if (config.lpszAutoConfigUrl) {
        /* miniblink has no PAC support: a machine that only publishes a PAC
         * would hang on every request, so say so instead of loading nothing. */
        agbLog(AGB_LOG_SHELL, "proxy: Windows uses a PAC script; miniblink cannot use it "
               "(set AGB_PROXY=host:port)");
    } else {
        agbLog(AGB_LOG_SHELL, "proxy: direct (Windows has no proxy)");
    }

    if (config.lpszProxy)
        GlobalFree(config.lpszProxy);
    if (config.lpszProxyBypass)
        GlobalFree(config.lpszProxyBypass);
    if (config.lpszAutoConfigUrl)
        GlobalFree(config.lpszAutoConfigUrl);
}

/* The engine backend's window procedure: the host window the shell gives a tab,
 * which owns the framebuffer DIB and translates Win32 input into mbFire* calls
 * (docs/arch-mb-offscreen.md). */
static LRESULT CALLBACK mbvViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

/* The engine runs without a control window and hands frames over as pixels
 * (docs/arch-mb-offscreen.md); the host window paints them. */
static int viewUseFramebuffer(void)
{
    static int logged;

    if (!logged) {
        logged = 1;
        agbLog(AGB_LOG_SHELL, "view mode: framebuffer");
    }

    return 1;
}

/* The engine's frame callback: BGRA pixels are only valid during the call, so
 * copy them straight into the host DIB. Runs on the UI thread (the one that
 * called mbInit), so the WM_PAINT blit needs no lock. */
static void MB_CALL_TYPE mbvOnPaintUpdated(mbWebView wv, void* param,
                                           const HDC hdc, int x, int y,
                                           int cx, int cy)
{
    MbView* v = (MbView*)param;

    (void)wv;

    if (!v || !v->fbDc || cx <= 0 || cy <= 0)
        return;

    BitBlt(v->fbDc, x, y, cx, cy, hdc, x, y, SRCCOPY);

    if (!v->fbPainted && cx > 1 && cy > 1)
        v->fbPainted = 1;

    if (!v->fbLogged && cx > 1 && cy > 1) {
        const char* dump = getenv("AGB_TEST_FB_DUMP");

        v->fbLogged = 1;
        agbLog(AGB_LOG_SHELL, "framebuffer: first frame %dx%d (pid=%lu)", cx, cy,
               (unsigned long)GetCurrentProcessId());

        /* Headless proof that the engine's pixels reached the host DIB. */
        if (dump && dump[0] && v->fbBits && v->fbW > 0 && v->fbH > 0) {
            if (shotWritePng(dump, (const unsigned char*)v->fbBits, v->fbW,
                             v->fbH, v->fbW * 4) == 1)
                agbLog(AGB_LOG_SHELL, "framebuffer: dumped %dx%d -> %s", v->fbW,
                       v->fbH, dump);
        }
    }

    if (v->hwnd) {
        RECT rect;

        rect.left = x;
        rect.top = y;
        rect.right = x + cx;
        rect.bottom = y + cy;
        InvalidateRect(v->hwnd, &rect, FALSE);
    }
}

/* Resizes the host DIB the engine frames land in. */
static void viewFramebufferResize(MbView* v, int width, int height)
{
    BITMAPINFO info;
    HDC screen;
    void* bits = NULL;

    if (!v)
        return;

    if (width < 1)
        width = 1;
    if (height < 1)
        height = 1;

    if (v->fbDc && v->fbW == width && v->fbH == height)
        return;

    if (v->fbDc) {
        SelectObject(v->fbDc, v->fbOldBitmap);
        DeleteObject(v->fbBitmap);
        DeleteDC(v->fbDc);
    }

    v->fbDc = NULL;
    v->fbBitmap = NULL;
    v->fbOldBitmap = NULL;

    screen = GetDC(NULL);
    v->fbDc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);

    if (!v->fbDc)
        return;

    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;   /* top-down */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    v->fbBitmap = CreateDIBSection(v->fbDc, &info, DIB_RGB_COLORS, &bits, NULL, 0);

    if (!v->fbBitmap || !bits) {
        DeleteDC(v->fbDc);
        v->fbDc = NULL;
        return;
    }

    v->fbOldBitmap = SelectObject(v->fbDc, v->fbBitmap);
    v->fbBits = bits;

    /* Opaque canvas until the first frame arrives. */
    {
        RECT all;
        HBRUSH white;

        all.left = 0;
        all.top = 0;
        all.right = width;
        all.bottom = height;
        white = CreateSolidBrush(RGB(255, 255, 255));
        FillRect(v->fbDc, &all, white);
        DeleteObject(white);
    }

    v->fbW = width;
    v->fbH = height;
    /* A frame for the old size says nothing about the new one: switchTabWarm
     * waits on has_frame() and must see the repaint that follows this. */
    v->fbPainted = 0;
}

static void viewFramebufferFree(MbView* v)
{
    if (!v)
        return;

    if (v->fbDc) {
        SelectObject(v->fbDc, v->fbOldBitmap);
        DeleteDC(v->fbDc);
    }
    if (v->fbBitmap)
        DeleteObject(v->fbBitmap);

    v->fbDc = NULL;
    v->fbBitmap = NULL;
    v->fbOldBitmap = NULL;
    v->fbW = 0;
    v->fbH = 0;
}

static void viewFramebufferPaint(MbView* v, HDC hdc)
{
    RECT client;

    if (!v || !v->fbDc || !hdc)
        return;

    if (!GetClientRect(v->hwnd, &client))
        return;

    BitBlt(hdc, 0, 0, client.right, client.bottom, v->fbDc, 0, 0, SRCCOPY);
}

/* WM_* -> mbFire* translation. The modifiers are passed in (the shell's single
 * window reads them once for every event, the old host window read them from
 * GetKeyState here) so both paths produce the same flags. */
static unsigned viewMouseFlags(unsigned keys, unsigned mods)
{
    unsigned flags = 0;

    if (keys & MK_LBUTTON) flags |= MB_LBUTTON;
    if (keys & MK_RBUTTON) flags |= MB_RBUTTON;
    if (keys & MK_MBUTTON) flags |= MB_MBUTTON;
    if (mods & AGW_MOD_SHIFT) flags |= MB_SHIFT;
    if (mods & AGW_MOD_CTRL) flags |= MB_CONTROL;

    return flags;
}

/* Modifier state as the keyboard reports it right now (the window-procedure
 * path: the host window owns the messages there). */
static unsigned viewCurrentMods(void)
{
    unsigned mods = 0;

    if (GetKeyState(VK_SHIFT) & 0x8000) mods |= AGW_MOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000) mods |= AGW_MOD_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000) mods |= AGW_MOD_ALT;

    return mods;
}

static int viewFireMouse(MbView* v, unsigned message, WPARAM wp, LPARAM lp)
{
    if (!v || !v->wv)
        return 0;

    return mbFireMouseEvent(v->wv, message, (int)(short)LOWORD(lp),
                            (int)(short)HIWORD(lp),
                            viewMouseFlags((unsigned)wp, viewCurrentMods())) ? 1 : 0;
}

/* Element inspector owns the pointer (agave_webview_set_input_capture): the
 * page must see no hover and no clicks. Both entry paths run this check, so a
 * forwarded event and a window-procedure event cannot disagree. Returns 1 when
 * the event was consumed. */
static int viewCapturedInput(MbView* v, unsigned msg, int x, int y)
{
    if (!v || !v->inputCapture)
        return 0;

    switch (msg) {
    case WM_MOUSEMOVE:
        if (v->inputFn)
            v->inputFn((AgaveWebView*)v, 0, x, y, v->inputUser);
        return 1;

    case WM_LBUTTONUP:
        if (v->inputFn)
            v->inputFn((AgaveWebView*)v, 1, x, y, v->inputUser);
        return 1;

    case WM_RBUTTONUP:
        if (v->inputFn)
            v->inputFn((AgaveWebView*)v, 2, x, y, v->inputUser);
        return 1;

    /* Swallow the presses too, otherwise the page would see half a click. */
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        return 1;

    default:
        return 0;
    }
}

/* Defined next to the context-menu plumbing further down. */
static void showContextMenu(MbView* v, int x, int y);

/* The shell's own page menu. mbSetContextMenuEnabled(FALSE) makes the engine
 * swallow right clicks (no WM_CONTEXTMENU ever reaches a host), so the menu is
 * opened from the mouse-up the host still receives. One menu at a time, and
 * none while ours is on screen (the engine delivers bursts of WM_RBUTTONUP). */
static void viewMaybeContextMenu(MbView* v, int x, int y)
{
    if (!v || v->destroying || v->ctxOpen)
        return;
    if (GetTickCount() - v->ctxTick < 250)
        return;

    v->ctxTick = GetTickCount();
    showContextMenu(v, x, y);
}

static void registerHostViewClass(void)
{
    static int registered;
    WNDCLASSEXW wc;

    if (registered)
        return;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = mbvViewProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"MiniShellViewHost";
    RegisterClassExW(&wc);
    registered = 1;
}


static void ensureMbInit(void)
{

    if (InterlockedCompareExchange(&g_mbInitOnce, 1, 0) != 0)
        return;

    trace("mbInit begin");
    mbEnableHighDPISupport();
    mbInit(g_mbSettings);
    trace("mbInit done");

    ensureDownloadLock();
}

static MbView* viewFromHwnd(HWND hwnd)
{
    return (MbView*)GetPropW(hwnd, L"mbshell_view");
}

static void viewAddRef(MbView* v)
{
    InterlockedIncrement(&v->refs);
}

static void viewRelease(MbView* v)
{
    if (InterlockedDecrement(&v->refs) == 0) {
        if (v->hwnd)
            RemovePropW(v->hwnd, L"mbshell_view");
        free(v);
    }
}

static void viewMarkDestroyed(MbView* v)
{
    /* Downloads keep their own reference, so the view stays allocated until
     * the last job finishes; the flag stops callbacks from touching the UI. */
    v->destroying = 1;

    /* A host fetch is independent of the document but its terminal callback
     * lands on the loader thread and would post to a window that is going
     * away. Detach it: the callback sees v == NULL and releases the job.
     *
     * Deliberately NOT mbNetCancelWebUrlRequest(): the shipped export returns
     * a plain 1 instead of a request id (disassembly: the wrapper always sets
     * eax=1), so canceling with it dereferences a bogus id and AVs inside
     * mb132 (seen as mbNetCancelWebUrlRequest+0x8 when closing a tab whose
     * icon was still downloading). The icon request is short-lived and its
     * completion only touches the detached job. */
    if (v->fetch) {
        MvFetch* f = v->fetch;

        v->fetch = NULL;
        f->v = NULL;
        f->cancelled = 1;
    }
}

/* Defined next to mbv_destroy(); runs on the UI thread once a retired
 * view has no load left in flight. */
static void viewFinishDestroy(MbView* v);

/* ------------------------------------------------------------------------- */
/* JS string quoting                                                         */
/* ------------------------------------------------------------------------- */

static size_t jsQuote(const char* src, char* out, size_t cap)
{
    size_t o = 0;

    if (cap < 3)
        return 0;

    out[o++] = '"';
    for (; src && *src && o + 8 < cap; ++src) {
        unsigned char c = (unsigned char)*src;
        switch (c) {
        case '"':  out[o++] = '\\'; out[o++] = '"';  break;
        case '\\': out[o++] = '\\'; out[o++] = '\\'; break;
        case '\n': out[o++] = '\\'; out[o++] = 'n';  break;
        case '\r': out[o++] = '\\'; out[o++] = 'r';  break;
        case '\t': out[o++] = '\\'; out[o++] = 't';  break;
        default:
            if (c < 0x20) {
                o += (size_t)_snprintf(out + o, cap - o, "\\u%04x", (unsigned)c);
            } else {
                out[o++] = (char)c;
            }
            break;
        }
    }
    out[o++] = '"';
    out[o] = 0;
    return o;
}

/* ------------------------------------------------------------------------- */
/* prelude: agavePostMessage / clipboard for legacy page scripts            */
/* ------------------------------------------------------------------------- */

static const char kPreludeJs[] =
    "(function(){"
    " if (window.__mbShellPrelude) return; window.__mbShellPrelude = 1;"
    " window.__mbClipboardSetText = function(t){"
    "   try { mbQuery(0x6d62636c, '__mbclip__' + String(t), function(){}); } catch (e) {}"
    " };"
    " if (!navigator.clipboard) navigator.clipboard = {};"
    " if (!navigator.clipboard.writeText) {"
    "   navigator.clipboard.writeText = function(t){"
    "     window.__mbClipboardSetText(t); return Promise.resolve();"
    "   };"
    " }"
    " window.agavePostMessage = function(t){"
    "   try { mbQuery(0x6d626d73, String(t), function(){}); } catch (e) {}"
    " };"
    /* Tab traversal leaves the page: Chromium's embedding API has a
     * "focus moved out" notification, miniblink exposes none, so the page
     * reports it itself. Only the ends of the tab order count: in the middle of
     * the document the browser keeps the keyboard and walks to the next
     * element. */
    " function __mbTabbables(){"
    "   var nodes = document.querySelectorAll('a[href],area[href],button,input,select,textarea,iframe,object,embed,[tabindex],[contenteditable=\"\"],[contenteditable=\"true\"]');"
    "   var out = [];"
    "   for (var i = 0; i < nodes.length; i++) {"
    "     var el = nodes[i];"
    "     if (el.tabIndex < 0 || el.disabled) continue;"
    "     if (!el.offsetWidth && !el.offsetHeight && el.getClientRects().length === 0) continue;"
    "     out.push(el);"
    "   }"
    "   return out;"
    " }"
    " document.addEventListener('keydown', function(e){"
    "   if (e.key !== 'Tab' || e.ctrlKey || e.altKey || e.metaKey) return;"
    "   try {"
    "     var list = __mbTabbables();"
    "     var i = list.indexOf(document.activeElement);"
    "     var last = i === list.length - 1;"
    "     var first = i <= 0;"
    "     if ((!e.shiftKey && (list.length === 0 || last)) || (e.shiftKey && first))"
    "       window.agavePostMessage('host:report:tab-end|' + (e.shiftKey ? 'shift' : 'end'));"
    "   } catch (err) {}"
    " }, true);"
    "})();";

static void injectPrelude(MbView* v)
{
    mbWebFrameHandle frame = mbWebFrameGetMainFrame(v->wv);
    if (!frame)
        return;
    mbRunJs(v->wv, frame, kPreludeJs, FALSE, NULL, NULL, NULL);
}

static void setClipboardTextA(const char* utf8)
{
    int len;
    wchar_t* wide;

    if (!utf8)
        return;

    len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (len <= 0)
        return;

    wide = (wchar_t*)calloc((size_t)len, sizeof(wchar_t));
    if (!wide)
        return;
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, len);

    if (OpenClipboard(NULL)) {
        HGLOBAL mem;
        size_t bytes = (size_t)len * sizeof(wchar_t);

        EmptyClipboard();
        mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (mem) {
            void* dst = GlobalLock(mem);
            if (dst) {
                memcpy(dst, wide, bytes);
                GlobalUnlock(mem);
                SetClipboardData(CF_UNICODETEXT, mem);
            } else {
                GlobalFree(mem);
            }
        }
        CloseClipboard();
    }

    free(wide);
}

/* ------------------------------------------------------------------------- */
/* miniblink callbacks                                                       */
/* ------------------------------------------------------------------------- */

/* miniblink calls some of these on its loader thread (the probe checks the
 * thread).  The shell's Tab state and chrome are UI-thread only, so every
 * callback is posted to the control window and dispatched by its subclass. */
static void postEvent(MbView* v, int type, const char* a, const char* b,
                      int n1, int n2)
{
    MbEvent* e;

    /* FINALIZE is the one event a destroying view still needs: it is how the
     * engine tells the host that the last in-flight load settled. */
    if (!v || (v->destroying && type != MBV_EV_FINALIZE) || !v->hwnd)
        return;

    e = (MbEvent*)calloc(1, sizeof(*e));
    if (!e)
        return;

    e->type = type;
    e->n1 = n1;
    e->n2 = n2;
    if (a) {
        size_t n = strlen(a) + 1;
        e->a = (char*)malloc(n);
        if (e->a)
            memcpy(e->a, a, n);
    }
    if (b) {
        size_t n = strlen(b) + 1;
        e->b = (char*)malloc(n);
        if (e->b)
            memcpy(e->b, b, n);
    }

    if (!PostMessageW(v->hwnd, MBV_CB_MESSAGE, 0, (LPARAM)e)) {
        free(e->a);
        free(e->b);
        free(e->bin);
        free(e);
    }
}

/* Same queue, with an owned binary payload (favicon bytes). */
static void postEventBin(MbView* v, int type, const char* a, const void* bin,
                         int binLen)
{
    MbEvent* e;

    if (!v || !bin || binLen <= 0 || (v->destroying) || !v->hwnd)
        return;

    e = (MbEvent*)calloc(1, sizeof(*e));
    if (!e)
        return;

    e->type = type;
    if (a) {
        size_t n = strlen(a) + 1;

        e->a = (char*)malloc(n);
        if (e->a)
            memcpy(e->a, a, n);
    }
    e->bin = malloc((size_t)binLen);
    if (!e->bin) {
        free(e->a);
        free(e);
        return;
    }
    memcpy(e->bin, bin, (size_t)binLen);
    e->binLen = binLen;

    if (!PostMessageW(v->hwnd, MBV_CB_MESSAGE, 0, (LPARAM)e)) {
        free(e->a);
        free(e->bin);
        free(e);
    }
}

/* Same queue, carrying an opaque pointer (a finished host fetch). */
static void postEventPtr(MbView* v, int type, void* ptr)
{
    MbEvent* e;

    if (!v || !ptr || !v->hwnd)
        return;

    e = (MbEvent*)calloc(1, sizeof(*e));
    if (!e) {
        free(ptr);
        return;
    }

    e->type = type;
    e->ptr = ptr;

    if (!PostMessageW(v->hwnd, MBV_CB_MESSAGE, 0, (LPARAM)e)) {
        free(e->ptr);
        free(e);
    }
}

static void mbvFetchRelease(MvFetch* f);

static void deliverEvent(MbView* v, MbEvent* e)
{
    if (!v || !e)
        return;

    /* The last load of a retired view settled: the engine is quiet, tear it
     * down. This must run before the `destroying` gate below. */
    if (e->type == MBV_EV_FINALIZE) {
        trace("retired view: last load settled, finalizing");
        viewFinishDestroy(v);
        return;
    }

    if (v->destroying)
        return;

    switch (e->type) {
    case MBV_EV_TITLE:
        copyStr(v->title, sizeof(v->title), e->a);
        if (v->cb.on_title)
            v->cb.on_title((AgaveWebView*)v, v->title, v->user);
        break;

    case MBV_EV_URL: {
        int changed = v->url[0] && e->a && strcmp(v->url, e->a) != 0;

        /* "about:blank" is the control's placeholder document, not a page the
         * host asked for: a reload must restart the real navigation. */
        if (e->a && e->a[0] && strcmp(e->a, "about:blank") != 0)
            v->committed = 1;

        copyStr(v->url, sizeof(v->url), e->a);
        v->canBack = e->n1;
        v->canForward = e->n2;

        /* A main-frame URL change is a navigation (link click, redirect).
         * mbOnNavigation fires for every subresource and cannot drive this:
         * on a heavy page it re-armed the loading state forever. */
        if (changed) {
            v->loading = 1;
            v->progress = 10;
            trace("ui: url committed, progress=10 url=%s", v->url);
            if (v->cb.on_progress)
                v->cb.on_progress((AgaveWebView*)v, v->progress, 0, v->user);
        }
        if (v->cb.on_url)
            v->cb.on_url((AgaveWebView*)v, v->url, v->user);
        break;
    }

    case MBV_EV_PROGRESS:
        v->loading = e->n2 ? 0 : 1;
        v->progress = e->n1;

        /* Some documents never report mbOnDocumentReady (a plain, fast page:
         * the callback is missing entirely). The load finished, so the document
         * exists - install the page helpers now instead of leaving the page
         * without agavePostMessage (favicon probe, find, inspect). */
        if (e->n2 && !v->docReady) {
            v->docReady = 1;
            if (v->zoom != 100)
                viewApplyEngineScale(v);
            injectPrelude(v);
        }

        if (v->cb.on_progress)
            v->cb.on_progress((AgaveWebView*)v, v->progress, e->n2, v->user);
        break;

    case MBV_EV_STATUS:
        if (v->cb.on_status)
            v->cb.on_status((AgaveWebView*)v, e->a ? e->a : "", v->user);
        break;

    case MBV_EV_ERROR:
        if (v->cb.on_error)
            v->cb.on_error((AgaveWebView*)v, e->n1, e->a ? e->a : v->url, v->user);
        break;

    case MBV_EV_DOCREADY:
        /* A fresh document starts unzoomed: put the tab's page zoom back and
         * install the shared page helpers. At 100% there is nothing to do - the
         * new document is already unzoomed - and skipping the run avoids a
         * queue entry for a document that redirects immediately. */
        v->docReady = 1;
        if (v->zoom != 100)
            viewApplyEngineScale(v);
        injectPrelude(v);
        if (v->loading) {
            v->progress = 60;
            if (v->cb.on_progress)
                v->cb.on_progress((AgaveWebView*)v, v->progress, 0, v->user);
        }
        break;

    case MBV_EV_MESSAGE:
        /* Page -> host messages arrive on the engine's blink thread; they are
         * posted here so the host always touches its UI on the UI thread. */
        if (v->cb.on_message)
            v->cb.on_message((AgaveWebView*)v, e->a ? e->a : "", v->user);
        break;

    case MBV_EV_FAVICON:
        if (v->cb.on_favicon)
            v->cb.on_favicon((AgaveWebView*)v, e->a ? e->a : "", e->bin,
                             e->binLen, v->user);
        break;

    case MBV_EV_FETCH: {
        MvFetch* f = (MvFetch*)e->ptr;

        if (f) {
            if (f->done)
                f->done((AgaveWebView*)v, f->user, f->url,
                        f->failed ? NULL : (const void*)f->data,
                        f->failed ? 0 : f->len);
            mbvFetchRelease(f);
        }
        e->ptr = NULL;
        break;
    }

    case MBV_EV_DESTROY:
        /* The popup was refused. By now the engine has returned from its
         * onCreateView callback, so the webview can go away safely; doing it
         * inside that callback left the engine pointing at freed memory and the
         * next window.open faulted in mb132_x64.dll. */
        mbv_destroy((AgaveWebView*)v);
        break;
    }
}

/* Network-level failure: the URL never produced a document. This is the
 * terminal callback for a load that never commits - mbOnLoadingFinish does not
 * fire for those - so it is the point where a view retired mid-request can be
 * finalized safely. Only the main URL is trusted: a failing subresource must
 * not tear down a view whose navigation is still in flight. */
static void MB_CALL_TYPE mbvOnLoadUrlFail(mbWebView wv, void* param,
                                          const char* url, void* job)
{
    MbView* v = (MbView*)param;

    (void)wv;
    (void)job;

    if (!v)
        return;

    if (v->destroying) {
        if (v->destroyPending && url && url[0] && v->url[0] && !_stricmp(url, v->url))
            postEvent(v, MBV_EV_FINALIZE, NULL, NULL, 0, 0);
        return;
    }

    trace("cb loadUrlFail: %s", url ? url : "");
}

static void MB_CALL_TYPE mbvOnTitle(mbWebView wv, void* param, const utf8* title)
{
    (void)wv;
    trace("cb title: %s", title ? title : "");
    postEvent((MbView*)param, MBV_EV_TITLE, title, NULL, 0, 0);
}

static void MB_CALL_TYPE mbvOnUrl(mbWebView wv, void* param, const utf8* url,
                                  BOOL canGoBack, BOOL canGoForward)
{
    MbView* v = (MbView*)param;

    (void)wv;
    trace("cb url: %s back=%d fwd=%d", url ? url : "",
          canGoBack ? 1 : 0, canGoForward ? 1 : 0);

    /* No zoom work here: this is the commit, and the new document's frame is not
     * ready. Running mbRunJs now queues a script against a frame the engine is
     * still swapping; when it goes away the engine executes the script on a dead
     * frame and faults (mb132+0x2508e3, read 0). The document-ready handler is
     * the first safe point. */

    postEvent(v, MBV_EV_URL, url, NULL,
              canGoBack ? 1 : 0, canGoForward ? 1 : 0);
}

static void MB_CALL_TYPE mbvOnLoadingFinish(mbWebView wv, void* param,
                                            mbWebFrameHandle frameId,
                                            const utf8* url, mbLoadingResult result,
                                            const utf8* failedReason)
{
    MbView* v = (MbView*)param;
    mbWebFrameHandle mainFrame = mbWebFrameGetMainFrame(wv);

    if (!v)
        return;
    if (frameId && frameId != mainFrame)
        return;

    if (v->destroying) {
        /* A destroy was requested while this load was in flight. This is the
         * point where the engine is done with the request: finalize on the UI
         * thread instead of racing the completion. */
        if (v->destroyPending)
            postEvent(v, MBV_EV_FINALIZE, NULL, NULL, 0, 0);
        return;
    }

    trace("cb loadingFinish result=%d url=%s failed=%s", (int)result,
          url ? url : "", failedReason ? failedReason : "");
    postEvent(v, MBV_EV_PROGRESS, NULL, NULL, 100, 1);

    /* The page is zoomed with a CSS zoom on its root; the engine's own factor
     * only reflects the display scale here. Log both so a page that reads smaller
     * than expected can be told apart from a lost zoom. */
    agbLog(AGB_LOG_NAV, "page zoom: css=%d%% engine=%.3f url=%s",
           v->zoom > 0 ? v->zoom : 100, (double)mbGetZoomFactor(v->wv), v->url);

    /* A hard reload switched both caches off for its one request. */
    if (v->restoreCache) {
        v->restoreCache = 0;
        mbSetMemoryCacheEnable(v->wv, TRUE);
        mbSetDiskCacheEnabled(v->wv, TRUE);
        trace("hard reload: caches restored");
    }

    /* A user stop is not an error: only a real failure gets the red status. */
    if (result == MB_LOADING_FAILED) {
        if (failedReason && failedReason[0])
            agbLog(AGB_LOG_NAV, "load failed (%s): %s", failedReason, url ? url : "");
        postEvent(v, MBV_EV_ERROR, url ? url : v->url, NULL, -2, 0);
    }
}

static void MB_CALL_TYPE mbvOnDocumentReady(mbWebView wv, void* param,
                                            mbWebFrameHandle frameId)
{
    MbView* v = (MbView*)param;

    if (!v || v->destroying)
        return;
    if (frameId && frameId != mbWebFrameGetMainFrame(wv))
        return;

    trace("cb documentReady");
    postEvent(v, MBV_EV_DOCREADY, NULL, NULL, 0, 0);
}

static void MB_CALL_TYPE mbvOnStatus(mbWebView wv, void* param, const utf8* url)
{
    (void)wv;
    postEvent((MbView*)param, MBV_EV_STATUS, url, NULL, 0, 0);
}

/* Favicon download finished. This runs on the engine's loader thread, so the
 * encoded bytes are copied into the event queue; the host decodes on the UI
 * thread (WIC and the tab model are UI-thread only). */
static void MB_CALL_TYPE mbvOnFavicon(mbWebView wv, void* param, const utf8* url,
                                      mbMemBuf* buf)
{
    MbView* v = (MbView*)param;

    (void)wv;

    if (!v || !buf || !buf->data || buf->length <= 0 || buf->length > 1024 * 1024)
        return;

    trace("cb favicon url=%s len=%d", url ? url : "", (int)buf->length);
    postEventBin(v, MBV_EV_FAVICON, url, buf->data, (int)buf->length);
}

/* --- host fetch (mbv_fetch) ------------------------------------ */
/* The engine runs these on its loader thread. The data is accumulated here and
 * handed to the UI thread once the job is terminal, so the host never sees a
 * partial icon. */

static void mbvFetchRelease(MvFetch* f)
{
    if (!f)
        return;

    free(f->data);
    free(f);
}

static void mbvFetchData(mbWebView wv, void* param, mbWebUrlRequestPtr request,
                         const char* data, int dataLength)
{
    MvFetch* f = (MvFetch*)param;
    char* grown;

    (void)wv;
    (void)request;

    if (!f || f->failed || f->cancelled || !data || dataLength <= 0)
        return;

    /* An icon is a few KB; anything near a megabyte is not one (a page that
     * points <link rel=icon> at a photo). Stop collecting; the job still ends
     * on its own (there is no usable cancel id, see viewMarkDestroyed). */
    if (f->len + dataLength > 1024 * 1024) {
        f->failed = 1;
        return;
    }

    grown = (char*)realloc(f->data, (size_t)f->len + (size_t)dataLength);
    if (!grown) {
        f->failed = 1;
        return;
    }

    f->data = grown;
    memcpy(f->data + f->len, data, (size_t)dataLength);
    f->len += dataLength;
}

static void mbvFetchResponse(mbWebView wv, void* param, mbWebUrlRequestPtr request,
                             mbWebUrlResponsePtr response)
{
    MvFetch* f = (MvFetch*)param;
    int status;

    (void)wv;
    (void)request;

    if (!f || !response)
        return;

    /* 404/500 pages still have a body; do not hand their HTML to the decoder. */
    status = mbNetGetHttpStatusCode(response);
    if (status >= 400)
        f->failed = 1;
}

static void mbvFetchFail(mbWebView wv, void* param, mbWebUrlRequestPtr request,
                         const utf8* error)
{
    MvFetch* f = (MvFetch*)param;

    (void)wv;
    (void)request;
    (void)error;

    if (f)
        f->failed = 1;
}

/* Terminal callback: the job is done, hand the bytes to the UI thread. */
static void mbvFetchFinish(mbWebView wv, void* param, mbWebUrlRequestPtr request,
                           double finishTime)
{
    MvFetch* f = (MvFetch*)param;

    (void)wv;
    (void)request;
    (void)finishTime;

    if (!f)
        return;

    if (!f->v || f->cancelled) {
        f->cancelled = 1;
        if (f->v && f->v->fetch == f)
            f->v->fetch = NULL;
        mbvFetchRelease(f);
        return;
    }

    if (f->v->fetch == f)
        f->v->fetch = NULL;

    postEventPtr(f->v, MBV_EV_FETCH, f);
}

int mbv_fetch(AgaveWebView* view, const char* url,
                        AgaveWebViewFetchFn done, void* user)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    MvFetch* f;
    mbWebUrlRequestPtr request;
    mbUrlRequestCallbacks callbacks;

    if (!v || !url || !url[0] || !done || v->destroying || !v->wv)
        return 0;

    request = mbNetCreateWebUrlRequest(url, "GET", "image/png");
    if (!request)
        return 0;

    f = (MvFetch*)calloc(1, sizeof(*f));
    if (!f)
        return 0;

    f->v = v;
    f->done = done;
    f->user = user;
    copyStr(f->url, sizeof(f->url), url);

    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.didReceiveResponseCallback = mbvFetchResponse;
    callbacks.didReceiveDataCallback = mbvFetchData;
    callbacks.didFailCallback = mbvFetchFail;
    callbacks.didFinishLoadingCallback = mbvFetchFinish;

    /* The export returns 1 ("started"), not an id - see viewMarkDestroyed. */
    if (!mbNetStartUrlRequest(v->wv, request, f, &callbacks)) {
        free(f);
        return 0;
    }

    v->fetch = f;
    trace("fetch start url=%s", f->url);
    return 1;
}

/* Load start (link click, form submit, back/forward, reload).  The URL is read
 * from mbOnURLChanged; here only the loading state is set, so a pushState URL
 * change cannot leave the toolbar stuck on the stop button. */
static BOOL MB_CALL_TYPE mbvOnNavigation(mbWebView wv, void* param,
                                         mbNavigationType navType, const utf8* url)
{
    /* Deliberately does not touch the loading state: this fires for every
     * subresource/iframe, and the toolbar must follow the main document. */
    (void)param;
    trace("cb navigation type=%d url=%s", (int)navType, url ? url : "");
    return TRUE;
}

static void MB_CALL_TYPE mbvOnConsole(mbWebView wv, void* param, mbConsoleLevel level,
                                      const utf8* message, const utf8* sourceName,
                                      unsigned sourceLine, const utf8* stackTrace)
{
    const char* tag = "con";
    (void)wv;
    (void)param;

    switch (level) {
    case mbLevelDebug:   tag = "con-debug"; break;
    case mbLevelInfo:    tag = "con-info";  break;
    case mbLevelWarning: tag = "con-warn";  break;
    case mbLevelError:   tag = "con-error"; break;
    default:             tag = "con-log";   break;
    }

    agbLog(AGB_LOG_UI, "[%s] %s (%s:%u)%s%s", tag,
           message ? message : "",
           sourceName ? sourceName : "?",
           sourceLine,
           stackTrace && stackTrace[0] ? "\n" : "",
           stackTrace && stackTrace[0] ? stackTrace : "");
}

static int mbvDialog(MbView* v, int type, const char* message, const char* def,
                     char* result, int resultSize)
{
    if (!v || !v->cb.on_dialog)
        return type == 1 ? 1 : 1;
    return v->cb.on_dialog((AgaveWebView*)v, type, message ? message : "",
                           def ? def : "", result, resultSize, v->user);
}

static void MB_CALL_TYPE mbvOnAlert(mbWebView wv, void* param, const utf8* msg)
{
    (void)wv;
    mbvDialog((MbView*)param, 0, msg, "", NULL, 0);
}

static BOOL MB_CALL_TYPE mbvOnConfirm(mbWebView wv, void* param, const utf8* msg)
{
    (void)wv;
    return mbvDialog((MbView*)param, 1, msg, "", NULL, 0) ? TRUE : FALSE;
}

static mbStringPtr MB_CALL_TYPE mbvOnPrompt(mbWebView wv, void* param, const utf8* msg,
                                            const utf8* defaultResult, BOOL* result)
{
    char answer[1024];
    int ok;

    (void)wv;
    answer[0] = 0;
    ok = mbvDialog((MbView*)param, 2, msg, defaultResult,
                   answer, sizeof(answer));
    if (result)
        *result = ok ? TRUE : FALSE;
    if (!ok)
        return NULL;
    return mbCreateStringWithCopy(answer, strlen(answer));
}

static void MB_CALL_TYPE mbvOnJsQuery(mbWebView wv, void* param, mbJsExecState es,
                                      int64_t queryId, int customMsg,
                                      const utf8* request)
{
    MbView* v = (MbView*)param;
    (void)wv;
    (void)es;
    (void)customMsg;

    (void)queryId;
    (void)customMsg;

    if (!v || v->destroying || !request)
        return;

    /* miniblink assigns queryId/customMsg itself; the payload is what carries
     * our meaning.  The prelude marks the clipboard channel explicitly. */
    if (!strncmp(request, "__mbclip__", 10)) {
        setClipboardTextA(request + 10);
        return;
    }

    /* Everything else is host UI state: hop to the control window's thread. */
    postEvent(v, MBV_EV_MESSAGE, request, NULL, 0, 0);
}

/* The page asked for a new window.  Create the control window first, then let
 * the shell adopt it as a tab (the shell calls set_user and reparents it). */
static mbWebView MB_CALL_TYPE mbvOnCreateView(mbWebView wv, void* param,
                                              mbNavigationType navType,
                                              const utf8* url,
                                              const mbWindowFeatures* features)
{
    MbView* from = (MbView*)param;
    MbView* popup;
    int x = 0, y = 0, w = 800, h = 600;

    (void)wv;
    (void)navType;

    if (!from || from->destroying)
        return NULL;

    agbLog(AGB_LOG_NAV, "mbv: new window url=%s", url ? url : "");

    if (features) {
        x = features->x;
        y = features->y;
        if (features->width > 0)  w = features->width;
        if (features->height > 0) h = features->height;
    }

    popup = (MbView*)mbv_create(from->parent, x, y, w, h,
                                          &from->cb, from->user);
    if (!popup)
        return NULL;

    copyStr(popup->url, sizeof(popup->url), url ? url : "");
    copyStr(popup->downloadDir, sizeof(popup->downloadDir), from->downloadDir);
    copyStr(popup->profileDir, sizeof(popup->profileDir), from->profileDir);
    popup->zoom = from->zoom;
    /* No mbSetZoomFactor here either: see viewApplyEngineScale - a factor below 1
     * drops the display scale, a factor above 1 paints the page oversized. */

    if (from->cb.on_new_window) {
        if (!from->cb.on_new_window((AgaveWebView*)from, (AgaveWebView*)popup,
                                    url ? url : "", from->user)) {
            /* Off screen right away, destroyed on the control's own message
             * queue: mbDestroyWebView inside this callback corrupted the engine
             * (the following window.open crashed in mb132_x64.dll). */
            if (popup->wv)
                mbShowWindow(popup->wv, 0);
            if (popup->hwnd)
                ShowWindow(popup->hwnd, SW_HIDE);

            postEvent(popup, MBV_EV_DESTROY, NULL, NULL, 0, 0);
            return NULL;
        }
    }

    return popup->wv;
}

static BOOL MB_CALL_TYPE mbvOnDestroy(mbWebView wv, void* param, void* unuse)
{
    MbView* v = (MbView*)param;
    (void)wv; (void)unuse;

    if (!v || v->destroying)
        return TRUE;

    /* window.close() destroys the real window; tell the shell to close the
     * tab.  mbDestroyWebView from the host sets destroying first, so this only
     * fires for page-initiated closes. */
    if (v->cb.on_close_window) {
        v->destroying = 1;
        v->cb.on_close_window((AgaveWebView*)v, v->user);
    }
    return TRUE;
}

/* ------------------------------------------------------------------------- */
/* downloads                                                                 */
/* ------------------------------------------------------------------------- */

static void postDownload(MbView* v, MbDownload* d, int state)
{
    if (!v || v->destroying || !v->hwnd)
        return;

    if (!PostMessageW(v->hwnd, MBV_DL_MESSAGE, (WPARAM)state, (LPARAM)d)) {
        /* window is gone; the ctx is freed by the download finish path */
    }
}

static void MB_CALL_TYPE mbvDlRecv(void* ptr, mbNetJob job, const char* data, int length)
{
    MbDownload* d = (MbDownload*)ptr;
    (void)job;
    (void)data;

    if (!d || d->done || length <= 0)
        return;

    d->received += (double)length;
    postDownload(d->view, d, 1);            /* MC_DL_PROGRESS */
}

/* The engine may rename a file to avoid a collision
 * (name[yyyy-mm-dd-hh-mm-ss](n).ext), so the display path is resolved from the
 * directory after the transfer instead of being guessed up front. */
static void resolveDownloadPath(MbDownload* d)
{
    char pattern[MBV_PROFILE_MAX];
    char best[MAX_PATH];
    FILETIME bestTime;
    HANDLE find;
    WIN32_FIND_DATAA fd;
    size_t stemLen;

    if (!d->dir[0])
        return;

    _snprintf(pattern, sizeof(pattern) - 1, "%s\\*", d->dir);
    pattern[sizeof(pattern) - 1] = 0;

    memset(&bestTime, 0, sizeof(bestTime));
    best[0] = 0;
    stemLen = strlen(d->stem);

    find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE)
        return;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        if (stemLen && _strnicmp(fd.cFileName, d->stem, stemLen) != 0)
            continue;
        if (!best[0] || CompareFileTime(&fd.ftLastWriteTime, &bestTime) > 0) {
            bestTime = fd.ftLastWriteTime;
            copyStr(best, sizeof(best), fd.cFileName);
        }
    } while (FindNextFileA(find, &fd));

    FindClose(find);

    if (best[0]) {
        _snprintf(d->path, sizeof(d->path) - 1, "%s\\%s", d->dir, best);
        d->path[sizeof(d->path) - 1] = 0;
    }
}

static void MB_CALL_TYPE mbvDlFinish(void* ptr, mbNetJob job, mbLoadingResult result)
{
    MbDownload* d = (MbDownload*)ptr;
    (void)job;

    if (!d || d->done)
        return;

    d->done = 1;
    d->error = (result == MB_LOADING_SUCCEEDED) ? 0 : (int)result;
    if (result == MB_LOADING_SUCCEEDED)
        resolveDownloadPath(d);

    {
        int state = (result == MB_LOADING_SUCCEEDED) ? MC_DL_FINISHED : MC_DL_FAILED;
        postDownload(d->view, d, state);
    }
}

static const char* fileNameFromUrl(const char* url)
{
    const char* p;
    const char* q;
    const char* name;

    if (!url)
        return "download.bin";

    p = strrchr(url, '/');
    name = p ? p + 1 : url;
    q = strchr(name, '?');
    if (!q)
        q = strchr(name, '#');
    if (q) {
        static char buf[512];
        size_t n = (size_t)(q - name);
        if (n >= sizeof(buf))
            n = sizeof(buf) - 1;
        memcpy(buf, name, n);
        buf[n] = 0;
        return buf[0] ? buf : "download.bin";
    }
    return name[0] ? name : "download.bin";
}

static const char* fileNameFromDisposition(const char* disposition)
{
    const char* p;
    static char name[512];
    size_t o = 0;

    if (!disposition)
        return NULL;

    p = strstr(disposition, "filename=");
    if (!p)
        p = strstr(disposition, "filename*=");
    if (!p)
        return NULL;

    p = strchr(p, '=') + 1;
    while (*p == ' ' || *p == '"' || *p == '\'')
        ++p;

    while (*p && *p != '"' && *p != ';' && *p != '\r' && *p != '\n' && o + 1 < sizeof(name)) {
        char c = *p++;
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '<' || c == '>' || c == '|' || (unsigned char)c < 32)
            c = '_';
        name[o++] = c;
    }
    name[o] = 0;

    return name[0] ? name : NULL;
}

/* Path allocation shared by both download entry points.  Returns NULL when the
 * job cannot be tracked. */
static MbDownload* downloadNew(MbView* v, const char* url, const char* disposition)
{
    MbDownload* d;
    const char* base;
    char name[MAX_PATH];
    char stem[MAX_PATH];
    char* dot;
    int n = 1;

    ensureDownloadLock();

    base = fileNameFromDisposition(disposition);
    if (!base || !base[0])
        base = fileNameFromUrl(url);

    copyStr(name, sizeof(name), base);
    copyStr(stem, sizeof(stem), name);
    dot = strrchr(stem, '.');
    if (dot && dot != stem)
        *dot = 0;
    else
        stem[0] = 0;

    for (;;) {
        char candidate[MBV_PROFILE_MAX];
        _snprintf(candidate, sizeof(candidate) - 1, "%s\\%s",
                  v->downloadDir[0] ? v->downloadDir : v->profileDir, name);
        candidate[sizeof(candidate) - 1] = 0;
        if (GetFileAttributesA(candidate) == INVALID_FILE_ATTRIBUTES)
            break;
        _snprintf(name, sizeof(name) - 1, "(%d) %s%s%s", n++, stem,
                  stem[0] ? "." : "", stem[0] ? (dot ? dot + 1 : "") : base);
        name[sizeof(name) - 1] = 0;
    }

    d = (MbDownload*)calloc(1, sizeof(*d));
    if (!d)
        return NULL;

    d->id = (int)InterlockedIncrement(&g_nextDownloadId);
    d->view = v;
    copyStr(d->url, sizeof(d->url), url);
    copyStr(d->dir, sizeof(d->dir),
            v->downloadDir[0] ? v->downloadDir : v->profileDir);
    copyStr(d->stem, sizeof(d->stem), stem[0] ? stem : base);
    _snprintf(d->path, sizeof(d->path) - 1, "%s\\%s", d->dir, name);
    d->path[sizeof(d->path) - 1] = 0;

    viewAddRef(v);

    EnterCriticalSection(&g_dlLock);
    d->next = g_downloads;
    g_downloads = d;

    /* Cap the history the downloads page can grow to. */
    {
        MbDownload* cur = g_downloads;
        int count = 0;

        while (cur) {
            ++count;
            cur = cur->next;
        }
        if (count > 200) {
            MbDownload** pp = &g_downloads;
            int keep = 200;

            while (*pp && keep-- > 0)
                pp = &(*pp)->next;
            while (*pp) {
                MbDownload* old = *pp;
                *pp = old->next;
                free(old);
            }
        }
    }
    LeaveCriticalSection(&g_dlLock);

    return d;
}

static void downloadForget(MbDownload* d)
{
    MbView* owner = d->view;

    EnterCriticalSection(&g_dlLock);
    {
        MbDownload** pp = &g_downloads;
        while (*pp) {
            if (*pp == d) {
                *pp = d->next;
                break;
            }
            pp = &(*pp)->next;
        }
    }
    LeaveCriticalSection(&g_dlLock);

    if (owner)
        viewRelease(owner);
    free(d);
}

/* Both mbDownloadByUtf8Path paths end here.  `dataBind` comes from the
 * blink-thread callback; it is what makes the transfer owned by miniblink. */
static mbDownloadOpt downloadBegin(MbView* v, const char* url, size_t expected,
                                   const char* mime, const char* disposition,
                                   mbNetJob job, mbNetJobDataBind* dataBind)
{
    MbDownload* d;
    mbDownloadBind bind;
    mbDownloadOpt opt;

    if (!v || v->destroying)
        return kMbDownloadOptCancel;

    d = downloadNew(v, url, disposition);
    if (!d)
        return kMbDownloadOptCancel;

    d->total = (double)expected;

    memset(&bind, 0, sizeof(bind));
    bind.param = d;
    bind.recvCallback = mbvDlRecv;
    bind.finishCallback = mbvDlFinish;

    agbLog(AGB_LOG_NAV, "mbv: download %s -> %s", url ? url : "", d->path);
    /* Undocumented (the docx only covers mbPopupDialogAndDownload): the `path`
     * argument is a DIRECTORY, not a file name - the engine appends the
     * disposition/URL name inside it.  d->path is only the display path. */
    opt = mbDownloadByUtf8Path(v->wv, NULL,
                               v->downloadDir[0] ? v->downloadDir : v->profileDir,
                               expected, url ? url : "", mime, disposition,
                               job, dataBind, &bind);
    agbLog(AGB_LOG_NAV, "mbv: download opt=%d", (int)opt);

    if (opt == kMbDownloadOptCancel) {
        downloadForget(d);
        return kMbDownloadOptCancel;
    }

    postDownload(v, d, MC_DL_STARTED);
    return opt;
}

static mbDownloadOpt MB_CALL_TYPE mbvOnDownloadBlink(mbWebView wv, void* param,
                                                     size_t expectedContentLength,
                                                     const char* url, const char* mime,
                                                     const char* disposition,
                                                     mbNetJob job,
                                                     mbNetJobDataBind* dataBind)
{
    (void)wv;
    return downloadBegin((MbView*)param, url, expectedContentLength, mime,
                         disposition, job, dataBind);
}

static BOOL MB_CALL_TYPE mbvOnDownload(mbWebView wv, void* param, mbWebFrameHandle frameId,
                                       const char* url, void* downloadJob)
{
    mbDownloadOpt opt;
    (void)wv;
    (void)frameId;

    opt = downloadBegin((MbView*)param, url, 0, NULL, NULL,
                        (mbNetJob)downloadJob, NULL);
    return opt == kMbDownloadOptCancel ? FALSE : TRUE;
}

static void deliverDownload(MbView* v, int state, MbDownload* d)
{
    MC_DOWNLOAD_INFO info;

    if (!d)
        return;

    /* The shell owns the list a browser shows (query/downloads page); the
     * adapter only reports what the engine did. */
    if (state == MC_DL_STARTED)
        shellDownloadsAdd(d->id, d->url, d->path, v);
    else if (state == MC_DL_PROGRESS)
        shellDownloadsProgress(d->id, d->received, d->total);
    else
        shellDownloadsFinish(d->id, state, d->received, d->total, d->error);

    memset(&info, 0, sizeof(info));
    info.state = state;
    info.utf8_url = d->url;
    info.utf8_path = d->path;
    info.received = (unsigned long long)d->received;
    info.total = (unsigned long long)d->total;
    info.error = d->error;

    if (v && !v->destroying && v->cb.on_download)
        v->cb.on_download((AgaveWebView*)v, &info, v->user);

    if (state == MC_DL_FINISHED || state == MC_DL_FAILED || state == MC_DL_CANCELLED) {
        MbView* owner = d->view;

        /* Keep the finished row for minishell://downloads; only the view ref goes
         * away.  The list is capped in downloadNew(). */
        d->view = NULL;
        d->done = 1;
        if (owner)
            viewRelease(owner);
    }
}

/* ------------------------------------------------------------------------- */
/* context menu                                                              */
/* ------------------------------------------------------------------------- */

static void stripJsonString(const char* json, const char* key, char* out, size_t cap)
{
    const char* p;
    size_t o = 0;

    out[0] = 0;
    p = strstr(json, key);
    if (!p)
        return;
    p = strchr(p, ':');
    if (!p)
        return;
    ++p;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p != '"')
        return;
    ++p;
    while (*p && *p != '"' && o + 1 < cap) {
        if (*p == '\\' && p[1]) {
            ++p;
            switch (*p) {
            case 'n': out[o++] = '\n'; break;
            case 'r': out[o++] = '\r'; break;
            case 't': out[o++] = '\t'; break;
            case '"': out[o++] = '"';  break;
            case '\\': out[o++] = '\\'; break;
            case '/': out[o++] = '/';  break;
            case 'u': {
                /* Keep non-ASCII escapes out of the menu path; the usual
                 * controls/selection text is ASCII enough for this menu. */
                int i;
                for (i = 0; i < 4 && p[1]; ++i)
                    ++p;
                break;
            }
            default: out[o++] = *p; break;
            }
            ++p;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
}

static void showContextMenu(MbView* v, int x, int y)
{
    if (!v || v->destroying || !v->cb.on_context_menu)
        return;

    /* No page query. The engine exposes no "what is under the pointer" API, and
     * routing it through JS made the menu depend on the page answering at all
     * (one dropped answer left it dead until reload). The menu opens straight
     * from the control's right click; the editing commands stay listed and the
     * engine decides whether they apply. */
    v->ctxOpen = 1;
    v->cb.on_context_menu((AgaveWebView*)v, x, y, "", "", "", 0, v->user);
    v->ctxOpen = 0;
}

/* ------------------------------------------------------------------------- */
/* control window subclass                                                   */
/* ------------------------------------------------------------------------- */

static LRESULT CALLBACK mbvViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    MbView* v = viewFromHwnd(hwnd);

    /* Element inspector: the host owns the mouse. Swallowing here (the control's
     * own message path) stops the page from seeing hover/clicks without putting
     * a window above the page - an overlay window, even an invisible layered
     * child, makes the page stop repainting on resize. */
    if (v && v->inputCapture && !v->destroying) {
        if (viewCapturedInput(v, (unsigned)msg, GET_X_LPARAM(lp), GET_Y_LPARAM(lp)))
            return msg == WM_SETCURSOR ? TRUE : 0;

        if (msg == WM_SETCURSOR) {
            SetCursor(LoadCursorW(NULL, IDC_CROSS));
            return TRUE;
        }
    }

    /* Framebuffer mode: the host window is the page's window. Paint the last
     * frame the engine handed over, and translate input into mbFire* events -
     * there is no engine window to receive Win32 messages. */
    if (v && !v->destroying) {
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;

            BeginPaint(hwnd, &ps);
            viewFramebufferPaint(v, ps.hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK:
            /* Fire into the engine, then let the message continue: the handlers
             * below still do focus (mbSetFocus) and the shell's own context
             * menu on WM_RBUTTONUP. */
            viewFireMouse(v, (unsigned)msg, wp, lp);
            break;

        case WM_MOUSEWHEEL: {
            POINT point;

            point.x = GET_X_LPARAM(lp);
            point.y = GET_Y_LPARAM(lp);
            ScreenToClient(hwnd, &point);

            if (v->wv)
                mbFireMouseWheelEvent(v->wv, point.x, point.y,
                                      GET_WHEEL_DELTA_WPARAM(wp),
                                      viewMouseFlags(LOWORD(wp), viewCurrentMods()));
            return 0;
        }

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (v->wv) {
                mbFireKeyDownEvent(v->wv, (unsigned)wp, 0,
                                   msg == WM_SYSKEYDOWN);
                return 0;
            }
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (v->wv) {
                mbFireKeyUpEvent(v->wv, (unsigned)wp, 0, msg == WM_SYSKEYUP);
                return 0;
            }
            break;

        case WM_CHAR:
        case WM_SYSCHAR:
            if (v->wv) {
                mbFireKeyPressEvent(v->wv, (unsigned)wp, 0, msg == WM_SYSCHAR);
                return 0;
            }
            break;

        /* IME, cursor queries and anything else that has no mbFire* shortcut:
         * the engine's own translation still knows how to read them. */
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
        case WM_IME_ENDCOMPOSITION:
        case WM_IME_SETCONTEXT:
        case WM_IME_NOTIFY:
        case WM_IME_CHAR:
            if (v->wv) {
                LRESULT result = 0;

                mbFireWindowsMessage(v->wv, hwnd, msg, wp, lp, &result);
            }
            break;

        default:
            break;
        }
    }

    switch (msg) {
    case MBV_FOCUS_MSG:
        if (v && v->wv && !v->destroying) {
            if (wp) {
                mbSetFocus(v->wv);
                v->engineFocused = 1;
            } else if (v->engineFocused) {
                /* Only tell the engine about a focus it actually received: a
                 * kill on a view that never had it can block inside the engine
                 * (issues/ui-edit-focus-deadlock.md). */
                mbKillFocus(v->wv);
                v->engineFocused = 0;
            }
        }
        return 0;

    /* The page covers the whole content area (including the window's resize
     * border). Report the border strip as HTTRANSPARENT so the hit test falls
     * through to the parent window, whose WM_NCHITTEST turns it into
     * HTLEFT/HTBOTTOM/... and starts the resize. Rendering keeps every pixel. */
    case WM_NCHITTEST:
        if (v && v->resizeEdge > 0 && v->parent) {
            POINT point = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT shell;

            if (GetWindowRect(v->parent, &shell)) {
                int x = point.x - shell.left;
                int y = point.y - shell.top;
                int w = shell.right - shell.left;
                int h = shell.bottom - shell.top;

                if (x < v->resizeEdge || x >= w - v->resizeEdge ||
                    y >= h - v->resizeEdge)
                    return HTTRANSPARENT;
            }
        }
        break;

    /* Same strip: show the resize cursor. The engine would otherwise keep its
     * page cursor (arrow/text) over an area that resizes the window. */
    case WM_SETCURSOR:
        if (v && v->resizeEdge > 0 && v->parent) {
            POINT point;
            RECT shell;

            if (GetCursorPos(&point) && GetWindowRect(v->parent, &shell)) {
                int x = point.x - shell.left;
                int y = point.y - shell.top;
                int w = shell.right - shell.left;
                int h = shell.bottom - shell.top;
                int left = x < v->resizeEdge;
                int right = x >= w - v->resizeEdge;
                int bottom = y >= h - v->resizeEdge;

                if (left || right || bottom) {
                    LPCWSTR id = bottom
                                     ? (left ? IDC_SIZENESW
                                             : right ? IDC_SIZENWSE : IDC_SIZENS)
                                     : IDC_SIZEWE;

                    SetCursor(LoadCursorW(NULL, id));
                    return TRUE;
                }
            }
        }
        break;

    /* Resize latency probe: the first paint after set_rect() logs how long the
     * control needed to paint the requested size. The original proc still does
     * the painting. */
    case WM_PAINT:
        if (v && v->paintPending) {
            RECT client;
            unsigned long long ms = GetTickCount64() - v->paintTick;

            GetClientRect(hwnd, &client);
            v->paintPending = 0;
            v->paintedW = client.right;
            v->paintedH = client.bottom;

            agbLog(AGB_LOG_SHELL,
                   "resize: painted %ldx%ld after %llu ms (asked %dx%d pid=%lu)",
                   (long)client.right, (long)client.bottom, ms, v->paintW,
                   v->paintH, (unsigned long)GetCurrentProcessId());
        }
        break;

    /* The engine swallows right-clicks when its own menu is disabled: no
     * WM_CONTEXTMENU ever reaches the host (verified on real input). The
     * control window itself still receives every WM_RBUTTONUP, and this
     * subclass is already in that message path - so the shell opens its own
     * menu from here. */
    case WM_RBUTTONUP:
        if (!v || v->destroying || v->ctxOpen)
            break;

        viewMaybeContextMenu(v, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;

    case WM_CONTEXTMENU: {
        POINT pt;

        if (!v || v->destroying)
            break;

        pt.x = GET_X_LPARAM(lp);
        pt.y = GET_Y_LPARAM(lp);
        if (pt.x == -1 && pt.y == -1)
            GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);

        /* Handle it outside miniblink's dispatch: the shell menu runs a modal
         * loop. */
        PostMessageW(hwnd, MBV_CTX_MESSAGE, (WPARAM)pt.x, (LPARAM)pt.y);
        return 0;
    }

    case MBV_CTX_MESSAGE:
        if (v && !v->destroying && !v->ctxOpen) {
            v->ctxTick = GetTickCount();
            showContextMenu(v, (int)(short)LOWORD(wp), (int)(short)LOWORD(lp));
        }
        return 0;

    case MBV_CB_MESSAGE: {
        MbEvent* e = (MbEvent*)lp;

        if (v && (!v->destroying || (e && e->type == MBV_EV_FINALIZE)))
            deliverEvent(v, e);
        else if (e && e->type == MBV_EV_FETCH && e->ptr) {
            /* The control went away while the job was finishing: nothing to
             * report to, just release the accumulated body. */
            mbvFetchRelease((MvFetch*)e->ptr);
            e->ptr = NULL;
        }
        if (e) {
            free(e->a);
            free(e->b);
            free(e->bin);
            free(e->ptr);
            e->ptr = NULL;
            free(e);
        }
        return 0;
    }

    case MBV_DL_MESSAGE: {
        int state = (int)wp;
        MbDownload* d = (MbDownload*)lp;

        if (v && !v->destroying)
            deliverDownload(v, state, d);
        return 0;
    }

    /* A click into the page must put the keyboard there.  The control is a
     * child window with its own HWND, so clicking it focuses the *window* -
     * miniblink only routes keys into the page after mbSetFocus, which used to
     * happen on tab switches and navigations only: click the page after using
     * the address bar and typing went nowhere. */
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
        if (v && !v->destroying)
            mbSetFocus(v->wv);
        break;
    /* No mbSetFocus on WM_RBUTTONDOWN: miniblink drives its own context-menu
     * state from that message, and re-focusing in the middle of it suppressed
     * the WM_CONTEXTMENU the shell listens for. */

    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (v && !v->destroying && v->cb.on_focus)
            v->cb.on_focus((AgaveWebView*)v, msg == WM_SETFOCUS ? 1 : 0, v->user);
        break;

    case WM_NCDESTROY:
        break;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------------- */
/* public API                                                               */
/* ------------------------------------------------------------------------- */

static void viewApplyProfile(MbView* v)
{
    wchar_t wide[MAX_PATH];

    if (!v->profileDir[0])
        return;

    wideFromUtf8(v->profileDir, wide, MAX_PATH);
    mbSetCookieJarPath(v->wv, wide);

    _snwprintf(wide, MAX_PATH, L"%hs\\LocalStorage", v->profileDir);
    wide[MAX_PATH - 1] = 0;
    mbSetLocalStorageFullPath(v->wv, wide);
}

static void viewInit(MbView* v)
{
    v->refs = 1;
    v->zoom = 100;
    v->visible = 1;
    v->uiThread = GetCurrentThreadId();

    copyStr(v->profileDir, sizeof(v->profileDir), g_profileDir);

    if (!v->downloadDir[0]) {
        _snprintf(v->downloadDir, sizeof(v->downloadDir) - 1, "%s\\downloads",
                  v->profileDir[0] ? v->profileDir : ".");
        v->downloadDir[sizeof(v->downloadDir) - 1] = 0;
        CreateDirectoryA(v->downloadDir, NULL);
    }
}

static AgaveWebView* viewCreate(void* parent, int x, int y, int width, int height,
                                const AgaveWebViewCallback* callbacks, void* user)
{
    MbView* v;

    ensureMbInit();

    if (width < 1)  width = 1;
    if (height < 1) height = 1;

    v = (MbView*)calloc(1, sizeof(*v));
    if (!v)
        return NULL;

    if (callbacks)
        v->cb = *callbacks;
    v->user = user;
    v->parent = (HWND)parent;
    viewInit(v);

    trace("create begin parent=%p rect=%d,%d %dx%d", (void*)v->parent, x, y, width, height);

    /* miniblink's control window shows the desktop through until its first
     * frame.  An opaque sibling underneath keeps a slow/never-loading page
     * from looking like a hole in the window. */
    registerBackdropClass();
    v->backdrop = CreateWindowExW(0, L"MiniShellViewBackdrop", L"",
                                  WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                  x, y, width, height, v->parent, NULL,
                                  GetModuleHandleW(NULL), NULL);

    /* The control paints nothing until its first frame, and the shell's own
     * surface is clipped around it (WS_CLIPCHILDREN) - so an untouched page
     * would be a hole straight through to the desktop.  Let the engine own the
     * placeholder: mbViewSettings.bgColor is what the view shows before any
     * document pixels exist, and it is also the page canvas afterwards. */

    /* No engine window: the host window owns the pixels, the engine renders
     * into its internal surface and the paint callback copies the frames into
     * our DIB (docs/arch-mb-offscreen.md). */
    viewUseFramebuffer();

    v->wv = mbCreateWebView();

    if (v->wv) {
        registerHostViewClass();
        v->hwnd = CreateWindowExW(0, L"MiniShellViewHost", L"",
                                  WS_CHILD | WS_CLIPSIBLINGS | WS_VISIBLE,
                                  x, y, width, height, v->parent, NULL,
                                  GetModuleHandleW(NULL), NULL);
    }

    if (!v->wv || !v->hwnd) {
        agbLog(AGB_LOG_SHELL, "view create failed (engine=%d hwnd=%d): %lu",
               v->wv ? 1 : 0, v->hwnd ? 1 : 0,
               (unsigned long)GetLastError());
        if (v->wv)
            mbDestroyWebView(v->wv);
        if (v->backdrop)
            DestroyWindow(v->backdrop);
        free(v);
        return NULL;
    }

    v->rect.left = x;
    v->rect.top = y;
    v->rect.right = x + width;
    v->rect.bottom = y + height;

    /* The host paints; the engine must not blit anything itself. */
    mbSetAutoDrawToHwnd(v->wv, FALSE);
    viewFramebufferResize(v, width, height);
    mbOnPaintUpdated(v->wv, mbvOnPaintUpdated, v);

    /* Initial layout: without one size change the first document lays out at
     * the DIB width while drawing at the display scale
     * (docs/arch-mb-offscreen.md §6). This call is the documented workaround. */
    mbSetZoomFactor(v->wv, 1.0f);
    mbResize(v->wv, width, height);

    trace("create: view wv=%p hwnd=%p (framebuffer)", (void*)v->wv,
          (void*)v->hwnd);

    /* Explicit: the hole in the shell's surface must be filled by the engine,
     * not composited away. */
    mbSetTransparent(v->wv, FALSE);
    if (v->backdrop)
        SetWindowPos(v->hwnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    v->rect.left = x;
    v->rect.top = y;
    v->rect.right = x + width;
    v->rect.bottom = y + height;

    SetPropW(v->hwnd, L"mbshell_view", (HANDLE)v);

    mbOnTitleChanged(v->wv, mbvOnTitle, v);
    mbOnURLChanged(v->wv, mbvOnUrl, v);
    mbOnLoadingFinish(v->wv, mbvOnLoadingFinish, v);
    mbOnLoadUrlFail(v->wv, mbvOnLoadUrlFail, v);
    mbOnDocumentReady(v->wv, mbvOnDocumentReady, v);
    mbOnNavigation(v->wv, mbvOnNavigation, v);
    mbOnMouseOverUrlChanged(v->wv, mbvOnStatus, v);
    mbOnNetGetFavicon(v->wv, mbvOnFavicon, v);
    mbOnConsole(v->wv, mbvOnConsole, v);
    mbOnAlertBox(v->wv, mbvOnAlert, v);
    mbOnConfirmBox(v->wv, mbvOnConfirm, v);
    mbOnPromptBox(v->wv, mbvOnPrompt, v);
    mbOnCreateView(v->wv, mbvOnCreateView, v);
    mbOnDestroy(v->wv, mbvOnDestroy, v);
    mbOnDownload(v->wv, mbvOnDownload, v);
    mbOnDownloadInBlinkThread(v->wv, mbvOnDownloadBlink, v);
    mbOnJsQuery(v->wv, mbvOnJsQuery, v);

    mbSetContextMenuEnabled(v->wv, FALSE);
    mbSetNavigationToNewWindowEnable(v->wv, TRUE);
    mbSetCspCheckEnable(v->wv, TRUE);
    mbSetCookieEnabled(v->wv, TRUE);

    /* Before the first navigation: without it, a machine whose only route out
     * is the Windows proxy never gets a response (and never an error). */
    ensureSystemProxy();
    if (g_systemProxySet) {
        mbSetProxy(v->wv, &g_systemProxy);
        trace("create: proxy %s:%u type=%d", g_systemProxy.hostname,
              (unsigned)g_systemProxy.port, (int)g_systemProxy.type);
    }

    viewApplyProfile(v);

    mbShowWindow(v->wv, 1);
    v->visible = 1;

    agbLog(AGB_LOG_SHELL, "mbv: create view=%p hwnd=%p", (void*)v, (void*)v->hwnd);
    trace("create done visible=%d", v->visible);
    return (AgaveWebView*)v;
}

AgaveWebView* mbv_create(void* parent, int x, int y, int width, int height,
                         const AgaveWebViewCallback* callbacks, void* user)
{
    return viewCreate(parent, x, y, width, height, callbacks, user);
}

AgaveWebView* mbv_create_popup(AgaveWebView* from, const char* url)
{
    MbView* src = (MbView*)from;
    MbView* v;

    if (!src)
        return NULL;

    v = (MbView*)mbv_create(src->parent, 0, 0,
                                      src->rect.right - src->rect.left,
                                      src->rect.bottom - src->rect.top,
                                      &src->cb, src->user);
    if (!v)
        return NULL;

    copyStr(v->downloadDir, sizeof(v->downloadDir), src->downloadDir);
    copyStr(v->profileDir, sizeof(v->profileDir), src->profileDir);
    if (url)
        mbv_navigate((AgaveWebView*)v, url);
    return (AgaveWebView*)v;
}

/* Engine teardown for a view the engine is done with. Runs on the UI thread. */
static void viewFinishDestroy(MbView* v)
{
    if (!v)
        return;

    if (v && v->hwnd) {
        RemovePropW(v->hwnd, L"mbshell_view");
    }

    viewFramebufferFree(v);

    if (v->wv) {
        mbStopLoading(v->wv);
        mbDestroyWebView(v->wv);
        v->wv = NULL;
        v->hwnd = NULL;
    }

    if (v->backdrop) {
        DestroyWindow(v->backdrop);
        v->backdrop = NULL;
    }

    viewRelease(v);
}

void mbv_destroy(AgaveWebView* view)
{
    MbView* v = (MbView*)view;

    if (!v || v->destroyPending)
        return;

    viewMarkDestroyed(v);

    /* Destroying a control while a request is still in flight is not safe in
     * this engine: the network completion is dispatched later into a webview
     * that no longer exists and faults inside mb132 (0x5e666f, reading [0xF0]) -
     * reproduced whenever the nav guard rebuilt a view for a page that never
     * committed and the request then failed. Hide the control instead and let
     * the terminal callback finalize it once the engine is done: loading-finish
     * for a committed load, loadUrlFail for one that never produced a document
     * (mbStopLoading and mbNetCancelRequest do not make an early destroy safe). */
    if (v->wv && v->loading) {
        v->destroyPending = 1;
        mbStopLoading(v->wv);
        mbShowWindow(v->wv, FALSE);
        if (v->backdrop)
            ShowWindow(v->backdrop, SW_HIDE);
        return;
    }

    viewFinishDestroy(v);
}

void mbv_set_user(AgaveWebView* view, void* user)
{
    MbView* v = (MbView*)view;
    if (v)
        v->user = user;
}

void mbv_set_rect(AgaveWebView* view, int x, int y, int width, int height)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    int oldW;
    int oldH;

    if (!v || !v->hwnd)
        return;
    if (width < 1)  width = 1;
    if (height < 1) height = 1;

    oldW = v->rect.right - v->rect.left;
    oldH = v->rect.bottom - v->rect.top;

    if (width != oldW || height != oldH) {
        /* Timed by the next WM_PAINT (see mbvViewProc). */
        v->paintPending = 1;
        v->paintW = width;
        v->paintH = height;
        v->paintTick = GetTickCount64();
        agbLog(AGB_LOG_SHELL, "resize: request %dx%d (was %dx%d pid=%lu)", width,
               height, oldW, oldH, (unsigned long)GetCurrentProcessId());
    }

    v->rect.left = x;
    v->rect.top = y;
    v->rect.right = x + width;
    v->rect.bottom = y + height;

    if (v->backdrop)
        SetWindowPos(v->backdrop, NULL, x, y, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE);

    viewFramebufferResize(v, width, height);

    /* mbResize handles miniblink's internal size; MoveWindow places the host
     * window. In framebuffer mode mbResize is what resizes the frame buffer. */
    SetWindowPos(v->hwnd, NULL, x, y, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    mbResize(v->wv, width, height);
}

void* mbv_hwnd(AgaveWebView* view)
{
    return view ? ((MbView*)view)->hwnd : NULL;
}

/* minishell://settings: a static page whose controls talk to the shell over the
 * generic host route ("host:get/set/action:<id>:..."), answered through
 * window.onAgaveMessage. The palette follows prefers-color-scheme until the
 * shell sends its own theme choice. */
/* The default internal pages live in the shell now (shell_pages.c, served by
 * host->res()). The adapter only asks for the blob and renders it: how an
 * internal page looks, and whether a backend shows one at all, is the view's
 * decision - see docs/design-shell-host-api.md. */
static void loadInternalPage(MbView* v, const char* url, const char* blobUrl)
{
    char* html = NULL;
    int len = 0;

    if (v && v->host && v->host->res) {
        len = v->host->res(v->host->user, blobUrl, NULL, 0);

        if (len > 0) {
            html = (char*)malloc((size_t)len + 1);

            if (html) {
                int got = v->host->res(v->host->user, blobUrl, html, len);

                if (got > 0) {
                    html[got] = 0;
                } else {
                    free(html);
                    html = NULL;
                }
            }
        }
    }

    if (!html) {
        const char* note =
            "<!DOCTYPE html><html><body style=\"font:14px system-ui;padding:24px\">"
            "This internal page is not available in this backend.</body></html>";

        mbLoadHtmlWithBaseUrl(v->wv, note, url);
    } else {
        mbLoadHtmlWithBaseUrl(v->wv, html, url);
        free(html);
    }

    postEvent(v, MBV_EV_PROGRESS, NULL, NULL, 100, 1);
}

static void loadSettingsPage(MbView* v)
{
    loadInternalPage(v, "minishell://settings", "minishell://settings.html");
}

static void loadNewTabPage(MbView* v)
{
    loadInternalPage(v, "minishell://newtab", "minishell://newtab.html");
}

static void loadDownloadsPage(MbView* v)
{
    loadInternalPage(v, "minishell://downloads", "minishell://downloads.html");
}

static void markLoading(MbView* v, int percent)
{
    if (!v || v->destroying)
        return;
    v->loading = 1;
    v->progress = percent;
    if (v->cb.on_progress)
        v->cb.on_progress((AgaveWebView*)v, percent, 0, v->user);
}

void mbv_navigate(AgaveWebView* view, const char* url)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || v->destroying || !url)
        return;

    copyStr(v->url, sizeof(v->url), url);
    markLoading(v, 5);
    trace("navigate url=%s", url);

    if (!_strnicmp(url, "minishell://newtab", 18)) {
        loadNewTabPage(v);
        return;
    }

    if (!_strnicmp(url, "minishell://downloads", 21)) {
        loadDownloadsPage(v);
        return;
    }

    if (!_strnicmp(url, "minishell://settings", 20)) {
        loadSettingsPage(v);
        return;
    }

    if (!_strnicmp(url, "minishell://", 12)) {
        mbLoadHtmlWithBaseUrl(v->wv,
            "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
            "<title>Not found</title></head><body style=\"font:14px 'Segoe UI',sans-serif;"
            "padding:32px\"><h1>Page not found</h1><p>This internal page does not exist "
            "in the miniblink backend.</p></body></html>", "about:blank");
        postEvent(v, MBV_EV_PROGRESS, NULL, NULL, 100, 1);
        return;
    }

    mbLoadURL(v->wv, url);
    trace("navigate: mbLoadURL queued url=%s", url);
}

void mbv_load_html(AgaveWebView* view, const char* html, const char* base_url)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (!v || v->destroying || !html)
        return;
    /* load_html does not always deliver loadingFinish (it may commit before
     * the URL callback posts), so close the progress state explicitly. */
    mbLoadHtmlWithBaseUrl(v->wv, html, base_url ? base_url : "about:blank");
    v->committed = 1;   /* it is a document even when no URL callback arrives */
    postEvent(v, MBV_EV_PROGRESS, NULL, NULL, 100, 1);
}

void mbv_back(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (v && !v->destroying) {
        markLoading(v, 5);
        mbGoBack(v->wv);
    }
}

void mbv_forward(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (v && !v->destroying) {
        markLoading(v, 5);
        mbGoForward(v->wv);
    }
}

/* Reload policy: internal pages are synthetic documents (the HTML comes from
 * loadDownloadsPage/loadSettingsPage, no engine document URL exists to reload),
 * so "reload" regenerates them - the settings page then re-asks the shell for
 * its values, which is exactly what a refresh should do. */
static int reloadInternalPage(MbView* v)
{
    if (!_strnicmp(v->url, "minishell://newtab", 18)) {
        loadNewTabPage(v);
        return 1;
    }

    if (!_strnicmp(v->url, "minishell://settings", 20)) {
        loadSettingsPage(v);
        return 1;
    }

    if (!_strnicmp(v->url, "minishell://downloads", 21)) {
        loadDownloadsPage(v);
        return 1;
    }

    return 0;
}

void mbv_reload(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (v && !v->destroying) {
        trace("reload (engine url=%s loading=%d progress=%d committed=%d)",
              v->url, v->loading, v->progress, v->committed);

        if (reloadInternalPage(v))
            return;

        /* mbReload() reloads the *committed* document.  Called while the first
         * navigation is still in flight it drops that load and starts nothing:
         * the view stays blank at 5% forever (no URL callback, no
         * loadingFinish).  Restart the navigation instead. */
        if (!v->committed) {
            char target[sizeof(v->url)];

            copyStr(target, sizeof(target), v->url);
            trace("reload: no document yet, restarting navigation url=%s", target);
            if (target[0])
                mbv_navigate((AgaveWebView*)v, target);
            return;
        }

        markLoading(v, 5);
        mbReload(v->wv);
        trace("reload: mbReload returned");
    }
}

/* Ctrl+F5. miniblink has no "reload ignoring cache" call; the only lever is the
 * cache switches, so both caches are turned off for the duration of this one
 * load and restored by mbvOnLoadingFinish(). */
void mbv_reload_hard(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || v->destroying)
        return;

    trace("reload hard url=%s committed=%d", v->url, v->committed);

    if (reloadInternalPage(v))
        return;

    v->restoreCache = 1;
    mbSetMemoryCacheEnable(v->wv, FALSE);
    mbSetDiskCacheEnabled(v->wv, FALSE);

    if (!v->committed) {
        char target[sizeof(v->url)];

        copyStr(target, sizeof(target), v->url);
        if (target[0])
            mbv_navigate((AgaveWebView*)v, target);
        return;
    }

    markLoading(v, 5);
    mbReload(v->wv);
}

void mbv_stop(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (v && !v->destroying) {
        trace("stop");
        mbStopLoading(v->wv);
    }
}

void mbv_interrupt(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    (void)view;
}

int mbv_busy(AgaveWebView* view, int minMs)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    (void)view;
    (void)minMs;
    return 0;
}

/* 1 once a document exists (document-ready). Scripts and messages must wait for
 * this: queueing mbRunJs for a view that is still navigating puts a job on a
 * frame the engine is about to replace, which faults inside mb132. */
int mbv_has_document(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;

    return v && !v->destroying && v->docReady;
}

int mbv_eval(AgaveWebView* view, const char* script)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    mbWebFrameHandle frame;

    if (!v || !script)
        return AGW_CMD_ERR_BAD_ARGS;
    if (v->destroying)
        return AGW_CMD_ERR_NO_VIEW;

    frame = mbWebFrameGetMainFrame(v->wv);
    mbRunJs(v->wv, frame, script, FALSE, NULL, NULL, NULL);
    return AGW_CMD_OK;
}

int mbv_editor_command(AgaveWebView* view, const char* command)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;

    if (!v || !command)
        return 0;

    if (!_stricmp(command, "Copy"))          mbEditorCopy(v->wv);
    else if (!_stricmp(command, "Cut"))      mbEditorCut(v->wv);
    else if (!_stricmp(command, "Paste"))    mbEditorPaste(v->wv);
    else if (!_stricmp(command, "SelectAll")) mbEditorSelectAll(v->wv);
    else if (!_stricmp(command, "Unselect")) mbEditorUnSelect(v->wv);
    else if (!_stricmp(command, "Delete"))   mbEditorDelete(v->wv);
    else if (!_stricmp(command, "Undo"))     mbEditorUndo(v->wv);
    else if (!_stricmp(command, "Redo"))     mbEditorRedo(v->wv);
    else return 0;
    return 1;
}

/* Page zoom is a CSS zoom on the root element, not the engine's zoom knob.
 *
 * Measured with a 40 CSS px marker on a 125% display (window 1100x800):
 *   no call                -> dpr 1.25, marker 50 px, right edge intact
 *   mbSetZoomFactor(1.0)   -> dpr 1.0,  marker 40 px (display scale dropped)
 *   mbSetZoomFactor(1.25)  -> dpr 1.25, marker 62 px (1.5625 painted!)
 *   html { zoom: 1.25 }    -> dpr 1.25, marker 62 px, right edge intact
 * mbSetZoomFactor applies its factor twice to painting (layout uses f, the
 * surface uses f*f), so every value but 100% either shrinks the page or draws it
 * larger than the window and cuts off the right/bottom. A CSS zoom scales the
 * page once, leaves window.devicePixelRatio alone (the display scale stays the
 * engine's) and keeps the page filling the window, which is what the user sees
 * as "the page got bigger/smaller". */
static void viewApplyEngineScale(MbView* v)
{
    char script[128];
    mbWebFrameHandle frame;
    int zoom;

    if (!v || v->destroying || !v->wv)
        return;

    /* Before the first navigation there is no document and no frame: the
     * document-ready handler applies the zoom once there is one. */
    frame = mbWebFrameGetMainFrame(v->wv);
    if (!frame)
        return;

    zoom = v->zoom > 0 ? v->zoom : 100;

    if (zoom == 100)
        _snprintf(script, sizeof(script),
                  "try{document.documentElement.style.zoom='';}catch(e){}");
    else
        _snprintf(script, sizeof(script),
                  "try{document.documentElement.style.zoom='%d%%';}catch(e){}", zoom);

    mbRunJs(v->wv, frame, script, FALSE, NULL, NULL, NULL);
}


void mbv_set_resize_edge(AgaveWebView* view, int pixels)
{
    MbView* v = (MbView*)view;

    if (!v)
        return;

    v->resizeEdge = pixels > 0 ? pixels : 0;
}

void mbv_set_zoom(AgaveWebView* view, int percent)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || percent <= 0)
        return;

    if (percent != v->zoom)
        agbLog(AGB_LOG_NAV, "page zoom %d%% -> %d%%", v->zoom, percent);

    v->zoom = percent;

    /* Only a document that exists can take the style; before the first
     * document-ready (createTabIn applies the zoom before navigating) the
     * document-ready handler will apply it. */
    if (v->docReady)
        viewApplyEngineScale(v);
}

int mbv_zoom(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    return view ? ((MbView*)view)->zoom : 100;
}

void mbv_set_device_scale(AgaveWebView* view, int percent)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (!v || percent <= 0)
        return;
    /* Display scale the shell reports (settings page, logs). Page zoom is a CSS
     * zoom and does not depend on it; re-applying is harmless but pointless, so
     * only the recorded value changes here. */
    v->deviceScale = percent;
}

int mbv_device_scale(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    return view ? ((MbView*)view)->deviceScale : 100;
}

void mbv_set_visible(AgaveWebView* view, int visible)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || v->destroying)
        return;
    v->visible = visible ? 1 : 0;
    mbShowWindow(v->wv, v->visible);
    if (v->backdrop)
        ShowWindow(v->backdrop, v->visible ? SW_SHOWNA : SW_HIDE);
}

void mbv_request_frame(AgaveWebView* view)
{
    MbView* v = (MbView*)view;

    if (!v || !v->wv || v->destroying)
        return;

    /* Framebuffer views only paint when the engine relayouts; nudge it with a
     * real resize so a warm tab switch does not sit until the timeout. */
    if (!v->fbPainted && v->fbW > 0 && v->fbH > 0)
        mbResize(v->wv, v->fbW, v->fbH);
}

int mbv_has_frame(AgaveWebView* view)
{
    MbView* v = (MbView*)view;

    if (!v)
        return 0;


    /* The first paint after the last resize is the real signal. */
    return v->fbPainted;
}

const char* mbv_url(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return "";

    return view ? ((MbView*)view)->url : "";
}

const char* mbv_title(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return "";

    return view ? ((MbView*)view)->title : "";
}

int mbv_paint_to(AgaveWebView* view, void* hdc, int width, int height)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    mbRect rc;
    HDC src;

    if (!v || !hdc || !v->wv || v->destroying)
        return 0;

    /* Window-mode views keep their backing store in a DC, which is valid even
     * when the window is hidden - exactly what the headless probe needs.
     * PrintWindow on a hidden miniblink control just returns black. */
    src = mbGetLockedViewDC(v->wv);
    if (!src)
        return 0;

    memset(&rc, 0, sizeof(rc));

    /* Copy the client rect 1:1: the mirror buffer is the size of the control, so
     * the capture shows exactly what the window shows. */
    {
        RECT client;

        if (v->hwnd && GetClientRect(v->hwnd, &client) &&
            client.right > 0 && client.bottom > 0) {
            rc.w = (int)(client.right - client.left);
            rc.h = (int)(client.bottom - client.top);
        }
    }

    if (rc.w <= 0 || rc.h <= 0)
        mbGetSize(v->wv, &rc);

    if (rc.w <= 0 || rc.h <= 0) {
        rc.w = (int)(v->rect.right - v->rect.left);
        rc.h = (int)(v->rect.bottom - v->rect.top);
    }

    if (rc.w > 0 && rc.h > 0) {
        SetStretchBltMode((HDC)hdc, HALFTONE);
        SetBrushOrgEx((HDC)hdc, 0, 0, NULL);
        StretchBlt((HDC)hdc, 0, 0, width, height, src, 0, 0, rc.w, rc.h, SRCCOPY);
    }

    mbUnlockViewDC(v->wv);
    return 1;
}

/* Focus changes are posted to the host window instead of called in place: the
 * engine's set/kill focus can block on its own threads while a navigation or a
 * paint is in flight, which wedged the UI thread in the offscreen-address tests
 * (issues/ui-edit-focus-deadlock.md). Posting keeps the caller unblocked and
 * still lands before any later key message (the queue is FIFO). */
static void viewPostFocus(MbView* v, int focused)
{
    if (!v || !v->wv || !v->hwnd || v->destroying)
        return;

    PostMessageW(v->hwnd, MBV_FOCUS_MSG, focused ? 1 : 0, 0);
}

void mbv_set_focus(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (!v || v->destroying)
        return;

    if (v->hwnd && GetFocus() != v->hwnd)
        SetFocus(v->hwnd);

    viewPostFocus(v, 1);
}

void mbv_kill_focus(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (!v || v->destroying)
        return;

    if (v->hwnd && GetFocus() == v->hwnd)
        SetFocus(NULL);

    viewPostFocus(v, 0);
}

int mbv_context_command(AgaveWebView* view, int item_id)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || v->destroying || item_id == 0)
        return 0;

    /* The engine owns these: it targets the frame the menu was opened on and
     * keeps its own state (undo stack, clipboard, caret) consistent. */
    mbExecuteContextMenu(v->wv, item_id);
    agbLog(AGB_LOG_NAV, "context command item=0x%x -> engine", (unsigned)item_id);
    return 1;
}

void mbv_set_probe_modifiers(unsigned modifiers)
{
    (void)modifiers;
}

void mbv_set_input_capture(AgaveWebView* view, int enabled,
                                     AgaveWebViewInputFn fn, void* user)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;

    if (!v || v->destroying)
        return;

    v->inputFn = enabled ? fn : NULL;
    v->inputUser = enabled ? user : NULL;
    v->inputCapture = enabled ? 1 : 0;

    agbLog(AGB_LOG_NAV, "input capture %s", enabled ? "on" : "off");
}

int mbv_post_message(AgaveWebView* view, const char* message)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    char quoted[4096];
    char script[4300];

    /* No document yet: there is no window.onAgaveMessage to receive it, and
     * running it before the first navigation can queue a job on a dying frame. */
    if (!v || !message || v->destroying || !v->docReady)
        return 0;

    jsQuote(message, quoted, sizeof(quoted));
    _snprintf(script, sizeof(script) - 1,
              "window.onAgaveMessage && window.onAgaveMessage(%s);", quoted);
    script[sizeof(script) - 1] = 0;
    mbv_eval(view, script);
    return 1;
}

/* JS find: CSS Highlight API is not guaranteed across miniblink builds, so
 * matches are wrapped in <mark data-mb-find> and removed again on the next
 * query.  State lives on window.__mbFindState. */
static const char kFindJs[] =
    "(function(){"
    " var q=%s, fwd=%s, cs=%s;"
    " var st=window.__mbFindState;"
    " function clear(){"
    "  if(!st) return;"
    "  for(var i=0;i<st.marks.length;i++){var m=st.marks[i];"
    "   if(m&&m.parentNode){var p=m.parentNode;"
    "    while(m.firstChild)p.insertBefore(m.firstChild,m);"
    "    p.removeChild(m);p.normalize();}}"
    "  st.marks=[];st.index=-1;st.text='';"
    " }"
    " if(!st)st=window.__mbFindState={text:'',cs:-1,marks:[],index:-1};"
    " if(!q){clear();try{agavePostMessage('host:report:find|0/0');}catch(e){}return;}"
    " if(st.text!==q||st.cs!==cs){clear();st.text=q;st.cs=cs;}"
    /* Marks can disappear behind our back: a SPA replaces the subtree, the page
     * re-renders, an infinite list recycles nodes. A detached mark has no
     * position, so counting it (or scrolling to it) is wrong - drop those and
     * let the scan below re-create the real ones. */
    " if(st.marks.length){"
    "  var docEl=document.documentElement;"
    "  for(var d=st.marks.length-1;d>=0;d--)"
    "   if(!docEl.contains(st.marks[d]))st.marks.splice(d,1);"
    "  if(!st.marks.length)st.index=-1;"
    " }"
    " if(!st.marks.length){"
    "  var needle=cs?q:q.toLowerCase();"
    "  var walker=document.createTreeWalker(document.body||document.documentElement,NodeFilter.SHOW_TEXT,"
    "   {acceptNode:function(n){"
    "    if(!n.nodeValue||!n.nodeValue.length)return NodeFilter.FILTER_REJECT;"
    "    var p=n.parentNode;if(!p)return NodeFilter.FILTER_REJECT;"
    "    var t=p.nodeName?p.nodeName.toLowerCase():'';"
    "    if(t==='script'||t==='style'||t==='noscript'||t==='textarea'||t==='mark')return NodeFilter.FILTER_REJECT;"
    "    return NodeFilter.FILTER_ACCEPT;}});"
    "  var nodes=[],n;while((n=walker.nextNode()))nodes.push(n);"
    "  for(var k=0;k<nodes.length;k++){"
    "   var node=nodes[k],text=node.nodeValue,hay=cs?text:text.toLowerCase();"
    "   var from=0,at,pieces=[];"
    "   while((at=hay.indexOf(needle,from))>=0){"
    "    if(at>from)pieces.push(document.createTextNode(text.slice(from,at)));"
    "    var mark=document.createElement('mark');"
    "    mark.setAttribute('data-mb-find','1');"
    "    mark.style.backgroundColor='#ffd54a';mark.style.color='#000';"
    "    mark.textContent=text.slice(at,at+needle.length);"
    "    pieces.push(mark);st.marks.push(mark);from=at+needle.length;}"
    "   if(pieces.length){var frag=document.createDocumentFragment();"
    "    for(var j=0;j<pieces.length;j++)frag.appendChild(pieces[j]);"
    "    if(from<text.length)frag.appendChild(document.createTextNode(text.slice(from)));"
    "    node.parentNode.replaceChild(frag,node);}}"
    " }"
    " if(!st.marks.length){try{agavePostMessage('host:report:find|0/0');}catch(e){}return;}"
    " st.index=st.index<0?(fwd?0:st.marks.length-1):(st.index+(fwd?1:-1)+st.marks.length)%%st.marks.length;"
    " for(var i=0;i<st.marks.length;i++)st.marks[i].style.outline=(i===st.index)?'2px solid #e8a000':'none';"
    /* Bring the hit into view. scrollIntoView() is the answer for anything that
     * is laid out in the flow, but it silently does nothing when the match sits
     * in a fixed/sticky subtree (the page has nothing to scroll), so the window
     * is centred on the element's own offset as a fallback. */
    " var cur=st.marks[st.index];"
    " if(cur){"
    "  var before=window.scrollY||window.pageYOffset||0;"
    "  try{cur.scrollIntoView({block:'center',inline:'nearest'});}"
    "  catch(e){try{cur.scrollIntoView();}catch(e2){}}"
    "  var after=window.scrollY||window.pageYOffset||0;"
    "  if(after===before){"
    "   var rc=cur.getBoundingClientRect();"
    "   var vh=window.innerHeight||document.documentElement.clientHeight||0;"
    "   if(rc.top<0||rc.bottom>vh){"
    "    var y=before+rc.top-Math.max(0,(vh-rc.height)/2);"
    "    if(y<0)y=0;"
    "    window.scrollTo(0,y);"
    "   }"
    "  }"
    " }"
    " try{agavePostMessage('host:report:find|'+(st.index+1)+'/'+st.marks.length);}catch(e){}"
    "})();";

int mbv_search(AgaveWebView* view, const char* text, int forward, int case_sensitive)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    char quoted[2048];
    char script[sizeof(kFindJs) + 2300];

    if (!v || v->destroying)
        return 0;

    jsQuote(text ? text : "", quoted, sizeof(quoted));
    _snprintf(script, sizeof(script) - 1, kFindJs, quoted,
              forward ? "1" : "0", case_sensitive ? "1" : "0");
    script[sizeof(script) - 1] = 0;

    mbv_eval(view, script);
    return 1;
}

/* mbCanGoBackOrForward faults when called before the view has a page (it
 * dereferences an internal navigation controller), and the shell calls this
 * while laying out chrome.  mbOnURLChanged already hands us both flags, so
 * mirror those and never re-enter the engine from the UI path. */
int mbv_can_back(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    if (!v || v->destroying)
        return 0;
    return v->canBack;
}

int mbv_can_forward(AgaveWebView* view)
{
    if (!view || !((MbView*)view)->wv)
        return 0;

    MbView* v = (MbView*)view;
    if (!v || v->destroying)
        return 0;
    return v->canForward;
}

void mbv_set_user_agent(AgaveWebView* view, const char* user_agent)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (v && user_agent && user_agent[0])
        mbSetUserAgent(v->wv, user_agent);
}

void mbv_set_download_dir(AgaveWebView* view, const char* directory)
{
    if (!view || !((MbView*)view)->wv)
        return;

    MbView* v = (MbView*)view;
    if (!v || !directory || !directory[0])
        return;
    copyStr(v->downloadDir, sizeof(v->downloadDir), directory);
    CreateDirectoryA(v->downloadDir, NULL);
}

void mbv_cancel_download(AgaveWebView* view, int id)
{
    if (!view || !((MbView*)view)->wv)
        return;

    (void)view;
    (void)id;
}

void mbv_set_log(const char* path_or_null)
{
    agbLogSetFile(path_or_null);
}

void mbv_set_profile_dir(const char* utf8_dir)
{
    copyStr(g_profileDir, sizeof(g_profileDir), utf8_dir);
}

void mbv_shutdown(void)
{
    mbUninit();
    agbLogFlush();
}

/* The shell hands its services to the view. The engine does not need them yet
 * (internal pages and menus are still shell-driven), so this only remembers the
 * pointer: a future engine can use it without an ABI change. */
void mbv_set_host(AgaveWebView* view, const ShellHost* host)
{
    MbView* v = (MbView*)view;

    if (!v)
        return;

    v->host = host;
    agbLog(AGB_LOG_SHELL, "view host: %s (pid=%lu)", host ? "attached" : "detached",
           (unsigned long)GetCurrentProcessId());
}

/* ------------------------------------------------------------------------- */
/* forwarded input (single-window hosts, ABI 3)                              */
/* ------------------------------------------------------------------------- */

/* The same translation mbvViewProc does, but for a host that owns the only
 * window: coordinates are already page-local device pixels, modifiers arrive
 * with the event instead of being read from the keyboard state. */
int mbv_input_mouse(AgaveWebView* view, unsigned msg, int x, int y,
                    unsigned keys, unsigned mods, int wheel)
{
    MbView* v = (MbView*)view;

    if (!v || !v->wv || v->destroying)
        return 0;

    if (viewCapturedInput(v, msg, x, y))
        return 1;

    if (msg == WM_MOUSEWHEEL) {
        mbFireMouseWheelEvent(v->wv, x, y, wheel, viewMouseFlags(keys, mods));
        return 1;
    }

    mbFireMouseEvent(v->wv, msg, x, y, viewMouseFlags(keys, mods));

    /* The window procedure used to do these two after the engine call; a host
     * without a page window gets them here. */
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_MBUTTONDOWN)
        mbSetFocus(v->wv);

    if (msg == WM_RBUTTONUP)
        viewMaybeContextMenu(v, x, y);

    return 1;
}

void mbv_input_key(AgaveWebView* view, unsigned msg, unsigned vk, unsigned mods)
{
    MbView* v = (MbView*)view;
    int systemKey = (msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP || msg == WM_SYSCHAR);

    (void)mods;   /* the engine reads modifiers itself for key events */

    if (!v || !v->wv || v->destroying)
        return;

    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        mbFireKeyDownEvent(v->wv, vk, 0, systemKey);
        break;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        mbFireKeyUpEvent(v->wv, vk, 0, systemKey);
        break;

    case WM_CHAR:
    case WM_SYSCHAR:
        mbFireKeyPressEvent(v->wv, vk, 0, systemKey);
        break;

    default:
        break;
    }
}

/* IME cannot be reduced to a key: composition state lives in the window's IME
 * context, so the raw message goes to the engine (with the host window that
 * owns that context). */
int mbv_input_ime(AgaveWebView* view, void* owner, unsigned msg, unsigned wp, long lp)
{
    MbView* v = (MbView*)view;
    LRESULT result = 0;
    HWND hwnd;

    if (!v || !v->wv || v->destroying)
        return 0;

    hwnd = owner ? (HWND)owner : v->hwnd;

    if (!hwnd)
        return 0;

    return mbFireWindowsMessage(v->wv, hwnd, msg, (WPARAM)wp, (LPARAM)lp, &result) ? 1 : 0;
}


