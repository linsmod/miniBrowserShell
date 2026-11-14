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

#define UI_TEXTEDIT_CAP 4096   /* bytes, NUL included */

typedef struct {
    char text[UI_TEXTEDIT_CAP];
    int  len;          /* bytes used, excluding the NUL */
    int  caret;        /* byte offset, 0..len */
    int  anchor;       /* selection anchor; equal to caret when nothing is selected */
    int  scroll_x;     /* DIPs the text is scrolled left (caret stays visible) */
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

/* Caret movement. `dir` is -1/+1; `word` jumps to the next/previous word start;
 * `extend` keeps the anchor so the selection grows/shrinks. */
void uiTextEditMove(UiTextEdit* edit, int dir, int word, int extend);
void uiTextEditHome(UiTextEdit* edit, int extend);
void uiTextEditEnd(UiTextEdit* edit, int extend);

/* Mouse: the caret index under a client x, measured from the box's left edge.
 * `shift` keeps the anchor, the drag variant only moves the caret end. */
int  uiTextEditIndexAtX(const UiTextEdit* edit, const UiTheme* theme,
                        const UiFont* font, int x);
void uiTextEditClick(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                     int x, int shift);
void uiTextEditDrag(UiTextEdit* edit, const UiTheme* theme, const UiFont* font,
                    int x);

/* Paints the field inside `box`: selection, text (or `placeholder` when empty),
 * then the caret. The text is scrolled so the caret stays inside the box. */
void uiTextEditPaint(UiTextEdit* edit, UiPainter* painter, const UiTheme* theme,
                     const UiFont* font, UiRect box, const char* placeholder,
                     unsigned text_argb, unsigned placeholder_argb);

#endif /* AGAVE_UI_TEXTEDIT_H */
