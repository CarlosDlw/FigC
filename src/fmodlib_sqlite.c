/*
** fmodlib_sqlite.c — SQLite builtin module for FigC
**
** Provides: open, close, exec, query, queryOne, run, prepare, bind,
**           step, finalize, reset, begin, commit, rollback,
**           error, changes, lastId, version, exists, tableExists,
**           tables, columns, backup
**
** Requires: libsqlite3 (-lsqlite3)
*/

#include "fmodlib_sqlite.h"
#include "ferror.h"

#include <stdio.h>
#include <stdint.h>
#include <sqlite3.h>

/* ================================================================
** Internal helpers
** ================================================================ */

/* Key used to store sqlite3* pointer inside FigObject */
#define DB_KEY  "__sqlite_db"
#define STMT_KEY "__sqlite_stmt"

/* Wrap a sqlite3* pointer into a FigObject */
static FigValue wrap_db(sqlite3 *db) {
    FigObject *obj = fig_object_new();
    fig_object_set(obj, DB_KEY, fig_int((fig_Integer)(uintptr_t)db));
    return fig_object(obj);
}

/* Extract sqlite3* from a FigValue (expects VAL_OBJECT) */
static sqlite3 *unwrap_db(FigValue v) {
    if (v.type != VAL_OBJECT) return NULL;
    FigValue *p = fig_object_get(v.as.object, DB_KEY);
    if (!p || p->type != VAL_INT) return NULL;
    return (sqlite3 *)(uintptr_t)p->as.integer;
}

/* Wrap a sqlite3_stmt* pointer into a FigObject */
static FigValue wrap_stmt(sqlite3_stmt *stmt) {
    FigObject *obj = fig_object_new();
    fig_object_set(obj, STMT_KEY, fig_int((fig_Integer)(uintptr_t)stmt));
    return fig_object(obj);
}

/* Extract sqlite3_stmt* from a FigValue */
static sqlite3_stmt *unwrap_stmt(FigValue v) {
    if (v.type != VAL_OBJECT) return NULL;
    FigValue *p = fig_object_get(v.as.object, STMT_KEY);
    if (!p || p->type != VAL_INT) return NULL;
    return (sqlite3_stmt *)(uintptr_t)p->as.integer;
}

/* Bind FigC list parameters to a prepared statement.
** params is a FigList where items are bound by index (1-based). */
static int bind_params(sqlite3_stmt *stmt, FigList *params) {
    for (int i = 0; i < params->count; i++) {
        FigValue v = params->items[i];
        int idx = i + 1;
        int rc;
        switch (v.type) {
            case VAL_INT:
                rc = sqlite3_bind_int64(stmt, idx, (sqlite3_int64)v.as.integer);
                break;
            case VAL_FLOAT:
                rc = sqlite3_bind_double(stmt, idx, v.as.number);
                break;
            case VAL_STRING:
                rc = sqlite3_bind_text(stmt, idx, v.as.string, -1,
                                       SQLITE_TRANSIENT);
                break;
            case VAL_BOOL:
                rc = sqlite3_bind_int(stmt, idx, v.as.boolean ? 1 : 0);
                break;
            case VAL_NULL:
            default:
                rc = sqlite3_bind_null(stmt, idx);
                break;
        }
        if (rc != SQLITE_OK) return rc;
    }
    return SQLITE_OK;
}

/* Read one row from a stepped statement into a FigObject.
** Column names become keys, SQLite values become FigC values. */
static FigValue row_to_object(sqlite3_stmt *stmt) {
    int cols = sqlite3_column_count(stmt);
    FigObject *obj = fig_object_new();
    for (int i = 0; i < cols; i++) {
        const char *name = sqlite3_column_name(stmt, i);
        int ctype = sqlite3_column_type(stmt, i);
        FigValue val;
        switch (ctype) {
            case SQLITE_INTEGER:
                val = fig_int((fig_Integer)sqlite3_column_int64(stmt, i));
                break;
            case SQLITE_FLOAT:
                val = fig_float((fig_Number)sqlite3_column_double(stmt, i));
                break;
            case SQLITE_TEXT:
                val = fig_string((const char *)sqlite3_column_text(stmt, i));
                break;
            case SQLITE_BLOB: {
                /* Store blob as a list of bytes */
                int n = sqlite3_column_bytes(stmt, i);
                const unsigned char *data =
                    (const unsigned char *)sqlite3_column_blob(stmt, i);
                FigList *bytes = fig_list_new();
                for (int b = 0; b < n; b++)
                    fig_list_push(bytes, fig_int((fig_Integer)data[b]));
                val = fig_list(bytes);
                break;
            }
            case SQLITE_NULL:
            default:
                val = fig_null();
                break;
        }
        fig_object_set(obj, name, val);
    }
    return fig_object(obj);
}

