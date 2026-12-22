// Dil::sql's own promises, the same on either engine.
//
// Every test here is written so that the bundled amalgamation (desktop,
// tests\qry-sqlite-system\sqlsys-conformance-dtest.ps1) and Android's own SQLite
// through JNI (dil_sql_system.cpp, the device app in tests\qry-sqlite-system\devtest)
// must give the same answer: a check that only one of them can pass is a
// difference between the two backends, which is what this is here to find.
// What the engines are allowed to differ in -- the version, Android's
// auto_vacuum default -- is not asked.
//
// Files go into $SQLSYS_DIR (the device app points it at its files dir).
#include "dil/sql/dil_sql.h"
#include "dil/test/dil_test.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

namespace sq = dil::sql;

namespace {

std::string dir()
{
    const char* d = getenv("SQLSYS_DIR");
    return d && *d ? std::string(d) : std::string(".");
}

std::string fresh(const char* name)
{
    const std::string p = dir() + "/" + name;
    remove(p.c_str());
    remove((p + "-wal").c_str());
    remove((p + "-shm").c_str());
    remove((p + "-journal").c_str());
    return p;
}

void set_env(const char* name, const char* value)
{
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

int64_t scalar(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    if (!st.ok() || !st.step())
        return -999;
    return st.int64(0);
}

std::string text_of(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    if (!st.ok() || !st.step())
        return "<none>";
    return st.string(0);
}

bool open_file(sq::Database& db, const char* name)
{
    return db.open(fresh(name).c_str());
}

} // namespace

DIL_TEST(SqlSys, opens_a_file_with_the_options_it_was_given)
{
    sq::Database db;
    VERIFY2(open_file(db, "sqlsys_open.db"), db.error());
    COMPARE(text_of(db, "PRAGMA journal_mode"), "wal");
    COMPARE(scalar(db, "PRAGMA synchronous"), (int64_t)1);
    COMPARE(scalar(db, "PRAGMA foreign_keys"), (int64_t)1);
    COMPARE(scalar(db, "PRAGMA busy_timeout"), (int64_t)5000);
    // Android would write its own table into the file without NO_LOCALIZED_COLLATORS.
    VERIFY(db.exec("CREATE TABLE t(a)"));
    COMPARE(scalar(db, "SELECT count(*) FROM sqlite_master WHERE name = 'android_metadata'"), (int64_t)0);
    EXPECT(strlen(sq::version()) >= 5);
}

// A Database is one connection, on a file in WAL mode too: what one statement
// leaves on the connection -- a temp table, a PRAGMA, the counters -- the next
// one sees. (Android 13+ would hand a WAL file's reads to other connections.)
DIL_TEST(SqlSys, a_file_in_wal_mode_is_still_one_connection)
{
    sq::Database db;
    VERIFY(open_file(db, "sqlsys_one.db"));
    COMPARE(text_of(db, "PRAGMA journal_mode"), "wal");
    VERIFY(db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, a); CREATE TEMP TABLE scratch(x)"));
    VERIFY(db.exec("INSERT INTO scratch VALUES (1), (2)"));
    COMPARE(scalar(db, "SELECT count(*) FROM scratch"), (int64_t)2);
    VERIFY(db.exec("PRAGMA foreign_keys=OFF"));
    COMPARE(scalar(db, "PRAGMA foreign_keys"), (int64_t)0);
    VERIFY(db.exec("PRAGMA foreign_keys=ON"));
    VERIFY(db.exec("INSERT INTO t(a) VALUES (1), (2), (3)"));
    COMPARE(db.changes(), 3);
    COMPARE(db.last_insert_rowid(), (int64_t)3);
    sq::Statement up = db.prepare("UPDATE t SET a = a + 1 WHERE id = ?1");
    VERIFY(up.bind_int(1, 2) && up.exec());
    COMPARE(db.changes(), 1);
    COMPARE(scalar(db, "SELECT changes()"), (int64_t)1);
}

DIL_TEST(SqlSys, a_file_that_cannot_be_opened_says_so)
{
    sq::Database db;
    EXPECT(!db.open((dir() + "/no/such/dir/x.db").c_str()));
    COMPARE(db.error_code(), sq::code::cantopen);
    EXPECT(!db.error().empty());
}

DIL_TEST(SqlSys, read_only_refuses_a_write)
{
    const std::string p = fresh("sqlsys_ro.db");
    {
        sq::Database w;
        VERIFY(w.open(p.c_str()));
        VERIFY(w.exec("CREATE TABLE t(a); INSERT INTO t VALUES (1)"));
    }
    sq::Database db;
    sq::Options o;
    o.read_only = true;
    VERIFY2(db.open(p.c_str(), o), db.error());
    COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)1);
    EXPECT(!db.exec("INSERT INTO t VALUES (2)"));
    COMPARE(db.error_code(), sq::code::readonly);
}

