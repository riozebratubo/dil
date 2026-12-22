// How long dil::sql takes on either engine, for the comparison
// devtest's `conformance` (Android's own SQLite) and `bundled` variants make
// on the same phone. Prints "BENCH <what> <ms>" lines; asserts only that the
// work was done.
#include "dil/sql/dil_sql.h"
#include "dil/test/dil_test.h"

#include <stdio.h>
#include <stdlib.h>

#include <chrono>
#include <string>

namespace sq = dil::sql;

namespace {

double ms_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

std::string bench_path()
{
    const char* d = getenv("SQLSYS_DIR");
    const std::string p = std::string(d && *d ? d : ".") + "/sqlsys_bench.db";
    remove(p.c_str());
    remove((p + "-wal").c_str());
    remove((p + "-shm").c_str());
    return p;
}

} // namespace

DIL_TEST(SqlSysBench, insert_scan_and_look_up)
{
    sq::Database db;
    VERIFY(db.open(bench_path().c_str()));
    VERIFY(db.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, score REAL, data BLOB)"));
    const int n = 10000;

    auto t0 = std::chrono::steady_clock::now();
    {
        sq::Transaction tx(db);
        sq::Statement   put = db.prepare("INSERT INTO t(name, score, data) VALUES (?1, ?2, ?3)");
        const char      blob[32] = { 1, 2, 3 };
        for (int i = 0; i < n; ++i)
        {
            const std::string name = "name " + std::to_string(i);
            VERIFY(put.bind_text(1, name) && put.bind_real(2, i * 0.5) && put.bind_blob(3, blob, sizeof blob));
            VERIFY(put.exec());
            put.reset();
        }
        VERIFY(tx.commit());
    }
    const double insert_ms = ms_since(t0);

    t0 = std::chrono::steady_clock::now();
    int64_t rows = 0;
    double  sum = 0;
    {
        sq::Statement all = db.prepare("SELECT id, name, score, data FROM t");
        while (all.step())
        {
            ++rows;
            sum += all.real(2) + (double)all.text(1).size() + (double)all.blob(3).size();
        }
    }
    const double scan_ms = ms_since(t0);

    t0 = std::chrono::steady_clock::now();
    int found = 0;
    {
        sq::Statement one = db.prepare("SELECT name FROM t WHERE id = ?1");
        for (int i = 1; i <= 1000; ++i)
        {
            one.bind_int(1, (i * 7) % n + 1);
            if (one.step() && !one.text(0).empty())
                ++found;
            one.reset();
        }
    }
    const double lookup_ms = ms_since(t0);

    t0 = std::chrono::steady_clock::now();
    int         updated = 0;
    std::string first_error;
    for (int i = 0; i < 200; ++i)
    {
        sq::Statement up = db.prepare("UPDATE t SET score = score + 1 WHERE id = ?1");
        up.bind_int(1, i + 1);
        if (up.exec())
            updated += db.changes();
        else if (first_error.empty())
            first_error = up.error() + " (" + std::to_string(up.error_code()) + ")";
    }
    const double autocommit_ms = ms_since(t0);

    printf("BENCH engine %s\n", sq::version());
    printf("BENCH insert_%d_in_one_transaction %.1f ms\n", n, insert_ms);
    printf("BENCH scan_%d_rows_4_columns %.1f ms\n", n, scan_ms);
    printf("BENCH 1000_point_lookups_one_statement %.1f ms\n", lookup_ms);
    printf("BENCH 200_autocommit_updates_prepared_each %.1f ms\n", autocommit_ms);
    printf("BENCH updated %d, first error: %s\n", updated, first_error.c_str());
    fflush(stdout);
    COMPARE(rows, (int64_t)n);
    COMPARE(found, 1000);
    COMPARE(updated, 200);
    EXPECT(sum > 0);
}
