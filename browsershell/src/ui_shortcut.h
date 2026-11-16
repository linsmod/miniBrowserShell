/*
 * ui_shortcut.h - keyboard shortcuts as data.
 *
 * A shortcut is a physical key plus an exact modifier mask; the lookup returns
 * the entry the shell bound to it. "Exact" matters: Ctrl+T opens a tab and
 * Ctrl+Shift+T reopens the last closed one, so a missing mask must not fall
 * through to the shorter binding.
 *
 * The key is a UiKey, not a virtual key: ui_event.h owns the key space, so the
 * table cannot depend on Win32. That also keeps NumpadAdd and Equal apart -
 * both type '+', and Ctrl on either is a different binding.
 *
 * The name is "shortcut", not Win32's "accelerator": in this codebase the word
 * accelerator reads as a performance feature, and these are just key bindings.
 */

#ifndef AGAVE_UI_SHORTCUT_H
#define AGAVE_UI_SHORTCUT_H

/* UI_MOD_* and UiKey live with the input contract (ui_event.h): the shortcut
 * table and the key events must agree on the same bits and the same keys. */
#include "ui_event.h"

typedef struct {
    UiKey       key;      /* physical key (UI_KEY_A, UI_KEY_NUMPAD_ADD, ...) */
    unsigned    mods;     /* UI_MOD_* bit mask; 0 = no modifier required */
    int         command;  /* caller-defined command id, never 0 */
    const char* label;    /* how the binding is named in logs, e.g. "ctrl+t" */
} UiShortcut;

/* The entry bound to this key press with exactly these modifiers, or NULL when
 * nothing matches. Only a key press (not typed text, not a release) can run a
 * command. The first matching entry wins, so put specific masks first. */
const UiShortcut* uiShortcutFind(const UiShortcut* list, int count,
                                 const UiKeyEvent* event);

#endif /* AGAVE_UI_SHORTCUT_H */
