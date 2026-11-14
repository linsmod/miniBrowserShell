/*
 * view_backend.c - engine selection for the shell's pages.
 *
 * Kept engine-agnostic: nothing here includes mb.h or knows what miniblink is.
 * The adapter asks viewBackendIsOffline(); a second backend would add its own
 * name and creation path next to this mapping.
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

    if (nameIs(name, "offline") || nameIs(name, "fake") || nameIs(name, "none"))
        return VIEW_BACKEND_OFFLINE;

    return -1;
}

const char* viewBackendName(ViewBackend backend)
{
    return backend == VIEW_BACKEND_OFFLINE ? "offline" : "engine";
}

static int envFlags(const char* name)
{
    const char* value = getenv(name);

    return value && value[0] && !(value[0] == '0' && value[1] == 0) ? 1 : 0;
}

void viewBackendSelect(ViewBackend backend)
{
    s_selected = backend == VIEW_BACKEND_OFFLINE ? VIEW_BACKEND_OFFLINE
                                                 : VIEW_BACKEND_ENGINE;
    s_resolved = 1;
}

ViewBackend viewBackendCurrent(void)
{
    if (s_resolved)
        return s_selected == VIEW_BACKEND_OFFLINE ? VIEW_BACKEND_OFFLINE
                                                  : VIEW_BACKEND_ENGINE;

    s_resolved = 1;
    s_selected = VIEW_BACKEND_ENGINE;

    if (envFlags("AGB_SHELL_OFFLINE") || envFlags("AGB_SHELL_NO_ENGINE"))
        s_selected = VIEW_BACKEND_OFFLINE;

    agbLog(AGB_LOG_SHELL, "view backend: %s%s",
           viewBackendName((ViewBackend)s_selected),
           s_selected == VIEW_BACKEND_OFFLINE ? " (no engine, nothing loads)" : "");

    return (ViewBackend)s_selected;
}

int viewBackendIsOffline(void)
{
    return viewBackendCurrent() == VIEW_BACKEND_OFFLINE;
}
