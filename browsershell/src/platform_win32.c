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
#include <imm.h>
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

/* ------------------------------------------------------------------------- */
/* pointer input (P3a)                                                       */
/* ------------------------------------------------------------------------- */

/* MK_* bits of the pointer message being translated. State, not event: see
 * platformPointerEvent. */
static unsigned g_pointerKeys;

/* Test hook (docs/task-platform-boundary.md): what the keyboard state should
 * report instead of GetKeyState. Inert until a test turns it on. */
static unsigned g_forcedMods;
static int      g_forceMods;

static unsigned platformModifiers(unsigned keys)
{
    unsigned mods = 0;

    if (g_forceMods)
        return g_forcedMods;

    if (keys & MK_CONTROL)
        mods |= UI_MOD_CTRL;
    if (keys & MK_SHIFT)
        mods |= UI_MOD_SHIFT;
    if (GetKeyState(VK_MENU) & 0x8000)     /* there is no MK_ALT */
        mods |= UI_MOD_ALT;

    return mods;
}

void platformModifiersForce(unsigned mods, int on)
{
    g_forcedMods = on ? mods : 0;
    g_forceMods = on ? 1 : 0;
}

/* Keyboard messages do not carry MK_* flags: a control's wParam is the virtual
 * key, not the mouse button state. Read the thread's key state instead, or
 * Ctrl+V / Ctrl+A / Shift+Arrows all arrive with mods == 0 and the offscreen
 * fields silently ignore every editing shortcut. */
static unsigned platformKeyboardModifiers(void)
{
    unsigned mods = 0;

    if (g_forceMods)
        return g_forcedMods;

    if (GetKeyState(VK_CONTROL) & 0x8000)
        mods |= UI_MOD_CTRL;
    if (GetKeyState(VK_SHIFT) & 0x8000)
        mods |= UI_MOD_SHIFT;
    if (GetKeyState(VK_MENU) & 0x8000)
        mods |= UI_MOD_ALT;

    return mods;
}

/* Message -> event. This is the one place in the tree that reads WM_MOUSE* and
 * MK_*: above it (the shell, ui/) only UiPointerEvent exists. */
static int platformPointerEvent(UINT message, unsigned keys, int x, int y,
                                int wheelDelta, UiPointerEvent* out)
{
    int kind = UI_POINTER_NONE;
    int button = 0;

    if (!out)
        return 0;

    switch (message) {
    case WM_MOUSEMOVE:      kind = UI_POINTER_MOVE;   break;
    case WM_LBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 1; break;
    case WM_LBUTTONUP:      kind = UI_POINTER_UP;     button = 1; break;
    case WM_LBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 1; break;
    case WM_RBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 2; break;
    case WM_RBUTTONUP:      kind = UI_POINTER_UP;     button = 2; break;
    case WM_RBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 2; break;
    case WM_MBUTTONDOWN:    kind = UI_POINTER_DOWN;   button = 3; break;
    case WM_MBUTTONUP:      kind = UI_POINTER_UP;     button = 3; break;
    case WM_MBUTTONDBLCLK:  kind = UI_POINTER_DBLCLK; button = 3; break;
    case WM_MOUSEWHEEL:     kind = UI_POINTER_WHEEL;  break;
    default:
        return 0;
    }

    out->kind = kind;
    out->button = button;
    out->mods = 0;
    out->x = x;
    out->y = y;
    /* Raw delta, not notches: a precision touchpad reports 30 and the page has
     * to see the same number the message carried. */
    out->wheel = (kind == UI_POINTER_WHEEL) ? wheelDelta : 0;
    out->mods = platformModifiers(keys);

    /* "Which buttons are still down" is input *state*, not this event: it is
     * born in the message's wParam, the view ABI is the only consumer, and it
     * never enters the business event (the shell has no use for it). */
    g_pointerKeys = keys & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON);

    return 1;
}

/* Events that did not come from a button message (leave resolutions): no
 * modifiers or held buttons to report, the old mouse event had none either. */
static void platformPointerFill(UiPointerEvent* event, int kind, int x, int y)
{
    memset(event, 0, sizeof(*event));
    event->kind = kind;
    event->x = x;
    event->y = y;
}

/* Mouse tracking is per window: crossing from the chrome onto a child (or back
 * out of it) posts WM_MOUSELEAVE to the window being left even though the
 * pointer never left the client area. Clearing the hover there and re-setting
 * it from the other window's first move repainted the pill twice (normal, then
 * hover) - the edge/inside flash. So a "leave" that is still inside the client
 * becomes a move at the current cursor position. */
static int platformCursorInClient(HWND hwnd, int* x, int* y)
{
    POINT point;
    RECT client;

    if (!hwnd || !GetCursorPos(&point) || !ScreenToClient(hwnd, &point))
        return 0;

    if (!GetClientRect(hwnd, &client))
        return 0;

    if (point.x < client.left || point.y < client.top ||
        point.x >= client.right || point.y >= client.bottom)
        return 0;

    if (x)
        *x = point.x;
    if (y)
        *y = point.y;

    return 1;
}

/* Same, but against the whole window including the custom caption strip: the
 * window buttons live in the non-client area, so a capture-driven "leave"
 * during a press must be judged against the window rect. */
static int platformCursorInWindow(HWND hwnd, int* x, int* y)
{
    POINT point;
    RECT window;

    if (!hwnd || !GetCursorPos(&point) || !GetWindowRect(hwnd, &window))
        return 0;

    if (point.x < window.left || point.y < window.top ||
        point.x >= window.right || point.y >= window.bottom)
        return 0;

    if (ScreenToClient(hwnd, &point)) {
        if (x)
            *x = point.x;
        if (y)
            *y = point.y;
    }

    return 1;
}

static void platformTrackMouse(HWND hwnd, DWORD flags)
{
    TRACKMOUSEEVENT track;

    memset(&track, 0, sizeof(track));
    track.cbSize = sizeof(track);
    track.dwFlags = flags;
    track.hwndTrack = hwnd;
    TrackMouseEvent(&track);
}

static int platformDeliverPointer(ShellPlatform* p, HWND hwnd,
                                 const UiPointerEvent* event)
{
    if (p->ops.pointer && p->ops.user)
        return p->ops.pointer(p->ops.user, hwnd, event);

    return 0;
}

