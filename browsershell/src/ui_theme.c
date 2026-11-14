/*
 * ui_theme.c - palette, DPI metrics, fonts and text measurement.
 *
 * The token set and its GDI+ font handles live here; the drawing primitives
 * are command appenders in ui_paint.c, and the GDI+ executor that runs them is
 * ui_paint_gdiplus.c. This file keeps the only GDI+ dependency the UI layer
 * still has: font creation and text measurement (until the text field and the
 * font atlas move behind the backend).
 */

#include "ui_theme.h"
#include "ui_paint_gdiplus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* GDI+ lifetime                                                             */
/* ------------------------------------------------------------------------- */

static ULONG_PTR g_gdiplusToken;
static int g_gdiplusStarted;

static void registerBundledFonts(void);

void uiSpaceShutdown(void)
{
    if (!g_gdiplusStarted)
        return;

    g_gdiplusStarted = 0;
    GdiplusShutdown(g_gdiplusToken);
}

int uiSpaceInit(void)
{
    GdiplusStartupInput input;

    if (g_gdiplusStarted)
        return 1;

    registerBundledFonts();

    memset(&input, 0, sizeof(input));
    input.GdiplusVersion = 1;
    input.SuppressBackgroundThread = FALSE;
    input.SuppressExternalCodecs = TRUE;

    if (GdiplusStartup(&g_gdiplusToken, &input, NULL) != Ok)
        return 0;

    g_gdiplusStarted = 1;
    atexit(uiSpaceShutdown);

    return 1;
}

/* ------------------------------------------------------------------------- */
/* theme                                                                     */
/* ------------------------------------------------------------------------- */

static int scalePx(unsigned dpi, int value)
{
    int scaled = MulDiv(value, (int)dpi, 96);

    return scaled > 0 ? scaled : 1;
}

static COLORREF toColorRef(unsigned argb)
{
    return RGB((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF);
}

static HFONT makeGdiFont(int pixelHeight, int weight, const wchar_t* face)
{
    LOGFONTW lf;

    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -pixelHeight;
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_DEFAULT_PRECIS;
    lf.lfClipPrecision = CLIP_DEFAULT_PRECIS;
    /* ClearType, the same subpixel AA the chrome's GDI+ text now uses: R167
     * chose grayscale here so the EDITs would not be cluster-coloured next to a
     * grayscale chrome, but a grayscale chrome next to ClearType Windows text
     * reads as faded/fuzzy (2026-11-12). Both sides are ClearType now, so the
     * address pill and the tab titles share one look. The EDITs always sit on an
     * opaque pill (WM_CTLCOLOREDIT returns the fill brush), which ClearType
     * requires. */
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    wcsncpy(lf.lfFaceName, face, LF_FACESIZE - 1);

    return CreateFontIndirectW(&lf);
}

/* The build copies `fonts/` next to the executable (fonts/NotoSansSC-*.ttf, the
 * same files the engine registers in FontCachePS.cpp). Register them privately
 * here too so the chrome gets the intended CJK face without depending on the
 * engine having started (--ui-shot never starts one) or on the face being
 * installed system-wide. Idempotent: AddFontResourceEx ref-counts. */
static void registerBundledFonts(void)
{
    wchar_t exe[MAX_PATH];
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW data;
    HANDLE find;
    DWORD len;

    len = GetModuleFileNameW(NULL, exe, MAX_PATH);

    if (!len || len >= MAX_PATH)
        return;

    {
        wchar_t* slash = wcsrchr(exe, L'\\');

        if (!slash)
            return;

        slash[1] = 0;
    }

    _snwprintf(pattern, MAX_PATH, L"%sfonts\\*.ttf", exe);
    pattern[MAX_PATH - 1] = 0;

    find = FindFirstFileW(pattern, &data);

    if (find == INVALID_HANDLE_VALUE)
        return;

    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            wchar_t path[MAX_PATH];

            _snwprintf(path, MAX_PATH, L"%sfonts\\%s", exe, data.cFileName);
            path[MAX_PATH - 1] = 0;
            AddFontResourceExW(path, FR_PRIVATE, 0);
        }
    } while (FindNextFileW(find, &data));

    FindClose(find);
}