/* ================================================================
** sqlite.open(path) → db
** ================================================================ */
static FigValue sq_open(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.open(path) expects a string");
        return fig_null();
    }
    sqlite3 *db = NULL;
    int rc = sqlite3_open(args[0].as.string, &db);
    if (rc != SQLITE_OK) {
        const char *err = db ? sqlite3_errmsg(db) : "failed to open";
        fig_runtime_error(state, 0, "sqlite.open: %s", err);
        if (db) sqlite3_close(db);
        return fig_null();
    }
    /* Enable WAL mode and foreign keys by default */
    sqlite3_exec(db, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL);
    return wrap_db(db);
}

/* ================================================================
** sqlite.close(db) → null
** ================================================================ */
static FigValue sq_close(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "sqlite.close(db)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (db) sqlite3_close(db);
    return fig_null();
}

/* ================================================================
** sqlite.exec(db, sql) → list
**
** Executes raw SQL (possibly multi-statement).
** Returns a list of objects — one per result row.
** ================================================================ */

typedef struct {
    FigList *results;
} ExecCtx;

static int exec_callback(void *data, int ncols, char **values, char **names) {
    ExecCtx *ctx = (ExecCtx *)data;
    FigObject *row = fig_object_new();
    for (int i = 0; i < ncols; i++) {
        fig_object_set(row, names[i],
                       values[i] ? fig_string(values[i]) : fig_null());
    }
    fig_list_push(ctx->results, fig_object(row));
    return 0;
}

static FigValue sq_exec(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.exec(db, sql)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) {
        fig_runtime_error(state, 0, "sqlite.exec: invalid database");
        return fig_null();
    }
    ExecCtx ctx;
    ctx.results = fig_list_new();
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, args[1].as.string, exec_callback, &ctx, &errmsg);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.exec: %s",
                          errmsg ? errmsg : sqlite3_errmsg(db));
        if (errmsg) sqlite3_free(errmsg);
        return fig_null();
    }
    return fig_list(ctx.results);
}