/* Returns 1 when the message was consumed (the procedure skips DefWindowProc). */
static int platformMouseMessage(ShellPlatform* p, HWND hwnd, UINT message,
                                WPARAM wp, LPARAM lp)
{
    UiPointerEvent event;
    int x = (int)(short)LOWORD(lp);
    int y = (int)(short)HIWORD(lp);

    switch (message) {
    case WM_MOUSEMOVE:
        if (!platformPointerEvent(message, (unsigned)wp, x, y, 0, &event))
            return 0;

        /* Every client move was consumed by the old procedure, whether or not
         * the chrome changed anything. */
        platformDeliverPointer(p, hwnd, &event);
        platformTrackMouse(hwnd, TME_LEAVE);
        return 1;

    case WM_MOUSELEAVE:
        if (platformCursorInClient(hwnd, &x, &y))
            platformPointerFill(&event, UI_POINTER_MOVE, x, y);
        else
            platformPointerFill(&event, UI_POINTER_LEAVE, -1, -1);

        platformDeliverPointer(p, hwnd, &event);
        return 1;

    case WM_NCMOUSEMOVE: {
        POINT point;

        point.x = x;
        point.y = y;
        ScreenToClient(hwnd, &point);

        platformPointerFill(&event, UI_POINTER_MOVE, point.x, point.y);
        platformDeliverPointer(p, hwnd, &event);
        platformTrackMouse(hwnd, TME_LEAVE | TME_NONCLIENT);
        return 1;
    }

    case WM_NCMOUSELEAVE:
        /* While the capture is ours and the cursor is still over the window, a
         * non-client leave only means "moved a pixel inside the button"; a real
         * leave is the only one that clears the pressed state. */
        if (GetCapture() == hwnd && platformCursorInWindow(hwnd, &x, &y))
            platformPointerFill(&event, UI_POINTER_MOVE, x, y);
        else
            platformPointerFill(&event, UI_POINTER_LEAVE, -1, -1);

        platformDeliverPointer(p, hwnd, &event);
        return 1;

    case WM_MOUSEWHEEL: {
        POINT point;

        /* The wheel carries screen coordinates. */
        point.x = x;
        point.y = y;
        ScreenToClient(hwnd, &point);

        if (!platformPointerEvent(message, (unsigned)LOWORD(wp), point.x,
                                  point.y, GET_WHEEL_DELTA_WPARAM(wp), &event))
            return 0;

        return platformDeliverPointer(p, hwnd, &event);
    }

    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
        if (!platformPointerEvent(message, (unsigned)wp, x, y, 0, &event))
            return 0;

        return platformDeliverPointer(p, hwnd, &event);

    case WM_CAPTURECHANGED:
        /* The shell held the pointer for a page drag; something else took it,
         * so moves must stop being a drag. */
        if ((HWND)lp != hwnd && p->ops.captureLost && p->ops.user)
            p->ops.captureLost(p->ops.user);
        return 1;

    case WM_NCLBUTTONDOWN:
        /* Chromium's HWNDMessageHandler::OnNCLButtonDown does exactly this for
         * FrameMode::CUSTOM_DRAWN: turn the non-client press into a client
         * press so the shell's button owns capture and the following
         * button-up. Letting DefWindowProc handle it paints the classic
         * pressed caption button over our glyph. */
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE) {
            POINT point;

            point.x = x;
            point.y = y;
            ScreenToClient(hwnd, &point);

            /* A plain client press: the caption buttons sit inside the client
             * area, so the hit chain sees UI_PART_WINDOW_* and the shell can
             * tell "window control" from "content" without a flag. */
            platformPointerFill(&event, UI_POINTER_DOWN, point.x, point.y);
            event.button = 1;
            platformDeliverPointer(p, hwnd, &event);

            SetCapture(hwnd);
            SetFocus(hwnd);
            InvalidateRect(hwnd, NULL, FALSE);
            return 1;
        }
        return 0;

    case WM_NCLBUTTONDBLCLK:
        /* Double-click on our buttons must not fall through to DefWindowProc
         * (it would paint the classic pressed caption button again). The empty
         * tab-strip space hit-tests as the caption so it can drag the window -
         * but the OS would maximize there, which is not the tab host's to give
         * away: swallow it too. */
        if (wp == HTMINBUTTON || wp == HTMAXBUTTON || wp == HTCLOSE ||
            wp == HTCAPTION)
            return 1;
        return 0;

    default:
        return 0;
    }
}

/* The view ABI still speaks Win32 (agave_webview.h, ABI 3). Mapping the other
 * way is this layer's too, so the shell only says "this event, for a view". */
int platformPointerToView(const UiPointerEvent* event, PlatformViewPointer* out)
{
    unsigned keys = 0;

    if (!event || !out)
        return 0;

    switch (event->kind) {
    case UI_POINTER_MOVE:
        out->msg = WM_MOUSEMOVE;
        break;

    case UI_POINTER_DOWN:
        out->msg = event->button == 2 ? WM_RBUTTONDOWN
                  : event->button == 3 ? WM_MBUTTONDOWN : WM_LBUTTONDOWN;
        break;

    case UI_POINTER_UP:
        out->msg = event->button == 2 ? WM_RBUTTONUP
                  : event->button == 3 ? WM_MBUTTONUP : WM_LBUTTONUP;
        break;

    case UI_POINTER_DBLCLK:
        out->msg = event->button == 2 ? WM_RBUTTONDBLCLK
                  : event->button == 3 ? WM_MBUTTONDBLCLK : WM_LBUTTONDBLCLK;
        break;

    case UI_POINTER_WHEEL:
        out->msg = WM_MOUSEWHEEL;
        break;

    default:
        return 0;   /* a leave is not something the view takes */
    }

    keys |= g_pointerKeys;
    if (event->mods & UI_MOD_CTRL)
        keys |= MK_CONTROL;
    if (event->mods & UI_MOD_SHIFT)
        keys |= MK_SHIFT;

    out->keys = keys;
    out->wheel = (event->kind == UI_POINTER_WHEEL) ? event->wheel : 0;
    return 1;
}

