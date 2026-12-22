// Rows straight into the app's own types, against
// tests/qry-entities/qry_entities.qry.
//
//     .\tests\qry-entities\qry-entities-dtest.ps1

#include "qry_entities.qry.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <stdio.h>

#include <map>
#include <memory>
#include <type_traits>

namespace Q  = dil::sql::qry;
namespace sq = dil::sql;
namespace A  = qry::Accessors;

namespace {

struct Db
{
    sq::Database db;

    Db()
    {
        db.open(":memory:");
        qry::ent::migrate(db);
    }

    void exec(const char* sql) { db.exec(sql); }
};

void seed(Db& t)
{
    t.exec("INSERT INTO people(id, title, user_id, is_done, note) VALUES "
           "(1, 'Ann', 7, 1, 'first'), (2, 'Bob', NULL, 0, 'second')");
}

} // namespace

//---- E1: accessors ------------------------------------------------------------

DIL_TEST(QryEntities, camel_setters_are_found_from_snake_columns)
{
    Db t;
    seed(t);
    auto r = A::ReadSetterOnly().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE((int)r.rows.size(), 2);
    COMPARE(r.rows[0].peekId(), (int64_t)1);
    COMPARE(r.rows[0].peekTitle(), std::string("Ann"));
    COMPARE(r.rows[0].peekUserId(), 7);
    COMPARE(r.rows[0].peekIsDone(), true);
    COMPARE(r.rows[1].peekUserId(), 0);   // NULL into a plain int: its zero
    COMPARE(r.rows[1].peekIsDone(), false);
}

DIL_TEST(QryEntities, camel_setters_are_found_by_name_too)
{
    Db t;
    seed(t);
    auto r = A::ReadSetterOnlyStar().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE((int)r.rows.size(), 2);
    COMPARE(r.rows[0].peekUserId(), 7);
    COMPARE(r.rows[0].peekIsDone(), true);
    COMPARE(r.rows[1].peekTitle(), std::string("Bob"));
}

DIL_TEST(QryEntities, an_explicit_line_reaches_the_camel_setter)
{
    Db t;
    seed(t);
    auto r = A::ReadNoteAsTitle().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.rows[0].peekTitle(), std::string("first"));
    COMPARE(r.rows[1].peekTitle(), std::string("second"));
}

DIL_TEST(QryEntities, writes_read_lower_camel_and_get_getters)
{
    Db t;
    ents::GetterOnly g;
    g.t = "Cy";
    g.u = 9;
    g.d = true;
    auto w = A::AddFromGetters().run(t.db, g);
    VERIFY2(w.success, w.summary().c_str());
    VERIFY(g.id != 0);   // the new key, back into the public field
    auto r = qry::Styled::ReadCamel().run(t.db);
    COMPARE((int)r.rows.size(), 1);
    COMPARE(r.rows[0].id(), g.id);
    COMPARE(r.rows[0].title(), std::string("Cy"));
    COMPARE(r.rows[0].userId().value_or(-1), (int64_t)9);
    COMPARE(r.rows[0].isDone(), true);
}

DIL_TEST(QryEntities, a_camel_case_class_reads_and_writes_every_kind)
{
    Db t;
    ents::CamelStyle p;
    p.setTitle("Dee");
    p.setUserId(3);
    p.setNote("n1");
    auto w = qry::Styled::AddCamel().run(t.db, p);
    VERIFY2(w.success, w.summary().c_str());
    VERIFY(p.id() != 0);   // setId() got the new key

    auto one = qry::Styled::ReadCamelOne().set_id(p.id()).run(t.db);
    VERIFY2(one.success && one.row, one.summary().c_str());
    COMPARE(one.row->title(), std::string("Dee"));
    COMPARE(one.row->getNote(), std::string("n1"));
    COMPARE(one.row->userId().value_or(-1), (int64_t)3);

    p.setTitle("Dee2");
    p.setIsDone(true);
    auto u = qry::Styled::UpdateCamel().run(t.db, p);
    VERIFY2(u.success && u.changes == 1, u.summary().c_str());
    one = qry::Styled::ReadCamelOne().set_id(p.id()).run(t.db);
    COMPARE(one.row->title(), std::string("Dee2"));
    COMPARE(one.row->isDone(), true);

    p.setNote("n2");
    auto up = qry::Styled::UpsertCamel().run(t.db, p);
    VERIFY2(up.success, up.summary().c_str());
    one = qry::Styled::ReadCamelOne().set_id(p.id()).run(t.db);
    COMPARE(one.row->getNote(), std::string("n2"));

    auto d = qry::Styled::DeleteCamel().run(t.db, p);
    VERIFY2(d.success && d.changes == 1, d.summary().c_str());
    COMPARE((int)qry::Styled::ReadCamel().run(t.db).rows.size(), 0);
}

