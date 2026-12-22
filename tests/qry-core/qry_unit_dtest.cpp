// The .qry layer's unit test -- dilc's output and the runtime
// that reads it, against tests/qry-core/qry_test.qry and qry_fk.qry.
//
// Nothing but SQLite is touched: an in-memory database per test, opened with
// the same options the apps use (foreign keys on). Covers the generated
// classes and their descriptors, required and optional properties, `require`,
// SQL assembled from holes, binds of every kind (an enum by its column's type,
// a list expanded to one mark a value), scalars, `changes` and `last_rowid`,
// failures classified, functions and collations the app registers,
// migrate() -- including the foreign-key-safe rebuild and the rollback of a
// migration that leaves a violation behind -- check_schema(), and the
// string-keyed registry with what it refuses.
//
//     .\tests\qry-core\qry-unit-dtest.ps1

#include "qry_test.qry.h"
#include "qry_fk.qry.h"

#include "dil/test/dil_test.h"

#include "sqlite3.h"

#include <string.h>

#include <ctype.h>

// Not `using namespace dil::sql`: the generated code lives in a namespace
// called `qry` and so does the runtime (dil::sql::qry).
namespace Q  = dil::sql::qry;
namespace sq = dil::sql;

namespace {

//-----------------------------------------------------------------------------
// What an app registers on its own connection
//-----------------------------------------------------------------------------

void fold_fn(sqlite3_context* ctx, int, sqlite3_value** v)
{
    const unsigned char* t = sqlite3_value_text(v[0]);
    std::string          s = t ? (const char*)t : "";
    for (char& c : s)
        c = (char)toupper((unsigned char)c);
    sqlite3_result_text(ctx, s.c_str(), (int)s.size(), SQLITE_TRANSIENT);
}

int reverse_cmp(void*, int an, const void* a, int bn, const void* b)
{
    const int n = an < bn ? an : bn;
    const int r = memcmp(a, b, (size_t)n);
    const int c = r != 0 ? r : an - bn;
    return -c;
}

// A database like the app's: foreign keys on, its functions registered.
bool open_db(sq::Database& db)
{
    sq::Options o;
    o.wal = false;
    if (!db.open(":memory:", o))
        return false;
    sqlite3_create_function(db.native(), "fold", 1, SQLITE_UTF8, nullptr, fold_fn, nullptr, nullptr);
    sqlite3_create_collation(db.native(), "reverse", SQLITE_UTF8, nullptr, reverse_cmp);
    return true;
}

int64_t one_int(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    return st.ok() && st.step() ? st.int64(0) : -1;
}

std::string one_text(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    return st.ok() && st.step() ? st.string(0) : "<none>";
}

// The library Database, migrated, with the two tables it only describes.
void make_library(sq::Database& db)
{
    VERIFY(open_db(db));
    const Q::Outcome m = qry::library::migrate(db);
    VERIFY2(m.success, m.summary());
    VERIFY(db.exec("CREATE TABLE users(id INTEGER PRIMARY KEY, name TEXT, bio TEXT)"));
    VERIFY(db.exec("CREATE TABLE legacy_log(id INTEGER PRIMARY KEY, line TEXT NOT NULL, n)"));
}

int64_t insert_post(sq::Database& db, const char* text, int64_t user)
{
    qry::PostsRepository::InsertPost q;
    q.set_text(text).set_userId(user);
    const auto r = q.run(db);
    return r.success && r.scalar ? *r.scalar : -1;
}

} // namespace

using namespace qry::PostsRepository;

//-----------------------------------------------------------------------------
// The generated classes and their descriptors
//-----------------------------------------------------------------------------

