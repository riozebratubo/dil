// Sqlsys_upsert.qry's hand-written upserts. Built three ways --
// bundled (as written), SQLite 3.22 on the desktop and Android's own engine on
// the phone (both rewritten by dilc --sqlite android) -- and each has to give
// these answers: what changed, and the rows it left.
#include "sqlsys_upsert.qry.h"
#include "dil/test/dil_test.h"

#include <math.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace sq = dil::sql;

namespace {

bool open_db(sq::Database& db)
{
    sq::Options o;
    o.wal = false;
    return db.open(":memory:", o) && qry::up::migrate(db).success;
}

std::string row(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    if (!st.ok() || !st.step())
        return "<none>";
    std::string out;
    for (int i = 0; i < st.column_count(); ++i)
        out += (i ? "|" : "") + (st.is_null(i) ? std::string("NULL") : st.string(i));
    return out;
}

} // namespace

DIL_TEST(SqlSysUpsert, do_update_inserts_then_updates_and_keeps_what_it_does_not_set)
{
    sq::Database db;
    VERIFY(open_db(db));
    qry::Kv::Put put;
    auto r = put.set_k("a").set_v("1").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(row(db, "SELECT v, n, born FROM kv WHERE k = 'a'"), "1|0|first");

    r = put.set_k("a").set_v("2").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(row(db, "SELECT v, n, born FROM kv WHERE k = 'a'"), "2|1|first");
    COMPARE(row(db, "SELECT count(*) FROM kv"), "1");
}

DIL_TEST(SqlSysUpsert, do_nothing_inserts_once)
{
    sq::Database db;
    VERIFY(open_db(db));
    qry::Kv::Keep keep;
    auto r = keep.set_k("a").set_v("1").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    r = keep.set_k("a").set_v("2").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 0);
    COMPARE(row(db, "SELECT v FROM kv WHERE k = 'a'"), "1");
}

DIL_TEST(SqlSysUpsert, a_two_column_target_and_excluded_in_an_expression)
{
    sq::Database db;
    VERIFY(open_db(db));
    qry::Kv::PutPair p;
    auto r = p.set_a(1).set_b(2).set_c("x").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(row(db, "SELECT id, c FROM pair"), "1|x/x");
    r = p.set_a(1).set_b(2).set_c("y").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(row(db, "SELECT id, c FROM pair"), "1|y/y!");      // excluded.c is the inserted value
    r = p.set_a(1).set_b(3).set_c("z").run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(row(db, "SELECT count(*) FROM pair"), "2");
}

DIL_TEST(SqlSysUpsert, a_batch_of_upserts_in_a_transaction)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(db.begin());
    qry::Kv::Put put;
    for (int i = 0; i < 50; ++i)
        VERIFY(put.set_k("k" + std::to_string(i % 10)).set_v(std::to_string(i)).run(db).success);
    VERIFY(db.commit());
    COMPARE(row(db, "SELECT count(*), sum(n) FROM kv"), "10|40");
    COMPARE(row(db, "SELECT v FROM kv WHERE k = 'k3'"), "43");
}

// Lists longer than SQLite 3.22's 999 marks (Lists in sqlsys_upsert.qry): the
// 3.22 build writes them as literals past 64 values, and every value has to
// read back as the bound one would -- quotes in text, the int64 ends, reals.
DIL_TEST(SqlSysLists, a_list_past_999_values)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(db.begin());
    for (int i = 0; i < 2000; ++i)
    {
        sq::Statement st = db.prepare("INSERT INTO kv (k, v) VALUES (?1, 'v')");
        VERIFY(st.ok() && st.bind_text(1, (i % 3 == 0 ? "it's " : "k") + std::to_string(i)));
        st.step();
        VERIFY(!st.failed());
    }
    VERIFY(db.exec("INSERT INTO pair (a, b) VALUES (-9223372036854775807 - 1, 0), (9223372036854775807, 0)"));
    for (int i = 0; i < 1500; ++i)
        VERIFY(db.exec(("INSERT INTO pair (a, b) VALUES (" + std::to_string(i) + ", 1)").c_str()));
    VERIFY(db.commit());

    std::vector<std::string> keys;
    for (int i = 0; i < 1500; ++i)
        keys.push_back((i % 3 == 0 ? "it's " : "k") + std::to_string(i));
    keys.push_back("not there");
    keys.push_back("'");
    keys.push_back("");
    qry::Lists::KeysIn k;
    auto r = k.set_keys(keys).run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.scalar.value_or(-1), (int64_t)1500);

    std::vector<int64_t> ids = { INT64_MIN, INT64_MAX, -1 };
    for (int i = 0; i < 1200; ++i)
        ids.push_back(i);
    qry::Lists::PairsIn p;
    const auto rp = p.set_ids(ids).run(db);
    VERIFY2(rp.success, rp.summary());
    COMPARE(rp.scalar.value_or(-1), (int64_t)1202);

    std::vector<double> xs = { NAN, INFINITY, -INFINITY };
    for (int i = 0; i < 1100; ++i)
        xs.push_back(i + 0.5);
    qry::Lists::HalvesIn h;
    const auto rh = h.set_xs(xs).run(db);
    VERIFY2(rh.success, rh.summary());
    COMPARE(rh.scalar.value_or(-1), (int64_t)1100);

    // A short list is still marks, and still right.
    const auto rs = p.set_ids({ 1, 2, 3 }).run(db);
    VERIFY2(rs.success, rs.summary());
    COMPARE(rs.scalar.value_or(-1), (int64_t)3);
}

// check_schema() on either engine: SQLite 3.22 has no table_xinfo, which it
// skips without a word, and every described table came back "missing".
DIL_TEST(SqlSysUpsert, check_schema_reads_the_columns_on_either_engine)
{
    sq::Database db;
    VERIFY(open_db(db));
    auto c = qry::up::check_schema(db);
    EXPECT(!c.success);
    COMPARE(c.message, std::string("table ext is missing"));
    VERIFY(db.exec("CREATE TABLE ext (k TEXT PRIMARY KEY, v TEXT NOT NULL, n INTEGER)"));
    c = qry::up::check_schema(db);
    VERIFY2(c.success, c.message);
    VERIFY(db.exec("DROP TABLE ext"));
    VERIFY(db.exec("CREATE TABLE ext (k TEXT PRIMARY KEY, n TEXT)"));
    c = qry::up::check_schema(db);
    EXPECT(!c.success);
    bool wrong_type = false, no_v = false;
    for (const std::string& p : c.problems)
    {
        wrong_type = wrong_type || p.find("ext.n is TEXT") != std::string::npos;
        no_v       = no_v || p.find("table ext has no column v") != std::string::npos;
    }
    EXPECT(wrong_type);
    EXPECT(no_v);
}
