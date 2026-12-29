// dil::text: see dil_text.h. Each function stands on its own (the linker
// drops the ones an app does not call), nothing here allocates beyond the
// text it returns, and nothing asks the C runtime's locale for anything but
// the decimal point a printf or a strtod is about to use.
#include "dil/runtime/dil_text.h"

#include "dil/runtime/dil_case.h"

#include <climits>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dil {
namespace text {

namespace {

bool ascii_space(char ch) { return ch == ' ' || (ch >= 9 && ch <= 13); }

std::string_view trimmed_ascii(std::string_view s)
{
    while (!s.empty() && ascii_space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && ascii_space(s.back()))
        s.remove_suffix(1);
    return s;
}

// The locale's decimal point when it is not ".", else null: printf and
// strtod follow LC_NUMERIC, and an app or a library it loads may have set one.
const char* odd_decimal_point()
{
    const struct lconv* lc = localeconv();
    const char*         dp = lc ? lc->decimal_point : nullptr;
    return dp && *dp && strcmp(dp, ".") != 0 ? dp : nullptr;
}

// What printf wrote for a double, with '.' for the decimal point.
std::string printed(const char* buf)
{
    std::string out = buf;
    if (const char* dp = odd_decimal_point())
    {
        const size_t at = out.find(dp);
        if (at != std::string::npos)
            out.replace(at, strlen(dp), ".");
    }
    return out;
}

template <class Piece>
void split_into(std::vector<Piece>& out, std::string_view s, std::string_view sep, bool skip_empty)
{
    size_t start = 0;
    for (;;)
    {
        const size_t at   = sep.empty() ? std::string_view::npos : s.find(sep, start);
        const size_t stop = at == std::string_view::npos ? s.size() : at;
        if (!(skip_empty && stop == start))
            out.emplace_back(s.substr(start, stop - start));
        if (at == std::string_view::npos)
            break;
        start = at + sep.size();
    }
}

template <class Parts>
std::string join_of(const Parts& parts, std::string_view sep)
{
    size_t total = 0;
    for (const auto& p : parts)
        total += p.size() + sep.size();
    std::string out;
    out.reserve(total);
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i)
            out += sep;
        out += parts[i];
    }
    return out;
}

} // namespace

//-----------------------------------------------------------------------------
// Code points
//-----------------------------------------------------------------------------

uint32_t next_cp(std::string_view s, size_t& i)
{
    const unsigned char b = (unsigned char)s[i];
    if (b < 0x80)
    {
        ++i;
        return b;
    }
    int      n = 0;
    uint32_t c = 0;
    if ((b & 0xE0) == 0xC0)      { n = 1; c = b & 0x1F; }
    else if ((b & 0xF0) == 0xE0) { n = 2; c = b & 0x0F; }
    else if ((b & 0xF8) == 0xF0) { n = 3; c = b & 0x07; }
    if (n == 0 || i + (size_t)n >= s.size())
    {
        ++i;
        return 0xFFFD;
    }
    for (int k = 1; k <= n; ++k)
    {
        const unsigned char t = (unsigned char)s[i + (size_t)k];
        if ((t & 0xC0) != 0x80)
        {
            ++i;
            return 0xFFFD;
        }
        c = (c << 6) | (t & 0x3F);
    }
    i += (size_t)n + 1;
    return c;
}

void append_cp(std::string& out, uint32_t cp)
{
    ucase::put(out, cp);
}