DIL_TEST(QryEntities, require_reads_through_the_getter)
{
    Db t;
    ents::CamelStyle p;   // no title
    auto w = qry::Styled::AddCamel().run(t.db, p);
    VERIFY(!w.success);
    COMPARE(w.failure, Q::Failure::Require);

    std::vector<ents::CamelStyle> many(2);
    many[0].setTitle("a");
    many[0].setUserId(1);
    many[1].setTitle("b");   // no user: userId() is empty
    auto m = qry::Styled::AddCamelMany().run(t.db, many);
    VERIFY(!m.success);
    COMPARE(m.failure, Q::Failure::Require);
    many[1].setUserId(2);
    m = qry::Styled::AddCamelMany().run(t.db, many);
    VERIFY2(m.success && m.changes == 2, m.summary().c_str());
}

DIL_TEST(QryEntities, a_member_bind_reads_through_the_getter)
{
    Db t;
    seed(t);
    ents::CamelStyle p;
    p.setUserId(7);
    p.setIsDone(false);
    auto u = qry::Styled::MarkSameUser().run(t.db, p);
    VERIFY2(u.success && u.changes == 1, u.summary().c_str());
    auto r = qry::Styled::ReadCamel().run(t.db);
    COMPARE(r.rows[0].isDone(), false);
}

//---- E2: the set order ----------------------------------------------------------

namespace {

std::string joined(const std::vector<std::string>& v)
{
    std::string s;
    for (const std::string& x : v)
        s += (s.empty() ? "" : ",") + x;
    return s;
}

} // namespace

DIL_TEST(QryEntities, natural_by_column_then_explicit_as_written_by_position)
{
    Db t;
    seed(t);
    auto r = qry::Order::ByPosition().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(joined(r.rows[0].calls), std::string("id,user_id,note,is_done,title"));
}

DIL_TEST(QryEntities, natural_by_column_then_explicit_as_written_by_name)
{
    Db t;
    seed(t);
    auto r = qry::Order::ByName().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(joined(r.rows[0].calls), std::string("id,user_id,note,is_done,title"));
    // The plan is kept with the statement: the second run is in the same order.
    r = qry::Order::ByName().run(t.db);
    COMPARE(joined(r.rows[1].calls), std::string("id,user_id,note,is_done,title"));
}

DIL_TEST(QryEntities, a_setter_that_resets_others_runs_first)
{
    Db t;
    t.exec("INSERT INTO profiles(id, time_stop, energy, profile) VALUES (1, 540, 12.5, 'T0;F0')");
    auto a = qry::Order::ProfileFirst().run(t.db);
    VERIFY2(a.success, a.summary().c_str());
    COMPARE(a.rows[0].getProfile(), std::string("T0;F0"));
    COMPARE(a.rows[0].getTimeStop(), (unsigned long)540);
    COMPARE(a.rows[0].getEnergy(), 12.5);
    auto b = qry::Order::ProfileFirstByName().run(t.db);
    VERIFY2(b.success, b.summary().c_str());
    COMPARE(b.rows[0].getTimeStop(), (unsigned long)540);
    COMPARE(b.rows[0].getEnergy(), 12.5);
}

//---- E3: boxed ----------------------------------------------------------------------

