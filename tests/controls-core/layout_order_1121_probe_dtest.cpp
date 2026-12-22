// BoxLayout::order_fn (layout-order-1121-probe.dil), added for an app's
// arrangeable bar.
//
//   .\tests\controls-core\layout-order-1121-dtest.ps1
#include "layout-order-1121-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;
using L = ui::LayoutOrder1121;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    return o;
}

// What a native function of the screen says, with the frame's context.
template <typename F>
double ask(Screen<L>& s, F f)
{
    double v = 0;
    s.call_with([&](L& x, const dil::Ctx& c) { v = (double)(x.*f)(c); });
    return v;
}

}   // namespace

// Written order, then the order the hook gives: c, the repeated two, b, a.
DIL_TEST(LayoutOrder1121, hook_orders_the_children)
{
    Screen<L> s(opts());
    s.frames(2);
    DIL_EXPECT(ask(s, &L::fn_ax) < ask(s, &L::fn_bx));
    DIL_EXPECT(ask(s, &L::fn_bx) < ask(s, &L::fn_cx));
    s.call(&L::fn_reverse);
    s.frames(2);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_cx), 0.0);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_bx), 40.0);   // c 30 + two 5s
    DIL_EXPECT_COMPARE(ask(s, &L::fn_ax), 60.0);
}

// The Repeater's model changes: the children are built again in the written
// order, and the hook puts them back in its own.
DIL_TEST(LayoutOrder1121, hook_runs_again_after_a_repeater_rebuilds)
{
    Screen<L> s(opts());
    s.frames(2);
    s.call(&L::fn_reverse);
    s.frames(2);
    s->set_n(3);
    s.frames(3);
    DIL_EXPECT_COMPARE((int)ask(s, &L::fn_kids), 6);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_cx), 0.0);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_bx), 45.0);   // c 30 + three 5s
    DIL_EXPECT_COMPARE(ask(s, &L::fn_ax), 65.0);
}

// Without a hook a rebuild is the written order, as always.
DIL_TEST(LayoutOrder1121, no_hook_is_the_written_order)
{
    Screen<L> s(opts());
    s.frames(2);
    s->set_n(1);
    s.frames(3);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_ax), 0.0);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_bx), 10.0);
    DIL_EXPECT_COMPARE(ask(s, &L::fn_cx), 35.0);
}
