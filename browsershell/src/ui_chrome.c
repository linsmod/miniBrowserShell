/*
 * ui_chrome.c - toolbar, find bar, status bar and the UiChrome composition.
 */

#include "ui_chrome.h"
#include "ui_toolbar.h"
#include "ui_ring.h"

#include <stdio.h>
#include <string.h>

/* The painted buttons that can take the keyboard focus ring, in visual order
 * (left to right): tab-search, new tab, back, forward, reload, [address field],
 * menu. The address field is a native EDIT with its own focus state, so it is an
 * *anchor* here: never a stop of its own, but the place a Tab out of the field
 * starts from (so forward goes right into the menu and Shift+Tab goes left into
 * reload, instead of both jumping to the far left of the toolbar).
 *
 * No wrap: running off an end means "leave the ring" and the shell decides
 * which node is next (tab search <-> page <-> chrome stops <-> address). */
static const int kChromeRingOrder[] = {
    UI_PART_TAB_SEARCH, UI_PART_TAB_NEW,
    UI_PART_BACK, UI_PART_FORWARD, UI_PART_RELOAD,
    UI_PART_ADDRESS,
    UI_PART_MENU
};

/* The find bar's own ring: field, prev, next, close, and back to the field. It
 * wraps inside the bar - the two rings never hand focus to each other, so Tab in
 * the find bar cannot walk into the toolbar. With nothing focused it starts at
 * the field (forward) or the close button (backward), so Tab from the native
 * EDIT lands on prev and Shift+Tab on next. */
static const int kFindRingOrder[] = {
    UI_PART_FIND_FIELD, UI_PART_FIND_PREV,
    UI_PART_FIND_NEXT, UI_PART_FIND_CLOSE
};

static const UiRing kChromeRing = {
    kChromeRingOrder,
    (int)(sizeof(kChromeRingOrder) / sizeof(kChromeRingOrder[0])),
    0, UI_PART_NONE, UI_PART_NONE
};

static const UiRing kFindRing = {
    kFindRingOrder,
    (int)(sizeof(kFindRingOrder) / sizeof(kFindRingOrder[0])),
    1, UI_PART_FIND_FIELD, UI_PART_FIND_CLOSE
};

static int scale(const UiTheme* theme, int value)
{
    return uiThemeScale(theme, value);
}

static UiRect partRect(UiChrome* chrome, UiPart part, int index);
static void paintKeyboardFocus(UiChrome* chrome, UiPainter* painter, int dx, int dy);

static void emitCommand(UiChrome* chrome, int command)
{    if (chrome && chrome->cb.command)
        chrome->cb.command(chrome->cb.user, command);
}

static void emitFocus(UiChrome* chrome, int field)
{
    if (chrome && chrome->cb.focus_field)
        chrome->cb.focus_field(chrome->cb.user, field);
}

/* ------------------------------------------------------------------------- */
/* init / teardown                                                           */
/* ------------------------------------------------------------------------- */

void uiChromeInit(UiChrome* chrome, UiThemeKind kind, unsigned dpi,
                  int offscreen, const UiChromeCallbacks* callbacks)
{
    if (!chrome)
        return;

    memset(chrome, 0, sizeof(*chrome));
    uiThemeInit(&chrome->theme, kind, dpi);
    uiFocusInit(&chrome->focus, &kChromeRing, &kFindRing);
    uiSurfaceInit(&chrome->surfaces);
    uiSurfaceDeclare(&chrome->surfaces, UI_FOCUS_SURFACE_MENU,
                     UI_SURFACE_KIND_POPUP, UI_SURFACE_BLOCKS_ACCELS);
    uiSurfaceDeclare(&chrome->surfaces, UI_FOCUS_SURFACE_TABSEARCH,
                     UI_SURFACE_KIND_POPUP, 0);
    chrome->offscreen = offscreen;
    chrome->focus_field = 0;
    chrome->hover_part = UI_PART_NONE;
    chrome->model.active = -1;

    /* memset() left these at 0, which is a valid model index: a chrome rebuilt
     * by a theme switch painted the first tab (and its close chip) as hovered
     * until the next mouse move. -1 is "no tab". */
    chrome->tabstrip.hover_tab = -1;
    chrome->tabstrip.hover_close = -1;
    chrome->tabstrip.pressed_tab = -1;
    chrome->tabstrip.pressed_close = -1;
    chrome->tabstrip.closing_index = -1;
    chrome->tabstrip.seen_total = -1;

    if (callbacks)
        chrome->cb = *callbacks;

    uiButtonInit(&chrome->toolbar.back, UI_CMD_BACK, UI_ICON_BACK);
    uiButtonInit(&chrome->toolbar.forward, UI_CMD_FORWARD, UI_ICON_FORWARD);
    uiButtonInit(&chrome->toolbar.reload, UI_CMD_RELOAD, UI_ICON_RELOAD);
    uiButtonInit(&chrome->toolbar.go, UI_CMD_GO, UI_ICON_ARROW_RIGHT);
    uiButtonInit(&chrome->toolbar.menu, UI_CMD_MENU, UI_ICON_MENU);

    uiButtonInit(&chrome->findbar.prev, UI_CMD_FIND_PREV, UI_ICON_CHEVRON_UP);
    uiButtonInit(&chrome->findbar.next, UI_CMD_FIND_NEXT, UI_ICON_CHEVRON_DOWN);
    uiButtonInit(&chrome->findbar.close, UI_CMD_FIND_CLOSE, UI_ICON_CLOSE);

    uiButtonInit(&chrome->win_min, UI_CMD_MINIMIZE, UI_ICON_MINUS);
    uiButtonInit(&chrome->win_max, UI_CMD_MAXIMIZE, UI_ICON_MAXIMIZE);
    uiButtonInit(&chrome->win_close, UI_CMD_CLOSE_WINDOW, UI_ICON_CLOSE);
    chrome->win_min.window_control = 1;
    chrome->win_max.window_control = 1;
    chrome->win_close.window_control = 1;
    chrome->win_close.danger = 1;
}

