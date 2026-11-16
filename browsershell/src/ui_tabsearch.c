/*
 * ui_tabsearch.c - Chrome's "Search tabs" popup, as content (P4d).
 *
 * No window, no capture, no layered present: the shell puts this content on a
 * popup carrier (platform_win32.c) and feeds it UiPointerEvent / UiKeyEvent /
 * UiImeEvent. It paints into a UiPainter, owns the snapshot, the filter field,
 * the focus ring and the scroll model; the carrier owns the window, the mouse
 * capture, the caret-blink clock and UpdateLayeredWindow.
 *
 * It is deliberately *not* modal: while it is open the carrier holds the mouse
 * (an outside click dismisses it, like a menu), and the shell keeps the
 * keyboard and forwards the translated keys here. The filter is the same
 * offscreen UiTextEdit as the address and find boxes (a layered window cannot
 * host a native EDIT), so selection, drag, clipboard and IME behave alike.
 *
 * The caller owns the data: it hands over a snapshot array (open tabs first,
 * then recently closed) whenever the model changes, and gets callbacks -
 * activate (open the tab, or reopen the closed one) and close (open tabs only).
 */

#include "ui_tabsearch.h"
#include "ui_textedit.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "agb_log.h"
#include "ui_widgets.h"

#define TS_WIDTH       360
#define TS_SEARCH_H    50
#define TS_HEADER_H    30
#define TS_ROW_H       46
#define TS_FAVICON     28
#define TS_MARGIN      2
#define TS_SCROLL_W    4
#define TS_SCROLL_MIN  24
#define TS_FIELD_INSET 8
/* One wheel notch; ui_event.h carries the raw delta the OS sent. */
#define TS_WHEEL_DELTA 120

enum {
    TS_ROW_ITEM = 0,       /* a tab (open or closed) */
    TS_ROW_HEADER          /* a section caption, not selectable */
};

/* The popup's own tab-stop ring: the search field -> an item -> its close icon
 * -> the next item -> ... The close icon is skipped for recently closed tabs
 * (they have no chip). */
enum {
    TS_FOCUS_SEARCH = 0,
    TS_FOCUS_ITEM,
    TS_FOCUS_CLOSE
};

typedef struct {
    int kind;             /* TS_ROW_ITEM / TS_ROW_HEADER */
    int item;             /* index into items[] */
    const char* label;    /* header caption */
} TsRow;

typedef struct {
    const UiTheme* theme;
    UiTabSearchCallbacks cb;

    UiTabSearchItem items[UI_TABSEARCH_MAX_ITEMS];
    int item_count;

    /* The filter is the same offscreen field the address and find boxes use:
     * selection, drag, caret movement, clipboard and IME all behave alike. */
    UiTextEdit query;
    TsRow rows[UI_TABSEARCH_MAX_ITEMS + 4];
    int row_count;
    int selected;         /* keyboard focus row (ITEM/CLOSE), -1 */
    int focus_kind;       /* TS_FOCUS_SEARCH / ITEM / CLOSE */
    int hover_row;        /* row under the pointer: visual only */
    int hover_close;      /* pointer on that row's close chip */
    int scroll_y;         /* pixels hidden above the list */
    int content_h;        /* full list height below the search row */
    int dragging_scroll;  /* the scrollbar thumb is being dragged */
    int scroll_drag_offset;
    int wheel_accum;      /* wheel leftovers (precision touchpads) */
    int caret_on;         /* blink phase of the query caret */
    UiRect origin;        /* screen position of the surface */
    int width;            /* panel size, without the TS_MARGIN border */
    int height;
    int dirty;            /* state changed: the orchestration repaints */
    int open;             /* logical state; the carrier may be hidden */
} UiTabSearch;

static UiTabSearch g_ts;

static void tsDirty(void)
{
    g_ts.dirty = 1;
}

static int tsScale(int v)
{
    return uiThemeScale(g_ts.theme, v);
}

static int tsLowerHas(const char* haystack, const char* needle)
{
    size_t nlen = strlen(needle);
    size_t i;

    if (nlen == 0)
        return 1;

    for (; *haystack; ++haystack) {
        for (i = 0; i < nlen; ++i) {
            char a = haystack[i];
            char b = needle[i];

            if (!a)
                return 0;
            if (a >= 'A' && a <= 'Z')
                a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z')
                b = (char)(b - 'A' + 'a');
            if (a != b)
                break;
        }

        if (i == nlen)
            return 1;
    }

    return 0;
}

static void tsHostOf(const char* url, char* out, size_t out_size)
{
    const char* start = url;
    const char* slash;
    size_t len;

    if (strncmp(url, "http://", 7) == 0)
        start = url + 7;
    else if (strncmp(url, "https://", 8) == 0)
        start = url + 8;
    else if (strncmp(url, "file:///", 8) == 0)
        start = url + 8;

    slash = strchr(start, '/');
    len = slash ? (size_t)(slash - start) : strlen(start);

    if (len >= out_size)
        len = out_size - 1;

    memcpy(out, start, len);
    out[len] = 0;
}

static void tsAgeLabel(char* out, size_t out_size, int age_ms)
{
    if (age_ms < 0)
        age_ms = 0;

    if (age_ms < 60000)
        _snprintf(out, out_size, "just now");
    else if (age_ms < 3600000)
        _snprintf(out, out_size, "%d min ago", age_ms / 60000);
    else if (age_ms < 86400000)
        _snprintf(out, out_size, "%d h ago", age_ms / 3600000);
    else
        _snprintf(out, out_size, "%d d ago", age_ms / 86400000);

    out[out_size - 1] = 0;
}

