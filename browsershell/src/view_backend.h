/*
 * view_backend.h - which implementation is behind one AgaveWebView.
 *
 * The shell only talks to AgaveWebView (agave_webview.h); a backend decides what
 * answers:
 *
 *   - engine: the built-in adapter's real engine (framebuffer, mb_view.c);
 *   - DLL:    any module next to the exe that exports agave_view_ops()
 *             (backend_scan.h enumerates them; nullengine.dll is the reference
 *             one, agaveengine.dll is a real-engine experiment).
 *
 * A DLL backend may report its own id/name/version through agave_backend_info(),
 * which is what the engine menu lists. Shell work must not depend on one
 * engine's thread behaviour, so the null engine is the backend to develop
 * against; the engine team owns what happens inside `engine`.
 *
 * The selection is process-wide and must happen before the first view is
 * created. Precedence: viewBackendSelect() (saved preference) > AGB_SHELL_BACKEND
 * / AGB_SHELL_BACKEND_DLL (path) / AGB_SHELL_NULL | AGB_SHELL_OFFLINE (the null
 * engine) > engine.
 */

#ifndef AGAVE_VIEW_BACKEND_H
#define AGAVE_VIEW_BACKEND_H

#define VIEW_BACKEND_ID_CHARS 64

typedef enum {
    VIEW_BACKEND_ENGINE = 0,   /* the adapter's built-in engine */
    VIEW_BACKEND_DLL = 1       /* a backend DLL next to the exe */
} ViewBackend;

/* "engine" | "miniblink" -> engine. "null" | "nullengine" | "offline" | "fake" |
 * "none" -> the null backend DLL. Any other name -> a backend DLL with that id
 * or file base name. Empty -> -1. */
int viewBackendFromName(const char* name);

/* "engine", or the selected backend's id/file name. */
const char* viewBackendName(void);

/* The DLL name/id for a DLL backend ("" for the engine). */
const char* viewBackendDll(void);

/* Explicit selection (saved preference or the menu). `name` goes through
 * viewBackendFromName(); returns 0 when the name is empty. */
int viewBackendSelectByName(const char* name);

/* Legacy shorthands used by the engine adapter. */
ViewBackend viewBackendCurrent(void);
int viewBackendIsDll(void);

/* Resolve the environment when no preference chose anything. Called once. */
void viewBackendResolveEnv(void);

/* Log the effective backend once, after the saved preference is applied. */
void viewBackendLogOnce(void);

#endif /* AGAVE_VIEW_BACKEND_H */
