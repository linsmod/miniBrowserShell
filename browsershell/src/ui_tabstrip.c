/*
 * ui_tabstrip.c - the tab strip: slot layout, paint, hit testing, mouse state
 * and the post-close slide.
 *
 * Moved out of ui_widgets.c without changing a command: --ui-cmdlist and the
 * chrome PNG stay byte-identical. Layout rules (compression, the hidden tail,
 * the close slide) all live here now.
 */

#include "ui_tabstrip.h"

#include <string.h>

static void tabStripSyncFades(UiTabStrip* strip, unsigned now_ms);
static int animTargetIs(const UiAnimRect* a, UiRect r)
{
    return a && a->tx == (float)r.x && a->ty == (float)r.y &&
           a->tw == (float)r.w && a->th == (float)r.h;
}

static int tabVisible(const UiChromeModel* model, int index)
{
    return index >= 0 && index < UI_MAX_TABS && model->tabs[index].used;
}

/* Where the active tab meets the toolbar, the silhouette flares outwards: the
 * side turns into a quarter arc tangent to the toolbar's top edge, so the base
 * is wider than the body (Chrome). The arc is the corner square minus a quarter
 * circle centred on the square's outer corner.
 *
 * Painted BEFORE the tabs, never inside paintTab: the square reaches into the
 * neighbouring tab's rect, and stamping the circle back after that neighbour's
 * hover pill had been drawn bit a notch out of the pill. Under the tabs, the
 * pill simply covers the flare where it overlaps. */
static void paintTabBaseFlare(UiPainter* painter, const UiTheme* theme, UiRect rect,
                              unsigned tab_color)
{
    int flare = uiThemeScale(theme, 8);
    int base = rect.y + rect.h;

    if (rect.w <= flare * 2 || rect.h <= flare)
        return;

    /* Left: square [x-flare, x] x [base-flare, base] minus the quarter circle
     * centred on its outer (bottom-left) corner. */
    uiFillRect(painter, uiRectMake(rect.x - flare, base - flare, flare, flare),
               tab_color);
    uiFillPie(painter, rect.x - flare, base - flare, flare, 0.0f, 90.0f,
              theme->chrome);

    /* Right: same, mirrored (quarter circle pointing left-down). */
    uiFillRect(painter, uiRectMake(rect.x + rect.w, base - flare, flare, flare),
               tab_color);
    uiFillPie(painter, rect.x + rect.w + flare, base - flare, flare, 90.0f, 90.0f,
              theme->chrome);
}

static void fillTabShape(UiPainter* painter, const UiTheme* theme, UiRect rect,
                         unsigned color)
{
    uiFillTabShape(painter, rect, theme->tab_radius, 0, color);
}

/* Chrome's *inactive* tab hover/press is a rounded pill that floats inside the
 * tab slot and leaves a hairline of strip at the bottom; only the active tab
 * merges into the toolbar (fillTabShape squares that one off). Reusing
 * fillTabShape here made the hover read as a box welded to the toolbar. */
static void fillTabPill(UiPainter* painter, const UiTheme* theme, UiRect rect,
                        int radius, unsigned color)
{
    UiRect pill;
    int inset;

    if (rect.w <= 0 || rect.h <= 0)
        return;

    inset = uiThemeScale(theme, 1);

    /* A 128-tab strip can squeeze a tab to a few pixels: GDI+ needs the radius
     * smaller than half the pill, otherwise the arc degenerates. */
    if (radius > rect.w / 2)
        radius = rect.w / 2;

    if (rect.h - inset * 3 < 2) {
        uiFillRoundRect(painter, rect, radius, color);
        return;
    }

    pill = uiRectMake(rect.x, rect.y + inset, rect.w, rect.h - inset * 3);
    uiFillRoundRect(painter, pill, radius, color);
}
static void paintTabClose(UiPainter* painter, const UiTheme* theme,
                          UiRect hit, float fade, int pressed)
{
    /* 20 px chip with the full 16 px glyph box inside it. The old code used a
     * 16 px chip *and* inset the icon by another 4 px on each side, so the
     * glyph box was 8 px and the X itself 4x4 device pixels - the "× 太小"
     * report. */
    int chip = uiThemeScale(theme, 10);
    int glyph = uiThemeScale(theme, 16);
    int cx = hit.x + hit.w / 2;
    int cy = hit.y + hit.h / 2;
    unsigned color = pressed ? theme->text
                             : uiColorMix(theme->text_muted, theme->text, fade);
    UiRect icon;

    if (glyph > hit.w)
        glyph = hit.w;

    icon = uiRectMake(cx - glyph / 2, cy - glyph / 2, glyph, glyph);

    if (pressed) {
        /* Chrome's tab close is a neutral chip; only the title-bar X turns
         * red. */
        uiFillCircle(painter, cx, cy, chip, theme->tab_close_pressed);
    } else if (fade > 0.0f) {
        uiFillCircle(painter, cx, cy, chip,
                     uiColorScaleAlpha(theme->tab_close_hover, fade));
    }

    uiIcon(painter, UI_ICON_CLOSE, icon, color,
           ((fade > 0.0f || pressed) ? 1.5f : 1.4f) * theme->scale);
}