static int tsListHeight(void);

static void tsRebuildRows(void)
{
    int open_header_done = 0;
    int closed_header_done = 0;
    int max_rows = (int)(sizeof(g_ts.rows) / sizeof(g_ts.rows[0])) - 1;
    int i;

    g_ts.row_count = 0;
    g_ts.selected = -1;

    for (i = 0; i < g_ts.item_count && g_ts.row_count < max_rows; ++i) {
        UiTabSearchItem* item = &g_ts.items[i];
        int matches = tsLowerHas(item->title, g_ts.query.text) ||
                      tsLowerHas(item->url, g_ts.query.text);

        if (!matches)
            continue;

        if (item->kind == UI_TABSEARCH_OPEN && !open_header_done) {
            g_ts.rows[g_ts.row_count].kind = TS_ROW_HEADER;
            g_ts.rows[g_ts.row_count].item = -1;
            g_ts.rows[g_ts.row_count].label = "Open tabs";
            ++g_ts.row_count;
            open_header_done = 1;
        }

        if (item->kind == UI_TABSEARCH_CLOSED && !closed_header_done) {
            g_ts.rows[g_ts.row_count].kind = TS_ROW_HEADER;
            g_ts.rows[g_ts.row_count].item = -1;
            g_ts.rows[g_ts.row_count].label = "Recently closed";
            ++g_ts.row_count;
            closed_header_done = 1;
        }

        g_ts.rows[g_ts.row_count].kind = TS_ROW_ITEM;
        g_ts.rows[g_ts.row_count].item = i;
        g_ts.rows[g_ts.row_count].label = NULL;
        ++g_ts.row_count;
    }

    if (g_ts.row_count == 0) {
        g_ts.rows[0].kind = TS_ROW_HEADER;
        g_ts.rows[0].item = -1;
        g_ts.rows[0].label = g_ts.query.text[0] ? "No matching tabs" : "No tabs";
        g_ts.row_count = 1;
    }

    for (i = 0; i < g_ts.row_count; ++i) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM) {
            g_ts.selected = i;
            break;
        }
    }

    g_ts.content_h = tsListHeight();
}

static int tsListHeight(void)
{
    int headers = 0;
    int items = 0;
    int i;

    for (i = 0; i < g_ts.row_count; ++i) {
        if (g_ts.rows[i].kind == TS_ROW_HEADER)
            ++headers;
        else
            ++items;
    }

    return headers * tsScale(TS_HEADER_H) + items * tsScale(TS_ROW_H);
}

/* ------------------------------------------------------------------------- */
/* scrollbar geometry                                                         */
/* ------------------------------------------------------------------------- */

static void tsClampScroll(void);
static int tsScrollView(void)
{
    return g_ts.height - tsScale(TS_SEARCH_H);
}

static int tsScrollbarVisible(void)
{
    return g_ts.content_h > tsScrollView() && tsScrollView() > 0;
}

/* Space the rows leave free on the right while the scrollbar is shown. */
static int tsScrollReserve(void)
{
    return tsScrollbarVisible() ? tsScale(TS_SCROLL_W + 6) : 0;
}

static UiRect tsScrollTrack(void)
{
    int view = tsScrollView();
    int x = TS_MARGIN + g_ts.width - tsScale(TS_SCROLL_W + 6);
    int y = TS_MARGIN + tsScale(TS_SEARCH_H) + tsScale(4);
    int h = view - tsScale(8);

    if (h < tsScale(TS_SCROLL_MIN))
        h = tsScale(TS_SCROLL_MIN);

    return uiRectMake(x, y, tsScale(TS_SCROLL_W), h);
}

static UiRect tsScrollThumb(void)
{
    UiRect track = tsScrollTrack();
    int view = tsScrollView();
    int max = g_ts.content_h > view ? g_ts.content_h - view : 0;
    int thumb_h;
    int y;

    if (max <= 0)
        return track;

    thumb_h = (int)((long long)track.h * view / g_ts.content_h);
    if (thumb_h < tsScale(TS_SCROLL_MIN))
        thumb_h = tsScale(TS_SCROLL_MIN);
    if (thumb_h > track.h)
        thumb_h = track.h;

    y = track.y + (int)((long long)g_ts.scroll_y * (track.h - thumb_h) / max);
    return uiRectMake(track.x, y, track.w, thumb_h);
}

/* 1 when the point is on the scrollbar; *on_thumb says whether it is the thumb
 * (drag) or the track (jump). */
static int tsScrollbarHit(int x, int y, int* on_thumb)
{
    UiRect track;
    UiRect thumb;

    if (!tsScrollbarVisible())
        return 0;

    track = tsScrollTrack();
    if (x < track.x - tsScale(4) || x >= track.x + track.w + tsScale(4) ||
        y < track.y || y >= track.y + track.h)
        return 0;

    thumb = tsScrollThumb();
    if (on_thumb)
        *on_thumb = (y >= thumb.y && y < thumb.y + thumb.h);
    return 1;
}

static void tsScrollFromThumb(int thumb_y)
{
    UiRect track = tsScrollTrack();
    UiRect thumb = tsScrollThumb();
    int view = tsScrollView();
    int max = g_ts.content_h > view ? g_ts.content_h - view : 0;
    int span = track.h - thumb.h;

    if (max <= 0 || span <= 0)
        return;

    if (thumb_y < track.y)
        thumb_y = track.y;
    if (thumb_y > track.y + span)
        thumb_y = track.y + span;

    g_ts.scroll_y = (int)((long long)(thumb_y - track.y) * max / span);
    tsClampScroll();
    tsDirty();
}

