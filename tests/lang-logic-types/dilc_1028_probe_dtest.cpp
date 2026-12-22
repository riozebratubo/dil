// What the dilc review of 2026-10-28 fixed, as the generated code runs it
// (dilc-1028-probe.dil): reals are doubles, an int's arithmetic wraps, a map
// key written with its default value is a change, a compound assignment
// evaluates its index once, the operators DIL lacked, a component's own signal
// on its root, a switch case ending in if/else returns, and StackView's
// initialItem given a Component.
//
//   .\tests\lang-logic-types\dilc-1028-dtest.ps1
#include "dilc-1028-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

DIL_TEST(Dilc1028, a_real_is_a_double)
{
    Screen<ui::Dilc1028Probe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->secs(), 1999999);
    DIL_EXPECT_COMPARE(s->secsFloor(), 1999999);
    DIL_EXPECT2(s->wide() == 16777217.0, "16777217 is kept whole");
    DIL_EXPECT_COMPARE(s->sumText(), std::string("0.30000000000000004"));
    DIL_EXPECT2(s->pow() == 512.0, "2 ** 3 ** 2 is 2 ** 9");
}

DIL_TEST(Dilc1028, an_int_wraps_at_32_bits)
{
    Screen<ui::Dilc1028Probe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->wrapped(), -1589934592);   // 7e9 - 2 * 2^32
    DIL_EXPECT_COMPARE(s->negMin(), -2147483647 - 1);
    DIL_EXPECT_COMPARE(s->absMin(), -2147483647 - 1);
}

DIL_TEST(Dilc1028, statements)
{
    Screen<ui::Dilc1028Probe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->countKeys(), 0);
    s.call(&ui::Dilc1028Probe::fn_run);
    s.settle();
    DIL_EXPECT2(s->countKeys() == 1, "counts[\"z\"] = 0 added a key, and what reads the map was told");
    DIL_EXPECT2(s->storeHasG(), "a global's map kept the key written with its default value");
    DIL_EXPECT_COMPARE(s->calls(), 2);   // once per statement, not twice
    const std::vector<int> want = { 10, 21, 31, 40 };
    DIL_EXPECT2(s->xs() == want, "xs[nx()] += 1 and xs[nx()]++ wrote the element they read");
    DIL_EXPECT_COMPARE(s->n(), 3);
    DIL_EXPECT2(s->r() == 8.0, "r **= 3");
    DIL_EXPECT2(!s->b1() && s->b2(), "&&= and ||=");
    DIL_EXPECT_COMPARE(s->fired(), 5);
    int got = -1;
    s.call_with([&](ui::Dilc1028Probe& p, const dil::Ctx&) { got = p.fn_classify(1); });
    DIL_EXPECT_COMPARE(got, 10);
}

DIL_TEST(Dilc1028, stack_view_initial_item_from_a_component)
{
    Screen<ui::Dilc1028Stack> s(opts());
    s.settle();
    DIL_EXPECT2(s->depth() == 1, "the stack holds " + std::to_string(s->depth()) + " pages, not 1");
    DIL_EXPECT2(s.find("text:'first'").visible(), "the page made from the Component is not shown");
    DIL_EXPECT2(s->ran(), "a StackView's own Component.onCompleted did not run beside its initialItem");
}

DIL_TEST(Dilc1028, a_root_keeps_its_built_in_signal)
{
    Screen<ui::Dilc1028Press> s(opts());
    s.settle();
    s.tap(100.0f, 50.0f);
    s.settle();
    DIL_EXPECT_COMPARE(s->presses(), 1);
}