void uiTabStripLayout(UiTabStrip* strip, const UiTheme* theme,
                      const UiChromeModel* model, UiRect area, unsigned now_ms)
{
    int i;
    int slot[UI_MAX_TABS];   /* slot width per visible tab (rect + tab_gap) */
    int visible;
    int total;
    int active_slot;
    int active_exists;
    int compressed;
    int sliding;
    int expand;
    int x;
    int tab_y;
    int available;
    int gap;
    int plus;
    int pad;
    /* Hover/press are model indices, not slot positions, so a relayout must not
     * throw them away: the pointer does not move when the window is resized, but
     * the hover used to be wiped here and only came back on the next mouse move. */
    int hover_tab;
    int hover_close;
    int pressed_tab;
    int pressed_close;
    int hover_new;
    int pressed_new;
    int hover_search;
    int pressed_search;
    int old_plus_at_max;
    int old_plus_x;

    if (!strip || !theme || !model)
        return;

    old_plus_at_max = strip->plus_at_max;
    old_plus_x = strip->new_tab.x;

    hover_tab = strip->hover_tab;
    hover_close = strip->hover_close;
    pressed_tab = strip->pressed_tab;
    pressed_close = strip->pressed_close;
    hover_new = strip->hover_new_tab;
    pressed_new = strip->pressed_new_tab;
    hover_search = strip->hover_search;
    pressed_search = strip->pressed_search;

    strip->rect = area;
    strip->close_inset = uiThemeScale(theme, 2);
    strip->count = 0;
    strip->total = 0;
    strip->hover_tab = -1;
    strip->hover_close = -1;
    strip->pressed_tab = -1;
    strip->pressed_close = -1;
    strip->hover_new_tab = 0;
    strip->pressed_new_tab = 0;
    strip->hover_search = 0;
    strip->pressed_search = 0;

    memset(strip->tab, 0, sizeof(strip->tab));
    memset(strip->close, 0, sizeof(strip->close));
    memset(strip->slot_of, 0, sizeof(strip->slot_of));

    for (i = 0; i < UI_MAX_TABS; ++i) {
        if (tabVisible(model, i) && i != strip->closing_index)
            strip->slot_of[strip->count++] = i;
    }

    total = strip->count;

    pad = theme->strip_pad;
    gap = theme->tab_gap;
    plus = theme->button_w;
    /* The tab-search entry (left) and the + (right) both live in the strip. */
    available = area.w - pad * 2 - plus * 2 - gap * 2 - strip->right_reserved;

    if (available < 0)
        available = 0;

    active_slot = -1;
    for (i = 0; i < total; ++i) {
        if (strip->slot_of[i] == model->active)
            active_slot = i;
    }

    active_exists = active_slot >= 0;
    /* Compressed = the tabs no longer fit at their natural width. From here on
     * the visible rects + gaps fill `available` exactly, which is what pins the
     * "+" to the right edge (see the header comment). */
    compressed = total > 0 && total * theme->tab_max_w > available;

    visible = total;

    /* Close slide: keep the widths the tabs had before a close-chip click. The
     * model no longer has that tab, so laying the remainder out with the same
     * widths closes the hole by moving everything to its right one slot left;
     * the tab promoted to active uses the closed active tab's width, which is
     * why its close chip ends up exactly where the clicked one was. */
    sliding = 0;
    if (strip->slide) {
        int used = 0;

        for (i = 0; i < UI_MAX_TABS; ++i) {
            if (tabVisible(model, i) && i != strip->closing_index)
                ++used;
        }

        if (used == strip->slide_count && used == total && used > 0) {
            int sum = 0;

            sliding = 1;

            for (i = 0; i < visible; ++i) {
                int index = strip->slot_of[i];
                int w = (index == strip->slide_fill) ? strip->slide_closed_w
                                                     : strip->slide_w[index];

                if (w < 1) {
                    sliding = 0;
                    break;
                }

                slot[i] = w + gap;
                sum += slot[i];
            }

            /* The row lost a slot, so it should fit; a bogus table must not
             * push tabs under the window controls. */
            if (sliding && sum > available + gap)
                sliding = 0;
        }

        if (!sliding) {
            strip->slide = 0;   /* stale: this layout is the normal one */
        }
    }

    /* A frozen row whose hole is at the right edge has nothing to slide into
     * it. Grow the remaining tabs so the row ends where the closed tab ended
     * (its right edge = where its X was), which puts the last remaining tab's
     * chip under the pointer so closing can continue to the left. Never grow
     * past the natural width (tab_max_w): when the closed tab's edge is beyond
     * that, stop at the natural row end instead - the tabs are then already in
     * their post-slide state, so leaving the strip changes nothing. Blank space
     * to the right of the closed tab is never taken by the growth. The result
     * becomes the new frozen layout (the slide stays on until the pointer
     * leaves the strip). */
    expand = sliding && strip->slide_fill < 0;

    if (expand) {
        int start = area.x + pad + plus + gap;
        int natural_right = start + visible * (theme->tab_max_w + gap) - gap;
        int grow_right = strip->slide_closed_right;
        int expand_avail;

        if (grow_right > natural_right)
            grow_right = natural_right;

        /* available counts slot widths including the last gap, while the row
         * ends one gap before start + available. */
        expand_avail = grow_right - start + gap;

        if (expand_avail < 1)
            expand = 0;
        else
            available = expand_avail;   /* the distribution fills exactly this */
    }

    if (sliding && !expand) {
        /* slot[] is already filled from the frozen widths. */
    } else if (compressed || expand) {
        /* Every item costs its minimum width plus one gap; an active tab costs
         * 20 more than a background one (tab_active_min_w - tab_min_w). Taking
         * that off the width up front turns the capacity question into a single
         * division. Beyond this count the tabs cannot meet their minimums, so
         * the tail is hidden instead of squeezed (the tab-search popup is how
         * they are reached). */
        int item = theme->tab_min_w + gap;
        int usable = available -
                     (active_exists ? theme->tab_active_min_w - theme->tab_min_w : 0);
        int fit = item > 0 ? usable / item : 0;

        if (fit < 1)
            fit = 1;    /* degenerate window: one tab beats none */
        if (fit < visible)
            visible = fit;

        strip->count = visible;

        if (visible > 0) {
            int rects = available - visible * gap;  /* width left for the rects */
            int active_rect = 0;
            int bg_n = visible;
            int bg_base;
            int bg_rem;
            int k = 0;

            if (rects < visible)
                rects = visible;    /* degenerate: 1 px each */

            bg_base = rects / visible;

            /* The active tab keeps a wider minimum, but only when the equal
             * share would take it below it AND the other tabs still get at
             * least 1 px each. Without the second half a minimized window
             * (WM_SIZE 0x0 -> available < 0 -> rects == 1) would hand the
             * active tab everything and divide by a zero background count. */
            if (active_exists && active_slot < visible && visible > 1 &&
                bg_base < theme->tab_active_min_w &&
                rects - theme->tab_active_min_w >= visible - 1) {
                active_rect = theme->tab_active_min_w;
                --bg_n;
                bg_base = (rects - active_rect) / bg_n;
            }

            bg_rem = rects - active_rect - bg_base * bg_n;

            for (i = 0; i < visible; ++i) {
                int w;

                if (active_rect && i == active_slot) {
                    slot[i] = active_rect + gap;
                    continue;
                }

                /* Spread the leftover pixels instead of dumping them on one
                 * tab: the sum still equals `rects`, so the "+" cannot drift. */
                w = bg_base + ((k + 1) * bg_rem) / bg_n - (k * bg_rem) / bg_n;
                ++k;

                if (w < 1)
                    w = 1;

                slot[i] = w + gap;
            }
        }
    } else {
        for (i = 0; i < visible; ++i)
            slot[i] = theme->tab_max_w + gap;
    }

    x = area.x + pad + plus + gap;
    tab_y = area.y + area.h - theme->tab_h;

    strip->search = uiRectMake(area.x + pad, tab_y, plus, theme->button_h);

    for (i = 0; i < visible; ++i) {
        int index = strip->slot_of[i];
        int w = slot[i] - gap;
        int close_w = uiThemeScale(theme, 24);

        /* A slot is never narrower than its gap, so the rect stays positive. */
        if (w < 1)
            w = 1;

        strip->tab[index] = uiRectMake(x, tab_y, w, theme->tab_h);

        /* Every tab carries its close chip, hovered or not (Chrome's default).
         * A background tab loses it once the strip is squeezed below half the
         * natural width - there the title needs the room more. The active tab
         * keeps it whatever happens: closing the tab you are looking at must
         * never need a menu. The rect is the single source of truth - a zero
         * rect means "not painted, not clickable"; the only case that still
         * yields a zero rect for the active tab is a tab narrower than the chip
         * itself, where nothing fits. */
        if ((index == model->active || w * 2 >= theme->tab_max_w) &&
            w > close_w + uiThemeScale(theme, 2)) {
            strip->close[index] = uiRectMake(x + w - close_w - strip->close_inset,
                                             tab_y + (theme->tab_h - close_w) / 2,
                                             close_w, close_w);
        } else {
            strip->close[index] = uiRectMake(0, 0, 0, 0);
        }

        x += slot[i];
    }

    /* The closing tab is excluded from the row above (so the others start
     * sliding right away), but it still has to be painted. Its geometry stays
     * exactly as it was - padding, icon and title must not re-flow while it
     * collapses - so paint clips it to the shrinking width instead. */
    if (strip->closing_index >= 0 && strip->closing_index < UI_MAX_TABS) {
        strip->tab[strip->closing_index] = strip->closing_rect;
        strip->close[strip->closing_index] = uiRectMake(0, 0, 0, 0);
        strip->anim_ready[strip->closing_index] = 0;
    }

    strip->total = total;
    strip->count = visible;

    if (expand) {
        /* The grown row is the new reference for the next close in this slide
         * (the pointer now sits on the last remaining tab's chip). */
        for (i = 0; i < UI_MAX_TABS; ++i)
            strip->slide_w[i] = strip->tab[i].w;

        strip->slide_fill = -1;
        strip->slide_closed_w = 0;
        strip->slide_count = total;
        strip->slide = 1;
    }

    /* Compressed: `x` is exactly the fixed right edge, so the clamp below is a
     * no-op. Natural width: the "+" follows the last tab (Chrome) and the clamp
     * only guards a window too narrow for the reserved controls. */
    strip->new_tab = uiRectMake(x + gap,
                                area.y + area.h - theme->button_h,
                                theme->button_w, theme->button_h);

    if (strip->new_tab.x + strip->new_tab.w >
        area.x + area.w - pad - strip->right_reserved)
        strip->new_tab.x = area.x + area.w - pad - strip->right_reserved - strip->new_tab.w;

    if (strip->new_tab.x < area.x + pad)
        strip->new_tab.x = area.x + pad;

    /* Remember whether the "+" is pinned at its right-hand limit (compressed
     * row, or no slack left): the next tab grows right-to-left from there and
     * compresses the row; with free space to the right it grows left-to-right
     * into the blank space and pushes the "+" along. */
    {
        int max_new_x = area.x + area.w - pad - strip->right_reserved -
                        strip->new_tab.w;

        strip->plus_at_max = strip->new_tab.x >= max_new_x;
    }

    /* Re-apply what the pointer had before the relayout (see the saves above).
     * A tab or chip that no longer exists is simply dropped. */
    if (hover_tab >= 0 && tabVisible(model, hover_tab))
        strip->hover_tab = hover_tab;
    if (hover_close >= 0 && tabVisible(model, hover_close) &&
        strip->close[hover_close].w > 0)
        strip->hover_close = hover_close;
    if (pressed_tab >= 0 && tabVisible(model, pressed_tab))
        strip->pressed_tab = pressed_tab;
    if (pressed_close >= 0 && tabVisible(model, pressed_close) &&
        strip->close[pressed_close].w > 0)
        strip->pressed_close = pressed_close;

    strip->hover_new_tab = hover_new;
    strip->pressed_new_tab = pressed_new;
    strip->hover_search = hover_search;
    strip->pressed_search = pressed_search;

    /* Dropping a hovered tab is a state change too (its fade must target 0). */
    tabStripSyncFades(strip, now_ms);

    /* The state changed, so the transition starts now, at the clock the shell
     * passed in - not when a tick happens to notice. A different strip width
     * means a live resize: snap there, so the tabs track the edge. */
    {
        int resize = (area.w != strip->layout_w);

        /* Only the close slide mutates the layout geometry. Excluding the
         * closing tab from the row is itself a state change, so its neighbours
         * animate from where they were to the row without it; the unfreeze
         * after the pointer leaves animates back; and a tab appearing grows in
         * from zero width. Switching the active tab and resizing still land
         * instantly. */
        int opened = (strip->seen_total >= 0 && total > strip->seen_total);
        int animate = strip->slide != 0 || strip->closing_index >= 0 ||
                      strip->animate_next || opened;
        /* The "+" follows the row when closing, sliding, and when an opening
         * tab pushes it right into the blank space. When the row is already
         * pinned at the limit it has nowhere to go (its target does not move). */
        int animate_plus = strip->slide != 0 || strip->closing_index >= 0 ||
                           strip->animate_next || opened;
        int hold = strip->layout_hold_ms;

        strip->layout_hold_ms = 0;
        strip->animate_next = 0;
        strip->seen_total = total;

        strip->layout_w = area.w;

        for (i = 0; i < UI_MAX_TABS; ++i) {
            if (i == strip->closing_index) {
                /* The closing tab is painted from tab[] with the width the tick
                 * shrinks; it must never get an "appearing" transition. */
                strip->anim_ready[i] = 0;
                strip->opening[i] = 0;
                strip->opening_right[i] = 0;
                continue;
            }

            if (strip->tab[i].w <= 0) {
                strip->anim_ready[i] = 0;
                strip->opening[i] = 0;
                strip->opening_right[i] = 0;
                continue;
            }

            /* A tab that is still being revealed when another tab appears has
             * its reveal cancelled: the row is laid out again as a whole, so
             * this tab finishes at the slot width it had and then compresses
             * with every settled tab. Left running, the reveal keeps growing
             * towards a smaller width and reads as "still opening" while all
             * the other tabs squeeze - only the oldest tab looked like it was
             * compressing during a fast Ctrl+T burst. */
            if (opened && strip->opening[i]) {
                strip->anim[i].x = strip->anim[i].tx;
                strip->anim[i].y = strip->anim[i].ty;
                strip->anim[i].w = strip->anim[i].tw;
                strip->anim[i].h = strip->anim[i].th;
                strip->anim[i].active = 0;
                strip->opening[i] = 0;
                strip->opening_right[i] = 0;
            }

            if (!strip->anim_ready[i] && animate && !resize) {
                /* A tab appearing grows from zero width at its slot. With free
                 * space to the right (the "+" was not pinned) it is anchored on
                 * its left edge and opens rightwards into that space; once the
                 * "+" is already at its limit it is anchored on its right edge
                 * and opens leftwards while the row compresses. */
                int from_right = opened && old_plus_at_max;
                float start_x;

                if (from_right)
                    start_x = (float)(strip->tab[i].x + strip->tab[i].w);
                else
                    start_x = (float)(old_plus_x - gap);

                uiAnimRectInit(&strip->anim[i], start_x,
                               (float)strip->tab[i].y, 0.0f,
                               (float)strip->tab[i].h);
                uiAnimRectTarget(&strip->anim[i], (float)strip->tab[i].x,
                                 (float)strip->tab[i].y, (float)strip->tab[i].w,
                                 (float)strip->tab[i].h, now_ms);
                strip->anim_ready[i] = 1;
                strip->opening[i] = 1;
                strip->opening_right[i] = from_right ? 1 : 0;
            } else if (resize || !animate || !strip->anim_ready[i]) {
                /* A passive relayout (status text, hover, a title arriving)
                 * must not snap an in-flight reveal/compression to its target:
                 * keep the running anim when its target has not moved. */
                if (!resize && !animate && strip->anim_ready[i] &&
                    animTargetIs(&strip->anim[i], strip->tab[i])) {
                    /* keep the running transition */
                } else {
                    uiAnimRectInit(&strip->anim[i], (float)strip->tab[i].x,
                                   (float)strip->tab[i].y,
                                   (float)strip->tab[i].w,
                                   (float)strip->tab[i].h);
                    strip->anim_ready[i] = 1;
                    strip->opening[i] = 0;
                    strip->opening_right[i] = 0;
                }
            } else {
                if (hold > 0)
                    uiAnimRectTargetDelayed(&strip->anim[i],
                                            (float)strip->tab[i].x,
                                            (float)strip->tab[i].y,
                                            (float)strip->tab[i].w,
                                            (float)strip->tab[i].h,
                                            now_ms, hold);
                else
                    uiAnimRectTarget(&strip->anim[i], (float)strip->tab[i].x,
                                     (float)strip->tab[i].y,
                                     (float)strip->tab[i].w,
                                     (float)strip->tab[i].h, now_ms);
            }
        }

        /* The "+" rides at the end of the row: it is laid out at the final slot,
         * but while the row moves it glides from where it was, so a collapsing
         * tab takes it along instead of leaving it behind. */
        if (!strip->new_anim_ready || resize || !animate_plus) {
            /* Same rule as the tabs: a passive relayout keeps a "+" glide that
             * is already heading to this final slot instead of snapping it. */
            if (!resize && !animate_plus && strip->new_anim_ready &&
                animTargetIs(&strip->new_anim, strip->new_tab)) {
                /* keep the running glide */
            } else {
                uiAnimRectInit(&strip->new_anim, (float)strip->new_tab.x,
                               (float)strip->new_tab.y,
                               (float)strip->new_tab.w,
                               (float)strip->new_tab.h);
                strip->new_anim_ready = 1;
            }
        } else {
            if (hold > 0)
                uiAnimRectTargetDelayed(&strip->new_anim,
                                        (float)strip->new_tab.x,
                                        (float)strip->new_tab.y,
                                        (float)strip->new_tab.w,
                                        (float)strip->new_tab.h,
                                        now_ms, hold);
            else
                uiAnimRectTarget(&strip->new_anim, (float)strip->new_tab.x,
                                 (float)strip->new_tab.y,
                                 (float)strip->new_tab.w,
                                 (float)strip->new_tab.h, now_ms);
        }
    }
}

