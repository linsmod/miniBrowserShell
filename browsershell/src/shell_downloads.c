/*
 * shell_downloads.c - the list of download jobs, newest first.
 *
 * The adapter reports events by id (the engine's download id); nothing here
 * knows what miniblink is. The rows live in <profile>/shell.db, so the list
 * survives a restart; only a job that is still running keeps a view handle
 * (used for cancel), and that handle never outlives the process.
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "shell_downloads.h"
#include "shell_store.h"
#include "agb_log.h"

typedef struct ShellDownload {
    int    id;             /* engine job id, this session only */
    int    dbId;           /* stable id (<profile>/shell.db), 0 = not stored */
    int    state;          /* MC_DL_*, plus SHELL_DL_INTERRUPTED */
    void*  view;           /* opaque; used for cancel only */
    double received;
    double total;
    int    error;
    DWORD  writeMs;        /* throttles progress writes */
    double writeBytes;
    char   url[SHELL_DL_URL_CHARS];
    char   path[SHELL_DL_PATH_CHARS];
} ShellDownload;

/* Newest first: index 0 is the most recent job. */
static ShellDownload s_jobs[SHELL_DL_MAX];
static int           s_count;

static ShellDownload* findById(int id)
{
    int i;

    for (i = 0; i < s_count; ++i)
        if (s_jobs[i].id == id)
            return &s_jobs[i];

    return NULL;
}

void shellDownloadsInit(void)
{
    int i;
    int interrupted = 0;

    s_count = 0;

    if (!shellStoreReady()) {
        agbLog(AGB_LOG_SHELL, "downloads: store unavailable, list starts empty (pid=%lu)",
               (unsigned long)GetCurrentProcessId());
        return;
    }

    /* A job that was running when the process died has nothing to resume; say
     * "interrupted" instead of leaving a permanent "Downloading" row. */
    interrupted = shellStoreDownloadMarkInterrupted(SHELL_DL_INTERRUPTED);

    for (i = 0; i < SHELL_DL_MAX; ++i) {
        ShellDownload* job = &s_jobs[s_count];
        int state = 0;
        long long received = 0;
        long long total = 0;

        if (!shellStoreDownloadAt(i, &job->dbId, &job->id, &state, job->url,
                                  sizeof(job->url), job->path, sizeof(job->path),
                                  &received, &total, &job->error))
            break;

        job->state = state;
        job->view = NULL;   /* a row from a previous process has no job */
        job->received = (double)received;
        job->total = (double)total;
        job->writeMs = GetTickCount();
        job->writeBytes = job->received;
        ++s_count;
    }

    agbLog(AGB_LOG_SHELL, "downloads: %d loaded from the store (%d interrupted) (pid=%lu)",
           s_count, interrupted, (unsigned long)GetCurrentProcessId());
}

int shellDownloadsAdd(int id, const char* url, const char* path, void* view)
{
    ShellDownload* job;

    if (s_count >= SHELL_DL_MAX) {
        /* Drop the oldest (last) row. */
        --s_count;
    }

    memmove(&s_jobs[1], &s_jobs[0], sizeof(s_jobs[0]) * (size_t)s_count);

    job = &s_jobs[0];
    memset(job, 0, sizeof(*job));
    job->id = id;
    job->state = 0;   /* MC_DL_STARTED */
    job->view = view;

    _snprintf(job->url, sizeof(job->url), "%s", url ? url : "");
    job->url[sizeof(job->url) - 1] = 0;
    _snprintf(job->path, sizeof(job->path), "%s", path ? path : "");
    job->path[sizeof(job->path) - 1] = 0;

    job->dbId = shellStoreDownloadAdd(id, job->url, job->path, job->state, 0, 0, 0);
    job->writeMs = GetTickCount();

    ++s_count;
    return 1;
}

/* The engine's progress callback is much denser than a disk write should be:
 * one UPDATE per half second (or per megabyte) is enough for a list nobody
 * watches at frame rate. */
static int shouldWrite(const ShellDownload* job, double received, double total)
{
    DWORD now = GetTickCount();

    if (job->total <= 0 && total > 0)
        return 1;
    if ((DWORD)(now - job->writeMs) >= 500)
        return 1;
    if (received - job->writeBytes >= 1048576.0)
        return 1;

    return 0;
}