DIL_TEST(SqlSys, exec_runs_every_statement_in_the_text)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY2(db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, s TEXT);"
                    "CREATE TABLE log(id INTEGER);"
                    "-- a comment; with a semicolon\n"
                    "CREATE TRIGGER tr AFTER INSERT ON t BEGIN "
                    "  INSERT INTO log VALUES (new.id); "
                    "  UPDATE t SET s = s || '!' WHERE id = new.id; "
                    "END;"
                    "INSERT INTO t(s) VALUES ('a;b');"
                    "/* and; another */ INSERT INTO t(s) VALUES ('c');"),
            db.error());
    COMPARE(scalar(db, "SELECT count(*) FROM log"), (int64_t)2);
    COMPARE(text_of(db, "SELECT s FROM t WHERE id = 1"), "a;b!");
    // A failure part way stops there, and says which.
    EXPECT(!db.exec("INSERT INTO t(s) VALUES ('d'); INSERT INTO nope VALUES (1); INSERT INTO t(s) VALUES ('e')"));
    EXPECT(db.error().find("no such table") != std::string::npos);
    COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)3);
}

// Review 2026-11-02i: the system engine's statement scanner ended a trigger at
// a CASE's "END;" (the validation idiom below), and took a table named
// `trigger` for CREATE TRIGGER, swallowing the rest of the text.
DIL_TEST(SqlSys, exec_keeps_a_trigger_whole_past_a_case_end)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY2(db.exec("CREATE TABLE t(a INTEGER, b TEXT);"
                    "CREATE TEMP TRIGGER guard BEFORE INSERT ON t BEGIN "
                    "  SELECT CASE WHEN new.a < 0 THEN RAISE(ABORT, 'negative') END; "
                    "  SELECT CASE new.a WHEN 13 THEN RAISE(ABORT, 'unlucky') ELSE 0 END; "
                    "END;"
                    "INSERT INTO t VALUES (1, 'x');"),
            db.error());
    COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)1);
    EXPECT(!db.exec("INSERT INTO t VALUES (-1, 'y')"));
    EXPECT(db.error().find("negative") != std::string::npos);
    EXPECT(!db.exec("INSERT INTO t VALUES (13, 'z')"));
    EXPECT(db.error().find("unlucky") != std::string::npos);

    VERIFY2(db.exec("CREATE TABLE trigger(x); INSERT INTO trigger VALUES (7); INSERT INTO trigger VALUES (8);"),
            db.error());
    COMPARE(scalar(db, "SELECT sum(x) FROM trigger"), (int64_t)15);
}

DIL_TEST(SqlSys, prepare_says_what_is_wrong)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    sq::Statement bad = db.prepare("SELEC 1");
    EXPECT(!bad.ok());
    EXPECT(bad.error().find("syntax error") != std::string::npos);
    COMPARE(bad.error_code(), sq::code::error);
    COMPARE(db.error_code(), sq::code::error);

    sq::Statement missing = db.prepare("SELECT * FROM missing");
    EXPECT(!missing.ok());
    EXPECT(missing.error().find("no such table") != std::string::npos);

    sq::Statement empty = db.prepare("  -- nothing\n");
    EXPECT(!empty.ok());
    COMPARE(empty.error_code(), sq::code::misuse);
    EXPECT(!empty.step());
}

