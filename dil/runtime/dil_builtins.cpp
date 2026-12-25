// DIL's builtin library. See dil_builtins.h for what belongs here and why it is
// a translation unit of its own.

#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_color.h"
#include "dil/runtime/dil_unicode.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace dil {
namespace {

// A UTF-8 continuation byte is 10xxxxxx, so every other byte starts a code
// point. Counting those is enough to index by character without decoding.
bool continuation(char c)
{
    return ((unsigned char)c & 0xC0u) == 0x80u;
}

// The byte offset of code point `n`, or the string's size when it is past the
// end. Negative n is treated as 0.
size_t offset_of(const std::string& s, int n)
{
    if (n <= 0)
        return 0;
    int    seen = 0;
    size_t i    = 0;
    // Eight bytes of ASCII are eight code points: a word at a time while the
    // text is plain and the one asked for is that far off. charAt(i) and its
    // kin walk from the start each call, so a handler going through a long
    // string by index pays this walk once a character (review 2026-12-11 A13).
    while (i + 8 <= s.size() && n - seen >= 8)
    {
        uint64_t w;
        memcpy(&w, s.data() + i, 8);
        if (w & 0x8080808080808080ull)
            break;
        i += 8;
        seen += 8;
    }
    // (stray continuation bytes after them belong to the last one, as below)
    while (seen > 0 && i < s.size() && continuation(s[i]))
        ++i;
    if (seen == n)
        return i;
    while (i < s.size())
    {
        ++i;
        while (i < s.size() && continuation(s[i]))
            ++i;
        if (++seen == n)
            return i;
    }
    return s.size();
}

// A slice index: negative counts back from the end, and the result is clamped
// to 0..length.
int clamp_index(int i, int length)
{
    if (i < 0)
        i += length;
    if (i < 0)
        return 0;
    return i > length ? length : i;
}

// JavaScript's white space and line terminators.
bool space(uint32_t c)
{
    if (c < 0x80)
        return c == ' ' || (c >= 0x09 && c <= 0x0D);
    return c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
           c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xFEFF;
}

// The byte offset past leading white space.
size_t skip_space(const std::string& s)
{
    size_t i = 0;
    while (i < s.size())
    {
        size_t j = i;
        if (!space(uni::decode(s, j)))
            break;
        i = j;
    }
    return i;
}

// The byte offset where trailing white space starts, looking from `from` on.
size_t trailing_space(const std::string& s, size_t from)
{
    size_t end = from;
    for (size_t i = from; i < s.size();)
        if (!space(uni::decode(s, i)))
            end = i;
    return end;
}

// A byte offset as a code-point index.
int cp_index_of(const std::string& s, size_t byte)
{
    int n = 0;
    for (size_t i = 0; i < byte && i < s.size(); ++i)
        if (!continuation(s[i]))
            ++n;
    return n;
}

int sign_of(int v)
{
    return v < 0 ? -1 : v > 0 ? 1 : 0;
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

float clamp01(float v)
{
    // NaN to 0: a byte made of it, (uint8_t)NaN, is undefined.
    return !(v > 0.0f) ? 0.0f : (v > 1.0f ? 1.0f : v);
}

uint8_t byte_of(float v)
{
    // +0.5 rounds to nearest; the input is already clamped to 0..1.
    return (uint8_t)(clamp01(v) * 255.0f + 0.5f);
}

// One channel of a hue rotation, the usual HSL formula.
float hue_channel(float p, float q, float t)
{
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f)        return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

} // namespace

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------

int str_length(const std::string& s)
{
    int n = 0;
    for (char c : s)
        if (!continuation(c))
            ++n;
    return n;
}

std::vector<std::string> count_strings(int n)
{
    std::vector<std::string> out;
    if (n <= 0)
        return out;
    out.reserve((size_t)n);
    for (int i = 0; i < n; ++i)
        out.push_back(std::to_string(i));
    return out;
}

std::string str_slice(const std::string& s, int from)
{
    return str_slice(s, from, str_length(s));
}

std::string str_slice(const std::string& s, int from, int to)
{
    const int length = str_length(s);
    const int a      = clamp_index(from, length);
    const int b      = clamp_index(to, length);
    if (a >= b)
        return std::string();
    // As many characters as bytes: plain ASCII, where an index is an offset.
    if ((size_t)length == s.size())
        return s.substr((size_t)a, (size_t)(b - a));

    const size_t start = offset_of(s, a);
    const size_t end   = offset_of(s, b);
    return s.substr(start, end - start);
}

int str_character_count(const std::string& s)
{
    return uni::grapheme_count(s);
}

// The whole of Unicode's full case mapping: "Straße" is "STRASSE", and a
// capital sigma ending a word lower-cases to the final form.
std::string str_upper(const std::string& s)
{
    return uni::upper(s);
}

std::string str_lower(const std::string& s)
{
    return uni::lower(s);
}

std::string str_trim(const std::string& s)
{
    const size_t a = skip_space(s);
    return s.substr(a, trailing_space(s, a) - a);
}

std::string str_trim_start(const std::string& s)
{
    return s.substr(skip_space(s));
}

std::string str_trim_end(const std::string& s)
{
    return s.substr(0, trailing_space(s, 0));
}

bool str_starts_with(const std::string& s, const std::string& what)
{
    return s.size() >= what.size() && s.compare(0, what.size(), what) == 0;
}

bool str_ends_with(const std::string& s, const std::string& what)
{
    return s.size() >= what.size() &&
           s.compare(s.size() - what.size(), what.size(), what) == 0;
}

bool str_includes(const std::string& s, const std::string& what)
{
    return s.find(what) != std::string::npos;
}

std::string str_substring(const std::string& s, int from)
{
    return str_substring(s, from, 0x7FFFFFFF);
}

std::string str_substring(const std::string& s, int from, int to)
{
    if (from < 0) from = 0;
    if (to < 0)   to = 0;
    if (from > to)
    {
        const int t = from;
        from        = to;
        to          = t;
    }
    const size_t a = offset_of(s, from);
    const size_t b = offset_of(s, to);
    return s.substr(a, b - a);
}

std::string str_char_at(const std::string& s, int i)
{
    if (i < 0)
        return std::string();
    const size_t a = offset_of(s, i);
    const size_t b = offset_of(s, i + 1);
    return s.substr(a, b - a);
}

std::string str_at(const std::string& s, int i)
{
    return str_char_at(s, i < 0 ? i + str_length(s) : i);
}

int str_code_point_at(const std::string& s, int i)
{
    if (i < 0)
        return -1;
    size_t a = offset_of(s, i);
    if (a >= s.size())
        return -1;
    return (int)uni::decode(s, a);
}

std::string str_from_code_points(std::initializer_list<int> cps)
{
    std::string out;
    for (int c : cps)
    {
        if (c < 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
            c = 0xFFFD;
        uni::encode((uint32_t)c, out);
    }
    return out;
}

int str_index_of(const std::string& s, const std::string& what, int from)
{
    const size_t start = offset_of(s, from < 0 ? 0 : from);
    if (start > s.size())
        return -1;
    const size_t at = s.find(what, start);
    return at == std::string::npos ? -1 : cp_index_of(s, at);
}

int str_last_index_of(const std::string& s, const std::string& what, int from)
{
    const size_t limit = offset_of(s, from < 0 ? 0 : from);
    const size_t at    = s.rfind(what, limit);
    return at == std::string::npos ? -1 : cp_index_of(s, at);
}

std::vector<std::string> str_split(const std::string& s, const std::string& sep, int limit)
{
    std::vector<std::string> out;
    if (limit == 0)
        return out;
    const size_t most = limit < 0 ? (size_t)-1 : (size_t)limit;
    if (sep.empty())
    {
        for (size_t i = 0; i < s.size() && out.size() < most;)
        {
            const size_t a = i;
            uni::decode(s, i);
            out.push_back(s.substr(a, i - a));
        }
        return out;
    }
    size_t a = 0;
    while (out.size() < most)
    {
        const size_t at = s.find(sep, a);
        if (at == std::string::npos)
        {
            out.push_back(s.substr(a));
            break;
        }
        out.push_back(s.substr(a, at - a));
        a = at + sep.size();
    }
    return out;
}

std::string str_join(const std::vector<std::string>& parts, const std::string& sep)
{
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i)
            out += sep;
        out += parts[i];
    }
    return out;
}