static void freeFonts(UiTheme* theme)
{
    if (!theme)
        return;

    if (theme->hfont_ui) { DeleteObject(theme->hfont_ui); theme->hfont_ui = NULL; }
    if (theme->hfont_small) { DeleteObject(theme->hfont_small); theme->hfont_small = NULL; }
    if (theme->hfont_address) { DeleteObject(theme->hfont_address); theme->hfont_address = NULL; }

    if (theme->font_ui) { GdipDeleteFont((GpFont*)theme->font_ui); theme->font_ui = NULL; }
    if (theme->font_small) { GdipDeleteFont((GpFont*)theme->font_small); theme->font_small = NULL; }
    if (theme->font_address) { GdipDeleteFont((GpFont*)theme->font_address); theme->font_address = NULL; }

    if (theme->fmt_left) { GdipDeleteStringFormat((GpStringFormat*)theme->fmt_left); theme->fmt_left = NULL; }
    if (theme->fmt_center) { GdipDeleteStringFormat((GpStringFormat*)theme->fmt_center); theme->fmt_center = NULL; }
    if (theme->fmt_right) { GdipDeleteStringFormat((GpStringFormat*)theme->fmt_right); theme->fmt_right = NULL; }

    if (theme->family) { GdipDeleteFontFamily((GpFontFamily*)theme->family); theme->family = NULL; }
}

static UiFont* makeFont(GpFontFamily* family, int pixelHeight)
{
    GpFont* font = NULL;

    if (!family)
        return NULL;

    if (GdipCreateFont(family, (REAL)pixelHeight, FontStyleRegular, UnitPixel,
                       &font) != Ok)
        return NULL;

    return (UiFont*)font;
}

static GpStringFormat* makeFormat(UiAlign align)
{
    GpStringFormat* format = NULL;

    if (GdipCreateStringFormat(0, LANG_NEUTRAL, &format) != Ok)
        return NULL;

    GdipSetStringFormatFlags(format, StringFormatFlagsNoWrap);
    GdipSetStringFormatTrimming(format, StringTrimmingEllipsisCharacter);
    GdipSetStringFormatHotkeyPrefix(format, HotkeyPrefixNone);
    GdipSetStringFormatLineAlign(format, StringAlignmentCenter);

    if (align == UI_ALIGN_CENTER)
        GdipSetStringFormatAlign(format, StringAlignmentCenter);
    else if (align == UI_ALIGN_RIGHT)
        GdipSetStringFormatAlign(format, StringAlignmentFar);
    else
        GdipSetStringFormatAlign(format, StringAlignmentNear);

    return format;
}

static void createFonts(UiTheme* theme)
{
    /* One family has to cover Latin AND CJK: GDI+ DrawString does no
     * cross-script family linking, so asking for Segoe UI and drawing Chinese
     * gets GDI's substitute face (SimSun-ish) while the Latin runs stay Segoe -
     * two different typefaces on one row, which is what "中英文字体不统一"
     * looked like. Both YaHei and the bundled Noto Sans SC carry Latin + CJK,
     * so whichever is installed keeps the chrome consistent. */
    static const wchar_t* const kFaces[] = {
        L"Microsoft YaHei UI",
        L"Microsoft YaHei",
        L"Noto Sans SC",
        L"Segoe UI",
        L"Arial"
    };
    const wchar_t* face = kFaces[0];
    int dpi = (int)theme->dpi;
    int i;

    theme->family = NULL;

    for (i = 0; i < (int)(sizeof(kFaces) / sizeof(kFaces[0])); ++i) {
        GpFontFamily* family = NULL;

        if (GdipCreateFontFamilyFromName(kFaces[i], NULL, &family) == Ok && family) {
            theme->family = (UiFontFamily*)family;
            face = kFaces[i];
            break;
        }
    }

    theme->hfont_ui = makeGdiFont(scalePx(dpi, 13), FW_NORMAL, face);
    theme->hfont_small = makeGdiFont(scalePx(dpi, 11), FW_NORMAL, face);
    theme->hfont_address = makeGdiFont(scalePx(dpi, 14), FW_NORMAL, face);

    {
        GpFontFamily* family = (GpFontFamily*)theme->family;

        theme->font_ui = makeFont(family, scalePx(dpi, 13));
        theme->font_small = makeFont(family, scalePx(dpi, 11));
        theme->font_address = makeFont(family, scalePx(dpi, 14));
    }

    theme->fmt_left = (UiStringFormat*)makeFormat(UI_ALIGN_LEFT);
    theme->fmt_center = (UiStringFormat*)makeFormat(UI_ALIGN_CENTER);
    theme->fmt_right = (UiStringFormat*)makeFormat(UI_ALIGN_RIGHT);
}