namespace B = qry::Boxed;
using Box   = std::unique_ptr<ents::CamelStyle>;

namespace {

Box person(const char* title, int64_t user)
{
    Box p = std::make_unique<ents::CamelStyle>();
    p->setTitle(title);
    p->setUserId(user);
    return p;
}

} // namespace

DIL_TEST(QryEntities, boxed_rows_are_unique_ptrs_by_position_and_by_name)
{
    Db t;
    seed(t);
    B::ListBoxed::Result r = B::ListBoxed().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    static_assert(std::is_same_v<decltype(r.rows), std::vector<Box>>, "rows are boxed");
    COMPARE((int)r.rows.size(), 2);
    VERIFY(r.rows[0] && r.rows[1]);
    COMPARE(r.rows[0]->title(), std::string("Ann"));
    COMPARE(r.row_count, (int64_t)2);

    auto n = B::ListBoxedByName().run(t.db);
    VERIFY2(n.success, n.summary().c_str());
    COMPARE(n.rows[1]->getNote(), std::string("second"));

    auto s = B::SelectBoxed().run(t.db);
    VERIFY2(s.success && s.rows.size() == 2, s.summary().c_str());
    COMPARE(s.rows[0]->userId().value_or(-1), (int64_t)7);
}

DIL_TEST(QryEntities, boxed_one_is_a_unique_ptr_null_for_no_row)
{
    Db t;
    seed(t);
    auto r = B::OneBoxed().set_id(2).run(t.db);
    static_assert(std::is_same_v<decltype(r.row), Box>, "row is boxed");
    VERIFY2(r.success && r.row, r.summary().c_str());
    COMPARE(r.row->title(), std::string("Bob"));
    COMPARE(r.row_count, (int64_t)1);
    auto none = B::OneBoxed().set_id(99).run(t.db);
    VERIFY(none.success);
    VERIFY(!none.row);
    COMPARE(none.row_count, (int64_t)0);
}

DIL_TEST(QryEntities, boxed_instances_of_every_kind)
{
    Db t;
    Box one = person("solo", 1);
    auto w = B::AddOne().run(t.db, *one);   // `instance:` is still a T&
    VERIFY2(w.success, w.summary().c_str());
    VERIFY(one->id() != 0);

    std::vector<Box> many;
    many.push_back(person("a", 2));
    many.push_back(person("b", 3));
    auto m = B::AddMany().run(t.db, many);
    VERIFY2(m.success && m.changes == 2, m.summary().c_str());
    VERIFY(many[0]->id() != 0 && many[1]->id() != 0);   // new keys, into the boxed rows

    many[0]->setTitle("a2");
    many[1]->setTitle("b2");
    auto u = B::UpdateMany().run(t.db, many);
    VERIFY2(u.success && u.changes == 2, u.summary().c_str());

    many[0]->setNote("up");
    auto up = B::UpsertMany().run(t.db, many);
    VERIFY2(up.success, up.summary().c_str());

    auto mk = B::MarkMany().run(t.db, many);
    VERIFY2(mk.success && mk.changes == 2, mk.summary().c_str());

    auto all = B::ListBoxed().run(t.db);
    COMPARE((int)all.rows.size(), 3);
    COMPARE(all.rows[1]->title(), std::string("a2"));
    COMPARE(all.rows[1]->getNote(), std::string("up"));
    COMPARE(all.rows[1]->isDone(), true);
    COMPARE(all.rows[0]->isDone(), false);

    auto d = B::DeleteMany().run(t.db, many);
    VERIFY2(d.success && d.changes == 2, d.summary().c_str());
    COMPARE((int)B::ListBoxed().run(t.db).rows.size(), 1);
}

DIL_TEST(QryEntities, a_null_boxed_row_fails_before_anything_is_written)
{
    Db t;
    std::vector<Box> many;
    many.push_back(person("a", 2));
    many.push_back(nullptr);
    auto m = B::AddMany().run(t.db, many);
    VERIFY(!m.success);
    COMPARE(m.failure, Q::Failure::Instance);
    VERIFY2(m.message.find("row 1 is null") != std::string::npos, m.message.c_str());
    COMPARE((int)B::ListBoxed().run(t.db).rows.size(), 0);

    // require still names the row of a boxed batch
    many[1] = person("", 3);
    m = B::AddMany().run(t.db, many);
    COMPARE(m.failure, Q::Failure::Require);
}

