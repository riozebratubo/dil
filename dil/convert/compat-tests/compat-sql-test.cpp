// dil_compat::SqlQuery (dil/convert/qt2dil_compat_sql.h) against Qt 6.12's
// QSqlQuery, review 2026-11-04: the usual prepare / bind / exec loop runs each
// round's values. QSqlQuery binds at exec (after sqlite3_reset) and restarts
// addBindValue() there; the shim bound onto the stepped statement, which
// SQLite refuses, and kept counting, so every round re-ran the first values.
//
//   .\dil\convert\compat-tests\compat-variant-test.ps1 (builds and runs this too)
#include "dil_compat.h"
#include "dil_compat_sql.h"

#include <cstdio>

namespace {

int g_failed = 0;

void expect(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failed;
}

long long one(const std::string& sql)
{
    dil_compat::SqlQuery q(sql);
    return q.next() ? q.value(0).toLongLong() : -1;
}

} // namespace

int main()
{
    dil_compat::SqlDatabase db = dil_compat::SqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(":memory:");
    expect(db.open(), "opens an in-memory database");
    expect(dil_compat::SqlQuery().exec("CREATE TABLE t (n INTEGER, s TEXT)"), "creates a table");

    dil_compat::SqlQuery ins;
    expect(ins.prepare("INSERT INTO t (n, s) VALUES (?, ?)"), "prepares a positional insert");
    for (int i = 1; i <= 3; ++i)
    {
        ins.addBindValue(i * 10);
        ins.addBindValue(std::string("row") + std::to_string(i));
        expect(ins.exec(), "each round's exec succeeds");
    }
    expect(one("SELECT COUNT(*) FROM t") == 3, "three rows");
    expect(one("SELECT SUM(n) FROM t") == 60, "each round inserted its own n (10 + 20 + 30)");
    expect(one("SELECT COUNT(DISTINCT s) FROM t") == 3, "...and its own s");

    dil_compat::SqlQuery named;
    expect(named.prepare("UPDATE t SET n = :n WHERE s = :s"), "prepares a named update");
    named.bindValue(":n", 1);
    named.bindValue(":s", std::string("row1"));
    expect(named.exec(), "the first named round");
    named.bindValue(":n", 2);
    named.bindValue(":s", std::string("row2"));
    expect(named.exec(), "the second named round");
    expect(one("SELECT SUM(n) FROM t") == 1 + 2 + 30, "both named rounds took their values");

    dil_compat::SqlQuery sel;
    expect(sel.prepare("SELECT n FROM t WHERE n > ? ORDER BY n"), "prepares a select");
    sel.addBindValue(1);
    expect(sel.exec() && sel.next() && sel.value(0).toInt() == 2, "a select bound once");
    sel.addBindValue(2);
    expect(sel.exec() && sel.next() && sel.value(0).toInt() == 30, "...and bound again after it ran");

    // Review 2026-11-04 (sixth pass): a statement that answers with rows ran only
    // when next() was called -- QSQLiteResult::exec() steps it once -- and
    // isValid() stayed true past the last row.
    expect(dil_compat::SqlQuery().exec("INSERT INTO t (n, s) VALUES (7, 'r') RETURNING n"),
           "an INSERT ... RETURNING exec()s");
    expect(one("SELECT COUNT(*) FROM t WHERE s = 'r'") == 1, "...and inserted its row with no next()");
    dil_compat::SqlQuery bad;
    expect(bad.prepare("SELECT abs(-9223372036854775807 - 1)") && !bad.exec() && bad.lastError().isValid(),
           "a SELECT that fails when stepped fails at exec()");
    dil_compat::SqlQuery all("SELECT n FROM t ORDER BY n");
    int rows = 0;
    while (all.next())
        ++rows;
    expect(rows == 4, "a select's rows, each once");
    expect(!all.isValid() && !all.value(0).isValid(), "past the last row is no record");
    expect(all.first() && all.value(0).toInt() == 1, "first() goes back to the first row");

    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed;
}
