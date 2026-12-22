// s1 follow-ups (user's answers, 2026-10-20): what the two do at run time, on
// s1_screen.dil.
//
//   pwsh -File tests/regress/compiler-1019/s1/fix/dtest/s1-dtest.ps1
#include "s1_screen.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

std::string n(int v) { return std::to_string(v); }

} // namespace

// M5: while `when` holds the Binding's value wins; when it stops, a plain
// property gets the value it had back, and one with a binding its binding.
DIL_TEST(S1Binding, own_property_switches_and_restores)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    COMPARE(s->title(), std::string("a"));
    COMPARE(s->doubled(), 4);

    s.call(&ui::S1Screen::fn_toggle);   // on
    s.frames(2);
    COMPARE(s->title(), std::string("b"));
    COMPARE(s->shown(), std::string("b!"));   // what reads it follows
    COMPARE(s->doubled(), 100);

    s.call(&ui::S1Screen::fn_bump);     // base 3: the binding is outranked
    s.frames(2);
    EXPECT2(s->doubled() == 100, "the Binding still wins (" + n(s->doubled()) + ")");

    s.call(&ui::S1Screen::fn_toggle);   // off
    s.frames(2);
    COMPARE(s->title(), std::string("a"));
    COMPARE(s->shown(), std::string("a!"));
    EXPECT2(s->doubled() == 6, "its own binding is back, base * 2 (" + n(s->doubled()) + ")");

    s.call(&ui::S1Screen::fn_bump);     // base 4: the binding follows again
    s.frames(2);
    EXPECT2(s->doubled() == 8, "and follows base again (" + n(s->doubled()) + ")");
}

DIL_TEST(S1Binding, plain_value_restored_is_the_last_one)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    s.call_with([](ui::S1Screen& x, const dil::Ctx& c) { x.fn_setTitle(c, "z"); });
    s.frames(1);
    s.call(&ui::S1Screen::fn_toggle);
    s.frames(2);
    COMPARE(s->title(), std::string("b"));
    s.call(&ui::S1Screen::fn_toggle);
    s.frames(2);
    COMPARE(s->title(), std::string("z"));
}

DIL_TEST(S1Binding, alias_writes_what_it_points_at)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    const std::string green = s->bandText();
    s.call(&ui::S1Screen::fn_toggle);
    s.frames(2);
    EXPECT2(s->bandText() != green, "the band turned (" + s->bandText() + ")");
    s.call(&ui::S1Screen::fn_toggle);
    s.frames(2);
    COMPARE(s->bandText(), green);
}

// S1-7: decide(mouse) sets mouse.accepted = false on the left half, so the
// press goes through to the MouseArea under it.
DIL_TEST(S1MouseEvent, function_lets_the_press_through)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    s.tap(50.0f, 150.0f);
    s.frames(1);
    EXPECT2(s->under() == 1 && s->over() == 0,
            "left: through to the one under (under " + n(s->under()) + ", over " + n(s->over()) + ")");
    s.tap(250.0f, 150.0f);
    s.frames(1);
    EXPECT2(s->under() == 1 && s->over() == 1,
            "right: the top one took it (under " + n(s->under()) + ", over " + n(s->over()) + ")");
}

// S1-7 in a delegate: the delegate's own function is inlined at its call, and
// its `ev.accepted = false` is the MouseArea's.
DIL_TEST(S1MouseEvent, delegate_function_lets_the_press_through)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    s.tap(50.0f, 250.0f);
    s.frames(1);
    EXPECT2(s->dunder() == 1 && s->dover() == 0,
            "left: through (dunder " + n(s->dunder()) + ", dover " + n(s->dover()) + ")");
    s.tap(250.0f, 250.0f);
    s.frames(1);
    EXPECT2(s->dunder() == 1 && s->dover() == 1,
            "right: taken (dunder " + n(s->dunder()) + ", dover " + n(s->dover()) + ")");
}

// Follow-ups 2: an alias to an element property with a binding of its own gets
// that binding back (and follows it); a delegate's inlined function called with
// a handler's `let`; its write of accepted reaches the handler's local event.
DIL_TEST(S1Binding, alias_to_bound_property_gets_its_binding_back)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    const std::string green = s->band2Text();
    s.call(&ui::S1Screen::fn_toggle);   // on: red
    s.frames(2);
    EXPECT2(s->band2Text() != green, "red while on (" + s->band2Text() + ")");
    const std::string red = s->band2Text();
    s.call(&ui::S1Screen::fn_bump);     // base 3
    s.call(&ui::S1Screen::fn_bump);     // base 4: the binding would say blue
    s.frames(2);
    COMPARE(s->band2Text(), red);
    s.call(&ui::S1Screen::fn_toggle);   // off: its binding, now blue
    s.frames(2);
    EXPECT2(s->band2Text() != red && s->band2Text() != green,
            "its binding is back, blue (" + s->band2Text() + ")");
}

DIL_TEST(S1MouseEvent, delegate_let_argument_and_local_event)
{
    Screen<ui::S1Screen> s(opts());
    s.frames(2);
    s.tap(50.0f, 250.0f);
    s.frames(1);
    EXPECT2(s->inlinedSum() == 2, "bumpBy(k) with a let (" + n(s->inlinedSum()) + ")");
    EXPECT2(s->dseen() == 1, "seen(mouse) read accepted = false (" + n(s->dseen()) + ")");
    s.tap(250.0f, 250.0f);
    s.frames(1);
    EXPECT2(s->inlinedSum() == 4 && s->dseen() == 1,
            "right: accepted stays true (sum " + n(s->inlinedSum()) + ", seen " + n(s->dseen()) + ")");
}
