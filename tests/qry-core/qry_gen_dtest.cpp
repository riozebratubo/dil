// Statements dilc writes -- dilc's output and the runtime that
// runs it, against tests/qry-core/qry_gen.qry and qry_gen_entities.h.
//
// An in-memory database per test, seeded by hand. Covers a generated select
// (where lines with and without `when`, an order with a hole, a limit and an
// offset that are literals or properties, the LIMIT 1 of `returns: one`); the
// column statements -- insert, upsert, update, delete -- from an instance (a
// struct with public fields, a class with getters and setters, members named
// unlike their columns, an entity with a single member, `on null` written the
// other way round, a codec's to_db) and from the block's own properties; the
// key left out while it holds its default and the new rowid written back; a
// `default` column left to the database; batches (all or nothing, the outcome
// the sum, a row's failure named); the fragment statements (`set`, `where`,
// `where all`, `limit:` by a sub-select, on a rowid table and on one without);
// a composite key; a described table's key and default; and the string-keyed
// registry, which cannot pass an instance.
//
//     .\tests\qry-core\qry-gen-dtest.ps1

#include "qry_gen.qry.h"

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
    if (!qry::shop::migrate(db).success)
        return false;
    // Described in the .qry, so it is the test's to create.
    return db.exec("CREATE TABLE notes(id INTEGER PRIMARY KEY, body TEXT, stars INTEGER DEFAULT 3)");
}

int64_t scalar(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    if (!st.ok() || !st.step())
        return -1;
    return st.int64(0);
}

std::string text_of(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    if (!st.ok() || !st.step() || st.is_null(0))
        return "<null>";
    return st.string(0);
}

bool is_null(sq::Database& db, const char* sql)
{
    sq::Statement st = db.prepare(sql);
    return st.ok() && st.step() && st.is_null(0);
}

// Five posts: users 1 (ids 1-3) and 2 (ids 4-5).
void seed(sq::Database& db)
{
    VERIFY(db.exec("INSERT INTO posts (id, text, user_id, score) VALUES "
                   "(1, 'alpha', 1, 1.5), (2, 'beta', 1, NULL), (3, 'gamma', 1, 3.0), "
                   "(4, 'delta', 2, 4.0), (5, 'alpha two', 2, NULL)"));
}

template <class A, class B>
constexpr bool same_v = std::is_same<A, B>::value;

} // namespace

//-----------------------------------------------------------------------------
// select
//-----------------------------------------------------------------------------

DIL_TEST(QryGen, select_reads_every_column_into_the_entity)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::AllPosts q;
    const auto           r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 5);
    COMPARE(r.rows[0].id, (int64_t)1);
    COMPARE(r.rows[0].text, "alpha");
    COMPARE(r.rows[0].kind, "Post");                  // the column's default, read back
    COMPARE(*r.rows[0].score, 1.5);
    EXPECT(!r.rows[1].score.has_value());
    COMPARE(r.rows[4].text, "alpha two");
}

DIL_TEST(QryGen, select_where_binds_a_property)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::PostsOfUser q;
    q.set_userId(2);
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].text, "delta");

    q.set_userId(99);
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    EXPECT(r.rows.empty());
}

DIL_TEST(QryGen, returns_one_and_exists)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::GetPost g;
    g.set_postId(3);
    auto one = g.run(db);
    VERIFY2(one.success, one.summary());
    VERIFY(one.row.has_value());
    COMPARE(one.row->text, "gamma");
    g.set_postId(77);
    one = g.run(db);
    EXPECT2(one.success, one.summary());
    EXPECT(!one.row.has_value());

    qry::Posts::PostExists e;
    e.set_userId(1);
    EXPECT(e.run(db).exists);
    e.set_userId(5);
    EXPECT(!e.run(db).exists);
}

