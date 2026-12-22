// The DIL `Query` element, driven through
// dil::test::Screen<T> and dil::test::wait_until() -- the real runtime, a window
// that is never shown, and a database file under build\qry-element-test\.
//
// What is checked: what a Query reports (busy, success, failure as a QryFailure,
// message, changes, lastRowid, rowCount, elapsed), what its handlers read of
// `result` (a scalar, a row dilc wrote, an exists), a property bound to the
// screen's own, a required-property failure, rows landing in a model on the frame
// thread, cancel() interrupting a running statement, a second run() superseding
// the first, and a screen destroyed with a query in flight.
//
//     .\tests\qry-core\qry-element-dtest.ps1

#include "qry_element.dil.h"
#include "theme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;
namespace Q = dil::sql::qry;

namespace app {

CountingModel<Note>& notes()
{
    static CountingModel<Note> m;
    return m;
}

CountingModel<NoteCls>& notes_cls()
{
    static CountingModel<NoteCls> m;
    return m;
}

} // namespace app

namespace {

//-----------------------------------------------------------------------------
// The database, and the elements in the order they are written
//-----------------------------------------------------------------------------

struct Db
{
    std::string path;
    bool        ok = false;

    explicit Db(const char* tag)
    {
        path = std::string("build/qry-element-test/") + tag + ".db";
        wipe();
        app::notes().rows.clear();
        app::notes().reset();
        ok = qry::elems::open(path.c_str()).success && qry::elems::migrate().success;
    }
    ~Db()
    {
        qry::elems::close();
        wipe();
    }
    void wipe() const
    {
        Q::release_connections(path.c_str());
        for (const char* suffix : { "", "-wal", "-shm" })
            remove((path + suffix).c_str());
    }
};

void add_note(const char* title, int stars = 0)
{
    qry::Elems::AddNote q;
    q.set_title(title).set_stars(stars);
    const auto r = q.run();
    VERIFY2(r.success, r.summary());
}

enum Which
{
    kNotes = 0,
    kAdd,
    kCount,
    kTitleOf,
    kAverage,
    kHas,
    kRow,
    kBad,
    kTitles,
    kFiltered,
    kSlow,
    kWipe,
    kTextBusy,
    kTextWhy,
    kTextCount,
    kPlain,
};

typedef Screen<ui::QueryElement> Scr;

dil::Item* child(Scr& s, int i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && i >= 0 && (size_t)i < k->size() ? (*k)[(size_t)i] : nullptr;
}

dil::QueryNode& node(Scr& s, Which w)
{
    static dil::QueryNode none;
    dil::Item*            it = child(s, (int)w);
    return it ? *static_cast<dil::QueryNode*>(it) : none;
}

std::string text(Scr& s, Which w)
{
    dil::Item* it = child(s, (int)w);
    return it ? static_cast<dil::Text*>(it)->text : std::string();
}

bool anything_busy(Scr& s)
{
    for (int i = kNotes; i <= kWipe; ++i)
        if (node(s, (Which)i).busy)
            return true;
    return node(s, kPlain).busy;
}

// Real time between frames, for an answer that has to come back off the worker
// first: wait_until() pumps the frame tasks each turn, and this also drives the
// screen so its bindings and handlers run.
void settle(Scr& s, int ms = 3000)
{
    dil::test::wait_until(
        [&] {
            s.frame();
            return !anything_busy(s);
        },
        ms);
    s.frames(3);   // the frame the handler runs in, and the one that shows it
}

} // namespace

//-----------------------------------------------------------------------------
// what it is, and what it reports
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, before_anything_is_asked_for)
{
    Db db("e1");
    VERIFY(db.ok);
    Scr s;
    s.frames(2);

    EXPECT2(s->line() == "idle", "nothing asked for yet");
    EXPECT2(!node(s, kNotes).busy, "not busy before run()");
    EXPECT2(text(s, kTextBusy) == "resting", "a binding on `busy` reads false");
    EXPECT2(node(s, kNotes).no_layout, "a Query takes no part in layout");
    EXPECT2(node(s, kNotes).frame.w == 0.0f && node(s, kNotes).frame.h == 0.0f, "...and has no size of its own");
    EXPECT2(text(s, kTextWhy) == "other", "failure reads as QryFailure.None");
}

DIL_TEST(QryElement, a_scalar_is_read_in_the_handler_and_a_binding_follows_the_query)
{
    Db db("e2");
    VERIFY(db.ok);
    add_note("a");
    add_note("b");
    add_note("c");

    Scr s;
    s.frames(2);
    s->fn_countNotes(dil::Ctx{});
    EXPECT2(node(s, kCount).busy, "busy from the moment run() is called");
    settle(s);

    EXPECT2(!node(s, kCount).busy, "done");
    EXPECT2(node(s, kCount).success, "success");
    COMPARE(s->total(), 3);
    EXPECT2(s->found(), "a scalar that was not NULL is found");
    COMPARE(node(s, kCount).failure, 0);
    EXPECT2(node(s, kCount).elapsed >= 0.0f, "elapsed is in milliseconds");
    COMPARE(text(s, kTextCount), std::string("0 timed"));
}

