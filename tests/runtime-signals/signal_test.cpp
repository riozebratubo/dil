// dil::Signal (dil/runtime/dil_signal.h): Signal-and-slot connect for C++ -- lambdas
// with and without captures, member functions, listeners taking fewer
// arguments, receivers that disconnect when they go, connections changed and
// objects destroyed while an emit runs, queued calls, emits from another
// thread, and no allocation once the link pool has grown (2026-11-08).
#include "dil/runtime/dil_signal.h"

#include "dil/runtime/dil_after.h"
#include "dil/test/dil_test.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string g_log;

struct Panel : dil::Receiver
{
    std::string name;
    explicit Panel(std::string n)
        : name(std::move(n))
    {
    }
    void show(int v, const std::string& why) { g_log += name + ":" + std::to_string(v) + why + ";"; }
    void count(int v) { g_log += name + "#" + std::to_string(v) + ";"; }
};

struct Plain   // not a Receiver: nothing watches it
{
    int hits = 0;
    void hit() { ++hits; }
};

} // namespace

DIL_TEST(Signal, sizes)
{
    COMPARE(sizeof(dil::Signal<int, std::string>), sizeof(void*));
    COMPARE(sizeof(dil::Receiver), sizeof(void*));
    if (sizeof(void*) == 8)
        COMPARE(sizeof(dil::sig::Link), size_t(64));
}

DIL_TEST(Signal, nothing_connected)
{
    dil::Signal<int> s;
    VERIFY(!s.connected());
    s(1);   // nobody hears it
    s.emit(2);
}

DIL_TEST(Signal, lambdas_in_order_with_small_and_big_captures)
{
    dil::Signal<int, std::string> s;
    std::string seen;
    std::string* out = &seen;
    s.connect([](int, const std::string&) {});                                          // none
    s.connect([out](int v, const std::string& w) { *out += std::to_string(v) + w; });   // inline
    const std::string a = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", b = "b";
    s.connect([out, a, b](int v) { *out += "|" + std::to_string(v) + b + std::to_string(a.size()); });   // heap
    s(7, "x");
    COMPARE(seen, std::string("7x|7b43"));
    s(8, "y");
    COMPARE(seen, std::string("7x|7b438y|8b43"));
}

DIL_TEST(Signal, member_functions_and_prefix_arguments)
{
    g_log.clear();
    dil::Signal<int, std::string> s;
    Panel p("p");
    s.connect(&p, &Panel::show);
    s.connect(&p, &Panel::count);    // takes the first argument only
    Plain q;
    s.connect(&q, &Plain::hit);      // takes none
    s(3, "!");
    COMPARE(g_log, std::string("p:3!;p#3;"));
    COMPARE(q.hits, 1);
}

// Member pointers that are not a plain function's address: a virtual one, and
// one whose class is not the object's first base (its `this` is adjusted).
DIL_TEST(Signal, virtual_and_second_base_member_functions)
{
    struct First
    {
        int pad = 0;
    };
    struct Second
    {
        int n = 0;
        void add(int v) { n += v; }
        virtual void twice(int v) { n += 2 * v; }
        virtual ~Second() = default;
    };
    struct Both : First, Second
    {
        void twice(int v) override { n += 100 * v; }
    };
    dil::Signal<int> s;
    Both o;
    void (Both::*add)(int) = &Second::add;   // carries the adjustment
    s.connect(&o, add);
    s.connect(&o, &Both::twice);
    s.connect(static_cast<Second*>(&o), &Second::twice);
    s(1);
    COMPARE(o.n, 201);
}

DIL_TEST(Signal, receiver_going_drops_its_connections)
{
    g_log.clear();
    dil::Signal<int, std::string> s;
    {
        Panel p("p");
        s.connect(&p, &Panel::count);
        s.connect(&p, [&](int v) { g_log += "lam" + std::to_string(v) + ";"; });
        s(1, "");
        COMPARE(g_log, std::string("p#1;lam1;"));
        VERIFY(s.connected());
    }
    VERIFY(!s.connected());
    s(2, "");
    COMPARE(g_log, std::string("p#1;lam1;"));
}