static void applyPalette(UiTheme* theme)
{
    if (theme->kind == UI_THEME_DARK) {
        /* Chrome dark (incognito) sampled from the reference screenshots:
         * frame #1F2020, tab/toolbar #3C3C3C, pill #282828, hover #474747,
         * icon-button hover #505050, focus ring #A8C7FA. The toolbar is
         * LIGHTER than the tab strip and the pill is DARKER than both, which
         * is what gives Chrome's chrome its depth. */
        theme->window = UI_RGB(0x3C, 0x3C, 0x3C);
        theme->chrome = UI_RGB(0x1F, 0x20, 0x20);
        theme->toolbar = UI_RGB(0x3C, 0x3C, 0x3C);
        theme->surface = UI_RGB(0x3C, 0x3C, 0x3C);
        theme->surface_alt = UI_RGB(0x1F, 0x1F, 0x1F);
        theme->hover = UI_RGB(0x47, 0x47, 0x47);
        theme->pressed = UI_RGB(0x56, 0x56, 0x56);
        theme->field = UI_RGB(0x28, 0x28, 0x28);
        theme->field_hover = UI_RGB(0x45, 0x45, 0x45);
        /* Hover fill == the pill's hover border colour ("背景色和边框一致"), so
         * the pill reads as one flat shape while the pointer is on it. #454545
         * is the sampled Chrome value and reads well against the #3C3C3C
         * toolbar; the light theme is the one that needed a smaller step. */
        theme->border_strong = UI_RGB(0x45, 0x45, 0x45);
        theme->field_focus = UI_RGB(0x3C, 0x3C, 0x3C);
        theme->border = UI_RGB(0x37, 0x37, 0x37);
        theme->icon = UI_RGB(0xC4, 0xC7, 0xC5);
        theme->text = UI_RGB(0xE8, 0xEA, 0xED);
        theme->text_muted = UI_RGB(0x9A, 0xA0, 0xA6);
        theme->text_faint = UI_RGB(0x7A, 0x7F, 0x85);
        theme->accent = UI_RGB(0x8A, 0xB4, 0xF8);
        theme->accent_soft = UI_RGB(0x1F, 0x3A, 0x5F);
        theme->danger = UI_RGB(0xF2, 0x8B, 0x82);
        theme->danger_soft = UI_RGB(0x3A, 0x24, 0x22);
        theme->shadow = UI_ARGB(0x80, 0x00, 0x00, 0x00);

        theme->tab_hover = UI_RGB(0x47, 0x47, 0x47);
        theme->tab_pressed = UI_RGB(0x50, 0x50, 0x50);
        theme->tab_close_hover = UI_RGB(0x5A, 0x5A, 0x5A);
        theme->tab_close_pressed = UI_RGB(0x6A, 0x6A, 0x6A);
        /* Dark gray: reads against the #1F2020 strip without becoming a border. */
        theme->tab_sep = UI_RGB(0x3C, 0x40, 0x43);
        theme->button_hover = UI_RGB(0x50, 0x50, 0x50);
        theme->button_pressed = UI_RGB(0x5A, 0x5A, 0x5A);
        theme->close_hover = UI_RGB(0x4A, 0x4A, 0x4A);
        theme->focus_ring = UI_RGB(0xA8, 0xC7, 0xFA);
        theme->window_close_hover = UI_RGB(0xC4, 0x2B, 0x1C);

        theme->menu_bg = UI_RGB(0x1F, 0x1F, 0x1F);
        theme->menu_hover = UI_RGB(0x3C, 0x40, 0x43);
        theme->menu_border = UI_RGB(0x37, 0x37, 0x37);
        theme->menu_sep = UI_RGB(0x37, 0x37, 0x37);
        theme->menu_text_disabled = UI_RGB(0x7A, 0x7A, 0x7A);
        theme->menu_shortcut = UI_RGB(0x9A, 0xA0, 0xA6);
        theme->menu_icon = UI_RGB(0xC8, 0xC8, 0xC8);
        theme->menu_shadow = UI_ARGB(0x66, 0x00, 0x00, 0x00);
    } else {
        theme->window = UI_RGB(0xFF, 0xFF, 0xFF);
        theme->chrome = UI_RGB(0xDE, 0xE1, 0xE6);
        theme->toolbar = UI_RGB(0xFF, 0xFF, 0xFF);
        theme->surface = UI_RGB(0xFF, 0xFF, 0xFF);
        theme->surface_alt = UI_RGB(0xF1, 0xF3, 0xF4);
        theme->hover = UI_RGB(0xE8, 0xEA, 0xED);
        theme->pressed = UI_RGB(0xDA, 0xDC, 0xE0);
        theme->field = UI_RGB(0xF1, 0xF3, 0xF4);
        /* One small step darker than the pill, not #BDC1C6: that was a grey
         * block, and the pointer barely has to change the field's look. */
        theme->field_hover = UI_RGB(0xE6, 0xE9, 0xEC);
        theme->field_focus = UI_RGB(0xFF, 0xFF, 0xFF);
        theme->border = UI_RGB(0xDA, 0xDC, 0xE0);
        theme->border_strong = UI_RGB(0xE6, 0xE9, 0xEC);
        /* Enabled glyphs are the ones that must read as "available": at #5F6368
         * they were only ~35 levels away from text_faint, so a can-go-back arrow
         * and a dead one looked alike. Same graphite as the text now; the
         * disabled state keeps text_faint, which is the real separator. */
        theme->icon = UI_RGB(0x20, 0x21, 0x24);
        theme->text = UI_RGB(0x20, 0x21, 0x24);
        theme->text_muted = UI_RGB(0x5F, 0x63, 0x68);
        theme->text_faint = UI_RGB(0x80, 0x86, 0x8B);
        theme->accent = UI_RGB(0x1A, 0x73, 0xE8);
        theme->accent_soft = UI_RGB(0xE8, 0xF0, 0xFE);
        theme->danger = UI_RGB(0xD9, 0x30, 0x25);
        theme->danger_soft = UI_RGB(0xFC, 0xE8, 0xE6);
        theme->shadow = UI_ARGB(0x33, 0x00, 0x00, 0x00);

        theme->tab_hover = UI_RGB(0xD3, 0xD6, 0xDB);
        theme->tab_pressed = UI_RGB(0xC2, 0xC6, 0xCC);
        theme->tab_close_hover = UI_RGB(0xD0, 0xD3, 0xD8);
        theme->tab_close_pressed = UI_RGB(0xB4, 0xB9, 0xC0);
        /* Pale white: the light strip is #DEE1E6, so the hairline is lighter. */
        theme->tab_sep = UI_RGB(0xF4, 0xF6, 0xF8);
        theme->button_hover = UI_RGB(0xF1, 0xF3, 0xF4);
        theme->button_pressed = UI_RGB(0xE3, 0xE5, 0xE8);
        theme->close_hover = UI_RGB(0xE8, 0xEA, 0xED);
        theme->focus_ring = UI_RGB(0x1A, 0x73, 0xE8);
        theme->window_close_hover = UI_RGB(0xE8, 0x11, 0x23);

        theme->menu_bg = UI_RGB(0xFF, 0xFF, 0xFF);
        theme->menu_hover = UI_RGB(0xF1, 0xF3, 0xF4);
        theme->menu_border = UI_RGB(0xDA, 0xDC, 0xE0);
        theme->menu_sep = UI_RGB(0xE8, 0xEA, 0xED);
        theme->menu_text_disabled = UI_RGB(0xB0, 0xB4, 0xB8);
        theme->menu_shortcut = UI_RGB(0x5F, 0x63, 0x68);
        theme->menu_icon = UI_RGB(0x5F, 0x63, 0x68);
        theme->menu_shadow = UI_ARGB(0x33, 0x00, 0x00, 0x00);
    }

    theme->field_color = toColorRef(theme->field);
    theme->field_hover_color = toColorRef(theme->field_hover);
    theme->field_focus_color = toColorRef(theme->field_focus);
    theme->text_color = toColorRef(theme->text);

    if (theme->field_brush) { DeleteObject(theme->field_brush); theme->field_brush = NULL; }
    if (theme->field_hover_brush) { DeleteObject(theme->field_hover_brush); theme->field_hover_brush = NULL; }
    if (theme->field_focus_brush) { DeleteObject(theme->field_focus_brush); theme->field_focus_brush = NULL; }
    if (theme->surface_brush) { DeleteObject(theme->surface_brush); theme->surface_brush = NULL; }

    theme->field_brush = CreateSolidBrush(theme->field_color);
    theme->field_hover_brush = CreateSolidBrush(theme->field_hover_color);
    theme->field_focus_brush = CreateSolidBrush(theme->field_focus_color);
    theme->surface_brush = CreateSolidBrush(toColorRef(theme->surface));
}