void uiTabStripSlideAfterClose(UiTabStrip* strip, int closed, int fill)
{
    int i;

    if (!strip)
        return;

    /* Only a fully visible row can slide: a hidden tail would appear out of
     * nowhere when the widths stop filling the strip. */
    if (strip->count != strip->total || strip->total <= 1) {
        strip->slide = 0;
        return;
    }

    for (i = 0; i < UI_MAX_TABS; ++i)
        strip->slide_w[i] = strip->tab[i].w;

    /* fill < 0: nothing to the right; the remaining row simply keeps its widths
     * (the freeze is still on, so nothing re-flows until the pointer leaves). */
    strip->slide_fill = fill;
    strip->slide_closed_w = (closed >= 0 && closed < UI_MAX_TABS)
                                ? strip->tab[closed].w : 0;
    strip->slide_closed_right = (closed >= 0 && closed < UI_MAX_TABS)
                                    ? strip->tab[closed].x + strip->tab[closed].w
                                    : 0;
    strip->slide_count = strip->total - 1;   /* after the close */
    strip->slide = 1;
}

void uiTabStripSlideEnd(UiTabStrip* strip)
{
    if (!strip)
        return;

    /* The frozen row snaps back to the natural one: animate that change too, so
     * leaving the strip does not jump. */
    if (strip->slide)
        strip->animate_next = 1;

    strip->slide = 0;
}

