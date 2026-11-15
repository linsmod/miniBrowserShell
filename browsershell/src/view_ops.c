/*
 * view_ops.c - the built-in engine table, and the DLL backend loader.
 *
 * The engine table lives here because its implementations (mb_view.c) are
 * declared in view_impl.h. Any other backend is a DLL next to the exe that
 * exports agave_view_ops(); nullengine.dll is the reference one. That keeps the
 * shell on the interface only, exactly like the engine itself.
 */

#include <windows.h>
#include <stdlib.h>

#include "view_ops.h"
#include "view_backend.h"
#include "view_impl.h"
#include "agb_log.h"

/* The engine table: the framebuffer implementation in mb_view.c. */
const AgaveViewOps agaveEngineViewOps = {
    mbv_create,
    mbv_destroy,
    mbv_create_popup,
    mbv_set_user,
    mbv_set_rect,
    mbv_hwnd,
    mbv_navigate,
    mbv_load_html,
    mbv_back,
    mbv_forward,
    mbv_reload,
    mbv_reload_hard,
    mbv_interrupt,
    mbv_busy,
    mbv_stop,
    mbv_eval,
    mbv_editor_command,
    mbv_fetch,
    mbv_set_zoom,
    mbv_zoom,
    mbv_set_resize_edge,
    mbv_set_device_scale,
    mbv_device_scale,
    mbv_set_visible,
    mbv_request_frame,
    mbv_has_frame,
    mbv_url,
    mbv_title,
    mbv_paint_to,
    mbv_set_focus,
    mbv_kill_focus,
    mbv_context_command,
    mbv_set_input_capture,
    mbv_set_probe_modifiers,
    mbv_post_message,
    mbv_has_document,
    mbv_search,
    mbv_can_back,
    mbv_can_forward,
    mbv_set_user_agent,
    mbv_set_download_dir,
    mbv_cancel_download,
    mbv_set_log,
    mbv_set_profile_dir,
    mbv_shutdown,
};

/* Directory of the running exe, without the trailing separator. A backend DLL
 * is loaded from there, not from the working directory: the test scripts start
 * the shell with the temp dir as cwd. */
static void exeDirectory(wchar_t* out, int chars)
{
    DWORD n;

    out[0] = 0;
    n = GetModuleFileNameW(NULL, out, (DWORD)chars);

    if (n == 0 || n >= (DWORD)chars)
        out[0] = 0;

    while (n > 0) {
        if (out[n - 1] == L'\\' || out[n - 1] == L'/') {
            out[n - 1] = 0;
            break;
        }
        --n;
    }
}

/* Wide paths are logged as UTF-8: agbLog is a narrow logger, and passing %ls
 * truncates at the first non-ASCII character (C locale conversion). */
static void wideToUtf8Path(const wchar_t* wide, char* out, int outSize)
{
    int n;

    if (outSize < 1)
        return;

    out[0] = 0;

    if (!wide)
        return;

    n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, outSize, NULL, NULL);

    if (n <= 0)
        out[0] = 0;
}

/* Loads `file` (or AGB_SHELL_BACKEND_DLL when set) and returns its table.
 * Logs why it failed: a missing backend DLL must be visible, not a blank page. */
static const AgaveViewOps* loadBackendDll(const wchar_t* file)
{
    wchar_t path[MAX_PATH * 2];
    wchar_t dir[MAX_PATH];
    char shown[MAX_PATH * 3];
    const char* override = getenv("AGB_SHELL_BACKEND_DLL");
    HMODULE module;
    AgaveViewOpsFn fn;
    const AgaveViewOps* ops;

    if (override && override[0]) {
        if (!MultiByteToWideChar(CP_UTF8, 0, override, -1, path,
                                 (int)(sizeof(path) / sizeof(path[0])))) {
            agbLog(AGB_LOG_SHELL, "backend dll: cannot use '%s'", override);
            return NULL;
        }
    } else {
        exeDirectory(dir, (int)(sizeof(dir) / sizeof(dir[0])));

        if (!dir[0]) {
            agbLog(AGB_LOG_SHELL, "backend dll: no exe directory");
            return NULL;
        }

        _snwprintf(path, sizeof(path) / sizeof(path[0]), L"%s\\%s", dir, file);
        path[sizeof(path) / sizeof(path[0]) - 1] = 0;
    }

    wideToUtf8Path(path, shown, (int)sizeof(shown));

    module = LoadLibraryW(path);

    if (!module) {
        agbLog(AGB_LOG_SHELL, "backend dll: cannot load %s (error %lu)", shown,
               (unsigned long)GetLastError());
        return NULL;
    }

    fn = (AgaveViewOpsFn)(void*)GetProcAddress(module, AGW_BACKEND_SYMBOL);

    if (!fn) {
        agbLog(AGB_LOG_SHELL, "backend dll: %s has no %s", shown,
               AGW_BACKEND_SYMBOL);
        FreeLibrary(module);
        return NULL;
    }

    ops = fn();

    if (!ops || !ops->create || !ops->paint_to || !ops->shutdown) {
        agbLog(AGB_LOG_SHELL, "backend dll: %s returned a bad table", shown);
        FreeLibrary(module);
        return NULL;
    }

    agbLog(AGB_LOG_SHELL, "backend dll: %s (pid=%lu)", shown,
           (unsigned long)GetCurrentProcessId());

    /* Deliberately not unloaded: the table's function pointers stay valid for
     * the whole process, and every view outlives this call anyway. */
    return ops;
}

const AgaveViewOps* agaveViewOps(void)
{
    static const AgaveViewOps* dllOps;
    static int resolved;

    if (viewBackendCurrent() == VIEW_BACKEND_ENGINE)
        return &agaveEngineViewOps;

    if (!resolved) {
        resolved = 1;
        dllOps = loadBackendDll(L"nullengine.dll");

        if (!dllOps) {
            /* Do not brick the app over a missing development backend: say so
             * loudly and fall back to the engine. */
            agbLog(AGB_LOG_SHELL,
                   "backend dll: no null engine, falling back to the built-in engine (pid=%lu)",
                   (unsigned long)GetCurrentProcessId());
            dllOps = &agaveEngineViewOps;
        }
    }

    return dllOps;
}
