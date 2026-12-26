/*
 * view_ops.c - the built-in engine table, and the backend DLL loader.
 *
 * The engine table lives here because its implementations (mb_view.c) are
 * declared in view_impl.h. Every other backend is a DLL next to the exe that
 * exports agave_view_ops(); backend_scan.c enumerates those, and the selected
 * name (prefs / menu / env) picks one of them.
 */

#include <windows.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "view_ops.h"
#include "view_backend.h"
#include "view_impl.h"
#include "backend_scan.h"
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
    mbv_set_host,
    mbv_input_mouse,
    mbv_input_key,
    mbv_input_ime,
};

/* What backendScanDirectory() found, kept for the engine menu and the loader. */
static BackendEntry s_scanned[BACKEND_MAX];
static int          s_scanCount = -1;   /* -1 = not scanned yet */
/* Set when the loaded DLL table is the current ABI (49 entries: set_host plus
 * the three input entries): an older table must never be indexed that far. */
static int          s_dllHostSupported;
/* What actually ended up serving pages after loading and fallback. The engine
 * menu, the settings page and the startup log read this instead of the
 * preference: a refused DLL falls back to the built-in engine, and showing the
 * preference made the UI claim a backend that was not doing the work. */
static BackendEntry s_activeEntry;
static int          s_activeIsDll;
static int          s_activeValid;
static char         s_loadError[160];

static void loadErrorSet(const char* fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    _vsnprintf(s_loadError, sizeof(s_loadError) - 1, fmt, args);
    va_end(args);

    s_loadError[sizeof(s_loadError) - 1] = 0;

    /* A refused backend must not leave a stale active DLL behind. */
    s_activeIsDll = 0;
    s_activeValid = 0;
}

static int scanOnce(void)
{
    if (s_scanCount < 0) {
        int i;

        s_scanCount = backendScanDirectory(s_scanned, BACKEND_MAX);

        for (i = 0; i < s_scanCount; ++i)
            agbLog(AGB_LOG_SHELL,
                   "backend: %s id=%s version=%s abi=%u caps=0x%X (pid=%lu)",
                   s_scanned[i].file, s_scanned[i].id,
                   s_scanned[i].version[0] ? s_scanned[i].version : "?",
                   s_scanned[i].abi_version, s_scanned[i].capabilities,
                   (unsigned long)GetCurrentProcessId());

        if (s_scanCount == 0)
            agbLog(AGB_LOG_SHELL, "backend: no backend dll next to the exe (pid=%lu)",
                   (unsigned long)GetCurrentProcessId());
    }

    return s_scanCount;
}

int backendScanEntries(BackendEntry* out, int max)
{
    int count = scanOnce();
    int i;

    if (!out || max < 1)
        return 0;

    for (i = 0; i < count && i < max; ++i)
        out[i] = s_scanned[i];

    return count < max ? count : max;
}

/* Upgrade the scanned names/versions from each DLL's agave_backend_info().
 *
 * Done lazily from the engine menu, never at startup: this LoadLibrary()s every
 * backend, and a foreign engine DLL may do real work in DllMain. At menu time
 * the message loop is running, and a failure just keeps the file name. */
void backendRefreshInfos(void)
{
    static int done;
    int i;

    if (done)
        return;

    done = 1;

    for (i = 0; i < scanOnce(); ++i) {
        wchar_t path[MAX_PATH * 3];
        HMODULE module;

        if (!MultiByteToWideChar(CP_UTF8, 0, s_scanned[i].file, -1, path,
                                 (int)(sizeof(path) / sizeof(path[0]))))
            continue;

        module = LoadLibraryW(path);

        if (!module) {
            agbLog(AGB_LOG_SHELL, "backend: %s has no loadable payload (error %lu)",
                   s_scanned[i].file, (unsigned long)GetLastError());
            continue;
        }

        backendReadInfo(module, &s_scanned[i]);
        FreeLibrary(module);
    }
}

int backendScanCount(void)
{
    return scanOnce();
}

