#ifndef AGAVE_VIEW_OPS_H
#define AGAVE_VIEW_OPS_H

#include "agave_webview.h"

/* AgaveViewOps lives in agave_webview.h: it is the ABI both the built-in engine
 * adapter and any backend DLL implement (view_ops.c forwards every public call
 * to the table agaveViewOps() returns). */

extern const AgaveViewOps agaveEngineViewOps;

const AgaveViewOps* agaveViewOps(void);

#endif /* AGAVE_VIEW_OPS_H */
