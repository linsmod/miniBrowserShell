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

#include "ui_event.h"
#include "ui_paint.h"
#include "ui_theme.h"
#include "ui_widgets.h"   /* UiCursor */

/* Opaque per-window platform state (paint cache, callback table). */
typedef struct ShellPlatform ShellPlatform;

/* The view ABI still speaks Win32 (agave_webview.h, ABI 3: `msg` is a WM_* id
 * and `keys` the MK_* mask). Translation in that direction belongs here too, so
 * the shell only ever says "this pointer event, for a view". */
typedef struct {
    unsigned msg;   /* WM_* the view API expects */
    unsigned keys;  /* MK_* mask the message would carry */
    int      wheel; /* WM_MOUSEWHEEL delta, 0 for the other messages */
} PlatformViewPointer;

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

    /* Pointer input, already translated: shell client coordinates, business
     * kinds, modifiers and held buttons read off the message. Mouse-leave
     * tracking, coordinate spaces and WM_CAPTURECHANGED stay on this side.
     * Returns 1 when the shell consumed the event (the platform then skips
     * DefWindowProc, exactly like the old single window procedure). */
    int (*pointer)(void* user, HWND hwnd, const UiPointerEvent* event);

    /* Pointer capture, business half: the shell decides *when* it has to keep
     * receiving moves after a press left the window (a chrome drag, a page
     * selection) and calls platformWindowCapture; this side only reports that
     * someone else took it, so moves stop being a drag. */
    void (*captureLost)(void* user);

    /* The cursor over a client point, already translated (P4b): the shell
     * answers the shape (ui_widgets.h, UiCursor) from its chrome parts; this
     * layer picks the system cursor. WM_SETCURSOR, GetCursorPos and the
     * ScreenToClient stay on this side. DEFAULT leaves the cursor alone. */
    int (*cursor)(void* user, HWND hwnd, int x, int y);

    /* A timer armed with platformTimerStart on this window: the id is the one
     * the shell passed. The platform translates WM_TIMER into this and never
     * lets the message reach `message`; 1 = consumed. */
    int (*tick)(void* user, HWND hwnd, unsigned id);

    /* Messages this layer does not own yet: WM_COMMAND, posted app messages,
     * the remaining activation/DPI branches. Returns 1 when the shell consumed
     * the message (the platform then skips DefWindowProc). */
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

/* Pointer capture: on = SetCapture, off = ReleaseCapture (only when it is
 * ours). `on` is set while a press that has to keep receiving moves leaves the
 * client area; the shell decides when, this layer does the window call. */
void  platformWindowCapture(HWND hwnd, int on);

/* DWM frame + maximized region: the two window-manager calls the shell still
 * triggers from its DPI/size handlers. */
void  platformWindowApplyFrame(HWND hwnd);
void  platformWindowUpdateRegion(HWND hwnd);

/* WM_DPICHANGED's suggested rectangle: unpack the LPARAM and move/resize the
 * window accordingly (the OS picked the position; the shell only re-lays out
 * afterwards). */
void  platformWindowApplySuggestedRect(HWND hwnd, LPARAM lp);

/* Set the system cursor for a shape (UiCursor, ui_widgets.h) right now - for
 * the rare case the cursor must change outside WM_SETCURSOR (inspect mode's
 * cross). DEFAULT restores the class cursor. */
void  platformCursorApply(int shape);

/* IME (P4c): one composition message -> a UiImePhase (ui_event.h) plus the
 * UTF-8 composition text. Answers 1 when the shell must dispatch something
 * (possibly an empty change); *committed says result vs. live preview. The
 * anchor places the candidate window at a screen point of the context owner. */
int   platformImeEvent(HWND hwnd, UINT message, LPARAM flags,
                       char* utf8, size_t cap, int* phase, int* committed);
void  platformImeAnchor(HWND hwnd, int screen_x, int screen_y);

/* Popup carrier (P4d, design-platform-boundary.md §7): a popup is content, not
 * a window. The component paints an ARGB surface and answers already-translated
 * business events; this is the reusable owned popup window that puts it on
 * screen. It never learns which component it is showing, so the same component
 * can later move onto another carrier (an overlay layer) unchanged. */
typedef struct UiPopupOps {
    void* user;
    int  (*pointer)(void* user, const UiPointerEvent* event); /* 1 = consumed */
    int  (*key)(void* user, const UiKeyEvent* event);
    void (*activate)(void* user, int active);   /* foreground gained/lost */
    void (*captureLost)(void* user);            /* an outside click took it */
    /* Any WM_TIMER the orchestration armed on this window (platformTimerStart),
     * with the id it passed. This is how an animated component gets its clock
     * without owning a window. */
    void (*tick)(void* user, unsigned id);
    void (*appMessage)(void* user, unsigned id, WPARAM wp, LPARAM lp);
} UiPopupOps;

HWND platformPopupCreate(const UiPopupOps* ops, HWND owner, int x, int y,
                         int w, int h);
/* Same, with the extra ex-style a component needs (the tab search is
 * WS_EX_NOACTIVATE: it never takes the keyboard, the shell keeps it). */
