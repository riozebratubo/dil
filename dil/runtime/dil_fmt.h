#pragma once

// dil::fmt -- text with values in it, written the way a .dil writes one.
//
//     dil::fmt("{} of {}", done, total)                 // "3 of 12"
//     dil::fmt("{1}, {0}", first, last)                 // by number: a translation may turn them round
//     dil::fmt("{:.1} MB in {:02}:{:02}", mb, min, sec) // "12.5 MB in 03:07"
//     dil::fmt("{:>8}|{:<6}|{:x}", "name", 42, 255)     // "    name|42    |ff"
//     dil::fmt_to(line, "{}\n", path);                  // appended to `line`
//
// In place of `std::to_string(a) + " of " + std::to_string(b)`, of snprintf
// into a buffer sized by guess, and of a `%d` given a string. The types are
// checked when it is compiled: an int, a real, a bool, a character, text (a
// std::string, a string_view, a literal) or an enum (as its number). Anything
// else is turned into text first, by the code that knows how.
//
// What `{}` writes is what "{value}" writes in a .dil: a whole number in
// full, a real in the fewest digits that read back as the same number
// (0.1 + 0.2 is "0.30000000000000004"; say `{:.2}` for "0.30"), a bool as
// true or false.
//
// Between the braces: `{}` the next value, `{2}` the third (counted from 0),
// and after a `:` how it is written, each part optional and in this order --
//
//     <  >  ^      to the left, the right or the middle of the width
//                  (numbers go to the right, text to the left, unless said)
//     0            a number's width filled with zeros after its sign: {:05} -> "-0042"
//     12           the width, in characters (code points); never cuts
//     .3           a real: that many digits after the point; text: at most
//                  that many characters
//     x  X         a whole number in hexadecimal
//     e            a real with an exponent: {:.2e} -> "1.50e+03"
//
// `{{` and `}}` write one brace. A place that cannot be filled -- no such
// value, a `:` part that does not parse -- is written out as it stands, so
// the mistake is seen in the text and nothing is read that is not there.
// Nothing is looked up by language or locale here: a number for a person to
// read in theirs is dil::i18n::format_number (dil_i18n.h).
//
// The cost: a call site builds one small array of its values and calls one
// function that every call shares (dil_fmt.cpp; it uses snprintf, no streams
// and no <format>). An app that never calls dil::fmt links none of it.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace dil {

namespace fmtd {

// One value, as the formatter takes it: 16 bytes, nothing owned.
struct Arg
{
    enum Kind : uint8_t { Int, UInt, Real, Float, Bool, Char, Text };
    Kind kind = Int;
    union
    {
        int64_t  i;
        uint64_t u;
        double   d;
        struct
        {
            const char* p;
            size_t      n;
        } s;
    };
};

inline Arg text_arg(const char* p, size_t n)
{
    Arg a;
    a.kind = Arg::Text;
    a.s.p  = p;
    a.s.n  = n;
    return a;
}

template <class T>
Arg arg(const T& v)
{
    using D = std::decay_t<T>;
    Arg a;
    if constexpr (std::is_same_v<D, bool>)
    {
        a.kind = Arg::Bool;
        a.i    = v ? 1 : 0;
    }
    else if constexpr (std::is_same_v<D, char>)
    {
        a.kind = Arg::Char;
        a.i    = (unsigned char)v;
    }
    else if constexpr (std::is_enum_v<D>)
    {
        a.kind = Arg::Int;
        a.i    = (int64_t)v;
    }
    else if constexpr (std::is_integral_v<D> && std::is_signed_v<D>)
    {
        a.kind = Arg::Int;
        a.i    = (int64_t)v;
    }
    else if constexpr (std::is_integral_v<D>)
    {
        a.kind = Arg::UInt;
        a.u    = (uint64_t)v;
    }
    else if constexpr (std::is_same_v<D, float>)
    {
        a.kind = Arg::Float;
        a.d    = (double)v;
    }
    else if constexpr (std::is_floating_point_v<D>)
    {
        a.kind = Arg::Real;
        a.d    = (double)v;
    }
    else if constexpr (std::is_convertible_v<const T&, std::string_view>)
    {
        // A std::string, a string_view, a literal, a char pointer (null: nothing).
        if constexpr (std::is_pointer_v<D>)
        {
            const std::string_view sv = v ? std::string_view(v) : std::string_view();
            a = text_arg(sv.data(), sv.size());
        }
        else
        {
            const std::string_view sv(v);
            a = text_arg(sv.data(), sv.size());
        }
    }
    else
    {
        static_assert(std::is_same_v<D, void>,
                      "dil::fmt takes numbers, bools, characters, text and enums; turn anything else "
                      "into text first");
    }
    return a;
}

// `pattern` with its places filled from `args`, appended to `out`.
void format(std::string& out, std::string_view pattern, const Arg* args, size_t count);

} // namespace fmtd

// `pattern` with each `{}` filled by the next value.
template <class... A>
std::string fmt(std::string_view pattern, const A&... values)
{
    const fmtd::Arg args[sizeof...(A) + 1] = { fmtd::arg(values)... };
    std::string     out;
    fmtd::format(out, pattern, args, sizeof...(A));
    return out;
}

// The same, added to the end of `out`: a line built in pieces, a log.
template <class... A>
void fmt_to(std::string& out, std::string_view pattern, const A&... values)
{
    const fmtd::Arg args[sizeof...(A) + 1] = { fmtd::arg(values)... };
    fmtd::format(out, pattern, args, sizeof...(A));
}

} // namespace dil
