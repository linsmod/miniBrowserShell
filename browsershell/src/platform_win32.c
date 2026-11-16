/*
 * platform_win32.c - window class, window creation, window procedure and the
 * paint back buffer. See platform_win32.h for the contract.
 *
 * Moved out of main.c in the platform-boundary task (docs/task-platform-boundary.md,
 * slice P2). The pixel output and the message order are unchanged: the paint
 * cache survives frames, only the damaged rectangle is rasterized, and the
 * shell paints its three layers into the same buffer.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agb_log.h"
#include "platform_win32.h"
#include "shell_ops.h"
#include "shot_png.h"
#include "ui_paint_gdiplus.h"

#define PLATFORM_CLASS_NAME "MiniShellWindow"

struct ShellPlatform {
    ShellPlatformOps ops;
    HWND             hwnd;

    /* Backing store, kept across paints: a status-bubble text change
     * invalidates the whole window and a load produces several per second, so
     * allocating a 1100x800 DIB (and its DC) per WM_PAINT was pure UI-thread
     * overhead. Recreated only when the client size changes. */
    HDC     paintDc;
    HBITMAP paintBitmap;
    HGDIOBJ paintOld;
    int     paintW;
    int     paintH;
};

/* Windows created by this layer. Anything else on the thread (the menu, dialog
 * and tab-search popups) keeps its own pointer in GWLP_USERDATA, so a lookup
 * must never interpret that as a ShellPlatform: it is matched by HWND here. */
#define PLATFORM_MAX_WINDOWS 32

static ShellPlatform* g_platforms[PLATFORM_MAX_WINDOWS];

static ShellPlatform* platformForWindow(HWND hwnd)
{
    int i;

    if (!hwnd)
        return NULL;

    for (i = 0; i < PLATFORM_MAX_WINDOWS; ++i) {
        if (g_platforms[i] && g_platforms[i]->hwnd == hwnd)
            return g_platforms[i];
    }

    return NULL;
}

static void platformRegistryAdd(ShellPlatform* p)
{
    int i;

    for (i = 0; i < PLATFORM_MAX_WINDOWS; ++i) {
        if (!g_platforms[i]) {
            g_platforms[i] = p;
            return;
        }
    }
}

static void platformRegistryRemove(ShellPlatform* p)
{
    int i;

    for (i = 0; i < PLATFORM_MAX_WINDOWS; ++i) {
        if (g_platforms[i] == p) {
            g_platforms[i] = NULL;
            return;
        }
    }
}

static void paintCacheFree(ShellPlatform* p)
{
    if (p->paintDc) {
        if (p->paintOld)
            SelectObject(p->paintDc, p->paintOld);
        DeleteDC(p->paintDc);
    }
    if (p->paintBitmap)
        DeleteObject(p->paintBitmap);

    p->paintDc = NULL;
    p->paintBitmap = NULL;
    p->paintOld = NULL;
    p->paintW = 0;
    p->paintH = 0;
}

static const UiTheme* platformTheme(ShellPlatform* p)
{
    return (p->ops.theme && p->ops.user) ? p->ops.theme(p->ops.user) : NULL;
}

static void platformMeasure(ShellPlatform* p, int* width, int* height)
{
    *width = 0;
    *height = 0;

    if (p->ops.measure && p->ops.user)
        p->ops.measure(p->ops.user, width, height);
}

/* The chrome layer: the only one that goes through the opaque painter, so this
 * is the one place that wraps the begin/end around the component paint call. */
static void paintChromeLayer(ShellPlatform* p, HDC dc, int width, int height,
                            const UiRect* clip)
{
    UiPainter* painter;
    const UiTheme* theme = platformTheme(p);

    if (!p->ops.paintChrome || !theme || !dc)
        return;

    painter = uiPaintBeginHdc(dc, theme, width, height);

    if (!painter)
        return;

    if (clip)
        uiPainterClipRect(painter, *clip);

    p->ops.paintChrome(p->ops.user, painter);
    uiPaintEnd(painter);
}

/* Whole frame into a caller-owned DC: the headless dumps paint into a DIB with
 * no damage rectangle, so every layer gets the full surface. */
static void paintFullFrame(ShellPlatform* p, HDC dc, int width, int height,
                          int withLayers)
{
    UiRect full;

    full = uiRectMake(0, 0, width, height);

    paintChromeLayer(p, dc, width, height, NULL);

    if (!withLayers)
        return;

    if (p->ops.paintPage)
        p->ops.paintPage(p->ops.user, dc, &full);

    if (p->ops.paintOverlays)
        p->ops.paintOverlays(p->ops.user, dc, &full);
}

