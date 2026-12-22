// DIL - the cascade and computed values. See dil_style.h.
#include "dil/doc/dil_style.h"

#include "dil/doc/dil_style_select.h"

#include <math.h>

#include <algorithm>

namespace dil {
namespace doc {
namespace css {

namespace {

// --- the default style sheet ------------------------------------------------

// HTML's rendering rules, with the margins and sizes DIL's pages have always had.
const char* const kDefaultSheet = R"css(
html, body, div, p, h1, h2, h3, h4, h5, h6, ul, ol, dl, dt, dd, blockquote, pre, address, center, hr, form,
fieldset, legend, section, article, nav, header, footer, aside, main, figure, figcaption, details, summary,
menu, dir, search, hgroup, xmp, plaintext, listing { display: block }
li { display: list-item }
menu li, dir li { display: block }
head, style, script, title, meta, link, base, basefont, template, area, datalist, noembed, noframes, param,
rp, source, track, dialog:not([open]), input[type=hidden i], [hidden] { display: none }

table { display: table; border-spacing: 2px; border-color: gray; text-indent: 0 }
caption { display: table-caption }
colgroup { display: table-column-group }
col { display: table-column }
thead, tbody, tfoot { display: table-row-group; vertical-align: middle }
tr { display: table-row; vertical-align: inherit }
td, th { display: table-cell; padding: 1px; vertical-align: inherit }
thead, tbody, tfoot, tr, td, th { border-color: inherit }
th { font-weight: bold; text-align: center }

p { margin: 12px 0 }
h1 { margin: 18px 0 12px; font-size: 2em; font-weight: bold }
h2 { margin: 16px 0 12px; font-size: 1.5em; font-weight: bold }
h3 { margin: 14px 0 12px; font-size: 1.1667em; font-weight: bold }
h4 { margin: 12px 0; font-weight: bold }
h5 { margin: 12px 0 4px; font-size: 0.8334em; font-weight: bold }
blockquote { margin: 12px 40px }
dd { margin-left: 30px }
ul, ol { margin: 12px 0; padding-left: 40px }
ul ul, ul ol, ol ul, ol ol { margin: 0 }
ol { list-style-type: decimal }
ul { list-style-type: disc }
ul ul, ol ul { list-style-type: circle }
ul ul ul, ul ol ul, ol ul ul, ol ol ul { list-style-type: square }
pre, listing, xmp, plaintext { white-space: pre; font-family: monospace }
pre { margin: 12px 0 }

address, cite, dfn, var, i, em { font-style: italic }
b, strong { font-weight: bolder }
center { text-align: center }
u, ins { text-decoration: underline }
s, strike, del { text-decoration: line-through }
sub { vertical-align: sub; font-size: smaller }
sup { vertical-align: super; font-size: smaller }
small { font-size: smaller }
big { font-size: larger }
code, tt, kbd, samp { font-family: monospace }
nobr { white-space: nowrap }
a[href] { color: -dil-link; text-decoration: underline }
hr { margin: 0.5em auto; border-style: solid; border-width: 1px 0 0; color: gray }
)css";

// --- properties -------------------------------------------------------------

enum class Prop : uint8_t
{
    Color, FontSize, Font, FontFamily, FontWeight, FontStyle, FontVariant,
    TextDecoration, TextAlign, TextIndent, TextTransform, WhiteSpaceProp, LetterSpacing, WordSpacing,
    Visibility, ListStyle, ListStyleType, DisplayProp, VerticalAlign, BackgroundColor, Background,
    Margin, MarginSide, Padding, PaddingSide, Width, Height,
    Border, BorderSide, BorderWidth, BorderStyleProp, BorderColor, BorderSideWidth, BorderSideStyle,
    BorderSideColor, BorderSpacing, BreakBefore, BreakAfter, BreakInside,
    MaxWidth, Orphans, Widows, BorderCollapse,
};

struct Decl
{
    Prop    prop;
    uint8_t side = 0;
    bool    important = false;
    Values  value;
};

bool prop_of(const std::string& name, Prop& prop, uint8_t& side)
{
    struct Entry { const char* name; Prop prop; };
    static const Entry table[] = {
        { "color", Prop::Color }, { "font-size", Prop::FontSize }, { "font", Prop::Font },
        { "font-family", Prop::FontFamily }, { "font-weight", Prop::FontWeight },
        { "font-style", Prop::FontStyle }, { "font-variant", Prop::FontVariant },
        { "font-variant-caps", Prop::FontVariant },
        { "text-decoration", Prop::TextDecoration }, { "text-decoration-line", Prop::TextDecoration },
        { "text-align", Prop::TextAlign }, { "text-indent", Prop::TextIndent },
        { "text-transform", Prop::TextTransform }, { "white-space", Prop::WhiteSpaceProp },
        { "letter-spacing", Prop::LetterSpacing }, { "word-spacing", Prop::WordSpacing },
        { "visibility", Prop::Visibility }, { "list-style", Prop::ListStyle },
        { "list-style-type", Prop::ListStyleType }, { "display", Prop::DisplayProp },
        { "vertical-align", Prop::VerticalAlign }, { "background-color", Prop::BackgroundColor },
        { "background", Prop::Background }, { "margin", Prop::Margin }, { "padding", Prop::Padding },
        { "width", Prop::Width }, { "height", Prop::Height }, { "border", Prop::Border },
        { "border-width", Prop::BorderWidth }, { "border-style", Prop::BorderStyleProp },
        { "border-color", Prop::BorderColor }, { "border-spacing", Prop::BorderSpacing },
        { "page-break-before", Prop::BreakBefore }, { "break-before", Prop::BreakBefore },
        { "page-break-after", Prop::BreakAfter }, { "break-after", Prop::BreakAfter },
        { "page-break-inside", Prop::BreakInside }, { "break-inside", Prop::BreakInside },
        { "max-width", Prop::MaxWidth }, { "orphans", Prop::Orphans }, { "widows", Prop::Widows },
        { "border-collapse", Prop::BorderCollapse },
    };
    side = 0;
    for (const Entry& e : table)
        if (name == e.name)
        {
            prop = e.prop;
            return true;
        }

    // margin-left, padding-top, border-right, border-bottom-color, ...
    static const char* const sides[4] = { "top", "right", "bottom", "left" };
    const size_t dash = name.find('-');
    if (dash == std::string::npos)
        return false;
    const std::string head = name.substr(0, dash);
    std::string rest = name.substr(dash + 1);
    const size_t dash2 = rest.find('-');
    const std::string tail = dash2 == std::string::npos ? std::string() : rest.substr(dash2 + 1);
    rest = rest.substr(0, dash2);
    for (int i = 0; i < 4; ++i)
    {
        if (rest != sides[i])
            continue;
        side = (uint8_t)i;
        if (head == "margin" && tail.empty())
            prop = Prop::MarginSide;
        else if (head == "padding" && tail.empty())
            prop = Prop::PaddingSide;
        else if (head == "border" && tail.empty())
            prop = Prop::BorderSide;
        else if (head == "border" && tail == "width")
            prop = Prop::BorderSideWidth;
        else if (head == "border" && tail == "style")
            prop = Prop::BorderSideStyle;
        else if (head == "border" && tail == "color")
            prop = Prop::BorderSideColor;
        else
            return false;
        return true;
    }
    return false;
}

std::vector<Decl> compile(std::vector<Declaration> in)
{
    std::vector<Decl> out;
    for (Declaration& d : in)
    {
        Decl c;
        if (!prop_of(d.name, c.prop, c.side) || d.value.empty())
            continue;
        c.important = d.important;
        c.value = std::move(d.value);
        out.push_back(std::move(c));
    }
    return out;
}

// --- colours ----------------------------------------------------------------

uint32_t pack(int r, int g, int b, int a)
{
    return (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r;
}

struct Named { const char* name; uint32_t rgb; };

const Named kNamed[] = {
    { "aliceblue", 0xF0F8FF }, { "antiquewhite", 0xFAEBD7 }, { "aqua", 0x00FFFF }, { "aquamarine", 0x7FFFD4 },
    { "azure", 0xF0FFFF }, { "beige", 0xF5F5DC }, { "bisque", 0xFFE4C4 }, { "black", 0x000000 },
    { "blanchedalmond", 0xFFEBCD }, { "blue", 0x0000FF }, { "blueviolet", 0x8A2BE2 }, { "brown", 0xA52A2A },
    { "burlywood", 0xDEB887 }, { "cadetblue", 0x5F9EA0 }, { "chartreuse", 0x7FFF00 }, { "chocolate", 0xD2691E },
    { "coral", 0xFF7F50 }, { "cornflowerblue", 0x6495ED }, { "cornsilk", 0xFFF8DC }, { "crimson", 0xDC143C },
    { "cyan", 0x00FFFF }, { "darkblue", 0x00008B }, { "darkcyan", 0x008B8B }, { "darkgoldenrod", 0xB8860B },
    { "darkgray", 0xA9A9A9 }, { "darkgreen", 0x006400 }, { "darkgrey", 0xA9A9A9 }, { "darkkhaki", 0xBDB76B },
    { "darkmagenta", 0x8B008B }, { "darkolivegreen", 0x556B2F }, { "darkorange", 0xFF8C00 },
    { "darkorchid", 0x9932CC }, { "darkred", 0x8B0000 }, { "darksalmon", 0xE9967A }, { "darkseagreen", 0x8FBC8F },
    { "darkslateblue", 0x483D8B }, { "darkslategray", 0x2F4F4F }, { "darkslategrey", 0x2F4F4F },
    { "darkturquoise", 0x00CED1 }, { "darkviolet", 0x9400D3 }, { "deeppink", 0xFF1493 },
    { "deepskyblue", 0x00BFFF }, { "dimgray", 0x696969 }, { "dimgrey", 0x696969 }, { "dodgerblue", 0x1E90FF },
    { "firebrick", 0xB22222 }, { "floralwhite", 0xFFFAF0 }, { "forestgreen", 0x228B22 }, { "fuchsia", 0xFF00FF },
    { "gainsboro", 0xDCDCDC }, { "ghostwhite", 0xF8F8FF }, { "gold", 0xFFD700 }, { "goldenrod", 0xDAA520 },
    { "gray", 0x808080 }, { "green", 0x008000 }, { "greenyellow", 0xADFF2F }, { "grey", 0x808080 },
    { "honeydew", 0xF0FFF0 }, { "hotpink", 0xFF69B4 }, { "indianred", 0xCD5C5C }, { "indigo", 0x4B0082 },
    { "ivory", 0xFFFFF0 }, { "khaki", 0xF0E68C }, { "lavender", 0xE6E6FA }, { "lavenderblush", 0xFFF0F5 },
    { "lawngreen", 0x7CFC00 }, { "lemonchiffon", 0xFFFACD }, { "lightblue", 0xADD8E6 },
    { "lightcoral", 0xF08080 }, { "lightcyan", 0xE0FFFF }, { "lightgoldenrodyellow", 0xFAFAD2 },
    { "lightgray", 0xD3D3D3 }, { "lightgreen", 0x90EE90 }, { "lightgrey", 0xD3D3D3 }, { "lightpink", 0xFFB6C1 },
    { "lightsalmon", 0xFFA07A }, { "lightseagreen", 0x20B2AA }, { "lightskyblue", 0x87CEFA },
    { "lightslategray", 0x778899 }, { "lightslategrey", 0x778899 }, { "lightsteelblue", 0xB0C4DE },
    { "lightyellow", 0xFFFFE0 }, { "lime", 0x00FF00 }, { "limegreen", 0x32CD32 }, { "linen", 0xFAF0E6 },
    { "magenta", 0xFF00FF }, { "maroon", 0x800000 }, { "mediumaquamarine", 0x66CDAA },
    { "mediumblue", 0x0000CD }, { "mediumorchid", 0xBA55D3 }, { "mediumpurple", 0x9370DB },
    { "mediumseagreen", 0x3CB371 }, { "mediumslateblue", 0x7B68EE }, { "mediumspringgreen", 0x00FA9A },
    { "mediumturquoise", 0x48D1CC }, { "mediumvioletred", 0xC71585 }, { "midnightblue", 0x191970 },
    { "mintcream", 0xF5FFFA }, { "mistyrose", 0xFFE4E1 }, { "moccasin", 0xFFE4B5 }, { "navajowhite", 0xFFDEAD },
    { "navy", 0x000080 }, { "oldlace", 0xFDF5E6 }, { "olive", 0x808000 }, { "olivedrab", 0x6B8E23 },
    { "orange", 0xFFA500 }, { "orangered", 0xFF4500 }, { "orchid", 0xDA70D6 }, { "palegoldenrod", 0xEEE8AA },
    { "palegreen", 0x98FB98 }, { "paleturquoise", 0xAFEEEE }, { "palevioletred", 0xDB7093 },
    { "papayawhip", 0xFFEFD5 }, { "peachpuff", 0xFFDAB9 }, { "peru", 0xCD853F }, { "pink", 0xFFC0CB },
    { "plum", 0xDDA0DD }, { "powderblue", 0xB0E0E6 }, { "purple", 0x800080 }, { "rebeccapurple", 0x663399 },
    { "red", 0xFF0000 }, { "rosybrown", 0xBC8F8F }, { "royalblue", 0x4169E1 }, { "saddlebrown", 0x8B4513 },
    { "salmon", 0xFA8072 }, { "sandybrown", 0xF4A460 }, { "seagreen", 0x2E8B57 }, { "seashell", 0xFFF5EE },
    { "sienna", 0xA0522D }, { "silver", 0xC0C0C0 }, { "skyblue", 0x87CEEB }, { "slateblue", 0x6A5ACD },
    { "slategray", 0x708090 }, { "slategrey", 0x708090 }, { "snow", 0xFFFAFA }, { "springgreen", 0x00FF7F },
    { "steelblue", 0x4682B4 }, { "tan", 0xD2B48C }, { "teal", 0x008080 }, { "thistle", 0xD8BFD8 },
    { "tomato", 0xFF6347 }, { "turquoise", 0x40E0D0 }, { "violet", 0xEE82EE }, { "wheat", 0xF5DEB3 },
    { "white", 0xFFFFFF }, { "whitesmoke", 0xF5F5F5 }, { "yellow", 0xFFFF00 }, { "yellowgreen", 0x9ACD32 },
};

bool named_color(const std::string& name, uint32_t& out)
{
    for (const Named& n : kNamed)
        if (iequals(name, n.name))
        {
            out = pack((int)(n.rgb >> 16), (int)(n.rgb >> 8) & 255, (int)n.rgb & 255, 255);
            return true;
        }
    return false;
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

bool hex_color(const std::string& s, uint32_t& out)
{
    const size_t n = s.size();
    if (n != 3 && n != 4 && n != 6 && n != 8)
        return false;
    for (char c : s)
        if (hex_digit(c) < 0)
            return false;
    int v[4] = { 0, 0, 0, 255 };
    const bool short_form = n <= 4;
    for (size_t i = 0; i < n / (short_form ? 1 : 2); ++i)
        v[i] = short_form ? hex_digit(s[i]) * 17 : hex_digit(s[i * 2]) * 16 + hex_digit(s[i * 2 + 1]);
    out = pack(v[0], v[1], v[2], v[3]);
    return true;
}

int to_byte(float v) { return (int)(std::min(std::max(v, 0.0f), 255.0f) + 0.5f); }

// rgb(), rgba(), hsl() and hsla(), in the comma form and the space form.
bool color_function(const Value& fn, uint32_t& out)
{
    const bool hsl = iequals(fn.text, "hsl") || iequals(fn.text, "hsla");
    if (!hsl && !iequals(fn.text, "rgb") && !iequals(fn.text, "rgba"))
        return false;
    std::vector<const Value*> args;
    for (const Value& v : fn.children)
    {
        if (v.type == T::Space || v.type == T::Comma || v.delim('/'))
            continue;
        if (v.type != T::Number && v.type != T::Percentage && !(v.type == T::Dimension && iequals(v.text, "deg")))
            return false;
        args.push_back(&v);
    }
    if (args.size() != 3 && args.size() != 4)
        return false;
    float alpha = 1.0f;
    if (args.size() == 4)
        alpha = args[3]->type == T::Percentage ? args[3]->number / 100.0f : args[3]->number;
    const int a = to_byte(alpha * 255.0f);
    if (!hsl)
    {
        int c[3];
        for (int i = 0; i < 3; ++i)
        {
            if (args[(size_t)i]->type == T::Dimension)
                return false;
            c[i] = to_byte(args[(size_t)i]->type == T::Percentage ? args[(size_t)i]->number * 2.55f
                                                                  : args[(size_t)i]->number);
        }
        out = pack(c[0], c[1], c[2], a);
        return true;
    }
    // CSS Color 4's hslToRgb.
    float h = fmodf(args[0]->number, 360.0f);
    if (h < 0)
        h += 360.0f;
    const float s = std::min(std::max(args[1]->number / 100.0f, 0.0f), 1.0f);
    const float l = std::min(std::max(args[2]->number / 100.0f, 0.0f), 1.0f);
    const auto channel = [&](float n) {
        const float k = fmodf(n + h / 30.0f, 12.0f);
        const float amount = s * std::min(l, 1.0f - l);
        return to_byte(255.0f * (l - amount * std::max(-1.0f, std::min(std::min(k - 3.0f, 9.0f - k), 1.0f))));
    };
    out = pack(channel(0), channel(8), channel(4), a);
    return true;
}

// One component as a colour. `current` is set for currentcolor.
bool value_color(const Value& v, const Env& env, uint32_t& out, bool& current)
{
    current = false;
    switch (v.type)
    {
    case T::Hash:     return hex_color(v.text, out);
    case T::Function: return color_function(v, out);
    case T::Ident:
        if (iequals(v.text, "transparent"))
        {
            out = 0;
            return true;
        }
        if (iequals(v.text, "currentcolor"))
        {
            current = true;
            out = 0;
            return true;
        }
        if (iequals(v.text, "-dil-link"))
        {
            out = env.link;
            return true;
        }
        return named_color(v.text, out);
    default:          return false;
    }
}

// HTML's "rules for parsing a legacy colour value", for bgcolor= and color=.
bool legacy_color(std::string s, uint32_t& out)
{
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; };
    while (!s.empty() && space(s.back()))
        s.pop_back();
    size_t lead = 0;
    while (lead < s.size() && space(s[lead]))
        ++lead;
    s.erase(0, lead);
    if (s.empty() || iequals(s, "transparent"))
        return false;
    if (named_color(s, out))
        return true;
    if (s.size() == 4 && s[0] == '#' && hex_color(s.substr(1), out))
        return true;
    // Every character that is not a hex digit counts as a zero, one for each
    // UTF-16 unit of it.
    std::string digits;
    for (size_t i = 0; i < s.size() && digits.size() < 128; ++i)
    {
        const unsigned char c = (unsigned char)s[i];
        if (c >= 0x80 && c < 0xC0)
            continue;
        digits += hex_digit((char)c) >= 0 || c == '#' ? (char)c : '0';
        if (c >= 0xF0)
            digits += '0';
    }
    if (digits.size() > 128)
        digits.resize(128);
    if (!digits.empty() && digits[0] == '#')
        digits.erase(0, 1);
    for (char& c : digits)
        if (c == '#')
            c = '0';
    while (digits.empty() || digits.size() % 3 != 0)
        digits += '0';
    const size_t third = digits.size() / 3;
    std::string part[3] = { digits.substr(0, third), digits.substr(third, third), digits.substr(third * 2) };
    size_t skip = third > 8 ? third - 8 : 0;
    while (third - skip > 2 && part[0][skip] == '0' && part[1][skip] == '0' && part[2][skip] == '0')
        ++skip;
    int c[3];
    for (int i = 0; i < 3; ++i)
    {
        const std::string two = part[i].substr(skip, 2);
        int v = 0;
        for (char d : two)
            v = v * 16 + hex_digit(d);
        c[i] = v;
    }
    out = pack(c[0], c[1], c[2], 255);
    return true;
}

// --- values -----------------------------------------------------------------

using Items = std::vector<const Value*>;

Items items_of(const Values& values)
{
    Items out;
    for (const Value& v : values)
        if (v.type != T::Space)
            out.push_back(&v);
    return out;
}

// The one identifier of a value, lower-cased, or "".
std::string keyword(const Items& items)
{
    return items.size() == 1 && items[0]->type == T::Ident ? lower(items[0]->text) : std::string();
}

template <class E, size_t N>
bool pick(const std::string& word, const std::pair<const char*, E> (&table)[N], E& out)
{
    for (const auto& entry : table)
        if (word == entry.first)
        {
            out = entry.second;
            return true;
        }
    return false;
}

struct Units
{
    float em = 12.0f;
    float rem = 12.0f;
    float page_w = 390.0f;
    float page_h = 700.0f;
    bool  quirks = false;       // a number without a unit is px
};

enum Allow : unsigned { kPercent = 1, kNegative = 2, kAuto = 4 };

bool length(const Value& v, const Units& u, unsigned allow, Length& out)
{
    Length r;
    if (v.type == T::Ident)
    {
        if (!(allow & kAuto) || !iequals(v.text, "auto"))
            return false;
        r.is_auto = true;
        out = r;
        return true;
    }
    if (v.type == T::Percentage)
    {
        if (!(allow & kPercent))
            return false;
        r.value = v.number;
        r.percent = true;
    }
    else if (v.type == T::Number)
    {
        if (v.number != 0.0f && !u.quirks)
            return false;
        r.value = v.number;
    }
    else if (v.type == T::Dimension)
    {
        const std::string unit = lower(v.text);
        float scale = 0.0f;
        if (unit == "px" || unit == "pt")
            scale = 1.0f;
        else if (unit == "em")
            scale = u.em;
        else if (unit == "rem")
            scale = u.rem;
        else if (unit == "ex" || unit == "ch")
            scale = u.em * 0.5f;
        else if (unit == "pc")
            scale = 12.0f;
        else if (unit == "in")
            scale = 72.0f;
        else if (unit == "cm")
            scale = 72.0f / 2.54f;
        else if (unit == "mm")
            scale = 72.0f / 25.4f;
        else if (unit == "q")
            scale = 72.0f / 101.6f;
        else if (unit == "vw")
            scale = u.page_w / 100.0f;
        else if (unit == "vh")
            scale = u.page_h / 100.0f;
        else
            return false;
        r.value = v.number * scale;
    }
    else
        return false;
    if (r.value < 0 && !(allow & kNegative))
        return false;
    out = r;
    return true;
}

bool font_size(const Value& v, const Units& u, float parent, float medium, float& out)
{
    if (v.type == T::Ident)
    {
        static const std::pair<const char*, float> sizes[] = {
            { "xx-small", 0.6f }, { "x-small", 0.75f }, { "small", 8.0f / 9.0f }, { "medium", 1.0f },
            { "large", 1.2f }, { "x-large", 1.5f }, { "xx-large", 2.0f }, { "xxx-large", 3.0f },
        };
        const std::string word = lower(v.text);
        float factor = 0;
        if (pick(word, sizes, factor))
            out = medium * factor;
        else if (word == "smaller")
            out = parent / 1.2f;
        else if (word == "larger")
            out = parent * 1.2f;
        else
            return false;
        return true;
    }
    Units of_parent = u;
    of_parent.em = parent;
    Length l;
    if (!length(v, of_parent, kPercent, l))
        return false;
    out = l.percent ? parent * l.value / 100.0f : l.value;
    return true;
}

bool font_weight(const Value& v, uint16_t parent, uint16_t& out)
{
    if (v.type == T::Number)
    {
        if (v.number < 1 || v.number > 1000)
            return false;
        out = (uint16_t)v.number;
        return true;
    }
    if (v.type != T::Ident)
        return false;
    const std::string word = lower(v.text);
    if (word == "normal")
        out = 400;
    else if (word == "bold")
        out = 700;
    else if (word == "bolder")
        out = parent < 350 ? 400 : parent < 550 ? 700 : std::max<uint16_t>(parent, 900);
    else if (word == "lighter")
        out = parent < 100 ? parent : parent < 550 ? 100 : parent < 750 ? 400 : 700;
    else
        return false;
    return true;
}

// A comma separated list of names, each a string or some identifiers.
bool font_family(const Values& values, size_t begin, std::string& out)
{
    std::string list, name;
    bool quoted = false;
    for (size_t i = begin; i <= values.size(); ++i)
    {
        if (i == values.size() || values[i].type == T::Comma)
        {
            if (name.empty())
                return false;
            list += list.empty() ? name : ", " + name;
            name.clear();
            quoted = false;
            continue;
        }
        const Value& v = values[i];
        if (v.type == T::Space)
            continue;
        if (quoted || (v.type != T::Ident && !(v.type == T::String && name.empty())))
            return false;
        quoted = v.type == T::String;
        name += name.empty() ? v.text : " " + v.text;
    }
    out = std::move(list);
    return true;
}

struct FontShorthand
{
    bool        italic = false;
    bool        small_caps = false;
    uint16_t    weight = 400;
    const Value* size = nullptr;
    std::string family;
};

bool font_shorthand(const Values& values, const Units& u, uint16_t parent_weight, FontShorthand& f)
{
    size_t i = 0;
    const size_t n = values.size();
    auto spaces = [&] {
        while (i < n && values[i].type == T::Space)
            ++i;
    };
    for (spaces(); i < n; spaces())
    {
        const Value& v = values[i];
        const std::string word = v.type == T::Ident ? lower(v.text) : std::string();
        if (word == "italic" || word == "oblique")
            f.italic = true;
        else if (word == "small-caps")
            f.small_caps = true;
        else if (word == "normal" || word.find("condensed") != std::string::npos
                 || word.find("expanded") != std::string::npos)
            ;
        else if ((v.type == T::Number && v.number >= 1) || word == "bold" || word == "bolder" || word == "lighter")
        {
            if (!font_weight(v, parent_weight, f.weight))
                return false;
        }
        else
            break;
        ++i;
    }
    float ignored = 0;
    if (i >= n || !font_size(values[i], u, 12.0f, 12.0f, ignored))
        return false;
    f.size = &values[i++];
    spaces();
    if (i < n && values[i].delim('/'))      // the line height, which is Options'
    {
        ++i;
        spaces();
        if (i >= n)
            return false;
        ++i;
        spaces();
    }
    return i < n && font_family(values, i, f.family);
}

// --- applying a declaration -------------------------------------------------

struct Working
{
    Style   s;
    uint8_t border_current = 0x0F;      // which border colours are currentcolor
    bool    background_current = false;
};

struct Context
{
    const Env&   env;
    const Style& parent;
    const Style& initial;
    Units        units;
};

// inherit / initial / unset: `from` has the values to take.
void take(Prop prop, int side, const Style& from, Working& w)
{
    Style& s = w.s;
    const auto box = [&](Length (Style::*m)[4], int first, int last) {
        for (int i = first; i <= last; ++i)
            (s.*m)[i] = (from.*m)[i];
    };
    const auto border = [&](int first, int last, bool width, bool style, bool color) {
        for (int i = first; i <= last; ++i)
        {
            if (width)
                s.border_width[i] = from.border_width[i];
            if (style)
                s.border_style[i] = from.border_style[i];
            if (color)
            {
                s.border_color[i] = from.border_color[i];
                w.border_current &= (uint8_t)~(1 << i);
            }
        }
    };
    switch (prop)
    {
    case Prop::Color:           s.color = from.color; break;
    case Prop::FontSize:        s.font_size = from.font_size; break;
    case Prop::Font:
        s.italic = from.italic;
        s.small_caps = from.small_caps;
        s.weight = from.weight;
        s.family = from.family;
        break;
    case Prop::FontFamily:      s.family = from.family; break;
    case Prop::FontWeight:      s.weight = from.weight; break;
    case Prop::FontStyle:       s.italic = from.italic; break;
    case Prop::FontVariant:     s.small_caps = from.small_caps; break;
    case Prop::TextDecoration:  s.decoration = from.decoration; break;
    case Prop::TextAlign:       s.align = from.align; break;
    case Prop::TextIndent:      s.text_indent = from.text_indent; break;
    case Prop::TextTransform:   s.transform = from.transform; break;
    case Prop::WhiteSpaceProp:  s.white_space = from.white_space; break;
    case Prop::LetterSpacing:   s.letter_spacing = from.letter_spacing; break;
    case Prop::WordSpacing:     s.word_spacing = from.word_spacing; break;
    case Prop::Visibility:      s.visible = from.visible; break;
    case Prop::ListStyle:
    case Prop::ListStyleType:   s.list_type = from.list_type; break;
    case Prop::DisplayProp:     s.display = from.display; break;
    case Prop::VerticalAlign:   s.valign = from.valign; break;
    case Prop::BackgroundColor:
    case Prop::Background:
        s.has_background = from.has_background;
        s.background = from.background;
        w.background_current = false;
        break;
    case Prop::Margin:          box(&Style::margin, 0, 3); break;
    case Prop::MarginSide:      box(&Style::margin, side, side); break;
    case Prop::Padding:         box(&Style::padding, 0, 3); break;
    case Prop::PaddingSide:     box(&Style::padding, side, side); break;
    case Prop::Width:           s.width = from.width; break;
    case Prop::Height:          s.height = from.height; break;
    case Prop::Border:          border(0, 3, true, true, true); break;
    case Prop::BorderSide:      border(side, side, true, true, true); break;
    case Prop::BorderWidth:     border(0, 3, true, false, false); break;
    case Prop::BorderStyleProp: border(0, 3, false, true, false); break;
    case Prop::BorderColor:     border(0, 3, false, false, true); break;
    case Prop::BorderSideWidth: border(side, side, true, false, false); break;
    case Prop::BorderSideStyle: border(side, side, false, true, false); break;
    case Prop::BorderSideColor: border(side, side, false, false, true); break;
    case Prop::BorderSpacing:   s.border_spacing = from.border_spacing; break;
    case Prop::BreakBefore:     s.break_before = from.break_before; break;
    case Prop::BreakAfter:      s.break_after = from.break_after; break;
    case Prop::BreakInside:     s.break_inside = from.break_inside; break;
    case Prop::MaxWidth:        s.max_width = from.max_width; break;
    case Prop::Orphans:         s.orphans = from.orphans; break;
    case Prop::Widows:          s.widows = from.widows; break;
    case Prop::BorderCollapse:  s.border_collapse = from.border_collapse; break;
    }
}

bool inherited(Prop p)
{
    switch (p)
    {
    case Prop::Color: case Prop::FontSize: case Prop::Font: case Prop::FontFamily: case Prop::FontWeight:
    case Prop::FontStyle: case Prop::FontVariant: case Prop::TextAlign: case Prop::TextIndent:
    case Prop::TextTransform: case Prop::WhiteSpaceProp: case Prop::LetterSpacing: case Prop::WordSpacing:
    case Prop::Visibility: case Prop::ListStyle: case Prop::ListStyleType: case Prop::BorderSpacing:
    case Prop::Orphans: case Prop::Widows: case Prop::BorderCollapse:
        return true;
    default:
        return false;
    }
}

bool border_width_value(const Value& v, const Units& u, float& out)
{
    if (v.type == T::Ident)
    {
        static const std::pair<const char*, float> widths[] = { { "thin", 1.0f }, { "medium", 3.0f }, { "thick", 5.0f } };
        return pick(lower(v.text), widths, out);
    }
    Length l;
    if (!length(v, u, 0, l))
        return false;
    out = l.value;
    return true;
}

bool border_style_value(const Value& v, BorderStyle& out)
{
    static const std::pair<const char*, BorderStyle> styles[] = {
        { "none", BorderStyle::None }, { "hidden", BorderStyle::None }, { "solid", BorderStyle::Solid },
        { "dashed", BorderStyle::Dashed }, { "dotted", BorderStyle::Dotted }, { "double", BorderStyle::Double },
        { "groove", BorderStyle::Solid }, { "ridge", BorderStyle::Solid }, { "inset", BorderStyle::Solid },
        { "outset", BorderStyle::Solid },
    };
    return v.type == T::Ident && pick(lower(v.text), styles, out);
}

// border and border-<side>: a width, a style and a colour in any order.
void apply_border(const Items& items, const Context& c, int first, int last, Working& w)
{
    float width = 3.0f;
    BorderStyle style = BorderStyle::None;
    uint32_t color = 0;
    bool current = true;
    bool have_width = false, have_style = false, have_color = false;
    if (items.empty() || items.size() > 3)
        return;
    for (const Value* v : items)
    {
        if (!have_style && border_style_value(*v, style))
            have_style = true;
        else if (!have_width && border_width_value(*v, c.units, width))
            have_width = true;
        else if (!have_color && value_color(*v, c.env, color, current))
            have_color = true;
        else
            return;
    }
    for (int i = first; i <= last; ++i)
    {
        w.s.border_width[i] = width;
        w.s.border_style[i] = style;
        w.s.border_color[i] = color;
        w.border_current = (uint8_t)((w.border_current & ~(1 << i)) | ((current ? 1 : 0) << i));
    }
}

// The 1 to 4 values of margin, padding and border-width and their kin: which of
// them each side takes.
int box_index(size_t count, int side)
{
    static const int index[4][4] = { { 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 1, 2, 1 }, { 0, 1, 2, 3 } };
    return index[count - 1][side];
}

// Color and font-size go first: other values are relative to them.
bool first_pass(Prop p) { return p == Prop::Color || p == Prop::FontSize; }

void apply(const Decl& d, bool early, const Context& c, Working& w)
{
    if (d.prop != Prop::Font && first_pass(d.prop) != early)
        return;
    const Items items = items_of(d.value);
    if (items.empty())
        return;
    const std::string word = keyword(items);
    Style& s = w.s;

    if (word == "inherit" || word == "initial" || word == "unset" || word == "revert")
    {
        const bool from_parent = word == "inherit" || (word != "initial" && inherited(d.prop));
        const Style& from = from_parent ? c.parent : c.initial;
        if (d.prop == Prop::Font && early)
            s.font_size = from.font_size;
        else
        {
            take(d.prop, d.side, from, w);
            if (!from_parent && (d.prop == Prop::Border || d.prop == Prop::BorderColor || d.prop == Prop::BorderSide
                                 || d.prop == Prop::BorderSideColor))
                for (int i = 0; i < 4; ++i)
                    if (d.prop == Prop::Border || d.prop == Prop::BorderColor || i == d.side)
                        w.border_current |= (uint8_t)(1 << i);
        }
        return;
    }

    const Value& one = *items[0];
    const bool single = items.size() == 1;
    switch (d.prop)
    {
    case Prop::Color:
    {
        uint32_t color = 0;
        bool current = false;
        if (single && value_color(one, c.env, color, current))
            s.color = current ? c.parent.color : color;
        break;
    }
    case Prop::FontSize:
        if (single)
            font_size(one, c.units, c.parent.font_size, c.env.font_px, s.font_size);
        break;
    case Prop::Font:
    {
        FontShorthand f;
        if (!font_shorthand(d.value, c.units, c.parent.weight, f))
            break;
        if (early)
            font_size(*f.size, c.units, c.parent.font_size, c.env.font_px, s.font_size);
        else
        {
            s.italic = f.italic;
            s.small_caps = f.small_caps;
            s.weight = f.weight;
            s.family = f.family;
        }
        break;
    }
    case Prop::FontFamily:
        font_family(d.value, 0, s.family);
        break;
    case Prop::FontWeight:
        if (single)
            font_weight(one, c.parent.weight, s.weight);
        break;
    case Prop::FontStyle:
        if (one.type == T::Ident && iequals(one.text, "normal") && single)
            s.italic = false;
        else if (one.type == T::Ident && ((single && iequals(one.text, "italic")) || iequals(one.text, "oblique")))
            s.italic = true;
        break;
    case Prop::FontVariant:
        if (word == "small-caps")
            s.small_caps = true;
        else if (word == "normal" || word == "none")
            s.small_caps = false;
        break;
    case Prop::TextDecoration:
    {
        uint8_t lines = 0;
        for (const Value* v : items)
        {
            const std::string k = v->type == T::Ident ? lower(v->text) : std::string();
            uint32_t color = 0;
            bool current = false;
            if (k == "underline")
                lines |= kUnderline;
            else if (k == "line-through")
                lines |= kLineThrough;
            else if (k == "overline")
                lines |= kOverline;
            else if (k != "none" && k != "blink" && k != "solid" && k != "double" && k != "dotted" && k != "dashed"
                     && k != "wavy" && !value_color(*v, c.env, color, current))
                return;
        }
        s.decoration = lines;
        break;
    }
    case Prop::TextAlign:
    {
        static const std::pair<const char*, Align> aligns[] = {
            { "left", Align::Left }, { "right", Align::Right }, { "center", Align::Center },
            { "justify", Align::Justify }, { "start", Align::Start }, { "end", Align::Right },
        };
        pick(word, aligns, s.align);
        break;
    }
    case Prop::TextIndent:
        if (single)
            length(one, c.units, kPercent | kNegative, s.text_indent);
        break;
    case Prop::TextTransform:
    {
        static const std::pair<const char*, Transform> transforms[] = {
            { "none", Transform::None }, { "capitalize", Transform::Capitalize },
            { "uppercase", Transform::Uppercase }, { "lowercase", Transform::Lowercase },
        };
        pick(word, transforms, s.transform);
        break;
    }
    case Prop::WhiteSpaceProp:
    {
        static const std::pair<const char*, WhiteSpace> spaces[] = {
            { "normal", WhiteSpace::Normal }, { "nowrap", WhiteSpace::NoWrap }, { "pre", WhiteSpace::Pre },
            { "pre-wrap", WhiteSpace::PreWrap }, { "break-spaces", WhiteSpace::PreWrap },
            { "pre-line", WhiteSpace::PreLine },
        };
        pick(word, spaces, s.white_space);
        break;
    }
    case Prop::LetterSpacing:
    case Prop::WordSpacing:
    {
        float& target = d.prop == Prop::LetterSpacing ? s.letter_spacing : s.word_spacing;
        Length l;
        if (word == "normal")
            target = 0;
        else if (single && length(one, c.units, kNegative, l))
            target = l.value;
        break;
    }
    case Prop::Visibility:
        if (word == "visible")
            s.visible = true;
        else if (word == "hidden" || word == "collapse")
            s.visible = false;
        break;
    case Prop::ListStyle:
    case Prop::ListStyleType:
    {
        static const std::pair<const char*, ListType> types[] = {
            { "disc", ListType::Disc }, { "circle", ListType::Circle }, { "square", ListType::Square },
            { "decimal", ListType::Decimal }, { "decimal-leading-zero", ListType::Decimal },
            { "lower-alpha", ListType::LowerAlpha }, { "lower-latin", ListType::LowerAlpha },
            { "upper-alpha", ListType::UpperAlpha }, { "upper-latin", ListType::UpperAlpha },
            { "lower-roman", ListType::LowerRoman }, { "upper-roman", ListType::UpperRoman },
            { "none", ListType::None },
        };
        if (d.prop == Prop::ListStyleType)
        {
            pick(word, types, s.list_type);
            break;
        }
        ListType type = ListType::Disc;
        bool have_type = false, none = false;
        for (const Value* v : items)
        {
            const std::string k = v->type == T::Ident ? lower(v->text) : std::string();
            if (k == "none")
                none = true;
            else if (k == "inside" || k == "outside" || v->type == T::Url)
                ;
            else if (!have_type && pick(k, types, type))
                have_type = true;
            else
                return;
        }
        s.list_type = !have_type && none ? ListType::None : type;
        break;
    }
    case Prop::DisplayProp:
    {
        static const std::pair<const char*, Display> displays[] = {
            { "none", Display::None }, { "inline", Display::Inline }, { "block", Display::Block },
            { "list-item", Display::ListItem }, { "inline-block", Display::Inline },
            { "inline-flex", Display::Inline }, { "inline-grid", Display::Inline },
            { "inline-table", Display::Inline }, { "contents", Display::Inline }, { "flex", Display::Block },
            { "grid", Display::Block }, { "flow-root", Display::Block },
        };
        // The table values come from the default sheet alone, which is read
        // through here too.
        static const std::pair<const char*, Display> tables[] = {
            { "table", Display::Table }, { "table-row-group", Display::RowGroup }, { "table-row", Display::Row },
            { "table-cell", Display::Cell }, { "table-caption", Display::Caption },
            { "table-column", Display::Column }, { "table-column-group", Display::ColumnGroup },
        };
        if (!pick(word, displays, s.display))
            pick(word, tables, s.display);
        break;
    }
    case Prop::VerticalAlign:
    {
        static const std::pair<const char*, VAlign> aligns[] = {
            { "baseline", VAlign::Baseline }, { "sub", VAlign::Sub }, { "super", VAlign::Super },
            { "top", VAlign::Top }, { "middle", VAlign::Middle }, { "bottom", VAlign::Bottom },
            { "text-top", VAlign::Top }, { "text-bottom", VAlign::Bottom },
        };
        Length l;
        // A shift by a length is valid and has no place here.
        if (!pick(word, aligns, s.valign) && single && length(one, c.units, kPercent | kNegative, l))
            s.valign = VAlign::Baseline;
        break;
    }
    case Prop::BackgroundColor:
    case Prop::Background:
    {
        uint32_t color = 0;
        bool current = false, found = false;
        for (const Value* v : items)
        {
            if (value_color(*v, c.env, color, current))
            {
                found = true;
                break;
            }
        }
        if (d.prop == Prop::BackgroundColor && !(single && found))
            break;
        // The shorthand without a colour (an image, "none") resets it.
        s.has_background = found;
        s.background = found ? color : 0;
        w.background_current = found && current;
        break;
    }
    case Prop::Margin:
    case Prop::Padding:
    {
        if (items.size() > 4)
            break;
        const unsigned allow = d.prop == Prop::Margin ? kPercent | kNegative | kAuto : kPercent;
        Length l[4];
        for (size_t i = 0; i < items.size(); ++i)
            if (!length(*items[i], c.units, allow, l[i]))
                return;
        Length* target = d.prop == Prop::Margin ? s.margin : s.padding;
        for (int side = 0; side < 4; ++side)
            target[side] = l[box_index(items.size(), side)];
        break;
    }
    case Prop::MarginSide:
        if (single)
            length(one, c.units, kPercent | kNegative | kAuto, s.margin[d.side]);
        break;
    case Prop::PaddingSide:
        if (single)
            length(one, c.units, kPercent, s.padding[d.side]);
        break;
    case Prop::Width:
    case Prop::Height:
        if (single)
            length(one, c.units, kPercent | kAuto, d.prop == Prop::Width ? s.width : s.height);
        break;
    case Prop::Border:
        apply_border(items, c, 0, 3, w);
        break;
    case Prop::BorderSide:
        apply_border(items, c, d.side, d.side, w);
        break;
    case Prop::BorderWidth:
    case Prop::BorderSideWidth:
    {
        if (items.size() > (d.prop == Prop::BorderWidth ? 4u : 1u))
            break;
        float width[4];
        for (size_t i = 0; i < items.size(); ++i)
            if (!border_width_value(*items[i], c.units, width[i]))
                return;
        if (d.prop == Prop::BorderSideWidth)
            s.border_width[d.side] = width[0];
        else
            for (int side = 0; side < 4; ++side)
                s.border_width[side] = width[box_index(items.size(), side)];
        break;
    }
    case Prop::BorderStyleProp:
    case Prop::BorderSideStyle:
    {
        if (items.size() > (d.prop == Prop::BorderStyleProp ? 4u : 1u))
            break;
        BorderStyle style[4];
        for (size_t i = 0; i < items.size(); ++i)
            if (!border_style_value(*items[i], style[i]))
                return;
        if (d.prop == Prop::BorderSideStyle)
            s.border_style[d.side] = style[0];
        else
            for (int side = 0; side < 4; ++side)
                s.border_style[side] = style[box_index(items.size(), side)];
        break;
    }
    case Prop::BorderColor:
    case Prop::BorderSideColor:
    {
        if (items.size() > (d.prop == Prop::BorderColor ? 4u : 1u))
            break;
        uint32_t color[4];
        bool current[4];
        for (size_t i = 0; i < items.size(); ++i)
            if (!value_color(*items[i], c.env, color[i], current[i]))
                return;
        for (int side = 0; side < 4; ++side)
        {
            if (d.prop == Prop::BorderSideColor && side != d.side)
                continue;
            const int i = d.prop == Prop::BorderSideColor ? 0 : box_index(items.size(), side);
            s.border_color[side] = color[i];
            w.border_current = (uint8_t)((w.border_current & ~(1 << side)) | ((current[i] ? 1 : 0) << side));
        }
        break;
    }
    case Prop::BorderSpacing:
    {
        Length l;
        if (items.size() <= 2 && length(one, c.units, 0, l))
            s.border_spacing = l.value;
        break;
    }
    case Prop::BreakBefore:
    case Prop::BreakAfter:
    case Prop::BreakInside:
    {
        static const std::pair<const char*, Break> breaks[] = {
            { "auto", Break::Auto }, { "always", Break::Always }, { "page", Break::Always },
            { "left", Break::Always }, { "right", Break::Always }, { "avoid", Break::Avoid },
            { "avoid-page", Break::Avoid },
        };
        Break b = Break::Auto;
        if (!pick(word, breaks, b) || (d.prop == Prop::BreakInside && b == Break::Always))
            break;
        (d.prop == Prop::BreakBefore ? s.break_before : d.prop == Prop::BreakAfter ? s.break_after
                                                                                   : s.break_inside) = b;
        break;
    }
    case Prop::MaxWidth:
        if (word == "none")
            s.max_width = Length{ 0.0f, false, true };
        else if (single)
            length(one, c.units, kPercent, s.max_width);
        break;
    case Prop::Orphans:
    case Prop::Widows:
    {
        // A positive whole number.
        if (!single || one.type != T::Number || !one.integer || one.number < 1.0f)
            break;
        (d.prop == Prop::Orphans ? s.orphans : s.widows) = (uint8_t)std::min(one.number, 100.0f);
        break;
    }
    case Prop::BorderCollapse:
        if (word == "collapse" || word == "separate")
            s.border_collapse = word == "collapse";
        break;
    }
}

// --- presentational attributes ------------------------------------------------

void hint(std::vector<Decl>& out, Prop prop, const std::string& value, int side = 0)
{
    Decl d;
    d.prop = prop;
    d.side = (uint8_t)side;
    d.value = parse_values(value);
    out.push_back(std::move(d));
}

void color_hint(std::vector<Decl>& out, Prop prop, const std::string* value)
{
    uint32_t c = 0;
    if (!value || !legacy_color(*value, c))
        return;
    char text[8];
    static const char* const hex = "0123456789abcdef";
    text[0] = '#';
    for (int i = 0; i < 3; ++i)
    {
        const int byte = (int)(c >> (8 * i)) & 255;
        text[1 + i * 2] = hex[byte >> 4];
        text[2 + i * 2] = hex[byte & 15];
    }
    text[7] = 0;
    hint(out, prop, text);
}

// HTML's "rules for parsing dimension values": "120", "50%", "10.5px".
bool dimension_attr(const std::string* value, bool ignore_zero, std::string& out)
{
    if (!value)
        return false;
    const std::string& s = *value;
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r' || s[i] == '\f'))
        ++i;
    const size_t start = i;
    bool zero = true;
    int digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
    {
        zero = zero && s[i] == '0';
        ++i;
        ++digits;
    }
    if (digits == 0 || digits > 7)
        return false;
    if (i + 1 < s.size() && s[i] == '.' && s[i + 1] >= '0' && s[i + 1] <= '9')
    {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        {
            zero = zero && s[i] == '0';
            ++i;
        }
    }
    if (zero && ignore_zero)
        return false;
    out = s.substr(start, i - start) + (i < s.size() && s[i] == '%' ? "%" : "px");
    return true;
}

bool one_of(const std::string& name, std::initializer_list<const char*> names)
{
    for (const char* n : names)
        if (name == n)
            return true;
    return false;
}

std::vector<Decl> hints(const html::Dom& dom, int node)
{
    std::vector<Decl> out;
    const html::Node& e = dom[node];
    if (e.ns != html::Ns::Html)
        return out;
    const std::string& tag = e.name;
    const std::string* a;
    std::string dim;

    const bool cell = tag == "td" || tag == "th";
    const bool table_part = cell || one_of(tag, { "thead", "tbody", "tfoot", "tr", "col" });
    if ((table_part || one_of(tag, { "div", "p", "h1", "h2", "h3", "h4", "h5", "h6", "caption", "colgroup" }))
        && (a = e.attr("align")))
    {
        const std::string v = lower(*a);
        if (v == "left" || v == "right" || v == "center" || v == "justify")
            hint(out, Prop::TextAlign, v);
        else if (v == "middle")
            hint(out, Prop::TextAlign, "center");
    }
    if (table_part && (a = e.attr("valign")))
    {
        const std::string v = lower(*a);
        if (v == "top" || v == "middle" || v == "bottom" || v == "baseline")
            hint(out, Prop::VerticalAlign, v);
    }
    if (table_part || tag == "body" || tag == "table")
        color_hint(out, Prop::BackgroundColor, e.attr("bgcolor"));
    if (tag == "body")
        color_hint(out, Prop::Color, e.attr("text"));
    if (tag == "font")
    {
        color_hint(out, Prop::Color, e.attr("color"));
        if ((a = e.attr("face")))
            hint(out, Prop::FontFamily, *a);
        if ((a = e.attr("size")))
        {
            size_t i = 0;
            while (i < a->size() && ((*a)[i] == ' ' || (*a)[i] == '\t' || (*a)[i] == '\n'))
                ++i;
            const char sign = i < a->size() && ((*a)[i] == '+' || (*a)[i] == '-') ? (*a)[i++] : 0;
            int n = 0, digits = 0;
            while (i < a->size() && (*a)[i] >= '0' && (*a)[i] <= '9')
            {
                n = std::min(n * 10 + ((*a)[i++] - '0'), 100);
                ++digits;
            }
            if (digits)
            {
                n = sign == '+' ? 3 + n : sign == '-' ? 3 - n : n;
                static const char* const sizes[7] = { "x-small", "small", "medium", "large",
                                                      "x-large", "xx-large", "xxx-large" };
                hint(out, Prop::FontSize, sizes[std::min(std::max(n, 1), 7) - 1]);
            }
        }
    }
    const bool table_like = cell || tag == "table";
    if (table_like || one_of(tag, { "img", "col", "hr" }))
        if (dimension_attr(e.attr("width"), table_like, dim))
            hint(out, Prop::Width, dim);
    if (table_like || tag == "img" || tag == "tr")
        if (dimension_attr(e.attr("height"), table_like, dim))
            hint(out, Prop::Height, dim);
    if (tag == "hr")
    {
        color_hint(out, Prop::Color, e.attr("color"));
        if (dimension_attr(e.attr("size"), true, dim))
            hint(out, Prop::Height, dim);
    }
    if (tag == "table")
    {
        if ((a = e.attr("border")))
        {
            const std::string width = dimension_attr(a, false, dim) ? dim : "1px";
            hint(out, Prop::BorderWidth, width);
            hint(out, Prop::BorderStyleProp, "solid");
        }
        if (dimension_attr(e.attr("cellspacing"), false, dim))
            hint(out, Prop::BorderSpacing, dim);
    }
    if (cell)
    {
        for (int p = e.parent; p >= 0; p = dom[p].parent)
        {
            if (dom[p].kind != html::Kind::Element || dom[p].name != "table")
                continue;
            const std::string* border = dom[p].attr("border");
            if (border && !(dimension_attr(border, false, dim) && !dimension_attr(border, true, dim)))
            {
                hint(out, Prop::BorderWidth, "1px");
                hint(out, Prop::BorderStyleProp, "solid");
            }
            if (dimension_attr(dom[p].attr("cellpadding"), false, dim))
                hint(out, Prop::Padding, dim);
            break;
        }
        if (e.attr("nowrap"))
            hint(out, Prop::WhiteSpaceProp, "nowrap");
    }
    if (one_of(tag, { "ol", "ul", "li" }) && (a = e.attr("type")))
    {
        const char* type = *a == "1" ? "decimal" : *a == "a" ? "lower-alpha" : *a == "A" ? "upper-alpha"
            : *a == "i" ? "lower-roman" : *a == "I" ? "upper-roman" : nullptr;
        const std::string v = lower(*a);
        if (type && tag != "ul")
            hint(out, Prop::ListStyleType, type);
        else if (tag != "ol" && (v == "disc" || v == "circle" || v == "square" || v == "none"))
            hint(out, Prop::ListStyleType, v);
    }
    return out;
}

// --- media queries ----------------------------------------------------------

// One feature in parentheses. false in `known` voids the whole query.
bool media_feature(const Value& paren, const Env& env, bool& known)
{
    const Items items = items_of(paren.children);
    known = items.size() == 3 && items[0]->type == T::Ident && items[1]->type == T::Colon;
    if (!known)
        return false;
    const std::string name = lower(items[0]->text);
    if (name == "orientation")
    {
        const std::string v = items[2]->type == T::Ident ? lower(items[2]->text) : std::string();
        known = v == "portrait" || v == "landscape";
        return known && (v == "portrait") == (env.page_h >= env.page_w);
    }
    Units u;
    u.em = u.rem = env.font_px;
    u.page_w = env.page_w;
    u.page_h = env.page_h;
    Length l;
    known = length(*items[2], u, 0, l);
    if (!known)
        return false;
    if (name == "width")        return env.page_w == l.value;
    if (name == "min-width")    return env.page_w >= l.value;
    if (name == "max-width")    return env.page_w <= l.value;
    if (name == "height")       return env.page_h == l.value;
    if (name == "min-height")   return env.page_h >= l.value;
    if (name == "max-height")   return env.page_h <= l.value;
    known = false;
    return false;
}

bool media_query(const Items& q, const Env& env)
{
    size_t i = 0;
    bool negated = false;
    if (i < q.size() && q[i]->type == T::Ident && (iequals(q[i]->text, "not") || iequals(q[i]->text, "only")))
        negated = iequals(q[i++]->text, "not");
    bool result = true;
    if (i < q.size() && q[i]->type == T::Ident)
    {
        result = iequals(q[i]->text, "all") || iequals(q[i]->text, "screen");
        ++i;
    }
    else if (i < q.size() && q[i]->type == T::Paren)
    {
        bool known = false;
        result = media_feature(*q[i++], env, known);
        if (!known)
            return false;
    }
    else
        return false;
    while (i < q.size())
    {
        if (i + 1 >= q.size() || q[i]->type != T::Ident || !iequals(q[i]->text, "and") || q[i + 1]->type != T::Paren)
            return false;
        bool known = false;
        const bool feature = media_feature(*q[i + 1], env, known);
        if (!known)
            return false;
        result = result && feature;
        i += 2;
    }
    return result != negated;
}

bool media_matches(const Values& list, const Env& env)
{
    Items query;
    bool any_query = false, result = false;
    for (const Value& v : list)
    {
        if (v.type == T::Comma)
        {
            any_query = true;
            result = result || media_query(query, env);
            query.clear();
        }
        else if (v.type != T::Space)
            query.push_back(&v);
    }
    if (!any_query && query.empty())
        return true;
    return result || media_query(query, env);
}

// --- sheets -----------------------------------------------------------------

struct CompiledRule
{
    std::vector<Selector> selectors;
    std::vector<Decl>     decls;
    uint32_t              order = 0;        // of its first declaration
};

struct Sheet
{
    std::vector<CompiledRule> rules;
    uint32_t next = 0;

    void add(const std::vector<Rule>& in, const Env& env)
    {
        for (const Rule& r : in)
        {
            if (r.at)
            {
                if (r.name == "media" && r.has_block && media_matches(r.prelude, env))
                    add(parse_rules(r.block, false), env);
                continue;
            }
            CompiledRule c;
            if (!parse_selector_list(r.prelude, c.selectors))
                continue;
            c.decls = compile(parse_declarations(r.block));
            if (c.decls.empty())
                continue;
            c.order = next;
            next += (uint32_t)c.decls.size();
            rules.push_back(std::move(c));
        }
    }
};

struct Candidate
{
    uint32_t    layer;      // the cascade's origin and importance
    uint32_t    specificity;
    uint32_t    order;
    const Decl* decl;

    bool operator<(const Candidate& o) const
    {
        if (layer != o.layer)
            return layer < o.layer;
        if (specificity != o.specificity)
            return specificity < o.specificity;
        return order < o.order;
    }
};

enum : uint32_t { kDefault, kHint, kAuthor, kInline, kImportant, kInlineImportant };

Style inherit_from(const Style& parent)
{
    Style s;
    s.family = parent.family;
    s.font_size = parent.font_size;
    s.weight = parent.weight;
    s.italic = parent.italic;
    s.small_caps = parent.small_caps;
    s.visible = parent.visible;
    s.color = parent.color;
    s.letter_spacing = parent.letter_spacing;
    s.word_spacing = parent.word_spacing;
    s.border_spacing = parent.border_spacing;
    s.text_indent = parent.text_indent;
    s.align = parent.align;
    s.white_space = parent.white_space;
    s.transform = parent.transform;
    s.list_type = parent.list_type;
    s.orphans = parent.orphans;
    s.widows = parent.widows;
    s.border_collapse = parent.border_collapse;
    return s;
}

} // namespace

bool parse_color(const std::string& text, uint32_t& out)
{
    const Values values = parse_values(text);
    const Items items = items_of(values);
    bool current = false;
    Env env;
    return items.size() == 1 && value_color(*items[0], env, out, current) && !current;
}

std::vector<Style> compute(const html::Dom& dom, const Env& env)
{
    std::vector<Style> out(dom.nodes.size());
    if (dom.nodes.empty())
        return out;

    Sheet defaults;
    defaults.add(parse_rules(parse_values(kDefaultSheet), true), env);

    // Every <style>, in document order.
    Sheet author;
    std::vector<int> stack{ 0 };
    while (!stack.empty())
    {
        const int i = stack.back();
        stack.pop_back();
        const html::Node& n = dom[i];
        // The next sibling is pushed first, so that the children come before it.
        if (n.next >= 0)
            stack.push_back(n.next);
        if (n.kind == html::Kind::Fragment)
            continue;
        if (n.kind == html::Kind::Element && n.name == "style" && n.ns != html::Ns::MathMl)
        {
            const std::string* type = n.attr("type");
            const std::string* media = n.attr("media");
            if ((!type || type->empty() || iequals(*type, "text/css"))
                && (!media || media_matches(parse_values(*media), env)))
            {
                std::string text;
                for (int c = n.first_child; c >= 0; c = dom[c].next)
                    if (dom[c].kind == html::Kind::Text)
                        text += dom[c].data;
                author.add(parse_rules(parse_values(text), true), env);
            }
            continue;
        }
        if (n.first_child >= 0)
            stack.push_back(n.first_child);
    }

    Style initial;
    initial.font_size = env.font_px;
    initial.color = env.text;

    Matcher matcher(dom);
    float rem = env.font_px;
    std::vector<Candidate> found;
    stack.assign(1, 0);
    while (!stack.empty())
    {
        const int i = stack.back();
        stack.pop_back();
        const html::Node& n = dom[i];
        if (n.kind == html::Kind::Fragment)
            continue;
        for (int c = n.first_child; c >= 0; c = dom[c].next)
            stack.push_back(c);
        if (n.kind != html::Kind::Element)
            continue;

        const bool has_parent = n.parent >= 0 && dom[n.parent].kind == html::Kind::Element;
        const Style& parent = has_parent ? out[(size_t)n.parent] : initial;

        found.clear();
        const auto match = [&](const Sheet& sheet, uint32_t normal, uint32_t important) {
            for (const CompiledRule& r : sheet.rules)
            {
                int best = -1;
                for (const Selector& s : r.selectors)
                    if ((int)s.specificity > best && matcher.matches(s, i))
                        best = (int)s.specificity;
                if (best < 0)
                    continue;
                for (size_t k = 0; k < r.decls.size(); ++k)
                    found.push_back({ r.decls[k].important ? important : normal, (uint32_t)best,
                                      r.order + (uint32_t)k, &r.decls[k] });
            }
        };
        match(defaults, kDefault, kDefault);
        match(author, kAuthor, kImportant);

        const std::vector<Decl> attrs = hints(dom, i);
        for (size_t k = 0; k < attrs.size(); ++k)
            found.push_back({ kHint, 0, (uint32_t)k, &attrs[k] });

        std::vector<Decl> inline_decls;
        if (const std::string* style = n.attr("style"))
            inline_decls = compile(parse_declarations(parse_values(*style)));
        for (size_t k = 0; k < inline_decls.size(); ++k)
            found.push_back({ inline_decls[k].important ? kInlineImportant : kInline, 0, (uint32_t)k,
                              &inline_decls[k] });
        std::sort(found.begin(), found.end());

        Working w;
        w.s = inherit_from(parent);
        Context context{ env, parent, initial, {} };
        context.units.rem = rem;
        context.units.page_w = env.page_w;
        context.units.page_h = env.page_h;
        context.units.quirks = dom.quirks;
        context.units.em = parent.font_size;
        for (const Candidate& c : found)
            apply(*c.decl, true, context, w);
        context.units.em = w.s.font_size;
        Display default_display = Display::Inline;
        for (const Candidate& c : found)
        {
            apply(*c.decl, false, context, w);
            if (c.layer == kDefault && c.decl->prop == Prop::DisplayProp)
                default_display = w.s.display;
        }

        Style& s = w.s;
        // A table's parts stay what they are, unless not shown at all.
        if (default_display >= Display::Table && s.display != Display::None)
            s.display = default_display;
        s.lines = (uint8_t)(parent.lines | s.decoration);
        for (int side = 0; side < 4; ++side)
        {
            if (s.border_style[side] == BorderStyle::None)
                s.border_width[side] = 0;
            if (w.border_current & (1 << side))
                s.border_color[side] = s.color;
        }
        if (w.background_current)
            s.background = s.color;
        if (s.background >> 24 == 0)
            s.has_background = false;

        if (n.ns == html::Ns::Html && n.name == "html" && !has_parent)
            rem = s.font_size;
        out[(size_t)i] = std::move(s);
    }
    return out;
}

} // namespace css
} // namespace doc
} // namespace dil
