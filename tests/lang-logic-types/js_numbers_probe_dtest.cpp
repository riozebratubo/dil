// Numbers written as JavaScript writes them (DIL review 2026-10-24).
// Before the fix, toFixed() went through printf, which takes a tie to the even
// digit (2.5 gave "2", 0.125 gave "0.12"); a real turned into text came out as
// %g writes it ("5e-05", "inf", "nan"); and Dil.tint() kept the base's alpha, so
// a translucent tint over a transparent base stayed invisible.
//
//   .\tests\lang-logic-types\js-numbers-dtest.ps1
#include "js-numbers-probe.dil.h"

#include "dil/runtime/dil_builtins.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::JsNumbersProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    return o;
}

void same(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": got '" + got + "', JavaScript gives '" + want + "'");
}

} // namespace

DIL_TEST(JsNumbers, to_fixed_takes_a_tie_up)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->fixed0(), "3", "(2.5).toFixed(0)");
    same(s->fixedNeg(), "-3", "(-2.5).toFixed(0)");
    same(s->fixed2(), "0.13", "(0.125).toFixed(2)");
    same(s->fixed3(), "0.333", "(0.3333333).toFixed(3)");
    same(s->fixedCarry(), "10", "(9.5).toFixed(0)");
}

DIL_TEST(JsNumbers, a_number_as_text_is_spelled_as_javascript_spells_it)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->text1(), "0.00005", "\"\" + 0.00005");
    same(s->text2(), "1.5e-7", "\"\" + 0.00000015");
    same(s->text3(), "Infinity", "\"\" + 1 / 0");
    same(s->text4(), "NaN", "\"\" + 0 / 0");
    same(s->text5(), "0.3333333", "\"\" + 0.3333333");
}

DIL_TEST(JsNumbers, parse_int_and_parse_float_read_the_number_a_string_starts_with)
{
    // They were toInt()/toFloat(), which want the whole string: every one of
    // these was 0, and the radix was ignored.
    Screen<Probe> s(opts());
    s.settle();
    auto is = [](int got, int want, const char* what) {
        EXPECT2(got == want, std::string(what) + ": got " + std::to_string(got) + ", JavaScript gives " +
                                 std::to_string(want));
    };
    is(s->int1(), 12, "parseInt(\"12px\")");
    is(s->int2(), 255, "parseInt(\"ff\", 16)");
    is(s->int3(), -31, "parseInt(\"  -0x1F\")");
    is(s->int4(), 3, "parseInt(\"3.7\")");
    is(s->int5(), 0, "parseInt(\"abc\") (NaN: 0 in an int)");
    is(s->int6(), 5, "parseInt(\"101\", 2)");
    is(s->int7(), 0, "parseInt(\"12px\", 1) (NaN: 0 in an int)");
    is(s->int8(), 2147483647, "parseInt(\"99999999999\") (an int's largest)");
    EXPECT2(s->float1() == 3.5f, "parseFloat(\"3.5em\") = " + std::to_string(s->float1()) + ", want 3.5");
    EXPECT2(s->float2() == 1500.0f, "parseFloat(\"1.5e3x\") = " + std::to_string(s->float2()) + ", want 1500");
    EXPECT2(s->float3() == 2.0f, "parseFloat(\"2e\") = " + std::to_string(s->float3()) + ", want 2");
    same(s->float4(), "NaN", "\"\" + parseFloat(\"abc\")");
    EXPECT2(s->float5() == 0.5f, "parseFloat(\".5\") = " + std::to_string(s->float5()) + ", want 0.5");
}

DIL_TEST(JsNumbers, arg_of_a_number)
{
    Screen<Probe> s(opts());
    s.settle();
    // Before: String(number)'s spelling, "0.30000000000000004" and "1234.5678".
    same(s->arg1(), "0.3", "\"%1\".arg(0.1 + 0.2)");
    same(s->arg2(), "1234.57", "\"%1\".arg(1234.5678)");
    same(s->arg3(), "1,234.57", "\"%L1\".arg(1234.5678)");
    same(s->arg4(), "1.23457e+08", "\"%1\".arg(123456789.5)");
    same(s->arg5(), "123457|123,457", "\"%1|%L1\".arg(123456.5), a half up");
    same(s->arg6(), "1234567|1,234,567", "\"%1|%L1\".arg(1234567), whole: an int");
    same(s->arg7(), "1.234e-06", "\"%1\".arg(0.000001234)");
    same(s->arg8(), "-2.5", "\"%1\".arg(-2.5)");
}

DIL_TEST(JsNumbers, a_colour_as_text)
{
    Screen<Probe> s(opts());
    s.settle();
    // Before: "#ABCDEF", and the alpha dropped ("#FF0000").
    same(s->color1(), "#abcdef", "\"\" + \"#ABCDEF\"");
    same(s->color2(), "#80ff0000", "\"\" + red at alpha 0x80");
    same(s->color3(), "#00000000", "\"\" + \"transparent\"");
    same(s->color4(), "#80ff0000", "\"\" + Dil.rgba(1, 0, 0, 0.5)");
}

DIL_TEST(JsNumbers, tint_composes_the_alpha)
{
    Screen<Probe> s(opts());
    s.settle();
    const uint32_t v = s->tinted().v;
    const unsigned r = v & 0xFFu, g = (v >> 8) & 0xFFu, b = (v >> 16) & 0xFFu, a = v >> 24;
    EXPECT2(r == 128 && g == 0 && b == 0 && a == 128,
            "Dil.tint(\"transparent\", \"#ff000080\") = rgba(" + std::to_string(r) + ", " + std::to_string(g) +
                ", " + std::to_string(b) + ", " + std::to_string(a) + "); it gives rgba(128, 0, 0, 128)");
}

// Review 2026-11-02h: Number() trims what JavaScript trims -- every white space
// and line terminator, the Zs spaces among them -- as parseFloat() did already;
// an ideographic or em space around a number made it NaN.
DIL_TEST(JsNumbers, number_trims_every_javascript_space)
{
    COMPARE(dil::js_number("\xE3\x80\x80" "5\xE2\x80\x83"), 5.0);     // U+3000, U+2003
    COMPARE(dil::js_number("\xE1\x9A\x80" "-2.5\xE2\x80\xAF"), -2.5);  // U+1680, U+202F
    COMPARE(dil::js_number("\xC2\xA0 7 \xEF\xBB\xBF"), 7.0);          // NBSP, BOM: as before
    COMPARE(dil::js_number("\xE3\x80\x80"), 0.0);                       // nothing but space is 0
    const double x = dil::js_number("5\xE2\x80\x8B");                  // U+200B is no space
    VERIFY(x != x);
}

// Review 2026-11-07: the 0x / 0b / 0o prefix test was strchr("xXbBoO", t[1]), which also finds the NUL that
// ends the list -- a NUL after a leading 0 read as an octal prefix, so "0<NUL>7" was 7 where JavaScript has NaN.
DIL_TEST(JsNumbers, a_nul_after_a_leading_zero_is_no_radix_prefix)
{
    const double a = dil::js_number(std::string("0\0" "7", 3));
    VERIFY(a != a);
    COMPARE(dil::js_number("0o17"), 15.0);   // the real prefixes still read
    COMPARE(dil::js_number("0b101"), 5.0);
    COMPARE(dil::js_number("0x1F"), 31.0);
}