void shellDownloadsProgress(int id, double received, double total)
{
    ShellDownload* job = findById(id);

    if (!job)
        return;

    job->received = received;

    if (total > 0)
        job->total = total;

    if (shouldWrite(job, received, total)) {
        shellStoreDownloadUpdate(job->dbId, job->state, (long long)received,
                                 (long long)job->total, job->error);
        job->writeMs = GetTickCount();
        job->writeBytes = received;
    }
}

void shellDownloadsFinish(int id, int state, double received, double total,
                          int error)
{
    ShellDownload* job = findById(id);

    if (!job)
        return;

    job->state = state;
    job->received = received;

    if (total > 0)
        job->total = total;

    job->error = error;
    job->view = NULL;   /* the adapter drops its view reference at this point */

    shellStoreDownloadUpdate(job->dbId, state, (long long)received,
                             (long long)job->total, error);
    job->writeMs = GetTickCount();
    job->writeBytes = received;

    agbLog(AGB_LOG_SHELL, "downloads: finish id=%d state=%d (pid=%lu)", job->dbId,
           state, (unsigned long)GetCurrentProcessId());
}

int shellDownloadsCount(void)
{
    return s_count;
}

int shellDownloadsGet(int index, int* id, int* dbId, int* state,
                      const char** url, const char** path, double* received,
                      double* total)
{
    if (index < 0 || index >= s_count)
        return 0;

    if (id)
        *id = s_jobs[index].id;
    if (dbId)
        *dbId = s_jobs[index].dbId;
    if (state)
        *state = s_jobs[index].state;
    if (url)
        *url = s_jobs[index].url;
    if (path)
        *path = s_jobs[index].path;
    if (received)
        *received = s_jobs[index].received;
    if (total)
        *total = s_jobs[index].total;

    return 1;
}

int shellDownloadsFind(int dbId, int* engineId, void** view, const char** path)
{
    int i;

    for (i = 0; i < s_count; ++i) {
        if (s_jobs[i].dbId != dbId || dbId <= 0)
            continue;

        if (engineId)
            *engineId = s_jobs[i].id;
        if (view)
            *view = s_jobs[i].view;
        if (path)
            *path = s_jobs[i].path;
        return 1;
    }

    return 0;
}


/* --- JSON ---------------------------------------------------------------- */

static int jsonEscape(const char* text, char* out, int cap, int used)
{
    const unsigned char* p = (const unsigned char*)(text ? text : "");

    while (*p && used < cap - 7) {
        switch (*p) {
        case '"':  out[used++] = '\\'; out[used++] = '"';  break;
        case '\\': out[used++] = '\\'; out[used++] = '\\'; break;
        case '\n': out[used++] = '\\'; out[used++] = 'n';  break;
        case '\r': out[used++] = '\\'; out[used++] = 'r';  break;
        case '\t': out[used++] = '\\'; out[used++] = 't';  break;
        default:
            if (*p < 0x20) {
                used += _snprintf(out + used, (size_t)(cap - used), "\\u%04x", *p);
            } else {
                out[used++] = (char)*p;
            }
            break;
        }
        ++p;
    }

    return used;
}

int shellDownloadsJson(char* out, int cap)
{
    int used = 0;
    int i;

    if (!out || cap < 8)
        return 0;

    out[used++] = '[';

    for (i = s_count - 1; i >= 0 && used < cap - 320; --i) {
        if (used > 1)
            out[used++] = ',';

        used += _snprintf(out + used, (size_t)(cap - used),
                          "{\"id\":%d,\"state\":%d,\"url\":\"", s_jobs[i].dbId,
                          s_jobs[i].state);
        used = jsonEscape(s_jobs[i].url, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used),
                          "\",\"path\":\"");
        used = jsonEscape(s_jobs[i].path, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used),
                          "\",\"received\":%lld,\"total\":%lld}",
                          (long long)s_jobs[i].received,
                          (long long)s_jobs[i].total);
    }

    out[used++] = ']';
    out[used] = 0;

    return used;
}

/* --- the downloads page -------------------------------------------------- */

static int htmlEscape(const char* text, char* out, int cap, int used)
{
    const unsigned char* p = (const unsigned char*)(text ? text : "");

    while (*p && used < cap - 8) {
        switch (*p) {
        case '<': used += _snprintf(out + used, (size_t)(cap - used), "&lt;"); break;
        case '>': used += _snprintf(out + used, (size_t)(cap - used), "&gt;"); break;
        case '&': used += _snprintf(out + used, (size_t)(cap - used), "&amp;"); break;
        case '"': used += _snprintf(out + used, (size_t)(cap - used), "&quot;"); break;
        default:  out[used++] = (char)*p; break;
        }
        ++p;
    }

    return used;
}