void uiChromeFree(UiChrome* chrome)
{
    if (!chrome)
        return;

    uiThemeFree(&chrome->theme);
}

void uiChromeSetDpi(UiChrome* chrome, unsigned dpi)
{
    if (!chrome)
        return;

    uiThemeSetDpi(&chrome->theme, dpi);
}

void uiChromeSetNative(UiChrome* chrome, void* parent, void* address, void* find)
{
    if (!chrome)
        return;

    chrome->parent_hwnd = parent;
    chrome->address_hwnd = address;
    chrome->find_hwnd = find;
}

void uiChromeSetFocusField(UiChrome* chrome, int field)
{
    if (!chrome)
        return;

    chrome->focus_field = field;

    /* The native EDIT owning the keyboard decides which surface is active: with
     * the find field focused the chrome ring stops painting (the pill carries
     * its own ring) and the find ring resumes where it was when the user Tabs
     * back into it. The address field belongs to the chrome's own ring. */
    uiFocusActivate(&chrome->focus, field == 2 ? UI_FOCUS_SURFACE_FIND
                                              : UI_FOCUS_SURFACE_CHROME);
}

int uiChromePopupOpen(UiChrome* chrome, int surface)
{
    if (!chrome)
        return 0;

    return uiSurfaceOpen(&chrome->surfaces, surface, uiFocusSave(&chrome->focus));
}

int uiChromePopupClose(UiChrome* chrome, int surface)
{
    UiFocusToken restore;

    if (!chrome)
        return 0;

    /* The token is recorded for the surface manager; S3 keeps today's behaviour
     * and does not move focus on close. */
    return uiSurfaceClose(&chrome->surfaces, surface, &restore);
}

int uiChromePopupIsOpen(const UiChrome* chrome, int surface)
{
    return chrome ? uiSurfaceIsOpen(&chrome->surfaces, surface) : 0;
}

int uiChromePopupTop(const UiChrome* chrome)
{
    return chrome ? uiSurfaceTop(&chrome->surfaces) : UI_FOCUS_SURFACE_CHROME;
}

void uiChromeBeginCloseTab(UiChrome* chrome, int index, int fill)
{
    if (!chrome)
        return;

    /* Freeze the row first: the tabs left of the hole keep their geometry, the
     * ones right of it get the shifted targets, and the closing tab collapses
     * in place (it is excluded from the row's layout). */
    uiTabStripSlideAfterClose(&chrome->tabstrip, index, fill);
    uiTabStripBeginClose(&chrome->tabstrip, index, chrome->anim_now);
}

int uiChromeCloseFinished(const UiChrome* chrome)
{
    return chrome ? uiTabStripCloseFinished(&chrome->tabstrip) : 0;
}

void uiChromeEndCloseTab(UiChrome* chrome)
{
    if (chrome)
        uiTabStripEndClose(&chrome->tabstrip);
}

void uiChromeBeginCloseSlide(UiChrome* chrome, int closed, int fill)
{
    if (!chrome)
        return;

    uiTabStripSlideAfterClose(&chrome->tabstrip, closed, fill);
}

void uiChromeEndCloseSlide(UiChrome* chrome)
{
    if (!chrome)
        return;

    uiTabStripSlideEnd(&chrome->tabstrip);
}

int uiChromeCloseSliding(const UiChrome* chrome)
{
    return chrome ? uiTabStripSliding(&chrome->tabstrip) : 0;
}

/* ------------------------------------------------------------------------- */
/* layout                                                                    */
/* ------------------------------------------------------------------------- */

