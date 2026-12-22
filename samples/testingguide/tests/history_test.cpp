// Step 4 of docs/TESTING.md: the database. bills.qry's statements were already
// checked by dilc at build time (columns, types, the SQL itself); what is left
// to test is behaviour -- the requires, the numbers that come back -- and that
// runs on a fresh ":memory:" database per test, so no test sees another's rows
// and nothing is left on disk.

#include "dil/test/dil_test.h"

#include "app_state.h"
#include "bills.qry.h"

#include "dil/sql/dil_sql.h"

// The app's own layer (app_state.h), opened on ":memory:" before every test.
struct Bills : dil::test::Fixture
{
    void init() override
    {
        // VERIFY stops a test function; in a fixture's init() a failure is
        // reported the same way and the test body does not run.
        VERIFY2(app::open(":memory:"), app::last_error());
    }
    void cleanup() override { app::close(); }
};

DIL_TEST_F(Bills, starts_empty)
{
    COMPARE(app::bill_count(), 0);
    COMPARE(app::total_cents(), 0);
}

DIL_TEST_F(Bills, saving_counts_and_sums)
{
    COMPARE(app::save_bill("12.50", 2, 10), 1);
    COMPARE(app::save_bill("7", 1, 0), 2);
    COMPARE(app::bill_count(), 2);
    COMPARE(app::total_cents(), 1950);
}

DIL_TEST_F(Bills, a_bad_amount_is_refused_before_sql)
{
    COMPARE(app::save_bill("twelve", 2, 10), -1);
    COMPARE(app::last_error(), "not an amount: \"twelve\"");
    COMPARE(app::bill_count(), 0);
}

DIL_TEST_F(Bills, the_qry_require_is_what_refuses_zero)
{
    // "0" parses, so this reaches bills.qry, whose `require cents > 0` says no.
    COMPARE(app::save_bill("0", 2, 10), -1);
    COMPARE(app::last_error(), "require: a bill needs an amount");
}

// The generated classes can be driven directly too, against a Database the
// test owns -- what a test of a .qry on its own looks like.
DIL_TEST(BillsQry, generated_statements_on_their_own)
{
    dil::sql::Database db;
    VERIFY2(db.open(":memory:"), db.error());
    const auto migrated = qry::bills::migrate(db);
    VERIFY2(migrated.success, migrated.summary());

    const auto added = qry::Bills::AddBill().set_cents(300).set_people(3).run(db);   // tip defaults to 0
    VERIFY2(added.success, added.summary());
    COMPARE(added.last_rowid, 1);

    const auto refused = qry::Bills::AddBill().set_cents(300).set_people(0).run(db);
    VERIFY(!refused.success);
    VERIFY(refused.failure == dil::sql::qry::Failure::Require);
    COMPARE(refused.message, "a bill needs someone to pay it");

    const auto missing = qry::Bills::AddBill().set_people(2).run(db);   // no cents at all
    VERIFY(missing.failure == dil::sql::qry::Failure::MissingField);

    const auto count = qry::Bills::CountBills().run(db);
    VERIFY(count.scalar.has_value());
    COMPARE(*count.scalar, 1);
}
