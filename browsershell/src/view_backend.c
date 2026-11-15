/*
 * view_backend.c - which backend serves the shell's pages.
 *
 * Kept engine-agnostic: nothing here includes mb.h or knows what miniblink is.
 * A backend is either the built-in engine adapter or a DLL next to the exe; the
 * name is what prefs.txt stores and what the engine menu shows.
 */

#include "view_backend.h"

#include <stdlib.h>
#include <string.h>

#include "agb_log.h"

static int  s_kind = VIEW_BACKEND_ENGINE;
static char s_dll[VIEW_BACKEND_ID_CHARS] = "";
static int  s_resolved;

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

static void setDll(const char* name)
{
    if (!name || !name[0]) {
        s_kind = VIEW_BACKEND_ENGINE;
        s_dll[0] = 0;
        return;
    }

    s_kind = VIEW_BACKEND_DLL;
    _snprintf(s_dll, sizeof(s_dll), "%s", name);
    s_dll[sizeof(s_dll) - 1] = 0;
}

int viewBackendFromName(const char* name)
{
    if (!name || !name[0])
        return -1;

    if (nameIs(name, "engine") || nameIs(name, "miniblink"))
        return VIEW_BACKEND_ENGINE;

    /* "null" is the reference backend's id; the other spellings are what earlier
     * builds wrote into prefs.txt and documentation. */
    if (nameIs(name, "null") || nameIs(name, "nullengine") ||
        nameIs(name, "offline") || nameIs(name, "fake") || nameIs(name, "none"))
        return VIEW_BACKEND_DLL;   /* resolved to nullengine.dll at load time */

    return VIEW_BACKEND_DLL;
}

const char* viewBackendName(void)
{
    return s_kind == VIEW_BACKEND_ENGINE ? "engine" : s_dll;
}

const char* viewBackendDll(void)
{
    return s_kind == VIEW_BACKEND_ENGINE ? "" : s_dll;
}

int viewBackendSelectByName(const char* name)
{
    if (!name || !name[0])
        return 0;

    if (viewBackendFromName(name) == VIEW_BACKEND_ENGINE) {
        setDll("");
    } else if (nameIs(name, "null") || nameIs(name, "nullengine") ||
               nameIs(name, "offline") || nameIs(name, "fake") ||
               nameIs(name, "none")) {
        setDll("nullengine");
    } else {
        setDll(name);
    }

    s_resolved = 1;

    return 1;
}

static int envFlags(const char* name)
{
    const char* value = getenv(name);

    return value && value[0] && !(value[0] == '0' && value[1] == 0) ? 1 : 0;
}

void viewBackendResolveEnv(void)
{
    const char* name;

    if (s_resolved)
        return;

    s_resolved = 1;

    name = getenv("AGB_SHELL_BACKEND");

    if (name && name[0]) {
        viewBackendSelectByName(name);
        return;
    }

    /* An absolute path wins over the directory scan: that is the experiment
     * switch, and it must work with the DLL anywhere. */
    name = getenv("AGB_SHELL_BACKEND_DLL");

    if (name && name[0]) {
        setDll(name);
        s_resolved = 1;
        return;
    }

    if (envFlags("AGB_SHELL_NULL") || envFlags("AGB_SHELL_OFFLINE") ||
        envFlags("AGB_SHELL_NO_ENGINE")) {
        setDll("nullengine");
        return;
    }

    setDll("");
}

ViewBackend viewBackendCurrent(void)
{
    viewBackendResolveEnv();
    return (ViewBackend)s_kind;
}

void viewBackendLogOnce(void)
{
    static int logged;

    if (logged)
        return;

    logged = 1;

    /* Logged after the saved preference has been applied, so the line says what
     * this process runs, not which default it started from. */
    viewBackendResolveEnv();

    agbLog(AGB_LOG_SHELL, "view backend: %s%s (pid=%lu)", viewBackendName(),
           s_kind == VIEW_BACKEND_DLL ? " (backend dll)" : "",
           (unsigned long)GetCurrentProcessId());
}

int viewBackendIsDll(void)
{
    return viewBackendCurrent() == VIEW_BACKEND_DLL;
}