void uiTabSearchSize(int* width, int* height)
{
    if (width)
        *width = g_ts.width + TS_MARGIN * 2;
    if (height)
        *height = g_ts.height + TS_MARGIN * 2;
}

void uiTabSearchOrigin(int* x, int* y)
{
    if (x)
        *x = g_ts.origin.x;
    if (y)
        *y = g_ts.origin.y;
}

void uiTabSearchPaint(UiPainter* painter)
{
    const UiTheme* theme = g_ts.theme;
    UiRect panel;
    int width = g_ts.width + TS_MARGIN * 2;
    int height = g_ts.height + TS_MARGIN * 2;
    int y;
    int i;
    int list_bottom;
    int list_top;
    int reserve;

    if (!painter || !theme)
        return;

    panel = uiRectMake(TS_MARGIN, TS_MARGIN, width - TS_MARGIN * 2,
                       height - TS_MARGIN * 2);

    uiFillRoundRect(painter, panel, tsScale(8), theme->menu_bg);
    uiStrokeRoundRect(painter, panel, tsScale(8), theme->menu_border, 1.0f);

    /* The filter is a real input box, not a flat menu row: rounded fill,
     * border, magnifier and a caret after the query. The popup cannot host a
     * native EDIT (layered window), so the shell forwards the keys. */
    {
        UiRect field = uiRectMake(TS_MARGIN + tsScale(TS_FIELD_INSET),
                                  TS_MARGIN + tsScale(7),
                                  panel.w - tsScale(TS_FIELD_INSET * 2),
                                  tsScale(TS_SEARCH_H) - tsScale(14));
        UiRect icon = uiRectMake(field.x + tsScale(10),
                                 field.y + (field.h - tsScale(16)) / 2,
                                 tsScale(16), tsScale(16));
        UiRect text = uiRectMake(field.x + tsScale(34), field.y,
                                 field.w - tsScale(34) - tsScale(94), field.h);
        int field_focused = (g_ts.focus_kind == TS_FOCUS_SEARCH);

        uiFillRoundRect(painter, field, tsScale(6), theme->field);
        uiStrokeRoundRect(painter, field, tsScale(6),
                          field_focused ? theme->focus_ring : theme->border_strong,
                          field_focused ? 1.5f : 1.0f);
        uiIcon(painter, UI_ICON_SEARCH, icon, theme->icon, (1.5f * theme->scale));

        /* Same field component as the address and find boxes: selection, caret,
         * scroll and the IME composition come from UiTextEdit. */
        uiTextEditPaint(&g_ts.query, painter, theme, theme->font_ui, text,
                        "Search tabs", theme->text, theme->text_faint,
                        g_ts.caret_on && field_focused);

        uiText(painter, "Ctrl+Shift+A",
               uiRectMake(field.x + field.w - tsScale(94), field.y,
                          tsScale(86), field.h),
               theme->font_small, theme->text_faint, UI_ALIGN_RIGHT);
    }

    y = TS_MARGIN + tsScale(TS_SEARCH_H);
    uiFillRect(painter, uiRectMake(TS_MARGIN + 1, y - 1, panel.w - 2, 1),
               theme->menu_sep);

    /* Rows, scrolled; anything outside the panel is skipped. The scrollbar
     * takes a strip on the right, so rows leave that space free. */
    list_bottom = height - TS_MARGIN;
    list_top = y;
    g_ts.content_h = tsListHeight();

    reserve = tsScrollReserve();

    /* A scrollbar drag can leave scroll_y between rows; clip the rows to the
     * list viewport so a half-visible row cannot paint over the search field. */
    uiPainterClipRect(painter, uiRectMake(TS_MARGIN, list_top, g_ts.width,
                                          list_bottom - list_top));

    for (i = 0; i < g_ts.row_count; ++i) {
        TsRow* row = &g_ts.rows[i];
        int row_h = row->kind == TS_ROW_HEADER ? tsScale(TS_HEADER_H)
                                               : tsScale(TS_ROW_H);
        int top = y - g_ts.scroll_y;

        /* Visibility is relative to the list viewport, not to the running y:
         * comparing with y skipped every row once scroll_y reached one row
         * height, so the list went blank after the first wheel notch. */
        if (top + row_h <= list_top || top >= list_bottom) {
            y += row_h;
            continue;
        }

        if (row->kind == TS_ROW_HEADER) {
            uiText(painter, row->label,
                   uiRectMake(TS_MARGIN + tsScale(12), top,
                              panel.w - tsScale(24), row_h),
                   theme->font_small, theme->text_faint, UI_ALIGN_LEFT);
        } else {
            UiTabSearchItem* item = &g_ts.items[row->item];
            int hovered = (i == g_ts.hover_row);
            int focused = (g_ts.focus_kind != TS_FOCUS_SEARCH && i == g_ts.selected);
            UiRect row_rect = uiRectMake(TS_MARGIN + tsScale(6), top,
                                         panel.w - tsScale(12) - reserve,
                                         row_h - tsScale(2));
            UiRect favicon = uiRectMake(TS_MARGIN + tsScale(12), top + tsScale(9),
                                        tsScale(TS_FAVICON), tsScale(TS_FAVICON));
            UiRect title_rect = uiRectMake(TS_MARGIN + tsScale(52), top + tsScale(6),
                                           panel.w - tsScale(90) - reserve, tsScale(18));
            UiRect sub_rect = uiRectMake(TS_MARGIN + tsScale(52), top + tsScale(25),
                                         panel.w - tsScale(90) - reserve, tsScale(15));
            char host[128];
            char age[32];
            char sub[220];

            /* Hover is visual only; the focus ring is the keyboard tab stop and
             * says nothing about which tab is active in the main window. */
            if (hovered || focused)
                uiFillRoundRect(painter, row_rect, tsScale(6), theme->menu_hover);
            if (focused)
                uiStrokeRoundRect(painter, row_rect, tsScale(6), theme->focus_ring, 1.0f);

            uiFaviconChip(painter, theme, favicon, item->url, item->title);
            uiText(painter, item->title, title_rect, theme->font_ui,
                   theme->text, UI_ALIGN_LEFT);

            tsHostOf(item->url, host, sizeof(host));
            tsAgeLabel(age, sizeof(age), item->age_ms);
            _snprintf(sub, sizeof(sub), "%s \xC2\xB7 %s", host, age);

            uiText(painter, sub, sub_rect, theme->font_small,
                   theme->text_muted, UI_ALIGN_LEFT);

            if (item->kind == UI_TABSEARCH_OPEN && (hovered || focused)) {
                UiRect close = uiRectMake(row_rect.x + row_rect.w - tsScale(24),
                                          top + tsScale(13), tsScale(20), tsScale(20));
                int close_hovered = hovered && g_ts.hover_close;
                int close_focused = focused && g_ts.focus_kind == TS_FOCUS_CLOSE;

                if (close_hovered || close_focused)
                    uiFillCircle(painter, close.x + close.w / 2,
                                 close.y + close.h / 2, close.w / 2,
                                 theme->tab_close_hover);

                uiIcon(painter, UI_ICON_CLOSE,
                       uiRectMake(close.x + tsScale(4), close.y + tsScale(4),
                                  close.w - tsScale(8), close.h - tsScale(8)),
                       theme->text, (1.5f * theme->scale));

                if (close_focused)
                    uiStrokeRoundRect(painter, close, close.w / 2,
                                      theme->focus_ring, 1.0f);
            }
        }

        y += row_h;
    }

    uiPainterClipReset(painter);

    if (tsScrollbarVisible()) {
        UiRect track = tsScrollTrack();
        UiRect thumb = tsScrollThumb();

        uiFillRoundRect(painter, track, track.w / 2, theme->menu_sep);
        uiFillRoundRect(painter, thumb, thumb.w / 2, theme->text_faint);
    }

}

