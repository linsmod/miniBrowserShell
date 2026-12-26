/*
 * agave_webview.h - embeddable WebView control (C API)
 *
 * The control is a normal child window: create it with a parent HWND and a
 * rectangle, and the host's own message loop drives it. Everything else -
 * the engine thread, the render buffer, input translation - is internal.
 *
 *   AgaveWebView* view = agave_webview_create(hwnd, 0, 0, 800, 600, &cb, NULL);
 *   agave_webview_navigate(view, "https://example.com");
 *   ...
 *   agave_webview_destroy(view);
 *
 * Link with libagave.dll.a, copy libagave.dll and antjsb.dll next to the host
 * executable.
 *
 * Callbacks are invoked on the control's engine thread. Do not call back into
 * the control synchronously from them beyond the functions documented as
 * thread safe (navigate/eval/set_zoom are queued and safe).
 */

#ifndef AGAVE_WEBVIEW_H
#define AGAVE_WEBVIEW_H

/* The view -> shell contract (data, resources, UI). Kept in its own header so a
 * backend can include exactly that half without the shell's callback surface. */
#include "shell_host.h"

/* Download state shared with the shell.  Values are our own (the shell only
 * switches on the names); this replaces agave's macross.h. */
typedef enum {
    MC_DL_STARTED = 0,
    MC_DL_PROGRESS = 1,
    MC_DL_FINISHED = 2,
    MC_DL_FAILED = 3,
    MC_DL_CANCELLED = 4
} McDownloadState;

typedef struct MC_DOWNLOAD_INFO {
    int                state;       /* MC_DL_* */
    const char*        utf8_url;
    const char*        utf8_path;   /* final/local path */
    unsigned long long received;    /* bytes */
    unsigned long long total;       /* bytes, 0 when unknown */
    int                error;       /* 0 or an HTTP/network code */
} MC_DOWNLOAD_INFO;

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  if defined(AGW_BUILD_DLL)
#    define AGW_API __declspec(dllexport)
#  elif defined(AGW_USE_DLL)
#    define AGW_API __declspec(dllimport)
#  else
#    define AGW_API
#  endif
#else
#  define AGW_API
#endif

typedef struct AgaveWebView AgaveWebView;