namespace {

// $$, $&, $` and $' in a replacement, for a match at [at, at + len) of s.
void substitute(std::string& out, const std::string& with, const std::string& s, size_t at,
                size_t len)
{
    for (size_t i = 0; i < with.size(); ++i)
    {
        if (with[i] == '$' && i + 1 < with.size())
        {
            const char n = with[i + 1];
            if (n == '$')  { out += '$'; ++i; continue; }
            if (n == '&')  { out.append(s, at, len); ++i; continue; }
            if (n == '`')  { out.append(s, 0, at); ++i; continue; }
            if (n == '\'') { out.append(s, at + len, std::string::npos); ++i; continue; }
        }
        out += with[i];
    }
}

std::string padding(const std::string& s, int length, const std::string& fill)
{
    const int have = str_length(s);
    if (length <= have || fill.empty())
        return std::string();
    int         need = length - have;
    const int   fl   = str_length(fill);
    // A fill of stray continuation bytes counts no characters: no padding
    // (it was `k += 0` for ever, and a modulo by zero).
    if (fl <= 0)
        return std::string();
    // No more padding than repeat() makes, 16 MB of it: s.padStart(2147483647)
    // grew a 2 GB string, and running out of memory with exceptions off ends
    // the app (JavaScript throws a RangeError there).
    const size_t cap = (size_t)16 << 20;
    if ((size_t)need / (size_t)fl > cap / fill.size())
        need = (int)(cap / fill.size()) * fl;
    std::string out;
    for (int k = 0; k + fl <= need; k += fl)
        out += fill;
    out += str_slice(fill, 0, need % fl);
    return out;
}

// The whole string as a number, white space around it aside; `ok` says
// whether it was one. The point is `decimal` (the active language's) or '.',
// which every language reads too: toFixed() and JavaScript's numbers write
// '.' whatever the language (dilc review 2026-10-21, user's decision).
double parse_float(const std::string& s, char decimal, bool& ok)
{
    ok             = false;
    const size_t a = skip_space(s);
    const size_t b = trailing_space(s, a);
    if (a >= b)
        return 0.0;

    // ASCII from here on, rewritten with a '.' for strtod, which reads the C
    // locale's.
    std::string t;
    size_t      i = a;
    if (s[i] == '+' || s[i] == '-')
        t += s[i++];
    int  digits = 0;
    bool point  = false;
    for (; i < b; ++i)
    {
        const char c = s[i];
        if (c >= '0' && c <= '9')
        {
            t += c;
            ++digits;
        }
        else if ((c == decimal || c == '.') && !point)
        {
            t += '.';
            point = true;
        }
        else
            break;
    }
    if (digits == 0)
        return 0.0;
    if (i < b && (s[i] == 'e' || s[i] == 'E'))
    {
        t += 'e';
        ++i;
        if (i < b && (s[i] == '+' || s[i] == '-'))
            t += s[i++];
        int exp_digits = 0;
        for (; i < b && s[i] >= '0' && s[i] <= '9'; ++i, ++exp_digits)
            t += s[i];
        if (exp_digits == 0)
            return 0.0;
    }
    if (i != b)
        return 0.0;
    ok = true;
    return strtod(t.c_str(), nullptr);
}

int parse_int(const std::string& s, bool& ok)
{
    ok             = false;
    const size_t a = skip_space(s);
    const size_t b = trailing_space(s, a);
    size_t       i = a;
    bool         neg = false;
    if (i < b && (s[i] == '+' || s[i] == '-'))
        neg = s[i++] == '-';
    if (i >= b)
        return 0;
    long long v = 0;
    for (; i < b; ++i)
    {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        v = v * 10 + (s[i] - '0');
        if (v > 2147483648LL)
            return 0;
    }
    if (neg)
        v = -v;
    if (v > 2147483647LL)
        return 0;
    ok = true;
    return (int)v;
}

} // namespace