DIL_TEST(QryGen, conditional_where_lines_and_a_hole_in_the_order)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::Search q;
    auto r = q.run(db);                               // nothing set: every post
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 5);
    COMPARE(r.rows[0].id, (int64_t)1);

    q.set_dir(qry::Dir::DESC);
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.rows[0].id, (int64_t)5);

    q.set_userId(1);                                  // a `when` line that is taken
    r = q.run(db);
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[0].id, (int64_t)3);

    q.set_pattern("%alpha%");                         // two of them
    r = q.run(db);
    VERIFY(r.rows.size() == 1);
    COMPARE(r.rows[0].text, "alpha");

    q.unset_userId();                                 // just the pattern
    r = q.run(db);
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].text, "alpha two");
}

DIL_TEST(QryGen, limit_and_offset_are_properties_or_literals)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::Search q;
    q.set_count(2);
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[1].id, (int64_t)2);

    q.set_skip(3);                                    // the optional offset, set
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].id, (int64_t)4);

    q.unset_skip();                                   // ...and left out again
    r = q.run(db);
    COMPARE(r.rows[0].id, (int64_t)1);

    qry::Posts::Newest n;                             // `limit: 2`, `order: "id DESC"`
    const auto         nr = n.run(db);
    VERIFY2(nr.success, nr.summary());
    VERIFY(nr.rows.size() == 2);
    COMPARE(nr.rows[0].id, (int64_t)5);

    qry::Posts::SkipFirst s;                          // an offset with no limit
    s.set_skip(4);
    const auto sr = s.run(db);
    VERIFY2(sr.success, sr.summary());
    VERIFY(sr.rows.size() == 1);
    COMPARE(sr.rows[0].id, (int64_t)5);
}

DIL_TEST(QryGen, a_used_block_brings_its_where_and_order)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::UsesShared q;
    q.set_userId(1);
    const auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 3);
    COMPARE(r.rows[2].id, (int64_t)3);
}

DIL_TEST(QryGen, a_select_with_no_entity_gets_a_struct_from_the_table)
{
    using Row = qry::Plain::PostSummaries::Row;
    static_assert(same_v<decltype(Row::id), int64_t>, "id");
    static_assert(same_v<decltype(Row::text), std::string>, "text");
    static_assert(same_v<decltype(Row::user_id), std::optional<int64_t>>, "user_id");
    static_assert(same_v<decltype(Row::level), int64_t>, "level");

    sq::Database db;
    VERIFY(open_db(db));
    seed(db);
    qry::Plain::PostSummaries q;
    const auto                r = q.run(db);
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 5);
    COMPARE(r.rows[3].text, "delta");
}

//-----------------------------------------------------------------------------
// insert
//-----------------------------------------------------------------------------

DIL_TEST(QryGen, insert_leaves_a_default_key_out_and_writes_the_new_one_back)
{
    sq::Database db;
    VERIFY(open_db(db));

    app::Post post;
    post.text = "first";
    qry::Posts::AddPost q;
    auto                r = q.run(db, post);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(post.id, (int64_t)1);                     // the new rowid went back
    COMPARE(r.last_rowid, (int64_t)1);
    // kind is "" and a `default` column: the database's default stands. So does
    // created, which the entity has no member for.
    COMPARE(text_of(db, "SELECT kind FROM posts WHERE id = 1"), "Post");
    COMPARE(text_of(db, "SELECT created FROM posts WHERE id = 1"), "never");
    COMPARE(scalar(db, "SELECT level FROM posts WHERE id = 1"), (int64_t)0);
    EXPECT(is_null(db, "SELECT user_id FROM posts WHERE id = 1"));

    app::Post second;
    second.text = "second";
    second.kind = "Note";                             // not the default: written
    second.user_id = 9;
    second.level = app::Rank::High;                   // an enum column that is an integer
    second.data = { 1, 2, 3 };
    second.score = 2.5;
    r = q.run(db, second);
    VERIFY2(r.success, r.summary());
    COMPARE(second.id, (int64_t)2);
    COMPARE(text_of(db, "SELECT kind FROM posts WHERE id = 2"), "Note");
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 2"), (int64_t)9);
    COMPARE(scalar(db, "SELECT level FROM posts WHERE id = 2"), (int64_t)9);
    COMPARE(scalar(db, "SELECT length(data) FROM posts WHERE id = 2"), (int64_t)3);
    COMPARE(text_of(db, "SELECT score FROM posts WHERE id = 2"), "2.5");

    app::Post keyed;                                  // a key it holds: written as it is
    keyed.id   = 50;
    keyed.text = "keyed";
    r = q.run(db, keyed);
    VERIFY2(r.success, r.summary());
    COMPARE(keyed.id, (int64_t)50);
    COMPARE(scalar(db, "SELECT count(*) FROM posts WHERE id = 50"), (int64_t)1);
}

