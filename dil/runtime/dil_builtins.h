// DIL's builtin library: the compiled counterpart of Math, String, Number
// and Dil functions.
//
// Generated code calls these directly, and they live in their own translation
// unit, so a screen that uses none of them links none of them. Everything here
// is a plain function over the runtime's own types: no allocation beyond the
// strings it returns, nothing virtual, and nothing that throws.
//
// Where an operation has an obvious inline form -- Math.abs, Math.min -- dilc
// emits that instead and never reaches this file.
#pragma once

#include <stdint.h>

#include <ctime>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

#include "dil/runtime/dil.h"

namespace dil {

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------
//
// DIL strings are UTF-8 and are measured and cut in code points, so `slice`
// can never split one in half. Case conversion, case folding and grapheme
// clusters are the whole of Unicode, in dil_unicode.cpp, which only an app
// calling one of them links.

// Code points, not bytes.
int str_length(const std::string& s);

// number model, for a control whose `model` is a list of strings: n rows,
// "0" to "n-1" (`model: 24` on a Tumbler is an hours picker). Never negative.
std::vector<std::string> count_strings(int n);

// Grapheme clusters: what a reader counts as characters. Slint's
// character-count.
int str_character_count(const std::string& s);

// Both indexes are in code points and may be negative, counting from the end,
// as JavaScript's slice does. An end past the string is the string's end.
std::string str_slice(const std::string& s, int from);
std::string str_slice(const std::string& s, int from, int to);

std::string str_upper(const std::string& s);
std::string str_lower(const std::string& s);

// Leading and trailing white space, as JavaScript's trim() sees it: ASCII's,
// the no-break spaces, the ideographic space, the line and paragraph
// separators and the byte order mark.
std::string str_trim(const std::string& s);
std::string str_trim_start(const std::string& s);
std::string str_trim_end(const std::string& s);

bool str_starts_with(const std::string& s, const std::string& what);
bool str_ends_with(const std::string& s, const std::string& what);
bool str_includes(const std::string& s, const std::string& what);

// JavaScript's substring: negative indexes are 0, and the two are swapped when
// the first is the larger. Code points.
std::string str_substring(const std::string& s, int from);
std::string str_substring(const std::string& s, int from, int to);

// The code point at `i` as a string, or "" out of range. at() also takes a
// negative index, counting from the end.
std::string str_char_at(const std::string& s, int i);
std::string str_at(const std::string& s, int i);

// The code point at `i`, or -1 out of range (JavaScript's is undefined).
int str_code_point_at(const std::string& s, int i);

// String.fromCodePoint(): each value one character; one that is no code point
// (negative, a surrogate, past U+10FFFF) is U+FFFD.
std::string str_from_code_points(std::initializer_list<int> cps);

// Where `what` first (last) starts, in code points, or -1. `from` is where the
// search starts (indexOf) or the last start it considers (lastIndexOf).
int str_index_of(const std::string& s, const std::string& what, int from = 0);
int str_last_index_of(const std::string& s, const std::string& what, int from = 0x7FFFFFFF);

// Split at every `sep`. An empty separator splits into code points, and an
// empty string splits into one empty string, as JavaScript does. `limit` >= 0
// keeps at most that many pieces.
std::vector<std::string> str_split(const std::string& s, const std::string& sep, int limit = -1);
std::string              str_join(const std::vector<std::string>& parts, const std::string& sep);

// The first (every) `what` replaced by `with`. `with` takes JavaScript's
// patterns: $$ is a '$', $& the match, $` what precedes it and $' what follows.
std::string str_replace(const std::string& s, const std::string& what, const std::string& with);
std::string str_replace_all(const std::string& s, const std::string& what, const std::string& with);

// Padded to `length` code points with `fill` repeated (cut to fit) before or
// after; a string already that long, or an empty fill, is returned as it is.
std::string str_pad_start(const std::string& s, int length, const std::string& fill = " ");
std::string str_pad_end(const std::string& s, int length, const std::string& fill = " ");

// `n` copies; n <= 0 is "". The result is capped at 16 MB, which is a mistake
// rather than a string anyone means.
std::string str_repeat(const std::string& s, int n);

// Numbers from text. The whole string, surrounding white space aside, must be
// the number: toFloat() takes an optional sign, digits with at most one
// point -- the active language's `decimal` separator (see
// i18n::decimal_separator()) or '.', which toFixed() writes in every
// language -- and an optional exponent; toInt() takes an optional sign and digits that fit
// an int. Anything else is 0, and isFloat()/isInt() say which it was.
double str_to_float(const std::string& s, char decimal);
bool  str_is_float(const std::string& s, char decimal);
// A string compared with a number, as JavaScript reads it there: blank is 0,
// and text that is no number is NaN, so `"abc" == 0` is false.
inline double str_to_number(const std::string& s, char decimal)
{
    if (str_is_float(s, decimal))
        return str_to_float(s, decimal);
    for (char ch : s)
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r' && ch != '\f' && ch != '\v')
            return std::numeric_limits<double>::quiet_NaN();
    return 0.0;
}
int   str_to_int(const std::string& s);
bool  str_is_int(const std::string& s);

// JavaScript's parseInt(s, radix) and parseFloat(s): the number `s` starts
// with, after white space, and the rest ignored -- "12px" is 12, "3.7" is 3
// for parseInt. parseInt's radix is 2 to 36, or 0 for 10 (16 after "0x"); a
// "0x" is skipped in radix 16 too. With no digits, or another radix,
// parseInt is 0 (an int has no NaN) and parseFloat NaN. parseFloat reads
// '.', whatever the language, and "Infinity".
// A double, as a .dil's real is (it was a float: parseFloat("0.1") read back
// as 0.10000000149011612; dilc review 2026-10-28b).
int    js_parse_int(const std::string& s, int radix);
double js_parse_float(const std::string& s);

// JavaScript's Number(s): the whole string, white space around it aside, is
// the number -- decimal with '.', 0x / 0b / 0o whole numbers, or Infinity --
// blank is 0, and anything else NaN.
double js_number(const std::string& s);

// An int in another base, 2 to 36, lower-case digits and a leading '-'; any
// other base is 10. Number.toString(radix).
std::string int_to_string(int v, int radix);

// Comparisons that ignore case, by Unicode's simple case folding. compare
// gives -1, 0 or 1.
bool str_equals_ignore_case(const std::string& a, const std::string& b);
int  str_compare_ignore_case(const std::string& a, const std::string& b);

// localeCompare(other, locale, options): the Unicode Collation Algorithm
// (dil_collate.h) -- CLDR's root order, and a language's own with LOCALES --
// by the active language unless `locale` names one; `options` are words:
// "numeric", "base", "accent", "variant". -1, 0 or 1. Its own translation unit
// (dil_builtins_collate.cpp), which brings the root table.
int str_locale_compare(const std::string& a, const std::string& b, const std::string& locale = "",
                       const std::string& options = "");
// The same, the active language and the defaults: what a SortFilterModel with
// sortLocaleAware compares string keys with.
int str_collate(const std::string& a, const std::string& b);

// normalize(form): "NFC" (the default) or "NFD" (dil_normalize.cpp).
std::string str_normalize(const std::string& s, const std::string& form = "NFC");

// toLocaleUpperCase / toLocaleLowerCase (dil_locale_case.cpp).
std::string str_locale_upper(const std::string& s, const std::string& locale = "");
std::string str_locale_lower(const std::string& s, const std::string& locale = "");

// encodeURIComponent and decodeURIComponent: UTF-8 bytes as %XX, all but
// A-Z a-z 0-9 - _ . ! ~ * ' ( ). A '%' not followed by two hex digits is kept
// as it is rather than refused.
std::string url_encode(const std::string& s);
std::string url_decode(const std::string& s);

// Dil.btoa and Dil.atob: the string's UTF-8 bytes as standard base64 with '='
// padding, and back. Anything that is not base64 decodes to "".
std::string base64_encode(const std::string& s);
std::string base64_decode(const std::string& s);

// Replaces the lowest-numbered %1..%9 with `v`, as arg() does, so
// "%1 of %2".arg(a).arg(b) fills them in order. Every occurrence of that number
// is replaced; a string with no placeholder is returned unchanged.
std::string str_arg(const std::string& s, const std::string& v);
// `localized` fills the %L placeholders, `v` the others.
std::string str_arg(const std::string& s, const std::string& v, const std::string& localized);
// .arg() of a number: %L1 gets it grouped and with the language's decimal
// separator, as arg() of a real does. Inline, so only code that calls it
// (dilc's .arg() of a number) needs dil.cpp's append() and dil_i18n.cpp.
void append(std::string& s, double v);
namespace i18n {
std::string format_number(double value, int decimals);
}
inline std::string str_arg_num(const std::string& s, int v)
{
    return str_arg(s, std::to_string(v), i18n::format_number((double)v, 0));
}
// arg(double)'s default: %g, six significant digits, a half up.
std::string format_g6(double v);
inline std::string str_arg_num(const std::string& s, double v)
{
    // As .arg() writes a number, not as String(number) does (review
    // 2026-11-01b): a whole number an int holds is an integer to the engine,
    // and goes to arg(int) -- "1234567" -- and anything else to
    // arg(double) -- "0.3" for 0.1 + 0.2, "1234.57", "1.23457e+08".
    if (v >= -2147483648.0 && v <= 2147483647.0 && v == (double)(int)v)   // NaN fails the first
        return str_arg_num(s, (int)v);
    const std::string plain = format_g6(v);
    // The same digits, grouped, with the language's separator; an exponent,
    // an infinity or NaN is written as it is.
    std::string localized = plain;
    if (plain.find_first_not_of("-0123456789.") == std::string::npos)
    {
        const size_t dot = plain.find('.');
        localized = i18n::format_number(v, dot == std::string::npos ? 0 : (int)(plain.size() - dot - 1));
    }
    return str_arg(s, plain, localized);
}

// Fixed-point, as JavaScript's Number.toFixed: digits is clamped to 0..17, and
// halves round away from zero.
std::string to_fixed(double v, int digits);

// A list of rows as one field of each, as text: what dilc writes for a
// ComboBox's `textRole` and `valueRole` (the field is picked at compile time,
// so this holds no names and no lookups).
template <class Row, class Text>
std::vector<std::string> project_text(const std::vector<Row>& rows, Text text)
{
    std::vector<std::string> out;
    out.reserve(rows.size());
    for (const Row& r : rows)
        out.push_back(text(r));
    return out;
}

//-----------------------------------------------------------------------------
// Colours
//-----------------------------------------------------------------------------
//
// Components are 0..1, as in Dil.rgba() and Dil.hsla(), and are clamped.

Color rgba(float r, float g, float b, float a);
Color hsla(float h, float s, float l, float a);
// Dil.hsva(): hue, saturation and value, made the hsla() it is.
inline Color hsva(float h, float s, float v, float a)
{
    s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    const float l  = v * (1.0f - s * 0.5f);
    const float m  = l < 1.0f - l ? l : 1.0f - l;
    const float sl = m > 0.0f ? (v - l) / m : 0.0f;
    return hsla(h, sl, l, a);
}

//-----------------------------------------------------------------------------
// The rest of JavaScript's Math
//-----------------------------------------------------------------------------

inline int   sign_i(int v)   { return (v > 0) - (v < 0); }
inline float sign_f(float v) { return v > 0.0f ? 1.0f : v < 0.0f ? -1.0f : v; }   // NaN and -0 stay
inline float sq(float v)     { return v * v; }
inline double sign_f(double v) { return v > 0.0 ? 1.0 : v < 0.0 ? -1.0 : v; }
inline double sq(double v)    { return v * v; }
// Math.random(): [0, 1), xorshift64 seeded once from the clock and where its
// state lives. Not for anything that must not be guessed.
// 53 bits of it, a double's worth, as a .dil's real is (it was 24, a float's).
inline double random01()
{
    static uint64_t s = 0;
    if (s == 0)
        s = ((uint64_t)std::time(nullptr) * 0x9E3779B97F4A7C15ull) ^ (uint64_t)(uintptr_t)&s ^ 1ull;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (double)(s >> 11) * (1.0 / 9007199254740992.0);
}

// factor > 1 darkens (the default is 2); below 1 it lightens.
Color darker(Color c, float factor);
Color lighter(Color c, float factor);

// `over` composited onto `base` by its alpha: Dil.tint().
Color tint(Color base, Color over);

// The same colour with a new alpha, 0..1.
Color alpha(Color c, float a);

// Dil.oklch(): a colour from its OKLCH lightness (0..1), chroma (0 grey, about
// 0.4 the most any screen shows) and hue, in degrees. What sRGB cannot show
// keeps its lightness and hue and loses chroma. Dil.oklchL(), oklchC() and
// oklchH() read the three back from a colour, so one colour can be made from
// another: Dil.oklch(Dil.oklchL(c) - 0.1, Dil.oklchC(c), Dil.oklchH(c)).
Color  oklch(float lightness, float chroma, float hue, float alpha);
double oklch_l(Color c);
double oklch_c(Color c);
double oklch_h(Color c);

// Dil.luminance(): WCAG's relative luminance, 0 black to 1 white; the
// contrast of two colours is (lighter + 0.05) / (darker + 0.05).
double luminance(Color c);

// Dil.contrasting(): a colour to write on `c` with: `c` blended towards white
// or black, whichever is further, by just enough for a contrast of `ratio`
// to 1 -- 4.5 for body text, 7 for the best. Opaque.
Color contrasting(Color c, float ratio);

// A string given where a colour is wanted: a colour name
// ("darkorange"), #RRGGBB or #AARRGGBB. Anything else is transparent black,
// the invalid colour.
Color color_from_text(const std::string& s);

// console.log(...): one line to the log -- stderr on the desktop, logcat on
// Android (tag "dil").
void console_log(const std::string& line);
// console.debug/info/log, warn and error: at dil::LogLevel `level` (0 Debug .. 3 Error).
void console_log(const std::string& line, int level);

// color.r .g .b .a, 0..1: which is 0 red, 1 green, 2 blue, 3 alpha.
inline float color_channel(Color c, int which)
{
    return (float)((c.v >> (8 * which)) & 0xFFu) * (1.0f / 255.0f);
}

// Material.color(Material.Red, Material.Shade600): Material Design's palette,
// colours 0 (Red) .. 18 (BlueGrey), shades 0 (50) .. 13 (A700).
// Material.shade(c, shade, dark): a shade of any colour, for a
// custom accent. Both in dil_material.cpp, linked only when named.
Color material_color(int colour, int shade);
Color material_shade(Color c, int shade, bool dark);

// Material.shadowOffset/shadowBlur/shadowSpread(elevation, layer): the numbers of
// one of the three box shadows of a surface raised `elevation` dp, as Material 2
// draws them. `what` is 0..2 in that order.
float material_shadow(int what, int elevation, int layer);

} // namespace dil