std::string str_replace(const std::string& s, const std::string& what, const std::string& with)
{
    const size_t at = s.find(what);
    if (at == std::string::npos)
        return s;
    std::string out = s.substr(0, at);
    substitute(out, with, s, at, what.size());
    out.append(s, at + what.size(), std::string::npos);
    return out;
}

std::string str_replace_all(const std::string& s, const std::string& what, const std::string& with)
{
    std::string out;
    if (what.empty())
    {
        // Before every code point and at the end, as JavaScript does.
        for (size_t i = 0;;)
        {
            substitute(out, with, s, i, 0);
            if (i >= s.size())
                break;
            const size_t b = i;
            uni::decode(s, i);
            out.append(s, b, i - b);
        }
        return out;
    }
    size_t a = 0;
    for (;;)
    {
        const size_t at = s.find(what, a);
        if (at == std::string::npos)
            break;
        out.append(s, a, at - a);
        substitute(out, with, s, at, what.size());
        a = at + what.size();
    }
    out.append(s, a, std::string::npos);
    return out;
}

std::string str_pad_start(const std::string& s, int length, const std::string& fill)
{
    return padding(s, length, fill) + s;
}

std::string str_pad_end(const std::string& s, int length, const std::string& fill)
{
    return s + padding(s, length, fill);
}

