/*
 * null_view.c - nullengine.dll: NullEngineOps, a complete AgaveWebView with no
 * engine behind it, built as its own DLL.
 *
 * Two jobs:
 *
 *   1. Keep the shell developable without miniblink. Every op answers what the
 *      interface promises (a URL, a title, a finished load, a paint), so tab,
 *      address-bar, find, zoom and overlay paths run their real code.
 *   2. Be a readable reference for whoever writes the next engine. The page
 *      surface is a "Null View" panel that lists, newest last, every call the
 *      shell made into the view API (navigate / eval / post_message / search /
 *      zoom / set_rect / focus ...). Point the shell at this backend and the
 *      screen shows the call sequence your engine has to serve.
 *
 * The DLL owns its framebuffer: a DIB of the view's size that every state change
 * renders into, and paint_to() blits into the host's DC. No window, no network,
 * no DOM. The shell only sees the AgaveViewOps table this DLL exports
 * (agave_view_ops), so a backend is decoupled the same way the engine is.
 */

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "agave_webview.h"

#define NV_LOG_LINES 20
#define NV_LOG_CHARS 160

/* ------------------------------------------------------------------------- */
/* logging                                                                   */
/* ------------------------------------------------------------------------- */

/* The DLL cannot use the shell's logger; the shell exports the log path through
 * AGB_LOG_FILE so both write the same file (scripts filter on the pid). */
