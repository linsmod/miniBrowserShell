/*
 * ui_textedit.c - offscreen single-line text field: buffer, caret, selection,
 * horizontal scroll and paint.
 *
 * No HWND and no native caret: B2 moves the address bar and find box onto this.
 * Everything is UTF-8 and every caret offset is a codepoint boundary.
 */

#include "ui_textedit.h"

#include <string.h>

static int clampi(int v, int lo, int hi)
{
    if (v < lo)
        return lo;
    if (v > hi)
        return hi;
    return v;
}

/* Next codepoint boundary after `i` (>= the old one, <= len). */
static int utf8Next(const char* text, int len, int i)
{
    unsigned char c;

    if (i >= len)
        return len;

    c = (unsigned char)text[i];
    i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : (c < 0xF0) ? 3 : 4;

    return i > len ? len : i;
}

/* Previous codepoint boundary before `i`. */
static int utf8Prev(const char* text, int i)
{
    if (i <= 0)
        return 0;

    --i;

    while (i > 0 && ((unsigned char)text[i] & 0xC0) == 0x80)
        --i;

    return i;
}

/* ASCII spaces and the CJK/Unicode spaces we care about stay byte-level: a
 * non-ASCII byte is part of a word (so double-click-less word jumps keep a CJK
 * run together instead of walking it codepoint by codepoint). */