std::string str_repeat(const std::string& s, int n)
{
    if (n <= 0 || s.empty())
        return std::string();
    const size_t cap = (size_t)16 << 20;
    if ((size_t)n > cap / s.size())
        n = (int)(cap / s.size());
    std::string out;
    out.reserve(s.size() * (size_t)n);
    for (int i = 0; i < n; ++i)
        out += s;
    return out;
}

double str_to_float(const std::string& s, char decimal)
{
    bool ok;
    return parse_float(s, decimal, ok);
}

bool str_is_float(const std::string& s, char decimal)
{
    bool ok;
    parse_float(s, decimal, ok);
    return ok;
}

int str_to_int(const std::string& s)
{
    bool ok;
    return parse_int(s, ok);
}

bool str_is_int(const std::string& s)
{
    bool ok;
    parse_int(s, ok);
    return ok;
}

int js_parse_int(const std::string& s, int radix)
{
    size_t i = skip_space(s);
    bool   neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        neg = s[i++] == '-';
    if (radix != 0 && (radix < 2 || radix > 36))
        return 0;
    const bool hex_ok = radix == 0 || radix == 16;
    if (radix == 0)
        radix = 10;
    if (hex_ok && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X'))
    {
        i += 2;
        radix = 16;
    }
    long long v = 0;
    bool      any = false;
    for (; i < s.size(); ++i)
    {
        const char c = s[i];
        const int  d = c >= '0' && c <= '9' ? c - '0'
                     : c >= 'a' && c <= 'z' ? c - 'a' + 10
                     : c >= 'A' && c <= 'Z' ? c - 'A' + 10
                                            : 99;
        if (d >= radix)
            break;
        any = true;
        if (v <= 2147483648LL)   // past an int's reach it only saturates
            v = v * radix + d;
    }
    if (!any)
        return 0;
    if (neg)
        v = -v;
    return v > 2147483647LL ? 2147483647 : v < -2147483648LL ? -2147483647 - 1 : (int)v;
}

double js_parse_float(const std::string& s)
{
    size_t      i = skip_space(s);
    std::string t;   // the number's own text, for strtod
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        t += s[i++];
    if (s.compare(i, 8, "Infinity") == 0)
        return t == "-" ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    int digits = 0;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits)
        t += s[i];
    if (i < s.size() && s[i] == '.')
    {
        t += s[i++];
        for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i, ++digits)
            t += s[i];
    }
    if (digits == 0)
        return std::numeric_limits<double>::quiet_NaN();
    // An exponent only when a digit follows it: "1e" is 1, "1e5x" is 100000.
    if (i + 1 < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-'))
            ++j;
        if (j < s.size() && s[j] >= '0' && s[j] <= '9')
        {
            t.append(s, i, j - i);
            for (; j < s.size() && s[j] >= '0' && s[j] <= '9'; ++j)
                t += s[j];
        }
    }
    return strtod(t.c_str(), nullptr);
}

double js_number(const std::string& s)
{
    // JavaScript's white space and line terminators at both ends: all of
    // them, as space() and parseFloat() take them -- the Zs spaces (U+1680,
    // U+2000..200A, U+202F, U+205F, U+3000) too, which this left as NaN
    // (review 2026-11-02h).
    const auto space_at = [&](size_t i, size_t& n) {
        size_t j = i;
        const bool sp = space(uni::decode(s, j));
        n = j - i;
        return sp;
    };
    size_t b = 0, e = s.size(), n = 0;
    while (b < e && space_at(b, n))
        b += n;
    while (e > b)
    {
        size_t k = e - 1;
        while (k > b && ((unsigned char)s[k] & 0xC0) == 0x80)
            --k;   // the first byte of the last character
        if (!space_at(k, n) || k + n != e)
            break;
        e = k;
    }
    const std::string t = s.substr(b, e - b);
    const double      nan = std::numeric_limits<double>::quiet_NaN();
    if (t.empty())
        return 0.0;

    // 0x1f, 0b101, 0o17: no sign, digits of that base only.
    if (t.size() > 2 && t[0] == '0' && t[1] && strchr("xXbBoO", t[1]))   // (strchr finds the NUL that ends the list)
    {
        const int base = (t[1] == 'x' || t[1] == 'X') ? 16 : (t[1] == 'b' || t[1] == 'B') ? 2 : 8;
        double    v    = 0;
        for (size_t i = 2; i < t.size(); ++i)
        {
            const char c = t[i];
            const int  d = c >= '0' && c <= '9' ? c - '0'
                         : c >= 'a' && c <= 'f' ? c - 'a' + 10
                         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                : 99;
            if (d >= base)
                return nan;
            v = v * base + d;
        }
        return v;
    }

    size_t i = 0;
    if (t[0] == '+' || t[0] == '-')
        ++i;
    if (t.compare(i, std::string::npos, "Infinity") == 0)
        return t[0] == '-' ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    // Digits with at most one point, at least one digit, then an exponent
    // with digits of its own: what strtod would also take as hex or "nan"
    // is refused first.
    int digits = 0;
    for (; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i)
        ++digits;
    if (i < t.size() && t[i] == '.')
        for (++i; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i)
            ++digits;
    if (digits == 0)
        return nan;
    if (i < t.size() && (t[i] == 'e' || t[i] == 'E'))
    {
        ++i;
        if (i < t.size() && (t[i] == '+' || t[i] == '-'))
            ++i;
        int exp = 0;
        for (; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i)
            ++exp;
        if (exp == 0)
            return nan;
    }
    if (i != t.size())
        return nan;
    return strtod(t.c_str(), nullptr);
}

