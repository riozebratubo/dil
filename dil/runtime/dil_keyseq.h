// DIL - key sequences from their text: "Ctrl+S",
// "Ctrl+Shift+N", "F5", "Alt+Left", "Ctrl++", and up to four presses joined by
// ", " ("Ctrl+K, Ctrl+C"). One reading for both sides: dilc reads a Shortcut's
// literal `sequence` with it, and a Shortcut whose `sequence` is bound reads
// its text with it while running (Shortcut::set_sequence_text).
#pragma once

#include "dil/runtime/dil_keycodes.h"

#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace keys {

namespace seq_detail {

inline std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && s[a] == ' ')
        ++a;
    while (b > a && s[b - 1] == ' ')
        --b;
    return s.substr(a, b - a);
}

inline std::string lowered(std::string s)
{
    for (char& ch : s)
        ch = (char)tolower((unsigned char)ch);
    return s;
}

} // namespace seq_detail

// A key's name in any case: a single printable character, F1 to F35, or one
// of the named keys. 0 when it is none of them.
inline int code_of_name(const std::string& name)
{
    if (name.size() == 1)
    {
        const unsigned char ch = (unsigned char)name[0];
        return (ch > 0x20 && ch < 0x7f) ? toupper(ch) : 0;
    }
    const std::string n = seq_detail::lowered(name);
    if (n.size() >= 2 && n.size() <= 3 && n[0] == 'f' && isdigit((unsigned char)n[1]) &&
        (n.size() == 2 || isdigit((unsigned char)n[2])))
    {
        const int f = atoi(n.c_str() + 1);
        return (f >= 1 && f <= 35) ? Key_F1 + f - 1 : 0;
    }
    static const struct { const char* name; int code; } kNames[] = {
        { "esc", Key_Escape },     { "escape", Key_Escape },
        { "tab", Key_Tab },        { "backtab", Key_Backtab },
        { "backspace", Key_Backspace },
        { "return", Key_Return },  { "enter", Key_Enter },
        { "ins", Key_Insert },     { "insert", Key_Insert },
        { "del", Key_Delete },     { "delete", Key_Delete },
        { "pause", Key_Pause },    { "print", Key_Print },
        { "home", Key_Home },      { "end", Key_End },
        { "left", Key_Left },      { "up", Key_Up },
        { "right", Key_Right },    { "down", Key_Down },
        { "pgup", Key_PageUp },    { "pageup", Key_PageUp },
        { "pgdown", Key_PageDown }, { "pagedown", Key_PageDown },
        { "space", Key_Space },    { "menu", Key_Menu },
        { "back", Key_Back },      { "forward", Key_Forward },
    };
    for (const auto& k : kNames)
        if (n == k.name)
            return k.code;
    return 0;
}

// One combination: modifiers and a key joined by '+' ("Ctrl+Shift+S", "Ctrl++").
// False when it is not one.
inline bool combo_of(const std::string& text, int& key, int& mods)
{
    const std::string s = seq_detail::trimmed(text);
    key  = 0;
    mods = 0;
    if (s.empty())
        return false;

    std::string key_part, prefix;
    if (s == "+")
        key_part = "+";
    else if (s.size() >= 2 && s.compare(s.size() - 2, 2, "++") == 0)
    {
        key_part = "+";
        prefix   = s.substr(0, s.size() - 1);
    }
    else
    {
        const size_t last = s.rfind('+');
        key_part = last == std::string::npos ? s : s.substr(last + 1);
        prefix   = last == std::string::npos ? std::string() : s.substr(0, last + 1);
    }

    for (size_t at = 0; at < prefix.size();)
    {
        const size_t      plus = prefix.find('+', at);
        const std::string m    = seq_detail::lowered(seq_detail::trimmed(prefix.substr(at, plus - at)));
        if (m == "ctrl" || m == "control") mods |= ControlModifier;
        else if (m == "shift")             mods |= ShiftModifier;
        else if (m == "alt")               mods |= AltModifier;
        else if (m == "meta")              mods |= MetaModifier;
        else                               return false;
        at = plus + 1;
    }
    key = code_of_name(seq_detail::trimmed(key_part));
    return key != 0;
}

// A whole sequence: its presses, in order (key, modifiers). False -- and
// nothing in `presses` -- when a press is not a combination or there are
// more than four.
inline bool sequence_of(const std::string& text, std::vector<std::pair<int, int>>& presses)
{
    presses.clear();
    for (size_t at = 0; at <= text.size();)
    {
        size_t next = text.find(", ", at);
        if (next == std::string::npos)
            next = text.size();
        int key = 0, mods = 0;
        if (!combo_of(text.substr(at, next - at), key, mods))
        {
            presses.clear();
            return false;
        }
        presses.emplace_back(key, mods);
        at = next + 2;
    }
    if (presses.size() > 4)
    {
        presses.clear();
        return false;
    }
    return !presses.empty();
}

} // namespace keys
} // namespace dil