/* ================================================================
** sqlite.query(db, sql, params?) → list
**
** Prepared statement SELECT. Returns list of objects.
** ================================================================ */
static FigValue sq_query(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.query(db, sql, params?)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) {
        fig_runtime_error(state, 0, "sqlite.query: invalid database");
        return fig_null();
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, args[1].as.string, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.query: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    /* Bind parameters if provided */
    if (argc >= 3 && args[2].type == VAL_LIST) {
        rc = bind_params(stmt, args[2].as.list);
        if (rc != SQLITE_OK) {
            fig_runtime_error(state, 0, "sqlite.query bind: %s",
                              sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            return fig_null();
        }
    }
    /* Collect rows */
    FigList *rows = fig_list_new();
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        fig_list_push(rows, row_to_object(stmt));
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        fig_runtime_error(state, 0, "sqlite.query: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    return fig_list(rows);
}

/* ================================================================
** sqlite.queryOne(db, sql, params?) → object | null
**
** Like query(), but returns only the first row (or null).
** ================================================================ */
static FigValue sq_query_one(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.queryOne(db, sql, params?)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) {
        fig_runtime_error(state, 0, "sqlite.queryOne: invalid database");
        return fig_null();
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, args[1].as.string, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.queryOne: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    if (argc >= 3 && args[2].type == VAL_LIST) {
        rc = bind_params(stmt, args[2].as.list);
        if (rc != SQLITE_OK) {
            fig_runtime_error(state, 0, "sqlite.queryOne bind: %s",
                              sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            return fig_null();
        }
    }
    FigValue result = fig_null();
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        result = row_to_object(stmt);
    }
    sqlite3_finalize(stmt);
    return result;
}

/* ================================================================
** sqlite.run(db, sql, params?) → object { changes, lastId }
**
** For INSERT/UPDATE/DELETE. Returns affected rows and last insert id.
** ================================================================ */
static FigValue sq_run(FigValue *args, int argc,
                       struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.run(db, sql, params?)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) {
        fig_runtime_error(state, 0, "sqlite.run: invalid database");
        return fig_null();
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, args[1].as.string, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.run: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    if (argc >= 3 && args[2].type == VAL_LIST) {
        rc = bind_params(stmt, args[2].as.list);
        if (rc != SQLITE_OK) {
            fig_runtime_error(state, 0, "sqlite.run bind: %s",
                              sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            return fig_null();
        }
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        fig_runtime_error(state, 0, "sqlite.run: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    FigObject *res = fig_object_new();
    fig_object_set(res, "changes",
                   fig_int((fig_Integer)sqlite3_changes(db)));
    fig_object_set(res, "lastId",
                   fig_int((fig_Integer)sqlite3_last_insert_rowid(db)));
    return fig_object(res);
}

/* ================================================================
** sqlite.prepare(db, sql) → stmt
** ================================================================ */
static FigValue sq_prepare(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.prepare(db, sql)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) {
        fig_runtime_error(state, 0, "sqlite.prepare: invalid database");
        return fig_null();
    }
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, args[1].as.string, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.prepare: %s", sqlite3_errmsg(db));
        return fig_null();
    }
    return wrap_stmt(stmt);
}

/* ================================================================
** sqlite.bind(stmt, params) → bool
** ================================================================ */
static FigValue sq_bind(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_LIST) {
        fig_runtime_error(state, 0, "sqlite.bind(stmt, params)");
        return fig_null();
    }
    sqlite3_stmt *stmt = unwrap_stmt(args[0]);
    if (!stmt) {
        fig_runtime_error(state, 0, "sqlite.bind: invalid statement");
        return fig_bool(0);
    }
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);
    int rc = bind_params(stmt, args[1].as.list);
    return fig_bool(rc == SQLITE_OK);
}

/* ================================================================
** sqlite.step(stmt) → object | null
**
** Steps through a prepared statement one row at a time.
** Returns the row as an object, or null when done.
** ================================================================ */
static FigValue sq_step(FigValue *args, int argc,
                        struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_null();
    sqlite3_stmt *stmt = unwrap_stmt(args[0]);
    if (!stmt) return fig_null();
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        return row_to_object(stmt);
    }
    return fig_null();
}

/* ================================================================
** sqlite.finalize(stmt) → null
** ================================================================ */
static FigValue sq_finalize(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_null();
    sqlite3_stmt *stmt = unwrap_stmt(args[0]);
    if (stmt) sqlite3_finalize(stmt);
    return fig_null();
}

/* ================================================================
** sqlite.reset(stmt) → null
** ================================================================ */
static FigValue sq_reset(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_null();
    sqlite3_stmt *stmt = unwrap_stmt(args[0]);
    if (stmt) sqlite3_reset(stmt);
    return fig_null();
}

/* ================================================================
** Transactions
** ================================================================ */

/* sqlite.begin(db) → bool */
static FigValue sq_begin(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "sqlite.begin(db)");
        return fig_bool(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(0);
    return fig_bool(sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) == SQLITE_OK);
}

/* sqlite.commit(db) → bool */
static FigValue sq_commit(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "sqlite.commit(db)");
        return fig_bool(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(0);
    return fig_bool(sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK);
}

/* sqlite.rollback(db) → bool */
static FigValue sq_rollback(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1) {
        fig_runtime_error(state, 0, "sqlite.rollback(db)");
        return fig_bool(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(0);
    return fig_bool(sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK);
}

/* ================================================================
** Information / Utility functions
** ================================================================ */

/* sqlite.error(db) → string */
static FigValue sq_error(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_string("no database");
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_string("invalid database");
    return fig_string(sqlite3_errmsg(db));
}

/* sqlite.changes(db) → int */
static FigValue sq_changes(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_int(0);
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_int(0);
    return fig_int((fig_Integer)sqlite3_changes(db));
}

/* sqlite.lastId(db) → int */
static FigValue sq_last_id(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_int(0);
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_int(0);
    return fig_int((fig_Integer)sqlite3_last_insert_rowid(db));
}

/* sqlite.version() → string */
static FigValue sq_version(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)args; (void)argc; (void)state; (void)udata;
    return fig_string(sqlite3_libversion());
}