void uiTabStripSlideEndDelayed(UiTabStrip* strip, int hold_ms)
{
    if (!strip)
        return;

    uiTabStripSlideEnd(strip);
    if (strip->animate_next && hold_ms > 0)
        strip->layout_hold_ms = hold_ms;
}

int uiTabStripSliding(const UiTabStrip* strip)
{
    return strip ? strip->slide : 0;
}

int uiTabStripAnimating(const UiTabStrip* strip)
{
    int i;

    if (!strip)
        return 0;

    if (strip->closing_index >= 0)
        return 1;

    for (i = 0; i < UI_MAX_TABS; ++i) {
        if (strip->anim_ready[i] && uiAnimRectActive(&strip->anim[i]))
            return 1;
    }

    return strip->new_anim_ready && uiAnimRectActive(&strip->new_anim);
}

/* The rect a tab is painted at: the layout target, or the animated position
 * while a close/resize is sliding it there. Input follows this one: a chip that
 * has not arrived yet does not take a click. */
static UiRect tabPaintedRect(const UiTabStrip* strip, int index)
{
    UiRect rect = strip->tab[index];

    /* An opening tab lays its content out at its final width (see
     * paintTabClipped); shape and clip follow anim[] instead. When it grows
     * from the left, the content travels with the left edge so it stays inside
     * the reveal window while a compressing row shifts that edge left. */
    if (strip->opening[index]) {
        if (!strip->opening_right[index]) {
            int ax, ay, aw, ah;

            uiAnimRectInts(&strip->anim[index], &ax, &ay, &aw, &ah);
            return uiRectMake(ax, rect.y, rect.w, rect.h);
        }

        return rect;
    }

    if (strip->anim_ready[index]) {
        int x, y, w, h;

        uiAnimRectInts(&strip->anim[index], &x, &y, &w, &h);
        rect = uiRectMake(x, y, w, h);
    }

    return rect;
}

