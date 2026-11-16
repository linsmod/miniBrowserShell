/*
 * ui_shortcut.h - keyboard shortcuts as data.
 *
 * A shortcut is a virtual key plus an exact modifier mask; the lookup returns
 * the entry the shell bound to it. "Exact" matters: Ctrl+T opens a tab and
 * Ctrl+Shift+T reopens the last closed one, so a missing mask must not fall
 * through to the shorter binding.
 *
 * The name is "shortcut", not Win32's "accelerator": in this codebase the word
 * accelerator reads as a performance feature, and these are just key bindings.
 */

#ifndef AGAVE_UI_SHORTCUT_H
#define AGAVE_UI_SHORTCUT_H

/* UI_MOD_* lives with the input contract now (ui_event.h): the shortcut table
 * and the pointer/key events must agree on the same bits. */
#include "ui_event.h"

typedef struct {
    int         vk;       /* Win32 virtual-key code (VK_* or an ASCII letter) */
    unsigned    mods;     /* UI_MOD_* bit mask; 0 = no modifier required */
    int         command;  /* caller-defined command id, never 0 */
    const char* label;    /* how the binding is named in logs, e.g. "ctrl+t" */
} UiShortcut;

/* The entry bound to `vk` with exactly `mods` held, or NULL when nothing
 * matches. The first matching entry wins, so put more specific masks first. */
const UiShortcut* uiShortcutFind(const UiShortcut* list, int count, int vk,
                                 unsigned mods);

#endif /* AGAVE_UI_SHORTCUT_H */
