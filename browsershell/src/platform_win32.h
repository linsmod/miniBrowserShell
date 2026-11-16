/*
 * platform_win32.h - the one place that talks to the Win32 window manager.
 *
 * Boundary (docs/design-platform-boundary.md): this layer owns the window class,
 * window creation, the window procedure, the paint back buffer and every
 * BeginPaint/BitBlt; the shell owns what is drawn and what a message *means*.
 * The shell never registers a class, never creates a window and never sees
 * WM_PAINT.
 *
 * The shell hands over a table of callbacks (ShellPlatformOps) and gets a
 * window back. Messages this layer does not own are offered to
 * ShellPlatformOps::message, which answers "handled?" so the platform can fall
 * back to DefWindowProc exactly like the old single window procedure did.
 *
 * Still Win32-typed on purpose: HWND/HDC stay in the signatures while the input
 * and popup stages (P3/P4 of the task doc) move. They disappear when the
 * opaque-handle refactor lands; the *calls* (CreateWindow/BeginPaint/WM_PAINT)
 * already live here only.
 */

#ifndef AGAVE_PLATFORM_WIN32_H
#define AGAVE_PLATFORM_WIN32_H

#include <windows.h>

#include "ui_paint.h"
#include "ui_theme.h"

/* Opaque per-window platform state (paint cache, callback table). */
typedef struct ShellPlatform ShellPlatform;

typedef struct ShellPlatformOps {
    /* Business object this window belongs to (the shell's window struct). */
    void* user;

    /* Document size in pixels: the chrome's width/height. The back buffer and
     * the painter are sized from it, so it must match the client area. */
    void (*measure)(void* user, int* width, int* height);

    /* Theme the painter is created with (DPI-scaled metrics live in it). */
    const UiTheme* (*theme)(void* user);

    /* The three layers of one frame, painted back to front into the platform's
     * back buffer. `clip` is the damaged rectangle (already applied to the
     * chrome painter when `painter` is not NULL); a fresh buffer passes the
     * whole client, so a layer may ignore the clip in that case. */
    void (*paintChrome)(void* user, UiPainter* painter);
    void (*paintPage)(void* user, HDC dc, const UiRect* clip);
    void (*paintOverlays)(void* user, HDC dc, const UiRect* clip);

    /* Messages this layer does not own: WM_TIMER, input, IME, activation
     * cursor, DPI, WM_COMMAND, posted app messages. Returns 1 when the shell
     * consumed the message (the platform then skips DefWindowProc). */
    int (*message)(void* user, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                   LRESULT* result);

    /* Geometry / lifecycle. Called from inside the window procedure, in the
     * same order the old shellProcInner used. `hwnd` is the window the message
     * belongs to: the first WM_SIZE arrives during CreateWindowEx, before the
     * shell has seen the handle it was given back. */
    void (*resize)(void* user, HWND hwnd, int width, int height, int minimized);
    void (*move)(void* user, HWND hwnd);

    /* Client-area part of WM_NCHITTEST (caption buttons, caption drag); the
     * resize border is decided by this layer before the callback runs. */
    LRESULT (*hitTest)(void* user, int x, int y);

    /* WM_DESTROY, before the platform drops the window. Returns 1 when this was
     * the last shell window: the platform then posts the quit message. */
    int (*destroying)(void* user);
} ShellPlatformOps;

/* Register the shell window class once per process. 1 = ready. */
int platformClassRegister(HINSTANCE instance);

/* Create a shell window for `ops`. Returns NULL and logs on failure. */
HWND platformWindowCreate(const ShellPlatformOps* ops, const char* title,
                          int width, int height);

void  platformWindowShow(HWND hwnd, int show);
void  platformWindowInvalidate(HWND hwnd);

/* DWM frame + maximized region: the two window-manager calls the shell still
 * triggers from its DPI/size handlers. */
void  platformWindowApplyFrame(HWND hwnd);
void  platformWindowUpdateRegion(HWND hwnd);

/* Resize hit-test thickness for this window's DPI (WM_NCHITTEST decides with
 * it; the chrome keeps the same number for its own frame padding). */
int   platformFrameBorder(HWND hwnd);

/* Headless dumps (AGB_TEST_CHROME_SHOT / AGB_TEST_SHELL_DUMP): chrome only, or
 * chrome + page + overlays, into a PNG. */
void  platformWindowDump(HWND hwnd, const char* path, int withLayers);

/* The business object behind a window (NULL for anything this layer did not
 * create, e.g. the menu/dialog popups). */
void* platformWindowUser(HWND hwnd);

#endif /* AGAVE_PLATFORM_WIN32_H */