DIL_TEST(QryGen, insert_require_reads_the_instance)
{
    sq::Database db;
    VERIFY(open_db(db));

    app::Post post;                                   // no text
    qry::Posts::AddPost q;
    const auto          r = q.run(db, post);
    EXPECT(!r.success);
    EXPECT(r.failure == Q::Failure::Require);
    COMPARE(r.message, "a post needs text");
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)0);
}

DIL_TEST(QryGen, a_constraint_is_a_failure_and_the_key_stays_unset)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    app::Post dup;
    dup.text = "alpha";                              // posts_text is unique
    qry::Posts::AddPost q;
    const auto          r = q.run(db, dup);
    EXPECT(!r.success);
    EXPECT(r.failure == Q::Failure::Constraint);
    COMPARE(dup.id, (int64_t)0);
}

DIL_TEST(QryGen, an_entity_with_one_member_leaves_the_rest_to_the_database)
{
    sq::Database db;
    VERIFY(open_db(db));

    app::TextOnly       t;
    t.text = "only";
    qry::Posts::AddTextOnly q;
    const auto          r = q.run(db, t);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(text_of(db, "SELECT text FROM posts"), "only");
    COMPARE(text_of(db, "SELECT kind FROM posts"), "Post");
    EXPECT(is_null(db, "SELECT user_id FROM posts"));
}

DIL_TEST(QryGen, a_class_with_getters_and_setters)
{
    sq::Database db;
    VERIFY(open_db(db));

    app::PostCls c;
    c.set_text("cls");
    c.set_userId(4);
    qry::Posts::AddCamel q;
    const auto           r = q.run(db, c);
    VERIFY2(r.success, r.summary());
    COMPARE(c.id(), (int64_t)1);                      // written back through set_id()
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 1"), (int64_t)4);
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 1"), "cls");
}

DIL_TEST(QryGen, map_lines_pair_other_names_write_on_null_back_and_use_a_codec)
{
    sq::Database db;
    VERIFY(open_db(db));

    app::PostMapped m;
    m.body  = "mapped";
    m.owner = 0;                                      // `on null 0`: written as NULL
    m.tags  = { "a", "b" };                           // to_db(): "a,b"
    qry::Posts::AddMapped q;
    auto                  r = q.run(db, m);
    VERIFY2(r.success, r.summary());
    COMPARE(m.key, (int64_t)1);
    EXPECT(is_null(db, "SELECT user_id FROM posts WHERE id = 1"));
    COMPARE(text_of(db, "SELECT tags FROM posts WHERE id = 1"), "a,b");
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 1"), "mapped");

    app::PostMapped n;
    n.body  = "owned";
    n.owner = 7;
    r = q.run(db, n);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 2"), (int64_t)7);
}

DIL_TEST(QryGen, an_insert_from_properties)
{
    sq::Database db;
    VERIFY(open_db(db));

    qry::Posts::AddPostProps q;
    q.set_text("prop");                               // the rest: unset or the default
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.last_rowid, (int64_t)1);
    COMPARE(text_of(db, "SELECT kind FROM posts WHERE id = 1"), "Post");   // kind "" -> the default
    COMPARE(scalar(db, "SELECT level FROM posts WHERE id = 1"), (int64_t)0);
    EXPECT(is_null(db, "SELECT user_id FROM posts WHERE id = 1"));         // an unset optional is NULL
    EXPECT(is_null(db, "SELECT score FROM posts WHERE id = 1"));

    q.set_text("prop2").set_userId(3).set_kind("Memo").set_level(qry::Level::Mid).set_score(0.5);
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 2"), (int64_t)3);
    COMPARE(text_of(db, "SELECT kind FROM posts WHERE id = 2"), "Memo");
    COMPARE(scalar(db, "SELECT level FROM posts WHERE id = 2"), (int64_t)5);   // the enum, as its integer
    COMPARE(text_of(db, "SELECT score FROM posts WHERE id = 2"), "0.5");

    qry::Posts::AddPostProps missing;                 // `text` was never set
    const auto               f = missing.run(db);
    EXPECT(f.failure == Q::Failure::MissingField);
}

