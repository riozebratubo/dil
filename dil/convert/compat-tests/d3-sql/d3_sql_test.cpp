// Unit test for dil::sql.
//
//     an app's suite
//
// Built against the SQLite that dil::sql ships, configured the way it ships
// (dil/sql/sqlite_defines.txt). Beyond the API itself it runs the real thing:
// every migration and every statement the reference an app app contains (pulled out
// of its sources by extract_sql.py) has to prepare and run.

#include "dil/sql/dil_sql.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace dil::sql;

static int g_fail = 0;
static int g_checks = 0;

static void check(bool cond, const std::string& what)
{
    ++g_checks;
    if (!cond)
    {
        printf("FAIL: %s\n", what.c_str());
        ++g_fail;
    }
}

static void check_str(std::string_view got, std::string_view want, const std::string& what)
{
    ++g_checks;
    if (got != want)
    {
        printf("FAIL: %s\n   got  '%.*s'\n   want '%.*s'\n", what.c_str(), (int)got.size(), got.data(), (int)want.size(),
               want.data());
        ++g_fail;
    }
}

static double now_ms()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

static int64_t scalar(Database& db, const char* sql, int64_t fallback = -1)
{
    Statement st = db.prepare(sql);
    return st.ok() && st.step() ? st.int64(0) : fallback;
}

static std::string scalar_text(Database& db, const char* sql)
{
    Statement st = db.prepare(sql);
    return st.ok() && st.step() ? st.string(0) : std::string("<none>");
}

//-----------------------------------------------------------------------------

