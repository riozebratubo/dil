// DIL - the colour arithmetic of ColorDialog (dil/controls/common/color_dialog.dil).
//
// Header only, and only the controls that pick a colour include it. Hue, saturation and
// lightness as fractions of one, the 8-bit channels as the top byte of a 16-bit
// channel, the HSV and HSL forms of one colour, and the text the input fields
// show and read.

#pragma once

#include "dil/runtime/dil_color.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace dil {
namespace colorpick {

struct Hsl
{
    float h = 0.0f;   // 0 to 1
    float s = 0.0f;   // HSL saturation
    float l = 0.0f;
    float a = 1.0f;
};

struct Hsv
{
    float h = 0.0f;
    float s = 0.0f;   // HSV saturation
    float v = 0.0f;
    float a = 1.0f;
};

struct Rgba
{
    int r = 0, g = 0, b = 0, a = 255;
};

inline float clamp01(float v)
{
    return v > 0.0f ? (v > 1.0f ? 1.0f : v) : 0.0f;   // NaN is 0: what follows casts it to an int
}

// A colour keeps a channel in 16 bits and hands out the top 8 of them.
inline int channel8(float v)
{
    return (int)std::floor(clamp01(v) * 65535.0f + 0.5f) >> 8;
}

inline Rgba to_rgba(const Hsl& c)
{
    // The HSL to RGB of the CSS colour module: f(n) = l - a * max(-1, min(k - 3, 9 - k, 1)).
    const float a = c.s * std::min(c.l, 1.0f - c.l);
    float       rgb[3];
    const float n[3] = { 0.0f, 8.0f, 4.0f };
    for (int i = 0; i < 3; ++i)
    {
        const float k = std::fmod(n[i] + c.h * 12.0f, 12.0f);
        rgb[i]        = c.l - a * std::max(-1.0f, std::min(std::min(k - 3.0f, 9.0f - k), 1.0f));
    }
    Rgba out;
    out.r = channel8(rgb[0]);
    out.g = channel8(rgb[1]);
    out.b = channel8(rgb[2]);
    out.a = (int)std::floor(clamp01(c.a) * 255.0f + 0.5f);
    return out;
}

// A colour given as channels, as hue and HSL saturation and lightness. What has
// no hue (a grey) keeps `keep_hue`, which is what a picker wants: a hue slider
// that stays where it was rather than jumping to red.
inline Hsl from_rgba(const Rgba& c, float keep_hue)
{
    const float r = (float)c.r / 255.0f, g = (float)c.g / 255.0f, b = (float)c.b / 255.0f;
    const float hi = std::max(r, std::max(g, b));
    const float lo = std::min(r, std::min(g, b));
    const float d  = hi - lo;

    Hsl out;
    out.a = (float)c.a / 255.0f;
    out.l = (hi + lo) * 0.5f;
    if (d <= 0.0f)
    {
        out.h = keep_hue;
        out.s = 0.0f;
        return out;
    }
    out.s = d / (1.0f - std::fabs(2.0f * out.l - 1.0f));
    float h;
    if (hi == r)
        h = std::fmod((g - b) / d, 6.0f);
    else if (hi == g)
        h = (b - r) / d + 2.0f;
    else
        h = (r - g) / d + 4.0f;
    h /= 6.0f;
    if (h < 0.0f)
        h += 1.0f;
    out.h = h;
    out.s = clamp01(out.s);
    return out;
}

// The two forms of one colour, as CSS Color relates them; hue and alpha are
// the same in both. Where the saturation is undefined (black, or white in HSL)
// it is 0.
inline Hsv to_hsv(const Hsl& c)
{
    const float v = c.l + c.s * std::min(c.l, 1.0f - c.l);
    const float s = v > 0.0f ? 2.0f * (1.0f - c.l / v) : 0.0f;
    return Hsv{ c.h, clamp01(s), clamp01(v), c.a };
}

inline Hsl to_hsl(const Hsv& c)
{
    const float l      = c.v * (1.0f - c.s * 0.5f);
    const float spread = std::min(l, 1.0f - l);
    const float s      = spread > 0.0f ? (c.v - l) / spread : 0.0f;
    return Hsl{ c.h, clamp01(s), clamp01(l), c.a };
}

inline std::string hex_text(const Rgba& c)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

// `#aarrggbb`, alpha first: the hex field while the alpha shows.
inline std::string hex_argb_text(const Rgba& c)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.a, c.r, c.g, c.b);
    return buf;
}