typedef struct AgaveWebViewCallback {
    /* Calling convention: every callback below except on_new_window runs on the
     * thread that owns the control's window (the UI thread), so a host may touch
     * its own windows/widgets from them. The engine thread only records state and
     * posts a message; on_new_window is synchronous by contract (it decides
     * whether the popup survives) and therefore runs on the engine thread. */
    /* Page title changed (UTF-8). */
    void (*on_title)(AgaveWebView* view, const char* title, void* user);
    /* Main frame URL changed (UTF-8). */
    void (*on_url)(AgaveWebView* view, const char* url, void* user);
    /* Load progress, 0..100; finished is non-zero when the load completed. */
    void (*on_progress)(AgaveWebView* view, int percent, int finished, void* user);
    /* Status bar text (hovered link etc). */
    void (*on_status)(AgaveWebView* view, const char* text, void* user);
    /* Page asked to open a new window. `new_view` is a freshly created control
     * (already parented to the same host window); the host may reparent or
     * resize it (e.g. into a new tab) and must return non-zero to keep it.
     * Return 0 to block the popup - the control is destroyed for you. */
    int (*on_new_window)(AgaveWebView* view, AgaveWebView* new_view,
                         const char* url, void* user);
    /* Navigation failed. */
    void (*on_error)(AgaveWebView* view, int code, const char* url, void* user);
    /* The engine process for this view died (not a navigation error): code is
     * its exit code, `report` is what the dying process wrote about itself -
     * environment info and a symbol-resolved stack ("" when it left none).
     * Optional - when it is NULL a crash is reported through on_error instead,
     * and either way the view is respawn-ready: the next
     * navigate/reload/load_html brings a fresh renderer up. Hosts show their
     * "page crashed" UI here; the report is what makes that page useful. */
    void (*on_crashed)(AgaveWebView* view, int code, const char* report, void* user);
    /* A download job changed state (started / progress / finished / failed /
     * cancelled). `info` is only valid during the call; copy what you keep.
     * Runs on the UI thread, but the job itself lives in the engine, so it
     * survives the page navigating away. */
    void (*on_download)(AgaveWebView* view, const MC_DOWNLOAD_INFO* info, void* user);
    /* The page called window.agavePostMessage(text). */
    void (*on_message)(AgaveWebView* view, const char* message, void* user);
    /* The page's favicon, as the engine downloaded it: `data`/`size` are the
     * encoded bytes (PNG/ICO/BMP/JPEG/GIF) and are only valid during the call -
     * copy or decode them here. `url` is the icon's source ("" if unknown).
     * Runs on the UI thread, once per icon the page names. */
    void (*on_favicon)(AgaveWebView* view, const char* url, const void* data,
                       int size, void* user);
    /* The control's HWND got (focused=1) or lost (0) the keyboard focus. Hosts
     * with their own toolbar/fields use it to remember who owns the keyboard,
     * so a later WM_SETFOCUS can be handed back to the right party. */
    void (*on_focus)(AgaveWebView* view, int focused, void* user);
    /* alert()/confirm()/prompt(). type is 0/1/2. Return non-zero to accept
     * (confirm OK / prompt accepted); for prompt fill `result` with the answer. */
    int (*on_dialog)(AgaveWebView* view, int type, const char* message,
                     const char* default_value, char* result, int result_size,
                     void* user);
    /* Right click: the host decides whether/where to show a menu. Any of the
     * strings may be empty; `x`/`y` are in control coordinates. */
    /* Right click: the host decides whether/where to show a menu. Any of the
     * strings may be empty; `x`/`y` are in control coordinates. `editable` is 1
     * when the element under the pointer takes text input - the engine exposes
     * no query for that (mbGetCaretRect reports a caret even with no editable
     * focused), so it comes from the page's own element classification. The
     * commands themselves still run inside the engine (see
     * agave_webview_context_command). */
    void (*on_context_menu)(AgaveWebView* view, int x, int y,
                            const char* link_url, const char* image_url,
                            const char* text, int editable, void* user);
    /* The page called window.close(); runs on the engine thread, so keep the
     * work short (post to your own thread if you touch GUI state). */
    void (*on_close_window)(AgaveWebView* view, void* user);

    /* A page script has been running with nobody waiting on it for the whole
     * unresponsive budget (AGB_UNRESPONSIVE_MS, 12 s by default). Nothing was
     * killed: this is advisory, the host decides (browsers show an
     * "unresponsive page" prompt offering to wait or close the page). A
     * navigation or a stop request blocked by a script is a different verdict
     * and is still aborted, without this callback.
     *
     * Runs on the UI thread (a dialog belongs here). `busy_ms` is how long the
     * script had been running; `stack_path` is a fresh per-event file holding
     * the live JS stack ("" when no stack could be captured - e.g. the page was
     * busy outside JS). The control also logs the same facts to
     * agb_watchdog.txt. One notice per busy streak. */
    void (*on_unresponsive)(AgaveWebView* view, const char* reason,
                            unsigned int busy_ms, const char* stack_path,
                            void* user);

    /* A view the host already has should be shown now: a page navigated it
     * through a named target (target="foo" / window.open(url,"foo")) and the
     * browser semantics are "that tab comes forward". Fires on the engine
     * thread - post to your UI thread instead of switching widgets inline.
     * Optional; hosts with a single view or no tab strip can ignore it. */
    void (*on_activate_view)(AgaveWebView* view, void* user);

    /* A command the host issued could not be delivered to the page: the view
     * had no page yet, the engine was not in a state to run it, or - the case
     * this exists for - the document it was issued against was replaced by a
     * navigation before the command reached the front of the queue. The command
     * is dropped, never retried and never run against the page that replaced
     * it. Without this callback the same situations were silent: the command
     * simply never happened.
     *
     * `kind` is "eval", "mouse", "key", "text", "search", ... and `reason` is one
     * of the AGW_REASON_* strings above. Runs on the engine thread: keep it
     * cheap and do not call back into the control synchronously. */
    void (*on_command_dropped)(AgaveWebView* view, const char* kind,
                               const char* reason, void* user);

    /* The view's pixels changed: `x,y,width,height` is the damaged region in
     * page-local device pixels (width/height <= 0 means the whole view).
     * Runs on the host UI thread. The host invalidates its page layer and
     * paints through paint_to on its next WM_PAINT; the backend must not call
     * paint_to or UpdateWindow from here. */
    void (*on_damage)(AgaveWebView* view, int x, int y, int width, int height,
                      void* user);
} AgaveWebViewCallback;