const BackendEntry* backendScanAt(int index)
{
    if (index < 0 || index >= scanOnce())
        return NULL;

    return &s_scanned[index];
}

static void wideFromUtf8(const char* utf8, wchar_t* out, int chars)
{
    out[0] = 0;

    if (!utf8 || !utf8[0] || chars < 1)
        return;

    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, chars))
        out[0] = 0;
}

/* Loads the DLL for `id` (a scanned id / file base name, or a full path when
 * AGB_SHELL_BACKEND_DLL is in play) and returns its table. Logs why it failed: a
 * missing backend must be visible, not a blank window. */
static const AgaveViewOps* loadBackendDll(void)
{
    const char* want = viewBackendDll();
    wchar_t path[MAX_PATH * 2];
    char shown[MAX_PATH * 3];
    char dir[MAX_PATH * 3];
    HMODULE module;
    AgaveViewOpsFn fn;
    const AgaveViewOps* ops;
    int i;

    if (!want || !want[0]) {
        agbLog(AGB_LOG_SHELL, "backend dll: no name selected");
        loadErrorSet("no backend name selected");
        return NULL;
    }

    s_loadError[0] = 0;

    /* A full path (the experiment switch) is used as-is. */
    if (strchr(want, '\\') || strchr(want, '/') || strchr(want, ':')) {
        wideFromUtf8(want, path, (int)(sizeof(path) / sizeof(path[0])));
    } else {
        i = backendFind(s_scanned, scanOnce(), want);

        if (i >= 0) {
            wideFromUtf8(s_scanned[i].file, path,
                         (int)(sizeof(path) / sizeof(path[0])));
        } else {
            wchar_t dir[MAX_PATH];
            DWORD n;
            char dirUtf8[MAX_PATH];

            dir[0] = 0;
            n = GetModuleFileNameW(NULL, dir, MAX_PATH);

            if (n == 0 || n >= MAX_PATH) {
                agbLog(AGB_LOG_SHELL, "backend dll: no exe directory");
                loadErrorSet("cannot locate the exe directory");
                return NULL;
            }

            while (n > 0) {
                if (dir[n - 1] == L'\\' || dir[n - 1] == L'/') {
                    dir[n - 1] = 0;
                    break;
                }
                --n;
            }

            WideCharToMultiByte(CP_UTF8, 0, dir, -1, dirUtf8, MAX_PATH, NULL, NULL);
            _snprintf(shown, sizeof(shown), "%s\\%s.dll", dirUtf8, want);
            shown[sizeof(shown) - 1] = 0;
            wideFromUtf8(shown, path, (int)(sizeof(path) / sizeof(path[0])));
        }
    }

    /* Log the resolved path as UTF-8: %ls truncates at the first non-ASCII
     * character in a narrow logger. */
    {
        char utf8[MAX_PATH * 3];

        WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), NULL, NULL);
        _snprintf(shown, sizeof(shown), "%s", utf8);
        shown[sizeof(shown) - 1] = 0;
    }

    /* Directory of the DLL: the backend's dependencies belong there, not in the
     * process CWD (the tests run the shell from a temp directory). */
    _snprintf(dir, sizeof(dir), "%s", shown);
    dir[sizeof(dir) - 1] = 0;
    {
        char* slash = strrchr(dir, '\\');
        char* slash2 = strrchr(dir, '/');

        if (slash2 && (!slash || slash2 > slash))
            slash = slash2;

        if (slash)
            *slash = 0;
    }

    module = LoadLibraryW(path);

    if (!module) {
        DWORD error = GetLastError();

        agbLog(AGB_LOG_SHELL, "backend dll: cannot load %s (error %lu)", shown,
               (unsigned long)error);
        loadErrorSet("cannot load the DLL (error %lu)", (unsigned long)error);
        return NULL;
    }

    fn = (AgaveViewOpsFn)(void*)GetProcAddress(module, AGW_BACKEND_SYMBOL);

    if (!fn) {
        agbLog(AGB_LOG_SHELL, "backend dll: %s has no %s", shown,
               AGW_BACKEND_SYMBOL);
        loadErrorSet("not a backend DLL (no %s)", AGW_BACKEND_SYMBOL);
        FreeLibrary(module);
        return NULL;
    }

    ops = fn();

    if (!ops || !ops->create || !ops->paint_to || !ops->shutdown) {
        agbLog(AGB_LOG_SHELL, "backend dll: %s returned a bad table", shown);
        loadErrorSet("returned an invalid view table");
        FreeLibrary(module);
        return NULL;
    }

    /* The DLL can name itself; read that now that it is loaded. */
    {
        BackendEntry info;
        char infoText[BACKEND_NAME_CHARS];

        memset(&info, 0, sizeof(info));
        _snprintf(info.file, sizeof(info.file), "%s", shown);
        info.file[sizeof(info.file) - 1] = 0;
        backendBaseName(shown, info.id, sizeof(info.id));
        _snprintf(info.name, sizeof(info.name), "%s", info.id);
        info.name[sizeof(info.name) - 1] = 0;
        backendReadInfo(module, &info);

        _snprintf(infoText, sizeof(infoText), "%s",
                  info.name[0] ? info.name : "(unnamed)");
        infoText[sizeof(infoText) - 1] = 0;

        agbLog(AGB_LOG_SHELL,
               "backend dll: %s id=%s name=%s version=%s abi=%u caps=0x%X (pid=%lu)",
               shown, info.id[0] ? info.id : "?", infoText,
               info.version[0] ? info.version : "?",
               info.abi_version, info.capabilities,
               (unsigned long)GetCurrentProcessId());

        if (info.abi_version && info.abi_version > AGW_ABI_VERSION)
            agbLog(AGB_LOG_SHELL,
                   "backend dll: %s implements abi %u, this host speaks %u (pid=%lu)",
                   shown, info.abi_version, AGW_ABI_VERSION,
                   (unsigned long)GetCurrentProcessId());

        /* Refuse an older table instead of walking off its end: a backend built
         * before set_host has 45 entries, and calling entry 46 (set_host) - or
         * the input entries after it - is an access violation (that crash is
         * why this check exists). */
        if (info.abi_version && info.abi_version < AGW_ABI_VERSION) {
            agbLog(AGB_LOG_SHELL,
                   "backend dll: %s was built for abi %u, rebuild it for abi %u "
                   "(pid=%lu)",
                   shown, info.abi_version, AGW_ABI_VERSION,
                   (unsigned long)GetCurrentProcessId());
            loadErrorSet("built for ABI %u, this shell needs ABI %u",
                         info.abi_version, AGW_ABI_VERSION);
            FreeLibrary(module);
            return NULL;
        }

        /* No info at all: the table size is unknown, so host services stay off
         * rather than risking an out-of-bounds call. */
        s_dllHostSupported = info.abi_version >= AGW_ABI_VERSION;

        /* Record what is really serving pages now that every check passed. The
         * path comes from the loaded module itself so the engine menu can match
         * it against the directory scan. */
        {
            wchar_t modPath[MAX_PATH * 2];
            char modUtf8[MAX_PATH * 3];
            DWORD n = GetModuleFileNameW(module, modPath,
                                         (DWORD)(sizeof(modPath) / sizeof(modPath[0])));

            if (n > 0 && n < (DWORD)(sizeof(modPath) / sizeof(modPath[0])) &&
                WideCharToMultiByte(CP_UTF8, 0, modPath, -1, modUtf8,
                                    sizeof(modUtf8), NULL, NULL)) {
                _snprintf(info.file, sizeof(info.file), "%s", modUtf8);
                info.file[sizeof(info.file) - 1] = 0;
            }
        }

        s_activeEntry = info;
        s_activeIsDll = 1;
        s_activeValid = 1;
    }

    /* Dependencies: a backend that cannot run should say why here, and the host
     * falls back instead of painting a blank page. `dir` is the directory the
     * DLL was loaded from, which is where its runtime payload belongs. */
    {
        AgaveBackendInfoFn infoFn =
            (AgaveBackendInfoFn)(void*)GetProcAddress(module, AGW_BACKEND_INFO_SYMBOL);
        const AgaveBackendInfo* info = infoFn ? infoFn() : NULL;
        int ready = 1;

        if (info && info->size >= sizeof(AgaveBackendInfo) && info->check_deps) {
            char err[256];

            err[0] = 0;
            ready = info->check_deps(dir, err, (int)sizeof(err));

            if (!ready) {
                agbLog(AGB_LOG_SHELL, "backend dll: %s cannot run: %s (pid=%lu)",
                       shown, err[0] ? err : "missing dependency",
                       (unsigned long)GetCurrentProcessId());
                loadErrorSet("missing dependency: %s",
                             err[0] ? err : "unspecified");
            }
        }

        if (!ready) {
            FreeLibrary(module);
            return NULL;
        }
    }

    agbLog(AGB_LOG_SHELL, "backend dll: %s (pid=%lu)", shown,
           (unsigned long)GetCurrentProcessId());

    /* Deliberately not unloaded: the table's function pointers stay valid for
     * the whole process. */
    return ops;
}