static void applyMetrics(UiTheme* theme)
{
    unsigned dpi = theme->dpi;

    theme->tabstrip_h = scalePx(dpi, 40);
    theme->toolbar_h = scalePx(dpi, 44);
    theme->find_h = scalePx(dpi, 40);
    theme->status_h = scalePx(dpi, 24);
    theme->tab_h = scalePx(dpi, 32);
    /* Chrome's shrinking rules (user-measured), applied to the tab *rect*: a
     * background tab bottoms out at 16 px (exactly its favicon), the active one
     * at 36 px - it is the tab being read, so it keeps more room before the
     * icon has to go and only the close chip is left. */
    theme->tab_min_w = scalePx(dpi, 16);
    theme->tab_active_min_w = scalePx(dpi, 36);
    theme->tab_max_w = scalePx(dpi, 220);
    theme->tab_gap = scalePx(dpi, 2);
    theme->tab_radius = scalePx(dpi, 8);
    theme->strip_pad = scalePx(dpi, 8);
    theme->window_btn_w = scalePx(dpi, 46);
    theme->button_w = scalePx(dpi, 32);
    theme->button_h = scalePx(dpi, 32);
    theme->button_radius = scalePx(dpi, 8);
    theme->address_h = scalePx(dpi, 32);
    theme->address_radius = scalePx(dpi, 16);
    theme->address_pad = scalePx(dpi, 12);
    theme->find_field_h = scalePx(dpi, 30);
    theme->find_field_w = scalePx(dpi, 360);
    theme->status_pad = scalePx(dpi, 10);
    theme->content_top = 0;

    /* Chrome menus: 30 px rows at 96 DPI, 12 px side padding, 8 px panel
     * radius, 4 px item highlight radius. */
    theme->menu_item_h = scalePx(dpi, 30);
    theme->menu_sep_h = scalePx(dpi, 9);
    theme->menu_pad_x = scalePx(dpi, 12);
    theme->menu_pad_y = scalePx(dpi, 8);
    theme->menu_radius = scalePx(dpi, 8);
    theme->menu_item_radius = scalePx(dpi, 4);
    theme->menu_icon_col = scalePx(dpi, 26);
    theme->menu_min_w = scalePx(dpi, 180);
    theme->menu_max_w = scalePx(dpi, 460);
    theme->menu_gap = scalePx(dpi, 24);
}