static void platformPaintWindow(ShellPlatform* p)
{
    PAINTSTRUCT ps;
    RECT client;
    RECT update;
    HDC hdc;
    int fresh = 0;

    hdc = BeginPaint(p->hwnd, &ps);
    GetClientRect(p->hwnd, &client);

    if (client.right <= 0 || client.bottom <= 0) {
        EndPaint(p->hwnd, &ps);
        return;
    }

    if (p->paintW != client.right || p->paintH != client.bottom ||
        !p->paintDc) {
        paintCacheFree(p);

        p->paintDc = CreateCompatibleDC(hdc);
        p->paintBitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);

        if (p->paintDc && p->paintBitmap) {
            p->paintOld = SelectObject(p->paintDc, p->paintBitmap);
            p->paintW = client.right;
            p->paintH = client.bottom;
            fresh = 1;
        } else {
            paintCacheFree(p);
        }
    }

    /* Only the rectangle Windows marked dirty has to be re-rasterized - a
     * hover, a tab slide or a caret blink costs one small rect instead of the
     * whole scene. A freshly allocated DIB (first paint, resize) has undefined
     * content, so it always gets the full frame. */
    update = ps.rcPaint;

    if (fresh) {
        update.left = 0;
        update.top = 0;
        update.right = client.right;
        update.bottom = client.bottom;
    }

    if (update.left >= update.right || update.top >= update.bottom) {
        EndPaint(p->hwnd, &ps);
        return;
    }

    if (p->paintDc) {
        UiRect clip;
        int width;
        int height;

        clip.x = update.left;
        clip.y = update.top;
        clip.w = update.right - update.left;
        clip.h = update.bottom - update.top;

        platformMeasure(p, &width, &height);

        paintChromeLayer(p, p->paintDc, width, height, fresh ? NULL : &clip);

        /* The page, then everything that floats above it (B7 P2/P3). */
        if (p->ops.paintPage)
            p->ops.paintPage(p->ops.user, p->paintDc, &clip);
        if (p->ops.paintOverlays)
            p->ops.paintOverlays(p->ops.user, p->paintDc, &clip);

        BitBlt(hdc, clip.x, clip.y, clip.w, clip.h, p->paintDc, clip.x, clip.y,
               SRCCOPY);

        /* AGB_TEST_PAINT_STATS: prove the damage path actually engages (how many
         * paints were partial, and the total area vs. whole-frame repaint). */
        {
            static int stats = -1;
            static unsigned long paints;
            static unsigned long dirtyPx;
            static unsigned long fullPx;

            if (stats < 0)
                stats = getenv("AGB_TEST_PAINT_STATS") != NULL;

            if (stats) {
                ++paints;
                dirtyPx += (unsigned long)clip.w * (unsigned long)clip.h;
                fullPx += (unsigned long)client.right * (unsigned long)client.bottom;

                agbLog(AGB_LOG_SHELL,
                       "paint: %ldx%ld of %ldx%ld frames=%lu area=%lu/%lu (pid=%lu)",
                       (long)clip.w, (long)clip.h, (long)client.right,
                       (long)client.bottom, paints, dirtyPx, fullPx,
                       (unsigned long)GetCurrentProcessId());
            }
        }
    }

    EndPaint(p->hwnd, &ps);
}

/* Chrome-style frame: the client area covers the whole window, so the tab strip
 * is the title bar. WS_THICKFRAME | WS_CAPTION stay (shadow, snap, resize
 * semantics); the DWM frame is not extended into the client, so there is no
 * frame band that a maximized window could expose over the shell.
 * WM_NCCALCSIZE paints over the NC area. */
static LRESULT platformNcCalcSize(HWND hwnd, WPARAM wp, LPARAM lp)
{
    if (wp) {
        NCCALCSIZE_PARAMS* params = (NCCALCSIZE_PARAMS*)lp;

        if (IsZoomed(hwnd)) {
            HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            MONITORINFO info;

            memset(&info, 0, sizeof(info));
            info.cbSize = sizeof(info);

            if (monitor && GetMonitorInfoA(monitor, &info))
                params->rgrc[0] = info.rcWork;
        }
        /* Normal window: rgrc[0] already is the full window rectangle. */

        return 0;
    } else {
        /* Win32 sends the RECT form (wParam == FALSE) during creation and some
         * resizes; leaving it to DefWindowProc would put the native caption
         * back (the shell would show two title rows). */
        RECT* client = (RECT*)lp;
        RECT window;

        GetWindowRect(hwnd, &window);
        *client = window;
        return 0;
    }
}

/* Resize hit-test thickness for this window's DPI (WM_NCHITTEST only; the
 * client itself covers the full window, including the DWM 1px frame). */