/* 1 when the current backend table is safe to index up to set_host (and the
 * input entries after it). The built-in engine is compiled with this host, so
 * it always is. */
int agaveViewSupportsHost(void)
{
    /* Compare the resolved table, not the preference: a DLL that failed to load
     * falls back to the built-in engine, and internal pages must still work. */
    if (agaveViewOps() == &agaveEngineViewOps)
        return 1;

    return s_dllHostSupported;
}

const AgaveViewOps* agaveViewOps(void)
{
    static const AgaveViewOps* dllOps;
    static int resolved;

    if (viewBackendCurrent() == VIEW_BACKEND_ENGINE) {
        s_activeIsDll = 0;
        return &agaveEngineViewOps;
    }

    if (!resolved) {
        resolved = 1;
        dllOps = loadBackendDll();

        if (!dllOps) {
            /* Do not brick the app over a missing development backend: say so
             * loudly and fall back to the engine. */
            agbLog(AGB_LOG_SHELL,
                   "backend dll: falling back to the built-in engine (pid=%lu)",
                   (unsigned long)GetCurrentProcessId());
            dllOps = &agaveEngineViewOps;
        }
    }

    return dllOps;
}

/* What actually serves pages after loading and fallback. Resolves lazily, just
 * like agaveViewOps(). Returns 1 when a backend DLL is active, 0 for the
 * built-in engine (fills `out` in both cases when it is non-NULL). */