void uiThemeInit(UiTheme* theme, UiThemeKind kind, unsigned dpi)
{
    if (!theme)
        return;

    memset(theme, 0, sizeof(*theme));

    if (!uiSpaceInit())
        return;

    theme->kind = kind;
    theme->dpi = dpi ? dpi : 96u;
    theme->scale = (float)theme->dpi / 96.0f;

    applyPalette(theme);
    applyMetrics(theme);
    createFonts(theme);
}

void uiThemeSetDpi(UiTheme* theme, unsigned dpi)
{
    if (!theme || dpi == 0 || dpi == theme->dpi)
        return;

    freeFonts(theme);
    theme->dpi = dpi;
    theme->scale = (float)dpi / 96.0f;
    applyMetrics(theme);
    createFonts(theme);
}

void uiThemeFree(UiTheme* theme)
{
    if (!theme)
        return;

    freeFonts(theme);

    if (theme->field_brush) { DeleteObject(theme->field_brush); theme->field_brush = NULL; }
    if (theme->field_hover_brush) { DeleteObject(theme->field_hover_brush); theme->field_hover_brush = NULL; }
    if (theme->field_focus_brush) { DeleteObject(theme->field_focus_brush); theme->field_focus_brush = NULL; }
    if (theme->surface_brush) { DeleteObject(theme->surface_brush); theme->surface_brush = NULL; }
}