int platformFrameBorder(HWND hwnd)
{
    unsigned dpi = shellOps()->dpi_for_window(NULL, hwnd);
    int frame = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);

    return MulDiv(frame, (int)dpi, 96);
}

static LRESULT platformNcHitTest(ShellPlatform* p, HWND hwnd, LPARAM lp)
{
    POINT screen = { (short)LOWORD(lp), (short)HIWORD(lp) };
    POINT client = screen;
    RECT window;
    int border;
    int x, y, w, h;

    GetWindowRect(hwnd, &window);
    border = platformFrameBorder(hwnd);
    x = screen.x - window.left;
    y = screen.y - window.top;
    w = window.right - window.left;
    h = window.bottom - window.top;

    if (!IsZoomed(hwnd)) {
        int left = x < border;
        int right = x >= w - border;
        int top = y < border;
        int bottom = y >= h - border;

        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bottom && left) return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
    }

    ScreenToClient(hwnd, &client);

    if (p->ops.hitTest && p->ops.user)
        return p->ops.hitTest(p->ops.user, client.x, client.y);

    return HTCLIENT;
}

void platformWindowApplyFrame(HWND hwnd)
{
    int extended = shellOps()->prepare_frame(NULL, hwnd);

    agbLog(AGB_LOG_SHELL, "window frame extended=%d", extended);
}

/* Chromium's maximized custom frame also clips the window region to the
 * monitor work area (ResetWindowRegion). Maximized window rects overscan the
 * work area by the invisible frame thickness; the region keeps the DWM frame
 * outside the visible surface. Restored windows have no region (the full window
 * rect is client). */
void platformWindowUpdateRegion(HWND hwnd)
{
    RECT window;
    HMONITOR monitor;
    MONITORINFO info;
    RECT work;
    HRGN region;

    if (!hwnd)
        return;

    if (!IsZoomed(hwnd) || !GetWindowRect(hwnd, &window)) {
        SetWindowRgn(hwnd, NULL, TRUE);
        return;
    }

    monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);

    if (!monitor || !GetMonitorInfoA(monitor, &info)) {
        SetWindowRgn(hwnd, NULL, TRUE);
        return;
    }

    work = info.rcWork;
    OffsetRect(&work, -window.left, -window.top);

    region = CreateRectRgnIndirect(&work);
    if (region)
        SetWindowRgn(hwnd, region, TRUE);   /* the window owns the region */
}

/* ------------------------------------------------------------------------- */
/* headless dumps                                                            */
/* ------------------------------------------------------------------------- */

void platformWindowDump(HWND hwnd, const char* path, int withLayers)
{
    ShellPlatform* p = platformForWindow(hwnd);
    BITMAPINFO info;
    HDC screen;
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ old;
    void* bits = NULL;
    int w;
    int h;
    int ok = 0;

    if (!p || !path || !path[0])
        return;

    platformMeasure(p, &w, &h);

    if (w <= 0 || h <= 0)
        return;

    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;          /* top-down: PNG row order */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    screen = GetDC(NULL);
    dc = CreateCompatibleDC(screen);
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    old = NULL;

    if (dc && bitmap && bits) {
        old = SelectObject(dc, bitmap);
        paintFullFrame(p, dc, w, h, withLayers);
        GdiFlush();
        ok = shotWritePng(path, (const unsigned char*)bits, w, h, w * 4) == 1;
    }

    if (old)
        SelectObject(dc, old);
    if (bitmap)
        DeleteObject(bitmap);
    if (dc)
        DeleteDC(dc);
    ReleaseDC(NULL, screen);

    agbLog(AGB_LOG_SHELL, withLayers ? "test: shell surface %dx%d -> %s (ok=%d pid=%lu)"
                                     : "test: chrome shot %dx%d -> %s (ok=%d pid=%lu)",
           w, h, path, ok, (unsigned long)GetCurrentProcessId());
}

/* ------------------------------------------------------------------------- */
/* window procedure                                                          */
/* ------------------------------------------------------------------------- */