DIL_TEST(QryElement, a_write_reports_changes_and_the_new_rowid_and_binds_a_property)
{
    Db db("e3");
    VERIFY(db.ok);
    Scr s;
    s.frames(2);

    s->set_newTitle("bound");
    s.frames(2);   // the binding writes the query's property
    s->fn_addNote(dil::Ctx{});
    settle(s);
    COMPARE(s->line(), std::string("added 1 changes 1"));
    COMPARE(node(s, kAdd).changes, 1);
    COMPARE(node(s, kAdd).last_rowid, 1);

    qry::Elems::CountNotes c;
    COMPARE(*c.run().scalar, (int64_t)1);
    qry::Elems::TitleOf t;
    t.set_noteId(1);
    COMPARE(*t.run().scalar, std::string("bound"));

    // The property moves; what goes on is what it held when run() ran.
    s->set_newTitle("second");
    s.frames(2);
    s->fn_addNote(dil::Ctx{});
    settle(s);
    COMPARE(*t.set_noteId(2).run().scalar, std::string("second"));
}

DIL_TEST(QryElement, strings_reals_and_exists_are_read_too)
{
    Db db("e4");
    VERIFY(db.ok);
    add_note("alpha", 4);
    add_note("beta", 8);

    Scr s;
    s.frames(2);

    s->set_lookup(2);
    s.frames(2);
    s->fn_lookTitle(dil::Ctx{});
    settle(s);
    COMPARE(s->title(), std::string("beta"));

    s->fn_lookAverage(dil::Ctx{});
    settle(s);
    COMPARE_NEAR(s->average(), 6.0f, 0.001f);

    s->fn_lookHas(dil::Ctx{});
    settle(s);
    EXPECT2(s->hasStars(), "a row with 5 stars or more exists");
}

DIL_TEST(QryElement, a_row_dilc_wrote_is_read_a_member_at_a_time)
{
    Db db("e5");
    VERIFY(db.ok);
    add_note("alpha", 4);
    VERIFY(qry::elems::connection()->exec("UPDATE notes SET score = 2.5 WHERE id = 1"));

    Scr s;
    s.frames(2);
    s->set_lookup(1);
    s.frames(2);
    s->fn_lookRow(dil::Ctx{});
    settle(s);
    EXPECT2(s->found(), "the row is there");
    COMPARE(s->title(), std::string("alpha"));
    COMPARE(s->rowStars(), 4);
    COMPARE_NEAR(s->rowScore(), 2.5f, 0.001f);

    // No such row: found is false, and the members read as their defaults.
    s->set_lookup(99);
    s.frames(2);
    s->fn_lookRow(dil::Ctx{});
    settle(s);
    EXPECT2(!s->found(), "no such row");
    COMPARE(s->title(), std::string(""));
    COMPARE(s->rowStars(), 0);
}

//-----------------------------------------------------------------------------
// failures
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, a_require_that_fails_is_a_failure_with_a_QryFailure_and_a_message)
{
    Db db("e6");
    VERIFY(db.ok);
    Scr s;
    s.frames(2);

    s->fn_breakIt(dil::Ctx{});
    settle(s);
    EXPECT2(!node(s, kBad).success, "not a success");
    COMPARE(s->failed(), std::string("Require"));
    EXPECT2(s->why().find("stars cannot be negative") != std::string::npos, "the message names the clause");
    COMPARE(s->failures(), 1);
    COMPARE(s->line(), std::string("idle"));   // onFinished did not run
    COMPARE(text(s, kTextWhy), std::string("require"));   // `failure == QryFailure.Require`
    COMPARE(node(s, kBad).failure, (int)Q::Failure::Require);
}

DIL_TEST(QryElement, a_query_on_a_database_nobody_opened_fails_as_not_open)
{
    qry::elems::close();
    Scr s;
    s.frames(2);
    s->fn_loadNotes(dil::Ctx{});
    settle(s);
    COMPARE(s->failed(), std::string("NotOpen"));
    COMPARE(s->failures(), 1);
}

//-----------------------------------------------------------------------------
// list and optional properties
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, a_list_property_is_given_from_a_dil_list)
{
    Db db("e7");
    VERIFY(db.ok);
    add_note("first");
    add_note("second");
    add_note("third");

    Scr s;
    s.frames(2);
    s->fn_lookTitles(dil::Ctx{});
    settle(s);
    COMPARE(s->total(), 2);
}

DIL_TEST(QryElement, an_optional_property_filters_only_when_the_screen_gives_it_one)
{
    Db db("e8");
    VERIFY(db.ok);
    add_note("a", 1);
    add_note("b", 5);
    add_note("c", 9);

    Scr s;
    s.frames(2);
    // minStars is bound to a property that is 0: given, so it filters (>= 0).
    s->set_minStars(5);
    s.frames(2);
    s->fn_lookFiltered(dil::Ctx{});
    settle(s);
    COMPARE(s->total(), 2);
}