DIL_TEST(Qry, descriptors)
{
    COMPARE(std::string(qry::Ping::id()), "ping");
    COMPARE(std::string(qry::URLCache::id()), "urlCache");       // a whole leading acronym
    COMPARE(std::string(FirstPost::id()), "firstPost");           // the first letter
    COMPARE(std::string(InsertPost::id()), "insertPost");

    const Q::QueryDesc& d = FirstPost::desc();
    COMPARE(std::string(d.name), "FirstPost");
    COMPARE(std::string(d.group), "PostsRepository");
    COMPARE(std::string(d.database), "library");
    COMPARE((int)d.field_count, 4);
    COMPARE(std::string(d.fields[0].name), "userId");
    EXPECT(!d.fields[0].required);       // `: null`
    EXPECT(d.fields[0].omit);
    EXPECT(!d.fields[1].required);       // has a default
    COMPARE(std::string(d.fields[3].enum_name), "Order");
    EXPECT(d.checked);

    const Q::QueryDesc& ins = InsertPost::desc();
    EXPECT(ins.fields[0].required);      // no default
    EXPECT(!Free::desc().checked);       // `unchecked`
    EXPECT(qry::URLCache::desc().checked);
    COMPARE(std::string(qry::URLCache::desc().group), "");

    // What the registry holds, by id.
    EXPECT(Q::find_query("insertPost") == &ins);
    EXPECT(Q::find_query("ping") != nullptr);
    EXPECT(Q::find_query("fkParents") != nullptr);        // the other file's
    EXPECT(Q::find_query("nothing") == nullptr);
}

DIL_TEST(Qry, enums)
{
    COMPARE(std::string(qry::name_of(qry::Order::DESC)), "DESC");
    COMPARE((int)qry::Status::Open, 1);                    // `Open = 1`
    COMPARE((int)qry::Status::Closed, 2);                  // ...and the next one follows
    qry::Status s = qry::Status::Draft;
    EXPECT(qry::from_name("Closed", s));
    EXPECT(s == qry::Status::Closed);
    EXPECT(!qry::from_name("closed", s));
}

DIL_TEST(Qry, enum_holds_the_ends_of_int64)
{
    // Written so every compiler takes it, not as -9223372036854775808 (dilc
    // review 2026-11-04h; qry-unit-dtest.ps1 looks at the text too).
    static_assert((int64_t)qry::Extremes::Least == INT64_MIN, "Least is the least int64");
    static_assert((int64_t)qry::Extremes::Most == INT64_MAX, "Most is the greatest");
    qry::Extremes e = qry::Extremes::Most;
    EXPECT(qry::from_name("Least", e));
    EXPECT(e == qry::Extremes::Least);
}

//-----------------------------------------------------------------------------
// migrate() and check_schema()
//-----------------------------------------------------------------------------

DIL_TEST(Qry, migrate_runs_what_has_not_run)
{
    sq::Database db;
    VERIFY(open_db(db));

    Q::Outcome m = qry::library::migrate(db);
    VERIFY2(m.success, m.summary());
    COMPARE(m.changes, 2);                                    // both
    EXPECT(db.prepare("SELECT 1 FROM posts").ok());
    EXPECT(one_int(db, "SELECT version FROM dil_schema WHERE id = 1") == 2);   // `versions: table`
    COMPARE(db.user_version(), (int64_t)0);                   // and user_version was left alone

    m = qry::library::migrate(db);
    VERIFY2(m.success, m.summary());
    COMPARE(m.changes, 0);                                    // nothing new
    COMPARE(m.message, "up to date");
}