static void test_basics()
{
    check(strncmp(version(), "3.", 2) == 0, std::string("version: ") + version());

    Database db;
    check(!db.is_open(), "closed at first");
    check(db.open(":memory:"), "open :memory: -- " + db.error());
    check(db.is_open() && db.error().empty() && db.error_code() == 0, "open leaves no error");

    check(db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, i INTEGER, r REAL, s TEXT, b BLOB, n)"), "create: " + db.error());

    // every type in, every type out
    {
        Statement put = db.prepare("INSERT INTO t(i, r, s, b, n) VALUES(?1, ?2, ?3, ?4, ?5)");
        check(put.ok() && put.parameter_count() == 5, "insert prepares, five parameters");
        check(put.bind_int(1, INT64_MIN) && put.bind_real(2, 3.25) && put.bind_text(3, "olá, 世界 \xF0\x9F\x98\x80") &&
                  put.bind_blob(4, "\x00\x01\xFF\x00", 4) && put.bind_null(5),
              "binds");
        check(put.exec(), "insert runs -- " + put.error());
        check(db.changes() == 1 && db.last_insert_rowid() == 1, "changes and rowid");

        put.reset();
        put.bind_int(1, INT64_MAX);
        put.bind_real(2, -0.0);
        put.bind_text(3, "");
        put.bind_blob(4, nullptr, 0);
        put.bind_null(5);
        check(put.exec() && db.last_insert_rowid() == 2, "second row after reset (bindings are replaced)");

        put.reset();
        put.clear_bindings();
        check(put.exec() && db.last_insert_rowid() == 3, "third row: everything NULL after clear_bindings");
    }
    {
        Statement get = db.prepare("SELECT id, i, r, s, b, n FROM t ORDER BY id");
        check(get.ok() && get.column_count() == 6, "select: six columns");
        check_str(get.column_name(0), "id", "column name 0");
        check_str(get.column_name(5), "n", "column name 5");
        check_str(get.column_name(99), "", "column name out of range is empty");
        check(get.step(), "row 1");
        check(get.type(1) == Type::Integer && get.int64(1) == INT64_MIN, "int64 min");
        check(get.type(2) == Type::Real && get.real(2) == 3.25, "real");
        check(get.type(3) == Type::Text, "text type");
        check_str(get.text(3), "olá, 世界 \xF0\x9F\x98\x80", "utf-8 text round trip");
        check(get.type(4) == Type::Blob, "blob type");
        check(get.blob(4).size() == 4 && memcmp(get.blob(4).data(), "\x00\x01\xFF\x00", 4) == 0, "blob with zero bytes");
        check(get.type(5) == Type::Null && get.is_null(5), "null");
        check(get.int64(5) == 0 && get.text(5).empty() && get.real(5) == 0.0, "reads of NULL give zeros");
        check(get.step(), "row 2");
        check(get.int64(1) == INT64_MAX && get.int32(1) == -1 /* truncation, documented as a plain cast */, "int64 max");
        check(get.type(3) == Type::Text && get.text(3).empty() && !get.is_null(3), "empty text is not NULL");
        check(get.type(4) == Type::Blob && get.blob(4).empty(), "empty blob is not NULL");
        check(get.step(), "row 3");
        check(get.is_null(1) && get.is_null(3) && get.is_null(4), "unbound = NULL");
        check(!get.step() && !get.failed(), "done, without failing");
        check(get.step() && get.int64(0) == 1, "stepping on after done starts over, as in SQLite");
        check(get.reset(), "reset");
        while (get.step()) {}
        check(get.reset() && get.step() && get.int64(0) == 1, "reset starts over");
        // a value converted on read
        Statement conv = db.prepare("SELECT '42abc', 7, 2.5");
        check(conv.step() && conv.int64(0) == 42 && conv.text(1) == "7" && conv.int64(2) == 2, "SQLite's own conversions apply");
    }

    // named parameters
    {
        Statement st = db.prepare("SELECT :a + @b + $c, ?");
        check(st.ok() && st.parameter_count() == 4, "named + anonymous parameter count: " + std::to_string(st.parameter_count()));
        check(st.index_of(":a") == 1 && st.index_of("@b") == 2 && st.index_of("$c") == 3, "index_of");
        check(st.index_of(":nope") == 0 && st.index_of(nullptr) == 0, "index_of: absent");
        check(st.bind_int(":a", 1) && st.bind_int("@b", 20) && st.bind_int("$c", 300), "bind by name");
        check(st.step() && st.int64(0) == 321, "named result");
        st.reset();
        check(!st.bind_int(":nope", 1) && st.failed() && !st.error().empty(), "binding a name that is not there fails: " + st.error());
        check(!st.bind_int(99, 1), "binding an index out of range fails");
        check(st.bind_text(":a", "5") && st.bind_int("@b", 0) && st.bind_int("$c", 0), "rebinding after a failure works");
        check(st.step() && st.int64(0) == 5, "text bound to a numeric context: " + std::to_string(st.int64(0)));
    }

    // text views and binding text with embedded zero, and a big value
    {
        Statement st = db.prepare("SELECT length(?1), ?1");
        const std::string with_nul("ab\0cd", 5);
        st.bind_text(1, with_nul);
        check(st.step() && st.int64(0) == 2 /* SQL length() stops at NUL for text */ && st.text(1).size() == 5, "text with an embedded NUL keeps its bytes");
        std::string big(10 << 20, 'x');
        big[5 << 20] = 'Y';
        st.reset();
        st.bind_text(1, big);
        check(st.step() && st.text(1).size() == big.size() && st.text(1)[5 << 20] == 'Y', "10 MB of text");
        st.reset();
        std::string blob(10 << 20, '\0');
        blob[123] = 'Z';
        st.bind_blob(1, blob.data(), blob.size());
        check(st.step() && st.blob(1).size() == blob.size() && st.blob(1)[123] == 'Z', "10 MB blob");
    }

    // functions an app leans on
    check_str(scalar_text(db, "SELECT date(86400*365, 'unixepoch')"), "1971-01-01", "date()");
    check_str(scalar_text(db, "SELECT strftime('%Y-%m-%d %H:%M', 1700000000, 'unixepoch')"), "2023-11-14 22:13", "strftime()");
    check_str(scalar_text(db, "SELECT replace('a-b-c', '-', '+')"), "a+b+c", "replace()");
    check_str(scalar_text(db, "SELECT upper('abc') || lower('DEF') || substr('hello', 2, 3) || instr('hello','l')"), "ABCdefell3", "upper/lower/substr/instr");
    check_str(scalar_text(db, "SELECT printf('%05.1f|%d|%s', 3.14159, 42, 'x')"), "003.1|42|x", "printf()");
    check_str(scalar_text(db, "SELECT group_concat(v, ',') FROM (SELECT 'a' v UNION ALL SELECT 'b' UNION ALL SELECT 'c')"), "a,b,c", "group_concat()");
    check_str(scalar_text(db, "SELECT 'Ábc' = 'ábc' COLLATE NOCASE"), "0", "NOCASE is ASCII only, as in the SQLite");
    check(scalar(db, "SELECT 'ABC' LIKE 'abc'") == 1, "LIKE is case-insensitive for ASCII");
    check(scalar(db, "SELECT typeof(1.5) = 'real' AND typeof(x'00') = 'blob' AND typeof(NULL) = 'null'") == 1, "typeof");
    check(scalar(db, "WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM c WHERE x < 100) SELECT sum(x) FROM c") == 5050, "recursive CTE");
    check(scalar(db, "SELECT sum(v) OVER (ORDER BY v) FROM (SELECT 1 v UNION ALL SELECT 2 UNION ALL SELECT 3) ORDER BY 1 DESC LIMIT 1") == 6, "window function");
    check(scalar(db, "SELECT random() IS NOT NULL AND length(randomblob(8)) = 8") == 1, "random()");
    check(scalar(db, "SELECT abs(-5) + max(1, 9) + min(4, 2) + coalesce(NULL, 3) + nullif(1, 1) IS NULL") == 0 ||
              scalar(db, "SELECT abs(-5) + max(1, 9) + min(4, 2) + coalesce(NULL, 3)") == 19,
          "scalar functions");

    // upsert and RETURNING
    check(db.exec("CREATE TABLE kv(k TEXT PRIMARY KEY NOT NULL, v TEXT NOT NULL)"), "kv");
    {
        Statement up = db.prepare("INSERT INTO kv(k, v) VALUES(?, ?) ON CONFLICT(k) DO UPDATE SET v = excluded.v");
        check(up.ok(), "upsert prepares: " + up.error());
        for (const char* v : {"one", "two", "three"})
        {
            up.reset();
            up.bind_text(1, "key");
            up.bind_text(2, v);
            check(up.exec(), "upsert runs");
        }
        check(scalar(db, "SELECT count(*) FROM kv") == 1 && scalar_text(db, "SELECT v FROM kv") == "three", "upsert updated in place");
        Statement ret = db.prepare("INSERT INTO kv(k, v) VALUES('r', 'x') RETURNING rowid, k");
        check(ret.ok() && ret.step() && ret.text(1) == "r", "RETURNING");
        ret.exec();
    }
    check(db.exec("ALTER TABLE kv ADD COLUMN extra TEXT NOT NULL DEFAULT ''") && db.exec("ALTER TABLE kv DROP COLUMN extra"),
          "ALTER TABLE add and drop column: " + db.error());
    check(db.exec("CREATE VIEW kvv AS SELECT k FROM kv") && scalar(db, "SELECT count(*) FROM kvv") == 2, "view");
    check(db.exec("CREATE TABLE audit(n INTEGER); CREATE TRIGGER trg AFTER INSERT ON kv BEGIN INSERT INTO audit VALUES(1); END; "
                  "INSERT INTO kv VALUES('t','v')") &&
              scalar(db, "SELECT count(*) FROM audit") == 1,
          "trigger, and exec of several statements");
    check(db.exec("CREATE TABLE g(a INTEGER, b INTEGER GENERATED ALWAYS AS (a * 2) VIRTUAL); INSERT INTO g(a) VALUES(21)") &&
              scalar(db, "SELECT b FROM g") == 42,
          "generated column");
    check(scalar(db, "SELECT count(*) FROM pragma_table_info('kv')") == 2, "table-valued pragma function");
    check(scalar(db, "SELECT count(*) FROM sqlite_master WHERE type = 'table'") >= 4, "sqlite_master");
}

