// The SQL sample's database code: dil::sql, and nothing else of DIL.
//
// Everything here is what an app that keeps its data in SQLite writes -- open
// once, make the schema if it is not there, prepare a statement and run it many
// times inside one transaction, read rows back column by column.

#include "sql_app.h"

#include "dil/sql/dil_sql.h"

#include <stdio.h>
#include <stdlib.h>

#include <chrono>
#include <string>

namespace app {

namespace {

// The desktop's answer, for the preview: main.cpp replaces it on the phone.
std::string default_dir()
{
    const char* t = getenv("TEMP");
    if (!t || !*t)
        t = getenv("TMPDIR");
    return t && *t ? t : ".";
}

} // namespace

std::string dir = default_dir();

namespace {

double now_ms()
{
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

std::string format(const char* fmt, double a, double b = 0)
{
    char buf[128];
    snprintf(buf, sizeof buf, fmt, a, b);
    return buf;
}

// The one connection, opened the first time something needs it. It is used from
// the frame thread only, so it needs no lock; an app with a second thread opens
// a second connection for it, which is what WAL is for.
dil::sql::Database& db()
{
    static dil::sql::Database database;
    if (!database.is_open())
    {
        const std::string path = dir + "/sql-sample.db";
        if (database.open(path.c_str()))
        {
            database.exec("CREATE TABLE IF NOT EXISTS readings("
                          " id    INTEGER PRIMARY KEY,"
                          " name  TEXT NOT NULL,"
                          " value REAL NOT NULL,"
                          " at    TEXT NOT NULL DEFAULT (datetime('now')))");
            database.exec("CREATE INDEX IF NOT EXISTS readings_name ON readings(name)");
            database.exec("CREATE TABLE IF NOT EXISTS kv(k TEXT PRIMARY KEY, v INTEGER NOT NULL)");
        }
    }
    return database;
}

// The number a one-row, one-column query answers with.
int64_t scalar(dil::sql::Database& d, const char* sql)
{
    dil::sql::Statement st = d.prepare(sql);
    return st.step() ? st.int64(0) : 0;
}

std::string failure(const dil::sql::Database& d)
{
    return "SQLite said: " + d.error();
}

} // namespace

std::string info()
{
    dil::sql::Database& d = db();
    if (!d.is_open())
        return failure(d);

    // An upsert with RETURNING: the count of starts is one statement.
    static int64_t runs = -1;
    if (runs < 0)
    {
        dil::sql::Statement st = d.prepare("INSERT INTO kv(k, v) VALUES('runs', 1)"
                                           " ON CONFLICT(k) DO UPDATE SET v = v + 1 RETURNING v");
        runs = st.step() ? st.int64(0) : 0;
    }

    std::string mode;
    {
        dil::sql::Statement st = d.prepare("PRAGMA journal_mode");
        if (st.step())
            mode = std::string(st.text(0));
    }

    std::string out = "SQLite ";
    out += dil::sql::version();
    out += ", journal mode ";
    out += mode;
    out += "\n" + dir + "/sql-sample.db";
    out += "\nstarted " + std::to_string(runs) + " time(s)";
    out += "\n" + std::to_string(scalar(d, "SELECT count(*) FROM readings")) + " rows";
    return out;
}

std::string insert_rows(int count)
{
    dil::sql::Database& d = db();
    if (!d.is_open())
        return failure(d);

    const double started = now_ms();
    {
        dil::sql::Transaction tx(d);
        dil::sql::Statement   st = d.prepare("INSERT INTO readings(name, value) VALUES(?1, ?2)");
        for (int i = 0; i < count; ++i)
        {
            char name[24];
            snprintf(name, sizeof name, "sensor-%02d", i % 17);
            st.bind_text(1, name);
            st.bind_real(2, i * 0.37);
            if (!st.exec())
                return failure(d) + "\n" + std::string(st.error());
            st.reset();
        }
        if (!tx.commit())
            return failure(d);
    }
    const double ms = now_ms() - started;

    return "inserted " + std::to_string(count) + " rows in one transaction\n" +
           format("%.1f ms, %.0f rows a second", ms, ms > 0 ? count * 1000.0 / ms : 0);
}

std::string summarize()
{
    dil::sql::Database& d = db();
    if (!d.is_open())
        return failure(d);

    const double started = now_ms();
    std::string  out;

    {
        dil::sql::Statement st = d.prepare("SELECT name, count(*), round(avg(value), 2), max(value)"
                                           " FROM readings GROUP BY name ORDER BY name LIMIT 8");
        if (!st.ok())
            return st.error();
        out += "per sensor (first 8):\n";
        while (st.step())
        {
            out += "  " + std::string(st.text(0)) + "  n=" + std::to_string(st.int64(1)) +
                   "  mean=" + format("%.2f", st.real(2)) + "  max=" + format("%.2f", st.real(3)) + "\n";
        }
    }

    {
        // A window function: a running sum over the last three readings.
        dil::sql::Statement st = d.prepare(
            "SELECT id, value, sum(value) OVER (ORDER BY id ROWS BETWEEN 2 PRECEDING AND CURRENT ROW)"
            " FROM readings ORDER BY id DESC LIMIT 3");
        if (!st.ok())
            return st.error();
        out += "newest three, with a running sum of three:\n";
        while (st.step())
        {
            out += "  #" + std::to_string(st.int64(0)) + "  " + format("%.2f", st.real(1)) + "  sum " +
                   format("%.2f", st.real(2)) + "\n";
        }
    }

    {
        // A date function: SQLite works out the span of the rows' timestamps.
        dil::sql::Statement st =
            d.prepare("SELECT min(at), max(at), round((julianday(max(at)) - julianday(min(at))) * 86400)"
                      " FROM readings");
        if (st.ok() && st.step() && !st.is_null(0))
        {
            out += "from " + std::string(st.text(0)) + " to " + std::string(st.text(1)) + " UTC (" +
                   format("%.0f", st.real(2)) + " s)\n";
        }
    }

    out += format("queried in %.1f ms", now_ms() - started);
    return out;
}

std::string clear_rows()
{
    dil::sql::Database& d = db();
    if (!d.is_open())
        return failure(d);
    const double started = now_ms();
    if (!d.exec("DELETE FROM readings") || !d.exec("VACUUM"))
        return failure(d);
    return format("cleared in %.1f ms", now_ms() - started);
}

} // namespace app