DIL_TEST(Qry, check_schema)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(qry::library::migrate(db).success);

    // The two described tables are not there yet.
    Q::CheckResult c = qry::library::check_schema(db);
    EXPECT(!c.success);
    COMPARE((int)c.failure, (int)Q::Failure::Schema);
    COMPARE((int)c.problems.size(), 2);
    EXPECT(c.problems[0].find("table users is missing") != std::string::npos);
    EXPECT(c.problems[1].find("table legacy_log is missing") != std::string::npos);

    VERIFY(db.exec("CREATE TABLE users(id INTEGER PRIMARY KEY, name TEXT, bio TEXT)"));
    VERIFY(db.exec("CREATE TABLE legacy_log(id INTEGER PRIMARY KEY, line TEXT NOT NULL, n)"));
    c = qry::library::check_schema(db);
    EXPECT2(c.success, c.message);

    // A column of another type, and one gone.
    VERIFY(db.exec("DROP TABLE users"));
    VERIFY(db.exec("CREATE TABLE users(id TEXT, name TEXT)"));
    c = qry::library::check_schema(db);
    EXPECT(!c.success);
    bool wrong_type = false, no_bio = false;
    for (const std::string& p : c.problems)
    {
        wrong_type = wrong_type || p.find("users.id is TEXT, and it is described as int") != std::string::npos;
        no_bio     = no_bio || p.find("table users has no column bio") != std::string::npos;
    }
    EXPECT(wrong_type);
    EXPECT(no_bio);

    // A function the app never registered, and a collation.
    sq::Database bare;
    VERIFY(bare.open(":memory:"));
    VERIFY(qry::library::migrate(bare).success);
    bare.exec("CREATE TABLE users(id INTEGER PRIMARY KEY, name TEXT, bio TEXT)");
    bare.exec("CREATE TABLE legacy_log(id INTEGER PRIMARY KEY, line TEXT NOT NULL, n)");
    c = qry::library::check_schema(bare);
    EXPECT(!c.success);
    bool no_fold = false, no_reverse = false;
    for (const std::string& p : c.problems)
    {
        no_fold    = no_fold || p.find("fold was never registered") != std::string::npos;
        no_reverse = no_reverse || p.find("collation reverse was never registered") != std::string::npos;
    }
    EXPECT(no_fold);
    EXPECT(no_reverse);
}

DIL_TEST(Qry, migrate_keeps_child_rows_through_a_table_rebuild)
{
    sq::Database db;
    VERIFY(open_db(db));

    // A database at version 1, with children: migration 2 rebuilds `parent`,
    // and DROP TABLE with foreign keys on would delete every child.
    VERIFY(db.exec("CREATE TABLE parent(id INTEGER PRIMARY KEY, name TEXT);"
                   "CREATE TABLE child(id INTEGER PRIMARY KEY, parent_id INTEGER NOT NULL "
                   "REFERENCES parent(id) ON DELETE CASCADE);"
                   "INSERT INTO parent VALUES (1, 'a'), (2, NULL);"
                   "INSERT INTO child VALUES (10, 1), (11, 1), (12, 2)"));
    VERIFY(db.set_user_version(1));
    COMPARE(one_int(db, "PRAGMA foreign_keys"), (int64_t)1);

    const Q::Outcome m = qry::fkdb::migrate(db);
    VERIFY2(m.success, m.summary());
    COMPARE(m.changes, 1);

    qry::FkChildren kc;
    qry::FkParents  kp;
    COMPARE(kc.run(db).scalar.value_or(-1), (int64_t)3);     // no cascade
    COMPARE(kp.run(db).scalar.value_or(-1), (int64_t)2);
    COMPARE(one_text(db, "SELECT name FROM parent WHERE id = 2"), "");   // the copy ran
    COMPARE(db.user_version(), (int64_t)2);
    COMPARE(one_int(db, "PRAGMA foreign_keys"), (int64_t)1);   // and they are back on
}

DIL_TEST(Qry, migrate_rolls_back_a_migration_that_adds_a_violation)
{
    sq::Database db;
    VERIFY(open_db(db));

    const Q::Outcome m = qry::badmig::migrate(db);
    EXPECT(!m.success);
    COMPARE((int)m.failure, (int)Q::Failure::Migration);
    EXPECT2(m.message.find("migration 2") != std::string::npos &&
                m.message.find("foreign-key violation") != std::string::npos,
            m.message);

    // Migration 1 stood; 2 did not, and left nothing behind.
    COMPARE(db.user_version(), (int64_t)1);
    COMPARE(one_int(db, "SELECT count(*) FROM c"), (int64_t)0);
    COMPARE(one_int(db, "PRAGMA foreign_keys"), (int64_t)1);
    EXPECT(!db.in_transaction());
}