/* Creates the control as a child of `parent`. Returns NULL on failure. */
AGW_API AgaveWebView* agave_webview_create(void* parent, int x, int y, int width, int height,
                                           const AgaveWebViewCallback* callbacks, void* user);

/* Destroys the control (stops its engine work, frees the buffer).
 *
 * If a load is still in flight the control is hidden and kept alive until the
 * engine reports that load settled, then torn down: destroying it immediately
 * makes the engine dispatch the network completion into the freed view and
 * fault. The caller must not use the view after this call. */
AGW_API void agave_webview_destroy(AgaveWebView* view);

/* Creates a popup control as a child of the same host window as `from`, sized
 * like `from`. Used to implement window.open(); hosts may also call it. */
AGW_API AgaveWebView* agave_webview_create_popup(AgaveWebView* from, const char* url);

/* Re-points the control's callbacks at another owner (the `user` pointer
 * passed to the callbacks). A popup inherits it from the view it was opened
 * from; when the host puts the popup in its own tab it calls this with the
 * new tab's state. */
AGW_API void agave_webview_set_user(AgaveWebView* view, void* user);

/* Moves / resizes the control. */
AGW_API void agave_webview_set_rect(AgaveWebView* view, int x, int y, int width, int height);

/* The HWND of the control, for hosts that want to subclass or focus it. */
AGW_API void* agave_webview_hwnd(AgaveWebView* view);

/* Navigation (thread safe, queued). */
AGW_API void agave_webview_navigate(AgaveWebView* view, const char* url);
AGW_API void agave_webview_load_html(AgaveWebView* view, const char* html, const char* base_url);
AGW_API void agave_webview_back(AgaveWebView* view);
AGW_API void agave_webview_forward(AgaveWebView* view);
AGW_API void agave_webview_reload(AgaveWebView* view);
/* Ctrl+F5: reload with both engine caches switched off for the one load (the
 * engine exposes no "reload ignoring cache" call). Internal minishell:// pages
 * are simply regenerated. */
AGW_API void agave_webview_reload_hard(AgaveWebView* view);
/* Abort the running page script (does not need the command queue, so it works
 * while a script is stuck in a loop). Call agave_webview_reload() afterwards:
 * the aborted page's state is not trustworthy. */
AGW_API void agave_webview_interrupt(AgaveWebView* view);
/* 1 when a queued command has been running for at least minMs (0 = busy at all).
 * Lets the host decide whether Reload means "interrupt, then reload". */
AGW_API int  agave_webview_busy(AgaveWebView* view, int minMs);
AGW_API void agave_webview_stop(AgaveWebView* view);

/* ---- command delivery -----------------------------------------------------
 *
 * Every host entry point (navigate/eval/input/...) queues a command for the
 * engine thread. `agave_webview_eval` reports what happened *at the call*:
 * whether the command was accepted. Acceptance is not execution - a queued
 * command can still fail later (the document it was written for is replaced
 * before it runs), and that is reported through on_command_dropped.
 *
 * The split is deliberate: a status code where the host branches, text where
 * the host only shows the reason (the renderer sends the same text across the
 * process boundary, so a second numeric channel would be a second thing to keep
 * in sync).
 */