void platformClientToScreen(HWND hwnd, int* x, int* y)
{
    POINT point;

    if (!hwnd || !x || !y)
        return;

    point.x = *x;
    point.y = *y;

    if (ClientToScreen(hwnd, &point)) {
        *x = point.x;
        *y = point.y;
    }
}

/* ------------------------------------------------------------------------- */
/* clipboard (P4)                                                            */
/* ------------------------------------------------------------------------- */

/* The shell moves UTF-8 text only; CF_UNICODETEXT, the open/close and the
 * conversion are this layer's. `bytes` < 0 means "the whole string". */
int platformClipboardSet(HWND owner, const char* utf8, int bytes)
{
    wchar_t* wide;
    HGLOBAL memory;
    void* dst;
    size_t wideBytes;
    int chars;
    int ok = 0;

    if (!utf8)
        return 0;

    if (bytes < 0)
        bytes = (int)strlen(utf8);

    chars = MultiByteToWideChar(CP_UTF8, 0, utf8, bytes, NULL, 0);

    wide = (wchar_t*)calloc((size_t)chars + 1, sizeof(wchar_t));

    if (!wide)
        return 0;

    if (chars > 0 &&
        MultiByteToWideChar(CP_UTF8, 0, utf8, bytes, wide, chars) != chars) {
        free(wide);
        return 0;
    }

    wide[chars] = 0;
    wideBytes = ((size_t)chars + 1) * sizeof(wchar_t);

    memory = GlobalAlloc(GMEM_MOVEABLE, wideBytes);

    if (!memory) {
        free(wide);
        return 0;
    }

    dst = GlobalLock(memory);

    if (!dst) {
        GlobalFree(memory);
        free(wide);
        return 0;
    }

    memcpy(dst, wide, wideBytes);
    GlobalUnlock(memory);
    free(wide);

    if (!OpenClipboard(owner)) {
        GlobalFree(memory);
        return 0;
    }

    EmptyClipboard();

    if (SetClipboardData(CF_UNICODETEXT, memory))
        ok = 1;
    else
        GlobalFree(memory);

    CloseClipboard();
    return ok;
}

int platformClipboardGet(HWND owner, char* utf8, size_t cap)
{
    HANDLE memory;
    const wchar_t* wide;
    int chars;
    int bytes = 0;

    if (!utf8 || cap < 2)
        return 0;

    utf8[0] = 0;

    if (!OpenClipboard(owner))
        return 0;

    memory = GetClipboardData(CF_UNICODETEXT);

    if (memory) {
        wide = (const wchar_t*)GlobalLock(memory);

        if (wide) {
            chars = (int)wcslen(wide);
            bytes = WideCharToMultiByte(CP_UTF8, 0, wide, chars, utf8,
                                       (int)cap - 1, NULL, NULL);

            if (bytes < 0)
                bytes = 0;

            utf8[bytes] = 0;
            GlobalUnlock(memory);
        }
    }

    CloseClipboard();
    return bytes;
}

/* MK_* bit for one business button number (0 none, 1 left, 2 right, 3 middle). */
static unsigned platformButtonKey(int button)
{
    return button == 2 ? MK_RBUTTON : button == 3 ? MK_MBUTTON : MK_LBUTTON;
}

/* ------------------------------------------------------------------------- */
/* IME (P4c)                                                                 */
/* ------------------------------------------------------------------------- */

/* One IME composition message -> a UiImePhase plus the UTF-8 text. Answers 1
 * when the shell must dispatch something (start, end, or a composition change
 * - possibly an empty one, when the user cleared the string; *committed says
 * result vs. live preview). The shell never sees Imm*, GCS_* or a wide
 * buffer. `utf8`/`cap` back the text; it is "" when there is none. */
int platformImeEvent(HWND hwnd, UINT message, LPARAM flags,
                     char* utf8, size_t cap, int* phase, int* committed)
{
    wchar_t wide[256];   /* the same composition budget the fields had */
    HIMC context;
    LONG bytes;
    int chars;
    int used;

    if (phase)
        *phase = UI_IME_UPDATE;

    if (committed)
        *committed = 0;

    if (!utf8 || cap < 1)
        return 0;

    utf8[0] = 0;

    if (message == WM_IME_STARTCOMPOSITION) {
        if (phase)
            *phase = UI_IME_START;
        return 1;
    }

    if (message == WM_IME_ENDCOMPOSITION) {
        if (phase)
            *phase = UI_IME_END;
        return 1;
    }

    if (message != WM_IME_COMPOSITION)
        return 0;

    context = ImmGetContext(hwnd);

    if (!context)
        return 0;

    if (flags & GCS_RESULTSTR) {
        bytes = ImmGetCompositionStringW(context, GCS_RESULTSTR, wide,
                                         (DWORD)(sizeof(wide) - sizeof(wchar_t)));

        ImmReleaseContext(hwnd, context);

        if (bytes <= 0)
            return 0;   /* an empty result: the original ignored it too */

        chars = (int)(bytes / (LONG)sizeof(wchar_t));
        wide[chars] = 0;
        used = WideCharToMultiByte(CP_UTF8, 0, wide, chars, utf8,
                                   (int)cap - 1, NULL, NULL);

        if (used < 0)
            return 0;

        utf8[used] = 0;

        if (committed)
            *committed = 1;

        return 1;
    }

    if (flags & GCS_COMPSTR) {
        bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, wide,
                                         (DWORD)(sizeof(wide) - sizeof(wchar_t)));

        ImmReleaseContext(hwnd, context);

        /* An empty composition means the user cleared it: still dispatch. */
        chars = bytes > 0 ? (int)(bytes / (LONG)sizeof(wchar_t)) : 0;
        wide[chars] = 0;
        used = WideCharToMultiByte(CP_UTF8, 0, wide, chars, utf8,
                                   (int)cap - 1, NULL, NULL);

        if (used < 0)
            used = 0;

        utf8[used] = 0;
        return 1;
    }

    ImmReleaseContext(hwnd, context);
    return 0;
}

/* The candidate window at a screen point. The IME context is the keyboard
 * owner's; the shell supplies the point it wants the window at. */
