#pragma once

// Spy, for C++ signals: records the arguments of every emission.
//
//     dil::test::Spy spy(controller.showError);
//     controller.connect();
//     COMPARE(spy.count(), 1);
//     COMPARE(std::get<0>(spy.at(0)), std::string("no roaster"));
//     VERIFY(spy.wait(500));          // pumps until the next one arrives
//
// A dil::Signal or a dilc signal's typed reference (`screen.picked_signal()`,
// `ui::UI::toast_signal()`) is deduced and disconnected by itself. Any other
// signal is anything with `id connect(callable)` and `disconnect(id)`, the
// callable taking the arguments. The spy's arguments are named in its type
// (Spy<int, std::string>), or deduced from the signal where a deduction
// guide says how -- written next to the signal type, in this namespace:
//
//     namespace dil::test {
//     template <typename... A> Spy(myapp::Signal<A...>&) -> Spy<A...>;
//     }
//
// Arguments are stored decayed (a `const std::string&` as a std::string).
// Emissions from another thread are recorded under a lock.

#include "dil/runtime/dil_signal.h"
#include "dil/test/dil_test_loop.h"

#include <functional>
#include <mutex>
#include <tuple>
#include <type_traits>
#include <vector>

namespace dil {
namespace test {

template <typename... Args>
class Spy
{
public:
    using Row = std::tuple<std::decay_t<Args>...>;

    // A dil::Signal, or a component's or global's signal by its typed
    // reference (`Spy spy(screen.picked_signal())`): its Connection.
    template <typename... S>
    explicit Spy(dil::Signal<S...>& s)
    {
        dil::Connection c = s.connect([this](const S&... a) { record(a...); });
        disconnect_       = [c]() mutable { c.disconnect(); };
    }
    template <typename... S>
    explicit Spy(dil::SignalRef<S...> s)
    {
        dil::Connection c = s.connect([this](const S&... a) { record(a...); });
        disconnect_       = [c]() mutable { c.disconnect(); };
    }

    // Any other signal type with `id connect(callable)` and `disconnect(id)`.
    template <typename Signal>
    explicit Spy(Signal& s)
    {
        auto id = s.connect([this](Args... a) { record(a...); });
        disconnect_ = [&s, id] { s.disconnect(id); };
    }
    ~Spy()
    {
        if (disconnect_)
            disconnect_();
    }

    Spy(const Spy&) = delete;
    Spy& operator=(const Spy&) = delete;

    int count() const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return (int)rows_.size();
    }
    int  size() const { return count(); }
    bool isEmpty() const { return count() == 0; }
    bool empty() const { return count() == 0; }

    Row at(int i) const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return rows_.at((size_t)i);
    }
    Row first() const { return at(0); }
    Row last() const
    {
        std::lock_guard<std::mutex> hold(lock_);
        return rows_.back();
    }
    Row take_first()
    {
        std::lock_guard<std::mutex> hold(lock_);
        Row r = rows_.front();
        rows_.erase(rows_.begin());
        return r;
    }
    Row takeFirst() { return take_first(); }
    void clear()
    {
        std::lock_guard<std::mutex> hold(lock_);
        rows_.clear();
    }

    // wait: pumps until a new emission arrives or `ms` passes.
    bool wait(int ms = 5000)
    {
        const int before = count();
        return wait_until([&] { return count() > before; }, ms);
    }

private:
    template <typename... X>
    void record(const X&... a)
    {
        std::lock_guard<std::mutex> hold(lock_);
        rows_.emplace_back(a...);
    }

    std::function<void()> disconnect_;
    mutable std::mutex    lock_;
    std::vector<Row>      rows_;
};

template <typename... A>
Spy(dil::Signal<A...>&) -> Spy<A...>;
template <typename... A>
Spy(dil::SignalRef<A...>) -> Spy<A...>;

} // namespace test
} // namespace dil