void uiChromeLayout(UiChrome* chrome, int width, int height)
{
    UiTheme* theme;
    UiChromeModel* model;
    int pad;
    int toolbar_h;
    int strip_h;
    int content_top;
    int control_w;

    if (!chrome)
        return;

    theme = &chrome->theme;
    model = &chrome->model;

    if (width < 1)
        width = 1;
    if (height < 1)
        height = 1;

    chrome->width = width;
    chrome->height = height;

    strip_h = theme->tabstrip_h;
    toolbar_h = theme->toolbar_h;
    pad = scale(theme, 6);

    /* Chrome's caption controls are self-drawn at the right edge of the
     * title bar; the tab strip gets everything to their left. */
    control_w = theme->window_btn_w;
    chrome->win_min.rect = uiRectMake(width - control_w * 3, 0, control_w, strip_h);
    chrome->win_max.rect = uiRectMake(width - control_w * 2, 0, control_w, strip_h);
    chrome->win_close.rect = uiRectMake(width - control_w, 0, control_w, strip_h);
    chrome->tabstrip.right_reserved = control_w * 3;

    uiTabStripLayout(&chrome->tabstrip, theme, model,
                     uiRectMake(0, 0, width, strip_h), chrome->anim_now);

    uiToolbarLayout(&chrome->toolbar, theme, width, strip_h);
    chrome->address_edit = chrome->toolbar.edit;

    content_top = strip_h + toolbar_h;

    /* The page keeps its full height: the status bar is a bubble that floats
     * over the bottom-left corner and only exists while it has something to say.
     *
     * The left/right/bottom edges keep a thin shell-owned strip (frame_border,
     * normally 1-2 device px): the page is a child control and would otherwise
     * receive the hit test for the window's resize border, which it cannot hand
     * back across threads. The strip is painted with the window colour, so it
     * reads as the page edge. */
    chrome->content = uiRectMake(chrome->frame_border, content_top,
                                 width - chrome->frame_border * 2,
                                 height - content_top - chrome->frame_border);

    if (chrome->content.w < 0)
        chrome->content.w = 0;
    if (chrome->content.h < 0)
        chrome->content.h = 0;

    uiFindBarLayout(&chrome->findbar, theme, chrome->content, pad, model->find_visible);
    chrome->find_edit = chrome->findbar.edit;

    uiStatusBarLayout(&chrome->statusbar, theme, model, chrome->content, height);
}

/* ------------------------------------------------------------------------- */
/* painting                                                                  */
/* ------------------------------------------------------------------------- */

static void paintToolbar(UiChrome* chrome, UiPainter* painter)
{
    UiToolbarPaint ctx;

    ctx.bar = &chrome->toolbar;
    ctx.theme = &chrome->theme;
    ctx.model = &chrome->model;
    ctx.content = chrome->content;
    ctx.address_state = uiChromeFieldState(chrome, 1);
    ctx.native_address = !(chrome->offscreen || !chrome->address_hwnd);

    uiToolbarPaint(&ctx, painter);
}

void uiChromePaintFindOverlay(UiChrome* chrome, UiPainter* painter)
{
    UiFindBarPaint ctx;

    if (!chrome || !painter)
        return;

    ctx.bar = &chrome->findbar;
    ctx.theme = &chrome->theme;
    ctx.model = &chrome->model;
    ctx.field_state = uiChromeFieldState(chrome, 2);
    ctx.native_edit = !(chrome->offscreen || !chrome->find_hwnd);
    ctx.dx = -chrome->findbar.rect.x;
    ctx.dy = -chrome->findbar.rect.y;

    uiFindBarPaint(&ctx, painter);
    paintKeyboardFocus(chrome, painter, ctx.dx, ctx.dy);
}
/* The status bubble is painted into its own overlay window (like the find bar):
 * rounded card and the message. The component owns the offset. */
void uiChromePaintStatusOverlay(UiChrome* chrome, UiPainter* painter)
{
    UiStatusBarPaint ctx;

    if (!chrome || !painter)
        return;

    ctx.bar = &chrome->statusbar;
    ctx.theme = &chrome->theme;
    ctx.status = chrome->model.status;
    ctx.dx = -chrome->statusbar.rect.x;
    ctx.dy = -chrome->statusbar.rect.y;

    uiStatusBarPaint(&ctx, painter);
}

/* The keyboard focus ring for the painted buttons. Chrome lights the whole
 * button, not a dotted rect: a 2px accent outline inset by 2px. */
static void paintKeyboardFocus(UiChrome* chrome, UiPainter* painter, int dx, int dy)
{
    UiTheme* theme = &chrome->theme;
    UiRect rect;
    int inset;
    int part = uiFocusCurrent(&chrome->focus);

    if (part == UI_PART_NONE)
        return;

    /* The find field is the native EDIT: its ring is the pill's own focus ring,
     * so a second painted rect on top would double it. */
    if (part == UI_PART_FIND_FIELD)
        return;

    /* Find-bar buttons live in their own overlay window. */
    if (part == UI_PART_FIND_PREV ||
        part == UI_PART_FIND_NEXT ||
        part == UI_PART_FIND_CLOSE) {
        if (dx == 0 && dy == 0)
            return;
    } else if (dx != 0 || dy != 0) {
        return;
    }

    rect = partRect(chrome, part, -1);
    if (rect.w <= 0 || rect.h <= 0)
        return;

    inset = scale(theme, 2);
    rect = uiRectMake(rect.x + dx + inset, rect.y + dy + inset,
                      rect.w - inset * 2, rect.h - inset * 2);
    if (rect.w <= 0 || rect.h <= 0)
        return;

    uiStrokeRoundRect(painter, rect, scale(theme, 8), theme->focus_ring, 2.0f);
}