bool is_space(uint32_t c)
{
    if (c == ' ' || (c >= 0x09 && c <= 0x0D))
        return true;
    return c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
           c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

bool is_letter(uint32_t c)
{
    if (ucase::is_letter(c))
        return true;
    return (c >= 0x05D0 && c <= 0x05EA) || (c >= 0x0620 && c <= 0x064A) ||
           (c >= 0x3041 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) ||
           (c >= 0xAC00 && c <= 0xD7A3) || c == 0xAA || c == 0xBA;
}

size_t length_cp(std::string_view s)
{
    size_t n = 0;
    for (size_t i = 0; i < s.size();)
    {
        next_cp(s, i);
        ++n;
    }
    return n;
}

//-----------------------------------------------------------------------------
// Whitespace
//-----------------------------------------------------------------------------

std::string_view trim_view(std::string_view s)
{
    // Past the whitespace it starts with...
    size_t b = 0;
    while (b < s.size())
    {
        size_t j = b;
        if (!is_space(next_cp(s, j)))
            break;
        b = j;
    }
    // ...to the end of the last thing that is not.
    size_t e = b;
    for (size_t i = b; i < s.size();)
        if (!is_space(next_cp(s, i)))
            e = i;
    return s.substr(b, e - b);
}

std::string trimmed(std::string_view s)
{
    return std::string(trim_view(s));
}

std::string simplified(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    bool pending = false;
    for (size_t i = 0; i < s.size();)
    {
        const size_t   from = i;
        const uint32_t c    = next_cp(s, i);
        if (is_space(c))
        {
            pending = !out.empty();
            continue;
        }
        if (pending)
            out += ' ';
        pending = false;
        out.append(s.data() + from, i - from);
    }
    return out;
}

//-----------------------------------------------------------------------------
// Case
//-----------------------------------------------------------------------------

std::string lower(std::string_view s)
{
    return ucase::lower(std::string(s));
}

std::string upper(std::string_view s)
{
    return ucase::upper(std::string(s));
}

std::string lower_ascii(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
        if (ch >= 'A' && ch <= 'Z')
            ch = (char)(ch + ('a' - 'A'));
    return out;
}

bool equals_ci(std::string_view a, std::string_view b)
{
    // Byte for byte while both are ASCII, which is nearly always all of it.
    size_t i = 0;
    for (; i < a.size() && i < b.size(); ++i)
    {
        const unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if ((x | y) & 0x80)
            return lower(a.substr(i)) == lower(b.substr(i));
        const unsigned char lx = x >= 'A' && x <= 'Z' ? (unsigned char)(x + 32) : x;
        const unsigned char ly = y >= 'A' && y <= 'Z' ? (unsigned char)(y + 32) : y;
        if (lx != ly)
            return false;
    }
    // One ran out while the other has more: no letter folds to nothing.
    return a.size() == b.size();
}

bool starts_with_ci(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && equals_ci(s.substr(0, prefix.size()), prefix);
}

//-----------------------------------------------------------------------------
// Looking
//-----------------------------------------------------------------------------

bool starts_with(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(std::string_view s, std::string_view suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool contains(std::string_view s, std::string_view needle)
{
    return s.find(needle) != std::string_view::npos;
}

bool contains(std::string_view s, char c)
{
    return s.find(c) != std::string_view::npos;
}

//-----------------------------------------------------------------------------
// Pieces
//-----------------------------------------------------------------------------

std::vector<std::string> split(std::string_view s, char sep, bool skip_empty)
{
    std::vector<std::string> out;
    split_into(out, s, std::string_view(&sep, 1), skip_empty);
    return out;
}

std::vector<std::string> split(std::string_view s, std::string_view sep, bool skip_empty)
{
    std::vector<std::string> out;
    split_into(out, s, sep, skip_empty);
    return out;
}

std::vector<std::string_view> split_views(std::string_view s, char sep, bool skip_empty)
{
    std::vector<std::string_view> out;
    split_into(out, s, std::string_view(&sep, 1), skip_empty);
    return out;
}

std::vector<std::string> lines(std::string_view s)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start < s.size())
    {
        const size_t at   = s.find('\n', start);
        size_t       stop = at == std::string_view::npos ? s.size() : at;
        const size_t next = at == std::string_view::npos ? s.size() : at + 1;
        if (stop > start && s[stop - 1] == '\r')
            --stop;
        out.emplace_back(s.substr(start, stop - start));
        start = next;
    }
    return out;
}

std::string join(const std::vector<std::string>& parts, std::string_view sep)
{
    return join_of(parts, sep);
}

std::string join(const std::vector<std::string_view>& parts, std::string_view sep)
{
    return join_of(parts, sep);
}

std::string replaced(std::string_view s, std::string_view from, std::string_view to)
{
    if (from.empty())
        return std::string(s);
    std::string out;
    size_t      start = 0;
    for (;;)
    {
        const size_t at = s.find(from, start);
        if (at == std::string_view::npos)
            break;
        out.append(s.substr(start, at - start));
        out.append(to);
        start = at + from.size();
    }
    out.append(s.substr(start));
    return out;
}

//-----------------------------------------------------------------------------
// Numbers
//-----------------------------------------------------------------------------

bool to_int(std::string_view s, int64_t& out)
{
    if (s.empty())
        return false;
    size_t i        = 0;
    bool   negative = false;
    if (s[0] == '+' || s[0] == '-')
    {
        negative = s[0] == '-';
        i        = 1;
    }
    if (i >= s.size())
        return false;
    // Gathered below zero, where the range is one wider: INT64_MIN reads.
    int64_t v = 0;
    for (; i < s.size(); ++i)
    {
        if (s[i] < '0' || s[i] > '9')
            return false;
        const int d = s[i] - '0';
        if (v < (INT64_MIN + d) / 10)
            return false;
        v = v * 10 - d;
    }
    if (!negative && v == INT64_MIN)
        return false;
    out = negative ? v : -v;
    return true;
}

bool to_int(std::string_view s, int& out)
{
    int64_t v = 0;
    if (!to_int(s, v) || v < INT_MIN || v > INT_MAX)
        return false;
    out = (int)v;
    return true;
}

int64_t to_long(std::string_view s, bool* ok)
{
    int64_t    v    = 0;
    const bool good = to_int(trimmed_ascii(s), v);
    if (ok)
        *ok = good;
    return good ? v : 0;
}

uint64_t to_ulong(std::string_view s, bool* ok)
{
    s = trimmed_ascii(s);
    if (!s.empty() && s[0] == '+')
        s.remove_prefix(1);
    bool     good = !s.empty();
    uint64_t v    = 0;
    for (const char ch : s)
    {
        if (ch < '0' || ch > '9' || v > (UINT64_MAX - (uint64_t)(ch - '0')) / 10)
        {
            good = false;
            break;
        }
        v = v * 10 + (uint64_t)(ch - '0');
    }
    if (ok)
        *ok = good;
    return good ? v : 0;
}

unsigned to_uint(std::string_view s, bool* ok)
{
    bool           good = false;
    const uint64_t v    = to_ulong(s, &good);
    good = good && v <= 0xFFFFFFFFull;
    if (ok)
        *ok = good;
    return good ? (unsigned)v : 0;
}

int to_int(std::string_view s, bool* ok)
{
    bool          good = false;
    const int64_t v    = to_long(s, &good);
    good = good && v >= INT_MIN && v <= INT_MAX;
    if (ok)
        *ok = good;
    return good ? (int)v : 0;
}

double to_double(std::string_view s, bool* ok)
{
    s = trimmed_ascii(s);
    // A decimal number and nothing else: strtod alone would take "inf",
    // "nan" and a hexadecimal one.
    bool good = !s.empty();
    for (const char ch : s)
        good = good && ((ch >= '0' && ch <= '9') || ch == '.' || ch == '+' || ch == '-' || ch == 'e' || ch == 'E');
    double v = 0.0;
    if (good)
    {
        std::string buf(s);
        if (const char* dp = odd_decimal_point())
        {
            const size_t at = buf.find('.');
            if (at != std::string::npos)
                buf.replace(at, 1, dp);
        }
        char* end = nullptr;
        v    = strtod(buf.c_str(), &end);
        good = end == buf.c_str() + buf.size() && std::isfinite(v);
    }
    if (ok)
        *ok = good;
    return good ? v : 0.0;
}

std::string number(double v)
{
    char buf[40];
    snprintf(buf, sizeof buf, "%.6g", v);
    return printed(buf);
}

std::string number(long long v)
{
    char buf[24];
    snprintf(buf, sizeof buf, "%lld", v);
    return buf;
}

std::string number(unsigned long long v)
{
    char buf[24];
    snprintf(buf, sizeof buf, "%llu", v);
    return buf;
}

std::string fixed(double v, int decimals)
{
    if (decimals < 0)
        decimals = 0;
    char buf[64];
    const int n = snprintf(buf, sizeof buf, "%.*f", decimals, v);
    if (n < 0)
        return std::string();
    if ((size_t)n < sizeof buf)
        return printed(buf);
    std::string big((size_t)n + 1, '\0');   // a huge number, or very many decimals
    snprintf(&big[0], big.size(), "%.*f", decimals, v);
    big.resize((size_t)n);
    return printed(big.c_str());
}

//-----------------------------------------------------------------------------
// Bytes and escapes
//-----------------------------------------------------------------------------

std::string to_hex(std::string_view bytes)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (size_t i = 0; i < bytes.size(); ++i)
    {
        const unsigned char b = (unsigned char)bytes[i];
        out[2 * i]     = digits[b >> 4];
        out[2 * i + 1] = digits[b & 15];
    }
    return out;
}