DIL_TEST(QryGen, a_batch_is_one_transaction_and_writes_every_key_back)
{
    sq::Database db;
    VERIFY(open_db(db));

    std::vector<app::Post> posts(3);
    posts[0].text = "one";
    posts[1].text = "two";
    posts[2].text = "three";
    posts[2].id   = 30;
    qry::Posts::AddPosts q;
    const auto           r = q.run(db, posts);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 3);
    COMPARE(posts[0].id, (int64_t)1);
    COMPARE(posts[1].id, (int64_t)2);
    COMPARE(posts[2].id, (int64_t)30);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)3);
    EXPECT(!db.in_transaction());

    std::vector<app::Post> none;
    EXPECT(q.run(db, none).success);
}

DIL_TEST(QryGen, a_failing_row_rolls_the_whole_batch_back_and_is_named)
{
    sq::Database db;
    VERIFY(open_db(db));

    std::vector<app::Post> posts(3);
    posts[0].text = "fresh";
    posts[1].text = "fresher";
    posts[2].text = "fresh";                          // the unique index: the third row fails
    qry::Posts::AddPosts q;
    const auto           r = q.run(db, posts);
    EXPECT(!r.success);
    EXPECT(r.failure == Q::Failure::Constraint);
    EXPECT(r.message.find("row 2") != std::string::npos);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)0);
    COMPARE(posts[0].id, (int64_t)0);                 // nothing written back either
    EXPECT(!db.in_transaction());
}

DIL_TEST(QryGen, every_row_is_required_before_anything_is_written)
{
    sq::Database db;
    VERIFY(open_db(db));

    std::vector<app::Post> posts(3);
    posts[0].text = "a";
    posts[1].text = "b";                              // posts[2] has none
    qry::Posts::AddPosts q;
    const auto           r = q.run(db, posts);
    EXPECT(!r.success);
    EXPECT(r.failure == Q::Failure::Require);
    EXPECT(r.message.find("row 2") != std::string::npos);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)0);
}

DIL_TEST(QryGen, a_batch_inside_the_callers_transaction_nests)
{
    sq::Database db;
    VERIFY(open_db(db));

    VERIFY(db.begin());
    std::vector<app::Post> posts(2);
    posts[0].text = "n1";
    posts[1].text = "n2";
    qry::Posts::AddPosts q;
    EXPECT(q.run(db, posts).success);
    EXPECT(db.in_transaction());                      // still the caller's
    VERIFY(db.rollback());
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)0);
}

//-----------------------------------------------------------------------------
// upsert
//-----------------------------------------------------------------------------

DIL_TEST(QryGen, an_upsert_on_the_key_inserts_or_updates)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::SavePostById q;

    app::Post existing;                               // id 2 exists: updated
    existing.id      = 2;
    existing.text    = "beta renamed";
    existing.user_id = 8;
    auto r = q.run(db, existing);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)5);
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 2"), "beta renamed");
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 2"), (int64_t)8);

    app::Post fresh;                                  // id 0: left out, so a new row
    fresh.text = "brand new";
    r = q.run(db, fresh);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)6);
    COMPARE(fresh.id, (int64_t)6);

    app::Post far;                                    // an id nobody has: inserted with it
    far.id   = 40;
    far.text = "far";
    r = q.run(db, far);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM posts WHERE id = 40"), (int64_t)1);
}

DIL_TEST(QryGen, an_upsert_on_another_index_keeps_the_key_the_row_has)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    app::Post again;                                  // 'alpha' is post 1, by the unique text
    again.text    = "alpha";
    again.user_id = 42;
    again.id      = 900;                              // the key of a row found by its text is not overwritten
    qry::Posts::SavePost q;
    const auto           r = q.run(db, again);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)5);
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE text = 'alpha'"), (int64_t)42);
    COMPARE(scalar(db, "SELECT id FROM posts WHERE text = 'alpha'"), (int64_t)1);
}

