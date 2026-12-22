#pragma once

// DIL Test, layer 3: dil::test::TestCaseBase, what a `TestCase`-rooted
// component's generated class derives from instead of dil::Component
// directly.
//
//     // counter.test.dil
//     CounterTest : TestCase {
//         Counter { id: c }
//         function test_tap() {
//             tap(c.incButton)      // or a selector string: tap("#incButton")
//             compare(c.count, 1)
//         }
//     }
//
// dilc gives the generated class (`ui::CounterTest`) this as its base, and
// compiles `verify`/`compare`/`tap`/... -- built-in functions that only exist
// inside a function of a TestCase -- into calls on `this`: `this` already
// has everything Screen<T> (layer 2) gives a C++ test, because TestCaseBase
// *is* a Component, so `this->build()`/`this->root()`/`this->type_info()`
// reach the generated class through ordinary virtual dispatch. No external
// Screen<T> wraps it -- dilc's own registration glue (dil_emit.cpp's
// testcase_registration()) constructs one instance for the whole suite,
// calls dil_test_begin_() once, then initTestCase()/init()/each test_*/
// cleanup()/cleanupTestCase(), and dil_test_end_() at the end.
//
// Action built-ins take a typed element reference (tap(c.incButton)) or a
// *selector string* (tap("#incButton"), by type, property and combinator too),
// the same grammar dil_test_find.h's Screen<T> uses. SignalSpy, 
// Test's action names, fuzzyCompare and ignoreWarning are built as well
// (dil/test/proof/g1 exercises them).
//
// What this does NOT give a test: a custom viewport (ScreenOptions) --
// TestCaseBase's own ScreenHost always uses the default 400x800dp @2.625,
// Screen<T>'s own defaults, since nothing in a .test.dil can pass one in.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_find.h"
#include "dil/test/dil_test_loop.h"
#include "dil/test/dil_test_screen.h"
#include "dil/test/dil_test_signal_spy.h"

#include <functional>
#include <string>

namespace dil {
namespace test {

class TestCaseBase : public dil::Component
{
public:
    TestCaseBase();
    ~TestCaseBase() override;

    // The generated class's build() (Component::build() is not virtual, so
    // a TestCase reaches its own through this; dilc writes the override).
    virtual void dil_tc_build_(dil::Ctx& c) = 0;

    // init/cleanup/initTestCase/cleanupTestCase are ordinary, optional DIL
    // functions (`function init() { ... }`), like any other -- generated as
    // fn_init() etc. on the derived class, present only when the .dil
    // declares one. dilc's own registration glue (dil_emit.cpp's
    // testcase_registration()) calls each only when it exists, so
    // TestCaseBase declares nothing for these names itself.

    // dilc's registration glue calls these once, right after construction
    // and right before destruction -- see dil_emit.cpp's
    // testcase_registration(). Not for a .test.dil to call itself.
    void dil_test_begin_();
    void dil_test_end_();

    // Runs `body` inside one real frame, this instance's own build() already
    // having run first -- exactly what Screen<T>::call() (dil_test_screen.h)
    // does for a UI test's fn_ methods, and for the same reason: a function
    // whose body writes a property (`n = 10`) is generated taking a
    // `const dil::Ctx&` (dilc's uses_ctx), the same shape a real handler
    // gets, whether or not the body actually reads it. dilc's own glue calls
    // every test_*/init/cleanup/initTestCase/cleanupTestCase through this,
    // never bare, so `ctx_` (a generated class's own member, set from
    // build()) is always fresh too.
    void dil_test_call_ctx_(const std::function<void(const dil::Ctx&)>& body) const;

    // One frame on this instance's virtual clock, its time after it in `now`:
    // what wait_until() (dil_test_loop.h) runs while a tryCompare/tryVerify
    // waits, between dil_test_begin_() and dil_test_end_().
    void dil_test_pump_frame_(double* now) const;

protected:
    // ---- the actions the Tc* built-ins compile a call to -----------------
    // Mirrors Screen<T>'s own (dil_test_screen.h): a selector's rect is
    // already screen px (dil_test_find.h), a plain x/y is dp like anything
    // else in a .dil and is scaled here.
    //
    // const: dilc marks a test_* function const whenever it writes no DIL
    // property of its own -- true of most (verify/compare have no state to
    // write either), unrelated to whether it calls one of these, which very
    // much have side effects. The frame clock and input session they touch
    // are `mutable`; build()/root(), genuinely non-const on dil::Component,
    // are reached through a const_cast in dil_test_frame_() for the same
    // reason -- this object is never really logically const, only DIL's own
    // notion of "const" (no property write) says so.