/* The close chip rides on the tab's painted right edge while the tab's width
 * animates, instead of using the final slot's left offset (which made the X
 * jump to its final place on the first frame of a width transition). Hidden
 * until the painted width actually fits the chip. */
static UiRect tabClosePaintedRect(const UiTabStrip* strip, int index, UiRect tab)
{
    UiRect chip = strip->close[index];

    if (chip.w <= 0 || tab.w <= chip.w + strip->close_inset)
        return uiRectMake(0, 0, 0, 0);

    chip.x = tab.x + tab.w - strip->close_inset - chip.w;
    chip.y = tab.y + (tab.h - chip.h) / 2;

    return chip;
}

/* Where the "+" is painted: the layout slot, or the animated position while the
 * row is moving. new_tab keeps the final slot, so hit testing is unaffected. */
static UiRect newTabPaintedRect(const UiTabStrip* strip)
{
    UiRect rect = strip->new_tab;

    if (strip->new_anim_ready) {
        int x, y, w, h;

        uiAnimRectInts(&strip->new_anim, &x, &y, &w, &h);
        rect = uiRectMake(x, y, w, h);
    }

    return rect;
}

UiPart uiTabStripHit(UiTabStrip* strip, int x, int y, int* model_index)
{
    int i;

    if (model_index)
        *model_index = -1;

    if (!strip || !uiRectContains(strip->rect, x, y))
        return UI_PART_NONE;

    /* While a close is animating the row is in motion: nothing in the strip
     * takes a click until it lands, so a rapid second click cannot hit a tab
     * that is still travelling. */
    if (strip->closing_index >= 0)
        return UI_PART_NONE;

    /* The search entry and "+" before the tabs: both stay clickable where they
     * overlap an overflowing tab. */
    if (uiRectContains(strip->search, x, y))
        return UI_PART_TAB_SEARCH;

    if (uiRectContains(strip->new_tab, x, y))
        return UI_PART_TAB_NEW;

    for (i = 0; i < strip->count; ++i) {
        int index = strip->slot_of[i];
        UiRect tab = tabPaintedRect(strip, index);
        UiRect chip = tabClosePaintedRect(strip, index, tab);

        if (index == strip->closing_index)
            continue;

        if (chip.w > 0 && uiRectContains(chip, x, y)) {
            if (model_index)
                *model_index = index;
            return UI_PART_TAB_CLOSE;
        }

        if (uiRectContains(tab, x, y)) {
            if (model_index)
                *model_index = index;
            return UI_PART_TAB;
        }
    }

    if (uiRectContains(strip->new_tab, x, y))
        return UI_PART_TAB_NEW;

    return UI_PART_NONE;
}

static void paintTab(UiPainter* painter, const UiTheme* theme,
                     const UiChromeModel* model, UiTabStrip* strip,
                     int index, int active, float fade, float close_fade,
                     int pressed, int close_pressed)
{
    UiRect rect = tabPaintedRect(strip, index);
    UiRect shape = rect;              /* background silhouette */
    UiRect chip = tabClosePaintedRect(strip, index, rect);
    UiRect favicon;
    UiRect title;
    int show_close = chip.w > 0;
    int close_w = show_close ? chip.w : 0;
    int icon_full = uiThemeScale(theme, 16);
    int icon = icon_full;
    int title_min = uiThemeScale(theme, 12);
    int pad_l = uiThemeScale(theme, 10);
    int pad_mid = uiThemeScale(theme, 8);
    int pad_r = uiThemeScale(theme, 8);
    int title_w;
    int spare;

    if (rect.w <= 0)
        return;

    /* An opening tab is laid out at its final width; only its silhouette follows
     * the animated reveal rect. The content stays anchored to the slot so it
     * does not reflow mid-animation and the outer clip cuts it to the reveal
     * edge (left-to-right into blank space, or right-to-left while the row is
     * pinned at the "+" limit). */
    if (strip->opening[index]) {
        int ax, ay, aw, ah;

        uiAnimRectInts(&strip->anim[index], &ax, &ay, &aw, &ah);

        if (aw < 0)
            aw = 0;
        if (aw > rect.w)
            aw = rect.w;

        shape = uiRectMake(ax, rect.y, aw, rect.h);
    }

    /* Layout already decided whether this tab has a chip; the painted rect is the
     * single source of truth for "shown" and "clickable". */
    if (active)
        fillTabShape(painter, theme, shape, theme->surface);
    else if (pressed)
        fillTabPill(painter, theme, shape, theme->tab_radius, theme->tab_pressed);
    else if (fade > 0.0f)
        fillTabPill(painter, theme, shape, theme->tab_radius,
                    uiColorScaleAlpha(theme->tab_hover, fade));

    /* Shrinking order: title, then padding. The icon never shrinks - it is
     * already its minimum size (16 px), and a background tab's 16 px minimum
     * width is exactly that icon. The active tab is the one exception: when the
     * close chip no longer fits beside the icon the chip wins and the icon is
     * dropped, so at 36 px the active tab shows the close button only. */
    title_w = rect.w - pad_l - icon - pad_mid - close_w - pad_r;

    if (title_w < title_min) {
        title_w = 0;
        spare = rect.w - icon - close_w;

        if (spare >= pad_l + pad_mid + pad_r) {
            /* Enough room for the full padding: centre the icon + close group. */
            pad_l = (rect.w - icon - close_w) / 2;
            pad_mid = 0;
            pad_r = 0;
        } else if (spare > 0) {
            /* Paddings shrink evenly until they are gone. */
            pad_l = spare / 3;
            pad_mid = spare / 3;
            pad_r = spare - pad_l - pad_mid;
        } else {
            /* Paddings are gone: check whether the icon still fits next to the
             * chip (the active tab drops it, a background tab keeps it). */
            pad_l = pad_mid = pad_r = 0;
            icon = uiTabFaviconSize(theme, rect.w, close_w, active);
        }
    }

    /* Never let the icon spill into the neighbour. */
    if (icon > rect.w - close_w) {
        icon = rect.w - close_w;
        if (icon < 0)
            icon = 0;
    }

    if (icon > 0) {
        favicon = uiRectMake(rect.x + pad_l,
                             rect.y + (rect.h - icon) / 2, icon, icon);

        if (icon < icon_full)
            favicon.x = rect.x + (rect.w - close_w - icon) / 2;

        uiFaviconChipEx(painter, theme, favicon, model->tabs[index].icon,
                     model->tabs[index].url, model->tabs[index].title);

        if (model->tabs[index].hung && icon >= uiThemeScale(theme, 12))
            uiFillCircle(painter, favicon.x + favicon.w - 1, favicon.y + 1,
                         uiThemeScale(theme, 3), theme->danger);

        title.x = favicon.x + favicon.w + pad_mid;
    } else {
        title.x = rect.x + pad_l;
    }

    title.y = rect.y;
    title.h = rect.h;
    title.w = 0;

    if (title_w >= title_min) {
        title.w = show_close
                      ? chip.x - title.x - uiThemeScale(theme, 2)
                      : rect.x + rect.w - title.x - pad_r;
    }

    if (title.w >= title_min) {
        const char* label = model->tabs[index].title[0] ? model->tabs[index].title : "New tab";
        unsigned color = active ? theme->text
                                : (fade > 0.0f ? theme->text : theme->text_muted);

        uiText(painter, label, title, theme->font_ui, color, UI_ALIGN_LEFT);
    }

    if (show_close)
        paintTabClose(painter, theme, chip, close_fade, close_pressed);
}

