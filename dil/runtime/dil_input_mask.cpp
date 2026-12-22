// inputMask for TextInput: see InputMask in dil_text_edit.h.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_text_edit.h"

namespace dil {

namespace {

// A decimal digit of any of the scripts people type numbers in, as its value,
// or -1: what a phone keyboard sends. Each block holds ten in a row from its zero.
int digit_value(char32_t c)
{
    static const char32_t kZeros[] = {
        0x30,   0x660,  0x6F0,  0x7C0,  0x966,  0x9E6,  0xA66,  0xAE6,  0xB66,  0xBE6,  0xC66,
        0xCE6,  0xD66,  0xDE6,  0xE50,  0xED0,  0xF20,  0x1040, 0x17E0, 0x1810, 0xFF10,
    };
    for (char32_t z : kZeros)
        if (c >= z && c < z + 10)
            return (int)(c - z);
    return -1;
}

// A letter: Latin, Greek and Cyrillic by having a case (dil_case.h, the
// scripts DIL's interfaces are written in), the other cased-less letters of
// Latin (ª º ß ĸ), and the letter blocks of the scripts with no case.
// ASCII only was "João" refused by "Aaaaaaa" (review 2026-11-02h).
bool letter(char32_t c)
{
    if (c < 0x80)
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (c == 0xAA || c == 0xBA || c == 0xDF || c == 0x138 || c == 0x149 || ucase::is_letter(c))
        return true;
    struct Block { char32_t lo, hi; };
    static const Block kLetters[] = {
        { 0x0180, 0x024F },   // Latin Extended-B
        { 0x0250, 0x02AF },   // IPA
        { 0x05D0, 0x05EA }, { 0x05EF, 0x05F2 },             // Hebrew
        { 0x0620, 0x064A }, { 0x066E, 0x066F }, { 0x0671, 0x06D3 }, { 0x06D5, 0x06D5 },
        { 0x06EE, 0x06EF }, { 0x06FA, 0x06FC }, { 0x06FF, 0x06FF },   // Arabic
        { 0x0904, 0x0939 }, { 0x093D, 0x093D }, { 0x0950, 0x0950 }, { 0x0958, 0x0961 },
        { 0x0971, 0x0980 },   // Devanagari
        { 0x0985, 0x09B9 }, { 0x0A05, 0x0A39 }, { 0x0A85, 0x0AB9 }, { 0x0B05, 0x0B39 },
        { 0x0B85, 0x0BB9 }, { 0x0C05, 0x0C39 }, { 0x0C85, 0x0CB9 }, { 0x0D05, 0x0D3A },
        { 0x0E01, 0x0E30 }, { 0x0E32, 0x0E33 }, { 0x0E40, 0x0E46 },   // Thai
        { 0x0E81, 0x0EB0 },   // Lao
        { 0x10A0, 0x10FF },   // Georgian
        { 0x1100, 0x11FF },   // Hangul Jamo
        { 0x1E00, 0x1FFF },   // Latin Extended Additional, Greek Extended
        { 0x3041, 0x3096 }, { 0x309D, 0x309F },   // Hiragana
        { 0x30A1, 0x30FA }, { 0x30FC, 0x30FF },   // Katakana
        { 0x3105, 0x312F },   // Bopomofo
        { 0x3131, 0x318E },   // Hangul Compatibility Jamo
        { 0x3400, 0x4DBF }, { 0x4E00, 0x9FFF },   // CJK
        { 0xAC00, 0xD7A3 },   // Hangul syllables
        { 0xF900, 0xFAFF },   // CJK compatibility
        { 0xFF21, 0xFF3A }, { 0xFF41, 0xFF5A }, { 0xFF66, 0xFF9D },   // fullwidth, halfwidth kana
        { 0x20000, 0x2FA1F },   // CJK extensions
    };
    for (const Block& b : kLetters)
        if (c >= b.lo && c <= b.hi)
            return true;
    return false;
}

char32_t upper(char32_t c) { return (char32_t)ucase::to_upper((uint32_t)c); }
char32_t lower(char32_t c) { return (char32_t)ucase::to_lower((uint32_t)c); }

} // namespace

bool InputMask::set(const std::string& mask)
{
    slots_.clear();
    blank_  = ' ';
    source_ = mask;
    if (mask.empty())
        return false;

    std::u32string m = utf32_of(mask);
    // The first ';' ends the mask -- a backslash
    // does not escape it -- and the character after it, if any, is the blank.
    // A mask that starts with ';' is no mask.
    const size_t delimiter = m.find(U';');
    if (delimiter == 0)
    {
        // source_ stays: the same mask written again is no change
        return false;
    }
    if (delimiter != std::u32string::npos)
    {
        if (delimiter + 1 < m.size())
            blank_ = m[delimiter + 1];
        m.resize(delimiter);
    }

    int8_t casing = 0;
    for (size_t i = 0; i < m.size(); ++i)
    {
        const char32_t c = m[i];
        Slot           s;
        switch (c)
        {
        case '>': casing = 1; continue;
        case '<': casing = -1; continue;
        case '!': casing = 0; continue;
        // Reserved: no slot and no
        // separator, unless escaped (review 2026-11-05f: they were literals).
        case '[': case ']': case '{': case '}': continue;
        case '\\':
            if (i + 1 < m.size())
            {
                s.literal = m[++i];
                slots_.push_back(s);
            }
            continue;
        case 'A': case 'N': case 'X': case '9': case 'D': case 'H': case 'B':
            s.cls = (char)c;
            s.required = true;
            break;
        case 'a': case 'n': case 'x': case '0': case 'd': case 'h': case 'b': case '#':
            s.cls = (char)c;
            s.required = false;
            break;
        default:
            s.literal = c;
            break;
        }
        s.casing = casing;
        slots_.push_back(s);
    }
    return active();
}

bool InputMask::fits(char cls, char32_t c) const
{
    switch (cls)
    {
    case 'A': case 'a': return letter(c);
    case 'N': case 'n': return letter(c) || digit_value(c) >= 0;
    // Printable, and not the blank (a space is a character like any
    // other when the blank is something else).
    case 'X': case 'x': return c >= 0x20 && c != 0x7F && !(c >= 0x80 && c < 0xA0) && c != blank_;
    case '9': case '0': return digit_value(c) >= 0;
    case 'D': case 'd': return digit_value(c) > 0;
    case '#':           return digit_value(c) >= 0 || c == '+' || c == '-';
    case 'H': case 'h': return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    case 'B': case 'b': return c == '0' || c == '1';
    default:            return false;
    }
}

bool InputMask::is_separator(char32_t c) const
{
    if (c == blank_)
        return true;
    for (const Slot& s : slots_)
        if (!s.cls && s.literal == c)
            return true;
    return false;
}

bool InputMask::run(const std::u32string& raw, int raw_cursor, bool lenient, std::u32string& out,
                    int& out_cursor, std::vector<bool>* filled) const
{
    const size_t places = slots_.size();
    size_t       next   = 0;   // the first place not yet passed
    out.clear();
    out_cursor = 0;
    if (filled)
        filled->assign(places, false);

    const auto separator_at = [&](size_t i) { return slots_[i].cls == 0; };
    // Passes every place before `end`: separators are written, the rest stay empty.
    const auto pass = [&](size_t end) {
        for (; next < end; ++next)
            if (separator_at(next))
                out += slots_[next].literal;
    };
    const auto put = [&](char32_t c) {
        const Slot& s = slots_[next];
        out += s.casing > 0 ? upper(c) : s.casing < 0 ? lower(c) : c;
        if (filled)
            (*filled)[next] = true;
        ++next;
    };
    const auto take = [&](char32_t c) {
        while (next < places && separator_at(next) && slots_[next].literal != c)
            out += slots_[next++].literal;
        if (next < places && (separator_at(next) ? slots_[next].literal == c : fits(slots_[next].cls, c)))
        {
            if (separator_at(next))
                out += slots_[next++].literal;
            else
                put(c);
            return true;
        }
        const bool separator = is_separator(c);
        if (separator && next > 0 && separator_at(next - 1) && slots_[next - 1].literal == c)
            return true;   // typed again just after it
        for (size_t i = next; separator && i < places; ++i)
            if (separator_at(i) && slots_[i].literal == c)
            {
                pass(i + 1);
                return true;
            }
        for (size_t i = next; i < places; ++i)
            if (!separator_at(i) && fits(slots_[i].cls, c))
            {
                pass(i);
                put(c);
                return true;
            }
        return lenient || separator || c == blank_;
    };

    for (size_t i = 0; i < raw.size(); ++i)
    {
        if (!take(raw[i]))
            return false;
        if ((int)i < raw_cursor)
            out_cursor = (int)out.size();
    }
    return true;
}

bool InputMask::format(const std::u32string& raw, int raw_cursor, std::u32string& out, int& out_cursor) const
{
    return run(raw, raw_cursor, false, out, out_cursor, nullptr);
}

std::u32string InputMask::format_lenient(const std::u32string& raw) const
{
    std::u32string out;
    int            cursor = 0;
    run(raw, (int)raw.size(), true, out, cursor, nullptr);
    return out;
}

bool InputMask::complete(const std::u32string& text) const
{
    std::u32string    out;
    int               cursor = 0;
    std::vector<bool> filled;
    if (!run(text, (int)text.size(), false, out, cursor, &filled))
        return false;
    for (size_t i = 0; i < slots_.size(); ++i)
        if (slots_[i].cls && slots_[i].required && !filled[i])
            return false;
    return true;
}

} // namespace dil
