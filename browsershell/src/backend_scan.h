/*
 * backend_scan.h - which backend DLLs sit next to the exe.
 *
 * The shell does not hard-code engine file names: it enumerates the modules in
 * its own directory, reads each PE export table (no code runs) and keeps the
 * ones that export agave_view_ops(). Those are backends by definition. When the
 * DLL also exports agave_backend_info(), its id/name/version/capabilities are
 * reported, so the engine menu says "Agave (libagave) 1.0" instead of a file
 * name.
 *
 * Read-only and cheap: 16 MB non-backends like libagave.dll are rejected by the
 * export table without being loaded.
 */

#ifndef AGAVE_BACKEND_SCAN_H
#define AGAVE_BACKEND_SCAN_H

#define BACKEND_MAX 8
#define BACKEND_ID_CHARS 64
#define BACKEND_NAME_CHARS 128
#define BACKEND_PATH_CHARS 512

typedef struct BackendEntry {
    char file[BACKEND_PATH_CHARS];   /* full path */
    char id[BACKEND_ID_CHARS];       /* info.id, else the file base name */
    char name[BACKEND_NAME_CHARS];   /* info.name, else the base name */
    char version[64];                /* info.version, else "" */
    unsigned capabilities;           /* AGW_CAP_*, 0 when the DLL has no info */
    unsigned abi_version;            /* info.abi_version, 0 when unknown */
} BackendEntry;

/* Scans the directory of the running exe. Fills `out` (up to `max`) and returns
 * the count; the order is directory order. `includeEngine` is unused - the
 * built-in engine is not a DLL and the caller adds it itself. */
int backendScanDirectory(BackendEntry* out, int max);

/* Looks one up by info id or by file base name (case-insensitive). Returns the
 * index in the last scan, or -1. */
int backendFind(const BackendEntry* list, int count, const char* id);

/* The process-wide scan (view_ops.c owns the storage; the engine menu reads it).
 * backendScanCount() performs the scan on first use. */
int backendScanCount(void);
const BackendEntry* backendScanAt(int index);
int backendScanEntries(BackendEntry* out, int max);

/* Fill in each entry's name/version/capabilities from agave_backend_info().
 * Loads the DLLs, so it is called from the engine menu, not at startup. */
void backendRefreshInfos(void);

/* Base name of a path, without ".dll". */
void backendBaseName(const char* path, char* out, int outSize);

/* Fills entry's id/name/version/capabilities from the module's
 * agave_backend_info() export (no-op when the DLL does not have one). Called at
 * load time, never while enumerating: that would run the DLL's DllMain. */
void backendReadInfo(void* module, BackendEntry* entry);

#endif /* AGAVE_BACKEND_SCAN_H */
