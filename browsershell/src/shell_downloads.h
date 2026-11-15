/*
 * shell_downloads.h - the download list, owned by the shell.
 *
 * The engine adapter still performs the transfer (it has the job handle, the
 * engine's cancel call and the view that owns it), but the *state* a browser
 * shows - and that a view asks for through ShellHost - lives here: query
 * "downloads", action "downloads.cancel" / "downloads.reveal", and the
 * minishell://downloads.html resource.
 *
 * No engine types leak into this file: a view is an opaque handle used only to
 * pass back to agave_webview_cancel_download().
 */

#ifndef AGAVE_SHELL_DOWNLOADS_H
#define AGAVE_SHELL_DOWNLOADS_H

#define SHELL_DL_URL_CHARS 2048
#define SHELL_DL_PATH_CHARS 512
#define SHELL_DL_MAX 200

/* State values match MC_DL_* in agave_webview.h. */
int  shellDownloadsAdd(int id, const char* url, const char* path, void* view);
void shellDownloadsProgress(int id, double received, double total);
void shellDownloadsFinish(int id, int state, double received, double total,
                          int error);
/* 1 when the row exists (and its view/engine id were written out). */
int  shellDownloadsGet(int index, int* id, int* state, const char** url,
                       const char** path, double* received, double* total);
int  shellDownloadsCount(void);

/* [[{url,path,state,received,total}, ...]] as JSON (oldest first). */
int  shellDownloadsJson(char* out, int cap);
/* The full minishell://downloads.html page. */
int  shellDownloadsHtml(void* out, int cap);

#endif /* AGAVE_SHELL_DOWNLOADS_H */
