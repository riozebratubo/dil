// Threads and models -- dilc's output and the runtime that runs
// it, against tests/qry-core/qry_async.qry and qry_async_entities.h.
//
// A `connection: per_thread` Database (the layer's connections, one for each
// thread, opened on first use), run_async() on the database worker for both
// kinds of Database, and `into model` (merged by a key, or replacing every row),
// landed on the frame thread -- which here is the test's own: it turns the loop
// itself (dil::test::wait_until), so what has to happen "on the frame thread" is
// checked against the thread the test runs on.
//
//     .\tests\qry-core\qry-async-dtest.ps1

#include "qry_async.qry.h"

#include "dil/test/dil_test.h"

#include <stdio.h>

#include <atomic>
#include <thread>

namespace Q  = dil::sql::qry;
namespace sq = dil::sql;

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

const std::thread::id g_main = std::this_thread::get_id();

// A database file that is removed with the test.
struct TempFile
{
    std::string path;

    explicit TempFile(const char* tag)
    {
        path = std::string("build/qry-async-test/") + tag + ".db";
        wipe();
    }
    ~TempFile() { wipe(); }
    void wipe() const
    {
        // A worker may still hold a connection to what is about to be deleted
        // (on Windows the delete would fail, and the next test would open the
        // old file): this is what release_connections() is for.
        Q::release_connections(path.c_str());
        for (const char* suffix : { "", "-wal", "-shm" })
            remove((path + suffix).c_str());
    }
};

// The layer's Database, open on a file for the length of a test.
struct StoreOpen
{
    TempFile file;
    bool     ok = false;

    explicit StoreOpen(const char* tag)
        : file(tag)
    {
        app::notes().rows.clear();
        app::notes().reset();
        app::notes_cls().rows.clear();
        app::notes_cls().reset();
        ok = qry::store::open(file.path.c_str()).success && qry::store::migrate().success;
    }
    ~StoreOpen() { qry::store::close(); }
};

void add(const char* title, int stars = 0)
{
    qry::Store::AddNote q;
    q.set_title(title).set_stars(stars);
    const auto r = q.run();
    VERIFY2(r.success, r.summary());
}

// Runs `q.run_async` and waits for the answer, on the test's thread.
template <class Result>
struct Waited
{
    std::atomic<bool> called{ false };
    Result            r;
    std::thread::id   on;

    std::function<void(const Result&)> done()
    {
        return [this](const Result& x) {
            r      = x;
            on     = std::this_thread::get_id();
            called = true;
        };
    }
};

} // namespace

//-----------------------------------------------------------------------------
// connection: per_thread
//-----------------------------------------------------------------------------

DIL_TEST(QryAsync, per_thread_run_before_open_says_so)
{
    qry::store::close();
    qry::Store::CountNotes q;
    const auto             r = q.run();
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::NotOpen);
    EXPECT(r.message.find("open") != std::string::npos);
    EXPECT(qry::store::connection() == nullptr);
}

DIL_TEST(QryAsync, per_thread_open_reports_a_bad_path)
{
    const auto r = qry::store::open("build/qry-async-test/no/such/dir/x.db");
    EXPECT(!r.success);
    COMPARE((int)r.failure, (int)Q::Failure::NotOpen);
    EXPECT(qry::store::connection() == nullptr);   // and it stays not open
}

DIL_TEST(QryAsync, per_thread_runs_with_no_connection_handed_in)
{
    StoreOpen s("perthread1");
    VERIFY(s.ok);

    add("first", 1);
    add("second", 2);

    qry::Store::PlainNotes q;
    const auto             r = q.run();
    VERIFY2(r.success, r.summary());
    VERIFY(r.rows.size() == 2);
    COMPARE(r.rows[0].title, "first");
    COMPARE(r.rows[1].stars, (int64_t)2);

    qry::Store::CountNotes c;
    const auto             n = c.run();
    VERIFY2(n.success, n.summary());
    COMPARE(*n.scalar, (int64_t)2);
}

