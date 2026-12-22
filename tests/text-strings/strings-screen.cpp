// Drives tests\text-strings\strings-screen.dil: every string function and the
// regular expressions it writes out, read back through the generated getters,
// and a tap whose handler joins strings with '+' and tests a regexp.
//
//   tests\text-strings\screen-test.ps1 -Name strings-screen
#include <stdio.h>

#include <string>

#include "strings-screen.dil.h"
#include "dil/runtime/dil_i18n.h"

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::StringsScreen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::StringsScreen s;
    frame(s);

    same(s.tUpper(), "STRASSE", "trim().toUpperCase()");
    same(s.tLower(), "ὀδυσσεύς", "toLowerCase() with a final sigma");
    check(s.tEmpty(), "\"\".isEmpty");
    check(!s.tNotEmpty(), "name.isEmpty");
    same(s.tChars(), 2, "characterCount");
    same(s.tLength(), 8, "length in code points");
    same(s.tConcat(), "n=3, r=2.5!", "'+' with numbers");
    same(s.tConcat2(), "3 items", "a number + a string");
    same(s.tJoined(), "a|b||c", "split(',').join('|')");
    same(s.tPieces(), 4, "split(',').length");
    same(s.tJoinInts(), "1,2,3", "[1, 2, 3].join()");
    same(s.tSub(), "él", "substring");
    same(s.tTrim(), "x  |  y|", "trimStart/trimEnd");
    same(s.tPadded(), "005/ab..", "padStart/padEnd");
    same(s.tIdx(), 8, "indexOf from 3");
    same(s.tLastIdx(), 8, "lastIndexOf");
    same(s.tRep(), "a+b+c", "replaceAll(string)");
    same(s.tRep1(), "a+b-c", "replace(string)");
    check(s.tParsed() == 3.5f, "toFloat");
    check(s.tIsNum(), "isFloat");
    check(!s.tNotNum(), "isFloat of 3.5x");
    same(s.tAsInt(), 42, "toInt");
    check(!s.tIsInt(), "isInt of 4.2");
    same(s.tHex(), "ff", "(255).toString(16)");
    same(s.tNum(), "2.5", "real toString()");
    same(s.tEnc(), "a%20b%26c%2F%C3%A9", "encodeURIComponent");
    same(s.tDec(), "a b", "decodeURIComponent");
    same(s.tB64(), "Zm9v foo", "Dil.btoa / Dil.atob");
    same(s.tFromCp(), "Hi😀", "String.fromCodePoint");
    check(s.tCmp() < 0, "localeCompare");
    same(s.tCmpI(), 0, "compareIgnoreCase");
    check(s.tEqI(), "equalsIgnoreCase");
    same(s.tAt(), "oe", "at(-1) + charAt(1)");
    same(s.tCp(), 0x1F600, "codePointAt");
    same(s.tRepeat(), "ababab", "repeat");
    check(s.tStarts(), "startsWith/endsWith/includes");

    check(s.tHasDigits(), "/[0-9]+/.test");
    same(s.tDate(), "23/09/2026", "replace with groups");
    same(s.tWords(), "one,two,three", "split(/\\s+/)");
    same(s.tFound(), 4, "search(/\\d/)");
    same(s.tNums(), "12+7", "match(/\\d+/g)");
    same(s.tGroups(), "John Smith|John|Smith", "match with groups");
    check(s.tCtor(), "RegExp(\"^a.c$\", \"i\") written out");
    same(s.tAllCaps(), "a#b#c", "replaceAll(regexp)");
    check(!s.tI(), "/straße/i does not match STRASSE: simple folding keeps ß, as JavaScript does");
    same(s.tReSrc(), "x+ g true", "a regexp property's fields");
    same(s.tShout(), "HI!", "a function joining with '+'");

    // Bindings follow their inputs.
    s.set_count(10);
    s.set_subject("no numbers here");
    frame(s);
    same(s.tConcat(), "n=10, r=2.5!", "'+' after a change");
    check(!s.tHasDigits(), "test after a change");
    same(s.tNums(), "", "match with nothing found");
    same(s.tFound(), -1, "search with nothing found");

    // toFloat reads the active language's decimal separator.
    dil::i18n::set_language("fr");
    frame(s);
    check(s.tParsed() == 0.0f && !s.tIsNum(), "toFloat(\"3.5\") in French is not a number");
    dil::i18n::set_language("en");
    frame(s);
    check(s.tParsed() == 3.5f, "toFloat back in English");

    // A handler joining strings with '+' and testing a pattern written out.
    dil::input::press(1, 50.0f, 50.0f, g_now);
    frame(s);
    frame(s);
    dil::input::release(1, 50.0f, 50.0f, g_now);
    frame(s);
    frame(s);
    same(s.log(), "click 10;", "the handler's '+' (the subject no longer starts with pay)");
    s.set_subject("pay 1");
    frame(s);
    dil::input::press(1, 50.0f, 50.0f, g_now);
    frame(s);
    dil::input::release(1, 50.0f, 50.0f, g_now);
    frame(s);
    frame(s);
    same(s.log(), "click 10;click 10;pays;", "a regexp tested in a handler");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