DIL_TEST(SqlSys, parameters_are_numbered_as_sqlite_numbers_them)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    sq::Statement st = db.prepare("SELECT ?, ?5, :a, @b, :a, ?");
    VERIFY2(st.ok(), st.error());
    COMPARE(st.parameter_count(), 8);
    COMPARE(st.index_of(":a"), 6);
    COMPARE(st.index_of("@b"), 7);
    COMPARE(st.index_of(":zz"), 0);
    VERIFY(st.bind_int(1, 10));
    VERIFY(st.bind_int(5, 50));
    VERIFY(st.bind_text(":a", "A"));
    VERIFY(st.bind_real("@b", 2.5));
    VERIFY(st.bind_int(8, 80));
    EXPECT(!st.bind_int(9, 1));
    COMPARE(st.error_code(), sq::code::range);
    VERIFY(st.step());
    COMPARE(st.int64(0), (int64_t)10);
    COMPARE(st.int64(1), (int64_t)50);
    COMPARE(st.string(2), "A");
    COMPARE(st.real(3), 2.5);
    COMPARE(st.string(4), "A");
    COMPARE(st.int64(5), (int64_t)80);
}

DIL_TEST(SqlSys, values_come_back_as_they_went_in)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE v(k INTEGER PRIMARY KEY, x)"));
    sq::Statement put = db.prepare("INSERT INTO v(k, x) VALUES (?1, ?2)");
    const int64_t big = 9223372036854775807LL, small = -9223372036854775807LL - 1;
    const char    nul_text[] = { 'a', '\0', 'b' };
    const unsigned char bytes[] = { 0, 1, 255, 0 };
    const char* emoji = "h\xC3\xA9llo \xF0\x9F\x98\x80";   // "héllo 😀"
    VERIFY(put.bind_int(1, 1) && put.bind_int(2, big) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 2) && put.bind_int(2, small) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 3) && put.bind_real(2, 1.0) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 4) && put.bind_text(2, emoji) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 5) && put.bind_text(2, std::string_view(nul_text, 3)) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 6) && put.bind_blob(2, bytes, sizeof bytes) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 7) && put.bind_blob(2, nullptr, 0) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 8) && put.bind_null(2) && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 9) && put.bind_text(2, "") && put.exec() && put.reset());
    VERIFY(put.bind_int(1, 10) && put.bind_text(2, "12abc") && put.exec() && put.reset());

    sq::Statement get = db.prepare("SELECT x, typeof(x) FROM v ORDER BY k");
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Integer);
    COMPARE(get.int64(0), big);
    VERIFY(get.step());
    COMPARE(get.int64(0), small);
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Real);
    COMPARE(get.real(0), 1.0);
    COMPARE(get.string(0), "1.0");          // as SQLite writes a real as text
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Text);
    COMPARE(get.string(0), emoji);
    VERIFY(get.step());
    COMPARE(get.text(0).size(), (size_t)3);
    COMPARE(get.string(0), std::string(nul_text, 3));
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Blob);
    COMPARE(get.blob(0).size(), sizeof bytes);
    EXPECT(memcmp(get.blob(0).data(), bytes, sizeof bytes) == 0);
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Blob);   // a zero-length blob, not NULL
    COMPARE(get.blob(0).size(), (size_t)0);
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Null);
    EXPECT(get.is_null(0));
    VERIFY(get.step());
    COMPARE(get.type(0), sq::Type::Text);
    COMPARE(get.string(0), "");
    VERIFY(get.step());
    COMPARE(get.int64(0), (int64_t)12);     // text read as a number: its leading digits
    COMPARE(get.string(1), "text");
    EXPECT(!get.step());
    EXPECT(!get.failed());

    COMPARE(text_of(db, "SELECT 42"), "42");
    COMPARE(text_of(db, "SELECT 2.5"), "2.5");
}

DIL_TEST(SqlSys, columns_are_known_before_the_first_step)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    sq::Statement st = db.prepare("SELECT 1 AS one, 'x' AS two");
    COMPARE(st.column_count(), 2);
    COMPARE(std::string(st.column_name(0)), "one");
    COMPARE(std::string(st.column_name(1)), "two");
    VERIFY(st.step());
    COMPARE(st.column_count(), 2);
    sq::Statement w = db.prepare("CREATE TABLE z(a)");
    COMPARE(w.column_count(), 0);
}

DIL_TEST(SqlSys, stepping_on_after_the_end_starts_over)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE t(a); INSERT INTO t VALUES (1), (2), (3)"));
    sq::Statement st = db.prepare("SELECT a FROM t ORDER BY a");
    VERIFY(st.step() && st.step() && st.step());
    COMPARE(st.int64(0), (int64_t)3);
    EXPECT(!st.step());
    EXPECT(!st.failed());
    VERIFY(st.step());
    COMPARE(st.int64(0), (int64_t)1);
    VERIFY(st.step());
    VERIFY(st.reset());
    VERIFY(st.step());
    COMPARE(st.int64(0), (int64_t)1);
}