void platformImeAnchor(HWND hwnd, int screen_x, int screen_y)
{
    COMPOSITIONFORM form;
    HIMC context;

    if (!hwnd)
        return;

    context = ImmGetContext(hwnd);

    if (!context)
        return;

    memset(&form, 0, sizeof(form));
    form.dwStyle = CFS_POINT;
    form.ptCurrentPos.x = screen_x;
    form.ptCurrentPos.y = screen_y;

    ImmSetCompositionWindow(context, &form);
    ImmReleaseContext(hwnd, context);
}

/* Test capability, not test policy: posts the messages the OS would post, so a
 * headless run exercises the same translation a real click does. It also keeps
 * the button state a real wParam would carry, which is why a test never has to
 * declare "the left button is down". */
void platformWindowPostPointer(HWND hwnd, const UiPointerEvent* event)
{
    PlatformViewPointer view;
    LPARAM at;
    WPARAM wp;

    if (!hwnd || !event)
        return;

    switch (event->kind) {
    case UI_POINTER_DOWN:
    case UI_POINTER_DBLCLK:
        g_pointerKeys |= platformButtonKey(event->button);
        break;

    case UI_POINTER_UP:
        g_pointerKeys &= ~platformButtonKey(event->button);
        break;

    default:
        break;
    }

    if (!platformPointerToView(event, &view))
        return;

    at = MAKELPARAM((short)event->x, (short)event->y);
    wp = (WPARAM)view.keys;

    if (view.msg == WM_MOUSEWHEEL) {
        POINT point;

        point.x = event->x;
        point.y = event->y;

        if (!ClientToScreen(hwnd, &point))
            return;

        at = MAKELPARAM((short)point.x, (short)point.y);
        wp = MAKEWPARAM(view.keys, (WORD)(short)view.wheel);   /* delta in HIWORD */
    }

    PostMessageA(hwnd, view.msg, wp, at);
}

/* ------------------------------------------------------------------------- */
/* keyboard input (P3b)                                                      */
/* ------------------------------------------------------------------------- */

/* The one key table: UiKey <-> virtual key. Both directions scan this array, so
 * a row cannot drift from its reverse. Rows are *positions* (VK_OEM_* name a
 * key, not a character), which is what keeps NumpadAdd and Equal apart even
 * though both produce '+'. */