DIL_TEST(QryAsync, per_thread_gives_each_thread_a_connection_of_its_own)
{
    StoreOpen s("perthread2");
    VERIFY(s.ok);
    add("visible to every thread");

    sq::Database* mine = qry::store::connection();
    VERIFY(mine != nullptr);
    EXPECT(mine == qry::store::connection());   // the same one every time on a thread

    sq::Database* other = nullptr;
    int64_t       seen  = -1;
    std::thread   t([&] {
        other = qry::store::connection();
        qry::Store::CountNotes c;
        const auto             r = c.run();
        if (r.success && r.scalar)
            seen = *r.scalar;
    });
    t.join();
    VERIFY(other != nullptr);
    EXPECT(other != mine);
    COMPARE(seen, (int64_t)1);   // the file is the same, the connection is not
}

DIL_TEST(QryAsync, per_thread_close_and_reopen_points_every_thread_at_the_new_file)
{
    StoreOpen s("perthread3");
    VERIFY(s.ok);
    add("in the first file");

    qry::store::close();
    qry::Store::CountNotes c;
    EXPECT(!c.run().success);

    TempFile second("perthread3b");
    VERIFY(qry::store::open(second.path.c_str()).success);
    VERIFY(qry::store::migrate().success);
    const auto n = c.run();
    VERIFY2(n.success, n.summary());
    COMPARE(*n.scalar, (int64_t)0);   // a different file
    qry::store::close();
}

DIL_TEST(QryAsync, per_thread_migrate_and_check_schema_use_this_threads_connection)
{
    TempFile f("perthread4");
    VERIFY(qry::store::open(f.path.c_str()).success);
    const auto m = qry::store::migrate();
    VERIFY2(m.success, m.summary());
    COMPARE(m.changes, 1);
    const auto again = qry::store::migrate();
    VERIFY2(again.success, again.summary());
    COMPARE(again.changes, 0);
    const auto c = qry::store::check_schema();
    VERIFY2(c.success, c.summary());
    qry::store::close();
    EXPECT(!qry::store::migrate().success);
}

DIL_TEST(QryAsync, per_thread_string_keyed_registry_needs_no_connection)
{
    StoreOpen s("perthread5");
    VERIFY(s.ok);
    add("one");

    const auto r = Q::run("countNotes", {});
    VERIFY2(r.success, r.summary());
    COMPARE(r.text, "1");

    // A query of an app-handed database has no connection to run on.
    const auto p = Q::run("plainCount", {});
    EXPECT(!p.success);
    COMPARE((int)p.failure, (int)Q::Failure::NotOpen);
}

//-----------------------------------------------------------------------------
// run_async
//-----------------------------------------------------------------------------

DIL_TEST(QryAsync, run_async_answers_on_the_frame_thread_not_before)
{
    StoreOpen s("async1");
    VERIFY(s.ok);
    add("a");
    add("b");
    add("c");

    Waited<qry::Store::PlainNotes::Result> w;
    qry::Store::PlainNotes                 q;
    Q::Handle                              h = q.run_async(w.done());
    EXPECT(h.valid());
    EXPECT(h.active());
    COMPARE(Q::in_flight(), 1);

    // Nothing is called until the loop is turned, whatever the worker has done.
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT(!w.called.load());

    DIL_TRY_VERIFY(w.called.load());
    EXPECT(w.on == g_main);
    VERIFY2(w.r.success, w.r.summary());
    VERIFY(w.r.rows.size() == 3);
    COMPARE(w.r.rows[2].title, "c");
    EXPECT(!h.active());
    COMPARE(Q::in_flight(), 0);
}

DIL_TEST(QryAsync, run_async_before_open_is_delivered_as_a_failure)
{
    qry::store::close();
    Waited<qry::Store::CountNotes::Result> w;
    qry::Store::CountNotes                 q;
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    EXPECT(!w.r.success);
    COMPARE((int)w.r.failure, (int)Q::Failure::NotOpen);
    EXPECT(w.r.message.find("not open") != std::string::npos);
    COMPARE(Q::in_flight(), 0);
}

