/*
 * shell_downloads.h - the download list, owned by the shell.
 *
 * The engine adapter still performs the transfer (it has the job handle, the
 * engine's cancel call and the view that owns it), but the *state* a browser
 * shows - and that a view asks for through ShellHost - lives here: query
 * "downloads", action "downloads.cancel" / "downloads.reveal", and the
 * minishell://downloads.html resource. The rows are also in
 * <profile>/shell.db, so restarting the shell no longer forgets them.
 *
 * No engine types leak into this file: a view is an opaque handle used only to
 * pass back to agave_webview_cancel_download().
 */

#ifndef AGAVE_SHELL_DOWNLOADS_H
#define AGAVE_SHELL_DOWNLOADS_H

#define SHELL_DL_URL_CHARS 2048
#define SHELL_DL_PATH_CHARS 512
#define SHELL_DL_MAX 200

/* State values 0..4 match MC_DL_* in agave_webview.h. This one is the shell's
 * own: a job that was running when the previous process ended has nothing to
 * resume, so the list says interrupted instead of a permanent "Downloading". */
#define SHELL_DL_INTERRUPTED 5

/* Loads the newest rows from the store and rewrites stale "Downloading" rows.
 * Call once, after shellStoreOpen(). */
void shellDownloadsInit(void);

int  shellDownloadsAdd(int id, const char* url, const char* path, void* view);
void shellDownloadsProgress(int id, double received, double total);
void shellDownloadsFinish(int id, int state, double received, double total,
                          int error);
/* 1 when the row exists. `id` is the engine's per-session job id; `dbId` is the
 * stable one a view sees in JSON (0 when the store was unavailable). */
int  shellDownloadsGet(int index, int* id, int* dbId, int* state,
                       const char** url, const char** path, double* received,
                       double* total);
/* Stable-id lookup: 1 when found. `view` is NULL for a row loaded from a
 * previous session - there is no job left to cancel. */
int  shellDownloadsFind(int dbId, int* engineId, void** view, const char** path);
int  shellDownloadsCount(void);

/* [[{id,url,path,state,received,total}, ...]] as JSON (newest first). */
int  shellDownloadsJson(char* out, int cap);
/* The full minishell://downloads.html page. */
int  shellDownloadsHtml(void* out, int cap);

#endif /* AGAVE_SHELL_DOWNLOADS_H */
