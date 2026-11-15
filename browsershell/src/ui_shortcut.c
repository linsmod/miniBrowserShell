/*
 * ui_shortcut.c - exact-modifier shortcut lookup.
 *
 * Pure data + one loop: no Win32 calls here, so the table can be asserted
 * headlessly.
 */

#include "ui_shortcut.h"

#include <stddef.h>

const UiShortcut* uiShortcutFind(const UiShortcut* list, int count, int vk,
                                 unsigned mods)
{
    int i;

    if (!list || count <= 0)
        return NULL;

    for (i = 0; i < count; ++i) {
        if (list[i].vk == vk && list[i].mods == mods)
            return &list[i];
    }

    return NULL;
}