DIL_TEST(Qry, migrate_is_not_locked_out_by_a_violation_already_there)
{
    sq::Database db;
    VERIFY(open_db(db));

    // A shared database that already has a dangling child. A migration that
    // adds none is fine; only the violations it adds count.
    VERIFY(db.exec("PRAGMA foreign_keys=OFF"));
    VERIFY(db.exec("CREATE TABLE parent(id INTEGER PRIMARY KEY, name TEXT);"
                   "CREATE TABLE child(id INTEGER PRIMARY KEY, parent_id INTEGER NOT NULL "
                   "REFERENCES parent(id) ON DELETE CASCADE);"
                   "INSERT INTO child VALUES (10, 404)"));
    VERIFY(db.set_user_version(1));
    VERIFY(db.exec("PRAGMA foreign_keys=ON"));

    const Q::Outcome m = qry::fkdb::migrate(db);
    EXPECT2(m.success, m.summary());
    COMPARE(db.user_version(), (int64_t)2);
}

DIL_TEST(Qry, migrate_refuses_a_transaction)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(db.begin());
    const Q::Outcome m = qry::fkdb::migrate(db);
    EXPECT(!m.success);
    COMPARE((int)m.failure, (int)Q::Failure::Migration);
    EXPECT(m.message.find("inside a transaction") != std::string::npos);
    EXPECT(db.rollback());
    EXPECT(qry::fkdb::migrate(db).success);   // and outside one it runs
}

// Framework review 2026-11-03d: a nested begin() is a savepoint, counted. A
// transaction SQLite ended under it (a ROLLBACK exec()'d, or one an I/O error
// rolls back by itself) left the count standing, so the next begin()'s commit()
// was a RELEASE of a savepoint that no longer existed: it failed, and the
// transaction stayed open, holding the write lock.
DIL_TEST(Qry, a_savepoint_count_outlived_by_its_transaction_is_dropped)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(db.exec("CREATE TABLE sp(x INTEGER)"));
    VERIFY(db.begin());           // BEGIN IMMEDIATE
    VERIFY(db.begin());           // SAVEPOINT dil_sp1
    VERIFY(db.exec("ROLLBACK"));  // the whole transaction, from under it
    EXPECT(!db.in_transaction());
    EXPECT(!db.commit());         // nothing is open to commit

    VERIFY(db.begin());
    VERIFY(db.exec("INSERT INTO sp VALUES (1)"));
    VERIFY2(db.commit(), db.error());
    EXPECT(!db.in_transaction());

    // And rollback() the same way round.
    VERIFY(db.begin());
    VERIFY(db.begin());
    VERIFY(db.exec("ROLLBACK"));
    db.rollback();
    VERIFY(db.begin());
    VERIFY(db.exec("INSERT INTO sp VALUES (2)"));
    VERIFY2(db.commit(), db.error());
    EXPECT(!db.in_transaction());
    sq::Statement n = db.prepare("SELECT count(*) FROM sp");
    VERIFY(n.step());
    COMPARE(n.int64(0), (int64_t)2);
}

//-----------------------------------------------------------------------------
// Running
//-----------------------------------------------------------------------------

DIL_TEST(Qry, insert_gives_a_scalar_changes_and_last_rowid)
{
    sq::Database db;
    make_library(db);

    InsertPost q;
    q.set_text("hello").set_userId(7);
    const InsertPost::Result r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.scalar.has_value());
    COMPARE(*r.scalar, (int64_t)1);          // RETURNING id
    COMPARE(r.changes, 1);
    COMPARE(r.last_rowid, (int64_t)1);
    COMPARE(r.sqlite_code, 0);

    EXPECT(insert_post(db, "again", 7) == 2);
    CountPosts count;
    COMPARE(count.run(db).scalar.value_or(-1), (int64_t)2);

    // A select changes nothing, and leaves no stale rowid behind it.
    const auto c = count.run(db);
    COMPARE(c.changes, 0);
    COMPARE(c.last_rowid, (int64_t)0);
    EXPECT(c.summary().find("ok") == 0);
}

DIL_TEST(Qry, a_required_property_never_set)
{
    sq::Database db;
    make_library(db);

    InsertPost q;
    q.set_text("x");
    const auto r = q.run(db);
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::MissingField);
    COMPARE(r.message, "insertPost: userId was never set");
    EXPECT(r.summary() == "missing field: insertPost: userId was never set");
    COMPARE(one_int(db, "SELECT count(*) FROM posts"), (int64_t)0);   // nothing ran
}

