// `global X controller` (2026-11-30): its body-less functions call the object
// registered with X::set_controller(), through the XController interface dilc
// writes; with none registered they do nothing and answer the default. A test
// registers a fake to see what the screen asks.
#include "controller_probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

struct FakePins : ui::PinsController
{
    std::vector<std::string> unpinned;
    std::string              pinnedKey = "a";
    std::string              prefix    = "pin ";

    void unpin(const ui::Ref& pin) override { unpinned.push_back(pin.screen + "#" + std::to_string(pin.at)); }
    bool isPinned(const std::string& key) const override { return key == pinnedKey; }
    std::string label(int at) const override { return prefix + std::to_string(at); }
};

// Registered for one test, and taken away after it.
struct Registered
{
    explicit Registered(ui::PinsController* c) { ui::Pins::set_controller(c); }
    ~Registered() { ui::Pins::set_controller(nullptr); }
};

} // namespace

DIL_TEST(GlobalController, calls_reach_the_registered_controller)
{
    FakePins   fake;
    Registered reg(&fake);
    VERIFY(ui::Pins::controller() == &fake);

    Screen<ui::ControllerProbe> s;
    s.frame();
    VERIFY(s->pinned());
    COMPARE(s->label(), std::string("pin 3"));

    s.call_with([](ui::ControllerProbe& p, const dil::Ctx& c) { p.fn_unpinIt(c); });
    COMPARE(fake.unpinned.size(), size_t(1));
    COMPARE(fake.unpinned[0], std::string("DISPLAY1#2"));
}

DIL_TEST(GlobalController, a_binding_follows_its_reads)
{
    FakePins   fake;
    Registered reg(&fake);
    Screen<ui::ControllerProbe> s;
    s.frame();
    COMPARE(s->label(), std::string("pin 3"));

    // label() reads(revision): a new revision is what re-reads it.
    fake.prefix = "app ";
    ui::Pins::set_revision(ui::Pins::revision() + 1);
    s.frame();
    COMPARE(s->label(), std::string("app 3"));
}

DIL_TEST(GlobalController, with_none_registered_a_call_does_nothing)
{
    ui::Pins::set_controller(nullptr);
    Screen<ui::ControllerProbe> s;
    s.frame();
    VERIFY(!s->pinned());                    // bool's default
    COMPARE(s->label(), std::string());      // string's default
    s.call_with([](ui::ControllerProbe& p, const dil::Ctx& c) { p.fn_unpinIt(c); });   // no crash
}

DIL_TEST(GlobalController, a_native_body_stays_its_own)
{
    ui::Pins::set_controller(nullptr);
    Screen<ui::ControllerProbe> s;
    s.frame();
    int got = 0;
    s.call_with([&](ui::ControllerProbe& p, const dil::Ctx& c) { got = p.fn_twiceOf(c, 21); });
    COMPARE(got, 42);
}