DIL_TEST(SqlSys, a_long_result_comes_through_whole)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE t(i INTEGER, s TEXT)"));
    VERIFY(db.exec("WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c WHERE x < 20000) "
                   "INSERT INTO t SELECT x, printf('row %08d and some padding to make it longer', x) FROM c"));
    sq::Statement st = db.prepare("SELECT i, s FROM t ORDER BY i");
    int64_t n = 0, sum = 0;
    bool    in_order = true;
    while (st.step())
    {
        ++n;
        sum += st.int64(0);
        in_order = in_order && st.int64(0) == n;
        if (n == 12345)
            COMPARE(st.string(1), "row 00012345 and some padding to make it longer");
    }
    EXPECT(!st.failed());
    COMPARE(n, (int64_t)20000);
    COMPARE(sum, (int64_t)20000 * 20001 / 2);
    EXPECT(in_order);
}

DIL_TEST(SqlSys, a_row_bigger_than_any_buffer_comes_through)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE b(k INTEGER, v BLOB)"));
    // 1.5 MB: more than the transfer buffer; 3 MB: more than a 2 MB cursor window.
    VERIFY(db.exec("INSERT INTO b VALUES (1, randomblob(1536 * 1024)), (2, zeroblob(3 * 1024 * 1024)), "
                   "(3, x'01020304')"));
    sq::Statement st = db.prepare("SELECT k, v FROM b ORDER BY k");
    VERIFY2(st.step(), st.error());
    COMPARE(st.blob(1).size(), (size_t)1536 * 1024);
    VERIFY2(st.step(), st.error());
    COMPARE(st.blob(1).size(), (size_t)3 * 1024 * 1024);
    VERIFY2(st.step(), st.error());
    COMPARE(st.blob(1).size(), (size_t)4);
    EXPECT(!st.step());
    EXPECT(!st.failed());
    // ...and the connection reads on after it.
    COMPARE(scalar(db, "SELECT count(*) FROM b"), (int64_t)3);
}

DIL_TEST(SqlSys, two_statements_read_side_by_side)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE a(x); CREATE TABLE b(y);"
                   "WITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 5000) "
                   "INSERT INTO a SELECT n FROM c;"
                   "WITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 5000) "
                   "INSERT INTO b SELECT n * 10 FROM c"));
    sq::Statement s1 = db.prepare("SELECT x FROM a ORDER BY x");
    sq::Statement s2 = db.prepare("SELECT y FROM b ORDER BY y");
    int64_t n = 0;
    bool    ok = true;
    while (s1.step() && s2.step())
    {
        ++n;
        ok = ok && s1.int64(0) == n && s2.int64(0) == n * 10;
    }
    EXPECT(ok);
    COMPARE(n, (int64_t)5000);
}

DIL_TEST(SqlSys, changes_rowid_and_totals_are_the_connections)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, a)"));
    const int64_t t0 = db.total_changes();
    VERIFY(db.exec("INSERT INTO t(a) VALUES (1)"));
    COMPARE(db.changes(), 1);
    COMPARE(db.last_insert_rowid(), (int64_t)1);
    VERIFY(db.exec("INSERT INTO t(a) VALUES (2), (3), (4)"));
    COMPARE(db.changes(), 3);
    COMPARE(db.last_insert_rowid(), (int64_t)4);
    VERIFY(db.exec("UPDATE t SET a = a + 1 WHERE id > 1"));
    COMPARE(db.changes(), 3);
    COMPARE(db.last_insert_rowid(), (int64_t)4);   // an UPDATE leaves it
    VERIFY(db.exec("CREATE TABLE u(b)"));
    COMPARE(db.changes(), 3);                      // so does DDL
    COMPARE(db.total_changes() - t0, (int64_t)7);

    db.forget_last_insert_rowid();
    COMPARE(db.last_insert_rowid(), (int64_t)0);
    VERIFY(db.exec("INSERT INTO t(a) SELECT 1 WHERE 0"));   // inserts nothing
    COMPARE(db.last_insert_rowid(), (int64_t)0);
    VERIFY(db.exec("INSERT INTO t(a) VALUES (9)"));
    COMPARE(db.last_insert_rowid(), (int64_t)5);

    sq::Statement st = db.prepare("INSERT INTO t(a) VALUES (?)");
    VERIFY(st.bind_int(1, 10) && st.exec());
    COMPARE(db.last_insert_rowid(), (int64_t)6);
    COMPARE(db.changes(), 1);
}