DIL_TEST(Qry, require_lines_in_order_before_the_connection_is_touched)
{
    sq::Database closed;                        // never opened: a Require needs no connection
    InsertPost   q;
    q.set_text("").set_userId(0);
    auto r = q.run(closed);
    COMPARE((int)r.failure, (int)Q::Failure::Require);
    COMPARE(r.message, "a post needs text");            // the first that fails

    q.set_text("ok");
    r = q.run(closed);
    COMPARE(r.message, "userId is out of range");       // `and` of two comparisons

    q.set_userId(1000001);
    COMPARE(q.run(closed).message, "userId is out of range");

    q.set_userId(5).set_text("forbidden");
    COMPARE(q.run(closed).message, "that text is not allowed");   // `not ( )`

    q.set_text("fine");
    r = q.run(closed);                                   // now it gets as far as the connection
    COMPARE((int)r.failure, (int)Q::Failure::NotOpen);

    // Int arithmetic in a `require` wraps rather than being undefined: at
    // INT64_MAX, `big + 1 < big`, `big * 2 == -2`, and -(INT64_MIN) is itself.
    WrapCheck w;
    w.set_big(INT64_MAX);
    COMPARE((int)w.run(closed).failure, (int)Q::Failure::NotOpen);   // past the require
    w.set_big(5);
    COMPARE((int)w.run(closed).failure, (int)Q::Failure::Require);

    // A `require` that came in through `use`.
    PostsOfUser p;
    COMPARE((int)p.run(closed).failure, (int)Q::Failure::MissingField);
    p.set_userId(0);
    COMPARE(p.run(closed).message, "userId must be positive");
}

DIL_TEST(Qry, holes_assemble_the_statement)
{
    sq::Database db;
    make_library(db);
    insert_post(db, "hello world", 7);
    insert_post(db, "second", 8);
    insert_post(db, "help", 8);

    FirstPost q;
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)1);            // no filter, ASC
    q.set_order(qry::Order::DESC);
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)3);            // ...DESC

    q.set_userId(8);
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)3);
    q.set_order(qry::Order::ASC);
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)2);

    q.set_search("x").set_pattern("hel%");                          // the second branch
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)3);
    q.unset_userId();                                               // an optional unset again
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)1);

    q.set_pattern("zzz%");
    const auto none = q.run(db);
    EXPECT(none.success);
    EXPECT(!none.scalar.has_value());                               // no row: empty, not an error
}

DIL_TEST(Qry, enums_bind_by_the_type_of_their_column)
{
    sq::Database db;
    make_library(db);
    insert_post(db, "a", 1);

    SetStatus s;
    s.set_postId(1).set_status(qry::Status::Closed);
    VERIFY2(s.run(db).success, "SetStatus");
    COMPARE(one_int(db, "SELECT status FROM posts WHERE id = 1"), (int64_t)2);
    COMPARE(one_text(db, "SELECT typeof(status) FROM posts WHERE id = 1"), "integer");

    SetState t;
    t.set_postId(1).set_status(qry::Status::Closed);
    VERIFY2(t.run(db).success, "SetState");
    COMPARE(one_text(db, "SELECT state FROM posts WHERE id = 1"), "Closed");   // the name

    CountWithStatus c;
    c.set_status(qry::Status::Closed);
    COMPARE(c.run(db).scalar.value_or(-1), (int64_t)1);
    c.set_status(qry::Status::Open);
    COMPARE(c.run(db).scalar.value_or(-1), (int64_t)0);

    // `{status:int}`, where the column cannot be seen through abs().
    CountWithStatusCast x;
    x.set_status(qry::Status::Closed);
    COMPARE(x.run(db).scalar.value_or(-1), (int64_t)1);
}