DIL_TEST(QryAsync, queries_on_one_file_run_in_the_order_they_were_asked_for)
{
    StoreOpen s("async2");
    VERIFY(s.ok);

    for (int i = 0; i < 20; ++i)
    {
        qry::Store::AddNote q;
        q.set_title("t" + std::to_string(i));
        q.run_async();
    }
    // Asked for after the twenty: it has to see all of them.
    Waited<qry::Store::PlainNotes::Result> w;
    qry::Store::PlainNotes                 q;
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    VERIFY(w.r.rows.size() == 20);
    for (int i = 0; i < 20; ++i)
        COMPARE(w.r.rows[(size_t)i].title, "t" + std::to_string(i));
}

DIL_TEST(QryAsync, run_async_writes_through_the_workers_own_connection)
{
    StoreOpen s("async3");
    VERIFY(s.ok);

    Waited<qry::Store::AddNote::Result> w;
    qry::Store::AddNote                 q;
    q.set_title("from the worker").set_stars(4);
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    COMPARE(w.r.changes, 1);
    EXPECT(w.r.last_rowid != 0);

    // ...and this thread's own connection sees it: it was committed.
    qry::Store::NoteById by;
    by.set_id(w.r.last_rowid);
    const auto r = by.run();
    VERIFY2(r.success, r.summary());
    VERIFY(r.row.has_value());
    COMPARE(r.row->title, "from the worker");
}

DIL_TEST(QryAsync, a_failure_is_delivered_like_an_answer)
{
    StoreOpen s("async4");
    VERIFY(s.ok);

    Waited<qry::Store::NotesWithStars::Result> w;
    qry::Store::NotesWithStars                 q;
    q.set_stars(-1);
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    EXPECT(!w.r.success);
    COMPARE((int)w.r.failure, (int)Q::Failure::Require);
    EXPECT(w.r.message.find("stars cannot be negative") != std::string::npos);
}

