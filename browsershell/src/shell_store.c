/*
 * shell_store.c - history / bookmarks / session in <profile>/shell.db.
 *
 * One connection, opened once at startup. Every write is a transaction, so a
 * crash in the middle leaves the previous state intact instead of a truncated
 * text file. The legacy text files are imported once, then left alone.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sqlite3.h"
#include "shell_store.h"
#include "agb_log.h"

static sqlite3* s_db;
static char     s_dbPath[MAX_PATH];

static void storeLog(const char* what, const char* detail)
{
    agbLog(AGB_LOG_SHELL, "store: %s%s%s (pid=%lu)", what, detail ? " " : "",
           detail ? detail : "", (unsigned long)GetCurrentProcessId());
}

static int execSql(const char* sql)
{
    char* error = NULL;

    if (!s_db)
        return -1;

    if (sqlite3_exec(s_db, sql, NULL, NULL, &error) != SQLITE_OK) {
        storeLog("sql failed:", error ? error : "?");
        if (error)
            sqlite3_free(error);
        return -1;
    }

    return 0;
}

int shellStoreReady(void)
{
    return s_db != NULL;
}

static void legacyPath(const char* profileDir, const char* name, char* out, int cap)
{
    _snprintf(out, (size_t)cap, "%s\\%s", profileDir, name);
    out[cap - 1] = 0;
}

/* --- one-time import ----------------------------------------------------- */

static int tableEmpty(const char* table)
{
    sqlite3_stmt* st = NULL;
    int empty = 1;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db, table, -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        empty = sqlite3_column_int(st, 0) == 0;

    if (st)
        sqlite3_finalize(st);

    return empty;
}

static void importLegacy(const char* profileDir)
{
    char path[MAX_PATH];
    char line[SHELL_STORE_URL_CHARS + SHELL_STORE_TITLE_CHARS];
    FILE* file;
    int imported = 0;

    if (!s_db)
        return;

    /* history.txt: one URL per line. */
    if (tableEmpty("SELECT COUNT(*) FROM history")) {
        legacyPath(profileDir, "history.txt", path, sizeof(path));
        file = fopen(path, "rb");

        if (file) {
            sqlite3_exec(s_db, "BEGIN", NULL, NULL, NULL);

            while (fgets(line, sizeof(line), file)) {
                size_t n = strlen(line);

                while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                    line[--n] = 0;
                if (!n)
                    continue;

                if (shellStoreHistoryAdd(line, "") > 0)
                    ++imported;
            }

            fclose(file);
            sqlite3_exec(s_db, "COMMIT", NULL, NULL, NULL);
        }
    }

    /* bookmarks.txt: "url\ttitle" per line. */
    if (tableEmpty("SELECT COUNT(*) FROM bookmarks")) {
        legacyPath(profileDir, "bookmarks.txt", path, sizeof(path));
        file = fopen(path, "rb");

        if (file) {
            sqlite3_exec(s_db, "BEGIN", NULL, NULL, NULL);

            while (fgets(line, sizeof(line), file)) {
                char* tab = strchr(line, '\t');
                size_t n;

                if (!tab)
                    continue;

                *tab = 0;
                n = strlen(line);
                while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                    line[--n] = 0;

                if (line[0])
                    shellStoreBookmarkAdd(line, tab + 1);
            }

            fclose(file);
            sqlite3_exec(s_db, "COMMIT", NULL, NULL, NULL);
        }
    }

    /* session.txt: one URL per line. */
    if (tableEmpty("SELECT COUNT(*) FROM session")) {
        legacyPath(profileDir, "session.txt", path, sizeof(path));
        file = fopen(path, "rb");

        if (file) {
            int count = 0;

            sqlite3_exec(s_db, "BEGIN", NULL, NULL, NULL);

            while (fgets(line, sizeof(line), file)) {
                size_t n = strlen(line);

                while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
                    line[--n] = 0;
                if (!n)
                    continue;

                {
                    sqlite3_stmt* st = NULL;

                    if (sqlite3_prepare_v2(
                            s_db, "INSERT INTO session(url, pos) VALUES(?, ?)", -1,
                            &st, NULL) == SQLITE_OK) {
                        sqlite3_bind_text(st, 1, line, -1, SQLITE_TRANSIENT);
                        sqlite3_bind_int(st, 2, count++);
                        sqlite3_step(st);
                        sqlite3_finalize(st);
                    }
                }
            }

            fclose(file);
            sqlite3_exec(s_db, "COMMIT", NULL, NULL, NULL);
        }
    }

    if (imported > 0)
        agbLog(AGB_LOG_SHELL, "store: imported %d legacy history entries (pid=%lu)",
               imported, (unsigned long)GetCurrentProcessId());
}