static LRESULT CALLBACK platformProc(HWND hwnd, UINT message, WPARAM wParam,
                                     LPARAM lParam)
{
    ShellPlatform* p;
    LRESULT result = 0;

    if (message == WM_NCCREATE) {
        CREATESTRUCTA* create = (CREATESTRUCTA*)lParam;
        ShellPlatform* fresh = create ? (ShellPlatform*)create->lpCreateParams : NULL;

        if (fresh) {
            fresh->hwnd = hwnd;
            SetWindowLongPtrA(hwnd, GWLP_USERDATA, (LONG_PTR)fresh);
        }

        return DefWindowProcA(hwnd, message, wParam, lParam);
    }

    p = (ShellPlatform*)GetWindowLongPtrA(hwnd, GWLP_USERDATA);

    if (!p)
        return DefWindowProcA(hwnd, message, wParam, lParam);

    switch (message) {
    case WM_NCCALCSIZE:
        return platformNcCalcSize(hwnd, wParam, lParam);

    case WM_NCACTIVATE:
        /* No native caption to repaint; the chrome is the caption. */
        return TRUE;

    case WM_NCHITTEST:
        return platformNcHitTest(p, hwnd, lParam);

    case WM_GETMINMAXINFO: {
        MINMAXINFO* info = (MINMAXINFO*)lParam;
        const UiTheme* theme = platformTheme(p);

        if (info && theme) {
            info->ptMinTrackSize.x = uiThemeScale(theme, 680);
            info->ptMinTrackSize.y = uiThemeScale(theme, 460);
        }

        /* Leave ptMaxSize/ptMaxPosition alone (DefWindowProc's default): a
         * normal maximized window overscans the work area by the invisible
         * frame thickness, which keeps the DWM frame off-screen. Pinning
         * the maximized window to the exact work area exposed that frame as a
         * white line along the top edge. WM_NCCALCSIZE still sets the client
         * to the monitor work area, so the taskbar is not covered. */
        return DefWindowProcA(hwnd, message, wParam, lParam);
    }

    case WM_PAINT:
        platformPaintWindow(p);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        if (p->ops.resize && p->ops.user) {
            RECT client;

            GetClientRect(hwnd, &client);
            p->ops.resize(p->ops.user, hwnd, client.right, client.bottom,
                          wParam == SIZE_MINIMIZED ? 1 : 0);
        }
        return 0;

    case WM_MOVE:
        if (p->ops.move && p->ops.user)
            p->ops.move(p->ops.user, hwnd);
        return DefWindowProcA(hwnd, message, wParam, lParam);

    case WM_DESTROY: {
        int last = 1;

        paintCacheFree(p);

        if (p->ops.destroying && p->ops.user)
            last = p->ops.destroying(p->ops.user);

        if (last)
            PostQuitMessage(0);
        return 0;
    }

    case WM_NCDESTROY:
        platformRegistryRemove(p);
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, 0);
        free(p);
        return DefWindowProcA(hwnd, message, wParam, lParam);

    default:
        break;
    }

    if (p->ops.message && p->ops.user &&
        p->ops.message(p->ops.user, hwnd, message, wParam, lParam, &result))
        return result;

    return DefWindowProcA(hwnd, message, wParam, lParam);
}

/* ------------------------------------------------------------------------- */
/* class / window creation                                                   */
/* ------------------------------------------------------------------------- */

int platformClassRegister(HINSTANCE instance)
{
    static int registered;
    WNDCLASSA wc;

    if (registered)
        return 1;

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = platformProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    /* app.rc: IDI_APPICON (101) is the shell/exe icon. */
    wc.hIcon = LoadIconA(instance, MAKEINTRESOURCEA(101));
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = PLATFORM_CLASS_NAME;

    if (!RegisterClassA(&wc)) {
        agbLog(AGB_LOG_SHELL, "RegisterClass failed: %lu",
               (unsigned long)GetLastError());
        return 0;
    }

    registered = 1;
    return 1;
}

HWND platformWindowCreate(const ShellPlatformOps* ops, const char* title,
                          int width, int height)
{
    ShellPlatform* p;

    if (!ops)
        return NULL;

    p = (ShellPlatform*)calloc(1, sizeof(*p));

    if (!p)
        return NULL;

    p->ops = *ops;

    p->hwnd = CreateWindowExA(0, PLATFORM_CLASS_NAME,
                              title ? title : "MiniShell - miniblink",
                              WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                              CW_USEDEFAULT, CW_USEDEFAULT, width, height,
                              NULL, NULL, (HINSTANCE)GetModuleHandle(NULL), p);

    if (!p->hwnd) {
        agbLog(AGB_LOG_SHELL, "CreateWindowEx failed: %lu",
               (unsigned long)GetLastError());
        free(p);
        return NULL;
    }

    platformRegistryAdd(p);
    return p->hwnd;
}

void platformWindowShow(HWND hwnd, int show)
{
    if (!hwnd)
        return;

    if (show) {
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    } else {
        ShowWindow(hwnd, SW_HIDE);
    }
}

void platformWindowInvalidate(HWND hwnd)
{
    if (hwnd)
        InvalidateRect(hwnd, NULL, FALSE);
}

void* platformWindowUser(HWND hwnd)
{
    ShellPlatform* p = platformForWindow(hwnd);

    return p ? p->ops.user : NULL;
}

