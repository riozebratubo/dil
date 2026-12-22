// Rows into entities -- dilc's output and the runtime that
// reads it, against tests/qry-core/qry_map.qry and qry_entities.h.
//
// An in-memory database per test, seeded by hand. Covers the four payload shapes
// (list, one, exists, changes); a struct dilc writes (its member types are
// checked with static_assert, so a wrong guess fails to compile); the app's
// struct and its class with setters; `map natural`, `natural camel`, explicit
// lines, `on null`, `via`, a quoted column; an integer and a by-name enum, a
// bool and a blob; a query mapped by name (unchecked, or with a `*` over a table
// with more columns than described); and the statement cache -- reused, bounded,
// released with the connection, private when a run is nested in another.
//
//     .\tests\qry-core\qry-map-dtest.ps1

#include "qry_map.qry.h"

#include "dil/test/dil_test.h"

#if !DIL_SQL_SYSTEM
#include "sqlite3.h"   // sqlite3_next_stmt(), on the bundled engine
#endif

#include <type_traits>

namespace Q  = dil::sql::qry;
namespace sq = dil::sql;

namespace {

bool open_db(sq::Database& db)
{
    sq::Options o;
    o.wal = false;
    if (!db.open(":memory:", o))
        return false;
    return qry::shop::migrate(db).success;
}

// Three items, two owners: the second item has NULL for everything that may be.
void seed(sq::Database& db)
{
    VERIFY(db.exec("INSERT INTO owners VALUES (1, 'Ann'), (2, 'Bob')"));
    VERIFY(db.exec("INSERT INTO items (id, title, user_id, level, kind, price, tags, done, note, data) VALUES "
                   "(1, 'Alpha', 1, 5, 'Film', 9.5, 'x,y', 1, 'note a', X'0102'), "
                   "(2, 'Beta', NULL, 0, 'Book', NULL, NULL, 0, NULL, NULL), "
                   "(3, 'Gamma', 2, 9, 'Film', 3.25, 'z', 0, '', NULL)"));
}

void make_legacy(sq::Database& db)
{
    // One column more than qry_map.qry describes, and it is in the middle of `*`.
    VERIFY(db.exec("CREATE TABLE legacy_log(id INTEGER PRIMARY KEY, extra TEXT, line TEXT NOT NULL, n)"));
    VERIFY(db.exec("INSERT INTO legacy_log VALUES (1, 'e1', 'first', 10), (2, 'e2', 'second', NULL)"));
}

// The prepared statements the connection holds right now: what the cache keeps.
int live_statements(sq::Database& db)
{
#if DIL_SQL_SYSTEM
    return sq::live_statements(db);   // Android's own engine: no sqlite3* to walk
#else
    int n = 0;
    for (sqlite3_stmt* s = sqlite3_next_stmt(db.native(), nullptr); s; s = sqlite3_next_stmt(db.native(), s))
        ++n;
    return n;
#endif
}

template <class A, class B>
constexpr bool same_v = std::is_same<A, B>::value;

} // namespace

//-----------------------------------------------------------------------------
// The shapes, over a struct dilc writes
//-----------------------------------------------------------------------------

DIL_TEST(QryMap, generated_struct_types_come_from_the_schema)
{
    using Row = qry::Items::ListGenerated::Row;
    // id: a primary key, so never NULL. title: NOT NULL. user_id and price may be.
    static_assert(same_v<decltype(Row::id), int64_t>, "id");
    static_assert(same_v<decltype(Row::title), std::string>, "title");
    static_assert(same_v<decltype(Row::user_id), std::optional<int64_t>>, "user_id");
    static_assert(same_v<decltype(Row::price), std::optional<double>>, "price");

    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListGenerated q;
    const auto                r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].id, (int64_t)1);
    COMPARE(r.rows[0].title, "Alpha");
    VERIFY(r.rows[0].user_id.has_value());
    COMPARE(*r.rows[0].user_id, (int64_t)1);
    COMPARE(*r.rows[0].price, 9.5);
    EXPECT(!r.rows[1].user_id.has_value());      // NULL is not 0
    EXPECT(!r.rows[1].price.has_value());
    COMPARE(r.rows[2].title, "Gamma");
    COMPARE(*r.rows[2].price, 3.25);
}