static void nvStamp(char* out, size_t cap)
{
    SYSTEMTIME st;

    if (!out || cap == 0)
        return;

    GetLocalTime(&st);
    _snprintf(out, cap, "%02u:%02u:%02u.%03u",
              (unsigned)st.wHour, (unsigned)st.wMinute,
              (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
    out[cap - 1] = 0;
}

static void nvLog(const char* fmt, ...)
{
    char stamp[16];
    char text[1024];
    char line[1200];
    char path[MAX_PATH];
    va_list args;
    FILE* file;

    va_start(args, fmt);
    _vsnprintf(text, sizeof(text) - 1, fmt, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;

    nvStamp(stamp, sizeof(stamp));
    _snprintf(line, sizeof(line) - 1, "[null] %s %s (pid=%lu)\n", stamp, text,
              (unsigned long)GetCurrentProcessId());
    line[sizeof(line) - 1] = 0;

    OutputDebugStringA(line);

    /* Win32, not getenv: the host sets this with SetEnvironmentVariable, which
     * the CRT's private copy would not see. */
    path[0] = 0;
    if (GetEnvironmentVariableA("AGB_LOG_FILE", path, (DWORD)sizeof(path)) == 0)
        return;

    file = fopen(path, "a");

    if (!file)
        return;

    fputs(line, file);
    fclose(file);
}

/* ------------------------------------------------------------------------- */
/* view state                                                                */
/* ------------------------------------------------------------------------- */

typedef struct NullView {
    AgaveWebViewCallback cb;
    void* user;

    int x, y;
    int width, height;
    int visible;
    int zoom;         /* percent */
    int deviceScale;  /* percent */
    int hasFrame;
    int docReady;

    char url[2048];
    char title[256];

    /* "shell -> engine" trace, rendered on the page surface. */
    char calls[NV_LOG_LINES][NV_LOG_CHARS];
    int  callCount;

    /* Owned framebuffer. Recreated when the view size changes. */
    HDC     fbDc;
    HBITMAP fbBitmap;
    HGDIOBJ fbOld;
    int     fbW;
    int     fbH;
    int     fbDirty;
    int     inPaint;     /* paint_to is drawing: its own trace line is not damage */

    /* Timestamped call counters shown on the surface: they make it obvious
     * whether input sits dirty waiting for paint_to, or paint_to runs clean. */
    unsigned inputEvents;
    unsigned paintCalls;
    unsigned renders;
    char     lastInput[16];
    char     lastPaint[16];

    const ShellHost* host;   /* shell services, may be NULL */
} NullView;

static void nv_note(NullView* v, const char* fmt, ...)
{
    char stamp[16];
    char text[NV_LOG_CHARS];
    va_list args;
    int slot;
    int wasDirty;

    if (!v || !fmt)
        return;

    va_start(args, fmt);
    _vsnprintf(text, sizeof(text) - 1, fmt, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;

    nvStamp(stamp, sizeof(stamp));
    slot = v->callCount % NV_LOG_LINES;
    _snprintf(v->calls[slot], NV_LOG_CHARS, "%s %s", stamp, text);
    v->calls[slot][NV_LOG_CHARS - 1] = 0;
    v->callCount++;

    wasDirty = v->fbDirty;
    v->fbDirty = 1;

    /* Every call is also traced to the shared log with the same timestamp. */
    nvLog("call %s", text);

    /* Notify the host once per dirty->repaint cycle; input that arrives while
     * already dirty just merges into the pending frame. The trace line written
     * by paint_to() itself must not ask for another paint. */
    if (!wasDirty && !v->inPaint && v->cb.on_damage)
        v->cb.on_damage((AgaveWebView*)v, 0, 0, v->width, v->height, v->user);
}

static void nvRecordInput(NullView* v)
{
    if (!v)
        return;

    v->inputEvents++;
    nvStamp(v->lastInput, sizeof(v->lastInput));
}

static const char* nv_call_at(const NullView* v, int index)
{
    int first;

    if (!v || index < 0 || index >= NV_LOG_LINES)
        return "";

    first = v->callCount > NV_LOG_LINES ? v->callCount - NV_LOG_LINES : 0;

    return v->calls[(first + index) % NV_LOG_LINES];
}

static int nv_call_lines(const NullView* v)
{
    return v->callCount < NV_LOG_LINES ? v->callCount : NV_LOG_LINES;
}

/* ------------------------------------------------------------------------- */
/* framebuffer                                                               */
/* ------------------------------------------------------------------------- */

static void nvFramebufferFree(NullView* v)
{
    if (!v)
        return;

    if (v->fbDc) {
        if (v->fbOld)
            SelectObject(v->fbDc, v->fbOld);
        DeleteDC(v->fbDc);
    }
    if (v->fbBitmap)
        DeleteObject(v->fbBitmap);

    v->fbDc = NULL;
    v->fbBitmap = NULL;
    v->fbOld = NULL;
    v->fbW = 0;
    v->fbH = 0;
    v->fbDirty = 1;
}

static int nvFramebufferEnsure(NullView* v)
{
    BITMAPINFO info;
    HDC screen;

    if (!v)
        return 0;

    if (v->fbDc && v->fbW == v->width && v->fbH == v->height)
        return 1;

    nvFramebufferFree(v);

    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = v->width;
    info.bmiHeader.biHeight = -v->height;   /* top-down: same rows as paint_to */
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    screen = GetDC(NULL);
    v->fbDc = CreateCompatibleDC(screen);
    v->fbBitmap = CreateDIBSection(v->fbDc, &info, DIB_RGB_COLORS, NULL, NULL, 0);
    ReleaseDC(NULL, screen);

    if (!v->fbDc || !v->fbBitmap) {
        nvFramebufferFree(v);
        return 0;
    }

    v->fbOld = SelectObject(v->fbDc, v->fbBitmap);
    v->fbW = v->width;
    v->fbH = v->height;
    v->fbDirty = 1;

    return 1;
}

/* ------------------------------------------------------------------------- */
/* surface painting (into the owned framebuffer)                             */
/* ------------------------------------------------------------------------- */

static void nvText(HDC dc, HFONT font, int x, int y, int w, int h, COLORREF color,
                   const char* utf8, int align)
{
    wchar_t wide[512];
    RECT box;
    HGDIOBJ old;

    if (!utf8 || !utf8[0])
        return;

    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, 512) <= 0)
        return;

    box.left = x;
    box.top = y;
    box.right = x + w;
    box.bottom = y + h;

    old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, wide, -1, &box, DT_SINGLELINE | DT_VCENTER | align | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void nvRender(NullView* v)
{
    HDC dc;
    RECT box;
    HBRUSH brush;
    HFONT titleFont;
    HFONT bodyFont;
    HFONT codeFont;
    int x;
    int y;
    int line;
    int lines;
    char meta[300];

    if (!v || !nvFramebufferEnsure(v))
        return;

    dc = v->fbDc;

    box.left = 0;
    box.top = 0;
    box.right = v->width;
    box.bottom = v->height;
    brush = CreateSolidBrush(RGB(31, 36, 48));
    if (brush) {
        FillRect(dc, &box, brush);
        DeleteObject(brush);
    }

    box.left = 0;
    box.top = 0;
    box.right = 6;
    box.bottom = v->height;
    brush = CreateSolidBrush(RGB(255, 138, 61));
    if (brush) {
        FillRect(dc, &box, brush);
        DeleteObject(brush);
    }

    titleFont = CreateFontW(-28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    bodyFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    codeFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    x = 28;
    y = 22;

    nvText(dc, titleFont, x, y, v->width - 2 * x, 40, RGB(255, 255, 255),
           "Null View", DT_LEFT);
    y += 44;

    nvText(dc, bodyFont, x, y, v->width - 2 * x, 24, RGB(168, 178, 196),
           "NullEngineOps (nullengine.dll) - no engine behind this surface. Every "
           "line below is a call the shell made into the view API, newest last.",
           DT_LEFT);
    y += 34;

    _snprintf(meta, sizeof(meta), "url  %s", v->url[0] ? v->url : "(none)");
    nvText(dc, codeFont, x, y, v->width - 2 * x, 22, RGB(226, 232, 240), meta,
           DT_LEFT);
    y += 24;

    _snprintf(meta, sizeof(meta),
              "view %dx%d   zoom %d%%   scale %d%%   visible %d   doc %d",
              v->width, v->height, v->zoom, v->deviceScale, v->visible,
              v->docReady);
    nvText(dc, codeFont, x, y, v->width - 2 * x, 22, RGB(148, 163, 184), meta,
           DT_LEFT);
    y += 24;

    _snprintf(meta, sizeof(meta),
              "paint_to %u (render %u) last %s  dirty %d   input %u last %s",
              v->paintCalls, v->renders,
              v->lastPaint[0] ? v->lastPaint : "-", v->fbDirty,
              v->inputEvents,
              v->lastInput[0] ? v->lastInput : "-");
    nvText(dc, codeFont, x, y, v->width - 2 * x, 22, RGB(148, 163, 184), meta,
           DT_LEFT);
    y += 26;

    nvText(dc, codeFont, x, y, v->width - 2 * x, 20, RGB(255, 138, 61),
           "shell -> engine", DT_LEFT);
    y += 22;

    lines = nv_call_lines(v);

    for (line = 0; line < lines && y + 20 < v->height - 12; ++line) {
        nvText(dc, codeFont, x, y, v->width - 2 * x, 20,
               line == lines - 1 ? RGB(255, 255, 255) : RGB(196, 204, 218),
               nv_call_at(v, line), DT_LEFT);
        y += 20;
    }

    if (titleFont)
        DeleteObject(titleFont);
    if (bodyFont)
        DeleteObject(bodyFont);
    if (codeFont)
        DeleteObject(codeFont);

    v->fbDirty = 0;
}

/* ------------------------------------------------------------------------- */
/* lifetime                                                                  */
/* ------------------------------------------------------------------------- */

static NullView* nv_create_common(void* parent, int x, int y, int width,
                                  int height,
                                  const AgaveWebViewCallback* callbacks,
                                  void* user)
{
    NullView* v = (NullView*)calloc(1, sizeof(*v));

    (void)parent;

    if (!v)
        return NULL;

    if (callbacks)
        v->cb = *callbacks;

    v->user = user;
    v->x = x;
    v->y = y;
    v->width = width < 1 ? 1 : width;
    v->height = height < 1 ? 1 : height;
    v->visible = 1;
    v->zoom = 100;
    v->deviceScale = 100;
    v->hasFrame = 1;

    nvLog("null engine: create view=%p %dx%d", (void*)v, v->width, v->height);
    nv_note(v, "create %dx%d", v->width, v->height);

    return v;
}

static AgaveWebView* nv_create(void* parent, int x, int y, int width, int height,
                               const AgaveWebViewCallback* callbacks, void* user)
{
    return (AgaveWebView*)nv_create_common(parent, x, y, width, height, callbacks,
                                           user);
}

static void nv_destroy(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    nvLog("null engine: destroy view=%p", (void*)v);
    nvFramebufferFree(v);
    free(v);
}

static AgaveWebView* nv_create_popup(AgaveWebView* from, const char* url)
{
    NullView* src = (NullView*)from;
    NullView* v;

    if (!src)
        return NULL;

    v = nv_create_common(NULL, 0, 0, src->width, src->height, &src->cb, src->user);

    if (!v)
        return NULL;

    if (url && url[0]) {
        _snprintf(v->url, sizeof(v->url), "%s", url);
        _snprintf(v->title, sizeof(v->title), "%s", url);
    }

    nv_note(v, "create_popup %s", url ? url : "");

    return (AgaveWebView*)v;
}

static void nv_set_user(AgaveWebView* view, void* user)
{
    NullView* v = (NullView*)view;

    if (v)
        v->user = user;
}

static void nv_set_rect(AgaveWebView* view, int x, int y, int width, int height)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    v->x = x;
    v->y = y;
    v->width = width < 1 ? 1 : width;
    v->height = height < 1 ? 1 : height;

    nv_note(v, "set_rect %d,%d %dx%d", x, y, v->width, v->height);
}

static void* nv_hwnd(AgaveWebView* view)
{
    /* No window: the shell paints this surface itself and there is nothing to
     * forward input to. */
    (void)view;
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* navigation                                                                */
/* ------------------------------------------------------------------------- */

static void nv_deliver_load(NullView* v)
{
    if (!v)
        return;

    v->docReady = 1;
    v->hasFrame = 1;

    if (v->cb.on_url)
        v->cb.on_url((AgaveWebView*)v, v->url, v->user);
    if (v->cb.on_title)
        v->cb.on_title((AgaveWebView*)v, v->title, v->user);
    if (v->cb.on_progress)
        v->cb.on_progress((AgaveWebView*)v, 100, 1, v->user);
}

static void nv_navigate(AgaveWebView* view, const char* url)
{
    NullView* v = (NullView*)view;

    if (!v || !url || !url[0])
        return;

    _snprintf(v->url, sizeof(v->url), "%s", url);
    _snprintf(v->title, sizeof(v->title), "%s", url);

    nvLog("null engine: navigate %s", v->url);
    nv_note(v, "navigate %s", v->url);

    nv_deliver_load(v);
}

static void nv_load_html(AgaveWebView* view, const char* html, const char* base_url)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    if (base_url && base_url[0])
        _snprintf(v->url, sizeof(v->url), "%s", base_url);
    _snprintf(v->title, sizeof(v->title), "%s",
              base_url && base_url[0] ? base_url : "inline html");

    nvLog("null engine: load_html %d bytes url=%s",
          html ? (int)strlen(html) : 0, v->url);
    nv_note(v, "load_html %d bytes", html ? (int)strlen(html) : 0);

    nv_deliver_load(v);
}

static void nv_back(AgaveWebView* view)
{
    nv_note((NullView*)view, "back");
}

static void nv_forward(AgaveWebView* view)
{
    nv_note((NullView*)view, "forward");
}

static void nv_reload(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    nvLog("null engine: reload %s", v->url);
    nv_note(v, "reload %s", v->url);
    nv_deliver_load(v);
}

static void nv_reload_hard(AgaveWebView* view)
{
    nv_note((NullView*)view, "reload_hard");
    nv_reload(view);
}

static void nv_interrupt(AgaveWebView* view)
{
    nv_note((NullView*)view, "interrupt");
}

static int nv_busy(AgaveWebView* view, int minMs)
{
    (void)view;
    (void)minMs;
    return 0;   /* nothing can be busy without a script engine */
}

static void nv_stop(AgaveWebView* view)
{
    nv_note((NullView*)view, "stop");
}

/* ------------------------------------------------------------------------- */
/* page commands (all impossible without a DOM)                              */
/* ------------------------------------------------------------------------- */

static int nv_eval(AgaveWebView* view, const char* script)
{
    nv_note((NullView*)view, "eval %d bytes", script ? (int)strlen(script) : 0);
    return 0;
}

static int nv_editor_command(AgaveWebView* view, const char* command)
{
    nv_note((NullView*)view, "editor_command %s", command ? command : "");
    return 0;
}

static int nv_fetch(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done,
                    void* user)
{
    (void)done;
    (void)user;
    nv_note((NullView*)view, "fetch %s", url ? url : "");
    return 0;
}

static int nv_post_message(AgaveWebView* view, const char* message)
{
    nv_note((NullView*)view, "post_message %d bytes",
            message ? (int)strlen(message) : 0);
    return 0;   /* no page to receive it */
}

static int nv_has_document(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v && v->docReady ? 1 : 0;
}

static int nv_search(AgaveWebView* view, const char* text, int forward,
                     int case_sensitive)
{
    NullView* v = (NullView*)view;

    (void)case_sensitive;

    if (!v || !text || !text[0])
        return 0;

    nvLog("null engine: search '%s'", text);
    nv_note(v, "search '%s' %s", text, forward >= 0 ? "forward" : "backward");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* geometry / presentation                                                   */
/* ------------------------------------------------------------------------- */

static void nv_set_zoom(AgaveWebView* view, int percent)
{
    NullView* v = (NullView*)view;

    if (v && percent > 0) {
        v->zoom = percent;
        nv_note(v, "set_zoom %d%%", percent);
    }
}

static int nv_zoom(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v ? v->zoom : 100;
}

static void nv_set_resize_edge(AgaveWebView* view, int pixels)
{
    nv_note((NullView*)view, "set_resize_edge %d", pixels);
}

static void nv_set_device_scale(AgaveWebView* view, int percent)
{
    NullView* v = (NullView*)view;

    if (v && percent > 0) {
        v->deviceScale = percent;
        nv_note(v, "set_device_scale %d%%", percent);
    }
}

static int nv_device_scale(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v ? v->deviceScale : 100;
}

static void nv_set_visible(AgaveWebView* view, int visible)
{
    NullView* v = (NullView*)view;

    if (v) {
        v->visible = visible ? 1 : 0;
        nv_note(v, "set_visible %d", v->visible);
    }
}

static void nv_request_frame(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (v) {
        v->hasFrame = 1;
        nv_note(v, "request_frame");
    }
}

static int nv_has_frame(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v ? v->hasFrame : 0;
}

static const char* nv_url(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v ? v->url : "";
}

static const char* nv_title(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    return v ? v->title : "";
}

/* Blit the owned framebuffer into the host's DC. This is the only way the shell
 * sees page pixels, which is exactly the contract a real backend has to meet. */
static int nv_paint_to(AgaveWebView* view, void* hdc, int width, int height)
{
    NullView* v = (NullView*)view;
    HDC dc = (HDC)hdc;
    int w;
    int h;

    if (!v || !dc || width < 1 || height < 1)
        return 0;

    v->paintCalls++;
    nvStamp(v->lastPaint, sizeof(v->lastPaint));

    if (v->fbDirty) {
        v->renders++;
        v->inPaint = 1;
        nv_note(v, "paint_to render %dx%d fb=%dx%d", width, height,
                v->fbW, v->fbH);
        v->fbDirty = 0;
        nvRender(v);
        v->inPaint = 0;
    }

    if (!v->fbDc || !v->fbBitmap)
        return 0;

    w = width < v->fbW ? width : v->fbW;
    h = height < v->fbH ? height : v->fbH;

    BitBlt(dc, 0, 0, w, h, v->fbDc, 0, 0, SRCCOPY);

    return 1;
}

/* ------------------------------------------------------------------------- */
/* focus / input                                                             */
/* ------------------------------------------------------------------------- */

static void nv_set_focus(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    nv_note(v, "set_focus");
    if (v->cb.on_focus)
        v->cb.on_focus((AgaveWebView*)v, 1, v->user);
}

static void nv_kill_focus(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    nv_note(v, "kill_focus");
    if (v->cb.on_focus)
        v->cb.on_focus((AgaveWebView*)v, 0, v->user);
}

static int nv_context_command(AgaveWebView* view, int item_id)
{
    nv_note((NullView*)view, "context_command %d", item_id);
    return 0;
}

static void nv_set_input_capture(AgaveWebView* view, int enabled,
                                 AgaveWebViewInputFn fn, void* user)
{
    (void)fn;
    (void)user;
    nv_note((NullView*)view, "set_input_capture %d", enabled ? 1 : 0);
}

static void nv_set_probe_modifiers(unsigned modifiers)
{
    (void)modifiers;
}

/* Input forwarding (ABI 3). This backend has no page and no window: it records
 * the events so the surface shows what a real engine would be handed. */
static int nv_input_mouse(AgaveWebView* view, unsigned msg, int x, int y,
                          unsigned keys, unsigned mods, int wheel)
{
    NullView* v = (NullView*)view;

    if (!v)
        return 0;

    nvRecordInput(v);
    nv_note(v, "input_mouse msg=0x%x %d,%d keys=0x%x mods=0x%x wheel=%d",
            msg, x, y, keys, mods, wheel);
    return 1;
}

static void nv_input_key(AgaveWebView* view, unsigned msg, unsigned vk, unsigned mods)
{
    NullView* v = (NullView*)view;

    if (v) {
        nvRecordInput(v);
        nv_note(v, "input_key msg=0x%x vk=0x%x mods=0x%x", msg, vk, mods);
    }
}

static int nv_input_ime(AgaveWebView* view, void* owner, unsigned msg, unsigned wp,
                        long lp)
{
    NullView* v = (NullView*)view;

    if (!v)
        return 0;

    nvRecordInput(v);
    nv_note(v, "input_ime msg=0x%x wp=0x%x lp=0x%lx owner=%p", msg, wp, lp, owner);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* history / configuration                                                   */
/* ------------------------------------------------------------------------- */

static int nv_can_back(AgaveWebView* view)
{
    (void)view;
    return 0;
}

static int nv_can_forward(AgaveWebView* view)
{
    (void)view;
    return 0;
}

static void nv_set_user_agent(AgaveWebView* view, const char* user_agent)
{
    nv_note((NullView*)view, "set_user_agent %d bytes",
            user_agent ? (int)strlen(user_agent) : 0);
}

static void nv_set_download_dir(AgaveWebView* view, const char* directory)
{
    nv_note((NullView*)view, "set_download_dir %d bytes",
            directory ? (int)strlen(directory) : 0);
}

static void nv_cancel_download(AgaveWebView* view, int id)
{
    nv_note((NullView*)view, "cancel_download %d", id);
}

static void nv_set_log(const char* path_or_null)
{
    (void)path_or_null;   /* the shell exports AGB_LOG_FILE instead */
}

static void nv_set_profile_dir(const char* utf8_dir)
{
    (void)utf8_dir;
}

static void nv_shutdown(void)
{
}

/* NullEngineOps has no page and calls nothing, but it still receives the host
 * table: that is what makes it a full backend rather than a special case. */
static void nv_set_host(AgaveWebView* view, const ShellHost* host)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    v->host = host;
    nv_note(v, "set_host %s", host ? "attached" : "detached");
}

/* ------------------------------------------------------------------------- */
/* export                                                                    */
/* ------------------------------------------------------------------------- */

static const AgaveViewOps kNullViewOps = {
    nv_create,
    nv_destroy,
    nv_create_popup,
    nv_set_user,
    nv_set_rect,
    nv_hwnd,
    nv_navigate,
    nv_load_html,
    nv_back,
    nv_forward,
    nv_reload,
    nv_reload_hard,
    nv_interrupt,
    nv_busy,
    nv_stop,
    nv_eval,
    nv_editor_command,
    nv_fetch,
    nv_set_zoom,
    nv_zoom,
    nv_set_resize_edge,
    nv_set_device_scale,
    nv_device_scale,
    nv_set_visible,
    nv_request_frame,
    nv_has_frame,
    nv_url,
    nv_title,
    nv_paint_to,
    nv_set_focus,
    nv_kill_focus,
    nv_context_command,
    nv_set_input_capture,
    nv_set_probe_modifiers,
    nv_post_message,
    nv_has_document,
    nv_search,
    nv_can_back,
    nv_can_forward,
    nv_set_user_agent,
    nv_set_download_dir,
    nv_cancel_download,
    nv_set_log,
    nv_set_profile_dir,
    nv_shutdown,
    nv_set_host,
    nv_input_mouse,
    nv_input_key,
    nv_input_ime,
};

AGW_BACKEND_API const AgaveViewOps* agave_view_ops(void)
{
    return &kNullViewOps;
}

/* No dependencies: everything this backend needs is in this file.
 * AGB_TEST_BACKEND_DEPS_FAIL makes it report a missing dependency so the host's
 * fallback path can be exercised headlessly (a real backend cannot fake that). */
static int nv_check_deps(const char* base_dir, char* err, int err_size)
{
    (void)base_dir;

    if (getenv("AGB_TEST_BACKEND_DEPS_FAIL")) {
        if (err && err_size > 0) {
            _snprintf(err, (size_t)err_size - 1, "forced failure for tests");
            err[err_size - 1] = 0;
        }
        return 0;
    }

    return 1;
}

static const AgaveBackendInfo kNullInfo = {
    sizeof(AgaveBackendInfo),
    AGW_ABI_VERSION,
    "null",
    "Null engine (no pages)",
    "1.0",
    AGW_CAP_ZOOM | AGW_CAP_SEARCH | AGW_CAP_DAMAGE | AGW_CAP_CURSOR,
    nv_check_deps
};

AGW_BACKEND_API const AgaveBackendInfo* agave_backend_info(void)
{
    return &kNullInfo;
}
