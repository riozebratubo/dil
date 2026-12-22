// Upper and lower case for the scripts an interface is written in.
//
// A header of inline functions, so that the two things that need it -- a Text
// whose font.capitalization asks for another case, and the string functions
// toUpperCase() and toLowerCase() -- share one table without either linking the
// other's translation unit.
//
// It is Unicode's simple case mapping (one code point to one) for Latin with its
// extensions (Latin-1, Extended-A, Romanian, Vietnamese), Greek and Cyrillic,
// which covers every language an app and DIL translations are made for,
// plus the one mapping that is not one to one and that a German UI needs: the
// sharp s, which upper-cases to "SS". A script outside these is left as it is.

#pragma once

#include <cstdint>
#include <string>

namespace dil {
namespace ucase {

inline uint32_t to_lower(uint32_t c)
{
    if (c < 0x80)
        return (c >= 'A' && c <= 'Z') ? c + 32 : c;
    if (c < 0x100)
        return (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c;

    if (c < 0x180)
    {
        if (c == 0x130)
            return 'i';
        if (c == 0x178)
            return 0xFF;
        if (c == 0x131 || c == 0x138 || c == 0x149 || c == 0x17F)
            return c;
        if ((c <= 0x137) || (c >= 0x14A && c <= 0x177))
            return (c & 1) ? c : c + 1;                       // even is the capital
        return (c & 1) ? c + 1 : c;                           // 0139-0148, 0179-017E: odd is
    }

    if (c >= 0x218 && c <= 0x21B)
        return (c & 1) ? c : c + 1;
    if (c >= 0x1E00 && c <= 0x1EFF)
    {
        if (c == 0x1E9E)
            return 0xDF;
        if (c <= 0x1E95 || c >= 0x1EA0)
            return (c & 1) ? c : c + 1;
        return c;
    }

    if (c >= 0x386 && c <= 0x3AB)
    {
        if (c == 0x386) return 0x3AC;
        if (c >= 0x388 && c <= 0x38A) return c + 37;
        if (c == 0x38C) return 0x3CC;
        if (c == 0x38E || c == 0x38F) return c + 63;
        if (c >= 0x391 && c != 0x3A2) return c + 32;
        return c;
    }

    if (c >= 0x400 && c <= 0x52F)
    {
        if (c <= 0x40F) return c + 80;
        if (c <= 0x42F) return c + 32;
        if ((c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0))
            return (c & 1) ? c : c + 1;
        if (c == 0x4C0) return 0x4CF;
        if (c >= 0x4C1 && c <= 0x4CE)
            return (c & 1) ? c + 1 : c;
        return c;
    }
    return c;
}

inline uint32_t to_upper(uint32_t c)
{
    if (c < 0x80)
        return (c >= 'a' && c <= 'z') ? c - 32 : c;
    if (c < 0x100)
    {
        if (c == 0xB5) return 0x39C;
        if (c == 0xFF) return 0x178;
        return (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c;
    }

    if (c < 0x180)
    {
        if (c == 0x131) return 'I';
        if (c == 0x17F) return 'S';
        if (c == 0x130 || c == 0x138 || c == 0x149 || c == 0x178)
            return c;
        if ((c <= 0x137) || (c >= 0x14A && c <= 0x177))
            return (c & 1) ? c - 1 : c;
        return (c & 1) ? c : c - 1;                           // 0139-0148, 0179-017E
    }

    if (c >= 0x218 && c <= 0x21B)
        return (c & 1) ? c - 1 : c;
    if (c >= 0x1E00 && c <= 0x1EFF)
    {
        if (c <= 0x1E95 || c >= 0x1EA0)
            return (c & 1) ? c - 1 : c;
        return c;
    }

    if (c >= 0x3AC && c <= 0x3CE)
    {
        if (c == 0x3AC) return 0x386;
        if (c >= 0x3AD && c <= 0x3AF) return c - 37;
        if (c == 0x3C2) return 0x3A3;                         // final sigma
        if (c >= 0x3B1 && c <= 0x3CB) return c - 32;
        if (c == 0x3CC) return 0x38C;
        if (c == 0x3CD || c == 0x3CE) return c - 63;
        return c;
    }

    if (c >= 0x430 && c <= 0x52F)
    {
        if (c <= 0x44F) return c - 32;
        if (c <= 0x45F) return c - 80;
        if ((c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0))
            return (c & 1) ? c - 1 : c;
        if (c == 0x4CF) return 0x4C0;
        if (c >= 0x4C1 && c <= 0x4CE)
            return (c & 1) ? c : c - 1;
        return c;
    }
    return c;
}

// A code point that has a case, which is what makes it part of a word here.
inline bool is_letter(uint32_t c)
{
    if (c < 0x80)
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    return c == 0xDF || to_upper(c) != c || to_lower(c) != c;
}

// One code point out of UTF-8 at `i`, which moves past it. A byte that is not
// the start of a valid sequence comes back as itself, with `ok` false, so a
// string that is not UTF-8 goes through unchanged.
inline uint32_t next(const std::string& s, size_t& i, bool& ok)
{
    const unsigned char b = (unsigned char)s[i];
    ok = true;
    if (b < 0x80)
    {
        ++i;
        return b;
    }
    int n = 0;
    uint32_t c = 0;
    if ((b & 0xE0) == 0xC0)      { n = 1; c = b & 0x1F; }
    else if ((b & 0xF0) == 0xE0) { n = 2; c = b & 0x0F; }
    else if ((b & 0xF8) == 0xF0) { n = 3; c = b & 0x07; }
    if (n == 0 || i + (size_t)n >= s.size())
    {
        ok = false;
        ++i;
        return b;
    }
    for (int k = 1; k <= n; ++k)
    {
        const unsigned char t = (unsigned char)s[i + (size_t)k];
        if ((t & 0xC0) != 0x80)
        {
            ok = false;
            ++i;
            return b;
        }
        c = (c << 6) | (t & 0x3F);
    }
    i += (size_t)n + 1;
    return c;
}

inline void put(std::string& out, uint32_t c)
{
    if (c < 0x80)
        out += (char)c;
    else if (c < 0x800)
    {
        out += (char)(0xC0 | (c >> 6));
        out += (char)(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        out += (char)(0xE0 | (c >> 12));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
    else
    {
        out += (char)(0xF0 | (c >> 18));
        out += (char)(0x80 | ((c >> 12) & 0x3F));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
}

inline std::string upper(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
    {
        const size_t from = i;
        bool         ok;
        const uint32_t c = next(s, i, ok);
        if (!ok)
            out.append(s, from, i - from);
        else if (c == 0xDF)
            out += "SS";
        else
            put(out, to_upper(c));
    }
    return out;
}

inline std::string lower(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
    {
        const size_t from = i;
        bool         ok;
        const uint32_t c = next(s, i, ok);
        if (!ok)
            out.append(s, from, i - from);
        else
            put(out, to_lower(c));
    }
    return out;
}

// The first letter of each word in capitals, the rest as written: a word starts
// after anything that is not a letter, a digit or an apostrophe.
inline std::string capitalize(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    bool in_word = false;
    for (size_t i = 0; i < s.size();)
    {
        const size_t from = i;
        bool         ok;
        const uint32_t c = next(s, i, ok);
        if (!ok)
        {
            out.append(s, from, i - from);
            in_word = true;
            continue;
        }
        if (!in_word && is_letter(c))
        {
            if (c == 0xDF)
                out += "Ss";
            else
                put(out, to_upper(c));
        }
        else
            put(out, c);
        in_word = is_letter(c) || (c >= '0' && c <= '9') || c == '\'';
    }
    return out;
}

} // namespace ucase
} // namespace dil