DIL_TEST(QryMap, one_gives_a_row_or_none)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::OneGenerated q;
    q.set_itemId(2);
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.row.has_value());
    COMPARE(r.row->id, (int64_t)2);
    COMPARE(r.row->title, "Beta");

    q.set_itemId(99);
    r = q.run(db);
    EXPECT2(r.success, r.summary());              // no row is not a failure
    EXPECT(!r.row.has_value());
}

DIL_TEST(QryMap, exists_and_changes)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::HasItem h;
    h.set_itemId(1);
    EXPECT(h.run(db).exists);
    h.set_itemId(42);
    const auto none = h.run(db);
    EXPECT2(none.success, none.summary());
    EXPECT(!none.exists);
    h.set_itemId(3);
    EXPECT(h.run(db).exists);                      // bound again: not last run's value

    qry::Items::Rename rn;
    rn.set_itemId(2).set_title("Beta 2");
    const auto c = rn.run(db);
    VERIFY2(c.success, c.summary());
    COMPARE(c.changes, 1);
    qry::Items::OneGenerated one;
    one.set_itemId(2);
    COMPARE(one.run(db).row->title, "Beta 2");

    rn.set_itemId(77);
    COMPARE(rn.run(db).changes, 0);               // matched nothing
}

DIL_TEST(QryMap, the_alias_says_the_type_of_an_expression)
{
    using Row = qry::Items::Summary::Row;
    static_assert(same_v<decltype(Row::n), int64_t>, "n:int");
    static_assert(same_v<decltype(Row::top), std::optional<double>>, "top:real?");
    static_assert(same_v<decltype(Row::first), std::optional<std::string>>, "first:string?");

    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::Summary q;
    const auto          r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.row.has_value());
    COMPARE(r.row->n, (int64_t)3);
    COMPARE(*r.row->top, 9.5);
    COMPARE(*r.row->first, "Alpha");

    // No rows to aggregate: max() is NULL, the optional is empty, count is 0.
    sq::Database empty;
    VERIFY(open_db(empty));
    const auto e = q.run(empty);
    VERIFY2(e.success, e.summary());
    COMPARE(e.row->n, (int64_t)0);
    EXPECT(!e.row->top.has_value());
    EXPECT(!e.row->first.has_value());
}

DIL_TEST(QryMap, a_left_join_makes_every_column_optional)
{
    using Row = qry::Items::Joined::Row;
    static_assert(same_v<decltype(Row::id), std::optional<int64_t>>, "id");
    static_assert(same_v<decltype(Row::name), std::optional<std::string>>, "name");

    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::Joined q;
    const auto         r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(*r.rows[0].name, "Ann");
    EXPECT(!r.rows[1].name.has_value());          // no owner
    COMPARE(*r.rows[2].name, "Bob");
}

//-----------------------------------------------------------------------------
// The app's own classes
//-----------------------------------------------------------------------------

DIL_TEST(QryMap, natural_mapping_reads_by_the_members_types)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListNative q;
    const auto             r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);

    const app::Item& a = r.rows[0];
    COMPARE(a.id, (int64_t)1);
    COMPARE(a.title, "Alpha");
    COMPARE(*a.user_id, (int64_t)1);
    EXPECT(a.level == app::Rank::Mid);            // an integer column into an enum
    EXPECT(a.kind == app::Kind::Film);            // a TEXT column into an enum, by name
    COMPARE(*a.price, 9.5);
    EXPECT(a.done);                               // an integer into a bool
    COMPARE(a.note, "note a");

    const app::Item& b = r.rows[1];
    EXPECT(!b.user_id.has_value());
    EXPECT(b.level == app::Rank::Low);
    EXPECT(b.kind == app::Kind::Book);
    EXPECT(!b.price.has_value());
    EXPECT(!b.done);
    COMPARE(b.note, "");                          // NULL into a std::string

    EXPECT(r.rows[2].level == app::Rank::High);
}

DIL_TEST(QryMap, an_enum_property_binds_in_a_query_that_returns_rows)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::WithLevel q;
    q.set_level(qry::Level::High);
    const auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.row.has_value());
    COMPARE(r.row->id, (int64_t)3);
}