static void test_errors()
{
    Database db;
    check(!db.exec("SELECT 1"), "exec on a closed database fails");
    check(!db.error().empty() && db.error_code() != 0, "...and says so: " + db.error());
    Statement dead = db.prepare("SELECT 1");
    check(!dead.ok() && !dead.error().empty(), "prepare on a closed database is inert");
    check(!dead.step() && dead.failed() && !dead.exec() && !dead.reset(), "an inert statement fails everything");
    check(dead.column_count() == 0 && dead.int64(0) == 0 && dead.text(0).empty() && dead.type(0) == Type::Null && dead.parameter_count() == 0,
          "...and reads give zeros");
    check(!dead.bind_int(1, 1) && !dead.bind_text(1, "x") && !dead.bind_null(1) && !dead.bind_real(1, 1) && !dead.bind_blob(1, "x", 1),
          "...binds fail");
    check(db.last_insert_rowid() == 0 && db.changes() == 0 && !db.in_transaction() && db.user_version() == 0, "closed database reads");
    db.close();

    check(db.open(":memory:"), "open");
    Statement bad = db.prepare("SELEKT 1");
    check(!bad.ok() && bad.error().find("syntax") != std::string::npos, "syntax error: " + bad.error());
    check(db.error() == bad.error() && db.error_code() == 1, "the database has the error too, code " + std::to_string(db.error_code()));
    check(!db.prepare("SELECT * FROM nothing_here").ok() && db.error().find("no such table") != std::string::npos, "no such table: " + db.error());
    check(!db.prepare("SELECT nocol FROM (SELECT 1 AS c)").ok(), "no such column");
    check(!db.prepare("  -- only a comment\n").ok() && !db.prepare("").ok(), "an empty statement does not prepare");
    check(!db.exec("CREATE TABLE x(") && !db.error().empty(), "exec: syntax error: " + db.error());
    check(db.exec("SELECT 1") && db.error().empty() && db.error_code() == 0, "a success clears the error");

    check(db.exec("CREATE TABLE u(id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE, parent INTEGER REFERENCES u(id))"), "create");
    Statement ins = db.prepare("INSERT INTO u(id, name, parent) VALUES(?, ?, ?)");
    ins.bind_int(1, 1); ins.bind_text(2, "a"); ins.bind_null(3);
    check(ins.exec(), "first insert");
    ins.reset();
    ins.bind_int(1, 2); ins.bind_text(2, "a"); ins.bind_null(3);
    check(!ins.exec() && ins.failed() && ins.error().find("UNIQUE") != std::string::npos, "UNIQUE violation: " + ins.error());
    (void)ins.step();
    check(true, "step after a failure does not crash");
    ins.reset();
    check(!ins.failed() && ins.error().empty(), "reset clears the failure");
    ins.bind_int(1, 3); ins.bind_null(2); ins.bind_null(3);
    check(!ins.exec() && ins.error().find("NOT NULL") != std::string::npos, "NOT NULL violation: " + ins.error());
    ins.reset();
    ins.bind_int(1, 4); ins.bind_text(2, "d"); ins.bind_int(3, 999);
    check(!ins.exec() && ins.error().find("FOREIGN KEY") != std::string::npos, "foreign keys are on by default: " + ins.error());
    check(!db.exec("INSERT INTO u VALUES(5, 'a', NULL)") && db.error_code() == 19, "constraint code is 19: " + std::to_string(db.error_code()));

    // a statement that outlives its database
    {
        Database d2;
        d2.open(":memory:");
        d2.exec("CREATE TABLE q(a)");
        Statement s = d2.prepare("SELECT count(*) FROM q");
        d2.close();
        check(!d2.is_open(), "closed with a statement alive");
        s.step();
        check(true, "the statement can still be used (or fail) without crashing");
    }
}