static const struct {
    int      key;   /* UiKey */
    unsigned vk;
} kPlatformKeys[] = {
    /* Letters have no VK_* macro: their virtual key *is* the ASCII code. */
    { UI_KEY_A, 'A' }, { UI_KEY_B, 'B' }, { UI_KEY_C, 'C' }, { UI_KEY_D, 'D' },
    { UI_KEY_E, 'E' }, { UI_KEY_F, 'F' }, { UI_KEY_G, 'G' }, { UI_KEY_H, 'H' },
    { UI_KEY_I, 'I' }, { UI_KEY_J, 'J' }, { UI_KEY_K, 'K' }, { UI_KEY_L, 'L' },
    { UI_KEY_M, 'M' }, { UI_KEY_N, 'N' }, { UI_KEY_O, 'O' }, { UI_KEY_P, 'P' },
    { UI_KEY_Q, 'Q' }, { UI_KEY_R, 'R' }, { UI_KEY_S, 'S' }, { UI_KEY_T, 'T' },
    { UI_KEY_U, 'U' }, { UI_KEY_V, 'V' }, { UI_KEY_W, 'W' }, { UI_KEY_X, 'X' },
    { UI_KEY_Y, 'Y' }, { UI_KEY_Z, 'Z' },

    { UI_KEY_0, '0' }, { UI_KEY_1, '1' }, { UI_KEY_2, '2' }, { UI_KEY_3, '3' },
    { UI_KEY_4, '4' }, { UI_KEY_5, '5' }, { UI_KEY_6, '6' }, { UI_KEY_7, '7' },
    { UI_KEY_8, '8' }, { UI_KEY_9, '9' },

    { UI_KEY_BACKQUOTE, VK_OEM_3 },      { UI_KEY_MINUS, VK_OEM_MINUS },
    { UI_KEY_EQUAL, VK_OEM_PLUS },       { UI_KEY_BRACKET_LEFT, VK_OEM_4 },
    { UI_KEY_BRACKET_RIGHT, VK_OEM_6 },  { UI_KEY_BACKSLASH, VK_OEM_5 },
    { UI_KEY_SEMICOLON, VK_OEM_1 },      { UI_KEY_QUOTE, VK_OEM_7 },
    { UI_KEY_COMMA, VK_OEM_COMMA },      { UI_KEY_PERIOD, VK_OEM_PERIOD },
    { UI_KEY_SLASH, VK_OEM_2 },          { UI_KEY_INTL_BACKSLASH, VK_OEM_102 },
    { UI_KEY_OEM_8, VK_OEM_8 },          { UI_KEY_OEM_AX, VK_OEM_AX },

    { UI_KEY_NUMPAD_0, VK_NUMPAD0 },     { UI_KEY_NUMPAD_1, VK_NUMPAD1 },
    { UI_KEY_NUMPAD_2, VK_NUMPAD2 },     { UI_KEY_NUMPAD_3, VK_NUMPAD3 },
    { UI_KEY_NUMPAD_4, VK_NUMPAD4 },     { UI_KEY_NUMPAD_5, VK_NUMPAD5 },
    { UI_KEY_NUMPAD_6, VK_NUMPAD6 },     { UI_KEY_NUMPAD_7, VK_NUMPAD7 },
    { UI_KEY_NUMPAD_8, VK_NUMPAD8 },     { UI_KEY_NUMPAD_9, VK_NUMPAD9 },
    { UI_KEY_NUMPAD_MULTIPLY, VK_MULTIPLY },
    { UI_KEY_NUMPAD_ADD, VK_ADD },
    { UI_KEY_NUMPAD_SEPARATOR, VK_SEPARATOR },
    { UI_KEY_NUMPAD_SUBTRACT, VK_SUBTRACT },
    { UI_KEY_NUMPAD_DECIMAL, VK_DECIMAL },
    { UI_KEY_NUMPAD_DIVIDE, VK_DIVIDE },

    { UI_KEY_BACKSPACE, VK_BACK },       { UI_KEY_TAB, VK_TAB },
    { UI_KEY_ENTER, VK_RETURN },         { UI_KEY_ESCAPE, VK_ESCAPE },
    { UI_KEY_SPACE, VK_SPACE },          { UI_KEY_LEFT, VK_LEFT },
    { UI_KEY_RIGHT, VK_RIGHT },          { UI_KEY_UP, VK_UP },
    { UI_KEY_DOWN, VK_DOWN },            { UI_KEY_HOME, VK_HOME },
    { UI_KEY_END, VK_END },              { UI_KEY_PAGE_UP, VK_PRIOR },
    { UI_KEY_PAGE_DOWN, VK_NEXT },       { UI_KEY_INSERT, VK_INSERT },
    { UI_KEY_DELETE, VK_DELETE },        { UI_KEY_CLEAR, VK_CLEAR },

    { UI_KEY_CAPS_LOCK, VK_CAPITAL },    { UI_KEY_NUM_LOCK, VK_NUMLOCK },
    { UI_KEY_SCROLL_LOCK, VK_SCROLL },   { UI_KEY_PRINT_SCREEN, VK_SNAPSHOT },
    { UI_KEY_PAUSE, VK_PAUSE },          { UI_KEY_CONTEXT_MENU, VK_APPS },
    { UI_KEY_SLEEP, VK_SLEEP },          { UI_KEY_HELP, VK_HELP },
    { UI_KEY_SELECT, VK_SELECT },        { UI_KEY_EXECUTE, VK_EXECUTE },

    { UI_KEY_F1, VK_F1 }, { UI_KEY_F2, VK_F2 }, { UI_KEY_F3, VK_F3 },
    { UI_KEY_F4, VK_F4 }, { UI_KEY_F5, VK_F5 }, { UI_KEY_F6, VK_F6 },
    { UI_KEY_F7, VK_F7 }, { UI_KEY_F8, VK_F8 }, { UI_KEY_F9, VK_F9 },
    { UI_KEY_F10, VK_F10 }, { UI_KEY_F11, VK_F11 }, { UI_KEY_F12, VK_F12 },
    { UI_KEY_F13, VK_F13 }, { UI_KEY_F14, VK_F14 }, { UI_KEY_F15, VK_F15 },
    { UI_KEY_F16, VK_F16 }, { UI_KEY_F17, VK_F17 }, { UI_KEY_F18, VK_F18 },
    { UI_KEY_F19, VK_F19 }, { UI_KEY_F20, VK_F20 }, { UI_KEY_F21, VK_F21 },
    { UI_KEY_F22, VK_F22 }, { UI_KEY_F23, VK_F23 }, { UI_KEY_F24, VK_F24 },

    { UI_KEY_SHIFT_LEFT, VK_LSHIFT },    { UI_KEY_SHIFT_RIGHT, VK_RSHIFT },
    { UI_KEY_CONTROL_LEFT, VK_LCONTROL },{ UI_KEY_CONTROL_RIGHT, VK_RCONTROL },
    { UI_KEY_ALT_LEFT, VK_LMENU },       { UI_KEY_ALT_RIGHT, VK_RMENU },
    { UI_KEY_META_LEFT, VK_LWIN },       { UI_KEY_META_RIGHT, VK_RWIN },

    { UI_KEY_BROWSER_BACK, VK_BROWSER_BACK },
    { UI_KEY_BROWSER_FORWARD, VK_BROWSER_FORWARD },
    { UI_KEY_BROWSER_REFRESH, VK_BROWSER_REFRESH },
    { UI_KEY_BROWSER_STOP, VK_BROWSER_STOP },
    { UI_KEY_BROWSER_SEARCH, VK_BROWSER_SEARCH },
    { UI_KEY_BROWSER_FAVORITES, VK_BROWSER_FAVORITES },
    { UI_KEY_BROWSER_HOME, VK_BROWSER_HOME },
    { UI_KEY_MEDIA_NEXT, VK_MEDIA_NEXT_TRACK },
    { UI_KEY_MEDIA_PREV, VK_MEDIA_PREV_TRACK },
    { UI_KEY_MEDIA_STOP, VK_MEDIA_STOP },
    { UI_KEY_MEDIA_PLAY_PAUSE, VK_MEDIA_PLAY_PAUSE },
    { UI_KEY_VOLUME_MUTE, VK_VOLUME_MUTE },
    { UI_KEY_VOLUME_DOWN, VK_VOLUME_DOWN },
    { UI_KEY_VOLUME_UP, VK_VOLUME_UP },
    { UI_KEY_LAUNCH_MAIL, VK_LAUNCH_MAIL },
    { UI_KEY_LAUNCH_MEDIA, VK_LAUNCH_MEDIA_SELECT },
    { UI_KEY_LAUNCH_APP1, VK_LAUNCH_APP1 },
    { UI_KEY_LAUNCH_APP2, VK_LAUNCH_APP2 },

    /* the IME's own keys: forwarded untouched, never interpreted by us */
    { UI_KEY_PROCESS, VK_PROCESSKEY },   { UI_KEY_PACKET, VK_PACKET },
    { UI_KEY_IME_KANA, VK_KANA },        { UI_KEY_IME_JUNJA, VK_JUNJA },
    { UI_KEY_IME_FINAL, VK_FINAL },      { UI_KEY_IME_HANJA, VK_KANJI },
    { UI_KEY_IME_CONVERT, VK_CONVERT },  { UI_KEY_IME_NONCONVERT, VK_NONCONVERT },
    { UI_KEY_IME_ACCEPT, VK_ACCEPT },    { UI_KEY_IME_MODECHANGE, VK_MODECHANGE },
};

#define PLATFORM_KEY_COUNT (int)(sizeof(kPlatformKeys) / sizeof(kPlatformKeys[0]))

static int platformKeyFromVk(unsigned vk, UiKey* out)
{
    int i;

    for (i = 0; i < PLATFORM_KEY_COUNT; ++i) {
        if (kPlatformKeys[i].vk == vk) {
            if (out)
                *out = (UiKey)kPlatformKeys[i].key;
            return 1;
        }
    }

    return 0;
}

static unsigned platformVkFromKey(UiKey key)
{
    int i;

    for (i = 0; i < PLATFORM_KEY_COUNT; ++i) {
        if (kPlatformKeys[i].key == (int)key)
            return kPlatformKeys[i].vk;
    }

    return 0;
}