DIL_TEST(QryGen, a_batch_of_upserts)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    std::vector<app::Post> posts(2);
    posts[0].text    = "beta";                        // exists: updated
    posts[0].user_id = 5;
    posts[1].text    = "epsilon";                     // new
    qry::Posts::SavePosts q;
    const auto            r = q.run(db, posts);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 2);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)6);
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE text = 'beta'"), (int64_t)5);
}

DIL_TEST(QryGen, an_upsert_into_a_table_with_no_rowid)
{
    sq::Database db;
    VERIFY(open_db(db));

    qry::Pairs::SaveKv q;
    q.set_k("a").set_v("1");
    EXPECT(q.run(db).success);
    q.set_v("2");
    const auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM kv"), (int64_t)1);
    COMPARE(text_of(db, "SELECT v FROM kv WHERE k = 'a'"), "2");
}

//-----------------------------------------------------------------------------
// update and delete
//-----------------------------------------------------------------------------

DIL_TEST(QryGen, an_update_from_an_instance_sets_every_column_by_the_key)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    const app::Post post = [] {
        app::Post p;
        p.id      = 3;
        p.text    = "gamma updated";
        p.user_id = 6;
        p.kind    = "Note";
        p.level   = app::Rank::Mid;
        return p;
    }();
    qry::Posts::UpdatePost q;
    const auto             r = q.run(db, post);     // a const instance: an update only reads it
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 3"), "gamma updated");
    COMPARE(scalar(db, "SELECT user_id FROM posts WHERE id = 3"), (int64_t)6);
    COMPARE(text_of(db, "SELECT kind FROM posts WHERE id = 3"), "Note");
    COMPARE(scalar(db, "SELECT level FROM posts WHERE id = 3"), (int64_t)5);
    EXPECT(is_null(db, "SELECT score FROM posts WHERE id = 3"));            // it says none
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 2"), "beta");    // the others untouched
}

DIL_TEST(QryGen, an_update_from_properties_and_by_lines)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    qry::Posts::RenamePost a;
    a.set_id(4).set_text("delta renamed");
    auto r = a.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 4"), "delta renamed");

    qry::Posts::UpdateText b;
    b.set_postId(5).set_text("five");
    r = b.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 5"), "five");

    qry::Posts::BumpScores c;                         // `where all`
    c.set_by(10.0);
    r = c.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 5);
    COMPARE(text_of(db, "SELECT score FROM posts WHERE id = 1"), "11.5");
    COMPARE(text_of(db, "SELECT score FROM posts WHERE id = 2"), "10.0");
}

DIL_TEST(QryGen, deletes_by_instance_key_property_where_and_limit)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    app::Post p;
    p.id = 1;
    qry::Posts::DeletePost a;
    auto                   r = a.run(db, p);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);

    qry::Posts::DeleteById b;
    b.set_id(2);
    EXPECT(b.run(db).success);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)3);

    qry::Posts::RemoveUser c;
    c.set_userId(2);
    r = c.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 2);
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)1);

    VERIFY(db.exec("INSERT INTO posts (id, text, user_id) VALUES "
                   "(10, 'u3-a', 3), (11, 'u3-b', 3), (12, 'u3-c', 3), (13, 'u3-d', 3)"));
    qry::Posts::TrimOld d;                            // the two oldest of user 3
    d.set_userId(3);
    r = d.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 2);
    COMPARE(scalar(db, "SELECT min(id) FROM posts WHERE user_id = 3"), (int64_t)12);

    d.set_count(10);
    r = d.run(db);
    COMPARE(r.changes, 2);

    qry::Posts::DeleteAll e;
    r = e.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT count(*) FROM posts"), (int64_t)0);
}

DIL_TEST(QryGen, a_limit_on_a_delete_of_a_table_with_no_rowid_picks_by_its_key)
{
    sq::Database db;
    VERIFY(open_db(db));
    VERIFY(db.exec("INSERT INTO kv VALUES ('tmp.a', '1'), ('tmp.b', '2'), ('keep', '3')"));

    qry::Pairs::TrimKv q;
    q.set_prefix("tmp.%");
    const auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);                            // `limit: 1`
    COMPARE(scalar(db, "SELECT count(*) FROM kv"), (int64_t)2);
}

