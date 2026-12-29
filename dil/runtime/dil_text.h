// dil::text -- the everyday string operations, for an app's C++.
//
//     using namespace dil::text;
//     trimmed("  a b ")                      // "a b"
//     split("a,b,,c", ',')                   // {"a", "b", "", "c"}; split(s, ',', true) skips the empty one
//     join(parts, ", ")
//     lower("ÉCOLE")                         // "école"
//     starts_with(path, "http://")           // also ends_with, contains, equals_ci, starts_with_ci
//     replaced(s, "\r\n", "\n")
//     to_int("42", n)                        // true, n == 42; to_int("42x", n) is false
//     to_hex(bytes)                          // "0a1f..."
//     wide(path) / utf8(wpath)               // Windows only: UTF-8 <-> UTF-16
//
// Text is UTF-8 in a std::string, as everywhere in DIL: there is no string
// type of DIL's own, so nothing is converted where an app meets the standard
// library or another one. Every function takes a std::string_view -- a
// std::string, a literal or a piece of one, without a copy -- and one that
// makes text returns a std::string.
//
// This header includes none of the runtime: code with no screen in it (an
// app's parsers, its storage, a command-line tool of its own) uses it as it
// is. The functions are in dil_text.cpp, each on its own, so an app links the
// ones it calls and no others.
//
// The same operations, for a .dil, are its string methods (s.trim(),
// s.split(",")), which count and cut in code points; here an index or a
// length is in bytes, as std::string's are.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dil {
namespace text {

//-----------------------------------------------------------------------------
// Whitespace
//-----------------------------------------------------------------------------

// Whitespace off both ends. Whitespace is what is_space() says: ASCII's, the
// no-break space and Unicode's other spaces.
std::string trimmed(std::string_view s);
// The same without a copy: a piece of `s`, good for as long as `s` is. Not
// for the result of a function call (the text it is a piece of is gone at the
// end of the statement): keep that in a std::string and use trimmed().
std::string_view trim_view(std::string_view s);
// Trimmed, and every run of whitespace inside made one space.
std::string simplified(std::string_view s);

//-----------------------------------------------------------------------------
// Case
//-----------------------------------------------------------------------------

// Unicode's simple case mapping for Latin, Greek and Cyrillic (dil_case.h): a
// script outside them is left as it is. Nothing depends on the locale.
std::string lower(std::string_view s);
std::string upper(std::string_view s);
// ASCII letters only, every other byte as it is: for what is ASCII by its
// nature -- a file extension, a header's name, a hex digit.
std::string lower_ascii(std::string_view s);

// The same text but for the case of its letters.
bool equals_ci(std::string_view a, std::string_view b);
bool starts_with_ci(std::string_view s, std::string_view prefix);

//-----------------------------------------------------------------------------
// Looking
//-----------------------------------------------------------------------------

bool starts_with(std::string_view s, std::string_view prefix);
bool ends_with(std::string_view s, std::string_view suffix);
bool contains(std::string_view s, std::string_view needle);
bool contains(std::string_view s, char c);

//-----------------------------------------------------------------------------
// Pieces
//-----------------------------------------------------------------------------

// The pieces between each `sep`. "a,,b" is {"a", "", "b"}, or {"a", "b"} with
// skip_empty; "" is {""}, or {} with it.
std::vector<std::string> split(std::string_view s, char sep, bool skip_empty = false);
std::vector<std::string> split(std::string_view s, std::string_view sep, bool skip_empty = false);
// The same as pieces of `s`, with no copies: good for as long as `s` is.
std::vector<std::string_view> split_views(std::string_view s, char sep, bool skip_empty = false);
// The lines of a text: cut at "\n", a "\r" before it dropped, and no empty
// last line for a text that ends in one.
std::vector<std::string> lines(std::string_view s);

std::string join(const std::vector<std::string>& parts, std::string_view sep);
std::string join(const std::vector<std::string_view>& parts, std::string_view sep);

// Every `from` replaced by `to`. An empty `from` replaces nothing.
std::string replaced(std::string_view s, std::string_view from, std::string_view to);

//-----------------------------------------------------------------------------
// Numbers
//-----------------------------------------------------------------------------

// The whole of `s` as a number: an optional sign and digits, nothing round
// them. False, and `out` untouched, for anything else or a number too big.
bool to_int(std::string_view s, int64_t& out);
bool to_int(std::string_view s, int& out);

// The lenient ones: whitespace round the number is ignored, and what is not a
// number is 0 (`ok` says which). to_double reads "1.5" whatever the process's
// locale, and takes no "inf" or "nan".
int      to_int(std::string_view s, bool* ok = nullptr);
int64_t  to_long(std::string_view s, bool* ok = nullptr);
unsigned to_uint(std::string_view s, bool* ok = nullptr);
uint64_t to_ulong(std::string_view s, bool* ok = nullptr);
double   to_double(std::string_view s, bool* ok = nullptr);

// A number as text: a double as %.6g writes it ("0.5", "1e+10"), or with
// exactly `decimals` digits after the point. For text with values in it, see
// dil::fmt (dil_fmt.h).
std::string number(double v);
std::string number(long long v);
inline std::string number(int v) { return number((long long)v); }
inline std::string number(long v) { return number((long long)v); }
inline std::string number(unsigned v) { return number((long long)v); }
inline std::string number(unsigned long v) { return number((long long)v); }
std::string number(unsigned long long v);
std::string fixed(double v, int decimals);

//-----------------------------------------------------------------------------
// Bytes and escapes
//-----------------------------------------------------------------------------

// Each byte as two hexadecimal digits, in lower case; and back (either case).
// from_hex is false for an odd length or a character that is no digit.
std::string to_hex(std::string_view bytes);
bool        from_hex(std::string_view hex, std::string& out);

// <, >, & and " as HTML's entities.
std::string html_escaped(std::string_view s);

//-----------------------------------------------------------------------------
// Code points
//-----------------------------------------------------------------------------

// The code point at byte `i`, and `i` moved past it. A malformed byte reads
// as U+FFFD and moves one byte. `i` must be less than s.size().
uint32_t next_cp(std::string_view s, size_t& i);
void     append_cp(std::string& out, uint32_t cp);
bool     is_space(uint32_t cp);
// A letter of a script with case, or of the caseless ones text is commonly
// in (Hebrew, Arabic, kana, CJK, Hangul).
bool     is_letter(uint32_t cp);
// How many code points `s` holds.
size_t   length_cp(std::string_view s);

//-----------------------------------------------------------------------------
// Windows: UTF-16
//-----------------------------------------------------------------------------

#if defined(_WIN32)
// What a Win32 call written with a W takes, and what it answers, as DIL's
// UTF-8. Malformed input gives U+FFFD in its place, never a failure.
std::wstring wide(std::string_view utf8_text);
std::string  utf8(std::wstring_view wide_text);
#endif

} // namespace text
} // namespace dil
