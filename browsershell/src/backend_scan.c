/*
 * backend_scan.c - enumerate backend DLLs next to the exe.
 *
 * Two steps per file, both cheap and side-effect free:
 *   1. map the PE headers and walk the export name table for agave_view_ops
 *      (nothing is executed, so a 16 MB non-backend costs a few page reads);
 *   2. only for the hits, LoadLibrary to read agave_backend_info() and unload
 *      again. A DLL without that export is still a backend - its file name is
 *      the label.
 *
 * Everything filesystem-facing is wide: the exe can live under a path with
 * non-ASCII characters (this repository's own path has Chinese in it), and the
 * ANSI APIs would silently find nothing.
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "agave_webview.h"
#include "agb_log.h"
#include "backend_scan.h"

static int equalsNoCase(const char* a, const char* b)
{
    while (*a && *b) {
        char ca = *a;
        char cb = *b;

        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb)
            return 0;
        ++a;
        ++b;
    }

    return *a == 0 && *b == 0;
}

void backendBaseName(const char* path, char* out, int outSize)
{
    const char* base = path;
    const char* p;
    int n = 0;

    if (!out || outSize < 1)
        return;

    out[0] = 0;

    if (!path)
        return;

    for (p = path; *p; ++p)
        if (*p == '\\' || *p == '/')
            base = p + 1;

    while (base[n] && base[n] != '.' && n < outSize - 1) {
        out[n] = base[n];
        ++n;
    }

    out[n] = 0;
}

/* 1 when the PE file at `path` exports `symbol`. LOAD_LIBRARY_AS_DATAFILE maps
 * the image without running DllMain and lets Windows parse the PE headers, so
 * no hand-written bounds checking is needed; GetProcAddress works on a datafile
 * mapping. */
static int peExports(const wchar_t* path, const char* symbol)
{
    HMODULE module;
    int found;

    /* DONT_RESOLVE_DLL_REFERENCES: the module is mapped and its exports are
     * readable through GetProcAddress, but DllMain does not run and dependencies
     * are not loaded. That is exactly "look at the export table" - the same
     * trick dependency walkers use. */
    module = LoadLibraryExW(path, NULL, DONT_RESOLVE_DLL_REFERENCES);

    if (!module)
        return 0;

    found = GetProcAddress(module, symbol) != NULL;
    FreeLibrary(module);

    return found;
}

/* The info is read when a backend is loaded, not while enumerating: loading a
 * module runs its DllMain, and a 16 MB engine DLL may do real work there. */
void backendReadInfo(void* module, BackendEntry* entry)
{
    AgaveBackendInfoFn fn;
    const AgaveBackendInfo* info;

    if (!module || !entry)
        return;

    fn = (AgaveBackendInfoFn)(void*)GetProcAddress((HMODULE)module, AGW_BACKEND_INFO_SYMBOL);

    if (!fn)
        return;

    info = fn();

    if (!info || info->size < sizeof(unsigned) * 2)
        return;

    if (info->id && info->id[0]) {
        _snprintf(entry->id, sizeof(entry->id), "%s", info->id);
        entry->id[sizeof(entry->id) - 1] = 0;
    }
    if (info->name && info->name[0]) {
        _snprintf(entry->name, sizeof(entry->name), "%s", info->name);
        entry->name[sizeof(entry->name) - 1] = 0;
    }
    if (info->size >= sizeof(AgaveBackendInfo) && info->version) {
        _snprintf(entry->version, sizeof(entry->version), "%s", info->version);
        entry->version[sizeof(entry->version) - 1] = 0;
        entry->capabilities = info->capabilities;
    }
    entry->abi_version = info->abi_version;
}

int backendScanDirectory(BackendEntry* out, int max)
{
    wchar_t dir[MAX_PATH];
    wchar_t pattern[MAX_PATH + 8];
    WIN32_FIND_DATAW find;
    HANDLE h;
    int count = 0;
    DWORD n;

    if (!out || max < 1)
        return 0;

    /* Debug aid: the scan maps every DLL in the directory, so a hang here has to
     * be visible in the log (it runs before the window exists). */
    if (getenv("AGB_SHELL_NO_BACKEND_SCAN"))
        return 0;

    agbLog(AGB_LOG_SHELL, "backend scan: start (pid=%lu)",
           (unsigned long)GetCurrentProcessId());

    dir[0] = 0;
    n = GetModuleFileNameW(NULL, dir, MAX_PATH);

    if (n == 0 || n >= MAX_PATH)
        return 0;

    while (n > 0) {
        if (dir[n - 1] == L'\\' || dir[n - 1] == L'/') {
            dir[n - 1] = 0;
            break;
        }
        --n;
    }

    _snwprintf(pattern, sizeof(pattern) / sizeof(pattern[0]), L"%s\\*.dll", dir);
    pattern[sizeof(pattern) / sizeof(pattern[0]) - 1] = 0;

    h = FindFirstFileW(pattern, &find);

    if (h == INVALID_HANDLE_VALUE)
        return 0;

    do {
        wchar_t path[MAX_PATH * 2];
        char utf8[MAX_PATH * 3];
        BackendEntry entry;

        if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;

        _snwprintf(path, sizeof(path) / sizeof(path[0]), L"%s\\%s", dir,
                   find.cFileName);
        path[sizeof(path) / sizeof(path[0]) - 1] = 0;

        if (!peExports(path, AGW_BACKEND_SYMBOL))
            continue;
        if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof(utf8), NULL, NULL))
            utf8[0] = 0;

        memset(&entry, 0, sizeof(entry));
        _snprintf(entry.file, sizeof(entry.file), "%s", utf8);
        entry.file[sizeof(entry.file) - 1] = 0;

        if (!WideCharToMultiByte(CP_UTF8, 0, find.cFileName, -1, utf8,
                                 sizeof(utf8), NULL, NULL))
            utf8[0] = 0;

        backendBaseName(utf8, entry.id, sizeof(entry.id));
        _snprintf(entry.name, sizeof(entry.name), "%s", entry.id);
        entry.name[sizeof(entry.name) - 1] = 0;

        /* No LoadLibrary here: enumerating must not run someone else's DllMain.
         * A backend that exports agave_backend_info() gets its name/version
         * logged when it is actually loaded (view_ops.c). */

        out[count++] = entry;
    } while (count < max && FindNextFileW(h, &find));

    FindClose(h);
    return count;
}

int backendFind(const BackendEntry* list, int count, const char* id)
{
    int i;

    if (!list || !id || !id[0])
        return -1;

    for (i = 0; i < count; ++i) {
        if (equalsNoCase(list[i].id, id))
            return i;

        /* Also accept the file base name when a DLL renamed its info id. */
        {
            char base[BACKEND_ID_CHARS];

            backendBaseName(list[i].file, base, sizeof(base));
            if (equalsNoCase(base, id))
                return i;
        }
    }

    return -1;
}
