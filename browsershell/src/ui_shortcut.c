/*
 * ui_shortcut.c - exact-modifier shortcut lookup.
 *
 * Pure data + one loop: no Win32 calls here, so the table can be asserted
 * headlessly.
 */

#include "ui_shortcut.h"

#include <stddef.h>

const UiShortcut* uiShortcutFind(const UiShortcut* list, int count,
                                 const UiKeyEvent* event)
{
    int i;

    if (!list || count <= 0 || !event)
        return NULL;

    /* A command runs on a press. Typed text is input for a field, and a
     * release is not a new command. */
    if (event->typed || !event->down || event->key == UI_KEY_NONE)
        return NULL;

    for (i = 0; i < count; ++i) {
        if (list[i].key == event->key && list[i].mods == event->mods)
            return &list[i];
    }

    return NULL;
}
