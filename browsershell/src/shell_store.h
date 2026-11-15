/*
 * shell_store.h - the shell's own data, in SQLite.
 *
 * Settings stay in prefs.txt (a handful of keys a user may want to edit by
 * hand). The collections - history, bookmarks, session, downloads - live in
 * <profile>/shell.db: rewriting one whole text file on every change is how a
 * crashed process used to lose all of it.
 *
 * This is storage, not API: the view-facing surface is ShellHost (shell_api.h).
 * Nothing here knows about engines, pages or rendering.
 */

#ifndef AGAVE_SHELL_STORE_H
#define AGAVE_SHELL_STORE_H

#define SHELL_STORE_URL_CHARS 2048
#define SHELL_STORE_TITLE_CHARS 256

/* Opens <profileDir>/shell.db, creates the tables and imports the legacy
 * history.txt / bookmarks.txt / session.txt once (only when the tables are
 * empty). Returns 0 on success, <0 when SQLite is unavailable (the shell then
 * falls back to memory-only behaviour and logs it). */
int shellStoreOpen(const char* profileDir);
void shellStoreClose(void);
int shellStoreReady(void);

/* --- history (newest last, like the old array) --------------------------- */
int shellStoreHistoryAdd(const char* url, const char* title);
int shellStoreHistoryCount(void);
/* 1 when something was written; url/title may be NULL (ignored). */
int shellStoreHistoryAt(int index, char* url, int urlCap, char* title, int titleCap);
int shellStoreHistoryClear(void);
/* JSON array of the newest `limit` entries, oldest first:
 * [{"url":"…","title":"…","at":1700000000}, …]. Returns bytes written. */
int shellStoreHistoryQuery(const char* q, int limit, char* out, int cap);

/* --- bookmarks ----------------------------------------------------------- */
int shellStoreBookmarkAdd(const char* url, const char* title);   /* 1 added, 0 dup */
int shellStoreBookmarkRemove(const char* url);
int shellStoreBookmarkCount(void);
int shellStoreBookmarkAt(int index, char* url, int urlCap, char* title, int titleCap);
/* Replaces the table with `count` entries in one transaction. */
int shellStoreBookmarksReplace(const char* const* urls, const char* const* titles,
                               int count);

/* --- session (one list of URLs, like session.txt) ------------------------ */
int shellStoreSessionReplace(const char* const* urls, int count);
int shellStoreSessionCount(void);
int shellStoreSessionAt(int index, char* url, int urlCap);

/* --- downloads ----------------------------------------------------------- */
/* The engine's job id is per-session: it restarts at 1 in the next process, so
 * it cannot be the key. The row's `id` (AUTOINCREMENT-like rowid) is the stable
 * one a view sees; `engineId` is kept only to cancel a live job. */
int shellStoreDownloadAdd(int engineId, const char* url, const char* path,
                          int state, long long received, long long total, int err);
/* 1 when a row with that stable id was updated. */
int shellStoreDownloadUpdate(int id, int state, long long received,
                             long long total, int err);
int shellStoreDownloadCount(void);
/* Newest first (index 0 = most recent). 1 when the row exists; every out
 * parameter except the index may be NULL. */
int shellStoreDownloadAt(int index, int* id, int* engineId, int* state,
                         char* url, int urlCap, char* path, int pathCap,
                         long long* received, long long* total, int* err);
/* Rows left "Downloading" by a previous process cannot be resumed; rewrite
 * them (5 = interrupted) and return how many rows changed. */
int shellStoreDownloadMarkInterrupted(int state);
/* Drops everything past the newest `keep` rows; returns rows deleted. */
int shellStoreDownloadTrim(int keep);

#endif /* AGAVE_SHELL_STORE_H */
