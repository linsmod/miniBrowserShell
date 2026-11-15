/*
 * shell_pages.h - the default internal pages, as data.
 *
 * A view asks for one with host->res(url) and renders it however it likes (or
 * not at all). The shell does not intercept navigation and does not know which
 * backend drew what.
 */

#ifndef AGAVE_SHELL_PAGES_H
#define AGAVE_SHELL_PAGES_H

/* Returns the blob's full length; copies min(cap, len) bytes into `out` when
 * out != NULL and cap > 0; cap == 0 asks for the length only. 0 = no such page. */
int shellPageFetch(const char* url, void* out, int cap);

#endif /* AGAVE_SHELL_PAGES_H */
