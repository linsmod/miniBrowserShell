/*
 * view_backend.h - how the shell's pages are realized.
 *
 * The shell only talks to AgaveWebView (agave_webview.h). A backend decides
 * what is behind one:
 *
 *   - engine:  the adapter's real engine control (windowed, mb_view.c);
 *   - offline: no engine at all. Every view is a plain child window, nothing
 *              loads. The chrome, focus ring, address/find fields and every
 *              other UI path still run, which is what makes it possible to
 *              develop and test the shell without an engine.
 *
 * The offline backend is the seam for a second engine: a real offscreen
 * renderer (docs/arch-mb-offscreen.md - miniblink without a control window,
 * frames via mbOnPaintBitUpdated) or another engine entirely would register
 * here instead of the placeholder window. Until then the adapter keeps one
 * AgaveWebView struct and simply skips its engine handle when the backend is
 * offline (see mb_view.c); a full view vtable is the next step when a second
 * engine lands.
 *
 * The selection is process-wide and must happen before the first view is
 * created. Precedence: viewBackendSelect() > AGB_SHELL_OFFLINE >
 * AGB_SHELL_NO_ENGINE (old name) > engine.
 */

#ifndef AGAVE_VIEW_BACKEND_H
#define AGAVE_VIEW_BACKEND_H

typedef enum {
    VIEW_BACKEND_ENGINE = 0,   /* the adapter's engine control */
    VIEW_BACKEND_OFFLINE = 1   /* no engine: plain windows, nothing loads */
} ViewBackend;

/* "engine" | "miniblink" -> engine, "offline" | "fake" | "none" -> offline,
 * unknown -> -1. */
int viewBackendFromName(const char* name);

/* "engine" or "offline" (for prefs, logs, the settings page). */
const char* viewBackendName(ViewBackend backend);

/* Explicit selection (saved preference); overrides the environment. */
void viewBackendSelect(ViewBackend backend);

ViewBackend viewBackendCurrent(void);

/* Shorthand for the common question. */
int viewBackendIsOffline(void);

#endif /* AGAVE_VIEW_BACKEND_H */
