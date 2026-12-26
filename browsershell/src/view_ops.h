#ifndef AGAVE_VIEW_OPS_H
#define AGAVE_VIEW_OPS_H

#include "agave_webview.h"
#include "backend_scan.h"

/* AgaveViewOps lives in agave_webview.h: it is the ABI both the built-in engine
 * adapter and any backend DLL implement (view_ops.c forwards every public call
 * to the table agaveViewOps() returns). */

extern const AgaveViewOps agaveEngineViewOps;

const AgaveViewOps* agaveViewOps(void);

/* 1 when the selected backend table has the current ABI (set_host exists). */
int agaveViewSupportsHost(void);

/* What actually serves pages after loading and fallback (not the preference):
 * a backend DLL's own id/name/version/path, or id "engine" / name "Built-in
 * engine" when the built-in adapter does the work. Returns 1 for a DLL backend,
 * 0 for the built-in engine. Resolves lazily like agaveViewOps(). */
int agaveViewActiveBackend(BackendEntry* out);

/* Why the selected backend DLL was not used ("" when there was no refusal). */
const char* agaveViewLoadError(void);

/* Logs the effective backend once, after it has been resolved. */
void agaveViewLogActive(void);

#endif /* AGAVE_VIEW_OPS_H */
