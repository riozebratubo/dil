// dilc review 2026-10-19, qry2: the generated code of probes 02 and 03 run on
// the host against the bundled SQLite (the qry-gen-dtest pattern).
//
//   batch_writeback: `kind: upsert; instances:` with `conflict: "slug"` -- rows
//     whose key was left out get the rowid the batch last saw, even when their
//     own upsert took the UPDATE branch and inserted nothing.
//   returning_writeback: `kind: insert; instance:; returning "id, created"` --
//     the new rowid is in the returned row but never written back into the
//     instance (the plain insert writes it back).
//
//     .\build-dtest.ps1

#include "qry2_02_batch_writeback.qry.h"
#include "qry2_03_returning_writeback.qry.h"

#include "dil/test/dil_test.h"

namespace sq = dil::sql;

namespace {

// One connection per Database: both count in PRAGMA user_version, so on one
// file the second would see the first's version and skip its own migration.
bool open_db(sq::Database& db, bool notes)
{
    sq::Options o;
    o.wal = false;
    if (!db.open(":memory:", o))
        return false;
    return notes ? qry::d3::migrate(db).success : qry::d::migrate(db).success;
}

} // namespace

DIL_TEST(qry2, batch_writeback)
{
    sq::Database db;
    DIL_EXPECT(open_db(db, false));
    if (!db.is_open())
        return;

    // Two new rows: ids 1 and 2 are written back, as promised.
    std::vector<probe::Post> first = { { 0, "a", "x" }, { 0, "b", "y" } };
    auto r1 = qry::Posts::SaveAll().run(db, first);
    DIL_EXPECT2(r1.success, r1.summary().c_str());
    DIL_EXPECT_COMPARE(first[0].id, 1);
    DIL_EXPECT_COMPARE(first[1].id, 2);

    // One new row (c -> id 3), then an EXISTING slug with id 0: the upsert takes
    // the UPDATE branch, inserts nothing, so its key must stay 0 (the docs: "An
    // upsert that took the update branch leaves the member alone").
    std::vector<probe::Post> second = { { 0, "c", "z" }, { 0, "a", "x2" } };
    auto r2 = qry::Posts::SaveAll().run(db, second);
    DIL_EXPECT2(r2.success, r2.summary().c_str());
    DIL_EXPECT_COMPARE(second[0].id, 3);
    DIL_EXPECT_COMPARE(second[1].id, 0);   // BUG: gets 3, the row before it

    // The single-instance form does it right.
    probe::Post one{ 0, "b", "y2" };
    auto r3 = qry::Posts::SaveOne().run(db, one);
    DIL_EXPECT2(r3.success, r3.summary().c_str());
    DIL_EXPECT_COMPARE(one.id, 0);

    // The table itself is right: three rows, a and b updated.
    auto all = qry::Posts::All().run(db);
    DIL_EXPECT_COMPARE(all.rows.size(), 3u);
}

DIL_TEST(qry2, returning_writeback)
{
    sq::Database db;
    DIL_EXPECT(open_db(db, true));
    if (!db.is_open())
        return;

    probe::Note plain{ 0, "plain", std::nullopt, 0 };
    auto r0 = qry::Notes::Add().run(db, plain);
    DIL_EXPECT2(r0.success, r0.summary().c_str());
    DIL_EXPECT_COMPARE(plain.id, 1);   // the plain insert writes the key back

    probe::Note back{ 0, "back", std::nullopt, 0 };
    auto r1 = qry::Notes::AddBack().run(db, back);
    DIL_EXPECT2(r1.success, r1.summary().c_str());
    DIL_EXPECT(r1.row.has_value());
    if (r1.row)
        DIL_EXPECT_COMPARE(r1.row->id, 2);   // the returned row has it...
    DIL_EXPECT_COMPARE(back.id, 2);          // BUG: ...the instance stays 0
}
