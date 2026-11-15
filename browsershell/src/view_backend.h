/*
 * view_backend.h - which implementation is behind one AgaveWebView.
 *
 * The shell only talks to AgaveWebView (agave_webview.h); a backend decides what
 * answers:
 *
 *   - engine: the adapter's real engine (framebuffer, mb_view.c);
 *   - null:   NullEngineOps (null_view.c) - the whole view API with no engine,
 *             no window and no network. It still delivers a URL, a title and a
 *             finished load, so every shell path (tabs, address bar, progress,
 *             frames, menus) runs unchanged. Shell work must not depend on the
 *             engine's thread behaviour, so this is the backend to develop and
 *             test against; the engine team owns what happens inside `engine`.
 *
 * The selection is process-wide and must happen before the first view is
 * created. Precedence: viewBackendSelect() (saved preference) >
 * AGB_SHELL_NULL / AGB_SHELL_OFFLINE / AGB_SHELL_NO_ENGINE > engine.
 */

#ifndef AGAVE_VIEW_BACKEND_H
#define AGAVE_VIEW_BACKEND_H

typedef enum {
    VIEW_BACKEND_ENGINE = 0,   /* the adapter's engine (framebuffer) */
    VIEW_BACKEND_NULL = 1      /* NullEngineOps: no engine at all */
} ViewBackend;

/* "engine" | "miniblink" -> engine, "null" | "nullengine" | "offline" | "fake" |
 * "none" -> null, unknown -> -1. */
int viewBackendFromName(const char* name);

/* "engine" or "null" (for prefs, logs, the settings page). */
const char* viewBackendName(ViewBackend backend);

/* Explicit selection (saved preference); overrides the environment. */
void viewBackendSelect(ViewBackend backend);

ViewBackend viewBackendCurrent(void);

/* Shorthand for the common question. */
int viewBackendIsNull(void);

#endif /* AGAVE_VIEW_BACKEND_H */
