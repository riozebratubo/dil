// C++ connecting to signals dilc declares (2026-11-08): `<name>_signal()` on a
// component and on a global hands a dil::SignalRef with dil::Signal's
// connect(). What C++ connects runs beside the .dil handlers rather than in
// place of them -- the one-slot set_on_<name>() it replaced overwrote the
// handler an outer component had installed -- and goes when either end does.
#include "signals_probe.dil.h"

#include "dil/runtime/dil_signal.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/test/dil_test_spy.h"

#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::SignalsProbe;

DIL_TEST(ComponentSignal, cpp_listeners_beside_the_dil_handler)
{
    Screen<Probe> s;
    s.frame();
    std::vector<std::string> heard;
    dil::Connection a = s->card().closed_signal().connect([&](const std::string& w) { heard.push_back("a" + w); });
    s->card().closed_signal().connect([&](const std::string& w) { heard.push_back("b" + w); });
    VERIFY(s->card().closed_signal().connected());

    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_closeCard(c, "x"); });
    COMPARE(s->outer(), 1);   // the outer handler still runs
    COMPARE(s->lastWhy(), std::string("x"));
    COMPARE(heard.size(), size_t(2));
    COMPARE(heard[0], std::string("ax"));
    COMPARE(heard[1], std::string("bx"));

    a.disconnect();
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_closeCard(c, "y"); });
    COMPARE(s->outer(), 2);
    COMPARE(heard.size(), size_t(3));
    COMPARE(heard[2], std::string("by"));
}

DIL_TEST(ComponentSignal, member_slots_and_receivers_that_go)
{
    struct Panel : dil::Receiver
    {
        int n = 0;
        void hit(int which) { n += which; }
    };
    Screen<Probe> s;
    s.frame();
    {
        Panel p;
        s->picked_signal().connect(&p, &Panel::hit);
        s.call_with([](Probe& q, const dil::Ctx& c) { q.fn_pick(c, 4); });
        COMPARE(p.n, 4);
    }
    VERIFY(!s->picked_signal().connected());   // the panel went: so did its connection
    s.call_with([](Probe& q, const dil::Ctx& c) { q.fn_pick(c, 1); });
}

DIL_TEST(ComponentSignal, spy_and_connect_hear_the_same_emission)
{
    Screen<Probe> s;
    s.frame();
    auto reflected = s.spy("picked");          // through reflection (DIL_HOOKS)
    dil::test::Spy typed(s->picked_signal());  // through the typed reference
    s.call_with([](Probe& q, const dil::Ctx& c) { q.fn_pick(c, 7); });
    COMPARE(reflected->count(), 1);
    COMPARE(typed.count(), 1);
    COMPARE(std::get<0>(typed.at(0)), 7);
}

DIL_TEST(ComponentSignal, the_instance_going_drops_the_connection)
{
    dil::Connection c;
    int n = 0;
    {
        Screen<Probe> s;
        s.frame();
        c = s->picked_signal().connect([&](int) { ++n; });
        VERIFY(c.connected());
    }
    VERIFY(!c.connected());
    c.disconnect();   // harmless
    COMPARE(n, 0);
}

DIL_TEST(GlobalSignal, cpp_hears_it_with_the_connections)
{
    Screen<Probe> s;
    s.frame();
    std::string heard;
    dil::ScopedConnection c = ui::Hub::toast_signal().connect([&](const std::string& t, int level) {
        heard += t + std::to_string(level) + ";";
    });
    // Between frames: held for the next one, as the .dil's handlers are.
    ui::Hub::toast("hi", 2);
    COMPARE(heard, std::string());
    s.frame();
    COMPARE(heard, std::string("hi2;"));
    COMPARE(s->lastToast(), std::string("hi2"));

    // A listener taking only the first argument.
    dil::ScopedConnection d = ui::Hub::toast_signal().connect([&](const std::string& t) { heard += "[" + t + "]"; });
    ui::Hub::toast("yo", 1);
    s.frame();
    COMPARE(heard, std::string("hi2;yo1;[yo]"));
    c.disconnect();
    d.disconnect();
    VERIFY(ui::Hub::toast_signal().connected());   // the Connections is still there
}

DIL_TEST(DilConnect, by_id_global_self_and_signal_to_signal)
{
    Screen<Probe> s;
    s.frame();
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_wire(c); });
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_wire(c); });   // again: connects nothing more

    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_closeCard(c, "z"); });
    COMPARE(s->outer(), 1);                      // the onClosed: written on the card still runs
    COMPARE(s->viaId(), 1);
    COMPARE(s->viaSender(), std::string("z+"));
    COMPARE(s->relayedText(), std::string("z"));   // closed -> relayed -> heardRelayed

    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_pick(c, 3); });
    COMPARE(s->viaSelf(), 3);                    // bare and through root are one connection

    ui::Hub::toast("t", 5);
    s.frame();
    COMPARE(s->viaGlobal(), 5);
    COMPARE(s->lastToast(), std::string("t5"));  // beside the Connections

    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_unwire(c); });
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_closeCard(c, "w"); });
    s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_pick(c, 3); });
    ui::Hub::toast("u", 5);
    s.frame();
    COMPARE(s->viaId(), 1);                      // disconnected
    COMPARE(s->viaSender(), std::string("w+"));  // still connected
    COMPARE(s->viaSelf(), 3);
    COMPARE(s->viaGlobal(), 5);
    COMPARE(s->relayedText(), std::string("zw"));
}

DIL_TEST(DilConnect, the_receiver_going_drops_a_global_connection)
{
    {
        Screen<Probe> s;
        s.frame();
        s.call_with([](Probe& p, const dil::Ctx& c) { p.fn_wire(c); });
    }
    // The screen went; a toast now must reach nothing of it.
    Screen<Probe> t;
    t.frame();
    ui::Hub::toast("x", 1);
    t.frame();
    COMPARE(t->viaGlobal(), 0);
    COMPARE(t->lastToast(), std::string("x1"));
}

DIL_TEST(DilConnect, a_copy_connects_an_instance_of_its_own)
{
    Screen<Probe> s;
    s.frames(6);   // each copy's Timer fires once
    COMPARE(s->rowsHeard(), 2);
}

DIL_TEST(DilConnect, an_inner_copy_connects_an_instance_of_its_outer_copy)
{
    Screen<Probe> s;
    s.frames(10);   // the inner Timers connect, then each outer card closes once
    COMPARE(s->nestedHeard(), 2);   // three inner copies, one connection per outer card
}