DIL_TEST(QryEntities, returning_on_a_boxed_entity_gives_a_boxed_row)
{
    Db t;
    ents::CamelStyle p;
    p.setTitle("ret");
    auto r = B::AddReturning().run(t.db, p);
    VERIFY2(r.success && r.row, r.summary().c_str());
    static_assert(std::is_same_v<decltype(r.row), Box>, "returning row is boxed");
    COMPARE(r.row->title(), std::string("ret"));
    VERIFY(r.row->id() != 0);
}

DIL_TEST(QryEntities, run_async_hands_the_boxed_rows_over)
{
    const char* path = "build/qry-entities-test/async.db";
    Q::release_connections(path);
    remove(path);
    {
        sq::Database db;
        db.open(path);
        qry::ent::migrate(db);
        db.exec("INSERT INTO people(id, title) VALUES (1, 'x'), (2, 'y')");

        std::vector<Box> taken;
        bool             called = false;
        B::ListBoxed().run_async(db, [&](B::ListBoxed::Result& r) {
            taken  = std::move(r.rows);   // ownership taken on the frame thread
            called = true;
        });
        DIL_TRY_VERIFY(called);
        COMPARE((int)taken.size(), 2);
        COMPARE(taken[1]->title(), std::string("y"));

        // Boxed rows moved into a write on the worker.
        std::vector<Box> more;
        more.push_back(person("z", 1));
        bool wrote = false;
        B::AddMany().run_async(db, std::move(more), [&](const B::AddMany::Result& r) {
            wrote = r.success && r.changes == 1;
        });
        DIL_TRY_VERIFY(wrote);
        db.close();
    }
    Q::release_connections(path);
    remove(path);
}

//---- E4: list T and map K -> V -----------------------------------------------------

namespace V = qry::Values;

DIL_TEST(QryEntities, list_t_reads_the_first_column)
{
    Db t;
    seed(t);
    auto ids = V::Ids().run(t.db);
    VERIFY2(ids.success, ids.summary().c_str());
    static_assert(std::is_same_v<decltype(ids.values), std::vector<int64_t>>, "list int");
    COMPARE((int)ids.values.size(), 2);
    COMPARE(ids.values[1], (int64_t)2);
    COMPARE(ids.row_count, (int64_t)2);

    auto users = V::Users().run(t.db);
    static_assert(std::is_same_v<decltype(users.values), std::vector<std::optional<int64_t>>>, "list int?");
    COMPARE(users.values[0].value_or(-1), (int64_t)7);
    VERIFY(!users.values[1].has_value());   // NULL: empty

    auto zero = V::UsersZero().run(t.db);
    COMPARE(zero.values[1], (int64_t)0);    // NULL: the type's zero

    auto titles = V::Titles().run(t.db);
    static_assert(std::is_same_v<decltype(titles.values), std::vector<std::string>>, "list string");
    COMPARE(titles.values[0], std::string("Ann"));

    auto dones = V::Dones().run(t.db);
    static_assert(std::is_same_v<decltype(dones.values), std::vector<bool>>, "list bool");
    COMPARE((bool)dones.values[0], true);
    COMPARE((bool)dones.values[1], false);

    t.exec("INSERT INTO profiles(id, energy) VALUES (1, 2.5), (2, NULL)");
    auto en = V::Energies().run(t.db);
    static_assert(std::is_same_v<decltype(en.values), std::vector<double>>, "list real");
    COMPARE(en.values[0], 2.5);
    COMPARE(en.values[1], 0.0);

    auto blobs = V::Blobs().run(t.db);
    static_assert(std::is_same_v<decltype(blobs.values), std::vector<std::vector<uint8_t>>>, "list bytes");
    COMPARE((int)blobs.values.size(), 2);
    COMPARE((int)blobs.values[0].size(), 2);
    COMPARE((int)blobs.values[1][0], 3);
}