int platformKeyModelOk(void)
{
    int seen[UI_KEY__COUNT];
    int i;
    int j;

    memset(seen, 0, sizeof(seen));

    for (i = 0; i < PLATFORM_KEY_COUNT; ++i) {
        int key = kPlatformKeys[i].key;

        if (key <= UI_KEY_NONE || key >= UI_KEY__COUNT)
            return 0;                       /* row outside the enum */
        if (seen[key])
            return 0;                       /* the same key twice */
        seen[key] = 1;

        for (j = i + 1; j < PLATFORM_KEY_COUNT; ++j) {
            if (kPlatformKeys[j].vk == kPlatformKeys[i].vk)
                return 0;                   /* two keys, one virtual key */
        }
    }

    for (i = 1; i < UI_KEY__COUNT; ++i) {
        if (!seen[i])
            return 0;                       /* enum entry with no row */
    }

    return 1;
}

/* Key message -> business event. Answers 1 for every key message, so nothing a
 * page should see gets dropped here. */
int platformKeyEvent(UINT message, WPARAM wp, LPARAM lp, UiKeyEvent* out)
{
    (void)lp;

    if (!out)
        return 0;

    memset(out, 0, sizeof(*out));
    out->mods = platformKeyboardModifiers();

    switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        out->down = 1;
        break;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        out->down = 0;
        break;

    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_IME_CHAR:
        /* The OS already resolved layout, shift and dead keys: this is text,
         * not a key, and `key` stays UI_KEY_NONE. */
        out->typed = 1;
        out->down = 1;
        out->text = (unsigned)(wp & 0xFFFF);
        return 1;

    default:
        return 0;
    }

    if (!platformKeyFromVk((unsigned)(wp & 0xFFFF), &out->key)) {
        /* A virtual key the model has no name for. It still becomes an event
         * (the page must keep getting it) but the view gets key 0, and the log
         * says which one to add to the table. */
        agbLog(AGB_LOG_SHELL,
               "key: unmodelled virtual key 0x%02X (pid=%lu)",
               (unsigned)(wp & 0xFFFF), (unsigned long)GetCurrentProcessId());
        out->key = UI_KEY_NONE;
    }

    return 1;
}

int platformKeyToView(const UiKeyEvent* event, PlatformViewKey* out)
{
    if (!event || !out)
        return 0;

    if (event->typed) {
        out->msg = (event->mods & UI_MOD_ALT) ? WM_SYSCHAR : WM_CHAR;
        out->vk = event->text & 0xFFFF;
        return 1;
    }

    out->msg = (event->mods & UI_MOD_ALT)
                   ? (event->down ? WM_SYSKEYDOWN : WM_SYSKEYUP)
                   : (event->down ? WM_KEYDOWN : WM_KEYUP);
    out->vk = platformVkFromKey(event->key);

    return out->vk != 0;
}

void platformWindowPostKey(HWND hwnd, const UiKeyEvent* event)
{
    PlatformViewKey view;

    if (!hwnd || !platformKeyToView(event, &view))
        return;

    PostMessageA(hwnd, view.msg, (WPARAM)view.vk, 0);
}

void platformWindowApplyFrame(HWND hwnd)
{
    int extended = shellOps()->prepare_frame(NULL, hwnd);

    agbLog(AGB_LOG_SHELL, "window frame extended=%d", extended);
}

