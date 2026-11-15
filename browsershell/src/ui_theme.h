/*
 * ui_theme.h - design tokens, fonts and DPI scaling.
 *
 * Everything is measured from a 96-DPI baseline and scaled by uiThemeScale(),
 * so a 125%/150% monitor gets a proportional chrome instead of a stretched one.
 * Geometry and the drawing primitives live in ui_paint.h; this header only
 * carries the token set and the font handles those primitives take.
 *
 * Windows types still appear here (HBRUSH / HFONT / COLORREF): they are what
 * the native EDIT controls need for their background and font. They go away
 * with the self-drawn text field (docs/task-ui-compositor.md, B2).
 */

#ifndef AGAVE_UI_THEME_H
#define AGAVE_UI_THEME_H

#include <windows.h>
#include "ui_paint.h"

typedef enum {
    UI_THEME_LIGHT = 0,
    UI_THEME_DARK = 1
} UiThemeKind;

typedef struct UiTheme {
    UiThemeKind kind;
    unsigned    dpi;
    float       scale;

    /* palette */
    unsigned window;        /* content/page canvas */
    unsigned chrome;        /* tab strip */
    unsigned toolbar;       /* toolbar + find row */
    unsigned surface;       /* active tab / popup */
    unsigned surface_alt;   /* unused: the status bubble follows the active tab */
    unsigned hover;
    unsigned pressed;
    unsigned field;         /* address pill / find pill */
    unsigned field_hover;
    unsigned field_focus;   /* pill while the EDIT owns focus */
    unsigned border;
    unsigned border_strong;
    unsigned icon;          /* toolbar glyphs */
    unsigned text;
    unsigned text_muted;
    unsigned text_faint;
    unsigned accent;
    unsigned accent_soft;
    unsigned danger;
    unsigned danger_soft;
    unsigned shadow;

    /* Interaction tints lifted from Chrome's dark UI (screenshots in the
     * design doc): tabs and toolbar glyphs get their own neutral grays, the
     * focused address pill a light-blue ring, window close a Windows red. */
    unsigned tab_hover;          /* inactive tab under the pointer */
    unsigned tab_pressed;        /* inactive tab while the button is held */
    unsigned tab_close_hover;    /* circular close chip inside a tab */
    unsigned tab_close_pressed;  /* close chip while the button is held */
    unsigned tab_sep;            /* hairline between two resting tabs */
    unsigned button_hover;       /* circular hover behind toolbar icons */
    unsigned button_pressed;
    unsigned close_hover;        /* find-bar close / neutral chips */
    unsigned focus_ring;         /* address + find field focus ring */
    unsigned window_close_hover; /* title-bar X, Chrome/Win11 red */

    /* Self-drawn menus (Chrome's context menu look). */
    unsigned menu_bg;
    unsigned menu_hover;
    unsigned menu_border;
    unsigned menu_sep;
    unsigned menu_text_disabled;
    unsigned menu_shortcut;
    unsigned menu_icon;
    unsigned menu_shadow;

    /* metrics (device px, already scaled) */
    int tabstrip_h;
    int toolbar_h;
    int find_h;
    int status_h;
    int tab_h;
    int tab_min_w;         /* background tab rect floor (16@96) = its favicon */
    int tab_active_min_w;  /* active tab rect floor (36@96): the one being read */
    int tab_max_w;
    int tab_gap;
    int tab_radius;
    int strip_pad;
    int window_btn_w;
    int button_w;
    int button_h;
    int button_radius;
    int address_h;
    int address_radius;
    int address_pad;
    int find_field_h;
    int find_field_w;
    int status_pad;
    int content_top;

    /* menu metrics (device px, already scaled) */
    int menu_item_h;
    int menu_sep_h;
    int menu_pad_x;
    int menu_pad_y;
    int menu_radius;
    int menu_item_radius;
    int menu_icon_col;
    int menu_min_w;
    int menu_max_w;
    int menu_gap;

    UiFont* font_ui;
    UiFont* font_small;
    UiFont* font_address;
    UiFontFamily* family;

    UiStringFormat* fmt_left;
    UiStringFormat* fmt_center;
    UiStringFormat* fmt_right;
} UiTheme;

/* GDI+ lifetime. uiSpaceInit is idempotent and installs an atexit shutdown. */
int  uiSpaceInit(void);
void uiSpaceShutdown(void);

void uiThemeInit(UiTheme* theme, UiThemeKind kind, unsigned dpi);
void uiThemeSetDpi(UiTheme* theme, unsigned dpi);
void uiThemeFree(UiTheme* theme);

int uiThemeScale(const UiTheme* theme, int value);

/* 1 when this process runs with AGB_SHELL_HIDDEN=1 (headless tests): the shell
 * window is never shown, so an overlay that calls ShowWindow() would put a
 * stray popup on the user's desktop for a window nobody asked for. Code that
 * shows an overlay consults this: the surface is still built and can still be
 * driven by messages, it just stays off the screen. */
int uiHiddenRun(void);

int  uiRectContains(UiRect r, int x, int y);
UiRect uiRectInset(UiRect r, int dx, int dy);
UiRect uiRectMake(int x, int y, int w, int h);
/* Smallest rect covering both; an empty rect (w or h <= 0) is ignored. */
UiRect uiRectUnion(UiRect a, UiRect b);

/* Text extents for layout (menu width, shortcut column). Returns 1 on
 * success; widths are ceil'ed device pixels. */
int  uiMeasureText(const UiTheme* theme, const UiFont* font, const char* utf8,
                   int* width, int* height);
int  uiMeasureTextW(const UiTheme* theme, const UiFont* font, const wchar_t* text,
                    int* width, int* height);

#endif /* AGAVE_UI_THEME_H */