static void test_transactions()
{
    Database db;
    check(db.open(":memory:"), "open");
    check(db.exec("CREATE TABLE t(a INTEGER)"), "create");
    auto count = [&] { return scalar(db, "SELECT count(*) FROM t"); };

    check(!db.in_transaction(), "not in a transaction");
    check(db.begin() && db.in_transaction(), "begin");
    db.exec("INSERT INTO t VALUES(1)");
    check(db.rollback() && !db.in_transaction() && count() == 0, "rollback");
    check(db.begin() && db.exec("INSERT INTO t VALUES(1)") && db.commit() && count() == 1 && !db.in_transaction(), "commit");

    // nesting is savepoints
    check(db.begin(), "outer");
    db.exec("INSERT INTO t VALUES(2)");
    check(db.begin() && db.exec("INSERT INTO t VALUES(3)"), "inner");
    check(db.rollback() && db.in_transaction() && count() == 2, "inner rollback keeps the outer");
    check(db.begin() && db.exec("INSERT INTO t VALUES(4)") && db.commit() && count() == 3, "inner commit");
    check(db.begin() && db.begin() && db.exec("INSERT INTO t VALUES(5)") && db.commit() && db.rollback() && count() == 3 && db.in_transaction(),
          "two deep: inner commit, middle rollback");
    check(db.commit() && !db.in_transaction() && count() == 3, "outer commit");

    // RAII
    {
        Transaction t(db);
        check(t.ok(), "Transaction begins");
        db.exec("INSERT INTO t VALUES(10)");
    }
    check(count() == 3 && !db.in_transaction(), "a Transaction that goes out of scope rolls back");
    {
        Transaction t(db);
        db.exec("INSERT INTO t VALUES(10)");
        check(t.commit() && !t.commit(), "Transaction commits once");
    }
    check(count() == 4, "...and stays committed");
    {
        Transaction outer(db);
        db.exec("INSERT INTO t VALUES(11)");
        {
            Transaction inner(db);
            db.exec("INSERT INTO t VALUES(12)");
        }
        check(count() == 5, "nested Transaction rolled back, outer's work kept");
        outer.commit();
    }
    check(count() == 5, "outer committed");

    // user_version travels with the transaction it is set in
    check(db.user_version() == 0, "user_version starts at 0");
    check(db.set_user_version(7) && db.user_version() == 7, "set_user_version");
    {
        Transaction t(db);
        db.set_user_version(8);
        db.exec("INSERT INTO t VALUES(99)");
    }
    check(db.user_version() == 7 && count() == 5, "user_version rolled back with the transaction");
    {
        Transaction t(db);
        db.set_user_version(8);
        t.commit();
    }
    check(db.user_version() == 8, "...and kept when committed");

    // a failed statement inside a transaction does not end it
    {
        Transaction t(db);
        check(!db.exec("INSERT INTO nothing VALUES(1)") && db.in_transaction(), "a failed statement leaves the transaction open");
        t.rollback();
    }

    // a migration in the app's own shape: statements + version, one transaction
    {
        Database m;
        m.open(":memory:");
        auto migrate = [&](int to, std::initializer_list<const char*> stmts) {
            Transaction t(m);
            if (!t.ok()) return false;
            for (const char* s : stmts)
                if (!m.exec(s)) return false;
            if (!m.set_user_version(to)) return false;
            return t.commit();
        };
        check(migrate(1, {"CREATE TABLE a(x)"}), "migration 1");
        check(!migrate(2, {"ALTER TABLE a ADD COLUMN y", "ALTER TABLE a ADD COLUMN y"}), "migration 2 fails half way");
        check(m.user_version() == 1 && scalar(m, "SELECT count(*) FROM pragma_table_info('a')") == 1, "...and leaves nothing behind");
        check(migrate(2, {"ALTER TABLE a ADD COLUMN y"}) && m.user_version() == 2, "migration 2 retried");
    }
}