DIL_TEST(QryMap, natural_camel_matches_the_camel_case_name)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListCamel q;
    const auto            r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(*r.rows[0].userId, (int64_t)1);        // user_id -> userId
    EXPECT(!r.rows[1].userId.has_value());
    EXPECT(r.rows[0].done);
}

DIL_TEST(QryMap, explicit_lines_rename_default_and_convert)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListMapped q;
    const auto             r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);

    COMPARE(r.rows[0].id, (int64_t)1);             // `map natural` still did this one
    COMPARE(r.rows[0].heading, "Alpha");           // title -> heading
    COMPARE(r.rows[0].owner, (int64_t)1);
    COMPARE(r.rows[0].note, "note a");
    VERIFY(r.rows[0].tags.size() == 2);            // via app::TagsCodec
    COMPARE(r.rows[0].tags[0], "x");
    COMPARE(r.rows[0].tags[1], "y");

    COMPARE(r.rows[1].owner, (int64_t)-1);         // user_id NULL, `on null -1`
    COMPARE(r.rows[1].note, "none");               // note NULL, `on null "none"`
    EXPECT(r.rows[1].tags.empty());                // NULL -> "" -> no tags

    COMPARE(r.rows[2].note, "");                   // an empty string is not NULL
    VERIFY(r.rows[2].tags.size() == 1);
    COMPARE(r.rows[2].tags[0], "z");
}

DIL_TEST(QryMap, a_used_block_brings_its_entity_and_lines)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::UsesHeading q;
    const auto              r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[1].id, (int64_t)2);
    COMPARE(r.rows[1].heading, "Beta");
}

DIL_TEST(QryMap, a_quoted_column_name_is_mapped)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::QuotedColumn q;
    const auto               r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[2].heading, "Gamma");
    COMPARE(r.rows[2].id, (int64_t)3);
}

DIL_TEST(QryMap, a_blob_column_reads_into_bytes)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListBlobs q;
    const auto            r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 1);
    VERIFY(r.rows[0].data.size() == 2);
    COMPARE((int)r.rows[0].data[0], 1);
    COMPARE((int)r.rows[0].data[1], 2);
}

DIL_TEST(QryMap, a_class_with_setters_is_filled_through_them)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Owners::ListOwners q;                     // the group's entity
    const auto              r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].id(), (int64_t)1);
    COMPARE(r.rows[0].name(), "Ann");
    COMPARE(r.rows[1].name(), "Bob");

    // The group's entity is a default: a query of the group that returns no
    // rows ignores it.
    qry::Owners::InsertOwner ins;
    ins.set_name("Cy");
    const auto c = ins.run(db);
    VERIFY2(c.success, c.summary());
    COMPARE(c.changes, 1);
    COMPARE(q.run(db).rows.size(), (size_t)3);
}

//-----------------------------------------------------------------------------
// Mapped by name
//-----------------------------------------------------------------------------

DIL_TEST(QryMap, an_unchecked_query_maps_the_columns_it_returns)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListFree q;
    q.set_clause("price IS NOT NULL");
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].id, (int64_t)1);
    COMPARE(r.rows[0].title, "Alpha");
    COMPARE(*r.rows[0].price, 9.5);
    EXPECT(r.rows[0].level == app::Rank::Low);     // not a column of this query: left as it was
    COMPARE(r.rows[1].id, (int64_t)3);

    q.set_clause("id = 2");
    r = q.run(db);
    VERIFY(r.rows.size() == 1);
    EXPECT(!r.rows[0].price.has_value());
}

DIL_TEST(QryMap, a_hole_that_picks_the_columns_is_mapped_by_name_each_time)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListPicked q;
    q.set_columns("id, title");
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].id, (int64_t)1);
    COMPARE(r.rows[0].title, "Alpha");
    EXPECT(!r.rows[0].price.has_value());

    q.set_columns("title, price, id");             // another order: another statement, another plan
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.rows[2].id, (int64_t)3);
    COMPARE(r.rows[2].title, "Gamma");
    COMPARE(*r.rows[2].price, 3.25);

    q.set_columns("id AS ID, title AS Title");    // column names are not case-sensitive
    r = q.run(db);
    COMPARE(r.rows[1].title, "Beta");

    q.set_columns("id, nothing_here");             // the statement fails, and says so
    r = q.run(db);
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::Sql);
    EXPECT(r.rows.empty());
}