int shellStoreOpen(const char* profileDir)
{
    sqlite3_stmt* st = NULL;

    if (s_db)
        return 0;

    if (!profileDir || !profileDir[0])
        return -1;

    /* The profile directory may not exist yet: dataDirInit() only decides the
     * path, the engine creates its own files lazily. */
    SHCreateDirectoryExA(NULL, profileDir, NULL);

    _snprintf(s_dbPath, sizeof(s_dbPath), "%s\\shell.db", profileDir);
    s_dbPath[sizeof(s_dbPath) - 1] = 0;

    if (sqlite3_open(s_dbPath, &s_db) != SQLITE_OK) {
        storeLog("cannot open:", s_db ? sqlite3_errmsg(s_db) : s_dbPath);
        if (s_db) {
            sqlite3_close(s_db);
            s_db = NULL;
        }
        return -1;
    }

    /* WAL keeps a crash from leaving a half-written database. */
    execSql("PRAGMA journal_mode=WAL");
    execSql("PRAGMA synchronous=NORMAL");

    execSql("CREATE TABLE IF NOT EXISTS history("
            " id INTEGER PRIMARY KEY,"
            " url TEXT UNIQUE NOT NULL,"
            " title TEXT NOT NULL DEFAULT '',"
            " at INTEGER NOT NULL DEFAULT 0)");
    execSql("CREATE INDEX IF NOT EXISTS history_at ON history(at)");
    execSql("CREATE TABLE IF NOT EXISTS bookmarks("
            " url TEXT PRIMARY KEY,"
            " title TEXT NOT NULL DEFAULT '',"
            " at INTEGER NOT NULL DEFAULT 0)");
    execSql("CREATE TABLE IF NOT EXISTS session("
            " id INTEGER PRIMARY KEY,"
            " url TEXT NOT NULL,"
            " pos INTEGER NOT NULL DEFAULT 0)");
    execSql("CREATE TABLE IF NOT EXISTS downloads("
            " id INTEGER PRIMARY KEY,"
            " engine_id INTEGER NOT NULL DEFAULT 0,"
            " url TEXT NOT NULL DEFAULT '',"
            " path TEXT NOT NULL DEFAULT '',"
            " state INTEGER NOT NULL DEFAULT 0,"
            " received INTEGER NOT NULL DEFAULT 0,"
            " total INTEGER NOT NULL DEFAULT 0,"
            " err INTEGER NOT NULL DEFAULT 0,"
            " at INTEGER NOT NULL DEFAULT 0)");

    importLegacy(profileDir);

    if (sqlite3_prepare_v2(s_db, "SELECT COUNT(*) FROM history", -1, &st, NULL) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        agbLog(AGB_LOG_SHELL, "store: %s history=%d (pid=%lu)", s_dbPath,
               sqlite3_column_int(st, 0), (unsigned long)GetCurrentProcessId());
    if (st)
        sqlite3_finalize(st);

    return 0;
}

void shellStoreClose(void)
{
    if (!s_db)
        return;

    sqlite3_close(s_db);
    s_db = NULL;
}

/* --- history ------------------------------------------------------------- */

int shellStoreHistoryAdd(const char* url, const char* title)
{
    sqlite3_stmt* st = NULL;
    int ok = 0;

    if (!s_db || !url || !url[0])
        return 0;

    if (sqlite3_prepare_v2(
            s_db,
            "INSERT OR REPLACE INTO history(url, title, at) VALUES(?, ?, ?)",
            -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_text(st, 1, url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, title ? title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, (sqlite3_int64)time(NULL));
    ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);

    return ok;
}

int shellStoreHistoryCount(void)
{
    sqlite3_stmt* st = NULL;
    int count = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db, "SELECT COUNT(*) FROM history", -1, &st, NULL) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        count = sqlite3_column_int(st, 0);

    if (st)
        sqlite3_finalize(st);

    return count;
}

int shellStoreHistoryAt(int index, char* url, int urlCap, char* title, int titleCap)
{
    sqlite3_stmt* st = NULL;
    int ok = 0;

    if (!s_db || index < 0)
        return 0;

    /* Oldest first, like the array the shell has always kept. */
    if (sqlite3_prepare_v2(s_db,
                           "SELECT url, title FROM history ORDER BY at ASC, id ASC"
                           " LIMIT 1 OFFSET ?",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, index);

    if (sqlite3_step(st) == SQLITE_ROW) {
        const char* u = (const char*)sqlite3_column_text(st, 0);
        const char* t = (const char*)sqlite3_column_text(st, 1);

        if (url && urlCap > 0) {
            _snprintf(url, (size_t)urlCap, "%s", u ? u : "");
            url[urlCap - 1] = 0;
        }
        if (title && titleCap > 0) {
            _snprintf(title, (size_t)titleCap, "%s", t ? t : "");
            title[titleCap - 1] = 0;
        }
        ok = 1;
    }

    sqlite3_finalize(st);
    return ok;
}

int shellStoreHistoryClear(void)
{
    return execSql("DELETE FROM history");
}

/* JSON-escapes `text` into out (cap bytes, no NUL assumption). */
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

int shellStoreHistoryQuery(const char* q, int limit, char* out, int cap)
{
    sqlite3_stmt* st = NULL;
    int used = 0;
    int rows = 0;
    char like[SHELL_STORE_URL_CHARS + 8];

    if (!s_db || !out || cap < 8)
        return 0;

    if (limit <= 0 || limit > 500)
        limit = 100;

    if (q && q[0]) {
        _snprintf(like, sizeof(like), "%%%s%%", q);
        like[sizeof(like) - 1] = 0;
        if (sqlite3_prepare_v2(s_db,
                               "SELECT url, title, at FROM history"
                               " WHERE url LIKE ?1 OR title LIKE ?1"
                               " ORDER BY at DESC, id DESC LIMIT ?2",
                               -1, &st, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_text(st, 1, like, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, limit);
    } else {
        if (sqlite3_prepare_v2(s_db,
                               "SELECT url, title, at FROM history"
                               " ORDER BY at DESC, id DESC LIMIT ?1",
                               -1, &st, NULL) != SQLITE_OK)
            return 0;
        sqlite3_bind_int(st, 1, limit);
    }

    out[used++] = '[';

    while (sqlite3_step(st) == SQLITE_ROW && used < cap - 200) {
        const char* url = (const char*)sqlite3_column_text(st, 0);
        const char* title = (const char*)sqlite3_column_text(st, 1);
        sqlite3_int64 at = sqlite3_column_int64(st, 2);

        if (rows)
            out[used++] = ',';

        used += _snprintf(out + used, (size_t)(cap - used),
                          "{\"url\":\"");
        used = jsonEscape(url, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used), "\",\"title\":\"");
        used = jsonEscape(title, out, cap, used);
        used += _snprintf(out + used, (size_t)(cap - used), "\",\"at\":%lld}",
                          (long long)at);
        ++rows;
    }

    sqlite3_finalize(st);

    out[used++] = ']';
    out[used] = 0;

    return used;
}

/* --- bookmarks ----------------------------------------------------------- */

int shellStoreBookmarkAdd(const char* url, const char* title)
{
    sqlite3_stmt* st = NULL;
    int added = 0;

    if (!s_db || !url || !url[0])
        return 0;

    if (sqlite3_prepare_v2(
            s_db, "INSERT OR IGNORE INTO bookmarks(url, title, at) VALUES(?, ?, ?)",
            -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_text(st, 1, url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, title ? title : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, (sqlite3_int64)time(NULL));

    if (sqlite3_step(st) == SQLITE_DONE)
        added = sqlite3_changes(s_db) > 0;

    sqlite3_finalize(st);
    return added;
}

int shellStoreBookmarkRemove(const char* url)
{
    sqlite3_stmt* st = NULL;
    int removed = 0;

    if (!s_db || !url || !url[0])
        return 0;

    if (sqlite3_prepare_v2(s_db, "DELETE FROM bookmarks WHERE url = ?", -1, &st,
                           NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_text(st, 1, url, -1, SQLITE_TRANSIENT);

    if (sqlite3_step(st) == SQLITE_DONE)
        removed = sqlite3_changes(s_db) > 0;

    sqlite3_finalize(st);
    return removed;
}

int shellStoreBookmarkCount(void)
{
    sqlite3_stmt* st = NULL;
    int count = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db, "SELECT COUNT(*) FROM bookmarks", -1, &st, NULL) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        count = sqlite3_column_int(st, 0);

    if (st)
        sqlite3_finalize(st);

    return count;
}

int shellStoreBookmarkAt(int index, char* url, int urlCap, char* title, int titleCap)
{
    sqlite3_stmt* st = NULL;
    int ok = 0;

    if (!s_db || index < 0)
        return 0;

    /* Newest first: the app menu lists the most recent bookmark at the top. */
    if (sqlite3_prepare_v2(s_db,
                           "SELECT url, title FROM bookmarks ORDER BY at DESC, rowid DESC"
                           " LIMIT 1 OFFSET ?",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, index);

    if (sqlite3_step(st) == SQLITE_ROW) {
        const char* u = (const char*)sqlite3_column_text(st, 0);
        const char* t = (const char*)sqlite3_column_text(st, 1);

        if (url && urlCap > 0) {
            _snprintf(url, (size_t)urlCap, "%s", u ? u : "");
            url[urlCap - 1] = 0;
        }
        if (title && titleCap > 0) {
            _snprintf(title, (size_t)titleCap, "%s", t ? t : "");
            title[titleCap - 1] = 0;
        }
        ok = 1;
    }

    sqlite3_finalize(st);
    return ok;
}

int shellStoreBookmarksReplace(const char* const* urls, const char* const* titles,
                               int count)
{
    int i;

    if (!s_db)
        return -1;

    sqlite3_exec(s_db, "BEGIN", NULL, NULL, NULL);
    execSql("DELETE FROM bookmarks");

    for (i = 0; i < count; ++i) {
        if (urls[i] && urls[i][0])
            shellStoreBookmarkAdd(urls[i], titles ? titles[i] : "");
    }

    sqlite3_exec(s_db, "COMMIT", NULL, NULL, NULL);
    return 0;
}

/* --- downloads ----------------------------------------------------------- */

int shellStoreDownloadAdd(int engineId, const char* url, const char* path,
                          int state, long long received, long long total, int err)
{
    sqlite3_stmt* st = NULL;
    int id = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db,
                           "INSERT INTO downloads(engine_id, url, path, state,"
                           " received, total, err, at) VALUES(?, ?, ?, ?, ?, ?, ?, ?)",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, engineId);
    sqlite3_bind_text(st, 2, url ? url : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, path ? path : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 4, state);
    sqlite3_bind_int64(st, 5, (sqlite3_int64)received);
    sqlite3_bind_int64(st, 6, (sqlite3_int64)total);
    sqlite3_bind_int(st, 7, err);
    sqlite3_bind_int64(st, 8, (sqlite3_int64)time(NULL));

    if (sqlite3_step(st) == SQLITE_DONE)
        id = (int)sqlite3_last_insert_rowid(s_db);

    sqlite3_finalize(st);

    if (id > 0)
        shellStoreDownloadTrim(200);

    return id;
}

int shellStoreDownloadUpdate(int id, int state, long long received,
                             long long total, int err)
{
    sqlite3_stmt* st = NULL;
    int changed = 0;

    if (!s_db || id <= 0)
        return 0;

    if (sqlite3_prepare_v2(s_db,
                           "UPDATE downloads SET state = ?, received = ?, total = ?,"
                           " err = ? WHERE id = ?",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, state);
    sqlite3_bind_int64(st, 2, (sqlite3_int64)received);
    sqlite3_bind_int64(st, 3, (sqlite3_int64)total);
    sqlite3_bind_int(st, 4, err);
    sqlite3_bind_int(st, 5, id);

    if (sqlite3_step(st) == SQLITE_DONE)
        changed = sqlite3_changes(s_db) > 0;

    sqlite3_finalize(st);
    return changed;
}

int shellStoreDownloadCount(void)
{
    sqlite3_stmt* st = NULL;
    int count = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db, "SELECT COUNT(*) FROM downloads", -1, &st, NULL) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        count = sqlite3_column_int(st, 0);

    if (st)
        sqlite3_finalize(st);

    return count;
}

int shellStoreDownloadAt(int index, int* id, int* engineId, int* state,
                         char* url, int urlCap, char* path, int pathCap,
                         long long* received, long long* total, int* err)
{
    sqlite3_stmt* st = NULL;
    int ok = 0;

    if (!s_db || index < 0)
        return 0;

    /* Newest first: the list shows the most recent job at the top. */
    if (sqlite3_prepare_v2(s_db,
                           "SELECT id, engine_id, url, path, state, received, total, err"
                           " FROM downloads ORDER BY id DESC LIMIT 1 OFFSET ?",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, index);

    if (sqlite3_step(st) == SQLITE_ROW) {
        const char* u = (const char*)sqlite3_column_text(st, 2);
        const char* p = (const char*)sqlite3_column_text(st, 3);

        if (id)
            *id = sqlite3_column_int(st, 0);
        if (engineId)
            *engineId = sqlite3_column_int(st, 1);
        if (url && urlCap > 0) {
            _snprintf(url, (size_t)urlCap, "%s", u ? u : "");
            url[urlCap - 1] = 0;
        }
        if (path && pathCap > 0) {
            _snprintf(path, (size_t)pathCap, "%s", p ? p : "");
            path[pathCap - 1] = 0;
        }
        if (state)
            *state = sqlite3_column_int(st, 4);
        if (received)
            *received = (long long)sqlite3_column_int64(st, 5);
        if (total)
            *total = (long long)sqlite3_column_int64(st, 6);
        if (err)
            *err = sqlite3_column_int(st, 7);
        ok = 1;
    }

    sqlite3_finalize(st);
    return ok;
}

int shellStoreDownloadMarkInterrupted(int state)
{
    sqlite3_stmt* st = NULL;
    int changed = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db,
                           "UPDATE downloads SET state = ? WHERE state = 0", -1,
                           &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, state);

    if (sqlite3_step(st) == SQLITE_DONE)
        changed = sqlite3_changes(s_db);

    sqlite3_finalize(st);
    return changed;
}

int shellStoreDownloadTrim(int keep)
{
    sqlite3_stmt* st = NULL;
    int deleted = 0;

    if (!s_db || keep <= 0)
        return 0;

    if (sqlite3_prepare_v2(s_db,
                           "DELETE FROM downloads WHERE id <"
                           " (SELECT id FROM downloads ORDER BY id DESC LIMIT 1 OFFSET ?)",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, keep - 1);

    if (sqlite3_step(st) == SQLITE_DONE)
        deleted = sqlite3_changes(s_db);

    sqlite3_finalize(st);
    return deleted;
}

/* --- session ------------------------------------------------------------- */

int shellStoreSessionReplace(const char* const* urls, int count)
{
    int i;

    if (!s_db)
        return -1;

    sqlite3_exec(s_db, "BEGIN", NULL, NULL, NULL);
    execSql("DELETE FROM session");

    for (i = 0; i < count; ++i) {
        sqlite3_stmt* st = NULL;

        if (!urls[i] || !urls[i][0])
            continue;

        if (sqlite3_prepare_v2(s_db,
                               "INSERT INTO session(url, pos) VALUES(?, ?)", -1,
                               &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, urls[i], -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(st, 2, i);
            sqlite3_step(st);
            sqlite3_finalize(st);
        }
    }

    sqlite3_exec(s_db, "COMMIT", NULL, NULL, NULL);
    return 0;
}

int shellStoreSessionCount(void)
{
    sqlite3_stmt* st = NULL;
    int count = 0;

    if (!s_db)
        return 0;

    if (sqlite3_prepare_v2(s_db, "SELECT COUNT(*) FROM session", -1, &st, NULL) ==
            SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        count = sqlite3_column_int(st, 0);

    if (st)
        sqlite3_finalize(st);

    return count;
}

int shellStoreSessionAt(int index, char* url, int urlCap)
{
    sqlite3_stmt* st = NULL;
    int ok = 0;

    if (!s_db || index < 0)
        return 0;

    if (sqlite3_prepare_v2(s_db,
                           "SELECT url FROM session ORDER BY pos ASC, id ASC"
                           " LIMIT 1 OFFSET ?",
                           -1, &st, NULL) != SQLITE_OK)
        return 0;

    sqlite3_bind_int(st, 1, index);

    if (sqlite3_step(st) == SQLITE_ROW) {
        const char* u = (const char*)sqlite3_column_text(st, 0);

        if (url && urlCap > 0) {
            _snprintf(url, (size_t)urlCap, "%s", u ? u : "");
            url[urlCap - 1] = 0;
        }
        ok = 1;
    }

    sqlite3_finalize(st);
    return ok;
}