static int isSpaceAt(const char* text, int i)
{
    unsigned char c = (unsigned char)text[i];

    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int measurePrefix(const UiTheme* theme, const UiFont* font,
                         const char* text, int bytes)
{
    char tmp[UI_TEXTEDIT_CAP];
    int w = 0;
    int h = 0;

    if (bytes <= 0)
        return 0;

    if (bytes >= (int)sizeof(tmp))
        bytes = (int)sizeof(tmp) - 1;

    memcpy(tmp, text, (size_t)bytes);
    tmp[bytes] = 0;

    if (!uiMeasureText(theme, font, tmp, &w, &h))
        w = bytes * 8;

    return w;
}

static void selectionRange(const UiTextEdit* edit, int* from, int* to)
{
    *from = edit->caret < edit->anchor ? edit->caret : edit->anchor;
    *to = edit->caret < edit->anchor ? edit->anchor : edit->caret;
}

static void deleteRange(UiTextEdit* edit, int from, int to)
{
    if (from < 0 || to > edit->len || from >= to)
        return;

    memmove(edit->text + from, edit->text + to, (size_t)(edit->len - to + 1));
    edit->len -= to - from;
    edit->caret = from;
    edit->anchor = from;
}

void uiTextEditInit(UiTextEdit* edit)
{
    if (!edit)
        return;

    memset(edit, 0, sizeof(*edit));
}

void uiTextEditSetText(UiTextEdit* edit, const char* utf8)
{
    int len;

    if (!edit)
        return;

    len = utf8 ? (int)strlen(utf8) : 0;

    if (len > UI_TEXTEDIT_CAP - 1)
        len = UI_TEXTEDIT_CAP - 1;

    if (len > 0)
        memcpy(edit->text, utf8, (size_t)len);

    edit->text[len] = 0;
    edit->len = len;
    edit->caret = len;
    edit->anchor = len;
    edit->scroll_x = 0;
    edit->comp[0] = 0;
    edit->comp_len = 0;
}

int uiTextEditHasSelection(const UiTextEdit* edit)
{
    return edit && edit->caret != edit->anchor;
}

void uiTextEditSelectAll(UiTextEdit* edit)
{
    if (!edit)
        return;

    edit->anchor = 0;
    edit->caret = edit->len;
}

void uiTextEditClearSelection(UiTextEdit* edit)
{
    if (edit)
        edit->anchor = edit->caret;
}

int uiTextEditInsert(UiTextEdit* edit, const char* utf8)
{
    int len;
    int from;
    int to;

    if (!edit || !utf8 || !utf8[0])
        return 0;

    len = (int)strlen(utf8);

    if (uiTextEditHasSelection(edit)) {
        selectionRange(edit, &from, &to);
        deleteRange(edit, from, to);
    }

    if (edit->len + len > UI_TEXTEDIT_CAP - 1)
        len = UI_TEXTEDIT_CAP - 1 - edit->len;

    if (len <= 0)
        return 0;

    memmove(edit->text + edit->caret + len, edit->text + edit->caret,
            (size_t)(edit->len - edit->caret + 1));
    memcpy(edit->text + edit->caret, utf8, (size_t)len);

    edit->len += len;
    edit->caret += len;
    edit->anchor = edit->caret;

    return 1;
}

int uiTextEditBackspace(UiTextEdit* edit)
{
    int from;
    int to;

    if (!edit)
        return 0;

    if (uiTextEditHasSelection(edit)) {
        selectionRange(edit, &from, &to);
        deleteRange(edit, from, to);
        return 1;
    }

    if (edit->caret <= 0)
        return 0;

    deleteRange(edit, utf8Prev(edit->text, edit->caret), edit->caret);

    return 1;
}

int uiTextEditDelete(UiTextEdit* edit)
{
    int from;
    int to;

    if (!edit)
        return 0;

    if (uiTextEditHasSelection(edit)) {
        selectionRange(edit, &from, &to);
        deleteRange(edit, from, to);
        return 1;
    }

    if (edit->caret >= edit->len)
        return 0;

    deleteRange(edit, edit->caret, utf8Next(edit->text, edit->len, edit->caret));

    return 1;
}

int uiTextEditDeleteWord(UiTextEdit* edit, int dir)
{
    int from;
    int to;
    int i;

    if (!edit)
        return 0;

    if (uiTextEditHasSelection(edit)) {
        selectionRange(edit, &from, &to);
        deleteRange(edit, from, to);
        return 1;
    }

    i = edit->caret;

    if (dir < 0) {
        while (i > 0 && isSpaceAt(edit->text, utf8Prev(edit->text, i)))
            i = utf8Prev(edit->text, i);
        while (i > 0 && !isSpaceAt(edit->text, utf8Prev(edit->text, i)))
            i = utf8Prev(edit->text, i);

        if (i == edit->caret)
            return 0;

        deleteRange(edit, i, edit->caret);
        return 1;
    }

    {
        int len = edit->len;

        while (i < len && isSpaceAt(edit->text, i))
            i = utf8Next(edit->text, len, i);
        while (i < len && !isSpaceAt(edit->text, i))
            i = utf8Next(edit->text, len, i);
    }

    if (i == edit->caret)
        return 0;

    deleteRange(edit, edit->caret, i);

    return 1;
}

void uiTextEditSetComposition(UiTextEdit* edit, const char* utf8)
{
    int len;

    if (!edit)
        return;

    len = utf8 ? (int)strlen(utf8) : 0;

    if (len > UI_TEXTEDIT_COMP - 1)
        len = UI_TEXTEDIT_COMP - 1;

    if (len > 0)
        memcpy(edit->comp, utf8, (size_t)len);

    edit->comp[len] = 0;
    edit->comp_len = len;
}

void uiTextEditMove(UiTextEdit* edit, int dir, int word, int extend)
{
    int i;

    if (!edit)
        return;

    i = edit->caret;

    if (!extend && uiTextEditHasSelection(edit)) {
        /* A plain arrow collapses the selection instead of stepping past it. */
        int from;
        int to;

        selectionRange(edit, &from, &to);
        i = dir < 0 ? from : to;
        edit->caret = i;
        edit->anchor = i;
        return;
    }

    if (word) {
        /* Skip the run we are in, then the spaces, so a stop lands on a word
         * start in both directions. */
        while (dir < 0 && i > 0 && isSpaceAt(edit->text, utf8Prev(edit->text, i)))
            i = utf8Prev(edit->text, i);
        while (dir < 0 && i > 0 && !isSpaceAt(edit->text, utf8Prev(edit->text, i)))
            i = utf8Prev(edit->text, i);
        while (dir > 0 && i < edit->len && !isSpaceAt(edit->text, i))
            i = utf8Next(edit->text, edit->len, i);
        while (dir > 0 && i < edit->len && isSpaceAt(edit->text, i))
            i = utf8Next(edit->text, edit->len, i);
    } else if (dir < 0) {
        i = utf8Prev(edit->text, i);
    } else {
        i = utf8Next(edit->text, edit->len, i);
    }

    edit->caret = clampi(i, 0, edit->len);

    if (!extend)
        edit->anchor = edit->caret;
}

void uiTextEditHome(UiTextEdit* edit, int extend)
{
    if (!edit)
        return;

    edit->caret = 0;

    if (!extend)
        edit->anchor = 0;
}

void uiTextEditEnd(UiTextEdit* edit, int extend)
{
    if (!edit)
        return;

    edit->caret = edit->len;

    if (!extend)
        edit->anchor = edit->len;
}

int uiTextEditIndexAtX(const UiTextEdit* edit, const UiTheme* theme,
                       const UiFont* font, int x)
{
    int i = 0;
    int prev_w = 0;

    if (!edit)
        return 0;

    if (x <= 0)
        return 0;

    while (i < edit->len) {
        int next = utf8Next(edit->text, edit->len, i);
        int w = measurePrefix(theme, font, edit->text, next);

        if (w > x)
            return (x - prev_w < w - x) ? i : next;

        prev_w = w;
        i = next;
    }

    return edit->len;
}

void uiTextEditClick(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                     int x, int shift)
{
    if (!edit)
        return;

    edit->caret = uiTextEditIndexAtX(edit, theme, font, x);

    if (!shift)
        edit->anchor = edit->caret;
}

void uiTextEditDrag(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                    int x)
{
    if (!edit)
        return;

    edit->caret = uiTextEditIndexAtX(edit, theme, font, x);
}

int uiTextEditCaretX(const UiTextEdit* edit, const UiTheme* theme,
                     const UiFont* font)
{
    if (!edit)
        return 0;

    return measurePrefix(theme, font, edit->text, edit->caret) - edit->scroll_x;
}

void uiTextEditPaint(UiTextEdit* edit, UiPainter* painter, const UiTheme* theme,
                     const UiFont* font, UiRect box, const char* placeholder,
                     unsigned text_argb, unsigned placeholder_argb,
                     int caret_visible)
{
    int caret_x;
    int total_w;
    int comp_w;
    int pad;
    int from;
    int to;

    if (!edit || !painter || !theme || !font || box.w <= 0 || box.h <= 0)
        return;

    pad = uiThemeScale(theme, 2);
    total_w = measurePrefix(theme, font, edit->text, edit->len);
    caret_x = measurePrefix(theme, font, edit->text, edit->caret);
    comp_w = measurePrefix(theme, font, edit->comp, edit->comp_len);

    /* Keep the caret (and the IME string it is building) inside the box: scroll
     * in when it runs past either edge, and never leave empty space on the
     * left. */
    if (caret_x + comp_w - edit->scroll_x > box.w - pad)
        edit->scroll_x = caret_x + comp_w - box.w + pad;
    if (caret_x - edit->scroll_x < 0)
        edit->scroll_x = caret_x;
    if (edit->scroll_x < 0)
        edit->scroll_x = 0;

    uiPainterClipRect(painter, box);

    if (uiTextEditHasSelection(edit)) {
        int x0;
        int x1;

        selectionRange(edit, &from, &to);
        x0 = measurePrefix(theme, font, edit->text, from);
        x1 = measurePrefix(theme, font, edit->text, to);

        uiFillRect(painter,
                   uiRectMake(box.x + x0 - edit->scroll_x, box.y, x1 - x0,
                              box.h),
                   uiColorMix(theme->field, theme->accent, 0.30f));
    }

    if (edit->len > 0) {
        uiText(painter, edit->text,
               uiRectMake(box.x - edit->scroll_x, box.y,
                          total_w + box.w + pad, box.h),
               font, text_argb, UI_ALIGN_LEFT);
    } else if (placeholder && placeholder[0]) {
        int pw = 0;
        int ph = 0;

        if (!uiMeasureText(theme, font, placeholder, &pw, &ph))
            pw = box.w;

        uiText(painter, placeholder,
               uiRectMake(box.x, box.y, pw + pad, box.h), font,
               placeholder_argb, UI_ALIGN_LEFT);
    }

    if (edit->comp_len > 0) {
        /* IME composition: drawn after the caret, underlined, so the caret can
         * still sit at the insertion point while the IME builds the string. */
        uiText(painter, edit->comp,
               uiRectMake(box.x + caret_x - edit->scroll_x, box.y,
                          comp_w + pad, box.h),
               font, text_argb, UI_ALIGN_LEFT);
        uiFillRect(painter,
                   uiRectMake(box.x + caret_x - edit->scroll_x,
                              box.y + box.h - uiThemeScale(theme, 2), comp_w,
                              uiThemeScale(theme, 1)),
                   text_argb);
    }

    if (caret_visible)
        uiFillRect(painter,
                   uiRectMake(box.x + caret_x - edit->scroll_x,
                              box.y + uiThemeScale(theme, 1),
                              uiThemeScale(theme, 1), box.h - uiThemeScale(theme, 2)),
                   theme->text);

    uiPainterClipReset(painter);
}

/* UTF-8 length and encoding for one codepoint; anything outside the BMP is
 * rejected (the field is single-line input, not a text corpus). */
static int encodeCodepoint(unsigned cp, char* out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }

    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }

    if (cp >= 0xD800 && cp <= 0xDFFF)
        return 0;

    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

