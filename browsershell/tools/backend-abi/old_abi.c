/*
 * old_abi.c - a backend DLL that reports ABI 1 (45 table entries, no set_host).
 *
 * backend-abi-check.ps1 compiles this and points the shell at it with
 * AGB_SHELL_BACKEND_DLL. The shell must notice the old version, refuse the DLL
 * and fall back to its built-in engine. Indexing entry 46 of this shorter table
 * is what crashed the real shell once (ACCESS_VIOLATION inside
 * agave_webview_set_host on the first tab), so the loader now compares
 * abi_version before anything else.
 *
 * Only the three entries the loader reads are filled in; the rest stay NULL on
 * purpose. The point is the table length, not what the entries do.
 */

#include <windows.h>

#define AGW_BUILD_BACKEND      /* the header exports the two symbols for us */
#include "agave_webview.h"

#define OLD_ABI_ENTRIES 45

static AgaveWebView* old_create(void* parent, int x, int y, int width, int height,
                                const AgaveWebViewCallback* callbacks, void* user)
{
    (void)parent; (void)x; (void)y; (void)width; (void)height;
    (void)callbacks; (void)user;
    return NULL;
}

static int old_paint_to(AgaveWebView* view, void* hdc, int width, int height)
{
    (void)view; (void)hdc; (void)width; (void)height;
    return 0;
}

static void old_shutdown(void)
{
}

/* Index 0 create, 28 paint_to, 44 shutdown: the same offsets the real table
 * has, because the loader reads those three before it looks at abi_version. */
static void* g_ops[OLD_ABI_ENTRIES];

const AgaveViewOps* agave_view_ops(void)
{
    g_ops[0] = (void*)old_create;
    g_ops[28] = (void*)old_paint_to;
    g_ops[44] = (void*)old_shutdown;
    return (const AgaveViewOps*)g_ops;
}

static const AgaveBackendInfo g_info =
{
    sizeof(AgaveBackendInfo),
    1u,                     /* says ABI 1 */
    "oldabi",
    "old ABI 1 backend",
    "0.9",
    0u,
    NULL
};

const AgaveBackendInfo* agave_backend_info(void)
{
    return &g_info;
}
