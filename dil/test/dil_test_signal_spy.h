#pragma once

// SignalSpy, for a DIL component's own signals.
//
//     dil::test::Screen<ui::Counter> s;
//     dil::test::SignalSpy spy(*s, "clicked");      // or s.spy("clicked"),
//     s.tap("#inc");                                //    s.spy("#card", "picked")
//     COMPARE(spy.count(), 1);
//     COMPARE(spy.value(0, 0).as_int(), 3);         // first emission, first argument
//
// It hears the signal through the component's reflection tables (DIL_HOOKS):
// CallbackInfo::attach connects it beside whatever else hears the signal -- the
// parent's `onClicked:`, a Connections, C++'s connects -- and after the .dil
// handlers, on the instance's ring (dil_signal.h). Any number of spies
// on any number of instances. Arguments are kept as dil::Values (an enum as its
// number with its description, a struct by fields). A TestCase's `SignalSpy`
// element is one of these; dilc reads its arguments back typed.
//
// For a C++ signal (dil::Signal, connect/disconnect), dil_test_spy.h's
// Spy<Args...> is the typed equivalent.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_reflect.h"

#include <string>
#include <vector>

namespace dil {
namespace test {

class SignalSpy
{
public:
    SignalSpy() = default;
    SignalSpy(Component& target, const std::string& signal) { attach(target, signal); }
    ~SignalSpy() { detach(); }

    SignalSpy(const SignalSpy&)            = delete;
    SignalSpy& operator=(const SignalSpy&) = delete;

    // Starts listening, after letting go of whatever it heard before. False
    // (and valid() false) when `target` has no signal of that name, or the
    // build has no reflection.
    bool attach(Component& target, const std::string& signal)
    {
        detach();
        rows_.clear();
        name_ = signal;
#if defined(DIL_HOOKS)
        const TypeInfo* ti = target.type_info();
        const CallbackInfo* cb = ti ? ti->find_callback(signal.c_str()) : nullptr;
        if (!cb || !cb->attach)
            return false;
        target_ = &target;
        info_   = cb;
        link_   = cb->attach(&target, &SignalSpy::sink, this);   // dropped if the target goes
        return true;
#else
        (void)target;
        return false;
#endif
    }

    void detach()
    {
        link_.disconnect();
        target_ = nullptr;
        info_   = nullptr;
    }

    bool valid() const { return info_ != nullptr; }
    const std::string& signal_name() const { return name_; }

    int  count() const { return (int)rows_.size(); }
    int  size() const { return count(); }
    bool isEmpty() const { return rows_.empty(); }
    bool empty() const { return rows_.empty(); }
    void clear() { rows_.clear(); }

    // One emission's arguments.
    const std::vector<Value>& at(int i) const
    {
        static const std::vector<Value> none;
        return i >= 0 && (size_t)i < rows_.size() ? rows_[(size_t)i] : none;
    }
    const std::vector<Value>& last() const { return at(count() - 1); }
    std::vector<Value> take_first()
    {
        if (rows_.empty())
            return {};
        std::vector<Value> r = rows_.front();
        rows_.erase(rows_.begin());
        return r;
    }
    std::vector<Value> takeFirst() { return take_first(); }

    // Emission `i`'s argument `j`, or a default Value when there is none.
    const Value& value(int i, int j) const
    {
        static const Value none;
        const std::vector<Value>& r = at(i);
        return j >= 0 && (size_t)j < r.size() ? r[(size_t)j] : none;
    }

    // Every emission, oldest first -- `signalArguments`.
    const std::vector<std::vector<Value>>& signal_arguments() const { return rows_; }

private:
    static void sink(void* ctx, const char*, const Value* args, int n)
    {
        SignalSpy* self = static_cast<SignalSpy*>(ctx);
        self->rows_.emplace_back(args, args + n);
    }

    Component*                      target_ = nullptr;
    const CallbackInfo*             info_   = nullptr;
    Connection                      link_;
    std::string                     name_;
    std::vector<std::vector<Value>> rows_;
};

} // namespace test
} // namespace dil
