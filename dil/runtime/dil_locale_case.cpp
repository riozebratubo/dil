// toLocaleUpperCase / toLocaleLowerCase -- see dil_normalize.h. The language
// rules of SpecialCasing.txt, on top of dil_unicode.cpp's full mappings:
//
//   tr, az   i <-> İ and ı <-> I; "I" + U+0307 lowers to "i" (the dot is the i's own)
//   lt       lowering keeps the dot over i and j when another accent follows
//            (I, J, Į + a mark above, and Ì Í Ĩ always); upper-casing drops
//            U+0307 after a soft-dotted letter
//
// Its own translation unit: an app that never asks for a language's case links
// none of it.

#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_normalize.h"
#include "dil/runtime/dil_unicode.h"

namespace dil {
namespace uni {
namespace {

enum class Lang { Other, Turkic, Lithuanian };

Lang lang_of(const std::string& lang)
{
    const std::string l = lang.empty() ? std::string(i18n::current_language()) : lang;
    auto is = [&](const char* p) {
        return l.size() >= 2 && (l[0] | 0x20) == p[0] && (l[1] | 0x20) == p[1] &&
               (l.size() == 2 || l[2] == '-' || l[2] == '_');
    };
    if (is("tr") || is("az"))
        return Lang::Turkic;
    if (is("lt"))
        return Lang::Lithuanian;
    return Lang::Other;
}

std::vector<uint32_t> cps_of(const std::string& s)
{
    std::vector<uint32_t> v;
    size_t i = 0;
    while (i < s.size())
        v.push_back(decode(s, i));
    return v;
}

// Whether a combining mark of class 230 (above) follows before the next starter.
bool more_above(const std::vector<uint32_t>& v, size_t i)
{
    for (size_t j = i + 1; j < v.size(); ++j)
    {
        const uint8_t cc = combining_class(v[j]);
        if (cc == 0)
            return false;
        if (cc == 230)
            return true;
    }
    return false;
}

// Soft-dotted: i, j and the letters whose dot an accent above replaces.
bool soft_dotted(uint32_t c)
{
    switch (c)
    {
    case 0x69: case 0x6A: case 0x12F: case 0x249: case 0x268: case 0x29D: case 0x2B2: case 0x3F3:
    case 0x456: case 0x458: case 0x1D62: case 0x1D96: case 0x1DA4: case 0x1DA8: case 0x1E2D:
    case 0x1ECB: case 0x2071: case 0x2148: case 0x2149: case 0x2C7C:
        return true;
    }
    return false;
}

std::string str_of(uint32_t c)
{
    std::string s;
    encode(c, s);
    return s;
}

} // namespace

std::string lower_locale(const std::string& s, const std::string& lang)
{
    const Lang L = lang_of(lang);
    if (L == Lang::Other)
        return lower(s);
    const std::vector<uint32_t> v = cps_of(s);
    std::string out, run;   // run: untouched text, lowered whole (final sigma needs its context)
    auto flush = [&] {
        out += lower(run);
        run.clear();
    };
    for (size_t i = 0; i < v.size(); ++i)
    {
        const uint32_t c = v[i];
        if (L == Lang::Turkic)
        {
            if (c == 0x130)
            {
                flush();
                out += 'i';
                continue;
            }
            if (c == 0x49)
            {
                // "I" + combining dot above: the dot was the i's; plain I is
                // dotless. Another mark above (class 230) in between keeps
                // the dot its own (SpecialCasing's After_I).
                bool dot = false;
                for (size_t j = i + 1; j < v.size(); ++j)
                {
                    const uint8_t cc = combining_class(v[j]);
                    if (cc == 0)
                        break;
                    if (cc == 230)
                    {
                        dot = v[j] == 0x307;
                        break;
                    }
                }
                flush();
                out += dot ? std::string("i") : str_of(0x131);
                continue;
            }
            if (c == 0x307 && i > 0)
            {
                // Dropped after an I whose dot it was (lowered just above):
                // only marks that are not above (class 230) may sit between.
                size_t k = i;
                while (k > 0 && combining_class(v[k - 1]) != 0 && combining_class(v[k - 1]) != 230)
                    --k;
                if (k > 0 && v[k - 1] == 0x49)
                {
                    flush();
                    continue;
                }
            }
        }
        else   // Lithuanian
        {
            const bool above = more_above(v, i);
            if (c == 0x49 && above) { flush(); out += "i" + str_of(0x307); continue; }
            if (c == 0x4A && above) { flush(); out += "j" + str_of(0x307); continue; }
            if (c == 0x12E && above) { flush(); out += str_of(0x12F) + str_of(0x307); continue; }
            if (c == 0xCC) { flush(); out += "i" + str_of(0x307) + str_of(0x300); continue; }
            if (c == 0xCD) { flush(); out += "i" + str_of(0x307) + str_of(0x301); continue; }
            if (c == 0x128) { flush(); out += "i" + str_of(0x307) + str_of(0x303); continue; }
        }
        encode(c, run);
    }
    flush();
    return out;
}

std::string upper_locale(const std::string& s, const std::string& lang)
{
    const Lang L = lang_of(lang);
    if (L == Lang::Other)
        return upper(s);
    const std::vector<uint32_t> v = cps_of(s);
    std::string out, run;
    auto flush = [&] {
        out += upper(run);
        run.clear();
    };
    for (size_t i = 0; i < v.size(); ++i)
    {
        const uint32_t c = v[i];
        if (L == Lang::Turkic && c == 0x69)
        {
            flush();
            out += str_of(0x130);
            continue;
        }
        if (L == Lang::Lithuanian && c == 0x307)
        {
            // After a soft-dotted letter (with only other marks between), the dot goes.
            size_t k = i;
            while (k > 0 && combining_class(v[k - 1]) != 0 && combining_class(v[k - 1]) != 230)
                --k;
            if (k > 0 && soft_dotted(v[k - 1]))
                continue;
        }
        encode(c, run);
    }
    flush();
    return out;
}

} // namespace uni

std::string str_locale_upper(const std::string& s, const std::string& locale) { return uni::upper_locale(s, locale); }
std::string str_locale_lower(const std::string& s, const std::string& locale) { return uni::lower_locale(s, locale); }

} // namespace dil