UiTextEditAction uiTextEditKey(UiTextEdit* edit, UiKey key, unsigned text,
                               unsigned mods)
{
    int caret;
    int ctrl = (mods & UI_MOD_CTRL) != 0;
    int shift = (mods & UI_MOD_SHIFT) != 0;

    if (!edit)
        return UI_TEXTEDIT_ACTION_NONE;

    if (key == UI_KEY_NONE) {
        /* Text input: control characters (Enter/Tab as \r/\t) never reach the
         * buffer; the shell sends those as key presses instead. */
        char utf8[4];
        int len;

        if (text < 0x20 || text == 0x7F)
            return UI_TEXTEDIT_ACTION_NONE;

        len = encodeCodepoint(text, utf8);

        if (len <= 0)
            return UI_TEXTEDIT_ACTION_NONE;

        utf8[len] = 0;
        return uiTextEditInsert(edit, utf8) ? UI_TEXTEDIT_ACTION_CHANGED
                                            : UI_TEXTEDIT_ACTION_NONE;
    }

    switch (key) {
    case UI_KEY_BACKSPACE:
        if (ctrl)
            return uiTextEditDeleteWord(edit, -1) ? UI_TEXTEDIT_ACTION_CHANGED
                                                  : UI_TEXTEDIT_ACTION_NONE;
        return uiTextEditBackspace(edit) ? UI_TEXTEDIT_ACTION_CHANGED
                                         : UI_TEXTEDIT_ACTION_NONE;

    case UI_KEY_DELETE:
        if (ctrl)
            return uiTextEditDeleteWord(edit, 1) ? UI_TEXTEDIT_ACTION_CHANGED
                                                 : UI_TEXTEDIT_ACTION_NONE;
        return uiTextEditDelete(edit) ? UI_TEXTEDIT_ACTION_CHANGED
                                      : UI_TEXTEDIT_ACTION_NONE;

    case UI_KEY_LEFT:
    case UI_KEY_RIGHT:
        caret = edit->caret;
        uiTextEditMove(edit, key == UI_KEY_LEFT ? -1 : 1, ctrl, shift);
        return edit->caret != caret ? UI_TEXTEDIT_ACTION_CARET
                                    : UI_TEXTEDIT_ACTION_NONE;

    case UI_KEY_HOME:
    case UI_KEY_END:
        caret = edit->caret;
        if (key == UI_KEY_HOME)
            uiTextEditHome(edit, shift);
        else
            uiTextEditEnd(edit, shift);
        return edit->caret != caret ? UI_TEXTEDIT_ACTION_CARET
                                    : UI_TEXTEDIT_ACTION_NONE;

    case UI_KEY_ENTER:
        return shift ? UI_TEXTEDIT_ACTION_NONE : UI_TEXTEDIT_ACTION_SUBMIT;

    case UI_KEY_ESCAPE:
        return UI_TEXTEDIT_ACTION_CANCEL;

    default:
        break;
    }

    if (ctrl) {
        switch (key) {
        case UI_KEY_A:
            uiTextEditSelectAll(edit);
            return UI_TEXTEDIT_ACTION_CARET;
        case UI_KEY_C:
            return UI_TEXTEDIT_ACTION_COPY;
        case UI_KEY_X:
            return UI_TEXTEDIT_ACTION_CUT;
        case UI_KEY_V:
            return UI_TEXTEDIT_ACTION_PASTE;
        default:
            break;
        }
    }

    /* A key with no command meaning does not insert anything. */
    return UI_TEXTEDIT_ACTION_NONE;
}