void uiChromePaint(UiChrome* chrome, UiPainter* painter)
{
    UiTheme* theme;

    if (!chrome || !painter)
        return;

    /* Offscreen/headless paints show the settled state. The window sets
     * `animate` and drives uiChromeTick from its own timer instead. */
    if (!chrome->animate)
        uiChromeSettle(chrome);

    theme = &chrome->theme;

    uiFillRect(painter, uiRectMake(0, 0, chrome->width, chrome->height), theme->window);

    uiTabStripPaint(&chrome->tabstrip, theme, &chrome->model, painter);

    uiButtonPaint(&chrome->win_min, theme, painter);
    uiButtonPaint(&chrome->win_max, theme, painter);
    uiButtonPaint(&chrome->win_close, theme, painter);

    paintToolbar(chrome, painter);

    /* Keyboard focus ring (tab stops over the painted buttons). */
    paintKeyboardFocus(chrome, painter, 0, 0);
    /* No find bar here: it floats over the page in its own overlay window
     * (uiChromePaintFindOverlay). */
    /* No status row: it is a bubble in its own overlay window now. */
}

/* ------------------------------------------------------------------------- */
/* hit testing / input                                                       */
/* ------------------------------------------------------------------------- */

static int buttonAt(UiButton* button, int x, int y)
{
    return button && button->visible && uiRectContains(button->rect, x, y);
}

/* ------------------------------------------------------------------------- */
/* dirty rectangles                                                          */
/* ------------------------------------------------------------------------- */

static UiRect emptyRect(void)
{
    return uiRectMake(0, 0, 0, 0);
}

static int rectIsEmpty(UiRect r)
{
    return r.w <= 0 || r.h <= 0;
}

static UiRect rectUnion(UiRect a, UiRect b)
{
    int left;
    int top;
    int right;
    int bottom;

    if (rectIsEmpty(a))
        return b;
    if (rectIsEmpty(b))
        return a;

    left = a.x < b.x ? a.x : b.x;
    top = a.y < b.y ? a.y : b.y;
    right = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    bottom = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;

    return uiRectMake(left, top, right - left, bottom - top);
}

static void chromeMarkDirty(UiChrome* chrome, UiRect rect)
{
    if (!chrome || rectIsEmpty(rect))
        return;

    chrome->dirty = chrome->dirty_pending ? rectUnion(chrome->dirty, rect) : rect;
    chrome->dirty_pending = 1;
}

/* Screen-independent rect a part occupies. Deliberately generous: a tab maps
 * to the whole tab slot (the close chip changes the title's ellipsis width and
 * the chip itself lives inside it), a find-bar control to the whole pill (the
 * chevrons sit inside its border). */
static UiRect partRect(UiChrome* chrome, UiPart part, int index)
{
    UiTabStrip* strip = &chrome->tabstrip;
    UiToolbar* bar = &chrome->toolbar;
    UiFindBar* find = &chrome->findbar;

    switch (part) {
    case UI_PART_TAB:
    case UI_PART_TAB_CLOSE:
        if (index >= 0 && index < UI_MAX_TABS) {
            /* Grow sideways: the hairline separators that have to vanish next to
             * a hovered tab live in the strip's gaps, i.e. just outside the tab
             * rect. Without this they stayed painted until something else
             * repainted the strip. */
            int grow = chrome->theme.tab_gap + uiTabStripSeparatorWidth(&chrome->theme);
            UiRect tab = strip->tab[index];

            return uiRectMake(tab.x - grow, tab.y, tab.w + grow * 2, tab.h);
        }
        return emptyRect();

    case UI_PART_TAB_NEW:
        return strip->new_tab;

    case UI_PART_TAB_SEARCH:
        return strip->search;

    case UI_PART_BACK:     return bar->back.rect;
    case UI_PART_FORWARD:  return bar->forward.rect;
    case UI_PART_RELOAD:   return bar->reload.rect;
    /* The Go button lives inside the pill and hovering it also tints the pill
     * (paintAddress keys its hover off go.hover), so the pill is the unit. */
    case UI_PART_GO:       return bar->address;
    case UI_PART_MENU:     return bar->menu.rect;
    case UI_PART_ADDRESS:  return bar->address;

    case UI_PART_FIND_FIELD:
        return find->field;

    case UI_PART_FIND_PREV:
        return find->prev.rect;

    case UI_PART_FIND_NEXT:
        return find->next.rect;

    case UI_PART_FIND_CLOSE:
        return find->close.rect;

    case UI_PART_STATUS:       return chrome->statusbar.rect;
    case UI_PART_WINDOW_MIN:   return chrome->win_min.rect;
    case UI_PART_WINDOW_MAX:   return chrome->win_max.rect;
    case UI_PART_WINDOW_CLOSE: return chrome->win_close.rect;

    default:
        return emptyRect();
    }
}

/* ------------------------------------------------------------------------- */
/* keyboard tab stops                                                        */
/* ------------------------------------------------------------------------- */