std::string int_to_string(int v, int radix)
{
    if (radix < 2 || radix > 36)
        radix = 10;
    unsigned long long u = v < 0 ? (unsigned long long)(-(long long)v) : (unsigned long long)v;
    char               buf[72];
    int                n = 0;
    do
    {
        const int d = (int)(u % (unsigned)radix);
        buf[n++]    = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        u /= (unsigned)radix;
    } while (u);
    std::string out;
    if (v < 0)
        out += '-';
    while (n)
        out += buf[--n];
    return out;
}

bool str_equals_ignore_case(const std::string& a, const std::string& b)
{
    return str_compare_ignore_case(a, b) == 0;
}

int str_compare_ignore_case(const std::string& a, const std::string& b)
{
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size())
    {
        const uint32_t x = uni::fold(uni::decode(a, i));
        const uint32_t y = uni::fold(uni::decode(b, j));
        if (x != y)
            return x < y ? -1 : 1;
    }
    return i < a.size() ? 1 : j < b.size() ? -1 : 0;
}

std::string url_encode(const std::string& s)
{
    static const char kHex[] = "0123456789ABCDEF";
    std::string       out;
    out.reserve(s.size());
    for (char ch : s)
    {
        const unsigned char c = (unsigned char)ch;
        const bool keep = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || (c && strchr("-_.!~*'()", c));
        if (keep)
            out += (char)c;
        else
        {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

std::string url_decode(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size() && hex_digit(s[i + 1]) >= 0 &&
            hex_digit(s[i + 2]) >= 0)
        {
            out += (char)(hex_digit(s[i + 1]) * 16 + hex_digit(s[i + 2]));
            i += 2;
        }
        else
            out += s[i];
    }
    return out;
}

std::string base64_encode(const std::string& s)
{
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string       out;
    out.reserve((s.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < s.size(); i += 3)
    {
        const uint32_t v = ((uint32_t)(unsigned char)s[i] << 16) |
                           ((uint32_t)(unsigned char)s[i + 1] << 8) | (unsigned char)s[i + 2];
        out += kB64[v >> 18];
        out += kB64[(v >> 12) & 63];
        out += kB64[(v >> 6) & 63];
        out += kB64[v & 63];
    }
    if (i < s.size())
    {
        uint32_t v = (uint32_t)(unsigned char)s[i] << 16;
        if (i + 1 < s.size())
            v |= (uint32_t)(unsigned char)s[i + 1] << 8;
        out += kB64[v >> 18];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < s.size() ? kB64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string base64_decode(const std::string& s)
{
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    uint32_t    acc  = 0;
    int         bits = 0;
    size_t      pads = 0;
    size_t      used = 0;
    for (char c : s)
    {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
            continue;
        if (c == '=')
        {
            ++pads;
            continue;
        }
        const int v = value(c);
        if (v < 0 || pads)
            return std::string();
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        ++used;
        if (bits >= 8)
        {
            bits -= 8;
            out += (char)((acc >> bits) & 0xFF);
        }
    }
    if (used % 4 == 1 || pads > 2 || (pads && (used + pads) % 4 != 0))
        return std::string();
    return out;
}

namespace {

// The placeholder at s[i] (a '%'), as arg() reads one: an
// optional 'L', then one or two digits. Its number, or -1 when there is none;
// `len` is how many bytes it takes and `localized` whether it had the 'L'.
int arg_escape(const std::string& s, size_t i, size_t& len, bool& localized)
{
    size_t j  = i + 1;
    localized = j < s.size() && s[j] == 'L';
    if (localized)
        ++j;
    if (j >= s.size() || s[j] < '0' || s[j] > '9')
        return -1;
    int n = s[j++] - '0';
    if (j < s.size() && s[j] >= '0' && s[j] <= '9')
        n = n * 10 + (s[j++] - '0');
    len = j - i;
    return n;
}

} // namespace

std::string str_arg(const std::string& s, const std::string& v) { return str_arg(s, v, v); }

std::string str_arg(const std::string& s, const std::string& v, const std::string& localized)
{
    // The lowest-numbered placeholder, so repeated .arg() calls fill %1, then
    // %2, whatever order they appear in the string. A placeholder
    // has one or two digits ("%10" is the tenth, not "%1" and a 0) and may be
    // %L1, which takes the number written the language's way.
    int lowest = -1;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '%')
            continue;
        size_t len;
        bool   loc;
        const int n = arg_escape(s, i, len, loc);
        if (n >= 0 && (lowest < 0 || n < lowest))
            lowest = n;
    }
    if (lowest < 0)
        return s;

    std::string out;
    out.reserve(s.size() + v.size());
    for (size_t i = 0; i < s.size();)
    {
        size_t len = 0;
        bool   loc = false;
        if (s[i] == '%' && arg_escape(s, i, len, loc) == lowest)
        {
            out += loc ? localized : v;
            i += len;
        }
        else
        {
            out += s[i++];
        }
    }
    return out;
}

// arg() of a real's default, which .arg() of a number is: printf's
// %g with six significant digits ("0.3", "1234.57", "1.23457e+08"), a half
// taken up rather than to the even digit, NaN and the infinities spelled
// them, and no "-0".
std::string format_g6(double v)
{
    if (v != v)
        return "nan";
    if (v == HUGE_VAL || v == -HUGE_VAL)
        return v < 0 ? "-inf" : "inf";
    if (v == 0.0)
        return "0";
    // Exactly halfway at six digits: the seventh is a 5 and nothing follows it.
    // 17 digits find the candidates cheaply; the full expansion (a double's is
    // at most 767 significant digits) says whether it really ends there.
    char e17[40];
    snprintf(e17, sizeof e17, "%.16e", v);
    const char* m = e17[0] == '-' ? e17 + 1 : e17;   // d.dddddddddddddddde+XX
    bool        tie = m[7] == '5';
    for (int i = 8; tie && i <= 17; ++i)
        tie = m[i] == '0';
    if (tie)
    {
        static const int kExact = 780;
        std::string      all((size_t)kExact + 16, '\0');
        snprintf(&all[0], all.size(), "%.*e", kExact, v);
        const char* p = all.c_str() + (all[0] == '-' ? 1 : 0) + 8;
        for (; tie && *p && *p != 'e'; ++p)
            tie = *p == '0';
        if (tie)
            v = nextafter(v, v < 0 ? -HUGE_VAL : HUGE_VAL);
    }
    char buf[40];
    snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

std::string to_fixed(double v, int digits)
{
    // JavaScript takes 0 to 100 digits; 17 was the most here, and
    // (0.1).toFixed(20) came out three digits short (dilc review 2026-10-28b).
    if (digits < 0)   digits = 0;
    if (digits > 100) digits = 100;

    const double d = v;
    char         buf[256];
    // NaN, an infinity and anything from 1e21 up are written as the number
    // itself is, as JavaScript does: "NaN", "1e+21" -- printf said "nan" and
    // all 22 digits.
    if (!(d == d) || d >= 1e21 || d <= -1e21)
    {
        std::string s;
        append(s, d);
        return s;
    }

    // The value's exact decimal digits, as far as 160 after the point,
    // rounded here rather than by printf, which takes a tie to the
    // even digit: JavaScript takes it up, so 2.5 is "3" and 0.125 is "0.13".
    snprintf(buf, sizeof(buf), "%.160f", d < 0.0 ? -d : d);
    std::string s   = buf;
    const size_t dot = s.find('.');
    bool         up  = s[dot + 1 + (size_t)digits] >= '5';
    s.resize(digits > 0 ? dot + 1 + (size_t)digits : dot);
    for (size_t i = s.size(); up && i-- > 0;)
    {
        if (s[i] == '.')
            continue;
        if (s[i] != '9')
        {
            ++s[i];
            up = false;
        }
        else
            s[i] = '0';
    }
    if (up)
        s.insert(s.begin(), '1');
    return d < 0.0 ? "-" + s : s;
}

//-----------------------------------------------------------------------------
// Colours
//-----------------------------------------------------------------------------

Color rgba(float r, float g, float b, float a)
{
    return Color::rgba(byte_of(r), byte_of(g), byte_of(b), byte_of(a));
}

Color hsla(float h, float s, float l, float a)
{
    // Wrapped into 0..1 by floor: (int)h of a hue past INT_MAX, or of NaN,
    // is undefined.
    h = h - floorf(h);
    if (!(h >= 0.0f && h < 1.0f))
        h = 0.0f;
    s = clamp01(s);
    l = clamp01(l);

    if (s <= 0.0f)
        return Color::rgba(byte_of(l), byte_of(l), byte_of(l), byte_of(a));

    const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float p = 2.0f * l - q;
    return Color::rgba(byte_of(hue_channel(p, q, h + 1.0f / 3.0f)),
                       byte_of(hue_channel(p, q, h)),
                       byte_of(hue_channel(p, q, h - 1.0f / 3.0f)),
                       byte_of(a));
}

// lighter() and darker() work on the colour's HSV value: times the factor, or
// divided by it. What that would push the value past full comes off the
// saturation instead, so a bright colour made lighter turns paler, where
// scaling R, G and B would clip the strongest channel and shift the hue.
namespace {

Color with_value_scaled(Color c, float scale)
{
    const int r = (int)(c.v & 0xFFu), g = (int)((c.v >> 8) & 0xFFu), b = (int)((c.v >> 16) & 0xFFu);
    const int top = r > g ? (r > b ? r : b) : (g > b ? g : b);
    const int low = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (top == 0)
        return c;
    float v = (float)top / 255.0f * scale;
    float s = (float)(top - low) / (float)top;
    if (v > 1.0f)
    {
        s -= v - 1.0f;
        s = s > 0.0f ? s : 0.0f;
        v = 1.0f;
    }
    const auto channel = [&](int x) {
        // How far below the value this channel is, as a share of the chroma.
        const float below = top > low ? (float)(top - x) / (float)(top - low) : 0.0f;
        return (uint8_t)(v * (1.0f - s * below) * 255.0f + 0.5f);
    };
    return Color::rgba(channel(r), channel(g), channel(b), (uint8_t)(c.v >> 24));
}

} // namespace

// A factor of 0 or less leaves the colour as it is.
Color darker(Color c, float factor)
{
    return factor > 0.0f ? with_value_scaled(c, 1.0f / factor) : c;
}

Color lighter(Color c, float factor)
{
    return factor > 0.0f ? with_value_scaled(c, factor) : c;
}

Color tint(Color base, Color over)
{
    const float a = (float)((over.v >> 24) & 0xFFu) / 255.0f;
    if (a >= 1.0f)
        return over;

    auto mix = [&](unsigned shift) {
        const float o = (float)((over.v >> shift) & 0xFFu) / 255.0f;
        const float b = (float)((base.v >> shift) & 0xFFu) / 255.0f;
        return byte_of(o * a + b * (1.0f - a));
    };
    // The alpha too: a translucent tint over a
    // transparent base is as opaque as the tint.
    const float base_a = (float)((base.v >> 24) & 0xFFu) / 255.0f;
    return Color::rgba(mix(0), mix(8), mix(16), byte_of(a + base_a * (1.0f - a)));
}

Color alpha(Color c, float a)
{
    return Color::rgba((uint8_t)(c.v & 0xFFu),
                       (uint8_t)((c.v >> 8) & 0xFFu),
                       (uint8_t)((c.v >> 16) & 0xFFu),
                       byte_of(a));
}

// OKLCH and contrast: Dil.oklch(), Dil.oklchL/C/H(), Dil.luminance() and
// Dil.contrasting(). In doubles throughout, so the Rust port agrees to the
// byte. The matrices are Bjorn Ottosson's OKLab (2021 revision).
namespace {

struct Lin { double r, g, b; };

double srgb_decode(double v) { return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }
double srgb_encode(double v)
{
    v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
    return v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
}

Lin linear_of(Color c)
{
    return { srgb_decode((double)(c.v & 0xFFu) / 255.0), srgb_decode((double)((c.v >> 8) & 0xFFu) / 255.0),
             srgb_decode((double)((c.v >> 16) & 0xFFu) / 255.0) };
}

Color color_of(Lin v, uint8_t a)
{
    const auto byte = [](double x) { return (uint8_t)(srgb_encode(x) * 255.0 + 0.5); };
    return Color::rgba(byte(v.r), byte(v.g), byte(v.b), a);
}

Lin oklab_to_linear(double L, double a, double b)
{
    const double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
    const double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
    const double s_ = L - 0.0894841775 * a - 1.2914855480 * b;
    const double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    return { 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
             -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
             -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s };
}

void oklab_of(Color c, double& L, double& a, double& b)
{
    const Lin    v  = linear_of(c);
    const double l_ = cbrt(0.4122214708 * v.r + 0.5363325363 * v.g + 0.0514459929 * v.b);
    const double m_ = cbrt(0.2119034982 * v.r + 0.6806995451 * v.g + 0.1073969566 * v.b);
    const double s_ = cbrt(0.0883024619 * v.r + 0.2817188376 * v.g + 0.6299787005 * v.b);
    L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
    a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
    b = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
}

bool in_gamut(Lin v)
{
    const double e = 0.0005;
    return v.r >= -e && v.r <= 1.0 + e && v.g >= -e && v.g <= 1.0 + e && v.b >= -e && v.b <= 1.0 + e;
}

const double kDegrees = 0.017453292519943295;

} // namespace

// A lightness past 0..1 is held to it, and a chroma the screen cannot show at
// that lightness and hue is pulled in until it can: the hue is kept, as a
// browser keeps it.
Color oklch(float lightness, float chroma, float hue, float alpha)
{
    const double L  = lightness < 0.0f ? 0.0 : lightness > 1.0f ? 1.0 : (double)lightness;
    const double C  = chroma > 0.0f ? (double)chroma : 0.0;
    const double ca = cos((double)hue * kDegrees), sa = sin((double)hue * kDegrees);
    Lin v = oklab_to_linear(L, C * ca, C * sa);
    if (!in_gamut(v))
    {
        double lo = 0.0, hi = C;
        for (int i = 0; i < 24; ++i)
        {
            const double mid = (lo + hi) * 0.5;
            if (in_gamut(oklab_to_linear(L, mid * ca, mid * sa)))
                lo = mid;
            else
                hi = mid;
        }
        v = oklab_to_linear(L, lo * ca, lo * sa);
    }
    return color_of(v, byte_of(alpha));
}

double oklch_l(Color c)
{
    double L, a, b;
    oklab_of(c, L, a, b);
    return L;
}

double oklch_c(Color c)
{
    double L, a, b;
    oklab_of(c, L, a, b);
    return sqrt(a * a + b * b);
}

// In degrees, 0 up to 360; a grey has no hue, and answers 0.
double oklch_h(Color c)
{
    double L, a, b;
    oklab_of(c, L, a, b);
    if (a * a + b * b < 1e-10)
        return 0.0;
    const double h = atan2(b, a) / kDegrees;
    return h < 0.0 ? h + 360.0 : h;
}

double luminance(Color c)
{
    const Lin v = linear_of(c);
    return 0.2126 * v.r + 0.7152 * v.g + 0.0722 * v.b;
}

// White over a colour darker than where black and white tie (a luminance of
// 0.1791), black over a lighter one, and only as much of it as `ratio` asks:
// the colour blended towards it in linear light. Where the ratio cannot be
// had, all of it -- the most contrast that colour allows.
Color contrasting(Color c, float ratio)
{
    const Lin    v = linear_of(c);
    const double y = 0.2126 * v.r + 0.7152 * v.g + 0.0722 * v.b;
    const double k = ratio > 1.0f ? (double)ratio : 1.0;
    const double to = y < 0.1791 ? 1.0 : 0.0;
    double t = to > 0.0 ? (k * (y + 0.05) - 0.05 - y) / (1.0 - y > 0.0001 ? 1.0 - y : 0.0001)
                        : 1.0 - ((y + 0.05) / k - 0.05) / (y > 0.0001 ? y : 0.0001);
    t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
    return color_of({ t * to + (1.0 - t) * v.r, t * to + (1.0 - t) * v.g, t * to + (1.0 - t) * v.b }, 255);
}

Color color_from_text(const std::string& s)
{
    Color c = Color::rgba(0, 0, 0, 0);
    color_from_string(s, c);
    return c;
}

void console_log(const std::string& line)
{
    ::dil::log_text(::dil::LogLevel::Info, "dil", line.c_str());
}

void console_log(const std::string& line, int level)
{
    const ::dil::LogLevel l = level <= 0 ? ::dil::LogLevel::Debug
                            : level == 1 ? ::dil::LogLevel::Info
                            : level == 2 ? ::dil::LogLevel::Warning
                                         : ::dil::LogLevel::Error;
    ::dil::log_text(l, "dil", line.c_str());
}

} // namespace dil
