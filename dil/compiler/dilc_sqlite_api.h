/* dilc's SQLites, behind one table of entry points.
 *
 * The .qry check prepares every query against a real SQLite. Which one depends
 * on where the app runs it: the amalgamation DIL bundles (3.51, today's
 * default), or -- for an app built `SQLITE system`, which runs on the phone's
 * own engine -- the oldest SQLite that engine can be, 3.22.0 (Android 9).
 * dilc links both. The 3.22 copy has every exported name renamed at compile
 * time (dilc_sqlite_322.c), so the two never meet at link time; each fills one
 * of these tables, and dil_qry_check.cpp calls through whichever --sqlite chose.
 *
 * Only the calls the check makes are here. The types are SQLite's own opaque
 * structs: a pointer from one engine is only ever handed back to the same one.
 * Plain C, as the two engine files are C. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct sqlite3;
struct sqlite3_stmt;
struct sqlite3_context;
struct sqlite3_value;

struct DilcSqlite
{
    const char* version;        /* "3.51.2" */
    int         version_number; /* 3051002 */

    int (*open)(const char* path, struct sqlite3** db);
    int (*open_v2)(const char* path, struct sqlite3** db, int flags, const char* vfs);
    int (*close)(struct sqlite3* db);
    const char* (*errmsg)(struct sqlite3* db);
    int (*exec)(struct sqlite3* db, const char* sql, int (*callback)(void*, int, char**, char**),
                void* arg, char** errmsg);
    void (*free)(void* p);

    int (*prepare_v2)(struct sqlite3* db, const char* sql, int bytes, struct sqlite3_stmt** stmt,
                      const char** tail);
    int (*step)(struct sqlite3_stmt* stmt);
    int (*finalize)(struct sqlite3_stmt* stmt);
    int (*bind_parameter_count)(struct sqlite3_stmt* stmt);
    /* The statement's text. Called through here like the rest: the bundled
     * engine's sqlite3_sql() on a 3.22 statement read another layout's Vdbe
     * (review 2026-11-04g). */
    const char* (*sql)(struct sqlite3_stmt* stmt);

    int (*column_count)(struct sqlite3_stmt* stmt);
    const char* (*column_name)(struct sqlite3_stmt* stmt, int column);
    const char* (*column_table_name)(struct sqlite3_stmt* stmt, int column);
    const char* (*column_origin_name)(struct sqlite3_stmt* stmt, int column);
    int (*column_type)(struct sqlite3_stmt* stmt, int column);
    int (*column_int)(struct sqlite3_stmt* stmt, int column);
    long long (*column_int64)(struct sqlite3_stmt* stmt, int column);
    const unsigned char* (*column_text)(struct sqlite3_stmt* stmt, int column);

    int (*create_function)(struct sqlite3* db, const char* name, int nargs, int encoding, void* app,
                           void (*func)(struct sqlite3_context*, int, struct sqlite3_value**),
                           void (*step)(struct sqlite3_context*, int, struct sqlite3_value**),
                           void (*final)(struct sqlite3_context*));
    int (*create_collation)(struct sqlite3* db, const char* name, int encoding, void* arg,
                            int (*compare)(void*, int, const void*, int, const void*));
    void (*result_null)(struct sqlite3_context* ctx);

    /* A column's declared collation, for the 3.22 upsert rewrite's faithfulness
     * check (dilc review 2026-10-18). Both engines build with
     * SQLITE_ENABLE_COLUMN_METADATA. */
    int (*table_column_metadata)(struct sqlite3* db, const char* dbname, const char* table,
                                 const char* column, const char** data_type, const char** coll_seq,
                                 int* not_null, int* primary_key, int* autoinc);
};

/* The bundled engine (dil/third_party/sqlite) and Android 9's (dil/third_party/sqlite-3.22.0). */
extern const struct DilcSqlite dilc_sqlite_bundled;
extern const struct DilcSqlite dilc_sqlite_android;

#ifdef __cplusplus
}
#endif
