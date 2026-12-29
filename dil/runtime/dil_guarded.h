// dil::Guarded<T> -- a value and the lock that goes with it, as one thing.
//
//     struct Stats { int done = 0; std::string last; };
//     dil::Guarded<Stats> stats;
//
//     stats.with([&](Stats& s) { s.done += 1; s.last = name; });   // locked for the call
//     const int done = stats.with([](const Stats& s) { return s.done; });
//     const Stats copy = stats.get();                              // a copy, taken under the lock
//     stats.set(Stats{});
//
//     dil::Guarded<std::vector<Job>> inbox;
//     inbox.with([&](auto& q) { q.push_back(job); });              // any thread
//     for (Job& j : inbox.take()) run(j);                          // all of it, the queue left empty
//
//     auto s = stats.lock();     // for several statements: locked until `s` goes
//     s->done += 1;
//
// In place of a std::mutex written beside the data it protects and a
// std::lock_guard remembered at every use: the value cannot be reached
// without the lock, so "touched without it" is not a mistake left to make.
//
// Header-only, and exactly a std::mutex beside a T: nothing is allocated and
// nothing is virtual. The functions passed to with() are called in place.
//
// The usual rules of a lock still hold: keep what is done under it short,
// call nothing from inside with() that takes the same Guarded again (it does
// not nest), and never keep a reference to the value past the lock -- copy
// out what is needed. To hand a result to the screen from another thread, see
// dil::async and dil::post (dil_async.h, dil_after.h).
#pragma once

#include <mutex>
#include <utility>

namespace dil {

template <class T>
class Guarded
{
public:
    Guarded() = default;
    template <class A, class... More>
    explicit Guarded(A&& first, More&&... more) : value_(std::forward<A>(first), std::forward<More>(more)...)
    {
    }
    Guarded(const Guarded&)            = delete;
    Guarded& operator=(const Guarded&) = delete;

    // `f(value)` with the lock held; what `f` returns is returned.
    template <class F>
    decltype(auto) with(F&& f)
    {
        std::lock_guard<std::mutex> hold(lock_);
        return std::forward<F>(f)(value_);
    }
    template <class F>
    decltype(auto) with(F&& f) const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return std::forward<F>(f)(value_);
    }

    // A copy of the value.
    T get() const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return value_;
    }

    void set(T v)
    {
        std::lock_guard<std::mutex> hold(lock_);
        value_ = std::move(v);
    }

    // The value moved out and a fresh `T()` left in its place: everything a
    // queue has gathered, for working through with the lock released.
    T take()
    {
        T out{};
        std::lock_guard<std::mutex> hold(lock_);
        std::swap(out, value_);
        return out;
    }

    // The value, locked for as long as the answer lives: `auto v = g.lock();
    // v->field = 1;`. Keep it in a block of its own.
    class Locked
    {
    public:
        T* operator->() const { return value_; }
        T& operator*() const { return *value_; }

    private:
        friend class Guarded;
        Locked(std::mutex& m, T& v) : hold_(m), value_(&v) {}
        std::unique_lock<std::mutex> hold_;
        T*                           value_;
    };
    Locked lock() { return Locked(lock_, value_); }

private:
    mutable std::mutex lock_;
    T                  value_{};
};

} // namespace dil