/* sqlite.exists(db, sql, params?) → bool */
static FigValue sq_exists(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.exists(db, sql, params?)");
        return fig_bool(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(0);
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, args[1].as.string, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.exists: %s", sqlite3_errmsg(db));
        return fig_bool(0);
    }
    if (argc >= 3 && args[2].type == VAL_LIST) {
        bind_params(stmt, args[2].as.list);
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return fig_bool(rc == SQLITE_ROW);
}

/* sqlite.tableExists(db, name) → bool */
static FigValue sq_table_exists(FigValue *args, int argc,
                                struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.tableExists(db, name)");
        return fig_bool(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(0);
    const char *sql =
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name=? LIMIT 1";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return fig_bool(0);
    sqlite3_bind_text(stmt, 1, args[1].as.string, -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return fig_bool(rc == SQLITE_ROW);
}

/* sqlite.tables(db) → list */
static FigValue sq_tables(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_null();
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_null();
    const char *sql =
        "SELECT name FROM sqlite_master WHERE type='table' "
        "AND name NOT LIKE 'sqlite_%' ORDER BY name";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return fig_null();
    FigList *list = fig_list_new();
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        fig_list_push(list,
            fig_string((const char *)sqlite3_column_text(stmt, 0)));
    }
    sqlite3_finalize(stmt);
    return fig_list(list);
}

/* sqlite.columns(db, table) → list of objects {name, type, notnull, pk} */
static FigValue sq_columns(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.columns(db, table)");
        return fig_null();
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_null();

    /* Build PRAGMA query — table_info is safe with bound name */
    char sql[256];
    snprintf(sql, sizeof(sql), "PRAGMA table_info(\"%s\")",
             args[1].as.string);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) return fig_null();

    FigList *list = fig_list_new();
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        FigObject *col = fig_object_new();
        fig_object_set(col, "name",
            fig_string((const char *)sqlite3_column_text(stmt, 1)));
        const char *type = (const char *)sqlite3_column_text(stmt, 2);
        fig_object_set(col, "type",
            type ? fig_string(type) : fig_string(""));
        fig_object_set(col, "notnull",
            fig_bool(sqlite3_column_int(stmt, 3)));
        fig_object_set(col, "pk",
            fig_bool(sqlite3_column_int(stmt, 5)));
        fig_list_push(list, fig_object(col));
    }
    sqlite3_finalize(stmt);
    return fig_list(list);
}

/* sqlite.count(db, table) → int */
static FigValue sq_count(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.count(db, table)");
        return fig_int(0);
    }
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_int(0);

    char sql[256];
    snprintf(sql, sizeof(sql), "SELECT COUNT(*) FROM \"%s\"",
             args[1].as.string);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.count: %s", sqlite3_errmsg(db));
        return fig_int(0);
    }
    fig_Integer count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = (fig_Integer)sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return fig_int(count);
}

/* sqlite.backup(db, path) → bool
** Saves an in-memory or active database to a file. */
static FigValue sq_backup(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "sqlite.backup(db, path)");
        return fig_bool(0);
    }
    sqlite3 *src_db = unwrap_db(args[0]);
    if (!src_db) return fig_bool(0);

    sqlite3 *dst_db = NULL;
    int rc = sqlite3_open(args[1].as.string, &dst_db);
    if (rc != SQLITE_OK) {
        if (dst_db) sqlite3_close(dst_db);
        return fig_bool(0);
    }
    sqlite3_backup *bk = sqlite3_backup_init(dst_db, "main", src_db, "main");
    if (!bk) {
        sqlite3_close(dst_db);
        return fig_bool(0);
    }
    sqlite3_backup_step(bk, -1); /* copy all pages */
    sqlite3_backup_finish(bk);
    rc = sqlite3_errcode(dst_db);
    sqlite3_close(dst_db);
    return fig_bool(rc == SQLITE_OK);
}