/* Shrinking order, expressed as "how big is the favicon for this tab":
 *   1. title has room with full padding + full icon      -> full icon
 *   2. title is gone, padding is being squeezed to zero  -> full icon
 *   3. padding is gone, the icon needs the room          -> full icon
 *      - the active tab is the one exception: when its close chip no longer
 *        fits next to the icon, the chip wins and the icon is dropped, so at
 *        its 36 px minimum the active tab shows only the close button
 *      - a background tab always keeps its full-size icon; 16 px is both the
 *        tab minimum and the icon size, so there is nothing to scale
 * Exposed so --ui-shot can assert the rule without painting. */
int uiTabFaviconSize(const UiTheme* theme, int tab_w, int close_w, int active)
{
    int icon = uiThemeScale(theme, 16);

    if (icon + close_w <= tab_w)
        return icon;            /* the icon fits at its natural size */

    if (active)
        return 0;               /* close button only */

    /* Degenerate only (a window narrower than one tab's minimum): clip. */
    icon = tab_w - close_w;

    return icon > 0 ? icon : 0;
}

int uiTabStripSeparatorWidth(const UiTheme* theme)
{
    /* 2 px at 96 DPI ("a bit thicker"); the layout gap is tab_gap, so this fills
     * the gap exactly instead of eating into a tab. */
    return uiThemeScale(theme, 2);
}

/* A tab that merges into the strip visually: the active one (its shape is
 * squared off into the toolbar) and the one under the pointer (its pill already
 * separates itself). Separators never touch those. */
static int tabIsFlush(const UiChromeModel* model, const UiTabStrip* strip, int index)
{
    return index == model->active ||
           index == strip->hover_tab ||
           index == strip->pressed_tab;
}

/* Chrome's strip keeps a hairline between neighbours. It lives inside the
 * layout gap, so it always has its own room and never eats a tab; it is skipped
 * where either neighbour is flush (see above) - which is exactly "no line on
 * both sides of the active/hovered tab". */
static void paintTabSeparators(UiPainter* painter, const UiTheme* theme,
                               const UiChromeModel* model, UiTabStrip* strip)
{
    int width = uiTabStripSeparatorWidth(theme);
    int height = uiThemeScale(theme, 16);
    int i;

    if (height > theme->tab_h - uiThemeScale(theme, 10))
        height = theme->tab_h - uiThemeScale(theme, 10);
    if (height < 2)
        height = 2;

    for (i = 1; i < strip->count; ++i) {
        int left = strip->slot_of[i - 1];
        int right = strip->slot_of[i];
        UiRect tab = tabPaintedRect(strip, right);

        if (strip->opening[right]) {
            int ax, ay, aw, ah;

            uiAnimRectInts(&strip->anim[right], &ax, &ay, &aw, &ah);
            tab = uiRectMake(ax, tab.y, aw, tab.h);
        }

        if (tab.w <= 0)
            continue;

        if (tabIsFlush(model, strip, left) || tabIsFlush(model, strip, right))
            continue;

        uiFillRect(painter,
                   uiRectMake(tab.x - (theme->tab_gap + width) / 2,
                              tab.y + (tab.h - height) / 2, width, height),
                   theme->tab_sep);
    }
}

/* Paints one tab, clipping the deferred-close one to its shrinking width so the
 * old tab can be seen collapsing after the next one took the selection. */
/* The strip's own clip: tabs never paint under the window buttons. */
static void stripClip(UiPainter* painter, const UiTabStrip* strip)
{
    uiPainterClipRect(painter,
                      uiRectMake(strip->rect.x, strip->rect.y,
                                 strip->rect.w - strip->right_reserved,
                                 strip->rect.h));
}

/* Paints one tab. The closing tab is clipped to its shrinking width instead of
 * being laid out narrower: its padding, icon and title must stay put while the
 * right side is cut away. */
static void paintTabClipped(UiPainter* painter, const UiTheme* theme,
                            const UiChromeModel* model, UiTabStrip* strip,
                            int index, int active)
{
    int closing = (index == strip->closing_index);
    int opening = strip->opening[index] != 0;

    if (closing) {
        UiRect r = strip->closing_rect;

        uiPainterClipRect(painter,
                          uiRectMake(r.x, r.y, strip->closing_w, r.h));
    } else if (opening) {
        /* Reveal along the animated rect: from the left into blank space, or
         * from the pinned right edge leftwards while the row compresses. */
        UiRect r = strip->tab[index];
        int ax, ay, aw, ah;

        uiAnimRectInts(&strip->anim[index], &ax, &ay, &aw, &ah);

        if (aw < 0)
            aw = 0;
        if (aw > r.w)
            aw = r.w;

        uiPainterClipRect(painter,
                          uiRectMake(ax, r.y, aw, r.h));
    }

    paintTab(painter, theme, model, strip, index, active,
             strip->fade_tab[index].value, strip->fade_close[index].value,
             strip->pressed_tab == index, strip->pressed_close == index);

    if (closing || opening)
        stripClip(painter, strip);   /* restore the strip's clip */
}