static int tsRowAt(int client_y)
{
    int y = TS_MARGIN + tsScale(TS_SEARCH_H);
    int i;

    client_y += g_ts.scroll_y;

    for (i = 0; i < g_ts.row_count; ++i) {
        int row_h = g_ts.rows[i].kind == TS_ROW_HEADER ? tsScale(TS_HEADER_H)
                                                       : tsScale(TS_ROW_H);

        if (client_y >= y && client_y < y + row_h)
            return g_ts.rows[i].kind == TS_ROW_ITEM ? i : -1;

        y += row_h;
    }

    return -1;
}

static int tsRowIsItem(int row)
{
    return row >= 0 && row < g_ts.row_count && g_ts.rows[row].kind == TS_ROW_ITEM;
}

static int tsRowItemIsOpen(int row)
{
    return tsRowIsItem(row) &&
           g_ts.items[g_ts.rows[row].item].kind == UI_TABSEARCH_OPEN;
}

/* Left edge of the close chip drawn on an item row. */
static int tsCloseLeft(int row)
{
    int row_w = (g_ts.width - TS_MARGIN * 2) - tsScale(12) - tsScrollReserve();
    int left = TS_MARGIN + tsScale(6) + row_w - tsScale(24);

    (void)row;
    return left;
}

static int tsFirstItemRow(void)
{
    int i;

    for (i = 0; i < g_ts.row_count; ++i) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM)
            return i;
    }

    return -1;
}

static int tsLastItemRow(void)
{
    int i;

    for (i = g_ts.row_count - 1; i >= 0; --i) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM)
            return i;
    }

    return -1;
}

static int tsNextItemRow(int row)
{
    int i;

    for (i = row + 1; i < g_ts.row_count; ++i) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM)
            return i;
    }

    return -1;
}

static int tsPrevItemRow(int row)
{
    int i;

    for (i = row - 1; i >= 0; --i) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM)
            return i;
    }

    return -1;
}

static void tsClampScroll(void)
{
    int view = g_ts.height - tsScale(TS_SEARCH_H);
    int max = g_ts.content_h > view ? g_ts.content_h - view : 0;

    if (g_ts.scroll_y < 0)
        g_ts.scroll_y = 0;
    if (g_ts.scroll_y > max)
        g_ts.scroll_y = max;
}

static void tsScrollToSelection(void)
{
    int top = 0;
    int sel_top = 0;
    int sel_bottom = 0;
    int view = g_ts.height - tsScale(TS_SEARCH_H);
    int i;

    for (i = 0; i < g_ts.row_count; ++i) {
        int row_h = g_ts.rows[i].kind == TS_ROW_HEADER ? tsScale(TS_HEADER_H)
                                                       : tsScale(TS_ROW_H);

        if (i == g_ts.selected) {
            sel_top = top;
            sel_bottom = top + row_h;
        }

        top += row_h;
    }

    if (sel_top < g_ts.scroll_y)
        g_ts.scroll_y = sel_top;
    if (sel_bottom > g_ts.scroll_y + view)
        g_ts.scroll_y = sel_bottom - view;

    tsClampScroll();
}

