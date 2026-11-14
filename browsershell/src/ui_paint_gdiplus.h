/*
 * ui_paint_gdiplus.h - the Win32/GDI+ painter backend.
 *
 * Only platform code (main.c, the overlay hosts) includes this. UI components
 * see the opaque UiPainter from ui_paint.h and never learn what it wraps.
 * The next backend (record / software / GL) adds its own header next to this
 * one; nothing in ui_chrome.c / ui_widgets.c changes when that happens.
 */

#ifndef AGAVE_UI_PAINT_GDIPLUS_H
#define AGAVE_UI_PAINT_GDIPLUS_H

#include <windows.h>
#include "gdiplus_c.h"
#include "ui_theme.h"

/* Create a painter over a device context. NULL on failure. */
UiPainter* uiPaintBeginHdc(HDC hdc, const UiTheme* theme, int width, int height);

/* Create a painter over a caller-owned GDI+ graphics (the layered overlays
 * paint into a 32bppPARGB bitmap). Like the HDC path, uiPaintEnd deletes the
 * graphics: the caller must not delete it again. */
UiPainter* uiPaintBeginGraphics(GpGraphics* graphics, const UiTheme* theme,
                                int width, int height);

void uiPaintEnd(UiPainter* p);

#endif /* AGAVE_UI_PAINT_GDIPLUS_H */