DIL_TEST(QryAsync, a_row_a_generated_write_takes_is_copied_for_the_worker)
{
    StoreOpen s("async5");
    VERIFY(s.ok);

    app::Note note;
    note.title = "copied";
    note.stars = 7;

    Waited<qry::Store::AddNoteRow::Result> w;
    qry::Store::AddNoteRow                 q;
    q.run_async(note, w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    EXPECT(w.r.last_rowid != 0);
    COMPARE(note.id, (int64_t)0);   // the caller's row is never written to from the worker

    std::vector<app::Note> many(3);
    many[0].title = "x";
    many[1].title = "y";
    many[2].title = "z";
    Waited<qry::Store::AddNoteRows::Result> b;
    qry::Store::AddNoteRows                 batch;
    batch.run_async(many, b.done());
    DIL_TRY_VERIFY(b.called.load());
    VERIFY2(b.r.success, b.r.summary());
    COMPARE(b.r.changes, 3);
    COMPARE(many[0].id, (int64_t)0);

    qry::Store::CountNotes c;
    COMPARE(*c.run().scalar, (int64_t)4);
}

DIL_TEST(QryAsync, an_idle_worker_lets_go_and_the_next_query_starts_another)
{
    StoreOpen s("async6");
    VERIFY(s.ok);
    add("a");

    Q::set_worker_idle_ms(30);
    for (int round = 0; round < 3; ++round)
    {
        Waited<qry::Store::CountNotes::Result> w;
        qry::Store::CountNotes                 q;
        q.run_async(w.done());
        DIL_TRY_VERIFY(w.called.load());
        VERIFY2(w.r.success, w.r.summary());
        COMPARE(*w.r.scalar, (int64_t)1);
        dil::test::wait(150);   // long enough for the thread to end
    }
    Q::set_worker_idle_ms(5000);
}

//-----------------------------------------------------------------------------
// cancel
//-----------------------------------------------------------------------------

DIL_TEST(QryAsync, cancel_drops_the_answer_and_interrupts_a_running_statement)
{
    StoreOpen s("cancel1");
    VERIFY(s.ok);

    Waited<qry::Store::Slow::Result> slow;
    qry::Store::Slow                 q;
    q.set_n(2000000000);   // minutes, if nothing stops it
    Q::Handle h = q.run_async(slow.done());
    dil::test::wait(100);  // it is running by now
    EXPECT(h.active());
    h.cancel();
    EXPECT(!h.active());
    COMPARE(Q::in_flight(), 0);
    h.cancel();   // idempotent

    // The worker is free again: it was interrupted, not left to finish. Had it
    // not been, this would wait minutes for the loop to end.
    Waited<qry::Store::CountNotes::Result> next;
    qry::Store::CountNotes                 c;
    c.run_async(next.done());
    DIL_TRY_VERIFY_TIMEOUT(next.called.load(), 4000);
    VERIFY2(next.r.success, next.r.summary());
    EXPECT(!slow.called.load());
}

DIL_TEST(QryAsync, cancel_of_a_job_still_waiting_in_the_queue_means_it_never_runs)
{
    StoreOpen s("cancel2");
    VERIFY(s.ok);

    Waited<qry::Store::Slow::Result> slow;
    qry::Store::Slow                 blocker;
    blocker.set_n(2000000000);
    Q::Handle running = blocker.run_async(slow.done());
    dil::test::wait(60);

    Waited<qry::Store::AddNote::Result> queued;
    qry::Store::AddNote                 add_one;
    add_one.set_title("never written");
    Q::Handle waiting = add_one.run_async(queued.done());
    COMPARE(Q::in_flight(), 2);

    waiting.cancel();
    COMPARE(Q::in_flight(), 1);
    running.cancel();
    COMPARE(Q::in_flight(), 0);

    Waited<qry::Store::CountNotes::Result> after;
    qry::Store::CountNotes                 c;
    c.run_async(after.done());
    DIL_TRY_VERIFY_TIMEOUT(after.called.load(), 4000);
    VERIFY2(after.r.success, after.r.summary());
    COMPARE(*after.r.scalar, (int64_t)0);   // the insert never ran
    EXPECT(!queued.called.load());
    EXPECT(!slow.called.load());
}

DIL_TEST(QryAsync, cancel_after_the_worker_finished_still_drops_the_answer)
{
    StoreOpen s("cancel3");
    VERIFY(s.ok);

    Waited<qry::Store::CountNotes::Result> w;
    qry::Store::CountNotes                 q;
    Q::Handle                              h = q.run_async(w.done());
    std::this_thread::sleep_for(std::chrono::milliseconds(200));   // finished, and waiting for a frame
    h.cancel();
    dil::test::wait(100);
    EXPECT(!w.called.load());
    COMPARE(Q::in_flight(), 0);
}

DIL_TEST(QryAsync, an_empty_handle_is_inert)
{
    Q::Handle h;
    EXPECT(!h.valid());
    EXPECT(!h.active());
    h.cancel();
}

//-----------------------------------------------------------------------------
// into model
//-----------------------------------------------------------------------------

DIL_TEST(QryAsync, into_model_merges_by_key_and_keeps_the_rows_that_are_still_there)
{
    StoreOpen s("model1");
    VERIFY(s.ok);
    add("a", 1);
    add("b", 2);
    add("c", 3);

    Waited<qry::Store::AllNotes::Result> w;
    qry::Store::AllNotes                 q;
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    EXPECT(w.r.rows.empty());              // they went into the model
    COMPARE(w.r.row_count, (int64_t)3);
    COMPARE(w.r.elapsed_us >= 0, true);
    VERIFY(app::notes().rows.size() == 3);
    COMPARE(app::notes().inserts, 3);      // an empty model: every row is new
    COMPARE(app::notes().assigns, 0);
    COMPARE(app::notes().rows[1].title, "b");

    // One more, and the answer again: the rows that are there are kept (set in
    // place), the new one inserted -- nothing replaced wholesale.
    add("d", 4);
    app::notes().reset();
    Waited<qry::Store::AllNotes::Result> w2;
    q.run_async(w2.done());
    DIL_TRY_VERIFY(w2.called.load());
    VERIFY2(w2.r.success, w2.r.summary());
    VERIFY(app::notes().rows.size() == 4);
    COMPARE(app::notes().inserts, 1);
    COMPARE(app::notes().sets, 3);
    COMPARE(app::notes().removes, 0);
    COMPARE(app::notes().assigns, 0);

    // A row that is gone from the answer is removed.
    VERIFY(qry::store::connection()->exec("DELETE FROM notes WHERE title = 'b'"));
    app::notes().reset();
    Waited<qry::Store::AllNotes::Result> w3;
    q.run_async(w3.done());
    DIL_TRY_VERIFY(w3.called.load());
    VERIFY(app::notes().rows.size() == 3);
    COMPARE(app::notes().removes, 1);
    COMPARE(app::notes().rows[1].title, "c");
}

DIL_TEST(QryAsync, into_model_without_a_key_replaces_every_row)
{
    StoreOpen s("model2");
    VERIFY(s.ok);
    add("a");
    add("b");

    Waited<qry::Store::ReplaceNotes::Result> w;
    qry::Store::ReplaceNotes                 q;
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    VERIFY(app::notes().rows.size() == 2);
    COMPARE(app::notes().assigns, 1);
    COMPARE(app::notes().sets, 0);
    COMPARE(app::notes().inserts, 0);
}

DIL_TEST(QryAsync, into_model_reads_the_key_through_a_getter)
{
    StoreOpen s("model3");
    VERIFY(s.ok);
    add("a");
    add("b");

    qry::Store::AllNotesCls q;
    VERIFY2(q.run().success, "first");
    COMPARE(app::notes_cls().inserts, 2);
    app::notes_cls().reset();
    VERIFY2(q.run().success, "second");
    COMPARE(app::notes_cls().sets, 2);      // matched by id() -- nothing inserted
    COMPARE(app::notes_cls().inserts, 0);
}

DIL_TEST(QryAsync, a_blocking_run_lands_the_rows_at_once_and_leaves_the_result_empty)
{
    StoreOpen s("model4");
    VERIFY(s.ok);
    add("a");
    add("b");

    qry::Store::AllNotes q;
    const auto           r = q.run();
    VERIFY2(r.success, r.summary());
    EXPECT(r.rows.empty());
    COMPARE(r.row_count, (int64_t)2);
    VERIFY(app::notes().rows.size() == 2);

    // run_raw() reads without landing: the rows come back in the Result.
    app::notes().rows.clear();
    app::notes().reset();
    const auto raw = q.run_raw(*qry::store::connection());
    VERIFY2(raw.success, raw.summary());
    VERIFY(raw.rows.size() == 2);
    EXPECT(app::notes().rows.empty());
}

DIL_TEST(QryAsync, a_failure_leaves_the_model_as_it_was)
{
    StoreOpen s("model5");
    VERIFY(s.ok);
    add("a", 1);
    add("b", 2);

    qry::Store::NotesWithStars q;
    q.set_stars(0);
    VERIFY2(q.run().success, "seed the model");
    VERIFY(app::notes().rows.size() == 2);
    app::notes().reset();

    q.set_stars(-5);   // `require` fails before anything is read
    const auto r = q.run();
    EXPECT(!r.success);
    VERIFY(app::notes().rows.size() == 2);
    COMPARE(app::notes().sets + app::notes().inserts + app::notes().removes + app::notes().assigns, 0);

    Waited<qry::Store::NotesWithStars::Result> w;
    q.run_async(w.done());
    DIL_TRY_VERIFY(w.called.load());
    EXPECT(!w.r.success);
    VERIFY(app::notes().rows.size() == 2);
    COMPARE(app::notes().sets + app::notes().inserts + app::notes().removes + app::notes().assigns, 0);
}

DIL_TEST(QryAsync, a_cancelled_query_does_not_touch_the_model)
{
    StoreOpen s("model6");
    VERIFY(s.ok);
    add("a");

    qry::Store::AllNotes q;
    Q::Handle            h = q.run_async();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));   // read, waiting for a frame
    h.cancel();
    dil::test::wait(100);
    EXPECT(app::notes().rows.empty());
    COMPARE(app::notes().inserts, 0);
}