static void tsMoveSelection(int direction)
{
    int i;

    /* Arrows walk the items only (never the close chips) and moving to an item
     * resets the tab stop to that item. */
    if (g_ts.focus_kind == TS_FOCUS_SEARCH)
        i = direction > 0 ? tsFirstItemRow() : tsLastItemRow();
    else
        i = direction > 0 ? tsNextItemRow(g_ts.selected)
                          : tsPrevItemRow(g_ts.selected);

    if (i < 0)
        return;

    g_ts.selected = i;
    g_ts.focus_kind = TS_FOCUS_ITEM;
    tsScrollToSelection();
    tsDirty();
}

static void tsMoveSelectionPage(int direction)
{
    int view = tsScrollView();
    int step = tsScale(TS_ROW_H);
    int steps = step > 0 ? view / step : 1;
    int target = g_ts.selected;
    int i;

    if (steps < 1)
        steps = 1;

    if (g_ts.focus_kind == TS_FOCUS_SEARCH)
        target = direction > 0 ? tsFirstItemRow() : tsLastItemRow();

    for (i = 0; i < steps && target >= 0; ++i) {
        int j = direction > 0 ? tsNextItemRow(target) : tsPrevItemRow(target);

        if (j < 0)
            break;
        target = j;
    }

    if (target >= 0 && target != g_ts.selected) {
        g_ts.selected = target;
        g_ts.focus_kind = TS_FOCUS_ITEM;
        tsScrollToSelection();
        tsDirty();
    }
}

static void tsSelectEdge(int first)
{
    int i = first ? 0 : g_ts.row_count - 1;

    for (; i >= 0 && i < g_ts.row_count; i += first ? 1 : -1) {
        if (g_ts.rows[i].kind == TS_ROW_ITEM) {
            g_ts.selected = i;
            g_ts.focus_kind = TS_FOCUS_ITEM;
            tsScrollToSelection();
            tsDirty();
            return;
        }
    }
}

/* Tab / Shift+Tab inside the popup: search field -> item -> close -> next
 * item -> ... -> search. Shift reverses; the item's close is skipped when it
 * has no chip (recently closed). */
static void tsTabFocus(int backward)
{
    if (g_ts.row_count <= 0)
        return;

    if (!backward) {
        if (g_ts.focus_kind == TS_FOCUS_SEARCH) {
            int i = tsFirstItemRow();

            if (i < 0)
                return;
            g_ts.selected = i;
            g_ts.focus_kind = TS_FOCUS_ITEM;
        } else if (g_ts.focus_kind == TS_FOCUS_ITEM) {
            if (tsRowItemIsOpen(g_ts.selected)) {
                g_ts.focus_kind = TS_FOCUS_CLOSE;
            } else {
                int i = tsNextItemRow(g_ts.selected);

                if (i < 0)
                    g_ts.focus_kind = TS_FOCUS_SEARCH;
                else {
                    g_ts.selected = i;
                    g_ts.focus_kind = TS_FOCUS_ITEM;
                }
            }
        } else {
            int i = tsNextItemRow(g_ts.selected);

            if (i < 0)
                g_ts.focus_kind = TS_FOCUS_SEARCH;
            else {
                g_ts.selected = i;
                g_ts.focus_kind = TS_FOCUS_ITEM;
            }
        }
    } else {
        if (g_ts.focus_kind == TS_FOCUS_SEARCH) {
            int i = tsLastItemRow();

            if (i < 0)
                return;
            g_ts.selected = i;
            g_ts.focus_kind = tsRowItemIsOpen(i) ? TS_FOCUS_CLOSE : TS_FOCUS_ITEM;
        } else if (g_ts.focus_kind == TS_FOCUS_ITEM) {
            int i = tsPrevItemRow(g_ts.selected);

            if (i < 0) {
                g_ts.focus_kind = TS_FOCUS_SEARCH;
            } else {
                g_ts.selected = i;
                g_ts.focus_kind = tsRowItemIsOpen(i) ? TS_FOCUS_CLOSE : TS_FOCUS_ITEM;
            }
        } else {
            g_ts.focus_kind = TS_FOCUS_ITEM;
        }
    }

    tsScrollToSelection();
    tsDirty();
}

static void tsActivate(int row)
{
    int item;
    int kind;

    if (row < 0 || row >= g_ts.row_count || g_ts.rows[row].kind != TS_ROW_ITEM)
        return;

    item = g_ts.rows[row].item;
    kind = g_ts.items[item].kind;

    uiTabSearchClose();

    if (g_ts.cb.activate)
        g_ts.cb.activate(g_ts.cb.user, item);
    (void)kind;
}

static void tsWheel(int delta)
{
    int step = tsScale(TS_ROW_H);

    /* Accumulate: a precision touchpad sends deltas below TS_WHEEL_DELTA and the
     * old delta/120 arithmetic turned those into zero (no scrolling). */
    g_ts.wheel_accum += delta;

    while (g_ts.wheel_accum >= TS_WHEEL_DELTA) {
        g_ts.wheel_accum -= TS_WHEEL_DELTA;
        g_ts.scroll_y -= step;
    }
    while (g_ts.wheel_accum <= -TS_WHEEL_DELTA) {
        g_ts.wheel_accum += TS_WHEEL_DELTA;
        g_ts.scroll_y += step;
    }

    tsClampScroll();
    tsDirty();
}

void uiTabSearchWheel(int delta)
{
    if (!uiTabSearchIsOpen())
        return;

    tsWheel(delta);
}