DIL_TEST(QryMap, a_rename_holds_when_the_order_changes)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListReordered q;
    const auto                r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].heading, "Alpha");
    COMPARE(r.rows[0].id, (int64_t)1);
}

DIL_TEST(QryMap, the_later_map_line_wins_a_member)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    // `title -> heading` then `note -> heading`: the note wins, though the
    // title column is the one that comes later in the row.
    qry::Items::LaterWins fixed;
    auto                  a = fixed.run(db);
    VERIFY2(a.success, a.summary());
    VERIFY(a.rows.size() == 3);
    COMPARE(a.rows[0].heading, "note a");
    COMPARE(a.rows[1].heading, "");           // note is NULL: still the note's, not the title's

    qry::Items::LaterWinsByName by_name;
    auto                        b = by_name.run(db);
    VERIFY2(b.success, b.summary());
    VERIFY(b.rows.size() == 3);
    COMPARE(b.rows[0].heading, "note a");
    COMPARE(b.rows[1].heading, "");
}

DIL_TEST(QryMap, an_alias_a_map_line_names_is_mapped_in_an_unchecked_query)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::Aliased q;
    const auto          r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].id, (int64_t)1);
    COMPARE(r.rows[2].heading, "Gamma");
}

DIL_TEST(QryMap, a_star_over_a_table_with_more_columns_than_described)
{
    // qry_map.qry describes legacy_log as (id, line); this one also has `extra`
    // between them, and `n`. A position-based mapping would read `extra` as the
    // line.
    using Row = qry::Legacy::LegacyGenerated::Row;
    static_assert(same_v<decltype(Row::id), int64_t>, "id");
    static_assert(same_v<decltype(Row::line), std::string>, "line");

    sq::Database db;
    VERIFY(open_db(db));
    make_legacy(db);

    qry::Legacy::LegacyNative native;
    auto                      a = native.run(db);
    VERIFY2(a.success, a.summary());
    VERIFY(a.rows.size() == 2);
    COMPARE(a.rows[0].line, "first");
    COMPARE(a.rows[1].line, "second");

    qry::Legacy::LegacyGenerated gen;
    auto                         g = gen.run(db);
    VERIFY2(g.success, g.summary());
    VERIFY(g.rows.size() == 2);
    COMPARE(g.rows[0].id, (int64_t)1);
    COMPARE(g.rows[1].line, "second");

    qry::Legacy::LegacyFixed fixed;                // named columns: by position, and right
    auto                     f = fixed.run(db);
    VERIFY2(f.success, f.summary());
    COMPARE(f.rows[0].line, "first");
}

DIL_TEST(QryMap, a_column_count_that_is_not_the_built_one_is_a_failure)
{
    sq::Database db;
    VERIFY(open_db(db));

    Q::Assembly a;
    a.text("SELECT 1, 2");
    Q::Outcome  o;
    const Q::Clock clk;
    Q::Run      run(db, a, o, clk, false, nullptr);
    VERIFY(run.ok());
    EXPECT(run.expect_columns(2));
    EXPECT(!run.expect_columns(3));
    COMPARE((int)o.failure, (int)Q::Failure::BadColumn);
    EXPECT(o.message.find("returns 2 column(s)") != std::string::npos);
    EXPECT(!run.step());                           // and it is over
}

//-----------------------------------------------------------------------------
// The statement cache
//-----------------------------------------------------------------------------

DIL_TEST(QryMap, a_checked_statement_is_prepared_once)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);
    COMPARE(live_statements(db), 0);

    qry::Items::OneGenerated q;
    q.set_itemId(1);
    VERIFY(q.run(db).success);
    COMPARE(live_statements(db), 1);               // kept
    q.set_itemId(2);
    COMPARE(q.run(db).row->title, "Beta");         // reused, with the new value bound
    q.set_itemId(3);
    COMPARE(q.run(db).row->title, "Gamma");
    COMPARE(live_statements(db), 1);               // not one a run
}

