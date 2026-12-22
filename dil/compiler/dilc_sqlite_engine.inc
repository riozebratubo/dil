/* The body of dilc_sqlite_bundled.c and dilc_sqlite_322.c: one DilcSqlite table
 * filled from whichever SQLite the including file has just compiled in (by its
 * own names, or by the renamed ones). DILC_SQLITE_TABLE is the table's name.
 *
 * The casts: SQLite declares sqlite3_int64 as __int64 or long long and its
 * callbacks with its own typedefs; the table's types are the same thing spelled
 * without sqlite3.h. */

const struct DilcSqlite DILC_SQLITE_TABLE = {
    SQLITE_VERSION,
    SQLITE_VERSION_NUMBER,
    sqlite3_open,
    sqlite3_open_v2,
    sqlite3_close,
    sqlite3_errmsg,
    (int (*)(struct sqlite3*, const char*, int (*)(void*, int, char**, char**), void*, char**))sqlite3_exec,
    sqlite3_free,
    sqlite3_prepare_v2,
    sqlite3_step,
    sqlite3_finalize,
    sqlite3_bind_parameter_count,
    sqlite3_sql,
    sqlite3_column_count,
    sqlite3_column_name,
    sqlite3_column_table_name,
    sqlite3_column_origin_name,
    sqlite3_column_type,
    sqlite3_column_int,
    (long long (*)(struct sqlite3_stmt*, int))sqlite3_column_int64,
    sqlite3_column_text,
    (int (*)(struct sqlite3*, const char*, int, int, void*,
             void (*)(struct sqlite3_context*, int, struct sqlite3_value**),
             void (*)(struct sqlite3_context*, int, struct sqlite3_value**),
             void (*)(struct sqlite3_context*)))sqlite3_create_function,
    (int (*)(struct sqlite3*, const char*, int, void*,
             int (*)(void*, int, const void*, int, const void*)))sqlite3_create_collation,
    sqlite3_result_null,
    sqlite3_table_column_metadata,
};
