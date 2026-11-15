/*
 * null_view.c - NullEngineOps: a complete AgaveWebView with no engine behind it.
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
 *      screen tells you the exact call sequence your engine has to serve.
 *
 * No window, no network, no DOM. The shell paints this surface itself (the view
 * is a layer for a backend that has no page window), which is also the shape the
 * compositor wants for a second engine.
 */

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>

#include "agave_webview.h"
#include "agb_log.h"
#include "view_ops.h"

#define NV_LOG_LINES 14
#define NV_LOG_CHARS 128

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
    int  callCount;   /* total recorded (may exceed NV_LOG_LINES) */
} NullView;

/* --- call trace ---------------------------------------------------------- */

static void nv_note(NullView* v, const char* fmt, ...)
{
    char text[NV_LOG_CHARS];
    va_list args;
    int slot;

    if (!v || !fmt)
        return;

    va_start(args, fmt);
    _vsnprintf(text, sizeof(text) - 1, fmt, args);
    va_end(args);
    text[sizeof(text) - 1] = 0;

    slot = v->callCount % NV_LOG_LINES;
    _snprintf(v->calls[slot], NV_LOG_CHARS, "%s", text);
    v->calls[slot][NV_LOG_CHARS - 1] = 0;
    v->callCount++;
}

/* Oldest -> newest, so the newest call sits at the bottom of the panel. */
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

/* --- lifetime ------------------------------------------------------------ */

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

    agbLog(AGB_LOG_SHELL, "null engine: create view=%p %dx%d (pid=%lu)", (void*)v,
           v->width, v->height, (unsigned long)GetCurrentProcessId());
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

    agbLog(AGB_LOG_SHELL, "null engine: destroy view=%p (pid=%lu)", (void*)v,
           (unsigned long)GetCurrentProcessId());

    free(v);
}

/* A popup (target=_blank / window.open) is just another null view: the shell
 * turns it into a tab, and that path is worth exercising without an engine. */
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

/* --- navigation ---------------------------------------------------------- */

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

    agbLog(AGB_LOG_SHELL, "null engine: navigate %s (pid=%lu)", v->url,
           (unsigned long)GetCurrentProcessId());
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

    agbLog(AGB_LOG_SHELL, "null engine: load_html %d bytes url=%s (pid=%lu)",
           html ? (int)strlen(html) : 0, v->url,
           (unsigned long)GetCurrentProcessId());
    nv_note(v, "load_html %d bytes", html ? (int)strlen(html) : 0);

    nv_deliver_load(v);
}

static void nv_back(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    nv_note(v, "back");
}

static void nv_forward(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    nv_note(v, "forward");
}

static void nv_reload(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    if (!v)
        return;

    agbLog(AGB_LOG_SHELL, "null engine: reload %s (pid=%lu)", v->url,
           (unsigned long)GetCurrentProcessId());
    nv_note(v, "reload %s", v->url);
    nv_deliver_load(v);
}

static void nv_reload_hard(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    nv_note(v, "reload_hard");
    nv_reload(view);
}

static void nv_interrupt(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    nv_note(v, "interrupt");
}

static int nv_busy(AgaveWebView* view, int minMs)
{
    (void)view;
    (void)minMs;
    return 0;   /* nothing can be busy without a script engine */
}

static void nv_stop(AgaveWebView* view)
{
    NullView* v = (NullView*)view;

    nv_note(v, "stop");
}

/* --- page commands (all impossible without a DOM) ------------------------ */

static int nv_eval(AgaveWebView* view, const char* script)
{
    NullView* v = (NullView*)view;

    nv_note(v, "eval %d bytes", script ? (int)strlen(script) : 0);
    return 0;
}

static int nv_editor_command(AgaveWebView* view, const char* command)
{
    NullView* v = (NullView*)view;

    nv_note(v, "editor_command %s", command ? command : "");
    return 0;
}

static int nv_fetch(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done,
                    void* user)
{
    NullView* v = (NullView*)view;

    (void)done;
    (void)user;

    nv_note(v, "fetch %s", url ? url : "");
    return 0;
}

static int nv_post_message(AgaveWebView* view, const char* message)
{
    NullView* v = (NullView*)view;

    nv_note(v, "post_message %d bytes", message ? (int)strlen(message) : 0);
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

    agbLog(AGB_LOG_SHELL, "null engine: search '%s' (pid=%lu)", text,
           (unsigned long)GetCurrentProcessId());
    nv_note(v, "search '%s' %s", text, forward >= 0 ? "forward" : "backward");
    return 1;
}