HWND platformPopupCreateEx(const UiPopupOps* ops, HWND owner, int x, int y,
                           int w, int h, unsigned ex_style);
void platformPopupDestroy(HWND hwnd);
void platformPopupShow(HWND hwnd, int on);      /* SW_SHOWNOACTIVATE / hide */
/* Move/resize without showing or activating: a carrier kept alive between
 * openings is placed again before it is shown. */
void platformPopupPlace(HWND hwnd, int x, int y, int w, int h);
void platformPopupCapture(HWND hwnd, int on);
void platformPopupFocus(HWND hwnd);
HWND platformPopupFocusSave(void);              /* GetFocus() before showing */
void platformPopupFocusRestore(HWND hwnd);

/* The ARGB (32bpp top-down premultiplied) surface; the component paints it and
 * calls Present with the surface's screen position. Surface memory lives in
 * the carrier and is reused while the size matches. */
int  platformPopupSurface(HWND hwnd, int w, int h, void** bits);
void platformPopupPresent(HWND hwnd, int x, int y, int w, int h);

/* Work area of the monitor a screen point falls on (where a popup may open). */
UiRect platformWorkAreaAt(int x, int y);

/* Work area of the monitor a window is on - the foreground window when `hwnd`
 * is NULL. Where a centered popup (the dialog) opens. */
UiRect platformWorkAreaForWindow(HWND hwnd);

/* Timers: the only place SetTimer/KillTimer is called. The shell's window and
 * the popup carriers still receive WM_TIMER themselves (main.c's switch and
 * UiPopupOps::tick); turning that message into ShellPlatformOps::tick is P5. */
int  platformTimerStart(HWND hwnd, unsigned id, unsigned ms);
void platformTimerStop(HWND hwnd, unsigned id);

/* The system caret blink interval in ms (530 when the system reports none),
 * for components that blink their own caret. */
unsigned platformCaretBlinkMs(void);

/* Resize hit-test thickness for this window's DPI (WM_NCHITTEST decides with
 * it; the chrome keeps the same number for its own frame padding). */
int   platformFrameBorder(HWND hwnd);

/* Headless dumps (AGB_TEST_CHROME_SHOT / AGB_TEST_SHELL_DUMP): chrome only, or
 * chrome + page + overlays, into a PNG. */
void  platformWindowDump(HWND hwnd, const char* path, int withLayers);

/* The business object behind a window (NULL for anything this layer did not
 * create, e.g. the menu/dialog popups). */
void* platformWindowUser(HWND hwnd);

/* Client point -> screen point (the popups the chrome opens are positioned in
 * screen coordinates). */
void platformClientToScreen(HWND hwnd, int* x, int* y);

/* Clipboard (P4): the shell only ever moves UTF-8 text; CF_UNICODETEXT, the
 * conversion and the open/close happen here. `bytes` < 0 means "the whole
 * NUL-terminated string". Get answers the bytes copied (0 = nothing there or
 * too small) and always NUL-terminates. */
int platformClipboardSet(HWND owner, const char* utf8, int bytes);
int platformClipboardGet(HWND owner, char* utf8, size_t cap);

/* The view-side shape of a pointer event (see PlatformViewPointer). Returns 0
 * when the event has no view message (a leave, or an unknown kind). */
int  platformPointerToView(const UiPointerEvent* event, PlatformViewPointer* out);

/* Headless input (test capability, docs/task-platform-boundary.md): post the
 * messages the OS would post for this event, so the app sees exactly what a
 * real click produces - through the same translation. Inert unless a test
 * calls it; it never reads business state. */
void platformWindowPostPointer(HWND hwnd, const UiPointerEvent* event);

/* The same shape for a key: message id plus virtual key (or the code unit of a
 * typed message). */
typedef struct {
    unsigned msg;   /* WM_KEYDOWN / WM_KEYUP / WM_CHAR (+ the SYS variants) */
    unsigned vk;
} PlatformViewKey;

/* Keyboard (P3b). `platformKeyEvent` answers 1 for every key message and fills
 * the business event; `platformKeyToView` maps it back for the view ABI. The
 * mapping is lossless both ways because UiKey is the *physical* key: NumpadAdd
 * stays NumpadAdd, and a key with no business use (F13, media) still has one. */
int  platformKeyEvent(UINT msg, WPARAM wp, LPARAM lp, UiKeyEvent* out);
int  platformKeyToView(const UiKeyEvent* event, PlatformViewKey* out);

/* Headless keys: `key == UI_KEY_NONE` with `typed` posts the character. */
void platformWindowPostKey(HWND hwnd, const UiKeyEvent* event);

/* Test hook: report `mods` instead of the real keyboard state for the events
 * that follow (`on` = 0 restores GetKeyState). Inert until called. */
void platformModifiersForce(unsigned mods, int on);

/* 1 when the key table is complete and unambiguous: every UiKey below
 * UI_KEY__COUNT has exactly one virtual key and no two share one. Locked by
 * --ui-shot so a missing row cannot ship silently. */
int  platformKeyModelOk(void);

#endif /* AGAVE_PLATFORM_WIN32_H */
