// Arithmetic and Math.* as JavaScript answers them (review 2026-11-05f): each of
// js-math-probe.dil's properties against what the reference run logs for the same
// expression -- int / int as a real, a real into an int property truncated,
// % of a negative, Math.round's half up, shifts and bitwise ops, a number's
// text. The one place DIL differs on purpose: an int sum past INT_MAX wraps
// (dilc review 2026-10-28, the user's decision), where JavaScript goes on.
//
//   .\tests\lang-logic-types\js-math-dtest.ps1
#include "js-math-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::JsMathProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 10.0f;
    o.height = 10.0f;
    o.scale  = 1.0f;
    return o;
}

void same(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": got '" + got + "', JavaScript gives '" + want + "'");
}

void same(int got, int want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": got " + std::to_string(got) + ", JavaScript gives " +
                             std::to_string(want));
}

} // namespace

DIL_TEST(JsMath, division_remainder_and_truncation)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->m01(), 3, "int m01: 7 / 2");
    same(s->m02(), -3, "int m02: -7 / 2");
    same(s->m03(), "3.5", "\"\" + (7 / 2)");
    same(s->m04(), -1, "-7 % 3");
    same(s->m05(), "-1.7000000000000002", "\"\" + (-3.7 % 2)");
    same(s->m12(), 3, "int m12: 3.5");
    same(s->m13(), -3, "int m13: -3.7");
    same(s->m24(), "Infinity", "\"\" + (7 / 0)");
}

DIL_TEST(JsMath, math_functions)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->m06(), 3, "Math.round(2.5)");
    same(s->m07(), -2, "Math.round(-2.5)");
    same(s->m08(), -3, "Math.trunc(-3.7)");
    same(s->m09(), -4, "Math.floor(-3.7)");
    same(s->m10(), -3, "Math.ceil(-3.7)");
    same(s->m11(), -1, "Math.sign(-3.7)");
    same(s->m14(), "3", "Math.max(2, 3, 2.5)");
    same(s->m15(), "-2.5", "Math.min(-2.5, 2)");
    same(s->m16(), "7", "Math.abs(-7)");
    same(s->m17(), "1024", "Math.pow(2, 10)");
    same(s->m18(), "1.4142135623730951", "Math.sqrt(2)");
    same(s->m26(), "5", "Math.hypot(3, 4)");
    same(s->m27(), "9", "3 ** 2");
    same(s->m28(), "3", "Math.log10(1000)");
    same(s->m35(), "3", "Math.cbrt(27)");
}

DIL_TEST(JsMath, numbers_as_text_and_bits)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->m19(), "5", "\"\" + (2.5 * 2)");
    same(s->m20(), "0.30000000000000004", "\"\" + (0.1 + 0.2)");
    same(s->m21(), "1e-7", "\"\" + 1e-7");
    same(s->m25(), "1234.57", "(1234.5678).toFixed(2)");
    same(s->m29(), "12.5", "Number(\"12.5\")");
    same(s->m30(), "2-415", "shifts: 5 >> 1, -7 >> 1, -7 >>> 28");
    same(s->m31(), "3156-8", "7 & 3, 7 | 8, 7 ^ 1, ~7");
    same(s->m32(), "1e+21", "\"\" + 1e21");
    same(s->m33(), "123456789012", "\"\" + 123456789012");
    same(s->m34(), "0", "\"\" + (-0.0)");
}

// DIL's decision, not JavaScript's: an int sum past INT_MAX wraps, as int32
// does, where JavaScript gives 2147483648.
DIL_TEST(JsMath, an_int_sum_past_int_max_wraps_by_design)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->m22(), "-2147483648", "\"\" + (2147483647 + 1)");
    same(s->m23(), (int)-2147483647 - 1, "int m23: 2147483647 + 1");
}
