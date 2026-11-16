/*
 * ui_textedit.h - an offscreen, single-line text field.
 *
 * B2 of the compositor task: the address bar and the find box should be painted
 * by the UI layer instead of hosting a native EDIT. This is the model half - a
 * UTF-8 buffer with a caret, a selection, horizontal scroll and the drawing -
 * with no HWND and no GDI caret, so it can be exercised headlessly.
 *
 * Caret positions are byte offsets into `text` and always sit on a UTF-8
 * codepoint boundary; movement steps whole codepoints, so a CJK character is
 * never split.
 */

#ifndef AGAVE_UI_TEXTEDIT_H
#define AGAVE_UI_TEXTEDIT_H

#include "ui_widgets.h"
#include "ui_event.h"     /* UiKey, UI_MOD_* */

#define UI_TEXTEDIT_CAP 4096   /* bytes, NUL included */
#define UI_TEXTEDIT_COMP 256   /* IME composition string, bytes */

typedef struct {
    char text[UI_TEXTEDIT_CAP];
    int  len;          /* bytes used, excluding the NUL */
    int  caret;        /* byte offset, 0..len */
    int  anchor;       /* selection anchor; equal to caret when nothing is selected */
    int  scroll_x;     /* DIPs the text is scrolled left (caret stays visible) */

    /* IME composition: what the IME is still building at the caret. The shell
     * fills it from WM_IME_COMPOSITION and clears it when the result is
     * committed (or cancelled); it is drawn underlined and is never part of
     * `text` until then. */
    char comp[UI_TEXTEDIT_COMP];
    int  comp_len;
} UiTextEdit;

void uiTextEditInit(UiTextEdit* edit);

/* Replaces the contents; the caret goes to the end and the selection drops. */
void uiTextEditSetText(UiTextEdit* edit, const char* utf8);

int  uiTextEditHasSelection(const UiTextEdit* edit);
void uiTextEditSelectAll(UiTextEdit* edit);
void uiTextEditClearSelection(UiTextEdit* edit);

/* Editing. Each returns 1 when the text changed. Insert replaces the selection,
 * backspace/delete drop one codepoint (or the selection) next to the caret. */
int uiTextEditInsert(UiTextEdit* edit, const char* utf8);
int uiTextEditBackspace(UiTextEdit* edit);
int uiTextEditDelete(UiTextEdit* edit);
/* Ctrl+Backspace / Ctrl+Delete: drop the selection, or the word next to the
 * caret. `dir` is -1 (before) or +1 (after). */
int uiTextEditDeleteWord(UiTextEdit* edit, int dir);

/* The IME composition at the caret: drawn after the caret, underlined, and not
 * part of the text until the shell commits it (insert + clear). An empty or
 * NULL string clears it. */
void uiTextEditSetComposition(UiTextEdit* edit, const char* utf8);

/* Caret movement. `dir` is -1/+1; `word` jumps to the next/previous word start;
 * `extend` keeps the anchor so the selection grows/shrinks. */
void uiTextEditMove(UiTextEdit* edit, int dir, int word, int extend);
void uiTextEditHome(UiTextEdit* edit, int extend);
void uiTextEditEnd(UiTextEdit* edit, int extend);

/* Mouse: the caret index under a client x, measured from the box's left edge.
 * `shift` keeps the anchor, the drag variant only moves the caret end. */
int  uiTextEditIndexAtX(const UiTextEdit* edit, const UiTheme* theme,
                        const UiFont* font, int x);
/* Caret position in DIPs from the box's left edge (scroll applied), for the IME
 * candidate window and any caret-anchored popup. */
int  uiTextEditCaretX(const UiTextEdit* edit, const UiTheme* theme,
                      const UiFont* font);
void uiTextEditClick(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                     int x, int shift);
void uiTextEditDrag(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                    int x);

/* What one key press did, so the shell knows whether to repaint, submit or
 * restore its own value. */
typedef enum {
    UI_TEXTEDIT_ACTION_NONE = 0,   /* key not handled */
    UI_TEXTEDIT_ACTION_CHANGED,    /* text changed */
    UI_TEXTEDIT_ACTION_CARET,      /* caret/selection moved only */
    UI_TEXTEDIT_ACTION_SUBMIT,     /* Enter: caller navigates with the text */
    UI_TEXTEDIT_ACTION_CANCEL,     /* Escape: caller restores its value */
    UI_TEXTEDIT_ACTION_COPY,       /* Ctrl+C: caller writes the selection */
    UI_TEXTEDIT_ACTION_CUT,        /* Ctrl+X: caller writes, then inserts "" */
    UI_TEXTEDIT_ACTION_PASTE       /* Ctrl+V: caller inserts the clipboard */
} UiTextEditAction;

/* Maps one key event onto the model. `key` is the physical key (ui_event.h);
 * UI_KEY_NONE with `text` is characters to insert, which is what the shell
 * passes for a typed message. `mods` is UI_MOD_*. Clipboard actions are
 * reported, not performed: the shell owns the clipboard. */
UiTextEditAction uiTextEditKey(UiTextEdit* edit, UiKey key, unsigned text,
                               unsigned mods);

/* Paints the field inside `box`: selection, text (or `placeholder` when empty),
 * then the caret when `caret_visible` (the caller owns the blink phase). The
 * text is scrolled so the caret stays inside the box. */
void uiTextEditPaint(UiTextEdit* edit, UiPainter* painter, const UiTheme* theme,
                     const UiFont* font, UiRect box, const char* placeholder,
                     unsigned text_argb, unsigned placeholder_argb,
                     int caret_visible);

#endif /* AGAVE_UI_TEXTEDIT_H */
