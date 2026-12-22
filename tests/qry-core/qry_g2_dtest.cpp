// An instance beside where/set/limit, an instance on a select
// (into a model), `as`, `returning`, the registry's run_async -- against
// tests/qry-core/qry_g2.qry.
//
//     .\tests\qry-core\qry-g2-dtest.ps1

#include "qry_g2.qry.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <stdio.h>

namespace Q  = dil::sql::qry;
namespace sq = dil::sql;

namespace app {
NoteModel& same_owner()
{
    static NoteModel m;
    return m;
}
} // namespace app

namespace {

struct Db
{
    std::string path;
    sq::Database db;

    explicit Db(const char* tag)
    {
        path = std::string("build/qry-g2-test/") + tag + ".db";
        Q::release_connections(path.c_str());
        remove(path.c_str());
        db.open(path.c_str());
        qry::g2::migrate(db);
    }
    ~Db()
    {
        db.close();
        Q::release_connections(path.c_str());
        remove(path.c_str());
    }

    app::Note add(int64_t owner, const char* title)
    {
        app::Note n;
        n.owner = owner;
        n.title = title;
        qry::Notes::AddNote().run(db, n);
        return n;
    }
};

int64_t stars_of(sq::Database& db, int64_t id)
{
    app::Note probe;
    probe.owner = -1;
    for (int64_t owner = 0; owner < 10; ++owner)
    {
        probe.owner = owner;
        for (const app::Note& n : qry::Notes::SameOwnerList().run(db, probe).rows)
            if (n.id == id)
                return n.stars;
    }
    return -1;
}

} // namespace

DIL_TEST(QryG2, update_with_set_and_where_reads_the_instance)
{
    Db t("set-where");
    app::Note a = t.add(1, "a"), b = t.add(1, "b"), c = t.add(2, "c");
    app::Note who;
    who.owner = 1;
    auto r = qry::Notes::StarOwners().run(t.db, who);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.changes, 2);
    COMPARE(stars_of(t.db, a.id), (int64_t)1);
    COMPARE(stars_of(t.db, b.id), (int64_t)1);
    COMPARE(stars_of(t.db, c.id), (int64_t)0);
}

DIL_TEST(QryG2, update_with_set_and_no_where_finds_the_row_by_its_key)
{
    Db t("set-key");
    app::Note a = t.add(1, "a");
    t.add(1, "b");
    a.pinned = true;
    auto r = qry::Notes::PinIt().run(t.db, a);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.changes, 1);
    app::Note probe;
    probe.owner = 1;
    int pinned = 0;
    for (const app::Note& n : qry::Notes::SameOwnerList().run(t.db, probe).rows)
        pinned += n.pinned ? 1 : 0;
    COMPARE(pinned, 1);
}

DIL_TEST(QryG2, delete_with_limit_over_a_batch_by_the_rows_own_name)
{
    Db t("limit-batch");
    t.add(1, "a");
    t.add(1, "b");
    t.add(2, "c");
    std::vector<app::Note> rows(2);
    rows[0].owner = 1;
    rows[1].owner = 2;
    auto r = qry::Notes::DropOldest().run(t.db, rows);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.changes, 2);   // the oldest of owner 1, and owner 2's only one
    app::Note probe;
    probe.owner = 1;
    auto left = qry::Notes::SameOwnerList().run(t.db, probe).rows;
    COMPARE((int)left.size(), 1);
    COMPARE(left[0].title, std::string("b"));
}

DIL_TEST(QryG2, a_select_given_a_row_goes_into_a_model)
{
    Db t("select-model");
    app::Note a = t.add(3, "a");
    t.add(3, "b");
    t.add(3, "c");
    t.add(4, "d");
    app::same_owner() = app::NoteModel();
    auto r = qry::Notes::SameOwner().run(t.db, a);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(app::same_owner().count(), 2);
    COMPARE(app::same_owner().row(0).title, std::string("b"));

    // ...and on the worker, landed by pump().
    app::same_owner() = app::NoteModel();
    bool done = false;
    qry::Notes::SameOwner().run_async(t.db, a, [&](const qry::Notes::SameOwner::Result& res) {
        done = res.success;
    });
    VERIFY(dil::test::wait_until([&] {
        Q::pump();
        return done;
    }, 5000));
    COMPARE(app::same_owner().count(), 2);
}

DIL_TEST(QryG2, returning_on_a_column_insert_and_a_fragment_update)
{
    Db t("returning");
    app::Note n;
    n.owner = 5;
    n.title = "x";
    auto r = qry::Notes::AddReturning().run(t.db, n);
    VERIFY2(r.success, r.summary().c_str());
    VERIFY(r.row.has_value());
    VERIFY(r.row->id > 0);
    COMPARE(r.row->created, std::string("now"));

    t.add(5, "y");
    auto b = qry::Notes::BumpReturning().set_owner(5).run(t.db);
    VERIFY2(b.success, b.summary().c_str());
    COMPARE((int)b.rows.size(), 2);
    COMPARE(b.rows[0].stars, (int64_t)10);
}

DIL_TEST(QryG2, the_registry_runs_a_query_on_the_worker)
{
    Db t("registry");
    t.add(7, "a");
    t.add(7, "b");
    Q::TextResult got;
    bool          done = false;
    Q::run_async(t.db, "countOwner", { { "owner", "7" } }, [&](const Q::TextResult& r) {
        got  = r;
        done = true;
    });
    VERIFY(dil::test::wait_until([&] {
        Q::pump();
        return done;
    }, 5000));
    VERIFY2(got.success, got.summary().c_str());
    COMPARE(got.text, std::string("2"));

    done = false;
    Q::run_async(t.db, "noSuchQuery", {}, [&](const Q::TextResult& r) {
        got  = r;
        done = true;
    });
    VERIFY(dil::test::wait_until([&] {
        Q::pump();
        return done;
    }, 5000));
    COMPARE((int)got.failure, (int)Q::Failure::NoQuery);
}

DIL_TEST(QryG2, a_database_the_app_hands_over)
{
    Db t("handed");
    VERIFY(qry::g2::handed() == nullptr);
    qry::g2::use(t.db);
    VERIFY(qry::g2::handed() == &t.db);
    qry::g2::unuse();
    VERIFY(qry::g2::handed() == nullptr);
}