bool from_hex(std::string_view hex, std::string& out)
{
    if (hex.size() % 2)
        return false;
    auto digit = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    std::string bytes;
    bytes.resize(hex.size() / 2);
    for (size_t i = 0; i < bytes.size(); ++i)
    {
        const int hi = digit(hex[2 * i]), lo = digit(hex[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        bytes[i] = (char)((hi << 4) | lo);
    }
    out = std::move(bytes);
    return true;
}

std::string html_escaped(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (const char c : s)
    {
        switch (c)
        {
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '&': out += "&amp;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

//-----------------------------------------------------------------------------
// Windows: UTF-16
//-----------------------------------------------------------------------------

#if defined(_WIN32)
std::wstring wide(std::string_view utf8_text)
{
    if (utf8_text.empty() || utf8_text.size() > (size_t)INT_MAX)
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8_text.data(), (int)utf8_text.size(), nullptr, 0);
    std::wstring out((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, utf8_text.data(), (int)utf8_text.size(), &out[0], n);
    return out;
}

std::string utf8(std::wstring_view wide_text)
{
    if (wide_text.empty() || wide_text.size() > (size_t)INT_MAX)
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide_text.data(), (int)wide_text.size(), nullptr, 0, nullptr,
                                      nullptr);
    std::string out((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, wide_text.data(), (int)wide_text.size(), &out[0], n, nullptr, nullptr);
    return out;
}
#endif

} // namespace text
} // namespace dil
