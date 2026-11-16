/*
 * app_tabs.h - the new lite shell's tab model.
 *
 * Pure data: slots, the active index and the per-tab URL/title/view pointer.
 * No Win32, no UI, so it can be unit-tested without a window or an engine
 * (`--unit` runs appTabsSelfTest()).
 *
 * Slot rule (same as the full shell): a new tab goes to the right of the
 * rightmost used slot, not into a hole left by a close; when the strip is full
 * it falls back to the first free slot.
 */

#ifndef AGAVE_APP_TABS_H
#define AGAVE_APP_TABS_H

#include "ui_widgets.h"   /* UI_MAX_TABS */

#define APP_TAB_URL_MAX   512
#define APP_TAB_TITLE_MAX 256

typedef struct {
    int   used;
    void* view;           /* opaque: the shell's AgaveWebView*, NULL when unused */
    char  url[APP_TAB_URL_MAX];
    char  title[APP_TAB_TITLE_MAX];
} AppTab;

typedef struct {
    AppTab tab[UI_MAX_TABS];
    int    active;        /* model index, -1 when there is no tab */
} AppTabs;

void appTabsInit(AppTabs* tabs);
int  appTabsCount(const AppTabs* tabs);

/* Adds a tab at the right end (see the slot rule). Returns its index or -1. */
int  appTabsCreate(AppTabs* tabs, const char* url);

/* Removes the tab; returns the new active index (-1 when none are left). */
int  appTabsClose(AppTabs* tabs, int index);

/* 1 when the index is valid and became active. */
int  appTabsActivate(AppTabs* tabs, int index);

/* Cycles the active tab among the used slots, direction +1/-1, wrapping.
 * Returns 1 when it moved. */
int  appTabsStep(AppTabs* tabs, int direction);

void appTabsSetUrl(AppTabs* tabs, int index, const char* url);
void appTabsSetTitle(AppTabs* tabs, int index, const char* title);

/* Pure unit tests (no window, no engine). Returns the number of failures and
 * prints each one to stderr. */
int  appTabsSelfTest(void);

#endif /* AGAVE_APP_TABS_H */