void uiTabStripPaint(UiTabStrip* strip, const UiTheme* theme,
                     const UiChromeModel* model, UiPainter* painter)
{
    int i;
    int active = model->active;

    if (!strip || !theme || !model || !painter)
        return;

    uiFillRect(painter, strip->rect, theme->chrome);

    /* Tabs never paint under the window buttons: the layout makes the visible
     * ones fit exactly, so this only guards the degenerate case. */
    stripClip(painter, strip);

    paintTabSeparators(painter, theme, model, strip);

    /* The closing tab goes under everything: as the row closes in, the incoming
     * tabs must cover it, not the other way round. */
    if (strip->closing_index >= 0 && strip->closing_index < UI_MAX_TABS &&
        strip->tab[strip->closing_index].w > 0 &&
        tabVisible(model, strip->closing_index)) {
        paintTabClipped(painter, theme, model, strip,
                        strip->closing_index, 0);
    }

    /* Under every tab: the active tab's base flare reaches into its neighbours'
     * rects, so it must be painted first or it eats a notch out of their pills.
     * A hidden active tab has a zero rect - nothing to flare. An opening tab's
     * flare follows its moving left edge (the right one stays at the slot's
     * right edge), so both bottom corners are part of the animation. */
    if (tabVisible(model, active) && strip->tab[active].w > 0) {
        UiRect flare_rect = tabPaintedRect(strip, active);

        if (strip->opening[active]) {
            UiRect r = strip->tab[active];
            int ax, ay, aw, ah;

            uiAnimRectInts(&strip->anim[active], &ax, &ay, &aw, &ah);

            if (aw < 0)
                aw = 0;
            if (aw > r.w)
                aw = r.w;

            flare_rect = uiRectMake(ax, r.y, aw, r.h);
        }

        paintTabBaseFlare(painter, theme, flare_rect, theme->surface);
    }

    for (i = 0; i < strip->count; ++i) {
        int index = strip->slot_of[i];

        if (index == active)
            continue;

        paintTabClipped(painter, theme, model, strip, index, 0);
    }

    if (tabVisible(model, active) && strip->tab[active].w > 0) {
        paintTabClipped(painter, theme, model, strip, active, 1);
    }

    /* The closing tab is painted under the row (see above), so nothing to do
     * here. */

    /* The two strip buttons: circular hover, glyphs on top. */
    {
        int radius = uiThemeScale(theme, 12);
        UiRect plus = newTabPaintedRect(strip);

        if (strip->pressed_new_tab)
            uiFillCircle(painter, plus.x + plus.w / 2,
                         plus.y + plus.h / 2,
                         radius, theme->button_pressed);
        else if (strip->fade_new.value > 0.0f)
            uiFillCircle(painter, plus.x + plus.w / 2,
                         plus.y + plus.h / 2,
                         radius, uiColorScaleAlpha(theme->button_hover,
                                                   strip->fade_new.value));

        uiIcon(painter, UI_ICON_PLUS,
               uiRectInset(plus, uiThemeScale(theme, 9),
                           uiThemeScale(theme, 9)),
               theme->icon, (1.7f * theme->scale));

        if (strip->pressed_search)
            uiFillCircle(painter, strip->search.x + strip->search.w / 2,
                         strip->search.y + strip->search.h / 2,
                         radius, theme->button_pressed);
        else if (strip->fade_search.value > 0.0f)
            uiFillCircle(painter, strip->search.x + strip->search.w / 2,
                         strip->search.y + strip->search.h / 2,
                         radius, uiColorScaleAlpha(theme->button_hover,
                                                   strip->fade_search.value));

        uiIcon(painter, UI_ICON_CHEVRON_DOWN,
               uiRectInset(strip->search, uiThemeScale(theme, 9),
                           uiThemeScale(theme, 9)),
               theme->icon, (1.7f * theme->scale));
    }

    uiPainterClipReset(painter);
}

static void tabStripMouseUpdate(UiTabStrip* strip, const UiChromeModel* model,
                                const UiMouseEvent* event, UiTabAction* action)
{
    UiPart part;
    int index = -1;

    if (action) {
        action->activate = -1;
        action->close = -1;
        action->new_tab = 0;
    }

    if (!strip || !model || !event)
        return;

    switch (event->type) {
    case UI_MOUSE_LEAVE:
        strip->hover_tab = -1;
        strip->hover_close = -1;
        strip->hover_new_tab = 0;
        strip->pressed_tab = -1;
        strip->pressed_close = -1;
        strip->pressed_new_tab = 0;
        return;

    case UI_MOUSE_MOVE:
        part = uiTabStripHit(strip, event->x, event->y, &index);
        strip->hover_tab = (part == UI_PART_TAB || part == UI_PART_TAB_CLOSE) ? index : -1;
        strip->hover_close = (part == UI_PART_TAB_CLOSE) ? index : -1;
        strip->hover_new_tab = (part == UI_PART_TAB_NEW);
        strip->hover_search = (part == UI_PART_TAB_SEARCH);
        return;

    case UI_MOUSE_DOWN:
        part = uiTabStripHit(strip, event->x, event->y, &index);
        strip->pressed_tab = (part == UI_PART_TAB || part == UI_PART_TAB_CLOSE) ? index : -1;
        strip->pressed_close = (part == UI_PART_TAB_CLOSE) ? index : -1;
        strip->pressed_new_tab = (part == UI_PART_TAB_NEW);
        strip->pressed_search = (part == UI_PART_TAB_SEARCH);
        return;

    case UI_MOUSE_UP: {
        int pressed_tab = strip->pressed_tab;
        int pressed_close = strip->pressed_close;
        int pressed_new = strip->pressed_new_tab;
        int pressed_search = strip->pressed_search;

        strip->pressed_tab = -1;
        strip->pressed_close = -1;
        strip->pressed_new_tab = 0;
        strip->pressed_search = 0;

        part = uiTabStripHit(strip, event->x, event->y, &index);

        if (pressed_close >= 0 && part == UI_PART_TAB_CLOSE && index == pressed_close) {
            if (action)
                action->close = index;
            return;
        }

        if (pressed_tab >= 0 && part == UI_PART_TAB && index == pressed_tab) {
            if (action)
                action->activate = index;
            return;
        }

        if (pressed_new && part == UI_PART_TAB_NEW) {
            if (action)
                action->new_tab = 1;
            return;
        }

        if (pressed_search && part == UI_PART_TAB_SEARCH) {
            if (action)
                action->open_search = 1;
            return;
        }

        return;
    }

    default:
        return;
    }
}

void uiTabStripLeave(UiTabStrip* strip, unsigned now_ms);

void uiTabStripMouse(UiTabStrip* strip, const UiChromeModel* model,
                     const UiMouseEvent* event, unsigned now_ms, UiTabAction* action)
{
    tabStripMouseUpdate(strip, model, event, action);

    if (strip)
        tabStripSyncFades(strip, now_ms);
}

void uiTabStripLeave(UiTabStrip* strip, unsigned now_ms)
{
    if (!strip)
        return;

    strip->hover_tab = -1;
    strip->hover_close = -1;
    strip->hover_new_tab = 0;
    strip->hover_search = 0;
    strip->pressed_tab = -1;
    strip->pressed_close = -1;
    strip->pressed_new_tab = 0;
    strip->pressed_search = 0;

    tabStripSyncFades(strip, now_ms);
}

