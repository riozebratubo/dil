#pragma once

// dil::async -- slow work off the frame thread, its result back on it.
//
//     dil::async([path] { return count_words(path); },          // a background thread
//                [](int words) { ui::Stats::set_words(words); }); // the frame thread
//
//     // With an owner: the answer is dropped if the owner has gone by then.
//     dil::async(this, [id] { return load_profile(id); },
//                [this](Profile p) { show(std::move(p)); });
//
//     // In order, on a worker of the app's own (one database connection, one device):
//     dil::async(db_worker, [id] { return read_row(id); }, [](Row r) { ... });
//
// What it stands for: a thread, a dil::post() back, and the question of whether
// what the answer is for still exists. `work` runs on a background thread and
// may take as long as it needs; `done` is called with what it returned (with
// nothing, when it returns nothing) on the frame thread, at the top of a
// frame, so it may touch a screen, a model or a global. Capture by value:
// `work` runs after the calling function has returned.
//
// The owner is a dil::Receiver or a DIL component -- what a signal's
// connect(receiver, ...) takes. `done` belongs to it: when the owner goes
// first, `done` is never called and what it captured is destroyed on the frame
// thread. The work itself is not interrupted; work that should stop early
// reads a flag of the app's own. With an owner, call from the frame thread.
//
// The background threads are a small pool shared by every call without a
// worker: started as work arrives (at most one per core, eight at most), each
// ending when there is no more -- an idle app holds none. Work given to it
// starts in the order given but ends in any order; for work that must run in
// order, name a dil::SerialWorker. Nothing here throws, like the rest of DIL.
//
// An app that never calls dil::async links none of it.

#include "dil/runtime/dil_signal.h"
#include "dil/runtime/dil_worker.h"

#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace dil {

namespace asyncd {

// `work` on one of the pool's threads.
void run(std::function<void()> work);

// What `work` returned, on its way to `done`; `fire` is what `done` is
// connected to when it has an owner, so the owner's going drops it.
template <class R>
struct Slot
{
    std::optional<R> value;
    Signal<>         fire;
};
template <>
struct Slot<void>
{
    Signal<> fire;
};

// `work`'s result into the slot (on the calling thread), then the task the
// frame thread runs with it.
template <class Work, class R = std::invoke_result_t<Work&>>
std::shared_ptr<Slot<R>> filled(Work& work, std::shared_ptr<Slot<R>> slot)
{
    if constexpr (std::is_void_v<R>)
        work();
    else
        slot->value.emplace(work());
    return slot;
}

template <class R, class Done>
void give(Slot<R>& slot, Done& done)
{
    if constexpr (std::is_void_v<R>)
        done();
    else
        done(std::move(*slot.value));
}

// The whole of it, over what runs the work: the pool, or a worker's queue.
template <class Run, class Work, class Done>
void start(Run&& run, Work work, Done done)
{
    using R = std::invoke_result_t<Work&>;
    // shared_ptr: a std::function is copyable, and a result need not be.
    auto slot = std::make_shared<Slot<R>>();
    auto d    = std::make_shared<Done>(std::move(done));
    run([slot, d, work = std::move(work)]() mutable {
        filled(work, slot);
        dil::post([slot = std::move(slot), d = std::move(d)] { give(*slot, *d); });
    });
}

template <class Run, class Owner, class Work, class Done>
void start_owned(Run&& run, Owner* owner, Work work, Done done)
{
    static_assert(std::is_base_of_v<Receiver, Owner> || std::is_base_of_v<Instance, Owner>,
                  "dil::async(owner, ...): the owner is a dil::Receiver or a DIL component, whose going "
                  "drops the answer; with no owner, leave it out");
    using R = std::invoke_result_t<Work&>;
    auto slot = std::make_shared<Slot<R>>();
    // `done` lives in the connection: the owner's going destroys it, here on
    // the frame thread, and the emit below then reaches nobody.
    slot->fire.connect(owner, [s = slot.get(), done = std::move(done)]() mutable { give(*s, done); });
    run([slot, work = std::move(work)]() mutable {
        filled(work, slot);
        // Moved, so the last hold on the slot -- and its signal -- is the
        // frame thread's, not this thread's.
        dil::post([slot = std::move(slot)] { slot->fire(); });
    });
}

} // namespace asyncd

// `work()` on a background thread, then `done(what it returned)` on the frame
// thread. From any thread.
template <class Work, class Done, class = std::enable_if_t<std::is_invocable_v<Work&>>>
void async(Work work, Done done)
{
    asyncd::start([](std::function<void()> f) { asyncd::run(std::move(f)); }, std::move(work), std::move(done));
}

// ... and `done` only while `owner` lives. From the frame thread.
template <class Owner, class Work, class Done, class = std::enable_if_t<std::is_invocable_v<Work&>>>
void async(Owner* owner, Work work, Done done)
{
    asyncd::start_owned([](std::function<void()> f) { asyncd::run(std::move(f)); }, owner, std::move(work),
                        std::move(done));
}

// The same, the work on `worker`'s own thread, after what was posted to it before.
template <class Work, class Done, class = std::enable_if_t<std::is_invocable_v<Work&>>>
void async(SerialWorker& worker, Work work, Done done)
{
    asyncd::start([&worker](std::function<void()> f) { worker.post(std::move(f)); }, std::move(work),
                  std::move(done));
}

template <class Owner, class Work, class Done, class = std::enable_if_t<std::is_invocable_v<Work&>>>
void async(SerialWorker& worker, Owner* owner, Work work, Done done)
{
    asyncd::start_owned([&worker](std::function<void()> f) { worker.post(std::move(f)); }, owner,
                        std::move(work), std::move(done));
}

// How many of the pool's threads are running work now, and how much waits for
// one: for a test, or an app that says "busy".
int async_running();
int async_waiting();

} // namespace dil