//-----------------------------------------------------------------------------
// rows into a model
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, rows_land_in_the_model_on_the_frame_thread_and_the_handler_sees_the_count)
{
    Db db("e9");
    VERIFY(db.ok);
    add_note("a");
    add_note("b");
    add_note("c");

    Scr s;
    s.frames(2);
    s->fn_loadNotes(dil::Ctx{});
    settle(s);
    COMPARE(s->line(), std::string("rows 3"));
    COMPARE(node(s, kNotes).row_count, 3);
    VERIFY(app::notes().rows.size() == 3);
    COMPARE(app::notes().inserts, 3);
    COMPARE(s->finishes(), 1);

    // Again with one more: merged by key, nothing replaced.
    add_note("d");
    app::notes().reset();
    s->fn_loadNotes(dil::Ctx{});
    settle(s);
    VERIFY(app::notes().rows.size() == 4);
    COMPARE(app::notes().inserts, 1);
    COMPARE(app::notes().assigns, 0);
}

//-----------------------------------------------------------------------------
// cancel(), and a second run()
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, cancel_stops_a_running_statement_and_no_handler_runs)
{
    Db db("e10");
    VERIFY(db.ok);
    add_note("a");

    Scr s;
    s.frames(2);
    s->fn_startSlow(dil::Ctx{});
    dil::test::wait(100);   // it is running by now
    EXPECT2(node(s, kSlow).busy, "busy");
    s->fn_stopSlow(dil::Ctx{});
    EXPECT2(!node(s, kSlow).busy, "not busy once cancelled");

    // The worker is free again -- interrupted, not left to finish.
    s->fn_countNotes(dil::Ctx{});
    settle(s, 4000);
    COMPARE(s->total(), 1);
    COMPARE(s->failures(), 0);
    EXPECT2(s->line() != "slow done", "neither handler ran for what was cancelled");
}

DIL_TEST(QryElement, a_second_run_supersedes_the_first_which_says_nothing)
{
    Db db("e11");
    VERIFY(db.ok);
    add_note("a");

    Scr s;
    s.frames(2);
    s->fn_loadNotes(dil::Ctx{});
    s->fn_loadNotes(dil::Ctx{});   // before a frame: the first cannot have been delivered
    settle(s);
    COMPARE(s->finishes(), 1);
    COMPARE(s->failures(), 0);
    COMPARE(app::notes().inserts, 1);   // and the model heard about one answer
}

DIL_TEST(QryElement, a_screen_destroyed_with_a_query_in_flight_leaves_the_worker_free)
{
    Db db("e12");
    VERIFY(db.ok);
    add_note("a");
    {
        Scr s;
        s.frames(2);
        s->fn_startSlow(dil::Ctx{});
        dil::test::wait(100);
    }   // the node cancels its handle: the statement is interrupted and nothing is delivered

    bool                   called = false;
    qry::Elems::CountNotes c;
    c.run_async([&](const qry::Elems::CountNotes::Result& r) { called = r.success && r.scalar && *r.scalar == 1; });
    DIL_TRY_VERIFY_TIMEOUT(called, 4000);
    COMPARE(Q::in_flight(), 0);
}

DIL_TEST(QryElement, delete_reports_changes_and_nothing_else)
{
    Db db("e13");
    VERIFY(db.ok);
    add_note("a");
    add_note("b");

    Scr s;
    s.frames(2);
    s->fn_dropAll(dil::Ctx{});
    settle(s);
    COMPARE(s->line(), std::string("dropped 2"));
}

//-----------------------------------------------------------------------------
// A Database the app hands over
//-----------------------------------------------------------------------------

DIL_TEST(QryElement, a_query_runs_on_the_connection_the_app_handed_over)
{
    const std::string path = "build/qry-element-test/plain.db";
    Q::release_connections(path.c_str());
    remove(path.c_str());
    dil::sql::Database db;
    VERIFY(db.open(path.c_str()));
    VERIFY(qry::plainElems::migrate(db).success);
    VERIFY(db.exec("INSERT INTO notes(title, stars, mood) VALUES ('a', 1, 1), ('b', 3, 1), "
                   "('c', 3, 0), ('d', 5, 1)"));

    {
        // Not handed over yet: NotOpen, at once.
        Scr s;
        s.frames(2);
        s->fn_countPlain(dil::Ctx{});
        settle(s);
        COMPARE(s->failed(), std::string("NotOpen"));
    }

    qry::plainElems::use(db);
    {
        Scr s;
        s.frames(2);
        s->fn_countPlain(dil::Ctx{});
        settle(s);
        COMPARE(s->failures(), 0);
        COMPARE(s->total(), 2);   // stars 1 or 3, mood Busy
    }
    qry::plainElems::unuse();
    db.close();
    Q::release_connections(path.c_str());
    remove(path.c_str());
}
