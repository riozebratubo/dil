// samples/calculator's engine, checked on the desktop: parsing, precedence,
// degrees, formatting in three languages' separators, and the key machine.
//
//   .\tests\apps-calculator\engine-test.ps1

#include "calc_engine.h"

#include <cstdio>
#include <string>

// dil::i18n::format_number stand-in: the separators of whichever language the
// test says is active.
static const char* g_group = ",";
static const char* g_dec   = ".";

namespace dil { namespace i18n {
std::string format_number(double, int) { return std::string("1") + g_group + "000" + g_dec + "5"; }
char decimal_separator() { return g_dec[0]; }
} }

static int fails = 0, checks = 0;

static void expect_str(const char* what, const std::string& got, const std::string& want)
{
    ++checks;
    if (got != want)
    {
        ++fails;
        printf("FAIL %s: got [%s] want [%s]\n", what, got.c_str(), want.c_str());
    }
}

static calc::Tokens toks(const char* spaced) { return calc::split(spaced); }

static std::string eval(const char* spaced, bool deg = true)
{
    const calc::Result r = calc::evaluate(toks(spaced), deg, 0.0);
    if (r.err != calc::Err::None)
        return std::string("ERR:") + calc::error_text(r.err);
    return calc::format(r.value);
}

static std::string keys(const char* seq, calc::State& s, calc::Report* last = nullptr)
{
    calc::Tokens ids = calc::split(seq);
    calc::Report r;
    for (const std::string& id : ids)
        r = calc::press(s, id);
    if (last)
        *last = r;
    return calc::pretty(s.tokens);
}