/* Hover fades. A strip built by calloc/memset has duration 0, which the anim
 * math treats as "already done"; set the real length on first use. */
#define TAB_FADE_MS 150

/* The state changed: start the fade here, at the event's timestamp. */
static void fadeTarget(UiAnimValue* a, int on, unsigned now_ms)
{
    float want = on ? 1.0f : 0.0f;

    if (a->duration_ms == 0)
        a->duration_ms = TAB_FADE_MS;
    if (a->target != want)
        uiAnimTarget(a, want, now_ms);
}

static void tabStripSyncFades(UiTabStrip* strip, unsigned now_ms)
{
    int i;

    for (i = 0; i < UI_MAX_TABS; ++i) {
        fadeTarget(&strip->fade_tab[i], strip->hover_tab == i, now_ms);
        fadeTarget(&strip->fade_close[i], strip->hover_close == i, now_ms);
    }

    fadeTarget(&strip->fade_new, strip->hover_new_tab, now_ms);
    fadeTarget(&strip->fade_search, strip->hover_search, now_ms);
}

static void fadeTick(UiAnimValue* a, unsigned now_ms, int* active)
{
    if (uiAnimTick(a, now_ms))
        *active = 1;
}

static void fadeSnap(UiAnimValue* a, int on)
{
    a->value = on ? 1.0f : 0.0f;
    a->from = a->value;
    a->target = a->value;
    a->active = 0;
}

int uiTabStripTick(UiTabStrip* strip, unsigned now_ms)
{
    int active = 0;
    int i;

    if (!strip)
        return 0;

    /* Advance only: transitions are started by the state change itself (layout
     * for the geometry, the hover target here for the fades). */
    for (i = 0; i < UI_MAX_TABS; ++i) {
        fadeTick(&strip->fade_tab[i], now_ms, &active);
        fadeTick(&strip->fade_close[i], now_ms, &active);

        if (strip->anim_ready[i]) {
            if (uiAnimRectTick(&strip->anim[i], now_ms)) {
                active = 1;
            } else if (strip->opening[i] &&
                       strip->anim[i].w >= (float)strip->tab[i].w) {
                /* The reveal finished: paint from the animated rect again. */
                strip->opening[i] = 0;
                strip->opening_right[i] = 0;
            }
        }
    }

    fadeTick(&strip->fade_new, now_ms, &active);
    fadeTick(&strip->fade_search, now_ms, &active);

    /* The "+" glide (started by the layout, see uiTabStripLayout). */
    if (strip->new_anim_ready && uiAnimRectTick(&strip->new_anim, now_ms))
        active = 1;

    /* Deferred close: report the end once; the shell removes the tab on that
     * same tick, so the frame timer may stop afterwards. */
    if (strip->closing_index >= 0) {
        if (uiAnimTick(&strip->closing, now_ms)) {
            int w = (int)((float)strip->closing_rect.w *
                          (1.0f - strip->closing.value));

            strip->closing_w = w > 0 ? w : 0;
            active = 1;
        } else {
            strip->closing_w = 0;
            strip->close_finished = 1;
        }
    }

    return active;
}

void uiTabStripBeginClose(UiTabStrip* strip, int index, unsigned now_ms)
{
    if (!strip || index < 0 || index >= UI_MAX_TABS || strip->tab[index].w <= 0)
        return;

    strip->closing_index = index;
    strip->closing_rect = strip->tab[index];
    strip->closing_w = strip->tab[index].w;
    strip->close_finished = 0;

    uiAnimInit(&strip->closing, 0.0f);
    strip->closing.duration_ms = TAB_FADE_MS;
    uiAnimTarget(&strip->closing, 1.0f, now_ms);
}

int uiTabStripCloseFinished(const UiTabStrip* strip)
{
    return strip ? strip->close_finished : 0;
}

int uiTabStripClosingTab(const UiTabStrip* strip)
{
    return strip ? strip->closing_index : -1;
}

void uiTabStripEndClose(UiTabStrip* strip)
{
    if (!strip)
        return;

    strip->closing_index = -1;
    strip->close_finished = 0;
}

void uiTabStripSettle(UiTabStrip* strip)
{
    int i;

    if (!strip)
        return;

    for (i = 0; i < UI_MAX_TABS; ++i) {
        fadeSnap(&strip->fade_tab[i], strip->hover_tab == i);
        fadeSnap(&strip->fade_close[i], strip->hover_close == i);

        if (strip->tab[i].w > 0 && i != strip->closing_index) {
            uiAnimRectInit(&strip->anim[i], (float)strip->tab[i].x,
                           (float)strip->tab[i].y, (float)strip->tab[i].w,
                           (float)strip->tab[i].h);
            strip->anim_ready[i] = 1;
            strip->opening[i] = 0;
            strip->opening_right[i] = 0;
        } else {
            strip->anim_ready[i] = 0;
            strip->opening[i] = 0;
            strip->opening_right[i] = 0;
        }
    }

    fadeSnap(&strip->fade_new, strip->hover_new_tab);
    fadeSnap(&strip->fade_search, strip->hover_search);

    /* Offscreen/headless paints show the "+" at its final slot. */
    uiAnimRectInit(&strip->new_anim, (float)strip->new_tab.x,
                   (float)strip->new_tab.y, (float)strip->new_tab.w,
                   (float)strip->new_tab.h);
    strip->new_anim_ready = 1;
}

/* Rect of a strip part, for the keyboard ring and the dirty pass. Deliberately
 * generous: a tab maps to the whole slot (the close chip changes the title's
 * ellipsis width and lives inside it) grown by the hairline separators in the
 * strip's gaps, so hovering a tab also repaints the separators next to it. */
UiRect uiTabStripPartRect(const UiTabStrip* strip, const UiTheme* theme,
                          UiPart part, int index)
{
    if (!strip || !theme)
        return uiRectMake(0, 0, 0, 0);

    switch (part) {
    case UI_PART_TAB:
    case UI_PART_TAB_CLOSE:
        if (index >= 0 && index < UI_MAX_TABS) {
            int grow = theme->tab_gap + uiTabStripSeparatorWidth(theme);
            UiRect tab = strip->tab[index];

            return uiRectMake(tab.x - grow, tab.y, tab.w + grow * 2, tab.h);
        }
        break;
    case UI_PART_TAB_NEW:
        return strip->new_tab;
    case UI_PART_TAB_SEARCH:
        return strip->search;
    default:
        break;
    }

    return uiRectMake(0, 0, 0, 0);
}