int uiThemeScale(const UiTheme* theme, int value)
{
    if (!theme)
        return value;

    return scalePx(theme->dpi, value);
}

/* ------------------------------------------------------------------------- */
/* rect helpers                                                              */
/* ------------------------------------------------------------------------- */

UiRect uiRectMake(int x, int y, int w, int h)
{
    UiRect r;

    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;

    return r;
}

int uiRectContains(UiRect r, int x, int y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

UiRect uiRectInset(UiRect r, int dx, int dy)
{
    r.x += dx;
    r.y += dy;
    r.w -= dx * 2;
    r.h -= dy * 2;

    if (r.w < 0)
        r.w = 0;
    if (r.h < 0)
        r.h = 0;

    return r;
}

UiRect uiRectUnion(UiRect a, UiRect b)
{
    int left;
    int top;
    int right;
    int bottom;

    if (a.w <= 0 || a.h <= 0)
        return b;
    if (b.w <= 0 || b.h <= 0)
        return a;

    left = a.x < b.x ? a.x : b.x;
    top = a.y < b.y ? a.y : b.y;
    right = (a.x + a.w) > (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    bottom = (a.y + a.h) > (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);

    return uiRectMake(left, top, right - left, bottom - top);
}

/* ------------------------------------------------------------------------- */
/* text measurement                                                          */
/* ------------------------------------------------------------------------- */

static GpBitmap* g_measureBitmap;
static GpGraphics* g_measureGraphics;

static GpGraphics* measureGraphics(void)
{
    if (g_measureGraphics)
        return g_measureGraphics;

    if (!uiSpaceInit())
        return NULL;

    if (GdipCreateBitmapFromScan0(1, 1, 4, PixelFormat32bppPARGB, NULL,
                                  &g_measureBitmap) != Ok || !g_measureBitmap)
        return NULL;

    if (GdipGetImageGraphicsContext(g_measureBitmap, &g_measureGraphics) != Ok ||
        !g_measureGraphics)
        return NULL;

    GdipSetTextRenderingHint(g_measureGraphics, TextRenderingHintAntiAliasGridFit);

    return g_measureGraphics;
}

int uiMeasureTextW(const UiTheme* theme, const UiFont* font, const wchar_t* text,
                   int* width, int* height)
{
    GpGraphics* graphics;
    RectF box;
    RectF bounds;

    if (width)
        *width = 0;
    if (height)
        *height = 0;

    if (!theme || !font || !text || !text[0])
        return 1;

    graphics = measureGraphics();

    if (!graphics)
        return 0;

    box.X = 0.0f;
    box.Y = 0.0f;
    box.Width = 100000.0f;
    box.Height = 1000.0f;

    if (GdipMeasureString(graphics, text, -1, (GpFont*)font, &box,
                          (GpStringFormat*)theme->fmt_left,
                          &bounds, NULL, NULL) != Ok)
        return 0;

    if (width)
        *width = (int)(bounds.Width + 0.999f);
    if (height)
        *height = (int)(bounds.Height + 0.999f);

    return 1;
}

int uiMeasureText(const UiTheme* theme, const UiFont* font, const char* utf8,
                  int* width, int* height)
{
    wchar_t wide[1024];

    if (width)
        *width = 0;
    if (height)
        *height = 0;

    if (!utf8 || !utf8[0])
        return 1;

    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, 1024) <= 0)
        return 0;

    return uiMeasureTextW(theme, font, wide, width, height);
}