static void test_moves()
{
    Database a;
    a.open(":memory:");
    a.exec("CREATE TABLE t(a)");
    Statement s = a.prepare("INSERT INTO t VALUES(?)");
    Database b(std::move(a));
    check(!a.is_open() && b.is_open(), "database moves");
    Statement s2(std::move(s));
    check(!s.ok() && s2.ok(), "statement moves");
    s2.bind_int(1, 5);
    check(s2.exec() && scalar(b, "SELECT a FROM t") == 5, "the moved statement works on the moved database");
    Database c;
    c = std::move(b);
    Statement s3;
    s3 = std::move(s2);
    s3.reset();
    check(c.is_open() && s3.ok(), "move assignment");
}

//-----------------------------------------------------------------------------
// files, WAL, threads
//-----------------------------------------------------------------------------

static void test_files(const fs::path& dir)
{
    fs::create_directories(dir);

    // a path with non-ASCII characters (UTF-8 in, and it has to reach the file system as such)
    const fs::path odd = dir / fs::u8path("livraria ação 日本語.db");
    fs::remove(odd);
    {
        Database db;
        check(db.open(odd.u8string().c_str()), "open a file with a non-ASCII name: " + db.error());
        db.exec("CREATE TABLE t(a); INSERT INTO t VALUES(1)");
        check_str(scalar_text(db, "PRAGMA journal_mode"), "wal", "WAL by default");
        check(scalar(db, "PRAGMA foreign_keys") == 1, "foreign_keys on");
        check(scalar(db, "PRAGMA synchronous") == 1, "synchronous NORMAL");
        check(scalar(db, "PRAGMA busy_timeout") == 5000, "busy_timeout 5000");
    }
    check(fs::exists(odd), "the file is there under its name");
    {
        Database db;
        check(db.open(odd.u8string().c_str()) && scalar(db, "SELECT a FROM t") == 1, "and reopens with its data");
    }
    {
        Options o;
        o.wal = false;
        o.foreign_keys = false;
        o.synchronous_normal = false;
        o.busy_timeout_ms = 10;
        Database db;
        const fs::path p = dir / "plain.db";
        fs::remove(p);
        check(db.open(p.u8string().c_str(), o), "open with options");
        check_str(scalar_text(db, "PRAGMA journal_mode"), "delete", "no WAL when not asked for");
        check(scalar(db, "PRAGMA foreign_keys") == 0 && scalar(db, "PRAGMA busy_timeout") == 10, "options applied");
    }
    {
        Options o;
        o.create = false;
        Database db;
        check(!db.open((dir / "does-not-exist.db").u8string().c_str(), o), "create=false: a missing file is an error");
        check(!db.error().empty() && db.error_code() == 14, "...cantopen (14): " + db.error() + " / " + std::to_string(db.error_code()));
        check(!db.is_open(), "...and the database is closed");
        check(!fs::exists(dir / "does-not-exist.db"), "...and nothing was created");
    }
    {
        Options o;
        o.read_only = true;
        Database db;
        check(db.open(odd.u8string().c_str(), o), "read-only open");
        check(scalar(db, "SELECT a FROM t") == 1, "reads");
        check(!db.exec("INSERT INTO t VALUES(2)") && db.error().find("readonly") != std::string::npos, "writes fail: " + db.error());
        Database missing;
        check(!missing.open((dir / "nope.db").u8string().c_str(), o), "read-only open of a missing file fails");
    }
    {
        Database db;
        check(!db.open((dir / "no-such-dir" / "x.db").u8string().c_str()), "a directory that is not there");
        check(!db.error().empty(), "...says: " + db.error());
    }
    {
        // not a database at all
        const fs::path junk = dir / "junk.db";
        std::ofstream(junk, std::ios::binary) << std::string(5000, 'x');
        Database db;
        const bool opened = db.open(junk.u8string().c_str());
        check(!opened, "a file that is not a database is refused at open (the WAL pragma reads it): " + db.error());
        check(db.error().find("not a database") != std::string::npos || db.error().find("malformed") != std::string::npos, "...says so: " + db.error());
    }
}