/* --- geometry / presentation -------------------------------------------- */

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
    NullView* v = (NullView*)view;

    nv_note(v, "set_resize_edge %d", pixels);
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

/* --- the page surface ---------------------------------------------------- */

static void nv_text(HDC dc, HFONT font, int x, int y, int w, int h, COLORREF color,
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

static int nv_paint_to(AgaveWebView* view, void* hdc, int width, int height)
{
    NullView* v = (NullView*)view;
    HDC dc = (HDC)hdc;
    RECT box;
    HBRUSH brush;
    HFONT titleFont;
    HFONT bodyFont;
    HFONT codeFont;
    int x;
    int y;
    int line;
    int lines;
    char meta[256];

    if (!v || !dc || width < 1 || height < 1)
        return 0;

    /* Brand background: a distinct, obvious colour, so nobody mistakes this for
     * a real page. */
    box.left = 0;
    box.top = 0;
    box.right = width;
    box.bottom = height;
    brush = CreateSolidBrush(RGB(31, 36, 48));
    if (brush) {
        FillRect(dc, &box, brush);
        DeleteObject(brush);
    }

    /* Accent bar. */
    box.left = 0;
    box.top = 0;
    box.right = 6;
    box.bottom = height;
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

    nv_text(dc, titleFont, x, y, width - 2 * x, 40, RGB(255, 255, 255),
            "Null View", DT_LEFT);
    y += 44;

    nv_text(dc, bodyFont, x, y, width - 2 * x, 24, RGB(168, 178, 196),
            "NullEngineOps - no engine behind this surface. Every line below is a "
            "call the shell made into the view API, newest last.",
            DT_LEFT);
    y += 34;

    _snprintf(meta, sizeof(meta), "url  %s", v->url[0] ? v->url : "(none)");
    nv_text(dc, codeFont, x, y, width - 2 * x, 22, RGB(226, 232, 240), meta,
            DT_LEFT);
    y += 24;

    _snprintf(meta, sizeof(meta), "view %dx%d   zoom %d%%   scale %d%%   visible %d   doc %d",
              v->width, v->height, v->zoom, v->deviceScale, v->visible, v->docReady);
    nv_text(dc, codeFont, x, y, width - 2 * x, 22, RGB(148, 163, 184), meta,
            DT_LEFT);
    y += 30;

    nv_text(dc, codeFont, x, y, width - 2 * x, 20, RGB(255, 138, 61),
            "shell -> engine", DT_LEFT);
    y += 22;

    lines = nv_call_lines(v);

    for (line = 0; line < lines && y + 20 < height - 12; ++line) {
        nv_text(dc, codeFont, x, y, width - 2 * x, 20,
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

    return 1;
}

/* --- focus / input ------------------------------------------------------- */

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
    NullView* v = (NullView*)view;

    nv_note(v, "context_command %d", item_id);
    return 0;
}

static void nv_set_input_capture(AgaveWebView* view, int enabled,
                                 AgaveWebViewInputFn fn, void* user)
{
    NullView* v = (NullView*)view;

    (void)fn;
    (void)user;

    nv_note(v, "set_input_capture %d", enabled ? 1 : 0);
}

static void nv_set_probe_modifiers(unsigned modifiers)
{
    (void)modifiers;
}

/* --- history / configuration -------------------------------------------- */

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
    NullView* v = (NullView*)view;

    nv_note(v, "set_user_agent %d bytes", user_agent ? (int)strlen(user_agent) : 0);
}

static void nv_set_download_dir(AgaveWebView* view, const char* directory)
{
    NullView* v = (NullView*)view;

    nv_note(v, "set_download_dir %d bytes", directory ? (int)strlen(directory) : 0);
}

static void nv_cancel_download(AgaveWebView* view, int id)
{
    NullView* v = (NullView*)view;

    nv_note(v, "cancel_download %d", id);
}

static void nv_set_log(const char* path_or_null)
{
    agbLogSetFile(path_or_null);
}

static void nv_set_profile_dir(const char* utf8_dir)
{
    (void)utf8_dir;
}

static void nv_shutdown(void)
{
}

/* The table: one entry per agave_webview_* function, in header order. */
const AgaveViewOps agaveNullViewOps = {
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
};