typedef enum {
    AGW_CMD_OK = 0,            /* queued; the engine will run it */
    AGW_CMD_ERR_BAD_ARGS = 1,  /* view or script is NULL */
    AGW_CMD_ERR_NO_VIEW = 2,   /* the view has been destroyed */
    AGW_CMD_ERR_QUEUE_FULL = 3 /* the control's command ring is full */
} AgwCommandStatus;

/* Why a queued command did not run. Stable strings (only additions): a host may
 * compare them, localize them, or just log them. Valid for the callback only. */
#define AGW_REASON_NO_PAGE             "no page yet"
#define AGW_REASON_NO_DOCUMENT         "no live document"
#define AGW_REASON_DOCUMENT_REPLACED   "document replaced by a navigation"
#define AGW_REASON_RENDERER            "renderer refused the command"
#define AGW_REASON_PAYLOAD             "payload buffer unavailable"

/* Runs a script in the page (thread safe, queued). See AgwCommandStatus: OK
 * means "queued", not "ran". The outcome, when it fails, arrives through
 * on_command_dropped. */
AGW_API int agave_webview_eval(AgaveWebView* view, const char* script);

/* Runs an editing command on the focused frame (thread safe, queued): the same
 * names Editor::execCommand knows - "Copy", "Cut", "Paste", "SelectAll",
 * "Delete", "Undo", "Redo", the Move* family. Used by the host's context menu;
 * a command the current selection cannot use (e.g. Copy with nothing selected)
 * does nothing. */
AGW_API int agave_webview_editor_command(AgaveWebView* view, const char* command);

/* One request through the control's own network stack: same proxy, cookies,
 * cache and TLS as a navigation. The body arrives on the UI thread through
 * `done` (exactly once per started request; data is NULL/size 0 when it failed
 * or the control was destroyed first). The bytes are only valid during the
 * call, so copy what you keep. This is the engine's documented way to download
 * a resource the page names - there is no separate favicon fetch. Returns 1
 * when the request started. */
typedef void (*AgaveWebViewFetchFn)(AgaveWebView* view, void* user,
                                    const char* url, const void* data, int size);

AGW_API int agave_webview_fetch(AgaveWebView* view, const char* url,
                                AgaveWebViewFetchFn done, void* user);

/* Page zoom: 100 is normal. Applied as a CSS zoom on the document's root
 * element, so it scales the page once and survives a navigation. The display
 * scale stays the engine's, which keeps window.devicePixelRatio reporting the
 * screen (125 on a 125% display) instead of the user's zoom. */
AGW_API void agave_webview_set_zoom(AgaveWebView* view, int percent);
AGW_API int  agave_webview_zoom(AgaveWebView* view);

/* Host layout hook: the page covers the whole content area, but the top-level
 * window's resize border must stay reachable. With `pixels` > 0 (device px) the
 * control answers WM_NCHITTEST with HTTRANSPARENT for that strip along its
 * left/right/bottom edge, so the parent window gets the hit test and the OS
 * starts the resize - full-bleed rendering, no reserved frame. 0 disables it
 * (maximized windows, full screen). */
AGW_API void agave_webview_set_resize_edge(AgaveWebView* view, int pixels);

/* Display device scale: device pixels per CSS pixel in percent of 96 DPI (125 on
 * a 125% Windows display = GetDpiForWindow() * 100 / 96). It describes the
 * environment only (settings page, logs); the engine's high-DPI support paints
 * the page at that scale on its own. Default 100. */
AGW_API void agave_webview_set_device_scale(AgaveWebView* view, int percent);
AGW_API int  agave_webview_device_scale(AgaveWebView* view);