//-----------------------------------------------------------------------------
// an app-handed database
//-----------------------------------------------------------------------------

DIL_TEST(QryAsync, app_handed_run_async_opens_the_workers_own_connection_to_the_same_file)
{
    TempFile f("plain1");
    sq::Database db;
    VERIFY(db.open(f.path.c_str()));
    VERIFY2(qry::plain::migrate(db).success, "migrate");
    for (const char* t : { "one", "two" })
    {
        qry::Plain::PlainAdd add;
        add.set_title(t);
        VERIFY2(add.run(db).success, "add");
    }
    app::notes().rows.clear();
    app::notes().reset();

    Waited<qry::Plain::PlainAll::Result> w;
    qry::Plain::PlainAll                 q;
    q.run_async(db, w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    VERIFY(app::notes().rows.size() == 2);   // into model, on the frame thread
    EXPECT(w.on == g_main);

    // A write from the worker is there for the app's own connection.
    Waited<qry::Plain::PlainAdd::Result> wa;
    qry::Plain::PlainAdd                 add;
    add.set_title("from the worker");
    add.run_async(db, wa.done());
    DIL_TRY_VERIFY(wa.called.load());
    VERIFY2(wa.r.success, wa.r.summary());
    qry::Plain::PlainCount count;
    COMPARE(*count.run(db).scalar, (int64_t)3);
}

DIL_TEST(QryAsync, app_handed_run_async_on_an_in_memory_database_fails_clearly)
{
    sq::Database db;
    sq::Options  o;
    o.wal = false;
    VERIFY(db.open(":memory:", o));
    VERIFY2(qry::plain::migrate(db).success, "migrate");

    Waited<qry::Plain::PlainCount::Result> w;
    qry::Plain::PlainCount                 q;
    q.run_async(db, w.done());
    DIL_TRY_VERIFY(w.called.load());
    EXPECT(!w.r.success);
    COMPARE((int)w.r.failure, (int)Q::Failure::NotOpen);
    EXPECT(w.r.message.find("in-memory") != std::string::npos);
    COMPARE(Q::in_flight(), 0);
}

DIL_TEST(QryAsync, release_connections_lets_a_file_be_replaced_while_the_worker_is_idle)
{
    TempFile f("plain3");
    {
        sq::Database db;
        VERIFY(db.open(f.path.c_str()));
        VERIFY2(qry::plain::migrate(db).success, "migrate");
        Waited<qry::Plain::PlainCount::Result> w;
        qry::Plain::PlainCount                 q;
        q.run_async(db, w.done());
        DIL_TRY_VERIFY(w.called.load());
        VERIFY2(w.r.success, w.r.summary());
    }   // the app's connection is closed; the worker's is not, until told

    Q::release_connections(f.path.c_str());
    COMPARE(remove(f.path.c_str()), 0);   // on Windows this fails while a connection holds the file
    remove((f.path + "-wal").c_str());
    remove((f.path + "-shm").c_str());

    // A new file at the same path is opened afresh by the next query.
    sq::Database db2;
    VERIFY(db2.open(f.path.c_str()));
    VERIFY2(qry::plain::migrate(db2).success, "migrate");
    qry::Plain::PlainAdd add;
    add.set_title("new file");
    VERIFY2(add.run(db2).success, "add");
    Waited<qry::Plain::PlainCount::Result> w2;
    qry::Plain::PlainCount                 q2;
    q2.run_async(db2, w2.done());
    DIL_TRY_VERIFY(w2.called.load());
    VERIFY2(w2.r.success, w2.r.summary());
    COMPARE(*w2.r.scalar, (int64_t)1);
}

DIL_TEST(QryAsync, the_apps_connection_is_never_used_on_another_thread)
{
    TempFile f("plain2");
    sq::Database db;
    VERIFY(db.open(f.path.c_str()));
    VERIFY2(qry::plain::migrate(db).success, "migrate");

    // The app holds a transaction open on its connection while the worker runs:
    // the worker's connection reads the committed state, and does not join the
    // app's transaction (a shared connection would see the uncommitted row).
    VERIFY(db.begin());
    qry::Plain::PlainAdd add;
    add.set_title("uncommitted");
    VERIFY2(add.run(db).success, "add");

    Waited<qry::Plain::PlainCount::Result> w;
    qry::Plain::PlainCount                 q;
    q.run_async(db, w.done());
    DIL_TRY_VERIFY(w.called.load());
    VERIFY2(w.r.success, w.r.summary());
    COMPARE(*w.r.scalar, (int64_t)0);
    VERIFY(db.commit());
}
