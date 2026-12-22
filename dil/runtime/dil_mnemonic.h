// DIL - a label's mnemonic, read from "&File"
// read it: the first `&` that is not part of a `&&` marks the character after it
// ("&Delete": D, "Save && &Quit": Q), and `&&` is a plain `&` that marks nothing.
// What IconLabel underlines while Alt is held and what a Dialog presses on Alt+D
// (or D) -- dil/controls/common.
#pragma once

#include <string>

namespace dil {
namespace mnemonic {

// The byte offset in `text` of the marking `&`, and the length of the UTF-8
// character after it; -1 when the label has no mnemonic. `&&` pairs are passed
// over (review 2026-11-20: the first `&` of one ended the search).
inline int find(const std::string& text, int* len = nullptr)
{
    for (size_t at = 0; at + 1 < text.size(); ++at)
    {
        if (text[at] != '&')
            continue;
        if (text[at + 1] == '&')
        {
            ++at;   // a plain `&`
            continue;
        }
        const unsigned char b = (unsigned char)text[at + 1];
        const int n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : 4;
        if (len)
            *len = n;
        return (int)at;
    }
    return -1;
}

// The label as it is drawn: each `&&` one `&`, and the marking `&` gone -- only
// the first, as IconLabel always showed it ("A&B&C" is "AB&C"; "Save && &Quit"
// is "Save & Quit", which the first-match replace drew as "Save & &Quit").
inline std::string shown(const std::string& text)
{
    const int   mark = find(text);
    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size(); ++at)
    {
        if ((int)at == mark)
            continue;   // the marking `&`: the character after it stays
        if (text[at] == '&' && at + 1 < text.size() && text[at + 1] == '&')
            ++at;       // `&&`: one `&`
        out += text[at];
    }
    return out;
}

// What is drawn before the marked character (as shown(): the underline's x).
inline std::string before(const std::string& text)
{
    const int at = find(text);
    return at < 0 ? std::string() : shown(text.substr(0, (size_t)at));
}

// The marked character itself, "" for none.
inline std::string letter(const std::string& text)
{
    int       n  = 0;
    const int at = find(text, &n);
    return at < 0 ? std::string() : text.substr((size_t)at + 1, (size_t)n);
}

// Whether the label is drawn right to left: its first letter is Hebrew, Arabic
// or another script written that way. The text before the mark is then to the
// right of the marked character, and the underline is measured from that end
// (review 2026-12-22).
inline bool rtl(const std::string& text)
{
    for (size_t at = 0; at < text.size();)
    {
        const unsigned char b = (unsigned char)text[at];
        const int n  = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : 4;
        unsigned  cp = n == 1 ? b : n == 2 ? b & 0x1Fu : n == 3 ? b & 0x0Fu : b & 0x07u;
        for (int k = 1; k < n && at + (size_t)k < text.size(); ++k)
            cp = (cp << 6) | ((unsigned char)text[at + (size_t)k] & 0x3Fu);
        at += (size_t)n;
        // The Arabic blocks' digits and marks say no direction of their own.
        if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9) || (cp >= 0x064B && cp <= 0x065F) ||
            (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x060C)
            continue;
        if ((cp >= 0x0590 && cp <= 0x08FF) || cp == 0x200F || (cp >= 0xFB1D && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFE) || (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF))
            return true;
        // A letter of any other script; signs and punctuation (Latin-1's, the
        // general blocks', the pictures) are passed over.
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= 0xC0 && cp < 0x2000) || cp == 0x200E ||
            (cp >= 0x3005 && cp < 0xFB1D) || (cp >= 0x20000 && cp < 0xE0000))
            return false;
    }
    return false;
}

// The key code (an ASCII letter's upper case, a digit) a press must have
// to be the mnemonic; 0 for none or a character past ASCII.
inline int key(const std::string& text)
{
    const std::string l = letter(text);
    if (l.size() != 1)
        return 0;
    char ch = l[0];
    if (ch >= 'a' && ch <= 'z')
        ch = (char)(ch - 'a' + 'A');
    return (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ? (int)ch : 0;
}

} // namespace mnemonic
} // namespace dil