/* Page Visibility (tab switch, minimize): sets document.hidden /
 * document.visibilityState and fires `visibilitychange`. Queued like the other
 * commands; call it whenever the host shows/hides a tab. */
AGW_API void agave_webview_set_visible(AgaveWebView* view, int visible);

/* Cold-switch warm-up for a hidden view. The engine skips layout+paint for a
 * hidden view, and a resize while it was hidden replaced its surface, so the
 * next show had no frame to display (it painted an empty client for one or
 * more frames). request_frame() asks for exactly one frame to be laid out,
 * painted and published into the paint mirror even though the view is hidden;
 * has_frame() says whether the mirror currently holds a frame for the current
 * surface size. A host switching tabs can therefore ask first and only show
 * the view once a frame exists - the usual path (valid frame) stays instant.
 * Both are safe from any thread; has_frame() is a cheap lock read. */
AGW_API void agave_webview_request_frame(AgaveWebView* view);
AGW_API int  agave_webview_has_frame(AgaveWebView* view);

/* Last known state (valid on any thread, copied under lock). */
AGW_API const char* agave_webview_url(AgaveWebView* view);
AGW_API const char* agave_webview_title(AgaveWebView* view);

/* Paints the last rendered frame into `hdc`, scaled to width x height. The
 * control keeps its own mirror buffer, so this works while the window is
 * hidden: it is the headless screenshot path (PrintWindow needs a window that
 * gets WM_PAINT, which a hidden one never does). */
AGW_API int agave_webview_paint_to(AgaveWebView* view, void* hdc, int width, int height);

/* ---- input forwarding (single-window hosts) -------------------------------
 *
 * A view may have no window of its own: the host owns the window, the pixels
 * and the message queue (docs/design-compositor.md, B7 P2). These entries hand
 * it the input the host received, already translated to page coordinates
 * (device pixels, origin at the page rectangle's top-left corner).
 *
 * `msg` stays a Win32 message id (WM_MOUSEMOVE / WM_LBUTTONDOWN / ... /
 * WM_KEYDOWN / WM_CHAR): it is what the engine's own input translation consumes
 * and this host is the only platform the built-in backend knows. `keys` is the
 * MK_* mask of the message, `mods` the AGW_MOD_* bits, `wheel` the
 * WM_MOUSEWHEEL delta (positive = away from the user; 0 for other messages).
 * Returns 1 when the view handed the event to its engine.
 *
 * A backend with its own window ignores these: it already sees the messages. */
AGW_API int  agave_webview_input_mouse(AgaveWebView* view, unsigned msg, int x, int y,
                                       unsigned keys, unsigned mods, int wheel);

/* Keyboard. For WM_KEYDOWN / WM_KEYUP / WM_SYSKEYDOWN / WM_SYSKEYUP `vk` is the
 * virtual key; for WM_CHAR / WM_SYSCHAR it is the UTF-16 code unit. */
AGW_API void agave_webview_input_key(AgaveWebView* view, unsigned msg, unsigned vk,
                                     unsigned mods);

/* IME: the raw message, because composition state lives in a window's IME
 * context. `owner` is the host window that owns it (NULL: the view's own). */
AGW_API int  agave_webview_input_ime(AgaveWebView* view, void* owner, unsigned msg,
                                     unsigned wp, long lp);

/* Focus handling, mostly for hosts with several controls. */
AGW_API void agave_webview_set_focus(AgaveWebView* view);
/* Release the page's keyboard focus (the host is taking it back: the user
 * clicked the address bar, the toolbar or the caption). */
AGW_API void agave_webview_kill_focus(AgaveWebView* view);

