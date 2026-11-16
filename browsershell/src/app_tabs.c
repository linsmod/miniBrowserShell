/*
 * app_tabs.c - pure tab-slot model for the lite shell (see app_tabs.h).
 */

#include "app_tabs.h"

#include <stdio.h>
#include <string.h>

void appTabsInit(AppTabs* tabs)
{
    memset(tabs, 0, sizeof(*tabs));
    tabs->active = -1;
}

int appTabsCount(const AppTabs* tabs)
{
    int count = 0;
    int i;

    for (i = 0; i < UI_MAX_TABS; ++i)
        if (tabs->tab[i].used)
            ++count;

    return count;
}

static int firstFree(const AppTabs* tabs)
{
    int i;

    for (i = 0; i < UI_MAX_TABS; ++i)
        if (!tabs->tab[i].used)
            return i;

    return -1;
}

int appTabsCreate(AppTabs* tabs, const char* url)
{
    int rightmost = -1;
    int index;
    int i;

    for (i = 0; i < UI_MAX_TABS; ++i)
        if (tabs->tab[i].used)
            rightmost = i;

    index = rightmost + 1 < UI_MAX_TABS ? rightmost + 1 : firstFree(tabs);

    if (index < 0)
        return -1;

    memset(&tabs->tab[index], 0, sizeof(tabs->tab[index]));
    tabs->tab[index].used = 1;

    if (url && url[0]) {
        strncpy(tabs->tab[index].url, url, APP_TAB_URL_MAX - 1);
        tabs->tab[index].url[APP_TAB_URL_MAX - 1] = 0;
    }

    if (tabs->active < 0)
        tabs->active = index;

    return index;
}

int appTabsClose(AppTabs* tabs, int index)
{
    int i;

    if (index < 0 || index >= UI_MAX_TABS || !tabs->tab[index].used)
        return tabs->active;

    memset(&tabs->tab[index], 0, sizeof(tabs->tab[index]));

    if (tabs->active != index)
        return tabs->active;

    /* The closed tab was active: hand the selection to the next used tab on
     * the right, else the previous one, else nothing. */
    for (i = index + 1; i < UI_MAX_TABS; ++i) {
        if (tabs->tab[i].used) {
            tabs->active = i;
            return tabs->active;
        }
    }

    for (i = index - 1; i >= 0; --i) {
        if (tabs->tab[i].used) {
            tabs->active = i;
            return tabs->active;
        }
    }

    tabs->active = -1;
    return tabs->active;
}

int appTabsActivate(AppTabs* tabs, int index)
{
    if (index < 0 || index >= UI_MAX_TABS || !tabs->tab[index].used)
        return 0;

    tabs->active = index;
    return 1;
}

int appTabsStep(AppTabs* tabs, int direction)
{
    int i;
    int step = direction >= 0 ? 1 : -1;

    if (tabs->active < 0 || appTabsCount(tabs) < 2)
        return 0;

    for (i = 1; i <= UI_MAX_TABS; ++i) {
        int index = ((tabs->active + step * i) % UI_MAX_TABS + UI_MAX_TABS) %
                    UI_MAX_TABS;

        if (tabs->tab[index].used) {
            tabs->active = index;
            return 1;
        }
    }

    return 0;
}

void appTabsSetUrl(AppTabs* tabs, int index, const char* url)
{
    if (index < 0 || index >= UI_MAX_TABS || !tabs->tab[index].used)
        return;

    strncpy(tabs->tab[index].url, url ? url : "", APP_TAB_URL_MAX - 1);
    tabs->tab[index].url[APP_TAB_URL_MAX - 1] = 0;
}

void appTabsSetTitle(AppTabs* tabs, int index, const char* title)
{
    if (index < 0 || index >= UI_MAX_TABS || !tabs->tab[index].used)
        return;

    strncpy(tabs->tab[index].title, title ? title : "", APP_TAB_TITLE_MAX - 1);
    tabs->tab[index].title[APP_TAB_TITLE_MAX - 1] = 0;
}

/* --- unit tests ----------------------------------------------------------- */

static int check(int condition, const char* what)
{
    if (condition)
        return 0;

    fprintf(stderr, "app-tabs: FAIL %s\n", what);
    return 1;
}

int appTabsSelfTest(void)
{
    AppTabs tabs;
    int failures = 0;
    int a;
    int b;
    int c;

    appTabsInit(&tabs);
    failures += check(appTabsCount(&tabs) == 0, "new model is empty");
    failures += check(tabs.active == -1, "new model has no active tab");

    a = appTabsCreate(&tabs, "https://a/");
    b = appTabsCreate(&tabs, "https://b/");
    c = appTabsCreate(&tabs, "https://c/");
    failures += check(a == 0 && b == 1 && c == 2, "tabs append at the right end");
    failures += check(appTabsCount(&tabs) == 3, "three tabs counted");
    failures += check(tabs.active == 0, "first tab becomes active");

    failures += check(appTabsActivate(&tabs, 2) == 1 && tabs.active == 2,
                      "activate a valid tab");
    failures += check(appTabsActivate(&tabs, 9) == 0 && tabs.active == 2,
                      "activate rejects an unused slot");

    /* Close a non-active tab: the active one stays. */
    failures += check(appTabsClose(&tabs, 1) == 2, "closing a background tab keeps active");
    failures += check(appTabsCount(&tabs) == 2, "count drops after close");

    /* A new tab must not fill the hole at slot 1; it goes past slot 2. */
    failures += check(appTabsCreate(&tabs, "https://d/") == 3,
                      "new tab skips the hole and appends");
    failures += check(appTabsCount(&tabs) == 3, "count after append");

    /* Closing the active tab selects the next used one on the right. */
    appTabsActivate(&tabs, 2);
    failures += check(appTabsClose(&tabs, 2) == 3, "close active picks the next used tab");

    /* Cycle wraps over the used slots only. */
    appTabsActivate(&tabs, 3);
    failures += check(appTabsStep(&tabs, 1) == 1 && tabs.active == 0,
                      "step forward wraps to the first used tab");
    failures += check(appTabsStep(&tabs, -1) == 1 && tabs.active == 3,
                      "step backward wraps to the last used tab");

    /* URL/title fields are copied with a terminator. */
    appTabsSetUrl(&tabs, 0, "https://x/");
    failures += check(strcmp(tabs.tab[0].url, "https://x/") == 0, "url is stored");
    appTabsSetTitle(&tabs, 0, "X");
    failures += check(strcmp(tabs.tab[0].title, "X") == 0, "title is stored");

    /* Emptying the model clears the active index. */
    appTabsClose(&tabs, 0);
    appTabsClose(&tabs, 3);
    failures += check(appTabsCount(&tabs) == 0 && tabs.active == -1,
                      "last close leaves no active tab");

    return failures;
}