UiTabSearchAction uiTabSearchPointer(const UiPointerEvent* event)
{
    int x;
    int y;
    int on_thumb = 0;
    int row;
    int close;

    if (!event || !g_ts.open)
        return UI_TABSEARCH_ACTION_NONE;

    x = event->x;
    y = event->y;

    switch (event->kind) {
    case UI_POINTER_MOVE:
        if (g_ts.dragging_scroll) {
            tsScrollFromThumb(y - g_ts.scroll_drag_offset);
            return UI_TABSEARCH_ACTION_PAINT;
        }

        if (tsScrollbarHit(x, y, &on_thumb))
            return UI_TABSEARCH_ACTION_NONE;

        row = tsRowAt(y);
        close = tsRowItemIsOpen(row) && x >= tsCloseLeft(row) &&
                x < tsCloseLeft(row) + tsScale(20);

        /* Hover is visual only: it never moves the keyboard tab stop. */
        if (row != g_ts.hover_row || close != g_ts.hover_close) {
            g_ts.hover_row = row;
            g_ts.hover_close = close;
            return UI_TABSEARCH_ACTION_PAINT;
        }

        return UI_TABSEARCH_ACTION_NONE;

    case UI_POINTER_DOWN:
        if (event->button != 1)
            return UI_TABSEARCH_ACTION_NONE;

        if (tsScrollbarHit(x, y, &on_thumb)) {
            UiRect thumb = tsScrollThumb();

            g_ts.dragging_scroll = 1;
            g_ts.scroll_drag_offset = on_thumb ? y - thumb.y : thumb.h / 2;
            tsScrollFromThumb(y - g_ts.scroll_drag_offset);
            return UI_TABSEARCH_ACTION_PAINT;
        }

        /* The search field is the filter input: a click there must not dismiss
         * the popup. Only a click outside the panel closes it, like a menu. */
        if (x >= TS_MARGIN && x < TS_MARGIN + g_ts.width &&
            y >= TS_MARGIN && y < TS_MARGIN + tsScale(TS_SEARCH_H)) {
            g_ts.caret_on = 1;
            return UI_TABSEARCH_ACTION_PAINT;
        }

        if (x < TS_MARGIN || x >= TS_MARGIN + g_ts.width ||
            y < TS_MARGIN || y >= TS_MARGIN + g_ts.height) {
            uiTabSearchClose();
            return UI_TABSEARCH_ACTION_CLOSE;
        }

        row = tsRowAt(y);
        if (row >= 0) {
            close = tsRowItemIsOpen(row) && x >= tsCloseLeft(row) &&
                    x < tsCloseLeft(row) + tsScale(20);

            g_ts.selected = row;
            g_ts.focus_kind = close ? TS_FOCUS_CLOSE : TS_FOCUS_ITEM;
        } else {
            g_ts.focus_kind = TS_FOCUS_SEARCH;
        }

        return UI_TABSEARCH_ACTION_PAINT;

    case UI_POINTER_UP:
        if (event->button != 1)
            return UI_TABSEARCH_ACTION_NONE;

        if (g_ts.dragging_scroll) {
            g_ts.dragging_scroll = 0;
            return UI_TABSEARCH_ACTION_NONE;
        }

        if (tsScrollbarHit(x, y, &on_thumb))
            return UI_TABSEARCH_ACTION_NONE;

        row = tsRowAt(y);
        if (row < 0 || g_ts.rows[row].kind != TS_ROW_ITEM)
            return UI_TABSEARCH_ACTION_NONE;

        {
            UiTabSearchItem* item = &g_ts.items[g_ts.rows[row].item];
            int close_left = tsCloseLeft(row);

            /* The close cross occupies the right end of a hovered open row. */
            if (item->kind == UI_TABSEARCH_OPEN &&
                x >= close_left && x < close_left + tsScale(20)) {
                if (g_ts.cb.close)
                    g_ts.cb.close(g_ts.cb.user, g_ts.rows[row].item);

                uiTabSearchClose();
                return UI_TABSEARCH_ACTION_CLOSE;
            }
        }

        tsActivate(row);
        return uiTabSearchIsOpen() ? UI_TABSEARCH_ACTION_PAINT
                                   : UI_TABSEARCH_ACTION_CLOSE;

    case UI_POINTER_WHEEL:
        tsWheel((int)event->wheel);
        return UI_TABSEARCH_ACTION_PAINT;

    default:
        return UI_TABSEARCH_ACTION_NONE;
    }
}

int uiTabSearchTick(void)
{
    if (!g_ts.open)
        return 0;

    g_ts.caret_on = !g_ts.caret_on;
    return 1;
}