int shellDownloadsHtml(void* out, int cap)
{
    size_t need = 65536;
    size_t used = 0;
    char* html = (char*)malloc(need);
    char* target = html;
    int i;

    (void)out;
    (void)cap;

    if (!html)
        return 0;

    used += (size_t)_snprintf(html + used, need - used,
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        "<meta name=\"color-scheme\" content=\"light dark\">"
        "<title>Downloads</title><style>"
        "body{font:14px/1.5 'Segoe UI',system-ui,sans-serif;margin:0;padding:32px 40px;"
        "background:#fff;color:#202124}"
        "@media (prefers-color-scheme:dark){body{background:#202124;color:#e8eaed}"
        "td{color:#e8eaed!important}thead th{color:#9aa0a6!important}"
        "table,th,td{border-color:#3c4043!important}}"
        "h1{font-size:20px;margin:0 0 4px}p{color:#5f6368;margin:0 0 24px}"
        "table{border-collapse:collapse;width:100%%}"
        "th,td{text-align:left;padding:8px 10px;border-bottom:1px solid #e8eaed;"
        "vertical-align:top;word-break:break-all}"
        "th{font-weight:600;color:#5f6368;font-size:12px;text-transform:uppercase}"
        "code{font:12px Consolas,monospace}"
        "button{font:inherit;padding:2px 10px;border-radius:6px;cursor:pointer;"
        "border:1px solid #c4c7c5;background:transparent;color:inherit}"
        "button:hover{background:rgba(128,128,128,.15)}"
        "</style></head><body><h1>Downloads</h1>"
        "<p>Files are saved to the shell's download directory.</p>"
        "<table><thead><tr><th>File</th><th>State</th><th>Size</th><th>Source</th>"
        "<th></th></tr></thead><tbody>");

    if (s_count == 0)
        used += (size_t)_snprintf(html + used, need - used,
            "<tr><td colspan=\"5\">No downloads yet.</td></tr>");

    for (i = 0; i < s_count && used + 900 < need; ++i) {
        const ShellDownload* job = &s_jobs[i];
        const char* state = job->state == 0 ? "Downloading"
                          : job->state == 2 ? "Done"
                          : job->state == 3 ? "Failed"
                          : job->state == 4 ? "Cancelled"
                          : job->state == SHELL_DL_INTERRUPTED ? "Interrupted"
                          : "?";
        char size[64];

        if (job->total > 0)
            _snprintf(size, sizeof(size), "%.1f / %.1f MB",
                      job->received / 1048576.0, job->total / 1048576.0);
        else
            _snprintf(size, sizeof(size), "%.1f MB", job->received / 1048576.0);
        size[sizeof(size) - 1] = 0;

        used += (size_t)_snprintf(html + used, need - used, "<tr><td><code>");
        used = (size_t)htmlEscape(job->path, html, (int)need, (int)used);
        used += (size_t)_snprintf(html + used, need - used,
                                  "</code></td><td>%s</td><td>%s</td><td><code>",
                                  state, size);
        used = (size_t)htmlEscape(job->url, html, (int)need, (int)used);
        used += (size_t)_snprintf(html + used, need - used, "</code></td><td>");

        /* The buttons talk to the shell through the generic host route
         * (host:action:<name>|<json>); only a live job can be cancelled, and
         * only a row with a path has something to show in Explorer. */
        if (job->state == 0)
            used += (size_t)_snprintf(html + used, need - used,
                                      "<button onclick=\"agbDownloadAction('cancel',%d)\">"
                                      "Cancel</button>", job->dbId);
        else if (job->path[0])
            used += (size_t)_snprintf(html + used, need - used,
                                      "<button onclick=\"agbDownloadAction('reveal',%d)\">"
                                      "Show</button>", job->dbId);

        used += (size_t)_snprintf(html + used, need - used, "</td></tr>");
    }

    used += (size_t)_snprintf(html + used, need - used,
        "</tbody></table>"
        "<script>"
        "function agbDownloadAction(name,id){"
        "try{agavePostMessage('host:action:0:downloads.'+name+'|{\"id\":'+id+'}');"
        "setTimeout(function(){location.reload()},500);}catch(e){}}"
        "</script></body></html>");
    html[used < need ? used : need - 1] = 0;

    if (out && cap > 0) {
        int n = (int)used < cap ? (int)used : cap;
        memcpy(out, html, (size_t)n);
    }

    (void)target;
    free(html);
    return (int)used;
}
