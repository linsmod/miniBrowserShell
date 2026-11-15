/*
 * view_backend.c - engine selection for the shell's pages.
 *
 * Kept engine-agnostic: nothing here includes mb.h or knows what miniblink is.
 * The null backend is a real implementation (null_view.c), not a flag the engine
 * adapter checks.
 */

#include "view_backend.h"

#include <stdlib.h>
#include <string.h>

#include "agb_log.h"

static int s_selected = -1;   /* -1 = not chosen yet, resolve from the env */
static int s_resolved;

static int nameIs(const char* a, const char* b)
{
    while (*a && *b) {
        char ca = *a;
        char cb = *b;

        if (ca >= 'A' && ca <= 'Z')
            ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;

        ++a;
        ++b;
    }

    return *a == 0 && *b == 0;
}

int viewBackendFromName(const char* name)
{
    if (!name || !name[0])
        return -1;

    if (nameIs(name, "engine") || nameIs(name, "miniblink"))
        return VIEW_BACKEND_ENGINE;

    /* "offline" / "fake" / "none" are the names earlier builds wrote into
     * prefs.txt; they still mean the null backend. */
    if (nameIs(name, "null") || nameIs(name, "nullengine") ||
        nameIs(name, "offline") || nameIs(name, "fake") || nameIs(name, "none"))
        return VIEW_BACKEND_NULL;

    return -1;
}

const char* viewBackendName(ViewBackend backend)
{
    return backend == VIEW_BACKEND_NULL ? "null" : "engine";
}

static int envFlags(const char* name)
{
    const char* value = getenv(name);

    return value && value[0] && !(value[0] == '0' && value[1] == 0) ? 1 : 0;
}

void viewBackendSelect(ViewBackend backend)
{
    s_selected = backend == VIEW_BACKEND_NULL ? VIEW_BACKEND_NULL
                                              : VIEW_BACKEND_ENGINE;
    s_resolved = 1;

    agbLog(AGB_LOG_SHELL, "view backend: %s%s (chosen, pid=%lu)",
           viewBackendName((ViewBackend)s_selected),
           s_selected == VIEW_BACKEND_NULL ? " (null engine, nothing loads)" : "",
           (unsigned long)GetCurrentProcessId());
}

ViewBackend viewBackendCurrent(void)
{
    if (s_resolved)
        return s_selected == VIEW_BACKEND_NULL ? VIEW_BACKEND_NULL
                                               : VIEW_BACKEND_ENGINE;

    s_resolved = 1;
    s_selected = VIEW_BACKEND_ENGINE;

    if (envFlags("AGB_SHELL_NULL") || envFlags("AGB_SHELL_OFFLINE") ||
        envFlags("AGB_SHELL_NO_ENGINE"))
        s_selected = VIEW_BACKEND_NULL;

    agbLog(AGB_LOG_SHELL, "view backend: %s%s (pid=%lu)",
           viewBackendName((ViewBackend)s_selected),
           s_selected == VIEW_BACKEND_NULL ? " (null engine, nothing loads)" : "",
           (unsigned long)GetCurrentProcessId());

    return (ViewBackend)s_selected;
}

int viewBackendIsNull(void)
{
    return viewBackendCurrent() == VIEW_BACKEND_NULL;
}