DIL_TEST(Qry, enums_by_position_and_through_aliases)
{
    sq::Database db;
    make_library(db);
    VERIFY(db.exec("INSERT INTO users(id, name) VALUES (7, 'ana')"));

    // One property, two columns: the int one and the text one.
    AddWithStatus a;
    a.set_text("x").set_userId(7).set_status(qry::Status::Closed);
    const auto r = a.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(one_int(db, "SELECT status FROM posts WHERE id = 1"), (int64_t)2);
    COMPARE(one_text(db, "SELECT state FROM posts WHERE id = 1"), "Closed");

    CountJoined j;
    j.set_status(qry::Status::Closed).set_state(qry::Status::Closed).set_name("ana");
    COMPARE(j.run(db).scalar.value_or(-1), (int64_t)1);
    j.set_status(qry::Status::Open);
    COMPARE(j.run(db).scalar.value_or(-1), (int64_t)0);
    j.set_status(qry::Status::Closed).set_state(qry::Status::Draft);
    COMPARE(j.run(db).scalar.value_or(-1), (int64_t)0);
}

DIL_TEST(Qry, lists_expand_to_a_mark_per_value)
{
    sq::Database db;
    make_library(db);
    for (int i = 0; i < 5; ++i)
        insert_post(db, "p", 1);

    PostsByIds q;
    q.set_ids({ 1, 2, 99 });
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)2);
    q.set_ids({});                                       // IN () is false
    const auto e = q.run(db);
    VERIFY2(e.success, e.summary());
    COMPARE(e.scalar.value_or(-1), (int64_t)0);
    q.set_ids({ 1, 2, 3, 4, 5 });
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)5);

    db.exec("UPDATE posts SET label = 'a' WHERE id = 1; UPDATE posts SET label = 'b' WHERE id = 2");
    PostsByLabels l;
    l.set_labels({ "a", "b", "c" });
    COMPARE(l.run(db).scalar.value_or(-1), (int64_t)2);

    // More than the limit on one statement's marks is SQLite's to refuse.
    std::vector<int64_t> many(40000, 1);
    q.set_ids(many);
    const auto big = q.run(db);
    EXPECT(!big.success);
    COMPARE((int)big.failure, (int)Q::Failure::Sql);
}

// A list's values are a mark each, so every length is another statement. A
// checked query's statement is pinned in the cache; pinned per length, 300
// lengths kept 300 prepared statements for as long as the connection lived
// (review 2026-11-02b). They are the cache's unpinned ones now, let go of
// past its cap.
DIL_TEST(Qry, list_lengths_do_not_pin_a_statement_each)
{
    sq::Database db;
    make_library(db);
    auto live = [&] {
        int n = 0;
        for (sqlite3_stmt* s = sqlite3_next_stmt(db.native(), nullptr); s; s = sqlite3_next_stmt(db.native(), s))
            ++n;
        return n;
    };
    PostsByIds q;
    q.set_ids({ 1 });
    VERIFY(q.run(db).success);
    const int before = live();
    for (int n = 2; n <= 300; ++n)
    {
        q.set_ids(std::vector<int64_t>((size_t)n, 1));
        VERIFY(q.run(db).success);
    }
    const int after = live();
    VERIFY2(after - before <= 40, ("statements alive: " + std::to_string(before) + " after one length, " +
                                   std::to_string(after) + " after 300").c_str());
}

DIL_TEST(Qry, an_unset_optional_binds_null_and_a_constraint_is_named)
{
    sq::Database db;
    make_library(db);
    insert_post(db, "a", 1);
    insert_post(db, "b", 1);

    SetLabel s;
    s.set_postId(1);                                      // label never set: NULL
    VERIFY2(s.run(db).success, "null label");
    s.set_label("x");
    VERIFY2(s.run(db).success, "first x");

    s.set_postId(2);
    const auto r = s.run(db);                             // UNIQUE
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::Constraint);
    COMPARE(r.sqlite_code, 19);
    EXPECT2(r.message.find("UNIQUE") != std::string::npos, r.message);
    COMPARE(r.changes, 0);
}

DIL_TEST(Qry, a_bound_limit_and_changes)
{
    sq::Database db;
    make_library(db);
    for (int i = 0; i < 4; ++i)
        insert_post(db, "p", 7);

    DeletePosts d;
    d.set_userId(7).set_count(3);
    const auto r = d.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 3);
    COMPARE(r.last_rowid, (int64_t)0);
    COMPARE(one_int(db, "SELECT count(*) FROM posts"), (int64_t)1);
}

