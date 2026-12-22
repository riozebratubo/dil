// qryapp: the whole of the app's C++ entry point.
//
// Opens an in-memory database, migrates it with the code dilc generated from
// notes.qry, runs three of its queries and reports what came back -- to the
// log: `adb logcat -s qryapp`.

#include "dil/app/dil_app.h"
#include "dil/platform/dil_platform.h"
#include "dil/sql/dil_sql.h"

#include "live.qry.h"
#include "notes.qry.h"
#include "tags.qry.h"
#include "qryapp.dil.h"

#include <android/log.h>
#include <stdio.h>
#include <unistd.h>

#include <string>

namespace app {

// The model live.qry's `All` merges its rows into.
dil::VecModel<LiveNote>& live_rows()
{
    static dil::VecModel<LiveNote> m;
    return m;
}

} // namespace app

namespace {

void say(const std::string& s)
{
    __android_log_print(ANDROID_LOG_INFO, "qryapp", "%s", s.c_str());
}

// What the app does with its queries, and a line saying how it went.
std::string exercise()
{
    dil::sql::Database db;
    dil::sql::Options  o;
    o.wal = false;
    if (!db.open(":memory:", o))
        return "cannot open: " + db.error();

    const auto m = qry::notes::migrate(db);
    say("migrate: " + m.summary());
    if (!m.success)
        return "migrate: " + m.summary();

    qry::Notes::Add add;
    add.set_body("hello from a .qry").set_tag("first");
    const auto a = add.run(db);
    say("add: " + a.summary());
    if (!a.success)
        return "add: " + a.summary();

    add.set_body("second").unset_tag();
    add.run(db);

    qry::Notes::Count count;
    const auto        all = count.run(db);
    const auto        tagged = count.set_tag("first").run(db);
    say("count: " + std::to_string(all.scalar.value_or(-1)) + " notes, " +
        std::to_string(tagged.scalar.value_or(-1)) + " tagged");

    qry::Notes::First first;
    const auto        newest = first.run(db);
    const auto        oldest = first.set_sort(qry::Sort::Oldest).run(db);

    // The string-keyed way, and a `require` that says no.
    const auto viaid = dil::sql::qry::run(db, "count", { { "tag", "first" } });
    const auto empty = qry::Notes::Add().run(db);
    say("by id: " + viaid.text + "; empty add: " + empty.summary());

    // The other file's query, over the Database this one declares.
    const auto tags = qry::Tags::Distinct().run(db);
    say("distinct tags: " + std::to_string(tags.scalar.value_or(-1)));

    // Rows: a struct dilc wrote from the columns, and a `SELECT *` mapped by name.
    const auto listed = qry::Notes::Listed().run(db);
    const auto every  = qry::Notes::Everything().run(db);
    say("rows: " + std::to_string(listed.rows.size()) + " listed, " + std::to_string(every.rows.size()) +
        " by *; first tag " +
        (listed.rows.empty() || !listed.rows[0].tag ? std::string("none") : *listed.rows[0].tag) +
        ", first body \"" + (every.rows.empty() ? std::string("?") : every.rows[0].body) + "\"");

    // Statements dilc wrote: an insert from the object (its key comes back), a
    // batch, a select with a conditional where, an update from properties, a
    // delete with a limit.
    app::Note n;
    n.body = "written from an object";
    n.tag  = "gen";
    const auto saved = qry::Notes::Save().run(db, n);
    std::vector<app::Note> more(2);
    more[0].body = "batch one";
    more[0].tag  = "gen";
    more[1].body = "batch two";
    const auto batch  = qry::Notes::SaveAll().run(db, more);
    const auto recent = qry::Notes::Recent().run(db);
    qry::Notes::Recent only_gen;
    const auto         tagged_recent = only_gen.set_tag("gen").run(db);
    qry::Notes::Pin    pin;
    const auto         pinned  = pin.set_id(n.id).set_pinned(1).run(db);
    qry::Notes::DropTagged drop;
    const auto         dropped = drop.set_tag("gen").run(db);
    say("generated: insert " + saved.summary() + " (id " + std::to_string(n.id) + "); batch " + batch.summary() +
        " (ids " + std::to_string(more[0].id) + "," + std::to_string(more[1].id) + "); recent " +
        std::to_string(recent.rows.size()) + ", tagged " + std::to_string(tagged_recent.rows.size()) +
        "; pin changed " + std::to_string(pinned.changes) + "; drop changed " + std::to_string(dropped.changes));

    return std::to_string(all.scalar.value_or(-1)) + " notes; newest \"" +
           newest.scalar.value_or("?") + "\", oldest \"" + oldest.scalar.value_or("?") + "\"";
}

// live.qry, from C++: a Database the layer owns the connections of. The frame
// thread's is opened here; run_async() opens the worker's own to the same file,
// and hands its answer back on the frame thread -- checked by the thread id.
void live()
{
    const std::string files = dil::platform::files_dir();
    const std::string dir   = files.empty() ? "/data/local/tmp" : files;
    const std::string path = dir + "/live.db";
    for (const char* suffix : { "", "-wal", "-shm" })
        remove((path + suffix).c_str());

    const auto opened = qry::live::open(path.c_str());
    say("live open: " + opened.summary());
    const auto migrated = qry::live::migrate();
    say("live migrate: " + migrated.summary());
    if (!opened.success || !migrated.success)
        return;

    qry::Live::Add add;
    add.set_title("from C++").set_stars(3);
    say("live add (blocking, this thread): " + add.run().summary());

    static const pid_t frame_thread = gettid();
    qry::Live::All     all;
    all.run_async([](const qry::Live::All::Result& r) {
        say("live all (async): " + r.summary() + ", " + std::to_string(r.row_count) + " row(s) into the model, " +
            std::to_string(app::live_rows().count()) + " in it now; on the frame thread: " +
            (gettid() == frame_thread ? "yes" : "NO"));
    });
    say("live all: submitted, " + std::to_string(dil::sql::qry::in_flight()) + " in flight");
}

} // namespace

int dil_main(dil::Application& app)
{
    const std::string line = exercise();
    say("done: " + line);
    live();
    return app.run<ui::Qryapp>();
}
