# Takes dil/sql/dil_sql_qry.cpp and dil_sql_qry_async.cpp off
# SQLite's C API, onto dil::sql's own Database/Statement members, so the .qry
# runtime runs on either engine. Each replacement must match exactly once.
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]


def patch(rel, pairs):
    p = root / rel
    s = p.read_text(encoding="utf-8")
    for old, new in pairs:
        n = s.count(old)
        if n != 1:
            sys.exit(f"{rel}: expected one match, found {n}:\n{old}")
        s = s.replace(old, new)
    p.write_text(s, encoding="utf-8", newline="\n")
    print("patched", rel)


patch("dil/sql/dil_sql_qry.cpp", [
    ('#include "sqlite3.h"\n', ''),
    ('''static void fail_from_sqlite(Outcome& o, const Clock& c, sqlite3* h, const std::string& text)
{
    const int code = h ? (sqlite3_extended_errcode(h) & 0xFF) : SQLITE_MISUSE;
    Failure   why  = Failure::Sql;
    if (code == SQLITE_BUSY || code == SQLITE_LOCKED)
        why = Failure::Busy;
    else if (code == SQLITE_CONSTRAINT)
        why = Failure::Constraint;''',
     '''// `sqlite_code` is SQLite's primary code for the failure (dil::sql::code), as
// the Statement or the Database that failed says it.
static void fail_from_sqlite(Outcome& o, const Clock& c, int sqlite_code, const std::string& text)
{
    const int code = sqlite_code ? sqlite_code : ::dil::sql::code::error;
    Failure   why  = Failure::Sql;
    if (code == ::dil::sql::code::busy || code == ::dil::sql::code::locked)
        why = Failure::Busy;
    else if (code == ::dil::sql::code::constraint)
        why = Failure::Constraint;'''),
    ('''    sqlite3* h = db.native();

    // 0 before: a rowid afterwards means this statement inserted a row, and
    // never a stale one from a statement before it.
    sqlite3_set_last_insert_rowid(h, 0);
    total_before_ = sqlite3_total_changes(h);''',
     '''    // 0 before: a rowid afterwards means this statement inserted a row, and
    // never a stale one from a statement before it.
    db.forget_last_insert_rowid();
    total_before_ = db.total_changes();'''),
    ('fail_from_sqlite(o, c, h, failed.error());', 'fail_from_sqlite(o, c, failed.error_code(), failed.error());'),
    ('fail_from_sqlite(o, c, h, own_.error());', 'fail_from_sqlite(o, c, own_.error_code(), own_.error());'),
    ('fail_from_sqlite(o, c, h, st_->error());', 'fail_from_sqlite(o, c, st_->error_code(), st_->error());'),
    ('''    sqlite3* h = db_.native();
    if (ok_)
    {
        if (st_->failed())
            fail_from_sqlite(o_, clk_, h, st_->error());''',
     '''    if (ok_)
    {
        if (st_->failed())
            fail_from_sqlite(o_, clk_, st_->error_code(), st_->error());'''),
    ('''            o_.changes    = sqlite3_total_changes(h) != total_before_ ? sqlite3_changes(h) : 0;
            o_.last_rowid = sqlite3_last_insert_rowid(h);''',
     '''            o_.changes    = db_.total_changes() != total_before_ ? db_.changes() : 0;
            o_.last_rowid = db_.last_insert_rowid();'''),
    ('fail_from_sqlite(o, c, db.native(), db.error());', 'fail_from_sqlite(o, c, db.error_code(), db.error());'),
    ('fail_from_sqlite(o_, clk_, db_.native(), db_.error());', 'fail_from_sqlite(o_, clk_, db_.error_code(), db_.error());'),
    ('''        sqlite3_stmt* st = nullptr;
        const int     rc = sqlite3_prepare_v2(db.native(), sql.c_str(), -1, &st, nullptr);
        if (st)
            sqlite3_finalize(st);
        if (rc != SQLITE_OK && strstr(sqlite3_errmsg(db.native()), "no such function"))''',
     '''        const Statement st = db.prepare(sql);
        if (!st.ok() && strstr(st.error().c_str(), "no such function"))'''),
    ('''        sqlite3_stmt*     st  = nullptr;
        const int         rc  = sqlite3_prepare_v2(db.native(), sql.c_str(), -1, &st, nullptr);
        if (st)
            sqlite3_finalize(st);
        if (rc != SQLITE_OK)''',
     '''        const Statement   st  = db.prepare(sql);
        if (!st.ok())'''),
    ('''    Statement st = db.prepare("INSERT INTO " + quote(d.versions_table) +
                              "(id, version) VALUES (1, ?1) "
                              "ON CONFLICT(id) DO UPDATE SET version = excluded.version");''',
     '''    // The table is DIL's own: one row, nothing referring to it, no trigger --
    // so REPLACE is the same as an upsert, and SQLite 3.22 (Android 9's, which an
    // app on the phone's own engine meets) has no upsert.
    Statement st = db.prepare("INSERT OR REPLACE INTO " + quote(d.versions_table) +
                              "(id, version) VALUES (1, ?1)");'''),
])

patch("dil/sql/dil_sql_qry_async.cpp", [
    ('#include "sqlite3.h"\n', ''),
    ('    sqlite3*                              running_db = nullptr;',
     '    Database*                             running_db = nullptr;'),
    ('w->running_db = ready ? conn.native() : nullptr;', 'w->running_db = ready ? &conn : nullptr;'),
    ('            sqlite3_interrupt(w->running_db);', '            w->running_db->interrupt();'),
])