DIL_TEST(Signal, connection_disconnect_and_outliving_its_sender)
{
    int n = 0;
    dil::Connection c;
    {
        dil::Signal<> s;
        c = s.connect([&] { ++n; });
        VERIFY(c.connected());
        s();
        c.disconnect();
        VERIFY(!c.connected());
        s();
        COMPARE(n, 1);
        c = s.connect([&] { ++n; });
    }
    VERIFY(!c.connected());   // the signal went: a stale Connection
    c.disconnect();           // harmless
    // The link it named is reused by a new connection: still stale.
    dil::Signal<> t;
    dil::Connection d = t.connect([&] { n += 10; });
    VERIFY(!c.connected());
    c.disconnect();
    t();
    COMPARE(n, 11);
    VERIFY(d.connected());
}

DIL_TEST(Signal, scoped_connection)
{
    int n = 0;
    dil::Signal<int> s;
    {
        dil::ScopedConnection c = s.connect([&](int v) { n += v; });
        s(2);
    }
    s(5);
    COMPARE(n, 2);
}

DIL_TEST(Signal, connect_and_disconnect_while_emitting)
{
    dil::Signal<> s;
    std::string seen;
    dil::Connection b, c;
    s.connect([&] {
        seen += "a";
        b.disconnect();                          // not called yet: never is
        s.connect([&] { seen += "n"; });         // heard from the next emit
    });
    b = s.connect([&] { seen += "b"; });
    c = s.connect([&] {
        seen += "c";
        c.disconnect();                          // itself, while running
    });
    s();
    COMPARE(seen, std::string("ac"));
    seen.clear();
    s();
    COMPARE(seen, std::string("an"));
}

DIL_TEST(Signal, sender_destroyed_by_its_own_listener)
{
    auto s = std::make_unique<dil::Signal<int>>();
    std::string seen;
    s->connect([&](int v) {
        seen += "1:" + std::to_string(v);
        s.reset();                               // the sender goes mid-emit
    });
    s->connect([&](int) { seen += "|2"; });      // disconnected with it: not called
    s->emit(4);
    COMPARE(seen, std::string("1:4"));
    VERIFY(!s);
}

DIL_TEST(Signal, receiver_destroyed_by_an_earlier_listener)
{
    g_log.clear();
    dil::Signal<int, std::string> s;
    auto p = std::make_unique<Panel>("p");
    s.connect([&](int) { p.reset(); });
    s.connect(p.get(), &Panel::count);
    s(1, "");
    COMPARE(g_log, std::string());
    VERIFY(s.connected());   // the first is still there
}

DIL_TEST(Signal, nested_emit_of_the_same_signal)
{
    dil::Signal<int> s;
    std::string seen;
    s.connect([&](int v) {
        seen += std::to_string(v);
        if (v > 0)
            s(v - 1);
    });
    s(3);
    COMPARE(seen, std::string("3210"));
}

DIL_TEST(Signal, signal_to_signal)
{
    dil::Signal<int, std::string> a;
    dil::Signal<int> b;
    int got = 0;
    b.connect([&](int v) { got = v; });
    a.connect(b);   // forwards the first argument, which is what b takes
    a(9, "x");
    COMPARE(got, 9);
}

DIL_TEST(Signal, signal_to_signal_target_destroyed)
{
    dil::Signal<int> a;
    int got = 0;
    {
        dil::Signal<int> b;
        b.connect([&](int v) { got = v; });
        dil::Connection c = a.connect(b);
        a(1);
        VERIFY(c.connected());
    }
    VERIFY(!a.connected());   // the forward went with its target
    a(2);                     // and does not reach a destroyed signal
    COMPARE(got, 1);
}

DIL_TEST(Signal, disconnect_all_and_receiver_disconnect_all)
{
    g_log.clear();
    dil::Signal<int, std::string> s;
    Panel p("p");
    s.connect(&p, &Panel::count);
    p.disconnect_all();
    s(1, "");
    COMPARE(g_log, std::string());
    int n = 0;
    s.connect([&] { ++n; });
    s.disconnect_all();
    s(1, "");
    COMPARE(n, 0);

    // What forwards into a signal is the other signal's connection: it stays
    // when this one drops its listeners (review 2026-11-11c: a model run against
    // random scripts found disconnect_all() cutting it too, so `a` never
    // reached `b`'s later listeners again).
    dil::Signal<int> a, b;
    dil::Connection  fwd = a.connect(b);
    int              heard = 0;
    b.connect([&](int v) { heard += v; });
    b.disconnect_all();
    VERIFY(fwd.connected());
    VERIFY(!b.connected());
    b.connect([&](int v) { heard += 10 * v; });
    a(2);
    COMPARE(heard, 20);
    // ...also when asked from inside its own emit: the rest of that emit is
    // not called, and a listener connected there hears the next one.
    dil::Signal<int> c;
    int              first = 0, second = 0, late = 0;
    c.connect([&](int) {
        ++first;
        c.disconnect_all();
        c.connect([&](int) { ++late; });
    });
    c.connect([&](int) { ++second; });
    c(1);
    COMPARE(first, 1);
    COMPARE(second, 0);
    COMPARE(late, 0);
    c(1);
    COMPARE(first, 1);
    COMPARE(late, 1);
}

