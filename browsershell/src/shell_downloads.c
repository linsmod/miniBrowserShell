/*
 * shell_downloads.c - the list of download jobs, newest first.
 *
 * The adapter reports events by id (the engine's download id); nothing here
 * knows what miniblink is. The list is capped so a long session cannot grow it
 * without bound.
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "shell_downloads.h"

typedef struct ShellDownload {
    int    id;
    int    state;          /* MC_DL_* */
    void*  view;           /* opaque; used for cancel only */
    double received;
    double total;
    int    error;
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

    ++s_count;
    return 1;
}

void shellDownloadsProgress(int id, double received, double total)
{
    ShellDownload* job = findById(id);

    if (!job)
        return;

    job->received = received;

    if (total > 0)
        job->total = total;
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
}

int shellDownloadsCount(void)
{
    return s_count;
}

int shellDownloadsGet(int index, int* id, int* state, const char** url,
                      const char** path, double* received, double* total)
{
    if (index < 0 || index >= s_count)
        return 0;

    if (id)
        *id = s_jobs[index].id;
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

        used += _snprintf(out + used, (size_t)(cap - used), "{\"url\":\"");
        used = jsonEscape(s_jobs[i].url, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used),
                          "\",\"path\":\"");
        used = jsonEscape(s_jobs[i].path, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used),
                          "\",\"state\":%d,\"received\":%lld,\"total\":%lld}",
                          s_jobs[i].state, (long long)s_jobs[i].received,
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
        "</style></head><body><h1>Downloads</h1>"
        "<p>Files are saved to the shell's download directory.</p>"
        "<table><thead><tr><th>File</th><th>State</th><th>Size</th><th>Source</th>"
        "</tr></thead><tbody>");

    if (s_count == 0)
        used += (size_t)_snprintf(html + used, need - used,
            "<tr><td colspan=\"4\">No downloads yet.</td></tr>");

    for (i = 0; i < s_count && used + 600 < need; ++i) {
        const ShellDownload* job = &s_jobs[i];
        const char* state = job->state == 0 ? "Downloading"
                          : job->state == 2 ? "Done"
                          : job->state == 3 ? "Failed"
                          : job->state == 4 ? "Cancelled" : "?";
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
        used += (size_t)_snprintf(html + used, need - used, "</code></td></tr>");
    }

    used += (size_t)_snprintf(html + used, need - used, "</tbody></table></body></html>");
    html[used < need ? used : need - 1] = 0;

    if (out && cap > 0) {
        int n = (int)used < cap ? (int)used : cap;
        memcpy(out, html, (size_t)n);
    }

    (void)target;
    free(html);
    return (int)used;
}