static void test_concurrency(const fs::path& dir)
{
    const fs::path p = dir / "threads.db";
    fs::remove(p);
    fs::remove(fs::path(p.string() + "-wal"));
    fs::remove(fs::path(p.string() + "-shm"));
    const std::string path = p.u8string();
    {
        Database db;
        check(db.open(path.c_str()), "open");
        check(db.exec("CREATE TABLE t(thread INTEGER, n INTEGER, PRIMARY KEY(thread, n))"), "create");
    }

    // a reader sees a consistent snapshot while a writer is in the middle of a transaction (WAL)
    {
        Database w, r;
        check(w.open(path.c_str()) && r.open(path.c_str()), "two connections");
        check(w.begin() && w.exec("INSERT INTO t VALUES(-1, 1)"), "writer in a transaction");
        check(scalar(r, "SELECT count(*) FROM t WHERE thread = -1") == 0, "the reader does not see it, and is not blocked");
        // a second writer cannot start, and says so after its wait
        Options o;
        o.busy_timeout_ms = 50;
        Database w2;
        check(w2.open(path.c_str(), o), "third connection");
        const double t0 = now_ms();
        check(!w2.begin() && w2.error_code() == 5, "a second writer is refused with SQLITE_BUSY (5): " + w2.error());
        const double waited = now_ms() - t0;
        check(waited >= 30 && waited < 2000, "...after about its 50 ms wait (" + std::to_string(waited) + " ms)");
        check(w.commit(), "commit");
        check(scalar(r, "SELECT count(*) FROM t WHERE thread = -1") == 1, "now the reader sees it");
        check(w2.begin() && w2.rollback(), "and the third connection can write again");
        w.exec("DELETE FROM t WHERE thread = -1");
    }

    // many writer threads, each with its own connection, and readers alongside
    const int kThreads = 6, kRows = 400;
    std::atomic<int> failures{0};
    std::atomic<bool> writers_done{false};
    std::vector<std::thread> threads;
    const double t0 = now_ms();
    for (int t = 0; t < kThreads; ++t)
        threads.emplace_back([&, t] {
            Database db;
            if (!db.open(path.c_str()))
            {
                ++failures;
                return;
            }
            Statement put = db.prepare("INSERT INTO t(thread, n) VALUES(?, ?)");
            for (int i = 0; i < kRows; i += 20)
            {
                Transaction tx(db);
                if (!tx.ok())
                {
                    ++failures;
                    continue;
                }
                for (int k = 0; k < 20; ++k)
                {
                    put.reset();
                    put.bind_int(1, t);
                    put.bind_int(2, i + k);
                    if (!put.exec())
                        ++failures;
                }
                if (!tx.commit())
                    ++failures;
            }
        });
    std::vector<std::thread> readers;
    std::atomic<int> reads{0};
    for (int t = 0; t < 2; ++t)
        readers.emplace_back([&] {
            Database db;
            if (!db.open(path.c_str()))
            {
                ++failures;
                return;
            }
            Statement q = db.prepare("SELECT count(*), count(DISTINCT thread) FROM t");
            while (!writers_done)
            {
                q.reset();
                if (!q.step() || q.int64(0) % 20 != 0)      // committed in batches of 20
                    ++failures;
                ++reads;
            }
        });
    for (auto& th : threads)
        th.join();
    writers_done = true;
    for (auto& th : readers)
        th.join();
    check(failures == 0, "threads: no failures (" + std::to_string(failures.load()) + ")");
    {
        Database db;
        db.open(path.c_str());
        check(scalar(db, "SELECT count(*) FROM t") == kThreads * kRows, "threads: every row is there: " + std::to_string(scalar(db, "SELECT count(*) FROM t")));
        check_str(scalar_text(db, "PRAGMA integrity_check"), "ok", "integrity_check");
    }
    printf("sql: %d writer threads x %d rows plus 2 readers (%d reads) in %.0f ms\n", kThreads, kRows, reads.load(), now_ms() - t0);
}