void platformWindowApplySuggestedRect(HWND hwnd, LPARAM lp)
{
    const RECT* suggested = (const RECT*)lp;

    if (!hwnd || !suggested)
        return;

    SetWindowPos(hwnd, NULL, suggested->left, suggested->top,
                 suggested->right - suggested->left,
                 suggested->bottom - suggested->top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static HCURSOR platformCursorForShape(int shape)
{
    switch (shape) {
    case UI_CURSOR_IBEAM: return LoadCursorW(NULL, IDC_IBEAM);
    case UI_CURSOR_ARROW: return LoadCursorW(NULL, IDC_ARROW);
    case UI_CURSOR_CROSS: return LoadCursorW(NULL, IDC_CROSS);
    default:              return NULL;   /* DEFAULT: the class cursor */
    }
}

void platformCursorApply(int shape)
{
    HCURSOR cursor = platformCursorForShape(shape);

    SetCursor(cursor ? cursor : LoadCursorW(NULL, IDC_ARROW));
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

    case WM_SETCURSOR:
        /* Only a client point is the chrome's business: the border and the
         * caption keep their own codes. The shell answers the shape (UiCursor),
         * this layer picks the system cursor (P4b). DEFAULT falls through, so
         * the page's own cursor survives under it. */
        if (LOWORD(lParam) == HTCLIENT && p->ops.cursor && p->ops.user) {
            POINT point;

            if (GetCursorPos(&point) && ScreenToClient(hwnd, &point)) {
                int shape = p->ops.cursor(p->ops.user, hwnd, point.x, point.y);

                if (shape != UI_CURSOR_DEFAULT) {
                    SetCursor(platformCursorForShape(shape));
                    return TRUE;
                }
            }
        }
        break;

    /* Pointer input: translated here, the shell only sees UiPointerEvent
     * (docs/task-platform-boundary.md, P3a). */
    case WM_MOUSEMOVE:
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
    case WM_NCMOUSELEAVE:
    case WM_MOUSEWHEEL:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MBUTTONDBLCLK:
    case WM_CAPTURECHANGED:
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        /* Consumed -> 0 (never DefWindowProc: it paints the classic caption
         * button). Not consumed -> the default handling, as before. */
        return platformMouseMessage(p, hwnd, message, wParam, lParam)
                   ? 0
                   : DefWindowProcA(hwnd, message, wParam, lParam);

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

    /* A timer the shell armed: the id is the shell's, so the translation stops
     * here instead of reaching `message` (P5b). */
    if (message == WM_TIMER && p->ops.tick && p->ops.user &&
        p->ops.tick(p->ops.user, hwnd, (unsigned)wParam))
        return 0;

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

void platformWindowCapture(HWND hwnd, int on)
{
    if (!hwnd)
        return;

    if (on)
        SetCapture(hwnd);
    else if (GetCapture() == hwnd)
        ReleaseCapture();
}

/* Timers (P5a): the shell and the popup orchestrations arm clocks through
 * these, so SetTimer/KillTimer has one call site. The WM_TIMER still lands in
 * the window procedure that owns the window - that split is deliberate until
 * P5 translates the shell's branch into ShellPlatformOps::tick. */
int platformTimerStart(HWND hwnd, unsigned id, unsigned ms)
{
    if (!hwnd || id == 0)
        return 0;

    return SetTimer(hwnd, id, ms, NULL) != 0;
}

void platformTimerStop(HWND hwnd, unsigned id)
{
    if (hwnd && id != 0)
        KillTimer(hwnd, id);
}

unsigned platformCaretBlinkMs(void)
{
    DWORD ms = GetCaretBlinkTime();

    return ms > 0 ? (unsigned)ms : 530u;
}

void* platformWindowUser(HWND hwnd)
{
    ShellPlatform* p = platformForWindow(hwnd);

    return p ? p->ops.user : NULL;
}

/* ------------------------------------------------------------------------- */
/* popup carrier (P4d, design-platform-boundary.md §7)                       */
/* ------------------------------------------------------------------------- */

/* One reusable owned popup window. A popup is content, not a window: the
 * component (menu, dialog, tab search) paints into the ARGB surface below and
 * answers already-translated business events; the carrier only knows how to
 * put such a surface on screen and how to feed it. It never learns which
 * component is on it, so the same component can later move onto another
 * carrier (an overlay layer in the shell surface) unchanged. */

#define PLATFORM_POPUP_CLASS L"MiniShellPopupWindow"
#define PLATFORM_POPUP_MAX   8

typedef struct ShellPopup {
    UiPopupOps ops;
    HWND hwnd;
    /* The layered surface: the component paints the bits, Present puts them
     * on the screen (UpdateLayeredWindow is a window call, so it lives here). */
    HDC     memdc;
    HBITMAP dib;
    HGDIOBJ old_bitmap;
    void*   bits;
    int     surface_w;
    int     surface_h;
    struct ShellPopup* next;
} ShellPopup;

static ShellPopup* g_popups;
static int g_popupClassReady;

static ShellPopup* popupForWindow(HWND hwnd)
{
    ShellPopup* p = g_popups;

    while (p && p->hwnd != hwnd)
        p = p->next;

    return p;
}

static void popupSurfaceFree(ShellPopup* p)
{
    if (p->memdc) {
        if (p->old_bitmap)
            SelectObject(p->memdc, p->old_bitmap);
        DeleteDC(p->memdc);
        p->memdc = NULL;
        p->old_bitmap = NULL;
    }

    if (p->dib) {
        DeleteObject(p->dib);
        p->dib = NULL;
    }

    p->bits = NULL;
    p->surface_w = 0;
    p->surface_h = 0;
}

static void popupDestroy(ShellPopup* p)
{
    ShellPopup** link = &g_popups;

    while (*link && *link != p)
        link = &(*link)->next;

    if (*link)
        *link = p->next;

    popupSurfaceFree(p);

    if (p->hwnd)
        DestroyWindow(p->hwnd);

    free(p);
}

static LRESULT CALLBACK popupProc(HWND hwnd, UINT message, WPARAM wParam,
                                  LPARAM lParam)
{
    ShellPopup* p = popupForWindow(hwnd);
    UiPointerEvent pointer;
    UiKeyEvent key;

    if (!p)
        return DefWindowProcW(hwnd, message, wParam, lParam);

    switch (message) {
    /* Pointer input, same contract as the shell window (P3a): the component
     * answers in business events. The popup holds the capture while visible,
     * so moves outside its rect keep arriving. */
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
    case WM_MOUSEWHEEL: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        POINT point;

        if (message == WM_MOUSEWHEEL) {
            /* Screen coordinates on the wire; the surface is placed in screen
             * space, so the event can stay in the same space as the click. */
            point.x = x;
            point.y = y;
            ScreenToClient(hwnd, &point);
            x = point.x;
            y = point.y;

            if (!platformPointerEvent(message, (unsigned)LOWORD(wParam),
                                      x, y, GET_WHEEL_DELTA_WPARAM(wParam),
                                      &pointer))
                return 0;
        } else if (!platformPointerEvent(message, (unsigned)wParam, x, y, 0,
                                         &pointer)) {
            return 0;
        }

        /* The component owns every pointer pixel of its surface; nothing here
         * falls through to DefWindowProc. */
        if (p->ops.pointer && p->ops.user)
            p->ops.pointer(p->ops.user, &pointer);

        return 0;
    }

    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR:
        if (platformKeyEvent(message, wParam, lParam, &key) &&
            p->ops.key && p->ops.user)
            p->ops.key(p->ops.user, &key);

        return 0;

    /* Focus loss alone is not a dismiss for every popup (the menu is not the
     * active window and a hidden test run never gets focus); the component
     * decides. */
    case WM_ACTIVATEAPP:
        if (p->ops.activate && p->ops.user)
            p->ops.activate(p->ops.user, wParam ? 1 : 0);
        return 0;

    case WM_CAPTURECHANGED:
        if ((HWND)lParam != hwnd && p->ops.captureLost && p->ops.user)
            p->ops.captureLost(p->ops.user);
        return 0;

    /* A WS_EX_NOACTIVATE carrier (the tab search) must never take activation:
     * the shell keeps the keyboard and forwards the keys to the component. */
    case WM_MOUSEACTIVATE:
        if (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_NOACTIVATE)
            return MA_NOACTIVATE;
        break;

    case WM_SETCURSOR:
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        return TRUE;

    /* The component's clock (caret blink): the orchestration armed it with
     * platformTimerStart on this window, so the id is the component's. */
    case WM_TIMER:
        if (p->ops.tick && p->ops.user)
            p->ops.tick(p->ops.user, (unsigned)wParam);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    default:
        break;
    }

    /* The whole WM_APP range belongs to the component (async completion, test
     * hooks); ids are component-private. This is how a dismiss reaches the
     * orchestration - a DONE that lands here in DefWindowProc would leave the
     * carrier up with the capture, and the shell would look dead. */
    if (message >= WM_APP && message <= WM_APP + 0x3FFF) {
        if (p->ops.appMessage && p->ops.user)
            p->ops.appMessage(p->ops.user, message, wParam, lParam);
        return 0;
    }

    return DefWindowProcW(hwnd, message, wParam, lParam);
}

HWND platformPopupCreate(const UiPopupOps* ops, HWND owner, int x, int y,
                         int w, int h)
{
    return platformPopupCreateEx(ops, owner, x, y, w, h,
                                 WS_EX_LAYERED | WS_EX_TOOLWINDOW |
                                     WS_EX_TOPMOST);
}

HWND platformPopupCreateEx(const UiPopupOps* ops, HWND owner, int x, int y,
                           int w, int h, unsigned ex_style)
{
    static const WCHAR* class_name = PLATFORM_POPUP_CLASS;
    WNDCLASSEXW cls;
    ShellPopup* p;
    int count = 0;

    if (!ops || !ops->user)
        return NULL;

    if (!g_popupClassReady) {
        memset(&cls, 0, sizeof(cls));
        cls.cbSize = sizeof(cls);
        cls.lpfnWndProc = popupProc;
        cls.hInstance = (HINSTANCE)GetModuleHandleW(NULL);
        cls.hCursor = LoadCursorW(NULL, IDC_ARROW);
        cls.hbrBackground = NULL;
        cls.lpszClassName = class_name;

        if (!RegisterClassExW(&cls) &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return NULL;

        g_popupClassReady = 1;
    }

    for (p = g_popups; p; p = p->next)
        ++count;

    if (count >= PLATFORM_POPUP_MAX)
        return NULL;

    p = (ShellPopup*)calloc(1, sizeof(*p));

    if (!p)
        return NULL;

    p->ops = *ops;
    p->hwnd = CreateWindowExW((DWORD)ex_style, class_name, L"", WS_POPUP,
                              x, y, w, h, owner, NULL,
                              (HINSTANCE)GetModuleHandleW(NULL), NULL);

    if (!p->hwnd) {
        free(p);
        return NULL;
    }

    p->next = g_popups;
    g_popups = p;
    return p->hwnd;
}

void platformPopupDestroy(HWND hwnd)
{
    ShellPopup* p = popupForWindow(hwnd);

    if (p)
        popupDestroy(p);
}

void platformPopupShow(HWND hwnd, int on)
{
    if (hwnd)
        ShowWindow(hwnd, on ? SW_SHOWNOACTIVATE : SW_HIDE);
}

/* Re-place a carrier that is kept alive between openings; never activates and
 * never changes the z-order (the creation style already made it topmost). */
void platformPopupPlace(HWND hwnd, int x, int y, int w, int h)
{
    if (hwnd)
        SetWindowPos(hwnd, NULL, x, y, w, h,
                     SWP_NOACTIVATE | SWP_NOZORDER);
}

void platformPopupCapture(HWND hwnd, int on)
{
    platformWindowCapture(hwnd, on);
}

void platformPopupFocus(HWND hwnd)
{
    if (hwnd)
        SetFocus(hwnd);
}

HWND platformPopupFocusSave(void)
{
    return GetFocus();
}

void platformPopupFocusRestore(HWND hwnd)
{
    if (hwnd && IsWindow(hwnd))
        SetFocus(hwnd);
}

int platformPopupSurface(HWND hwnd, int w, int h, void** bits)
{
    ShellPopup* p = popupForWindow(hwnd);
    BITMAPINFO info;
    HDC screen;
    void* memory = NULL;

    if (!p || w <= 0 || h <= 0 || !bits)
        return 0;

    if (p->memdc && p->surface_w == w && p->surface_h == h) {
        *bits = p->bits;
        return 1;
    }

    popupSurfaceFree(p);

    screen = GetDC(NULL);
    p->memdc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);

    if (!p->memdc)
        return 0;

    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;   /* top-down: row 0 is the top */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    p->dib = CreateDIBSection(p->memdc, &info, DIB_RGB_COLORS, &memory, NULL, 0);

    if (!p->dib || !memory) {
        popupSurfaceFree(p);
        return 0;
    }

    p->old_bitmap = SelectObject(p->memdc, p->dib);
    p->bits = memory;
    p->surface_w = w;
    p->surface_h = h;

    *bits = memory;
    return 1;
}

void platformPopupPresent(HWND hwnd, int x, int y, int w, int h)
{
    ShellPopup* p = popupForWindow(hwnd);
    POINT destination;
    POINT source;
    SIZE size;
    BLENDFUNCTION blend;
    HDC screen;

    if (!p || !p->memdc)
        return;

    destination.x = x;
    destination.y = y;
    source.x = 0;
    source.y = 0;
    size.cx = w;
    size.cy = h;
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    screen = GetDC(NULL);
    UpdateLayeredWindow(hwnd, screen, &destination, &size, p->memdc, &source,
                        0, &blend, ULW_ALPHA);
    ReleaseDC(NULL, screen);
}

/* The work area of the monitor a screen point falls on (where a popup may
 * open). Falls back to the primary screen metrics. */
UiRect platformWorkAreaAt(int x, int y)
{
    POINT point;
    HMONITOR monitor;
    MONITORINFO info;

    point.x = x;
    point.y = y;
    monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);

    if (monitor && GetMonitorInfoW(monitor, &info))
        return uiRectMake(info.rcWork.left, info.rcWork.top,
                          info.rcWork.right - info.rcWork.left,
                          info.rcWork.bottom - info.rcWork.top);

    return uiRectMake(0, 0, GetSystemMetrics(SM_CXSCREEN),
                      GetSystemMetrics(SM_CYSCREEN));
}

/* Same for a window: the dialog centers itself on the monitor the shell (or,
 * with no owner, the foreground window) is on, not on the primary screen. */
UiRect platformWorkAreaForWindow(HWND hwnd)
{
    HMONITOR monitor;
    MONITORINFO info;

    if (!hwnd || !IsWindow(hwnd))
        hwnd = GetForegroundWindow();

    monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);

    if (monitor && GetMonitorInfoW(monitor, &info))
        return uiRectMake(info.rcWork.left, info.rcWork.top,
                          info.rcWork.right - info.rcWork.left,
                          info.rcWork.bottom - info.rcWork.top);

    return uiRectMake(0, 0, GetSystemMetrics(SM_CXSCREEN),
                      GetSystemMetrics(SM_CYSCREEN));
}

