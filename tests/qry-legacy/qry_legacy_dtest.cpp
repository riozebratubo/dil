// migrate() with an app-owned counter, `ensure column` and a
// Baseline, on files of every age -- against tests/qry-legacy/qry_legacy.qry.
//
//     .\tests\qry-legacy\legacy-dtest.ps1

#include "qry_legacy.qry.h"

#include "dil/test/dil_test.h"

#include <stdio.h>

#include <filesystem>
#include <string>
#include <vector>

namespace Q  = dil::sql::qry;
namespace sq = dil::sql;

namespace {

struct File
{
    std::string  path;
    sq::Database db;

    explicit File(const char* tag)
    {
        std::error_code ec;
        std::filesystem::create_directories("build/qry-legacy-test", ec);   // the .ps1 makes it; the Linux port does not
        path = std::string("build/qry-legacy-test/") + tag + ".db";
        remove(path.c_str());
        db.open(path.c_str());
    }
    ~File()
    {
        db.close();
        remove(path.c_str());
    }

    bool run(const char* sql) { return db.exec(sql); }

    int64_t scalar(const std::string& sql)
    {
        sq::Statement st = db.prepare(sql);
        return st.ok() && st.step() ? st.int64(0) : -1;
    }

    bool has_column(const char* table, const char* column)
    {
        sq::Statement st = db.prepare(std::string("PRAGMA table_info(") + table + ")");
        while (st.ok() && st.step())
            if (st.string(1) == column)
                return true;
        return false;
    }

    std::vector<std::string> columns(const char* table)
    {
        std::vector<std::string> out;
        sq::Statement st = db.prepare(std::string("PRAGMA table_info(") + table + ")");
        while (st.ok() && st.step())
            out.push_back(st.string(1));
        return out;
    }
};

// The layout before any counter: what a ported app at "version 0" left behind.
void make_v0(File& f, bool with_rows)
{
    DIL_VERIFY(f.run("CREATE TABLE item(id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT, kind TEXT)"));
    if (with_rows)
        DIL_VERIFY(f.run("INSERT INTO item(name, kind) VALUES ('a', 'red'), ('b', NULL), ('c', 'blue')"));
}

} // namespace

DIL_TEST(QryLegacy, a_fresh_file_gets_the_baseline_stamped_at_its_version)
{
    File f("fresh");
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success);
    DIL_VERIFY(m.changes == 1);
    DIL_VERIFY(m.message.find("baseline") != std::string::npos);
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 3);
    DIL_VERIFY(qry::Items::VersionRows().run(f.db).scalar == 1);
    // The Baseline's layout, not the chain's: no `kind`, weight before note.
    DIL_VERIFY(!f.has_column("item", "kind"));
    const std::vector<std::string> cols = f.columns("item");
    DIL_VERIFY(cols.size() == 5 && cols[2] == "weight");
    DIL_VERIFY(f.scalar("SELECT count(*) FROM sqlite_master WHERE name = 'idx_item_name'") == 1);
    // Run again: up to date.
    const Q::Outcome again = qry::legacy::migrate(f.db);
    DIL_VERIFY(again.success && again.changes == 0);
    DIL_VERIFY(again.message == "up to date");
}

DIL_TEST(QryLegacy, a_version_0_file_climbs_the_whole_chain)
{
    File f("v0");
    make_v0(f, true);
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success);
    DIL_VERIFY(m.changes == 3);
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 3);
    DIL_VERIFY(qry::Items::VersionRows().run(f.db).scalar == 1);
    DIL_VERIFY(f.has_column("item", "note") && f.has_column("item", "owner_kind") && f.has_column("item", "weight"));
    // The data move: kind went to owner_kind, and kind was emptied.
    const std::vector<std::string> kinds = qry::Items::OwnerKinds().run(f.db).values;
    DIL_VERIFY(kinds.size() == 3 && kinds[0] == "red" && kinds[1] == "" && kinds[2] == "blue");
    DIL_VERIFY(f.scalar("SELECT count(*) FROM item WHERE kind IS NOT NULL") == 0);
    // The chain made schema_version in the app's own layout (applied_on).
    DIL_VERIFY(f.has_column("schema_version", "applied_on"));
    // An old file's counter row carries its default.
    DIL_VERIFY(f.scalar("SELECT count(*) FROM schema_version WHERE applied_on IS NOT NULL") == 1);
}

DIL_TEST(QryLegacy, a_drift_column_already_there_is_left_alone)
{
    File f("drift");
    make_v0(f, true);
    DIL_VERIFY(f.run("ALTER TABLE item ADD COLUMN note TEXT"));
    DIL_VERIFY(f.run("UPDATE item SET note = 'kept'"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success);
    DIL_VERIFY(f.scalar("SELECT count(*) FROM item WHERE note = 'kept'") == 3);
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 3);
}