/* Context-menu commands the *engine* owns. `item_id` is one of the mbMenuItemId
 * flags (kMbMenuCutId, kMbMenuPasteId, kMbMenuCopyImageId, kMbMenuSaveImageId,
 * kMbMenuSelectedAllId, kMbMenuSelectedTextId, kMbMenuUndoId, ...). Running the
 * command through the engine instead of the host means it applies to the
 * frame/element the menu was opened on, updates the engine's own state (undo
 * stack, caret) and fires the same page events the keyboard path does. Returns
 * 1 when the command was handed to the engine. */
AGW_API int agave_webview_context_command(AgaveWebView* view, int item_id);

/* Input capture for the element inspector. While enabled the control swallows
 * every mouse move/down/up and reports it to `fn` instead of passing it to the
 * page, so the inspected page never sees hover or clicks. The wheel is left
 * alone (the page keeps scrolling) and keys are untouched.
 *
 * Swallowing happens in the control window's own message path - no window is
 * put above the page, because an overlay (even an invisible layered child)
 * makes the page stop repainting on resize.
 *
 * kind: 0 = move, 1 = left click, 2 = right click. Coordinates are control
 * client pixels (device pixels, not CSS). Pass enabled = 0 to release. */
typedef void (*AgaveWebViewInputFn)(AgaveWebView* view, int kind, int x, int y,
                                    void* user);
AGW_API void agave_webview_set_input_capture(AgaveWebView* view, int enabled,
                                             AgaveWebViewInputFn fn, void* user);

/* Modifier bits for input simulation (see
 * agave_webview_set_probe_modifiers). Values match PlatformKeyboardEvent. */
#define AGW_MOD_ALT   0x1
#define AGW_MOD_CTRL  0x2
#define AGW_MOD_SHIFT 0x4

/* Test/probe hook: reports these modifiers as held for every mouse and key
 * event the control turns into an engine event, on top of the real keyboard
 * state. A headless run has no keyboard to press, and posting a WM_KEYDOWN
 * cannot change GetKeyState(), so this is how Ctrl+A/C or Shift+click are
 * exercised without touching the user's keyboard. Pass 0 to clear. */
AGW_API void agave_webview_set_probe_modifiers(unsigned modifiers);

/* Host -> page: calls window.onAgaveMessage(text) in the page (if defined).
 * Returns 0 when the view has no document yet (the message is dropped, not
 * queued) or the arguments are unusable; 1 when the call was run. */
AGW_API int agave_webview_post_message(AgaveWebView* view, const char* message);

/* 1 once the view has a document (document-ready) whose main frame can take
 * scripts/messages. Before that, eval-style calls must be deferred: queueing
 * them for a view that is still navigating faults inside the engine. */
AGW_API int agave_webview_has_document(AgaveWebView* view);

/* Find in page (queued, fire-and-forget): highlights and scrolls to the next
 * match. Returns non-zero when the request was queued. */
AGW_API int agave_webview_search(AgaveWebView* view, const char* text,
                                 int forward, int case_sensitive);

/* History availability, driven by the engine's history status callback. */
AGW_API int agave_webview_can_back(AgaveWebView* view);
AGW_API int agave_webview_can_forward(AgaveWebView* view);

/* Per-control overrides (thread safe, queued). */
AGW_API void agave_webview_set_user_agent(AgaveWebView* view, const char* user_agent);
AGW_API void agave_webview_set_download_dir(AgaveWebView* view, const char* directory);
/* Cancel a download job by the id on_download reported (thread safe, queued). */
AGW_API void agave_webview_cancel_download(AgaveWebView* view, int id);

/* Process-wide net log / debug switches (optional, call before create). */
AGW_API void agave_webview_set_log(const char* path_or_null);
/* Profile root for cookies / localStorage (UTF-8, call before create).
 * The miniblink backend applies it per view at create time. */
AGW_API void agave_webview_set_profile_dir(const char* utf8_dir);

/* Ordered engine teardown (mbUninit). Call after every view is destroyed and
 * the message loop has ended, on the thread that called create. */
AGW_API void agave_webview_shutdown(void);

/* Hands the shell's host services (data, resources, UI) to a view. Optional: a
 * view may ignore it entirely. Pass NULL to detach before destroy. */