/* Which stops the model currently offers (a hidden button, a closed find bar and
 * the offscreen (no native EDIT) mode all drop out of the walk). */
static int focusStopVisible(void* user, int part)
{
    UiChrome* chrome = (UiChrome*)user;

    switch (part) {
    case UI_PART_TAB_SEARCH: return chrome->tabstrip.search.w > 0;
    case UI_PART_TAB_NEW:    return chrome->tabstrip.new_tab.w > 0;
    case UI_PART_BACK:       return chrome->toolbar.back.visible && chrome->toolbar.back.enabled;
    case UI_PART_FORWARD:    return chrome->toolbar.forward.visible && chrome->toolbar.forward.enabled;
    case UI_PART_RELOAD:     return chrome->toolbar.reload.visible;
    case UI_PART_MENU:       return chrome->toolbar.menu.visible;
    case UI_PART_ADDRESS:    return !chrome->offscreen;  /* native EDIT: a stop in the cycle */
    case UI_PART_FIND_FIELD: return chrome->model.find_visible;
    case UI_PART_FIND_PREV:
    case UI_PART_FIND_NEXT:
    case UI_PART_FIND_CLOSE: return chrome->model.find_visible;
    default:                 return 0;
    }
}

static void focusMarkDirty(UiChrome* chrome, int part)
{
    UiRect rect;

    if (!chrome || part == UI_PART_NONE)
        return;

    rect = partRect(chrome, part, -1);
    if (rect.w > 0 && rect.h > 0)
        chromeMarkDirty(chrome, rect);
}

int uiChromeFocusPart(const UiChrome* chrome)
{
    return chrome ? uiFocusCurrent(&chrome->focus) : UI_PART_NONE;
}

void uiChromeFocusClear(UiChrome* chrome)
{
    int part;

    if (!chrome)
        return;

    part = uiFocusCurrent(&chrome->focus);

    if (part == UI_PART_NONE)
        return;

    focusMarkDirty(chrome, part);
    uiFocusClear(&chrome->focus);
}

/* Move the ring one stop and repaint old/new. Returns the new stop (or
 * UI_PART_NONE when the walk left the ring). Switching surfaces keeps the other
 * surface's focus memory. */
static int applyRingStep(UiChrome* chrome, int surface, int anchor, int forward)
{
    int before = uiFocusCurrent(&chrome->focus);
    int wasActive = uiFocusActive(&chrome->focus);
    int next = uiFocusStepFrom(&chrome->focus, surface, anchor, forward,
                               focusStopVisible, chrome);

    if (next != before || wasActive != surface) {
        focusMarkDirty(chrome, before);
        focusMarkDirty(chrome, next);
    }

    return next;
}

int uiChromeFocusStepFrom(UiChrome* chrome, int anchor, int forward)
{
    if (!chrome)
        return UI_PART_NONE;

    return applyRingStep(chrome, UI_FOCUS_SURFACE_CHROME, anchor, forward);
}

int uiChromeFocusStep(UiChrome* chrome, int forward)
{
    return uiChromeFocusStepFrom(chrome, UI_PART_NONE, forward);
}

/* The find bar's own ring: field, prev, next, close, and back to the field. It
 * wraps inside the bar - the two rings never hand focus to each other, so Tab in
 * the find bar cannot walk into the toolbar (and vice versa: kFocusOrder no
 * longer carries the find buttons). */
int uiChromeFindFocusStepFrom(UiChrome* chrome, int anchor, int forward)
{
    if (!chrome || !chrome->model.find_visible)
        return UI_PART_NONE;

    return applyRingStep(chrome, UI_FOCUS_SURFACE_FIND, anchor, forward);
}

int uiChromeFindFocusStep(UiChrome* chrome, int forward)
{
    return uiChromeFindFocusStepFrom(chrome, UI_PART_NONE, forward);
}

int uiChromeActivateFocus(UiChrome* chrome)
{
    if (!chrome)
        return 0;

    switch (uiFocusCurrent(&chrome->focus)) {
    case UI_PART_TAB_SEARCH:
        if (chrome->cb.tab_search)
            chrome->cb.tab_search(chrome->cb.user);
        return 1;
    case UI_PART_TAB_NEW:
        if (chrome->cb.new_tab)
            chrome->cb.new_tab(chrome->cb.user);
        return 1;
    case UI_PART_BACK:      emitCommand(chrome, UI_CMD_BACK); return 1;
    case UI_PART_FORWARD:   emitCommand(chrome, UI_CMD_FORWARD); return 1;
    case UI_PART_RELOAD:
        emitCommand(chrome, chrome->model.loading ? UI_CMD_STOP : UI_CMD_RELOAD);
        return 1;
    case UI_PART_MENU:      emitCommand(chrome, UI_CMD_MENU); return 1;
    case UI_PART_FIND_PREV: emitCommand(chrome, UI_CMD_FIND_PREV); return 1;
    case UI_PART_FIND_NEXT: emitCommand(chrome, UI_CMD_FIND_NEXT); return 1;
    case UI_PART_FIND_CLOSE: emitCommand(chrome, UI_CMD_FIND_CLOSE); return 1;
    default:                return 0;
    }
}

