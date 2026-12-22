// dil::sql::qry's threads: per-thread connections and the database worker.
// See the "Threads" section of dil_sql_qry.h for what they are for.
//
// A translation unit of its own, and the only one of dil::sql that names the
// frame-task hook (dil.h), so an app that runs every query on the thread it is
// on links neither this nor a thread.

#include "dil/sql/dil_sql_qry.h"

#include "dil/runtime/dil.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace dil {
namespace sql {
namespace qry {

//-----------------------------------------------------------------------------
// A per_thread database's Home
//-----------------------------------------------------------------------------

struct Home::Impl
{
    mutable std::mutex m;
    std::string        path;
    Options            options;
    bool               open = false;
    uint64_t           generation = 0;
};

namespace {

// Never reused across the process: a ThreadConn that outlived a deleted Home
// can then never match a new Home the allocator placed at the same address --
// its remembered generation belongs to the old one alone.
std::atomic<uint64_t> g_home_generation{ 0 };

// One thread's connection to one Home. Closed, with the thread, when the
// thread_local goes.
struct ThreadConn
{
    const void* home = nullptr;
    uint64_t    generation = 0;
    Database    db;
};

std::vector<std::unique_ptr<ThreadConn>>& thread_conns()
{
    thread_local std::vector<std::unique_ptr<ThreadConn>> v;
    return v;
}

} // namespace

Home::Home()
    : impl_(new Impl)
{
}

Home::~Home()
{
    delete impl_;
}

bool Home::is_open() const
{
    std::lock_guard<std::mutex> l(impl_->m);
    return impl_->open;
}

bool Home::where(std::string& path, Options& options) const
{
    std::lock_guard<std::mutex> l(impl_->m);
    path    = impl_->path;
    options = impl_->options;
    return impl_->open;
}

Database* Home::connection(std::string* why)
{
    std::string path;
    Options     options;
    uint64_t    gen = 0;
    {
        std::lock_guard<std::mutex> l(impl_->m);
        if (!impl_->open)
        {
            if (why)
                *why = "the database is not open: call open(path) once first";
            return nullptr;
        }
        path    = impl_->path;
        options = impl_->options;
        gen     = impl_->generation;
    }

    auto& mine = thread_conns();
    ThreadConn* tc = nullptr;
    for (auto& c : mine)
        if (c->home == this)
            tc = c.get();
    if (!tc)
    {
        mine.emplace_back(new ThreadConn);
        tc       = mine.back().get();
        tc->home = this;
    }
    if (tc->db.is_open() && tc->generation == gen)
        return &tc->db;

    if (!tc->db.open(path.c_str(), options))
    {
        if (why)
            *why = "cannot open " + path + ": " + tc->db.error();
        return nullptr;
    }
    tc->generation = gen;
    return &tc->db;
}

Outcome Home::open(const char* path, const Options& options)
{
    Outcome o;
    const Clock clk;
    {
        std::lock_guard<std::mutex> l(impl_->m);
        impl_->path       = path ? path : "";
        impl_->options    = options;
        impl_->open       = true;
        impl_->generation = g_home_generation.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    std::string why;
    if (!connection(&why))
    {
        {
            std::lock_guard<std::mutex> l(impl_->m);
            impl_->open = false;
        }
        set_failure(o, clk, Failure::NotOpen, why);
        return o;
    }
    o.success    = true;
    o.elapsed_us = clk.elapsed_us();
    return o;
}

void Home::close()
{
    std::string was;
    {
        std::lock_guard<std::mutex> l(impl_->m);
        was               = impl_->open ? impl_->path : std::string();
        impl_->open       = false;
        impl_->generation = g_home_generation.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    // The worker's connection to that file goes too, so that the file can be
    // deleted or replaced.
    if (!was.empty())
        release_connections(was.c_str());
    auto& mine = thread_conns();
    for (size_t i = 0; i < mine.size(); ++i)
        if (mine[i]->home == this)
        {
            mine.erase(mine.begin() + (long)i);
            break;
        }
}

//-----------------------------------------------------------------------------
// The worker
//-----------------------------------------------------------------------------

namespace detail {

struct Worker;

struct JobState
{
    Job                     job;
    std::shared_ptr<Worker> worker;          // the queue it went to
    std::atomic<bool>       cancelled{ false };
    std::atomic<bool>       retired{ false };   // counted out of in_flight(): delivered, dropped or cancelled
};

struct Worker
{
    std::mutex                            m;
    std::condition_variable               cv;
    std::deque<std::shared_ptr<JobState>> queue;
    std::shared_ptr<JobState>             running;
    Database*                             running_db = nullptr;
    bool                                  alive = false;   // a thread is at work (or about to be)
    bool                                  drop = false;    // let the connection go, between jobs
    std::string                           path;
    Options                               options;
};

} // namespace detail

namespace {

using detail::JobState;
using detail::Worker;

std::atomic<int> g_in_flight{ 0 };
std::atomic<int> g_idle_ms{ 5000 };

std::mutex                 g_ready_m;
std::deque<std::function<void()>> g_ready;

// Counted out exactly once, however it ends.
void retire(JobState& s)
{
    if (!s.retired.exchange(true))
        --g_in_flight;
}

void hand_over(std::shared_ptr<JobState> s)
{
    {
        std::lock_guard<std::mutex> l(g_ready_m);
        g_ready.push_back([s]() {
            if (!s->cancelled.load() && s->job.deliver)
                s->job.deliver();
            retire(*s);
        });
    }
    dil::wake_host();
}

void install_hook()
{
    static std::atomic<bool> done{ false };
    if (!done.exchange(true))
        dil::add_frame_task_hook(&pump);
}

// The workers are made as they are needed and never freed: a detached thread
// may still be looking at one when the process ends. Namespace scope, built
// before main while there is one thread: DIL has -fno-threadsafe-statics, and
// two threads submitting their first job at once raced the function-local
// statics these were (review 2026-11-04d).
std::mutex&                                     g_workers_m = *new std::mutex;
std::map<std::string, std::shared_ptr<Worker>>& g_workers   = *new std::map<std::string, std::shared_ptr<Worker>>;

std::mutex&                                     workers_mutex() { return g_workers_m; }
std::map<std::string, std::shared_ptr<Worker>>& workers() { return g_workers; }

void worker_loop(std::shared_ptr<Worker> w)
{
    Database conn;   // this thread's, and nobody else's

    for (;;)
    {
        std::shared_ptr<JobState> job;
        {
            std::unique_lock<std::mutex> l(w->m);
            if (!w->cv.wait_for(l, std::chrono::milliseconds(g_idle_ms.load()),
                                [&] { return !w->queue.empty() || w->drop; }))
            {
                // Idle: the thread ends, and with it the connection. The next
                // job starts another. Closed before `alive` goes down, under
                // the lock: release_connections() takes "not alive" to mean no
                // connection is open, and may delete the file right after.
                conn.close();
                w->alive = false;
                w->cv.notify_all();
                break;
            }
            if (w->drop)
            {
                // release_connections(): the file is about to be closed, replaced
                // or deleted, and this connection must not outlive that. What is
                // queued opens another.
                w->drop = false;
                conn.close();
                w->cv.notify_all();   // release_connections() is waiting for this
            }
            if (w->queue.empty())
                continue;
            job = w->queue.front();
            w->queue.pop_front();
            if (job->cancelled.load())
            {
                retire(*job);
                continue;
            }
            w->running = job;
        }

        bool ready = conn.is_open();
        std::string why;
        if (!ready)
        {
            ready = conn.open(w->path.c_str(), w->options);
            if (!ready)
                why = "the worker cannot open " + w->path + ": " + conn.error();
        }
        bool cancelled = false;
        {
            std::lock_guard<std::mutex> l(w->m);
            w->running_db = ready ? &conn : nullptr;
            // Cancelled while the connection opened: cancel() found no
            // running_db to interrupt, so the job would have run to its end.
            // From here on cancel() interrupts it, bar the moment before its
            // first step (sqlite3_interrupt() with nothing running does nothing).
            cancelled = job->cancelled.load();
        }
        if (!cancelled)
        {
            if (ready)
            {
                if (job->job.work)
                    job->job.work(conn);
            }
            else if (job->job.fail)
                job->job.fail(Failure::NotOpen, why);
        }
        {
            std::lock_guard<std::mutex> l(w->m);
            w->running.reset();
            w->running_db = nullptr;
        }
        hand_over(job);
    }
    // conn closes here, on the thread that opened it.
}

} // namespace

void fail_outcome(Outcome& o, Failure why, std::string message)
{
    const Clock c;
    set_failure(o, c, why, std::move(message));
}

Handle submit(const Target& target, Job job)
{
    install_hook();

    auto s = std::make_shared<JobState>();
    s->job = std::move(job);
    ++g_in_flight;

    Handle h;
    h.s_ = s;

    // A job that cannot run says so through its own `fail`, on the worker's
    // side of the fence: no thread is started for it, and it is delivered like
    // any answer, on the next frame.
    const bool memory = target.path.empty() || target.path == ":memory:" ||
                        target.path.compare(0, 13, "file::memory:") == 0;
    if (target.closed || memory)
    {
        const std::string why =
            target.closed
                ? "the database is not open: call open(path) once first"
                : "run_async() needs a database file: every connection to an in-memory database is a "
                  "different, empty one, so the worker's would see nothing";
        if (s->job.fail)
            s->job.fail(Failure::NotOpen, why);
        hand_over(s);
        return h;
    }

    std::shared_ptr<Worker> w;
    {
        std::lock_guard<std::mutex> l(workers_mutex());
        const std::string key = target.path + (target.options.read_only ? "\nro" : "\nrw");
        auto&             slot = workers()[key];
        if (!slot)
        {
            slot          = std::make_shared<Worker>();
            slot->path    = target.path;
            slot->options = target.options;
        }
        w = slot;
    }

    s->worker = w;
    bool start = false;
    {
        std::lock_guard<std::mutex> l(w->m);
        w->queue.push_back(s);
        if (!w->alive)
        {
            w->alive = true;
            start    = true;
        }
    }
    if (start)
        std::thread(worker_loop, w).detach();
    else
        w->cv.notify_one();
    return h;
}

bool Handle::active() const
{
    return s_ && !s_->retired.load() && !s_->cancelled.load();
}

void Handle::cancel()
{
    if (!s_)
        return;
    if (s_->cancelled.exchange(true))
        return;
    if (std::shared_ptr<Worker> w = s_->worker)
    {
        std::lock_guard<std::mutex> l(w->m);
        if (w->running == s_ && w->running_db)
            w->running_db->interrupt();
    }
    // A job still waiting in a queue is skipped when the worker reaches it; one
    // whose answer is waiting for the frame is dropped there. Either way it is
    // counted out now, so in_flight() does not wait on a thing nobody wants.
    retire(*s_);
}

void pump()
{
    std::deque<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> l(g_ready_m);
        batch.swap(g_ready);
    }
    for (auto& f : batch)
        f();
}

int in_flight()
{
    return g_in_flight.load();
}

void set_worker_idle_ms(int ms)
{
    g_idle_ms = ms < 1 ? 1 : ms;
}

void release_connections(const char* path)
{
    std::vector<std::shared_ptr<Worker>> hit;
    {
        std::lock_guard<std::mutex> l(workers_mutex());
        for (auto& kv : workers())
            if (!path || kv.second->path == path)
                hit.push_back(kv.second);
    }
    for (auto& w : hit)
    {
        std::unique_lock<std::mutex> l(w->m);
        if (!w->alive)
            continue;   // no thread, so no connection
        w->drop = true;
        w->cv.notify_all();
        // The worker lets go between jobs. One in the middle of a long statement
        // is not waited for: a bounded wait, then this returns anyway.
        w->cv.wait_for(l, std::chrono::milliseconds(2000), [&] { return !w->drop || !w->alive; });
    }
}

//-----------------------------------------------------------------------------
// The registry, on this thread's connection
//-----------------------------------------------------------------------------

namespace {

// One registry job: the result lives here, between the worker and the frame.
Handle run_desc_async(const QueryDesc* d, const char* id, Target t, const Fields& params,
                      std::function<void(const TextResult&)> done)
{
    auto        r      = std::make_shared<TextResult>();
    auto        clock  = std::make_shared<Clock>();
    std::string sid    = id ? id : "";
    Job         job;
    if (!d)
    {
        // Nothing to run: the worker of a closed target says so, and the
        // answer is NoQuery rather than what it says.
        t.closed = true;
        job.fail = [r, clock, sid](Failure, std::string) {
            set_failure(*r, *clock, Failure::NoQuery,
                        "no query is registered under the id \"" + sid + "\"");
        };
    }
    else
    {
        job.work = [r, d, params](Database& db) { *r = d->run(db, params); };
        job.fail = [r, clock](Failure why, std::string message) {
            set_failure(*r, *clock, why, std::move(message));
        };
    }
    job.deliver = [r, done]() {
        if (done)
            done(*r);
    };
    return submit(t, std::move(job));
}

} // namespace

Handle run_async(Database& db, const char* id, const Fields& params,
                 std::function<void(const TextResult&)> done)
{
    return run_desc_async(find_query(id), id, Target::of(db), params, std::move(done));
}

Handle run_async(const char* id, const Fields& params, std::function<void(const TextResult&)> done)
{
    const QueryDesc* d = find_query(id);
    Target           t;
    if (d && d->home)
        t = Target::of(d->home());
    else
        t.closed = true;
    if (d && !d->home)
    {
        // A Database whose connection is the app's: NotOpen, saying which call takes it.
        auto        r    = std::make_shared<TextResult>();
        auto        clk  = std::make_shared<Clock>();
        std::string what = std::string(id) + " belongs to a database whose connection is the app's: "
                                             "run_async(db, id, params, done) takes it";
        Job job;
        job.fail    = [r, clk, what](Failure, std::string) { set_failure(*r, *clk, Failure::NotOpen, what); };
        job.deliver = [r, done]() {
            if (done)
                done(*r);
        };
        return submit(t, std::move(job));
    }
    return run_desc_async(d, id, t, params, std::move(done));
}

TextResult run(const char* id, const Fields& params)
{
    TextResult   r;
    const Clock  c;
    const QueryDesc* d = find_query(id);
    if (!d)
    {
        set_failure(r, c, Failure::NoQuery,
                    std::string("no query is registered under the id \"") + (id ? id : "") + "\"");
        return r;
    }
    if (!d->home)
    {
        set_failure(r, c, Failure::NotOpen,
                    std::string(id) + " belongs to a database whose connection is the app's: "
                    "run(db, id, params) takes it");
        return r;
    }
    std::string why;
    Database*   conn = d->home().connection(&why);
    if (!conn)
    {
        set_failure(r, c, Failure::NotOpen, why);
        return r;
    }
    return d->run(*conn, params);
}

} // namespace qry
} // namespace sql
} // namespace dil