AGW_API void agave_webview_set_host(AgaveWebView* view, const ShellHost* host);

/* --- backend ABI: a view backend can be a DLL -----------------------------
 *
 * The host forwards every agave_webview_* call to one AgaveViewOps table. The
 * engine table is built in; any other backend ships as a DLL that exports
 *
 *     const AgaveViewOps* agave_view_ops(void);
 *
 * loaded from next to the exe (nullengine.dll is the reference implementation).
 * That is the same decoupling the engine has: the shell knows the interface,
 * not the implementation. A backend DLL may use the platform freely - it owns
 * its own pixels and its own thread rules.
 */
typedef struct AgaveViewOps {
    AgaveWebView* (*create)(void* parent, int x, int y, int width, int height, const AgaveWebViewCallback* callbacks, void* user);
    void (*destroy)(AgaveWebView* view);
    AgaveWebView* (*create_popup)(AgaveWebView* from, const char* url);
    void (*set_user)(AgaveWebView* view, void* user);
    void (*set_rect)(AgaveWebView* view, int x, int y, int width, int height);
    void* (*hwnd)(AgaveWebView* view);
    void (*navigate)(AgaveWebView* view, const char* url);
    void (*load_html)(AgaveWebView* view, const char* html, const char* base_url);
    void (*back)(AgaveWebView* view);
    void (*forward)(AgaveWebView* view);
    void (*reload)(AgaveWebView* view);
    void (*reload_hard)(AgaveWebView* view);
    void (*interrupt)(AgaveWebView* view);
    int (*busy)(AgaveWebView* view, int minMs);
    void (*stop)(AgaveWebView* view);
    int (*eval)(AgaveWebView* view, const char* script);
    int (*editor_command)(AgaveWebView* view, const char* command);
    int (*fetch)(AgaveWebView* view, const char* url, AgaveWebViewFetchFn done, void* user);
    void (*set_zoom)(AgaveWebView* view, int percent);
    int (*zoom)(AgaveWebView* view);
    void (*set_resize_edge)(AgaveWebView* view, int pixels);
    void (*set_device_scale)(AgaveWebView* view, int percent);
    int (*device_scale)(AgaveWebView* view);
    void (*set_visible)(AgaveWebView* view, int visible);
    void (*request_frame)(AgaveWebView* view);
    int (*has_frame)(AgaveWebView* view);
    const char* (*url)(AgaveWebView* view);
    const char* (*title)(AgaveWebView* view);
    int (*paint_to)(AgaveWebView* view, void* hdc, int width, int height);
    void (*set_focus)(AgaveWebView* view);
    void (*kill_focus)(AgaveWebView* view);
    int (*context_command)(AgaveWebView* view, int item_id);
    void (*set_input_capture)(AgaveWebView* view, int enabled, AgaveWebViewInputFn fn, void* user);
    void (*set_probe_modifiers)(unsigned modifiers);
    int (*post_message)(AgaveWebView* view, const char* message);
    int (*has_document)(AgaveWebView* view);
    int (*search)(AgaveWebView* view, const char* text, int forward, int case_sensitive);
    int (*can_back)(AgaveWebView* view);
    int (*can_forward)(AgaveWebView* view);
    void (*set_user_agent)(AgaveWebView* view, const char* user_agent);
    void (*set_download_dir)(AgaveWebView* view, const char* directory);
    void (*cancel_download)(AgaveWebView* view, int id);
    void (*set_log)(const char* path_or_null);
    void (*set_profile_dir)(const char* utf8_dir);
    void (*shutdown)(void);
    /* The view -> shell direction. NULL detaches. A view that never uses it is
     * still valid: NullEngineOps does not have to call anything. */
    void (*set_host)(AgaveWebView* view, const ShellHost* host);

    /* Single-window input forwarding (see the agave_webview_input_* block).
     * A backend that owns its window leaves these as no-ops. */
    int  (*input_mouse)(AgaveWebView* view, unsigned msg, int x, int y,
                        unsigned keys, unsigned mods, int wheel);
    void (*input_key)(AgaveWebView* view, unsigned msg, unsigned vk, unsigned mods);
    int  (*input_ime)(AgaveWebView* view, void* owner, unsigned msg, unsigned wp, long lp);
} AgaveViewOps;