/* ------------------------------------------------------------------------- */
/* hover animation                                                           */
/* ------------------------------------------------------------------------- */

static int tickButton(UiChrome* chrome, UiButton* button, unsigned now_ms)
{
    int was;

    if (!button || !button->visible)
        return 0;

    was = uiAnimActive(&button->hover_fade);

    if (uiButtonTick(button, now_ms)) {
        chromeMarkDirty(chrome, button->rect);
        return 1;
    }

    /* The frame that lands on the target still has to be painted. */
    if (was)
        chromeMarkDirty(chrome, button->rect);

    return 0;
}

void uiChromeStamp(UiChrome* chrome, unsigned now_ms)
{
    if (chrome)
        chrome->anim_now = now_ms;
}

int uiChromeTick(UiChrome* chrome, unsigned now_ms)
{
    int active = 0;

    if (!chrome)
        return 0;

    chrome->anim_now = now_ms;

    active |= tickButton(chrome, &chrome->toolbar.back, now_ms);
    active |= tickButton(chrome, &chrome->toolbar.forward, now_ms);
    active |= tickButton(chrome, &chrome->toolbar.reload, now_ms);
    active |= tickButton(chrome, &chrome->toolbar.go, now_ms);
    active |= tickButton(chrome, &chrome->toolbar.menu, now_ms);
    active |= tickButton(chrome, &chrome->win_min, now_ms);
    active |= tickButton(chrome, &chrome->win_max, now_ms);
    active |= tickButton(chrome, &chrome->win_close, now_ms);
    active |= tickButton(chrome, &chrome->findbar.prev, now_ms);
    active |= tickButton(chrome, &chrome->findbar.next, now_ms);
    active |= tickButton(chrome, &chrome->findbar.close, now_ms);

    if (uiTabStripTick(&chrome->tabstrip, now_ms)) {
        chromeMarkDirty(chrome, chrome->tabstrip.rect);
        active = 1;
    }

    chrome->animating = active;

    return active;
}

void uiChromeSettle(UiChrome* chrome)
{
    if (!chrome)
        return;

    uiButtonSnapHover(&chrome->toolbar.back);
    uiButtonSnapHover(&chrome->toolbar.forward);
    uiButtonSnapHover(&chrome->toolbar.reload);
    uiButtonSnapHover(&chrome->toolbar.go);
    uiButtonSnapHover(&chrome->toolbar.menu);
    uiButtonSnapHover(&chrome->win_min);
    uiButtonSnapHover(&chrome->win_max);
    uiButtonSnapHover(&chrome->win_close);
    uiButtonSnapHover(&chrome->findbar.prev);
    uiButtonSnapHover(&chrome->findbar.next);
    uiButtonSnapHover(&chrome->findbar.close);

    uiTabStripSettle(&chrome->tabstrip);

    chrome->animating = 0;
}

int uiChromeTakeDirty(UiChrome* chrome, UiRect* dirty)
{    int pending;

    if (!chrome)
        return 0;

    pending = chrome->dirty_pending;

    if (dirty)
        *dirty = pending ? chrome->dirty : emptyRect();

    chrome->dirty = emptyRect();
    chrome->dirty_pending = 0;

    return pending;
}

UiPart uiChromeHitTest(UiChrome* chrome, int x, int y)
{
    UiPart part;
    int index;

    if (!chrome)
        return UI_PART_NONE;

    if (buttonAt(&chrome->win_min, x, y)) return UI_PART_WINDOW_MIN;
    if (buttonAt(&chrome->win_max, x, y)) return UI_PART_WINDOW_MAX;
    if (buttonAt(&chrome->win_close, x, y)) return UI_PART_WINDOW_CLOSE;

    part = uiTabStripHit(&chrome->tabstrip, x, y, &index);

    if (part != UI_PART_NONE)
        return part;

    if (buttonAt(&chrome->toolbar.back, x, y)) return UI_PART_BACK;
    if (buttonAt(&chrome->toolbar.forward, x, y)) return UI_PART_FORWARD;
    if (buttonAt(&chrome->toolbar.reload, x, y)) return UI_PART_RELOAD;
    if (buttonAt(&chrome->toolbar.go, x, y)) return UI_PART_GO;
    if (buttonAt(&chrome->toolbar.menu, x, y)) return UI_PART_MENU;

    if (chrome->model.find_visible) {
        if (buttonAt(&chrome->findbar.prev, x, y)) return UI_PART_FIND_PREV;
        if (buttonAt(&chrome->findbar.next, x, y)) return UI_PART_FIND_NEXT;
        if (buttonAt(&chrome->findbar.close, x, y)) return UI_PART_FIND_CLOSE;
        if (uiRectContains(chrome->findbar.field, x, y)) return UI_PART_FIND_FIELD;
    }

    if (uiRectContains(chrome->toolbar.address, x, y))
        return UI_PART_ADDRESS;

    if (uiRectContains(chrome->statusbar.rect, x, y))
        return UI_PART_STATUS;

    return UI_PART_NONE;
}

