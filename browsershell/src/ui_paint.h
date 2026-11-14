/*
 * ui_paint.h - geometry and the drawing primitives the UI components use.
 *
 * A UiPainter is opaque on purpose: components draw through this API and never
 * see a device context, a GDI+ object or a font handle, so the same component
 * code can be executed by another backend (software/record/GL). A backend
 * creates the painter; the Win32 one lives in ui_paint_gdiplus.h.
 */

#ifndef AGAVE_UI_PAINT_H
#define AGAVE_UI_PAINT_H

#include <stddef.h>

typedef struct UiPainter UiPainter;          /* opaque: backend owns it     */
typedef struct UiFont UiFont;                /* opaque: created by the theme */
typedef struct UiFontFamily UiFontFamily;    /* opaque: theme resource       */
typedef struct UiStringFormat UiStringFormat;/* opaque: theme resource       */
typedef struct UiImage UiImage;              /* opaque: decoded bitmap       */

typedef struct {
    int x, y, w, h;
} UiRect;

typedef enum {
    UI_ALIGN_LEFT = 0,
    UI_ALIGN_CENTER = 1,
    UI_ALIGN_RIGHT = 2
} UiAlign;

typedef enum {
    UI_ICON_NONE = 0,
    UI_ICON_BACK,
    UI_ICON_FORWARD,
    UI_ICON_RELOAD,
    UI_ICON_STOP,
    UI_ICON_MENU,
    UI_ICON_PLUS,
    UI_ICON_CLOSE,
    UI_ICON_SEARCH,
    UI_ICON_CHEVRON_UP,
    UI_ICON_CHEVRON_DOWN,
    UI_ICON_GLOBE,
    UI_ICON_LOCK,
    UI_ICON_ARROW_RIGHT,
    UI_ICON_DOWNLOAD,
    UI_ICON_MINUS,
    UI_ICON_MAXIMIZE,
    UI_ICON_RESTORE
} UiIcon;

/* 0xAARRGGBB */
#define UI_ARGB(a, r, g, b) \
    (((unsigned)(a) << 24) | ((unsigned)(r) << 16) | ((unsigned)(g) << 8) | (unsigned)(b))
#define UI_RGB(r, g, b) UI_ARGB(255, r, g, b)

/* Scale the alpha channel (0..1). factor >= 1 returns the colour unchanged, so
 * a settled animation paints exactly the untinted colour. */
unsigned uiColorScaleAlpha(unsigned argb, float factor);

/* Linear mix a->b by t in 0..1 (per channel, alpha included). */
unsigned uiColorMix(unsigned a, unsigned b, float t);

/* Clip: every draw after this call is limited to `r` (painter device pixels),
 * until uiPainterClipReset() (or the next uiPainterClipRect()). One level is
 * enough for the current browser chrome; nesting arrives with the display
 * list if it is ever needed. */
void uiPainterClipRect(UiPainter* p, UiRect r);
void uiPainterClipReset(UiPainter* p);

void uiFillRect(UiPainter* p, UiRect r, unsigned argb);
void uiFillRoundRect(UiPainter* p, UiRect r, int radius, unsigned argb);
void uiStrokeRoundRect(UiPainter* p, UiRect r, int radius, unsigned argb, float stroke);
void uiFillCircle(UiPainter* p, int cx, int cy, int radius, unsigned argb);
/* Tab silhouette: rounded top corners and (when bottomRadius > 0) rounded
 * bottom corners; 0 gives the squared base that merges into the toolbar. */
void uiFillTabShape(UiPainter* p, UiRect r, int topRadius, int bottomRadius,
                    unsigned argb);
/* Pie slice at (cx, cy): degrees, 0 = +x, positive = clockwise (y grows down). */
void uiFillPie(UiPainter* p, int cx, int cy, int radius, float startAngle,
               float sweep, unsigned argb);
void uiStrokeCircle(UiPainter* p, int cx, int cy, int radius, unsigned argb, float stroke);
void uiLine(UiPainter* p, int x1, int y1, int x2, int y2, unsigned argb, float stroke);
void uiShadow(UiPainter* p, UiRect r, int radius, int spread, unsigned argb);

void uiText(UiPainter* p, const char* utf8, UiRect r, const UiFont* font,
            unsigned argb, UiAlign align);
void uiTextW(UiPainter* p, const wchar_t* text, UiRect r, const UiFont* font,
             unsigned argb, UiAlign align);
void uiIcon(UiPainter* p, UiIcon icon, UiRect r, unsigned argb, float stroke);

/* A decoded image (the favicon loader's bitmap). The handle is backend-private
 * and only ever passed back into the backend, so component code stays free of
 * GDI+ types. */
void uiPaintImage(UiPainter* p, const UiImage* image, UiRect r);

#endif /* AGAVE_UI_PAINT_H */