DIL_TEST(QryGen, a_key_of_two_columns_finds_and_writes_the_row)
{
    sq::Database db;
    VERIFY(open_db(db));

    qry::Tags::AddTag a;
    a.set_postId(1).set_name("x");                    // weight unset: NULL
    EXPECT(a.run(db).success);
    a.set_name("y").set_weight(2);
    EXPECT(a.run(db).success);
    COMPARE(scalar(db, "SELECT count(*) FROM tags"), (int64_t)2);
    EXPECT(is_null(db, "SELECT weight FROM tags WHERE name = 'x'"));

    qry::Tags::SetWeight b;
    b.set_postId(1).set_name("x").set_weight(9);
    auto r = b.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(scalar(db, "SELECT weight FROM tags WHERE name = 'x'"), (int64_t)9);
    COMPARE(scalar(db, "SELECT weight FROM tags WHERE name = 'y'"), (int64_t)2);

    qry::Tags::DeleteTag c;
    c.set_postId(1).set_name("y");
    r = c.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(r.changes, 1);
    COMPARE(scalar(db, "SELECT count(*) FROM tags"), (int64_t)1);
}

//-----------------------------------------------------------------------------
// a described table, the registry
//-----------------------------------------------------------------------------

DIL_TEST(QryGen, a_described_tables_key_and_default_are_known)
{
    sq::Database db;
    VERIFY(open_db(db));

    qry::Notes::AddNote q;
    q.set_body("first");                              // stars unset: a `default` column, left out
    auto r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT stars FROM notes WHERE id = 1"), (int64_t)3);   // the database's default

    q.set_body("second").set_stars(5);
    r = q.run(db);
    VERIFY2(r.success, r.summary());
    COMPARE(scalar(db, "SELECT stars FROM notes WHERE id = 2"), (int64_t)5);

    qry::Notes::NoteRows rows;
    const auto           nr = rows.run(db);
    VERIFY2(nr.success, nr.summary());
    VERIFY(nr.rows.size() == 2);
    COMPARE(nr.rows[1].body, "second");
    COMPARE(*nr.rows[1].stars, (int64_t)5);
}

DIL_TEST(QryGen, the_registry_runs_property_statements_and_cannot_pass_an_instance)
{
    sq::Database db;
    VERIFY(open_db(db));
    seed(db);

    const auto ok = Q::run(db, "renamePost", { { "id", "1" }, { "text", "alpha!" } });
    VERIFY2(ok.success, ok.summary());
    COMPARE(text_of(db, "SELECT text FROM posts WHERE id = 1"), "alpha!");

    const auto rows = Q::run(db, "postsOfUser", { { "userId", "2" } });
    VERIFY2(rows.success, rows.summary());
    COMPARE(rows.row_count, (int64_t)2);

    const auto inst = Q::run(db, "addPost", {});
    EXPECT(!inst.success);
    EXPECT(inst.failure == Q::Failure::Instance);
}

DIL_TEST(QryGen, generated_statements_are_cached_per_form)
{
    sq::Database db;
    VERIFY(open_db(db));

    // Two forms of AddPost (the key left out, and given) are two statements; a
    // hundred rows do not make a hundred.
    qry::Posts::AddPost q;
    for (int i = 0; i < 100; ++i)
    {
        app::Post p;
        p.text = "row " + std::to_string(i);
        VERIFY(q.run(db, p).success);
    }
    app::Post keyed;
    keyed.id   = 1000;
    keyed.text = "keyed";
    VERIFY(q.run(db, keyed).success);

#if DIL_SQL_SYSTEM
    const int live = sq::live_statements(db);   // Android's own engine
#else
    int live = 0;
    for (sqlite3_stmt* s = sqlite3_next_stmt(db.native(), nullptr); s; s = sqlite3_next_stmt(db.native(), s))
        ++live;
#endif
    EXPECT(live <= 2);
}