int uiChromeTabAt(UiChrome* chrome, int x, int y)
{
    int index = -1;

    if (!chrome)
        return -1;

    uiTabStripHit(&chrome->tabstrip, x, y, &index);

    return index;
}

/* Which fill a text field's pill is currently painted with: 0 = normal,
 * 1 = hovered, 2 = focused. The native EDIT asks this too, because it paints
 * its own background and must land on exactly the pill's colour - hovering the
 * Go button (part of the pill) used to highlight the pill while the EDIT kept
 * `field`, so a differently-coloured rectangle appeared behind the text. */
int uiChromeFieldState(const UiChrome* chrome, int field)
{
    int hovered;

    if (!chrome)
        return 0;

    if (field == 1) {
        if (chrome->focus_field == 1)
            return 2;

        hovered = chrome->hover_part == UI_PART_ADDRESS ||
                  chrome->toolbar.go.hover;
    } else if (field == 2) {
        if (chrome->focus_field == 2)
            return 2;

        hovered = chrome->hover_part == UI_PART_FIND_FIELD;
    } else {
        return 0;
    }

    return hovered ? 1 : 0;
}

static int feedButtons(UiChrome* chrome, const UiMouseEvent* event, unsigned now)
{
    int fire;
    int handled = 0;
    UiToolbar* bar = &chrome->toolbar;

    if (uiButtonMouse(&bar->back, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_BACK);
        handled = 1;
    }
    if (uiButtonMouse(&bar->forward, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_FORWARD);
        handled = 1;
    }
    if (uiButtonMouse(&bar->reload, event, now, &fire)) {
        if (fire) emitCommand(chrome, chrome->model.loading ? UI_CMD_STOP : UI_CMD_RELOAD);
        handled = 1;
    }
    if (uiButtonMouse(&bar->go, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_GO);
        handled = 1;
    }
    if (uiButtonMouse(&bar->menu, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_MENU);
        handled = 1;
    }

    if (uiButtonMouse(&chrome->win_min, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_MINIMIZE);
        handled = 1;
    }
    if (uiButtonMouse(&chrome->win_max, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_MAXIMIZE);
        handled = 1;
    }
    if (uiButtonMouse(&chrome->win_close, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_CLOSE_WINDOW);
        handled = 1;
    }

    return handled;
}

static int feedFindButtons(UiChrome* chrome, const UiMouseEvent* event, unsigned now)
{
    int fire;
    int handled = 0;
    UiFindBar* bar = &chrome->findbar;

    if (!chrome->model.find_visible)
        return 0;

    if (uiButtonMouse(&bar->prev, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_FIND_PREV);
        handled = 1;
    }
    if (uiButtonMouse(&bar->next, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_FIND_NEXT);
        handled = 1;
    }
    if (uiButtonMouse(&bar->close, event, now, &fire)) {
        if (fire) emitCommand(chrome, UI_CMD_FIND_CLOSE);
        handled = 1;
    }

    return handled;
}

static void updateToolbarModel(UiChrome* chrome)
{
    chrome->toolbar.back.enabled = chrome->model.can_back;
    chrome->toolbar.forward.enabled = chrome->model.can_forward;
    chrome->toolbar.menu.enabled = 1;
    chrome->toolbar.go.enabled = 1;
    chrome->toolbar.reload.enabled = 1;

    chrome->win_min.enabled = 1;
    chrome->win_max.enabled = 1;
    chrome->win_max.icon = chrome->model.maximized ? UI_ICON_RESTORE : UI_ICON_MAXIMIZE;
    chrome->win_close.enabled = 1;

    /* A model change can disable a button under the pointer: that is a state
     * change, so retarget the fades at the chrome's clock. */
    uiButtonSyncHover(&chrome->toolbar.back, chrome->anim_now);
    uiButtonSyncHover(&chrome->toolbar.forward, chrome->anim_now);
    uiButtonSyncHover(&chrome->toolbar.reload, chrome->anim_now);
    uiButtonSyncHover(&chrome->toolbar.go, chrome->anim_now);
    uiButtonSyncHover(&chrome->toolbar.menu, chrome->anim_now);
    uiButtonSyncHover(&chrome->win_min, chrome->anim_now);
    uiButtonSyncHover(&chrome->win_max, chrome->anim_now);
    uiButtonSyncHover(&chrome->win_close, chrome->anim_now);
    uiButtonSyncHover(&chrome->findbar.prev, chrome->anim_now);
    uiButtonSyncHover(&chrome->findbar.next, chrome->anim_now);
    uiButtonSyncHover(&chrome->findbar.close, chrome->anim_now);
}