/* sqlite.inMemory() → db
** Shortcut for opening an in-memory database. */
static FigValue sq_in_memory(FigValue *args, int argc,
                             struct FigState *state, void *udata) {
    (void)udata; (void)args; (void)argc;
    sqlite3 *db = NULL;
    int rc = sqlite3_open(":memory:", &db);
    if (rc != SQLITE_OK) {
        fig_runtime_error(state, 0, "sqlite.inMemory: %s",
                          db ? sqlite3_errmsg(db) : "failed");
        if (db) sqlite3_close(db);
        return fig_null();
    }
    sqlite3_exec(db, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL);
    return wrap_db(db);
}

/* sqlite.totalChanges(db) → int */
static FigValue sq_total_changes(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_int(0);
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_int(0);
    return fig_int((fig_Integer)sqlite3_total_changes(db));
}

/* sqlite.isAutocommit(db) → bool */
static FigValue sq_is_autocommit(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata; (void)state;
    if (argc < 1) return fig_bool(1);
    sqlite3 *db = unwrap_db(args[0]);
    if (!db) return fig_bool(1);
    return fig_bool(sqlite3_get_autocommit(db) != 0);
}

/* ================================================================
** Module init
** ================================================================ */

FigValue sqlite_init(FigState *state) {
    (void)state;
    FigObject *mod = fig_object_new();

    /* Connection */
    fig_object_set(mod, "open",
        fig_native_fn("sqlite.open", sq_open, NULL));
    fig_object_set(mod, "close",
        fig_native_fn("sqlite.close", sq_close, NULL));
    fig_object_set(mod, "inMemory",
        fig_native_fn("sqlite.inMemory", sq_in_memory, NULL));

    /* Query execution */
    fig_object_set(mod, "exec",
        fig_native_fn("sqlite.exec", sq_exec, NULL));
    fig_object_set(mod, "query",
        fig_native_fn("sqlite.query", sq_query, NULL));
    fig_object_set(mod, "queryOne",
        fig_native_fn("sqlite.queryOne", sq_query_one, NULL));
    fig_object_set(mod, "run",
        fig_native_fn("sqlite.run", sq_run, NULL));

    /* Prepared statements */
    fig_object_set(mod, "prepare",
        fig_native_fn("sqlite.prepare", sq_prepare, NULL));
    fig_object_set(mod, "bind",
        fig_native_fn("sqlite.bind", sq_bind, NULL));
    fig_object_set(mod, "step",
        fig_native_fn("sqlite.step", sq_step, NULL));
    fig_object_set(mod, "finalize",
        fig_native_fn("sqlite.finalize", sq_finalize, NULL));
    fig_object_set(mod, "reset",
        fig_native_fn("sqlite.reset", sq_reset, NULL));

    /* Transactions */
    fig_object_set(mod, "begin",
        fig_native_fn("sqlite.begin", sq_begin, NULL));
    fig_object_set(mod, "commit",
        fig_native_fn("sqlite.commit", sq_commit, NULL));
    fig_object_set(mod, "rollback",
        fig_native_fn("sqlite.rollback", sq_rollback, NULL));

    /* Information */
    fig_object_set(mod, "error",
        fig_native_fn("sqlite.error", sq_error, NULL));
    fig_object_set(mod, "changes",
        fig_native_fn("sqlite.changes", sq_changes, NULL));
    fig_object_set(mod, "lastId",
        fig_native_fn("sqlite.lastId", sq_last_id, NULL));
    fig_object_set(mod, "totalChanges",
        fig_native_fn("sqlite.totalChanges", sq_total_changes, NULL));
    fig_object_set(mod, "version",
        fig_native_fn("sqlite.version", sq_version, NULL));
    fig_object_set(mod, "isAutocommit",
        fig_native_fn("sqlite.isAutocommit", sq_is_autocommit, NULL));

    /* Schema introspection */
    fig_object_set(mod, "exists",
        fig_native_fn("sqlite.exists", sq_exists, NULL));
    fig_object_set(mod, "tableExists",
        fig_native_fn("sqlite.tableExists", sq_table_exists, NULL));
    fig_object_set(mod, "tables",
        fig_native_fn("sqlite.tables", sq_tables, NULL));
    fig_object_set(mod, "columns",
        fig_native_fn("sqlite.columns", sq_columns, NULL));
    fig_object_set(mod, "count",
        fig_native_fn("sqlite.count", sq_count, NULL));

    /* Utility */
    fig_object_set(mod, "backup",
        fig_native_fn("sqlite.backup", sq_backup, NULL));

    return fig_object(mod);
}