    // `wait(ms)` ("wait (virtual time)"): frames
    // at a fixed step until this instance's own clock has moved `ms`, the
    // same virtual time Screen<T>::advance() (layer 2) moves -- not
    // dil::test::wait() (dil_test_loop.h), which pumps the real clock for a
    // threaded test and has nothing to do with this instance's own frames.
    void   dil_test_advance_(int ms) const;
    void   dil_test_tap_sel_(const std::string& selector) const;
    void   dil_test_tap_xy_(float x, float y) const;
    void   dil_test_long_press_(const std::string& selector, int ms) const;
    void   dil_test_double_tap_(const std::string& selector) const;
    void   dil_test_swipe_(const std::string& selector, float dx, float dy, int ms) const;
    void   dil_test_key_click_(int key_code, int modifiers) const;
    void   dil_test_type_(const std::string& utf8_text) const;
    bool   dil_test_back_() const;

    // ---- Test action names ----------------
    // A target is a selector string; dilc turns a typed handle (`c.incButton`)
    // into its `#c/incButton` path. x/y are dp from the target's top-left,
    // NAN for its middle, as `undefined`. `delay` waits that long first.
    // A mouse is a mouse here (PointerDevice::Mouse), and modifiers are held
    // down around the action as their keys.
    enum MouseOp { MouseClick, MousePress, MouseRelease, MouseMove, MouseDoubleClick };
    void dil_test_mouse_(int op, const std::string& target, float x, float y, int button,
                         int modifiers, int delay) const;
    void dil_test_mouse_drag_(const std::string& target, float x, float y, float dx, float dy,
                              int button, int modifiers, int delay) const;
    void dil_test_mouse_wheel_(const std::string& target, float x, float y, float xd, float yd,
                               int modifiers, int delay) const;
    void dil_test_key_press_(int key_code, int modifiers, int delay) const;
    void dil_test_key_release_(int key_code, int modifiers, int delay) const;
    // dilc's encoded form of a key sequence literal: "key:mods,key:mods".
    void dil_test_key_sequence_(const std::string& encoded) const;

    // touchEvent(target).press(0, target, x, y).commit() -- each step is
    // queued and commit() sends them in one frame, as TouchEventSequence.
    class TouchSeq
    {
    public:
        explicit TouchSeq(const TestCaseBase* tc) : tc_(tc) {}
        TouchSeq& press(int id, const std::string& target, float x, float y);
        TouchSeq& move(int id, const std::string& target, float x, float y);
        TouchSeq& release(int id, const std::string& target, float x, float y);
        TouchSeq& stationary(int id);
        TouchSeq& commit();

    private:
        struct Step { char op; int id; float px, py; };
        const TestCaseBase* tc_;
        std::vector<Step>   steps_;
    };
    TouchSeq dil_test_touch_(const std::string& target) const;

public:
    // SignalSpy (a `SignalSpy { }` element): attached when the suite starts
    // (dilc's glue calls this), waited on in virtual time.
    void dil_test_spy_attach_(SignalSpy& spy, const char* target_path, const char* signal) const;

protected:
    bool dil_test_spy_wait_(SignalSpy& spy, int ms) const;

    // A target's point in screen px: dp `x`/`y` from its top-left, NAN for
    // its middle.
    void dil_test_point_(const std::string& target, float x, float y, float& px, float& py) const;

private:
    void  dil_test_frame_() const;
    float dil_test_dp_(float v) const { return v * scale_; }
    void  dil_test_tap_px_(float px, float py) const;
    void  dil_test_mods_(int modifiers, bool down) const;
    void  dil_test_delay_(int ms) const;

    mutable dil::input::Session* session_ = nullptr;
    mutable double                now_    = 0.0;
    float                         width_  = 400.0f;
    float                         height_ = 800.0f;
    float                         scale_  = 2.625f;   // dil::Ctx::scale: <serial>'s own
};

} // namespace test
} // namespace dil