inline std::string int_text(int v)
{
    return std::to_string(v);
}

// "210" then a suffix: the degree sign is two bytes of UTF-8.
inline std::string degrees_text(float turns)
{
    return std::to_string((int)std::lround(turns * 360.0f)) + "\xC2\xB0";
}

inline std::string percent_text(float fraction)
{
    return std::to_string((int)std::lround(fraction * 100.0f)) + "%";
}

// What the hex field reads: `#rrggbb` and `#aarrggbb` (color_from_string's
// eight digits, alpha first), the short `#rgb` and `#argb`, any of them without
// the `#`, and the SVG/CSS colour names and "transparent" (dil_color.h), with
// white space round it and in any case. `has_alpha` says whether the text gave
// an alpha (four or eight digits, or "transparent"); without one `out.a` is
// 255. False for anything else: a field that is left as it was (review
// 2026-11-21: "ff0000" and "#f00" were put back without a word).
inline bool parse_hex(const std::string& text, Rgba& out, bool& has_alpha)
{
    size_t b = 0, e = text.size();
    while (b < e && (text[b] == ' ' || text[b] == '\t'))
        ++b;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '\t'))
        --e;
    const std::string s = text.substr(b, e - b);
    if (s.empty())
        return false;

    auto digit = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    const bool  hashed = s[0] == '#';
    std::string h      = hashed ? s.substr(1) : s;
    bool        all    = !h.empty();
    for (char ch : h)
        if (digit(ch) < 0)
            all = false;
    const size_t n = h.size();
    if (all && (n == 3 || n == 4 || n == 6 || n == 8))
    {
        // Short forms: each digit twice ("f0a" is "ff00aa").
        if (n == 3 || n == 4)
        {
            std::string w;
            for (char ch : h)
            {
                w += ch;
                w += ch;
            }
            h = w;
        }
        auto byte = [&](size_t i) { return digit(h[i]) * 16 + digit(h[i + 1]); };
        has_alpha = h.size() == 8;
        const size_t o = has_alpha ? 2 : 0;
        out.a = has_alpha ? byte(0) : 255;
        out.r = byte(o);
        out.g = byte(o + 2);
        out.b = byte(o + 4);
        return true;
    }
    if (hashed)
        return false;

    std::string low = s;
    for (char& ch : low)
        if (ch >= 'A' && ch <= 'Z')
            ch = (char)(ch - 'A' + 'a');
    if (low == "transparent")
    {
        out       = Rgba{ 0, 0, 0, 0 };
        has_alpha = true;
        return true;
    }
    uint32_t rgb = 0;
    if (!dil::color_by_name(low, rgb))
        return false;
    out       = Rgba{ (int)((rgb >> 16) & 0xFF), (int)((rgb >> 8) & 0xFF), (int)(rgb & 0xFF), 255 };
    has_alpha = false;
    return true;
}

// `^(\d+)%?$` and `(\d+)°?$`: digits, and one optional unit after them. The
// number is bounded to [0, max] as the fields' handlers do.
inline bool parse_number(const std::string& s, const char* unit, int max, int& out)
{
    size_t i = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        ++i;
    if (i == 0)
        return false;
    const std::string tail = s.substr(i);
    if (!tail.empty() && tail != unit)
        return false;
    long v = std::atol(s.substr(0, i).c_str());
    if (v > max)
        v = max;
    out = (int)v;
    return true;
}

} // namespace colorpick
} // namespace dil
