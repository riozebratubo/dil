// The second dilc review of 2026-10-28, as the generated code runs it
// (dilc-1028b-probe.dil): operands and arguments evaluated left to right, an
// indexed assignment's index before its value, NaN false, Math.PI a double,
// a constant division by zero, `a || b` over two values, escaped quotes in
// interpolation holes, `%` before a value, and the number functions
// JavaScript's way. The expected text is what node prints for the same.
//
//   .\tests\lang-logic-types\dilc-1028b-dtest.ps1
#include "dilc-1028b-probe.dil.h"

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

DIL_TEST(Dilc1028b, left_to_right)
{
    Screen<ui::Dilc1028bProbe> s(opts());
    s.settle();
    std::string r;
    s.call_with([&](ui::Dilc1028bProbe& p, const dil::Ctx& c) { r = p.fn_order(c); });
    // + call args, string +, * then -, <, Math.max, .length +, a read before
    // a call that changes it, and xs[nx()] = nx() writing xs[1] = 2.
    DIL_EXPECT_COMPARE(r, std::string("ab;ab;abc;abc;ab;ab;ab;1;20;"));
}

DIL_TEST(Dilc1028b, reals)
{
    Screen<ui::Dilc1028bProbe> s(opts());
    s.settle();
    DIL_EXPECT2(!s->nanTrue(), "NaN is false");
    DIL_EXPECT2(s->halfTrue(), "0.5 is true");
    DIL_EXPECT_COMPARE(s->pi(), std::string("3.141592653589793"));
    DIL_EXPECT_COMPARE(s->divs(), std::string("NaN Infinity -Infinity"));
    DIL_EXPECT_COMPARE(s->rem(), 2.0);
}

DIL_TEST(Dilc1028b, or_of_two_values)
{
    Screen<ui::Dilc1028bProbe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->greet(), std::string("Hi you, Bo"));
    DIL_EXPECT_COMPARE(s->nameOr(), std::string("Unnamed"));
    DIL_EXPECT_COMPARE(s->both(), std::string("set"));
    DIL_EXPECT_COMPARE(s->numOr(), 5);
    DIL_EXPECT2(s->asBool(), "a bool wanted: the truth of either");
}

DIL_TEST(Dilc1028b, holes)
{
    Screen<ui::Dilc1028bProbe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->hole1(), std::string("x\\y"));
    DIL_EXPECT_COMPARE(s->hole2(), std::string("\""));
    DIL_EXPECT_COMPARE(s->hole3(), std::string("\""));
    DIL_EXPECT_COMPARE(s->hole4(), std::string("'"));
}

DIL_TEST(Dilc1028b, numbers)
{
    Screen<ui::Dilc1028bProbe> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s->numbers(), std::string("31 0 NaN 2.5 -Infinity 5"));
    DIL_EXPECT_COMPARE(s->fixed(), std::string("0.10000000000000000555 1e+21"));
    DIL_EXPECT_COMPARE(s->big(), std::string("333333333333333300000 1152921504606847000"));
    DIL_EXPECT_COMPARE(s->maxNan(), std::string("NaN NaN"));
    DIL_EXPECT_COMPARE(s->parsed(), std::string("0.1"));
}