int agaveViewActiveBackend(BackendEntry* out)
{
    (void)agaveViewOps();

    if (s_activeIsDll && s_activeValid) {
        if (out)
            *out = s_activeEntry;
        return 1;
    }

    if (out) {
        memset(out, 0, sizeof(*out));
        _snprintf(out->id, sizeof(out->id), "engine");
        _snprintf(out->name, sizeof(out->name), "Built-in engine");
    }

    return 0;
}

/* Why the selected backend DLL was not used ("" when none was refused). */
const char* agaveViewLoadError(void)
{
    (void)agaveViewOps();
    return s_loadError;
}

/* Logs the effective backend once (the engine menu and the settings page read
 * the same data; this line is what a bug report can be checked against). */
void agaveViewLogActive(void)
{
    static int logged;
    BackendEntry active;
    const char* why;

    if (logged)
        return;

    logged = 1;

    if (agaveViewActiveBackend(&active)) {
        agbLog(AGB_LOG_SHELL, "view backend: %s (%s) (pid=%lu)",
               active.id, active.file, (unsigned long)GetCurrentProcessId());
        return;
    }

    why = agaveViewLoadError();

    if (why && why[0])
        agbLog(AGB_LOG_SHELL,
               "view backend: engine (built-in, selected backend refused: %s) (pid=%lu)",
               why, (unsigned long)GetCurrentProcessId());
    else
        agbLog(AGB_LOG_SHELL, "view backend: engine (built-in) (pid=%lu)",
               (unsigned long)GetCurrentProcessId());
}
