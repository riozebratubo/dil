#include "app_state.h"

#include "bills.qry.h"
#include "split.h"

#include "dil/sql/dil_sql.h"

#include <cstdlib>

namespace app {

namespace {

dil::sql::Database& db()
{
    static dil::sql::Database d;
    return d;
}

std::string& error_text()
{
    static std::string e;
    return e;
}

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

bool open(const std::string& path)
{
    close();
    if (!db().open(path.c_str()))
    {
        error_text() = db().error();
        return false;
    }
    const auto migrated = qry::bills::migrate(db());
    if (!migrated.success)
    {
        error_text() = migrated.summary();
        db().close();
        return false;
    }
    error_text().clear();
    return true;
}

bool ensure_open()
{
    return db().is_open() || open(dir + "/splitter.db");
}

void close()
{
    if (db().is_open())
        db().close();
}

int save_bill(const std::string& amount, int people, int tip_percent)
{
    int64_t cents = 0;
    if (!split::parse_amount(amount, cents))
    {
        error_text() = "not an amount: \"" + amount + "\"";
        return -1;
    }
    const auto r = qry::Bills::AddBill().set_cents(cents).set_people(people).set_tip(tip_percent).run(db());
    if (!r.success)
    {
        error_text() = r.summary();
        return -1;
    }
    error_text().clear();
    return bill_count();
}

int bill_count()
{
    const auto r = qry::Bills::CountBills().run(db());
    return r.success && r.scalar ? (int)*r.scalar : -1;
}

int64_t total_cents()
{
    const auto r = qry::Bills::TotalCents().run(db());
    return r.success && r.scalar ? *r.scalar : 0;
}

const std::string& last_error()
{
    return error_text();
}

} // namespace app