//-----------------------------------------------------------------------------
// the real app's SQL
//-----------------------------------------------------------------------------

static std::vector<std::pair<std::string, std::string>> read_sql_file(const fs::path& p)
{
    // (comment line before, statement) pairs, separated by "-- @@" lines
    std::vector<std::pair<std::string, std::string>> out;
    std::ifstream f(p, std::ios::binary);
    std::string line, cur, note;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line == "-- @@")
        {
            if (!cur.empty())
                out.emplace_back(note, cur);
            cur.clear();
            continue;
        }
        if (line.rfind("-- ", 0) == 0 && cur.empty())
        {
            note = line.substr(3);
            continue;
        }
        cur += line + "\n";
    }
    return out;
}

static void test_app_sql(const fs::path& sqldir, const fs::path& dir)
{
    const auto schema = read_sql_file(sqldir / "schema.sql");
    const auto queries = read_sql_file(sqldir / "queries.sql");
    if (schema.empty())
    {
        check(false, "schema.sql is empty or missing");
        return;
    }

    const fs::path p = dir / "app.db";
    fs::remove(p);
    Database db;
    check(db.open(p.u8string().c_str()), "open: " + db.error());

    // migrate as Database::migrate() does: each version's statements and its user_version bump in one transaction
    std::vector<std::vector<std::string>> versions;
    {
        int cur = 0;
        for (const auto& [note, stmt] : schema)
        {
            if (note.rfind("version ", 0) == 0)
            {
                cur = std::stoi(note.substr(8));
                if ((int)versions.size() < cur + 1)
                    versions.resize((size_t)cur + 1);
            }
            if (cur > 0)
                versions[(size_t)cur].push_back(stmt);
        }
    }
    // read_sql_file() keeps the last comment as the note of the next statement, so a "-- version N" header arrives as its note
    for (size_t v = 1; v < versions.size(); ++v)
    {
        Transaction t(db);
        bool ok = t.ok();
        for (const auto& s : versions[v])
            if (!db.exec(s))
            {
                check(false, "migration " + std::to_string(v) + ": " + db.error() + "\n   in: " + s.substr(0, 120));
                ok = false;
                break;
            }
        ok = ok && db.set_user_version((int64_t)v) && t.commit();
        check(ok, "migration to " + std::to_string(v));
    }
    check(db.user_version() == (int64_t)versions.size() - 1, "schema version reached " + std::to_string(db.user_version()));
    check(scalar(db, "SELECT count(*) FROM sqlite_master WHERE type='table'") >= 8, "tables exist");

    int prepared = 0;
    std::string failed_list;
    for (const auto& [note, sql] : queries)
    {
        Statement st = db.prepare(sql);
        if (st.ok())
            ++prepared;
        else
            failed_list += "\n   " + note + ": " + st.error() + "\n      " + sql.substr(0, 150);
    }
    printf("app sql: %zu migration statements ran, %d of %zu query literals prepare\n", schema.size(), prepared, queries.size());
    check(failed_list.empty(), "every SQL literal of the original app prepares against its schema:" + failed_list);

    // the exact patterns the repositories use, run for real
    check(db.exec("INSERT INTO library(name, host, port) VALUES('calibre', '192.0.2.10', 8080)"), "insert library: " + db.error());
    const int64_t lib = db.last_insert_rowid();
    Statement up = db.prepare("INSERT INTO app_settings (key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    for (int i = 0; i < 3; ++i)
    {
        up.reset();
        up.bind_text(1, "theme");
        up.bind_text(2, "{\"v\":\"dark" + std::to_string(i) + "\"}");
        check(up.exec(), "settings upsert");
    }
    check_str(scalar_text(db, "SELECT value FROM app_settings WHERE key = 'theme'"), "{\"v\":\"dark2\"}", "settings value");
    check(lib == 1, "library id");
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        printf("usage: d3-sql-test <work dir> [<extracted sql dir>]\n");
        return 2;
    }
    const fs::path work = argv[1];
    fs::create_directories(work);
    test_basics();
    test_errors();
    test_transactions();
    test_moves();
    test_files(work / "files");
    test_concurrency(work / "files");
    if (argc > 2)
        test_app_sql(argv[2], work / "files");
    printf("\n%d checks, %d failed\n", g_checks, g_fail);
    printf(g_fail ? "FAILED\n" : "ALL PASSED\n");
    return g_fail ? 1 : 0;
}