DIL_TEST(QryEntities, map_k_v_reads_the_first_two_columns)
{
    Db t;
    seed(t);
    t.exec("INSERT INTO settings(key, value) VALUES ('theme', 'dark'), ('lang', NULL)");
    auto s = V::Settings().run(t.db);
    VERIFY2(s.success, s.summary().c_str());
    static_assert(std::is_same_v<decltype(s.values), std::map<std::string, std::string>>, "map");
    COMPARE((int)s.values.size(), 2);
    COMPARE(s.values["theme"], std::string("dark"));
    COMPARE(s.values["lang"], std::string(""));
    COMPARE(s.row_count, (int64_t)2);

    auto o = V::SettingsOpt().run(t.db);
    static_assert(std::is_same_v<decltype(o.values), std::map<std::string, std::optional<std::string>>>, "V?");
    VERIFY(!o.values["lang"].has_value());
    COMPARE(o.values["theme"].value_or(""), std::string("dark"));

    auto b = V::IdToDone().set_above(1).run(t.db);
    static_assert(std::is_same_v<decltype(b.values), std::map<int64_t, bool>>, "map int -> bool");
    COMPARE((int)b.values.size(), 1);
    COMPARE(b.values[2], false);
}

DIL_TEST(QryEntities, a_key_twice_keeps_the_last_rows_value)
{
    Db t;
    t.exec("INSERT INTO people(id, title) VALUES (1, 'dup'), (2, 'other'), (3, 'dup')");
    auto m = V::TitleToId().run(t.db);
    VERIFY2(m.success, m.summary().c_str());
    COMPARE((int)m.values.size(), 2);
    COMPARE(m.values["dup"], (int64_t)3);
    COMPARE(m.row_count, (int64_t)3);   // rows, not keys
}

DIL_TEST(QryEntities, unchecked_values_count_the_columns_when_run)
{
    Db t;
    seed(t);
    auto ids = V::FreeIds().run(t.db);
    VERIFY2(ids.success && ids.values.size() == 2, ids.summary().c_str());
    auto narrow = V::FreeMapTooNarrow().run(t.db);
    VERIFY(!narrow.success);
    COMPARE(narrow.failure, Q::Failure::BadColumn);
    VERIFY(narrow.values.empty());
}

DIL_TEST(QryEntities, the_registry_gives_facts_only_for_values)
{
    Db t;
    seed(t);
    const Q::TextResult r = Q::run(t.db, "ids", {});
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.row_count, (int64_t)2);
    VERIFY(!r.has_text);
    const Q::TextResult m = Q::run(t.db, "settings", {});
    VERIFY2(m.success, m.summary().c_str());
}

DIL_TEST(QryEntities, run_async_delivers_values)
{
    const char* path = "build/qry-entities-test/async-values.db";
    Q::release_connections(path);
    remove(path);
    {
        sq::Database db;
        db.open(path);
        qry::ent::migrate(db);
        db.exec("INSERT INTO settings(key, value) VALUES ('a', '1'), ('b', '2')");
        std::map<std::string, std::string> got;
        bool                               called = false;
        V::Settings().run_async(db, [&](const V::Settings::Result& r) {
            got    = r.values;
            called = r.success;
        });
        DIL_TRY_VERIFY(called);
        COMPARE(got["b"], std::string("2"));
        db.close();
    }
    Q::release_connections(path);
    remove(path);
}

DIL_TEST(QryEntities, a_setter_beside_its_field_wins)
{
    Db t;
    seed(t);
    auto r = A::ReadSetterAndField().run(t.db);
    VERIFY2(r.success, r.summary().c_str());
    COMPARE(r.rows[0].title, std::string("[Ann]"));
    COMPARE(r.rows[0].title_calls, 1);
    COMPARE(r.rows[0].id, (int64_t)1);   // no setter: the field
}
