// The dilc review of 2026-10-29, as the generated code runs it
// (dilc-1029-probe.dil): operand order inside an int sum and an index, an
// index taken before the value, a three-part for's step with continue and
// bodies that end by leaving, an enum local's default, arguments that name
// stored state handed to a callee that writes it, and on<Prop>Changed for a
// write into part of a property.
//
//   .\tests\lang-logic-types\dilc-1029-dtest.ps1
#include "dilc-1029-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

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

DIL_TEST(Dilc1029, order)
{
    Screen<ui::Dilc1029Probe> s(opts());
    s.settle();
    std::string wrap, idx, ord;
    s.call_with([&](ui::Dilc1029Probe& p, const dil::Ctx& c) {
        wrap = p.fn_wrapRight(c);
        idx  = p.fn_indexFirst(c);
        ord  = p.fn_indexOrder(c);
    });
    DIL_EXPECT_COMPARE(wrap, std::string("abcdef"));
    DIL_EXPECT_COMPARE(idx, std::string("10"));   // xs[1] = n after nx() made n 10
    DIL_EXPECT_COMPARE(ord, std::string("ab"));
}

DIL_TEST(Dilc1029, for_steps)
{
    Screen<ui::Dilc1029Probe> s(opts());
    s.settle();
    int         n = 0;
    std::string t, m;
    s.call_with([&](ui::Dilc1029Probe& p, const dil::Ctx& c) {
        n = p.fn_stepContinue(c);
        t = p.fn_trailingLeave();
        m = p.fn_enumDefault();
    });
    DIL_EXPECT_COMPARE(n, 3);                      // -1: continue skipped the step
    DIL_EXPECT_COMPARE(t, std::string("317"));
    DIL_EXPECT_COMPARE(m, std::string("First"));
}

DIL_TEST(Dilc1029, arguments_are_values)
{
    Screen<ui::Dilc1029Alias> s(opts());
    s.settle();
    std::string str, elem, sig;
    int         len = 0, x = 0;
    s.call_with([&](ui::Dilc1029Alias& p, const dil::Ctx& c) {
        str  = p.fn_aliasStr(c);
        len  = p.fn_aliasList(c);
        elem = p.fn_aliasElem(c);
        x    = p.fn_aliasField(c);
        sig  = p.fn_aliasSignal(c);
    });
    DIL_EXPECT_COMPARE(str, std::string("orig"));
    DIL_EXPECT_COMPARE(len, 3);
    DIL_EXPECT_COMPARE(elem, std::string("first element, long enough to live on the heap"));
    DIL_EXPECT_COMPARE(x, 1);
    DIL_EXPECT_COMPARE(sig, std::string("spoken"));
}

DIL_TEST(Dilc1029, changed_in_place)
{
    Screen<ui::Dilc1029Changed> s(opts());
    s.settle();
    const int ys0 = s->heardYs(), pt0 = s->heardPt();
    s.call_with([&](ui::Dilc1029Changed& p, const dil::Ctx& c) { p.fn_poke(c); });
    s.settle();
    DIL_EXPECT_COMPARE(s->heardYs() - ys0, 1);
    DIL_EXPECT_COMPARE(s->heardPt() - pt0, 1);
}