DIL_TEST(Signal, queued_runs_at_the_next_frame_with_a_copy)
{
    dil::run_posted();
    dil::Signal<std::string> s;
    std::string seen;
    s.connect([&](const std::string& v) { seen += v; }, dil::queued);
    {
        std::string tmp = "late";
        s(tmp);
    }
    COMPARE(seen, std::string());
    dil::run_posted();
    COMPARE(seen, std::string("late"));

    // Disconnected before the frame: not called.
    dil::Connection c = s.connect([&](const std::string& v) { seen += "!" + v; }, dil::queued);
    s("x");
    c.disconnect();
    dil::run_posted();
    COMPARE(seen, std::string("latex"));
}

DIL_TEST(Signal, emit_from_another_thread_lands_on_the_frame_thread)
{
    dil::run_posted();   // this thread is the frame thread from here on
    dil::Signal<int> s;
    std::thread::id where;
    int got = 0;
    s.connect([&](int v) {
        got   = v;
        where = std::this_thread::get_id();
    });
    std::thread([&] { s(42); }).join();
    COMPARE(got, 0);   // not on the worker
    dil::run_posted();
    COMPARE(got, 42);
    VERIFY(where == std::this_thread::get_id());
}

DIL_TEST(Signal, emit_from_another_thread_to_a_signal_gone_since)
{
    dil::run_posted();
    int got = 0;
    {
        dil::Signal<int> s;
        s.connect([&](int v) { got = v; });
        std::thread([&] { s(1); }).join();
    }
    // A new signal at the same address must not receive the old delivery.
    dil::Signal<int> t;
    t.connect([&](int v) { got = 100 + v; });
    dil::run_posted();
    COMPARE(got, 0);
}

// ---- no allocation once the pool has grown ----------------------------------

namespace {
std::atomic<long> g_news{ 0 };
bool              g_count = false;
} // namespace