int uiChromeMouse(UiChrome* chrome, const UiMouseEvent* event)
{
    UiPart part;
    UiPart before_part;
    int before_index;
    int index;
    unsigned now;

    if (!chrome || !event)
        return 0;

    /* The shell stamps the chrome right before dispatching a mouse message, so
     * this is the event's instant: hover fades start here, not when a tick
     * notices. */
    now = chrome->anim_now;

    before_part = chrome->hover_part;
    before_index = chrome->tabstrip.hover_tab;

    part = uiChromeHitTest(chrome, event->x, event->y);
    index = uiChromeTabAt(chrome, event->x, event->y);

    switch (event->type) {
    case UI_MOUSE_MOVE:
        chrome->hover_part = part;
        chrome->mouse_inside = part != UI_PART_NONE;
        uiTabStripMouse(&chrome->tabstrip, &chrome->model, event, now, NULL);
        feedButtons(chrome, event, now);
        feedFindButtons(chrome, event, now);

        /* Only a change of part needs repainting: moving inside one part leaves
         * the dirty rect empty and costs no paint at all. */
        if (before_part != part || before_index != index) {
            chromeMarkDirty(chrome, partRect(chrome, before_part, before_index));
            chromeMarkDirty(chrome, partRect(chrome, part, index));
        }

        return chrome->mouse_inside;

    case UI_MOUSE_LEAVE:
        chrome->hover_part = UI_PART_NONE;
        chrome->mouse_inside = 0;
        uiTabStripLeave(&chrome->tabstrip, now);
        uiButtonLeave(&chrome->toolbar.back, now);
        uiButtonLeave(&chrome->toolbar.forward, now);
        uiButtonLeave(&chrome->toolbar.reload, now);
        uiButtonLeave(&chrome->toolbar.go, now);
        uiButtonLeave(&chrome->toolbar.menu, now);
        uiButtonLeave(&chrome->findbar.prev, now);
        uiButtonLeave(&chrome->findbar.next, now);
        uiButtonLeave(&chrome->findbar.close, now);
        /* The window buttons never fire a LEAVE of their own; without this a
         * red close button stayed red after the pointer went into the page. */
        uiButtonLeave(&chrome->win_min, now);
        uiButtonLeave(&chrome->win_max, now);
        uiButtonLeave(&chrome->win_close, now);
        chromeMarkDirty(chrome, uiRectMake(0, 0, chrome->width, chrome->height));
        return 0;

    case UI_MOUSE_DOWN:
        chrome->hover_part = part;
        /* Press changes can touch a part that is no longer under the pointer
         * (press here, drag there), so clicks repaint the whole chrome. They
         * are rare; mouse moves are not. A press that hits nothing (toolbar
         * background) changes nothing and stays clean. */
        if (part != UI_PART_NONE)
            chromeMarkDirty(chrome, uiRectMake(0, 0, chrome->width, chrome->height));

        if (part == UI_PART_TAB || part == UI_PART_TAB_CLOSE ||
            part == UI_PART_TAB_NEW || part == UI_PART_TAB_SEARCH) {
            uiTabStripMouse(&chrome->tabstrip, &chrome->model, event, now, NULL);

            /* The press switches tabs, not the release: the click on a tab body
             * is the whole gesture. The close chip keeps waiting for the release
             * so a slight drag cannot kill a page. */
            if (part == UI_PART_TAB && index >= 0 && chrome->cb.activate_tab)
                chrome->cb.activate_tab(chrome->cb.user, index);

            return 1;
        }

        if (feedButtons(chrome, event, now))
            return 1;

        if (feedFindButtons(chrome, event, now))
            return 1;

        if (part == UI_PART_ADDRESS) {
            emitFocus(chrome, 1);
            return 1;
        }

        if (part == UI_PART_FIND_FIELD) {
            emitFocus(chrome, 2);
            return 1;
        }

        if (part == UI_PART_STATUS)
            return 1;

        return 0;

    case UI_MOUSE_UP: {
        UiTabAction action;
        int handled = 0;

        chromeMarkDirty(chrome, uiRectMake(0, 0, chrome->width, chrome->height));

        memset(&action, 0, sizeof(action));
        action.activate = -1;
        action.close = -1;

        if (chrome->tabstrip.pressed_tab >= 0 ||
            chrome->tabstrip.pressed_close >= 0 ||
            chrome->tabstrip.pressed_new_tab ||
            chrome->tabstrip.pressed_search) {
            uiTabStripMouse(&chrome->tabstrip, &chrome->model, event, now, &action);

            /* action.activate is deliberately ignored: the press switched the
             * tab already (see UI_MOUSE_DOWN), and firing it here too would
             * switch twice. */
            if (action.close >= 0 && chrome->cb.close_tab)
                chrome->cb.close_tab(chrome->cb.user, action.close);
            else if (action.new_tab && chrome->cb.new_tab)
                chrome->cb.new_tab(chrome->cb.user);
            else if (action.open_search && chrome->cb.tab_search)
                chrome->cb.tab_search(chrome->cb.user);

            handled = 1;
        }

        if (feedButtons(chrome, event, now))
            handled = 1;
        if (feedFindButtons(chrome, event, now))
            handled = 1;

        if (part == UI_PART_ADDRESS || part == UI_PART_FIND_FIELD || part == UI_PART_STATUS)
            handled = 1;

        return handled;
    }

    default:
        return 0;
    }
}

/* The model's enabled state is derived from can_back/forward; keep the button
 * structs in sync whenever the shell refreshes the snapshot. */
void uiChromeSync(UiChrome* chrome)
{
    updateToolbarModel(chrome);
}