DIL_TEST(SqlSys, transactions_nest_and_roll_back_inner_ones)
{
    sq::Database db;
    VERIFY(open_file(db, "sqlsys_tx.db"));
    VERIFY(db.exec("CREATE TABLE t(a)"));
    EXPECT(!db.in_transaction());
    VERIFY(db.begin());
    EXPECT(db.in_transaction());
    VERIFY(db.exec("INSERT INTO t VALUES (1)"));
    VERIFY(db.begin());
    VERIFY(db.exec("INSERT INTO t VALUES (2)"));
    VERIFY(db.rollback());
    EXPECT(db.in_transaction());
    VERIFY(db.exec("INSERT INTO t VALUES (3)"));
    VERIFY(db.commit());
    EXPECT(!db.in_transaction());
    COMPARE(scalar(db, "SELECT group_concat(a) FROM t"), (int64_t)1);   // "1,3" read as a number
    COMPARE(text_of(db, "SELECT group_concat(a) FROM t"), "1,3");
    {
        sq::Transaction t(db);
        VERIFY(t.ok());
        VERIFY(db.exec("INSERT INTO t VALUES (4)"));
    }   // never committed
    COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)2);
    {
        sq::Transaction t(db);
        VERIFY(db.exec("INSERT INTO t VALUES (5)"));
        VERIFY(t.commit());
    }
    COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)3);
    VERIFY(db.begin());
    VERIFY(db.set_user_version(7));
    VERIFY(db.commit());
    COMPARE(db.user_version(), (int64_t)7);
}

DIL_TEST(SqlSys, a_broken_constraint_is_code_19)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    VERIFY(db.exec("CREATE TABLE p(id INTEGER PRIMARY KEY, name TEXT UNIQUE);"
                   "CREATE TABLE c(pid INTEGER REFERENCES p(id));"
                   "INSERT INTO p VALUES (1, 'a')"));
    sq::Statement dup = db.prepare("INSERT INTO p VALUES (2, 'a')");
    EXPECT(!dup.step());
    EXPECT(dup.failed());
    COMPARE(dup.error_code(), sq::code::constraint);
    EXPECT(dup.error().find("UNIQUE constraint failed") != std::string::npos);
    EXPECT(!db.exec("INSERT INTO c VALUES (99)"));             // foreign keys are on
    COMPARE(db.error_code(), sq::code::constraint);
    EXPECT(db.exec("INSERT INTO c VALUES (1)"));
}

DIL_TEST(SqlSys, a_statement_outlives_its_database)
{
    sq::Statement st;
    {
        sq::Database db;
        VERIFY(db.open(":memory:"));
        VERIFY(db.exec("CREATE TABLE t(a); INSERT INTO t VALUES (5)"));
        st = db.prepare("SELECT a FROM t");
        VERIFY(st.ok());
    }
    VERIFY(st.step());
    COMPARE(st.int64(0), (int64_t)5);
}

DIL_TEST(SqlSys, backup_copies_the_whole_database)
{
    sq::Database db;
    VERIFY(open_file(db, "sqlsys_backup_src.db"));
    VERIFY(db.exec("CREATE TABLE t(a); "
                   "WITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 1000) "
                   "INSERT INTO t SELECT n FROM c"));
    for (int pass = 0; pass < 2; ++pass)
    {
        // The second pass takes the copy-the-file way an engine older than 3.27
        // (Android 9 and 10) has to; the bundled engine has one way only.
        set_env("DIL_SQL_BACKUP_COPY", pass ? "1" : "0");
        const std::string dest = fresh(pass ? "sqlsys_backup_copy.db" : "sqlsys_backup.db");
        VERIFY2(db.backup_to(dest.c_str()), db.error());
        sq::Database b;
        VERIFY2(b.open(dest.c_str()), b.error());
        COMPARE(scalar(b, "SELECT count(*) FROM t"), (int64_t)1000);
        COMPARE(scalar(b, "SELECT sum(a) FROM t"), (int64_t)500500);
    }
    set_env("DIL_SQL_BACKUP_COPY", "0");
}

