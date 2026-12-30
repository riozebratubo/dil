// DIL - what a keyboard types, for a board with no window system to ask.
//
// A desktop asks its window system what a key means. A board that reads
// /dev/input gets the key's number and nothing else, so the layout is here:
// eight national ones built in (us, gb, de, fr, es, it, pt, br -- the tables
// are tools/embedded/gen_keymap.py's), and any other from a file.
//
//   const Keymap* map = keymap_named("de");      // or keymap_load(path, mine)
//   KeyTyper typer{ map };
//   char text[8];
//   typer.type(code, shift, altgr, text);        // on a key going down
//
// Three levels a key -- plain, Shift, AltGr -- Caps Lock for letters, and dead
// keys: an accent typed first and the letter after it come out as the one
// character; the accent alone, by a space after it or by typing it twice.
//
// A layout file is lines of
//
//     <key> <plain> <shift> <altgr>
//
// where <key> is the key's evdev number (16 is the Q of a US board) and each
// of the others one character, U+<hex>, `dead:U+<hex>` for a dead key by its
// combining mark, or `-` for nothing. It starts from the US layout: only the
// keys that differ need a line. A line that starts with `#` is a comment.
//
// Nothing here is Linux's: it is a header so that any board can use it.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace dil {
namespace embedded {

struct Keymap
{
    const char* name;
    char32_t    plain[49], shift[49], altgr[49];   // 0: nothing; a combining mark: a dead key
};

#include "dil/embedded/dil_keymap_tables.inc"

// Which of a layout's 49 places an evdev key is; -1 for one that types nothing.
inline int keymap_slot(int code)
{
    for (int i = 0; i < kKeySlots; ++i)
        if (kKeySlotCode[i] == code)
            return i;
    return -1;
}

// A layout by name; null when there is none of that name.
inline const Keymap* keymap_named(const char* name)
{
    if (name)
        for (const Keymap& k : kKeymaps)
            if (!strcmp(k.name, name))
                return &k;
    return nullptr;
}

// The layout for a locale as LANG has it ("pt_BR.UTF-8"); null when none fits.
inline const Keymap* keymap_for_locale(const char* lang)
{
    if (!lang || strlen(lang) < 2)
        return nullptr;
    if (!strncmp(lang, "pt_BR", 5))
        return keymap_named("br");
    if (!strncmp(lang, "en_GB", 5) || !strncmp(lang, "en_IE", 5))
        return keymap_named("gb");
    char two[3] = { lang[0], lang[1], 0 };
    if (!strcmp(two, "en"))
        return keymap_named("us");
    return keymap_named(two);   // de, fr, es, it, pt
}

namespace keymap_detail {

inline int utf8_put(char32_t c, char* out)
{
    if (c < 0x80)
    {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800)
    {
        out[0] = (char)(0xC0 | (c >> 6));
        out[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    if (c < 0x10000)
    {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18));
    out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

// One token of a layout file.
inline bool token(const char* t, char32_t& out)
{
    if (!strcmp(t, "-"))
    {
        out = 0;
        return true;
    }
    if (!strncmp(t, "dead:", 5))
        t += 5;
    if ((t[0] == 'U' || t[0] == 'u') && t[1] == '+')
    {
        char*               end = nullptr;
        const unsigned long v   = strtoul(t + 2, &end, 16);
        if (end == t + 2 || *end || v > 0x10FFFF)
            return false;
        out = (char32_t)v;
        return true;
    }
    // one character of UTF-8
    const unsigned char c0 = (unsigned char)t[0];
    const int           n  = c0 < 0x80 ? 1 : (c0 >> 5) == 6 ? 2 : (c0 >> 4) == 14 ? 3 : (c0 >> 3) == 30 ? 4 : 0;
    if (!n || (int)strlen(t) != n)
        return false;
    char32_t v = n == 1 ? c0 : (char32_t)(c0 & (0xFF >> (n + 1)));
    for (int i = 1; i < n; ++i)
        v = (v << 6) | ((unsigned char)t[i] & 0x3F);
    out = v;
    return true;
}

inline bool is_dead(char32_t c) { return c >= 0x300 && c < 0x370; }

inline char32_t spacing(char32_t dead)
{
    for (const auto& s : kKeySpacing)
        if (s[0] == dead)
            return s[1];
    return 0;
}

inline char32_t compose(char32_t dead, char32_t base)
{
    for (const auto& c : kKeyCompose)
        if (c[0] == dead && c[1] == base)
            return c[2];
    return 0;
}

} // namespace keymap_detail

// A layout from a file (the format is at the top). False, with `why` filled,
// when the file cannot be read or a line of it makes no sense.
inline bool keymap_load(const char* path, Keymap& out, char* why = nullptr, size_t why_size = 0)
{
    out      = *keymap_named("us");
    out.name = "file";
    FILE* f  = fopen(path, "rb");
    if (!f)
    {
        if (why)
            snprintf(why, why_size, "%s cannot be opened", path);
        return false;
    }
    char line[256];
    int  number = 0;
    bool ok     = true;
    while (ok && fgets(line, sizeof line, f))
    {
        ++number;
        char* tok[5] = {};
        int   n      = 0;
        for (char* p = strtok(line, " \t\r\n"); p && n < 5; p = strtok(nullptr, " \t\r\n"))
        {
            if (n == 0 && p[0] == '#')
                break;   // a comment: the whole line
            tok[n++] = p;
        }
        if (n == 0)
            continue;
        const int slot = keymap_slot(atoi(tok[0]));
        char32_t  v[3] = {};
        ok = slot >= 0 && n >= 2 && n <= 4;
        for (int i = 1; ok && i < n; ++i)
            ok = keymap_detail::token(tok[i], v[i - 1]);
        if (!ok)
        {
            if (why)
                snprintf(why, why_size, "%s, line %d: <key> <plain> [<shift> [<altgr>]], a key that types", path,
                         number);
            break;
        }
        out.plain[slot] = v[0];
        out.shift[slot] = n >= 3 ? v[1] : 0;
        out.altgr[slot] = n >= 4 ? v[2] : 0;
    }
    fclose(f);
    return ok;
}

// Whether a layout has an AltGr level at all: where it has none, the right
// Alt key is an Alt.
inline bool keymap_has_altgr(const Keymap& m)
{
    for (char32_t c : m.altgr)
        if (c)
            return true;
    return false;
}

// Keys into text, one board's worth of state: the dead key waiting for its
// letter, and Caps Lock.
struct KeyTyper
{
    const Keymap* map  = nullptr;
    char32_t      dead = 0;
    bool          caps = false;

    // The character a key has at a level, with no dead key or Caps Lock
    // applied: what names the key for a shortcut. 0 for a key that types
    // nothing there.
    char32_t at(int code, bool shift, bool altgr) const
    {
        if (code == 57)
            return U' ';
        const int slot = keymap_slot(code);
        if (slot < 0 || !map)
            return 0;
        return altgr ? map->altgr[slot] : shift ? map->shift[slot] : map->plain[slot];
    }

    // A key going down (or repeating): what it types, as UTF-8 in `out`
    // (seven bytes at most, and a NUL). The length; 0 for nothing -- a key
    // that types nothing, or a dead key now waiting.
    int type(int code, bool shift, bool altgr, char out[8])
    {
        using namespace keymap_detail;
        out[0] = 0;
        // Caps Lock swaps the two levels of a key whose Shift is its capital
        // (a letter, in every layout here), and of no other.
        if (caps && !altgr)
        {
            const char32_t lo = at(code, false, false), up = at(code, true, false);
            const bool     letter = lo && up && lo != up && compose_case(lo) == up;
            if (letter)
                shift = !shift;
        }
        const char32_t c = at(code, shift, altgr);
        if (!c)
            return 0;
        int n = 0;
        if (is_dead(c))
        {
            if (dead != c)
            {
                dead = c;
                return 0;
            }
            dead = 0;   // twice: the accent itself
            n    = utf8_put(spacing(c), out);
        }
        else if (dead)
        {
            const char32_t joined = compose(dead, c);
            const char32_t alone  = spacing(dead);
            dead = 0;
            if (joined)
                n = utf8_put(joined, out);
            else
            {
                if (alone)
                    n = utf8_put(alone, out);
                if (c != U' ')
                    n += utf8_put(c, out + n);
            }
        }
        else
            n = utf8_put(c, out);
        out[n] = 0;
        return n;
    }

  private:
    // The capital of a small letter, for the Latin letters a keyboard has:
    // ASCII, Latin-1 (but the two that are not pairs), and ASCII's is enough
    // to tell the rest by their distance.
    static char32_t compose_case(char32_t c)
    {
        if (c >= U'a' && c <= U'z')
            return c - 32;
        if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
            return c - 32;
        return 0;
    }
};

} // namespace embedded
} // namespace dil