void* operator new(std::size_t n)
{
    if (g_count)
        g_news.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

DIL_TEST(Signal, no_allocation_after_warm_up)
{
    struct Obj : dil::Receiver
    {
        int n = 0;
        void hit(int) { ++n; }
    };
    dil::Signal<int> s;
    Obj o;
    for (int i = 0; i < 100; ++i)   // grow the pool
        s.connect(&o, &Obj::hit);
    s.disconnect_all();

    g_news  = 0;
    g_count = true;
    for (int round = 0; round < 50; ++round)
    {
        dil::Connection a = s.connect(&o, &Obj::hit);
        s.connect([&o](int v) { o.n += v; });
        s(1);
        a.disconnect();
        s.disconnect_all();
    }
    g_count = false;
    COMPARE(g_news.load(), 0L);
    COMPARE(o.n, 100);
}

// ---- review 2026-11-08 --------------------------------------------------------

namespace {
struct OwnsSignal
{
    dil::Signal<> sig;
};
void free_listener(int v) { g_log += "free" + std::to_string(v) + ";"; }
} // namespace

// A listener dropped by the sweep held the last reference to the object whose
// signal both dead links stood on: its destructor freed the sentinel under
// the other link, and the pool became a cycle (every later emit heard nothing).
DIL_TEST(SignalReview, sweep_drop_that_destroys_the_sender)
{
    dil::Signal<> trigger;
    auto owner = std::make_shared<OwnsSignal>();
    dil::Connection a = owner->sig.connect([] {});
    dil::Connection b = owner->sig.connect([keep = owner] {});
    owner.reset();
    trigger.connect([&] {
        a.disconnect();
        b.disconnect();
    });
    trigger();

    dil::Signal<> y;
    int n = 0;
    for (int i = 0; i < 4; ++i)
        y.connect([&n] { ++n; });
    y();
    COMPARE(n, 4);
}

// A worker that emits before the frame thread has done anything must not make
// the frame thread "another" thread for good: it emitted first and claimed it,
// and from then on every frame-thread emit was posted, and posted again.
DIL_TEST(SignalReview, a_worker_emitting_first_claims_nothing)
{
    dil::sig::g_frame_thread.store(std::thread::id());   // as at start-up: no frame yet
    dil::Signal<int> s;
    std::atomic<int> heard{ 0 };
    std::thread([&] { s(1); }).join();   // nothing connected yet, nothing claimed
    s.connect([&](int) { ++heard; });
    s(2);
    COMPARE(heard.load(), 1);            // at once, on this thread
    dil::run_posted();                   // the frame loop: this is the frame thread
    s(3);
    COMPARE(heard.load(), 2);
    std::thread([&] { s(4); }).join();
    COMPARE(heard.load(), 2);            // a worker's: for the next frame
    dil::run_posted();
    COMPARE(heard.load(), 3);
    dil::run_posted();
    COMPARE(heard.load(), 3);            // and only once
}

DIL_TEST(SignalReview, a_plain_function_queued_and_a_non_const_reference)
{
    dil::run_posted();
    g_log.clear();
    dil::Signal<int> s;
    s.connect(&free_listener, dil::queued);       // was ambiguous with connect(receiver, f)
    s.connect(&free_listener);
    dil::Signal<std::string> t;
    std::string got;
    t.connect([&](std::string& v) { v += "!"; got = v; });   // a copy
    s(4);
    t("x");
    COMPARE(g_log, std::string("free4;"));
    dil::run_posted();
    COMPARE(g_log, std::string("free4;free4;"));
    COMPARE(got, std::string("x!"));
}

// The queued path copied into std::tuple<A&...> from const data: a listener
// taking a non-const reference did not compile queued (it did, as a copy, direct).
DIL_TEST(SignalReview, a_queued_listener_may_take_a_non_const_reference)
{
    dil::run_posted();
    dil::Signal<std::string> t;
    std::string              got;
    t.connect([&](std::string& v) { v += "!"; got = v; }, dil::queued);
    t("x");
    COMPARE(got, std::string());
    dil::run_posted();
    COMPARE(got, std::string("x!"));
}

#ifdef NDEBUG   // a debug build asserts
DIL_TEST(SignalReview, a_signal_connected_to_itself_is_refused)
{
    dil::Signal<int> s;
    dil::Connection c = s.connect(s);
    VERIFY(!c.connected());
    VERIFY(!s.connected());
    s(1);   // and does not recurse
}
#endif

// A delivery dropped unrun -- the queue cleared -- gives its count back.
DIL_TEST(SignalReview, a_dropped_delivery_gives_its_count_back)
{
    dil::run_posted();
    {
        dil::Signal<int> s;
        s.connect([](int) {});
        std::thread([&] { s(1); }).join();
        VERIFY(dil::sig::g_posted_emits.load() > 0);
        dil::cancel_all_timers();   // drops what was posted
    }
    COMPARE(dil::sig::g_posted_emits.load(), 0);
}

// Round 2. A signal destroyed with nothing emitting walked its ring freeing as
// it went: a listener's callable, dropped, disconnected the next link, whose
// `next` the walk then followed into the free list.
DIL_TEST(SignalReview, destroying_a_signal_whose_listener_drop_disconnects_the_next)
{
    {
        dil::Signal<> sig;
        auto holder = std::make_shared<dil::ScopedConnection>();
        sig.connect([holder] {});       // dropping it releases holder...
        *holder = sig.connect([] {});   // ...which disconnects this one
        holder.reset();
    }
    dil::Signal<> y;
    int n = 0;
    for (int i = 0; i < 4; ++i)
        y.connect([&n] { ++n; });
    y();
    COMPARE(n, 4);
}

DIL_TEST(SignalReview, a_const_receiver)
{
    struct Panel : dil::Receiver
    {
        mutable int n = 0;
        void hit(int v) const { n += v; }
    };
    dil::Signal<int> s;
    const Panel p;
    s.connect(&p, &Panel::hit);
    s(2);
    COMPARE(p.n, 2);
}