DIL_TEST(QryMap, a_release_leaves_no_lock_and_no_stale_binding)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    // `one` stops at the first row, leaving the statement mid-way: the next
    // writer must not be blocked by it.
    qry::Items::ListGenerated all;
    qry::Items::OneGenerated  one;
    one.set_itemId(1);
    VERIFY(one.run(db).success);
    VERIFY(all.run(db).success);
    VERIFY(db.exec("DELETE FROM items WHERE id = 3"));
    COMPARE(all.run(db).rows.size(), (size_t)2);

    // An optional left unset binds NULL, not what the run before it bound.
    qry::Items::WithLevel w;
    w.set_level(qry::Level::Mid);
    COMPARE(w.run(db).row->id, (int64_t)1);
}

DIL_TEST(QryMap, unchecked_statements_are_kept_up_to_a_cap)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListFree q;
    for (int i = 0; i < 100; ++i)
    {
        q.set_clause("id = " + std::to_string(i % 4) + " AND " + std::to_string(i) + " = " + std::to_string(i));
        const auto r = q.run(db);
        VERIFY2(r.success, r.summary());
    }
    const int live = live_statements(db);
    EXPECT2(live >= 1 && live <= 32, "live statements: " + std::to_string(live));

    // The most recent are still there: running the last text again adds none.
    const int before = live_statements(db);
    q.run(db);
    COMPARE(live_statements(db), before);
}

DIL_TEST(QryMap, the_cache_goes_with_the_connection)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Items::ListNative q;
    VERIFY(q.run(db).success);
    COMPARE(live_statements(db), 1);

    // A moved Database keeps its statements and uses them.
    sq::Database moved = std::move(db);
    VERIFY(q.run(moved).success);
    COMPARE(live_statements(moved), 1);

    moved.close();                                 // finalizes them first: no crash, no leak
    EXPECT(!q.run(moved).success);                 // not open is a failure, not a crash

    // And a connection opened afterwards starts clean.
    VERIFY(moved.open(":memory:"));
    VERIFY(qry::shop::migrate(moved).success);
    COMPARE(live_statements(moved), 0);
    seed(moved);
    VERIFY(q.run(moved).success);
}

DIL_TEST(QryMap, a_nested_run_of_the_same_query_gets_a_statement_of_its_own)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    int  depth = 0;
    int  nested_rows = 0;
    bool nested_ok = false;
    app::nested_hook() = [&] {
        if (depth++ > 0)
            return;                                // only the first row nests
        qry::Items::Reentrant inner;
        const auto            r = inner.run(db);   // the same statement, mid-run above
        nested_ok   = r.success;
        nested_rows = (int)r.rows.size();
    };

    qry::Items::Reentrant q;
    const auto            r = q.run(db);
    app::nested_hook()      = nullptr;
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].title, "Alpha!");
    COMPARE(r.rows[2].title, "Gamma!");
    EXPECT(nested_ok);
    COMPARE(nested_rows, 3);
}

//-----------------------------------------------------------------------------
// The registry
//-----------------------------------------------------------------------------

DIL_TEST(QryMap, the_registry_reports_rows)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    Q::TextResult t = Q::run(db, "listGenerated", {});
    VERIFY2(t.success, t.summary());
    COMPARE(t.row_count, (int64_t)3);

    t = Q::run(db, "oneGenerated", { { "itemId", "2" } });
    VERIFY2(t.success, t.summary());
    COMPARE(t.row_count, (int64_t)1);
    t = Q::run(db, "oneGenerated", { { "itemId", "200" } });
    COMPARE(t.row_count, (int64_t)0);

    t = Q::run(db, "hasItem", { { "itemId", "1" } });
    EXPECT(t.exists);
    t = Q::run(db, "hasItem", { { "itemId", "100" } });
    EXPECT(!t.exists);

    t = Q::run(db, "rename", { { "itemId", "1" }, { "title", "Renamed" } });
    VERIFY2(t.success, t.summary());
    COMPARE(t.changes, 1);
}

DIL_TEST(QryMap, descriptors_say_whether_a_query_was_checked)
{
    EXPECT(qry::Items::ListGenerated::desc().checked);
    EXPECT(qry::Items::ListNative::desc().checked);
    EXPECT(qry::Legacy::LegacyNative::desc().checked);   // prepared, though mapped by name
    EXPECT(!qry::Items::ListFree::desc().checked);
    EXPECT(!qry::Items::ListPicked::desc().checked);
}