int uiTabSearchTakeDirty(void)
{
    int dirty = g_ts.dirty;

    g_ts.dirty = 0;
    return dirty;
}
int uiTabSearchOpen(const UiTheme* theme, const UiTabSearchItem* items,
                    int count, const UiTabSearchCallbacks* callbacks,
                    int x, int y, const UiRect* work_area)
{
    int total;
    int max_h;

    if (!theme || !items || count <= 0)
        return 0;

    g_ts.theme = theme;

    if (callbacks)
        g_ts.cb = *callbacks;

    if (count > UI_TABSEARCH_MAX_ITEMS)
        count = UI_TABSEARCH_MAX_ITEMS;

    memcpy(g_ts.items, items, sizeof(UiTabSearchItem) * (size_t)count);
    g_ts.item_count = count;
    uiTextEditInit(&g_ts.query);
    g_ts.scroll_y = 0;
    g_ts.dragging_scroll = 0;
    g_ts.wheel_accum = 0;
    g_ts.focus_kind = TS_FOCUS_SEARCH;
    g_ts.hover_row = -1;
    g_ts.hover_close = 0;
    g_ts.selected = -1;
    g_ts.caret_on = 1;
    tsRebuildRows();

    /* As tall as the list needs, capped by the work area the orchestration
     * handed over. */
    total = tsScale(TS_SEARCH_H) + tsListHeight();
    max_h = work_area ? work_area->h - 48 : total;
    g_ts.height = total < max_h ? total : max_h;
    if (g_ts.height < tsScale(TS_SEARCH_H) + tsScale(TS_ROW_H))
        g_ts.height = tsScale(TS_SEARCH_H) + tsScale(TS_ROW_H);
    g_ts.width = tsScale(TS_WIDTH);

    g_ts.open = 1;
    g_ts.origin = uiRectMake(x, y, g_ts.width + TS_MARGIN * 2,
                             g_ts.height + TS_MARGIN * 2);

    /* Keep the whole surface inside the monitor rectangle. */
    if (work_area) {
        if (g_ts.origin.x + g_ts.origin.w > work_area->x + work_area->w)
            g_ts.origin.x = work_area->x + work_area->w - g_ts.origin.w;
        if (g_ts.origin.x < work_area->x)
            g_ts.origin.x = work_area->x;
        if (g_ts.origin.y + g_ts.origin.h > work_area->y + work_area->h)
            g_ts.origin.y = work_area->y + work_area->h - g_ts.origin.h;
        if (g_ts.origin.y < work_area->y)
            g_ts.origin.y = work_area->y;
    }

    g_ts.dirty = 1;
    return 1;
}
void uiTabSearchRefresh(const UiTabSearchItem* items, int count)
{
    int keep;
    int keepKind = g_ts.focus_kind;
    int found = 0;
    int i;

    if (!g_ts.open || !g_ts.theme || count <= 0)
        return;

    if (count > UI_TABSEARCH_MAX_ITEMS)
        count = UI_TABSEARCH_MAX_ITEMS;

    memcpy(g_ts.items, items, sizeof(UiTabSearchItem) * (size_t)count);
    g_ts.item_count = count;

    keep = g_ts.selected >= 0 && g_ts.selected < g_ts.row_count &&
           g_ts.rows[g_ts.selected].kind == TS_ROW_ITEM
               ? g_ts.rows[g_ts.selected].item
               : -1;

    tsRebuildRows();
    g_ts.hover_row = -1;
    g_ts.hover_close = 0;

    if (keep >= 0) {
        for (i = 0; i < g_ts.row_count; ++i) {
            if (g_ts.rows[i].kind == TS_ROW_ITEM && g_ts.rows[i].item == keep) {
                g_ts.selected = i;
                g_ts.focus_kind = keepKind;
                found = 1;
                break;
            }
        }
    }

    if (!found)
        g_ts.focus_kind = TS_FOCUS_SEARCH;

    tsClampScroll();
    tsDirty();
}

void uiTabSearchClose(void)
{
    if (!g_ts.open)
        return;

    agbLog(AGB_LOG_SHELL, "tab search: close (pid=%lu)", agbLogProcessId());

    g_ts.open = 0;

    /* The owner may have painted its "open" button as pressed (the carrier
     * took the mouse before the button saw the matching mouse-up/move). */
    if (g_ts.cb.closed)
        g_ts.cb.closed(g_ts.cb.user);
}

int uiTabSearchIsOpen(void)
{
    return g_ts.open;
}

/* --- editing the filter -------------------------------------------------- */

static void tsFilterChanged(void)
{
    tsRebuildRows();
    g_ts.scroll_y = 0;      /* a new filter starts at the top */
    tsScrollToSelection();
    tsClampScroll();
    tsDirty();

    agbLog(AGB_LOG_SHELL, "tab search: query=\"%s\" rows=%d (pid=%lu)",
           g_ts.query.text, g_ts.row_count, agbLogProcessId());
}

/* Clipboard for the filter's copy/cut/paste. The popup owns no clipboard state
 * of its own: the platform layer owns CF_UNICODETEXT and the host hands these
 * two operations over (docs/task-platform-boundary.md, P4). */
static int tsClipboardGet(char* utf8, int cap)
{
    if (!g_ts.cb.clipboard_get || !utf8 || cap < 2)
        return 0;

    return g_ts.cb.clipboard_get(g_ts.cb.user, utf8, cap);
}

static void tsClipboardPut(const char* utf8, int bytes)
{
    if (!g_ts.cb.clipboard_set || !utf8 || bytes <= 0)
        return;

    g_ts.cb.clipboard_set(g_ts.cb.user, utf8, bytes);
}

static void tsCopySelection(int cut)
{
    int from;
    int to;

    if (!uiTextEditHasSelection(&g_ts.query))
        return;

    from = g_ts.query.caret < g_ts.query.anchor ? g_ts.query.caret
                                                : g_ts.query.anchor;
    to = g_ts.query.caret < g_ts.query.anchor ? g_ts.query.anchor
                                              : g_ts.query.caret;

    tsClipboardPut(g_ts.query.text + from, to - from);

    if (cut) {
        uiTextEditDelete(&g_ts.query);
        tsFilterChanged();
    }
}

static void tsPasteClipboard(void)
{
    char text[UI_TEXTEDIT_CAP];
    int bytes = tsClipboardGet(text, (int)sizeof(text));

    if (bytes > 0) {
        text[bytes] = 0;

        if (uiTextEditInsert(&g_ts.query, text))
            tsFilterChanged();
    }
}