int main()
{
    // Precedence and the forms around it.
    expect_str("2+3*4", eval("2 + 3 * 4"), "14");
    expect_str("(2+3)*4", eval("( 2 + 3 ) * 4"), "20");
    expect_str("-2^2", eval("- 2 ^ 2"), "−" "4");
    expect_str("2^3^2", eval("2 ^ 3 ^ 2"), "512");
    expect_str("2^-1", eval("2 ^ - 1"), "0.5");
    expect_str("implicit 2pi", eval("2 pi"), "6.28318530718");
    expect_str("implicit 3(4)", eval("3 ( 4 )"), "12");
    expect_str("open paren closes", eval("( 2 + 3"), "5");
    expect_str("50%", eval("5 0 %"), "0.5");
    expect_str("5!", eval("5 !"), "120");
    expect_str("0.5!", eval("0 . 5 !"), "0.886226925453");
    expect_str("3 sq", eval("3 sq"), "9");
    expect_str("2 cube", eval("2 cube"), "8");
    expect_str("4 inv", eval("4 inv"), "0.25");
    expect_str("0.1+0.2", eval("0 . 1 + 0 . 2"), "0.3");
    expect_str("1/3", eval("1 / 3"), "0.333333333333");
    expect_str("div 0", eval("1 / 0"), "ERR:Can't divide by zero");
    expect_str("sqrt -1", eval("sqrt( - 1 )"), "ERR:Not a number");
    expect_str("ln 0", eval("ln( 0 )"), "ERR:Not a number");
    expect_str("171!", eval("1 7 1 !"), "ERR:Too large");
    expect_str("1E3", eval("1 E 3"), "1,000");
    expect_str("1E-3", eval("1 E - 3"), "0.001");
    expect_str("dangling", eval("2 +"), "ERR:Incomplete expression");

    // Degrees land exactly; radians do not pretend to.
    expect_str("sin 30", eval("sin( 3 0 )"), "0.5");
    expect_str("sin 180", eval("sin( 1 8 0 )"), "0");
    expect_str("cos 90", eval("cos( 9 0 )"), "0");
    expect_str("tan 45", eval("tan( 4 5 )"), "1");
    expect_str("tan 90", eval("tan( 9 0 )"), "ERR:Not a number");
    expect_str("asin 1", eval("asin( 1 )"), "90");
    expect_str("sin pi rad", eval("sin( pi )", false), "0");
    expect_str("cos pi rad", eval("cos( pi )", false), "−" "1");
    expect_str("log 1000", eval("log( 1 0 0 0 )"), "3");
    expect_str("ln e", eval("ln( e )"), "1");
    expect_str("exp 0", eval("exp( 0 )"), "1");
    expect_str("pow10 3", eval("pow10( 3 )"), "1,000");
    expect_str("cbrt 27", eval("cbrt( 2 7 )"), "3");
    expect_str("8 root 3", eval("8 ^ ( 1 / 3 )"), "2");

    // Formatting.
    expect_str("grouping", calc::format(1234567.25), "1,234,567.25");
    expect_str("negative", calc::format(-1234.5), "\xE2\x88\x92" "1,234.5");
    expect_str("big", calc::format(1.5e15), "1.5E15");
    expect_str("small", calc::format(1.25e-12), "1.25E\xE2\x88\x92" "12");
    expect_str("tiny fixed", calc::format(0.0000012345), "0.0000012345");
    expect_str("12 digits", calc::format(123456789012.0), "123,456,789,012");
    expect_str("neg zero", calc::format(-0.0), "0");

    g_group = "."; g_dec = ",";
    expect_str("de", calc::format(1234567.25), "1.234.567,25");
    g_group = "\xE2\x80\xAF"; g_dec = ",";
    expect_str("fr", calc::format(1234.5), "1 234,5");
    g_group = ","; g_dec = ".";

    // The key machine.
    {
        calc::State s;
        expect_str("typing", keys("1 2 3 4 . 5", s), "1,234.5");
    }
    {
        calc::State s;
        calc::Report r;
        keys("2 + 3 * 4 =", s, &r);
        expect_str("= result", calc::pretty(s.tokens), "14");
        expect_str("= expr", r.expr, "2 + 3 * 4");
        expect_str("then digit starts anew", keys("5", s), "5");
    }
    {
        calc::State s;
        keys("9 =", s);
        expect_str("operator carries on", keys("+ 1", s), "9+1");
    }
    {
        calc::State s;
        keys("3 0 =", s);
        expect_str("func wraps result", keys("sin(", s), "sin(30)");
    }
    {
        calc::State s;
        expect_str("op replaces op", keys("5 + *", s), "5\xC3\x97");
        expect_str("minus after op is a sign", keys("-", s), "5\xC3\x97\xE2\x88\x92");
    }
    {
        calc::State s;
        expect_str("one dot", keys("1 . 2 .", s), "1.2");
        calc::State z;
        expect_str("leading dot", keys(".", z), "0.");
        calc::State o;
        expect_str("leading zero", keys("0 0 7", o), "7");
    }
    {
        calc::State s;
        expect_str("neg", keys("5 neg", s), "\xE2\x88\x92" "5");
        expect_str("neg back", keys("neg", s), "5");
        calc::State b;
        expect_str("neg binary", keys("3 - 5 neg", b), "3+5");
    }
    {
        calc::State s;
        expect_str("close needs open", keys("2 )", s), "2");
        expect_str("back", keys("+ 3 back", s), "2+");
    }
    {
        calc::State s;
        calc::Report r;
        keys("6 * 7 =", s, &r);
        expect_str("fun 42", r.outcome == calc::Outcome::Fun ? "fun" : "plain", "fun");
        keys("1 / 0 =", s, &r);
        expect_str("error", r.error, "Can't divide by zero");
    }
    {
        calc::State s;
        keys("0 . 1 + 0 . 2 = - 0 . 3 =", s);
        expect_str("kept as shown", calc::pretty(s.tokens), "0");
    }
    {
        calc::State s;
        keys("5 M+ AC 2 * MR", s);
        expect_str("memory", calc::pretty(s.tokens), "2\xC3\x97" "5");
    }
    {
        calc::State s;
        keys("8 root 3 =", s);
        expect_str("root key", calc::pretty(s.tokens), "2");
    }
    {
        calc::State s;
        expect_str("EE", keys("2 EE - 3", s), "2E\xE2\x88\x92" "3");
    }

    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