DIL_TEST(QryLegacy, a_file_stamped_by_another_app_runs_only_what_follows)
{
    File f("stamped1");
    make_v0(f, true);
    // A ported app's stamp 1 (one row), and the v1 table already.
    DIL_VERIFY(f.run("CREATE TABLE schema_version(version INTEGER PRIMARY KEY, applied_on DATETIME DEFAULT CURRENT_TIMESTAMP)"));
    DIL_VERIFY(f.run("INSERT INTO schema_version(version) VALUES (1)"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success);
    DIL_VERIFY(m.changes == 2);
    DIL_VERIFY(qry::Items::VersionRows().run(f.db).scalar == 1);
    DIL_VERIFY(f.scalar("SELECT version FROM schema_version LIMIT 1") == 3);
}

DIL_TEST(QryLegacy, the_counter_is_the_max_of_several_rows)
{
    File f("multirow");
    make_v0(f, false);
    DIL_VERIFY(f.run("CREATE TABLE schema_version(version INTEGER PRIMARY KEY, applied_on DATETIME DEFAULT CURRENT_TIMESTAMP)"));
    DIL_VERIFY(f.run("ALTER TABLE item ADD COLUMN note TEXT"));
    DIL_VERIFY(f.run("ALTER TABLE item ADD COLUMN owner_kind TEXT"));
    DIL_VERIFY(f.run("CREATE TABLE owner(id INTEGER PRIMARY KEY, kind TEXT)"));
    DIL_VERIFY(f.run("INSERT INTO schema_version(version) VALUES (1), (2)"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success);
    DIL_VERIFY(m.changes == 1);   // only 3
    DIL_VERIFY(qry::Items::VersionRows().run(f.db).scalar == 1);
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 3);
}

DIL_TEST(QryLegacy, a_current_file_runs_nothing)
{
    File f("current");
    DIL_VERIFY(qry::legacy::migrate(f.db).success);
    DIL_VERIFY(f.run("INSERT INTO item(name) VALUES ('x')"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(m.success && m.changes == 0);
    DIL_VERIFY(f.scalar("SELECT count(*) FROM item") == 1);
}

DIL_TEST(QryLegacy, a_failing_step_is_rolled_back_whole)
{
    File f("rollback");
    make_v0(f, false);
    // Two rows with one name: migration 3's unique index cannot be made.
    DIL_VERIFY(f.run("INSERT INTO item(name) VALUES ('dup'), ('dup')"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(!m.success);
    DIL_VERIFY(m.failure == Q::Failure::Migration);
    DIL_VERIFY(m.message.find("migration 3") != std::string::npos);
    // 1 and 2 stayed; 3's ensure column went with its transaction.
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 2);
    DIL_VERIFY(f.has_column("item", "note"));
    DIL_VERIFY(!f.has_column("item", "weight"));
    // Fixed, the next open finishes it.
    DIL_VERIFY(f.run("DELETE FROM item WHERE id = (SELECT MAX(id) FROM item)"));
    DIL_VERIFY(qry::legacy::migrate(f.db).success);
    DIL_VERIFY(qry::Items::Version().run(f.db).scalar == 3);
    DIL_VERIFY(f.has_column("item", "weight"));
}

DIL_TEST(QryLegacy, ensure_column_on_a_missing_table_fails_the_step)
{
    File f("notable");
    // A file stamped 2 that somehow has no `item` table.
    DIL_VERIFY(f.run("CREATE TABLE schema_version(version INTEGER PRIMARY KEY)"));
    DIL_VERIFY(f.run("INSERT INTO schema_version VALUES (2)"));
    const Q::Outcome m = qry::legacy::migrate(f.db);
    DIL_VERIFY(!m.success);
    DIL_VERIFY(m.message.find("there is no table item") != std::string::npos);
    DIL_VERIFY(f.scalar("SELECT MAX(version) FROM schema_version") == 2);
}

DIL_TEST(QryLegacy, the_runtime_makes_a_minimal_counter_table)
{
    File f("mini");
    const Q::Outcome m = qry::mini::migrate(f.db);
    DIL_VERIFY(m.success && m.changes == 2);
    DIL_VERIFY(f.scalar("SELECT v FROM sv") == 2);
    DIL_VERIFY(f.scalar("SELECT count(*) FROM sv") == 1);
    const std::vector<std::string> cols = f.columns("sv");
    DIL_VERIFY(cols.size() == 1 && cols[0] == "v");
    DIL_VERIFY(f.has_column("a", "y"));
}

DIL_TEST(QryLegacy, a_baseline_on_user_version)
{
    {
        File f("plain_fresh");
        const Q::Outcome m = qry::plain::migrate(f.db);
        DIL_VERIFY(m.success && m.changes == 1);
        DIL_VERIFY(f.db.user_version() == 2);
        DIL_VERIFY(f.has_column("p", "b"));
    }
    {
        File f("plain_old");
        DIL_VERIFY(f.run("CREATE TABLE p(a TEXT)"));
        const Q::Outcome m = qry::plain::migrate(f.db);
        DIL_VERIFY(m.success && m.changes == 2);
        DIL_VERIFY(m.message.find("baseline") == std::string::npos);
        DIL_VERIFY(f.db.user_version() == 2);
        DIL_VERIFY(f.has_column("p", "b"));
    }
}

DIL_TEST(QryLegacy, a_baseline_on_dils_own_versions_table)
{
    File f("own_fresh");
    const Q::Outcome m = qry::own::migrate(f.db);
    DIL_VERIFY(m.success && m.changes == 1);   // the table migrate() makes first does not count as the file's
    DIL_VERIFY(m.message.find("baseline") != std::string::npos);
    DIL_VERIFY(f.scalar("SELECT version FROM dil_versions WHERE id = 1") == 2);
}