/* What one edit action means for the popup: repaint, filter again, clipboard. */
static void tsAfterEdit(UiTextEditAction action)
{
    switch (action) {
    case UI_TEXTEDIT_ACTION_CHANGED:
        tsFilterChanged();
        break;
    case UI_TEXTEDIT_ACTION_CARET:
        g_ts.caret_on = 1;
        tsDirty();
        break;
    case UI_TEXTEDIT_ACTION_COPY:
        tsCopySelection(0);
        break;
    case UI_TEXTEDIT_ACTION_CUT:
        tsCopySelection(1);
        break;
    case UI_TEXTEDIT_ACTION_PASTE:
        tsPasteClipboard();
        break;
    default:
        break;
    }
}

void uiTabSearchInsertText(const char* utf8)
{
    if (!uiTabSearchIsOpen() || !utf8 || !utf8[0])
        return;

    g_ts.focus_kind = TS_FOCUS_SEARCH;

    if (uiTextEditInsert(&g_ts.query, utf8))
        tsFilterChanged();
}

void uiTabSearchComposition(const char* utf8, int commit)
{
    if (!uiTabSearchIsOpen())
        return;

    g_ts.focus_kind = TS_FOCUS_SEARCH;

    if (commit) {
        uiTextEditSetComposition(&g_ts.query, NULL);

        if (utf8 && utf8[0])
            uiTabSearchInsertText(utf8);
        else
            tsDirty();
    } else {
        uiTextEditSetComposition(&g_ts.query, utf8);
        tsDirty();
    }
}

/* The field rect, shared by painting and the IME anchor. */
static UiRect tsFieldRect(void)
{
    return uiRectMake(TS_MARGIN + tsScale(TS_FIELD_INSET),
                      TS_MARGIN + tsScale(7),
                      g_ts.width - tsScale(TS_FIELD_INSET * 2),
                      tsScale(TS_SEARCH_H) - tsScale(14));
}

/* The candidate window at the caret, in screen coordinates: the content only
 * knows its surface-relative caret, so it adds the origin the orchestration
 * handed it at open time. The host hands the point to the platform's anchor
 * (the IME context belongs to the owner window, because the popup is never
 * focused). */
static void tsAnchorIme(void)
{
    UiRect field;
    int x;
    int y;

    if (!g_ts.cb.ime_anchor)
        return;

    field = tsFieldRect();
    x = g_ts.origin.x + field.x +
        uiTextEditCaretX(&g_ts.query, g_ts.theme, g_ts.theme->font_ui);
    y = g_ts.origin.y + field.y + field.h;

    g_ts.cb.ime_anchor(g_ts.cb.user, x, y);
}

void uiTabSearchIme(int phase, const char* utf8, int committed)
{
    if (!uiTabSearchIsOpen())
        return;

    g_ts.focus_kind = TS_FOCUS_SEARCH;

    if (phase == UI_IME_START) {
        uiTextEditSetComposition(&g_ts.query, NULL);
        tsDirty();
        /* fall through to place the candidate window */
    } else if (phase == UI_IME_END) {
        uiTextEditSetComposition(&g_ts.query, NULL);
        tsDirty();
        return;
    } else if (phase != UI_IME_UPDATE) {
        return;
    }

    tsAnchorIme();

    uiTabSearchComposition(utf8, committed);
}

void uiTabSearchKey(const UiKeyEvent* event)
{
    if (!uiTabSearchIsOpen() || !event)
        return;

    g_ts.caret_on = 1;

    if (event->typed) {
        if (event->text < 0x20 || event->text == 0x7F)
            return;     /* Backspace/Delete arrive as key presses */

        /* Typing always belongs to the filter: return the tab stop to the
         * search field even when Tab had moved it to an item or its close. */
        g_ts.focus_kind = TS_FOCUS_SEARCH;
        tsAfterEdit(uiTextEditKey(&g_ts.query, UI_KEY_NONE, event->text,
                                  event->mods));
        return;
    }

    if (!event->down)
        return;

    switch (event->key) {
    case UI_KEY_UP:        tsMoveSelection(-1); return;
    case UI_KEY_DOWN:      tsMoveSelection(1); return;
    case UI_KEY_PAGE_UP:   tsMoveSelectionPage(-1); return;
    case UI_KEY_PAGE_DOWN: tsMoveSelectionPage(1); return;
    case UI_KEY_HOME:
    case UI_KEY_END:
        /* The caret in the field, the list edge everywhere else (the same
         * split the address/find fields use). */
        if (g_ts.focus_kind != TS_FOCUS_SEARCH) {
            tsSelectEdge(event->key == UI_KEY_HOME);
            return;
        }
        tsAfterEdit(uiTextEditKey(&g_ts.query, event->key, 0, event->mods));
        return;
    case UI_KEY_TAB:
        tsTabFocus((event->mods & UI_MOD_SHIFT) != 0);
        return;
    case UI_KEY_ENTER:
        if (g_ts.focus_kind == TS_FOCUS_SEARCH) {
            int first = tsFirstItemRow();

            if (first >= 0)
                tsActivate(first);
        } else if (g_ts.focus_kind == TS_FOCUS_CLOSE) {
            if (tsRowItemIsOpen(g_ts.selected)) {
                int item = g_ts.rows[g_ts.selected].item;

                uiTabSearchClose();
                if (g_ts.cb.close)
                    g_ts.cb.close(g_ts.cb.user, item);
            }
        } else {
            tsActivate(g_ts.selected);
        }
        return;
    case UI_KEY_ESCAPE:
        uiTabSearchClose();
        return;
    default:
        break;
    }

    /* Editing keys (Backspace/Delete/Left/Right/Ctrl+A/C/X/V) go to the field;
     * anything else is not a command. */
    g_ts.focus_kind = TS_FOCUS_SEARCH;
    tsAfterEdit(uiTextEditKey(&g_ts.query, event->key, 0, event->mods));
}