/* The exported symbol a backend DLL must provide. */
#define AGW_BACKEND_SYMBOL "agave_view_ops"

typedef const AgaveViewOps* (*AgaveViewOpsFn)(void);

/* ABI version of AgaveViewOps / AgaveBackendInfo. A backend reports the version
 * it implements; a host must refuse a table from a newer major version.
 * 2 added set_host (the view -> shell table).
 * 3 added input_mouse / input_key / input_ime (single-window input forwarding:
 *   the host owns the window, so the view is handed the events instead of
 *   reading them from a window procedure).
 * 4 added AgaveWebViewCallback.on_damage (backend -> host repaint notification;
 *   the host owns invalidation and calls paint_to from WM_PAINT). */
#define AGW_ABI_VERSION 4u

/* Capabilities a backend can advertise. The host uses them to decide which UI
 * paths make sense (no fetch = no favicons, no eval = no page scripts). */
#define AGW_CAP_EVAL     0x0001u
#define AGW_CAP_FETCH    0x0002u
#define AGW_CAP_DAMAGE   0x0004u   /* reports on_damage damage rects */
#define AGW_CAP_CURSOR   0x0008u   /* reports cursor changes */
#define AGW_CAP_IME      0x0010u   /* accepts IME composition for the page */
#define AGW_CAP_SEARCH   0x0020u
#define AGW_CAP_ZOOM     0x0040u

/* What a backend says about itself. Enumerating the exe directory is only
 * useful if the DLL can be named: a host lists these in its engine menu and
 * logs the version. `size` guards layout changes; older/smaller structs are
 * read field by field with the size the producer reports. */
typedef struct AgaveBackendInfo {
    unsigned    size;         /* sizeof(AgaveBackendInfo) at the producer */
    unsigned    abi_version;  /* AGW_ABI_VERSION this DLL implements */
    const char* id;           /* stable short id, e.g. "null", "agave" */
    const char* name;         /* display name (UTF-8) */
    const char* version;      /* engine/build version (UTF-8) */
    unsigned    capabilities; /* AGW_CAP_* */

    /* Optional (present when size covers it): are this backend's runtime
     * dependencies in place? `base_dir` is the UTF-8 directory the host loaded
     * this DLL from - dependencies are expected next to it, never in the
     * process CWD (the shell may run with a different working directory).
     * Return 1 when ready; 0 with a human-readable message in `err` (UTF-8)
     * when something is missing. The host checks this right after loading and
     * falls back to the built-in engine instead of showing a blank page.
     * Example: agaveengine.dll needs antjsb.dll next to it; libagave.dll is
     * resolved by the loader before this runs. */
    int (*check_deps)(const char* base_dir, char* err, int err_size);
} AgaveBackendInfo;

/* Optional second export: a backend that has it can be listed with a real name
 * and version without the host hard-coding file names. */
#define AGW_BACKEND_INFO_SYMBOL "agave_backend_info"

typedef const AgaveBackendInfo* (*AgaveBackendInfoFn)(void);

#if defined(_WIN32) && defined(AGW_BUILD_BACKEND)
#  define AGW_BACKEND_API __declspec(dllexport)
#else
#  define AGW_BACKEND_API
#endif

AGW_BACKEND_API const AgaveViewOps* agave_view_ops(void);
AGW_BACKEND_API const AgaveBackendInfo* agave_backend_info(void);

#ifdef __cplusplus
}
#endif

#endif /* AGAVE_WEBVIEW_H */