DIL_TEST(Qry, the_apps_functions_and_collations)
{
    sq::Database db;
    make_library(db);
    insert_post(db, "hello", 1);

    Folded f;
    f.set_postId(1);
    const auto r = f.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.scalar.value_or("<none>"), "HELLO");

    db.exec("UPDATE posts SET label = 'apple'; ");
    insert_post(db, "b", 1);
    db.exec("UPDATE posts SET label = 'zebra' WHERE id = 2");
    LastLabel l;
    COMPARE(l.run(db).scalar.value_or("<none>"), "zebra");    // ORDER BY ... COLLATE reverse: last first
}

DIL_TEST(Qry, a_hole_nobody_can_list_is_written_by_the_app)
{
    sq::Database db;
    make_library(db);
    insert_post(db, "a", 7);
    insert_post(db, "b", 8);

    Free f;
    f.set_clause("user_id = 7");
    COMPARE(f.run(db).scalar.value_or(-1), (int64_t)1);

    f.set_clause("nonsense(");                             // the app's mistake, at run time
    const auto r = f.run(db);
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::Sql);
}

DIL_TEST(Qry, arithmetic_and_length_in_a_condition)
{
    sq::Database db;
    make_library(db);
    for (int i = 0; i < 6; ++i)
        insert_post(db, "p", 1);

    Limited q;
    q.set_ids({ 1, 2, 3, 4, 5, 6 });                        // 6 > 3 * 2 - 1
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)6);
    q.set_ids({ 1, 2 });
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)2);
    q.set_cap(1);
    COMPARE(q.run(db).scalar.value_or(-1), (int64_t)2);
}

DIL_TEST(Qry, reals_and_bools_bind)
{
    sq::Database db;
    make_library(db);
    Averaged a;
    const auto r = a.run(db);
    VERIFY2(r.success, r.summary());
    EXPECT_NEAR(r.scalar.value_or(-1), 1.0, 1e-9);           // 0.5 * 2
    a.set_ratio(1.25);
    EXPECT_NEAR(a.run(db).scalar.value_or(-1), 2.5, 1e-9);
}

DIL_TEST(Qry, not_open)
{
    sq::Database closed;
    qry::Ping p;
    const auto r = p.run(closed);
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::NotOpen);
    const auto m = qry::library::migrate(closed);
    COMPARE((int)m.failure, (int)Q::Failure::NotOpen);
    const auto c = qry::library::check_schema(closed);
    COMPARE((int)c.failure, (int)Q::Failure::NotOpen);
}

DIL_TEST(Qry, a_statement_sqlite_refuses_at_run_time)
{
    sq::Database db;
    VERIFY(open_db(db));                                     // not migrated: no `posts`
    CountPosts q;
    const auto r = q.run(db);
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::Sql);
    EXPECT2(r.message.find("no such table") != std::string::npos, r.message);
    EXPECT(r.sqlite_code != 0);
}

//-----------------------------------------------------------------------------
// The string-keyed registry
//-----------------------------------------------------------------------------