// A backup the source's lock keeps out is a failure, and leaves no file: the
// bundled engine's sqlite3_backup_finish() does not repeat a step's SQLITE_BUSY,
// so a step that copied nothing came back as a backup that worked.
DIL_TEST(SqlSys, backup_refused_by_a_lock_fails_and_leaves_no_file)
{
    sq::Options o;
    o.busy_timeout_ms = 50;
    o.wal             = false;   // a rollback journal: an exclusive lock keeps readers out
    sq::Database db;
    VERIFY(db.open(fresh("sqlsys_backup_busy.db").c_str(), o));
    VERIFY(db.exec("CREATE TABLE t(a); INSERT INTO t VALUES (1), (2), (3)"));
    sq::Database other;
    VERIFY(other.open((dir() + "/sqlsys_backup_busy.db").c_str(), o));
    VERIFY2(other.exec("BEGIN EXCLUSIVE; INSERT INTO t VALUES (4)"), other.error());
    const std::string dest = fresh("sqlsys_backup_busy_copy.db");
    VERIFY(!db.backup_to(dest.c_str()));
    VERIFY2(db.error_code() == sq::code::busy || db.error_code() == sq::code::locked, db.error());
    FILE* f = fopen(dest.c_str(), "rb");
    if (f)
        fclose(f);
    VERIFY(!f);
    VERIFY(other.exec("COMMIT"));
}

// Review 2026-11-04 (sixth pass): the destination is deleted before the copy,
// so a backup to the database's own path (or its -wal) deleted the database.
DIL_TEST(SqlSys, a_backup_onto_its_own_file_is_refused_and_the_database_kept)
{
    const std::string path = fresh("sqlsys_backup_self.db");
    {
        sq::Database db;
        VERIFY(db.open(path.c_str()));
        VERIFY(db.exec("CREATE TABLE t(a); INSERT INTO t VALUES (1), (2), (3)"));
        VERIFY(!db.backup_to(path.c_str()));
        COMPARE(db.error_code(), sq::code::misuse);
        VERIFY(!db.backup_to((path + "-wal").c_str()));
        COMPARE(scalar(db, "SELECT count(*) FROM t"), (int64_t)3);
    }
    sq::Database again;
    VERIFY2(again.open(path.c_str()), again.error());
    COMPARE(scalar(again, "SELECT count(*) FROM t"), (int64_t)3);
}

DIL_TEST(SqlSys, a_running_read_can_be_interrupted_from_another_thread)
{
    sq::Database db;
    VERIFY(db.open(":memory:"));
    sq::Statement st = db.prepare("WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c "
                                  "WHERE x < 1000000000) SELECT count(*) FROM c");
    VERIFY(st.ok());
    std::atomic<bool> stop{ false };
    std::thread       t([&] {
        for (int i = 0; i < 50 && !stop.load(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (i >= 2)
                db.interrupt();
        }
    });
    const bool row = st.step();
    stop = true;
    t.join();
    EXPECT(!row);
    EXPECT(st.failed());
    COMPARE(st.error_code(), sq::code::interrupt);
    // ...and the connection works on.
    sq::Statement after = db.prepare("SELECT 1");
    VERIFY2(after.ok(), after.error());
    VERIFY2(after.step(), after.error());
    COMPARE(after.int64(0), (int64_t)1);
}

// Paths are UTF-8, as SQLite takes them: files_dir() under a non-ASCII Windows
// user name is one. is_sqlite_file() (and backup_to()'s clean-up) used the ANSI
// fopen()/remove(), which read the bytes in the code page and named some other
// file -- a database SQLite had just made "was not one" (review 2026-11-04d).
DIL_TEST(SqlSys, a_utf8_path_is_the_file_sqlite_opened)
{
    const std::string src = fresh("sqlsys_caf\xc3\xa9-\xe2\x82\xac.db");
    {
        sq::Database db;
        VERIFY2(db.open(src.c_str()), db.error());
        VERIFY(db.exec("CREATE TABLE IF NOT EXISTS t(a); INSERT INTO t VALUES (1)"));
        VERIFY(sq::is_sqlite_file(src.c_str()));
        const std::string dest = fresh("sqlsys_caf\xc3\xa9-copy.db");
        VERIFY2(db.backup_to(dest.c_str()), db.error());
        VERIFY(sq::is_sqlite_file(dest.c_str()));
    }
}