DIL_TEST(Qry, registry_runs_by_id)
{
    sq::Database db;
    make_library(db);

    Q::TextResult r = Q::run(db, "insertPost", { { "text", "viaregistry" }, { "userId", "5" } });
    VERIFY2(r.success, r.summary());
    COMPARE(r.text, "1");                        // the scalar, as text
    EXPECT(r.has_text);
    COMPARE(r.changes, 1);

    r = Q::run(db, "countPosts", {});
    COMPARE(r.text, "1");

    r = Q::run(db, "postsByIds", { { "ids", "1, 2,3" } });
    COMPARE(r.text, "1");
    r = Q::run(db, "postsByIds", { { "ids", "" } });
    COMPARE(r.text, "0");

    r = Q::run(db, "firstPost", { { "order", "DESC" }, { "userId", "5" } });
    COMPARE(r.text, "1");

    r = Q::run(db, "setStatus", { { "postId", "1" }, { "status", "Open" } });
    VERIFY2(r.success, r.summary());
    EXPECT(!r.has_text);                         // no `returns:`
    COMPARE(one_int(db, "SELECT status FROM posts WHERE id = 1"), (int64_t)1);

    r = Q::run(db, "averaged", { { "ratio", "0.25" }, { "flag", "false" } });
    COMPARE(r.text, "0.5");

    // What it refuses.
    r = Q::run(db, "nothing", {});
    COMPARE((int)r.failure, (int)Q::Failure::NoQuery);
    r = Q::run(db, "insertPost", { { "text", "x" }, { "nope", "1" } });
    COMPARE((int)r.failure, (int)Q::Failure::UnknownField);
    EXPECT(r.message.find("nope") != std::string::npos);
    r = Q::run(db, "insertPost", { { "text", "x" }, { "userId", "abc" } });
    COMPARE((int)r.failure, (int)Q::Failure::BadField);
    EXPECT2(r.message.find("userId is \"abc\", not an int") != std::string::npos, r.message);
    r = Q::run(db, "firstPost", { { "order", "SIDEWAYS" } });
    COMPARE((int)r.failure, (int)Q::Failure::BadField);
    r = Q::run(db, "averaged", { { "flag", "maybe" } });
    COMPARE((int)r.failure, (int)Q::Failure::BadField);
    r = Q::run(db, "insertPost", { { "text", "x" } });        // the typed class's own check
    COMPARE((int)r.failure, (int)Q::Failure::MissingField);
    r = Q::run(db, "insertPost", { { "text", "" }, { "userId", "3" } });
    COMPARE((int)r.failure, (int)Q::Failure::Require);
}

DIL_TEST(Qry, parsing)
{
    int64_t i = 0;
    EXPECT(Q::parse_int(" -12 ", i) && i == -12);
    EXPECT(!Q::parse_int("1.5", i));
    EXPECT(!Q::parse_int("", i));
    EXPECT(!Q::parse_int("99999999999999999999", i));
    double d = 0;
    EXPECT(Q::parse_real("2.5e1", d) && d == 25.0);
    EXPECT(!Q::parse_real("x", d));
    bool b = false;
    EXPECT(Q::parse_bool("TRUE", b) && b);
    EXPECT(Q::parse_bool("0", b) && !b);
    EXPECT(!Q::parse_bool("yes", b));
    std::vector<std::string> t;
    Q::parse_text_list("a,b\\,c,,d", t);
    COMPARE((int)t.size(), 4);
    COMPARE(t[1], "b,c");
    COMPARE(t[2], "");
    COMPARE(Q::real_text(3), "3.0");
    COMPARE(Q::real_text(0.5), "0.5");
}

DIL_TEST(Qry, assembly)
{
    Q::Assembly a;
    a.text("WHERE x = ");
    a.bind_int(std::optional<int64_t>(5));
    a.text(" AND y IN (");
    a.bind_ints(std::optional<std::vector<int64_t>>(std::vector<int64_t>{ 1, 2, 3 }));
    a.text(") AND z = ");
    a.bind_text(std::nullopt);
    COMPARE(a.sql(), "WHERE x = ?1 AND y IN (?2,?3,?4) AND z = ?5");
    COMPARE((int)a.bind_count(), 5);
    EXPECT(a.binds()[4].kind == Q::Assembly::Bind::Null);
    EXPECT(a.binds()[1].i == 1);

    // An empty list is a no-row subquery, not nothing: `IN ()` is a SQLite
    // extension, and the subquery form means the same empty set everywhere
    // (dilc review pass 2, 2026-10-18).
    Q::Assembly e;
    e.text("IN (");
    e.bind_ints(std::optional<std::vector<int64_t>>(std::vector<int64_t>{}));
    e.text(")");
    COMPARE(e.sql(), "IN (SELECT NULL WHERE 0)");

    COMPARE(Q::idiv(7, 0), (int64_t)0);
    COMPARE(Q::imod(7, 0), (int64_t)0);
    COMPARE(Q::idiv(7, 2), (int64_t)3);
}
