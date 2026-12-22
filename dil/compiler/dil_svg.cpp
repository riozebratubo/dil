// dilc - SVG, compiled at build time. See dil_svg.h.
#include "dil_svg.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace dilc {

namespace {

//-----------------------------------------------------------------------------
// XML
//-----------------------------------------------------------------------------
//
// Enough of it for a file an editor wrote: elements, attributes in either kind
// of quote, the five entities and numeric references, comments, processing
// instructions, a DOCTYPE and CDATA -- the last three skipped, as text is,
// because nothing here draws any.

struct Node
{
    std::string                              name;   // without a namespace prefix
    std::string                              prefix; // as written, "" for none
    bool                                     foreign = false;   // a prefix not bound to SVG's namespace
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<Node>                        kids;
    int                                      line = 1;
    std::string                              text;   // a <style>'s CSS; other text is not kept

    const std::string* attr(const char* n) const
    {
        for (const auto& a : attrs)
            if (a.first == n)
                return &a.second;
        return nullptr;
    }
};

struct Failure
{
    int         line;
    std::string what;
};

[[noreturn]] void fail(int line, const std::string& what)
{
    throw Failure{ line, what };
}

class Xml
{
public:
    explicit Xml(const std::string& s) : s_(s) {}

    Node parse()
    {
        Node root;
        bool got = false;
        skip_misc();
        while (i_ < s_.size())
        {
            if (s_[i_] != '<')
                fail(line_, "expected an element");
            if (got)
                fail(line_, "more than one root element");
            root = element(0, { "svg" });
            got  = true;
            skip_misc();
        }
        if (!got)
            fail(line_, "no element in the file");
        return root;
    }

private:
    const std::string& s_;
    size_t             i_    = 0;
    int                line_ = 1;
    std::map<std::string, std::string> entities_;   // the DOCTYPE's own

    bool at(const char* lit) const { return s_.compare(i_, strlen(lit), lit) == 0; }

    void bump()
    {
        if (s_[i_] == '\n')
            ++line_;
        ++i_;
    }

    void skip_to(const char* lit, const char* what)
    {
        const size_t n = strlen(lit);
        while (i_ < s_.size() && s_.compare(i_, n, lit) != 0)
            bump();
        if (i_ >= s_.size())
            fail(line_, std::string("unterminated ") + what);
        for (size_t k = 0; k < n; ++k)
            bump();
    }

    void skip_space()
    {
        while (i_ < s_.size() && isspace((unsigned char)s_[i_]))
            bump();
    }

    // Everything between elements that is not one: text, comments, `<?...?>`,
    // `<!DOCTYPE ...>` (with an internal subset in brackets) and CDATA.
    void skip_misc()
    {
        for (;;)
        {
            while (i_ < s_.size() && s_[i_] != '<')
                bump();
            if (i_ >= s_.size())
                return;
            if (at("<!--"))       { skip_to("-->", "comment"); }
            else if (at("<?"))    { skip_to("?>", "processing instruction"); }
            else if (at("<![CDATA[")) { skip_to("]]>", "CDATA section"); }
            else if (at("<!"))
            {
                const size_t from  = i_;
                int          depth = 0;
                while (i_ < s_.size())
                {
                    const char c = s_[i_];
                    if (c == '[') ++depth;
                    if (c == ']') --depth;
                    bump();
                    if (c == '>' && depth <= 0)
                        break;
                }
                read_entities(s_.substr(from, i_ - from));
            }
            else
                return;
        }
    }

    // The `<!ENTITY name "value">` lines of a DOCTYPE's internal subset, as
    // Illustrator writes them (`xmlns="&ns_svg;"`): dilc review 2026-10-19.
    void read_entities(const std::string& decl)
    {
        size_t k = 0;
        while ((k = decl.find("<!ENTITY", k)) != std::string::npos)
        {
            k += 8;
            while (k < decl.size() && isspace((unsigned char)decl[k]))
                ++k;
            if (k < decl.size() && decl[k] == '%')
                continue;   // a parameter entity: nothing an attribute names
            const size_t nb = k;
            while (k < decl.size() && name_char(decl[k]))
                ++k;
            const std::string nm = decl.substr(nb, k - nb);
            while (k < decl.size() && isspace((unsigned char)decl[k]))
                ++k;
            if (nm.empty() || k >= decl.size() || (decl[k] != '"' && decl[k] != '\''))
                continue;   // SYSTEM / PUBLIC: an outside file, not read
            const char   q  = decl[k];
            const size_t ve = decl.find(q, k + 1);
            if (ve == std::string::npos)
                return;
            entities_[nm] = decl.substr(k + 1, ve - k - 1);
            k             = ve + 1;
        }
    }

    std::string decode(const std::string& v, int line, int nest = 0) const
    {
        std::string out;
        for (size_t i = 0; i < v.size(); ++i)
        {
            if (v[i] != '&')
            {
                out += v[i];
                continue;
            }
            const size_t semi = v.find(';', i);
            if (semi == std::string::npos)
                fail(line, "an '&' with no ';'");
            const std::string ent = v.substr(i + 1, semi - i - 1);
            const auto        own = entities_.find(ent);
            if (own != entities_.end())
            {
                if (nest > 8)
                    fail(line, "the entity &" + ent + "; refers to itself");
                out += decode(own->second, line, nest + 1);
            }
            else if (ent == "amp")  out += '&';
            else if (ent == "lt")   out += '<';
            else if (ent == "gt")   out += '>';
            else if (ent == "quot") out += '"';
            else if (ent == "apos") out += '\'';
            else if (!ent.empty() && ent[0] == '#')
            {
                const long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')
                              ? strtol(ent.c_str() + 2, nullptr, 16)
                              : strtol(ent.c_str() + 1, nullptr, 10);
                if (cp > 0 && cp < 128)
                    out += (char)cp;
                else
                    out += '?';
            }
            else
                fail(line, "an entity, &" + ent + ";, that is not defined");
            i = semi;
        }
        return out;
    }

    static bool name_char(char c)
    {
        return isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == ':';
    }

    std::string name()
    {
        const size_t from = i_;
        while (i_ < s_.size() && name_char(s_[i_]))
            bump();
        if (i_ == from)
            fail(line_, "expected a name");
        return s_.substr(from, i_ - from);
    }

    // `svg_prefixes`: the prefixes bound to SVG's namespace here -- `svg`
    // always, and any `xmlns:x="http://www.w3.org/2000/svg"` above or on the
    // element (dilc review 2026-10-19: `<x:svg>` drew nothing).
    Node element(int depth, std::vector<std::string> svg_prefixes)
    {
        if (depth > 64)
            fail(line_, "elements nested more than 64 deep");

        Node n;
        n.line = line_;
        bump();   // '<'
        std::string full = name();
        const size_t colon = full.find(':');
        if (colon != std::string::npos)
        {
            // `svg:path` is a path; `inkscape:foo` is somebody else's.
            n.prefix = full.substr(0, colon);
            full     = full.substr(colon + 1);
        }
        n.name = full;

        for (;;)
        {
            skip_space();
            if (i_ >= s_.size())
                fail(line_, "unterminated <" + n.name + ">");
            if (at("/>"))
            {
                bump();
                bump();
                n.foreign = !n.prefix.empty() &&
                            std::find(svg_prefixes.begin(), svg_prefixes.end(), n.prefix) == svg_prefixes.end();
                return n;
            }
            if (s_[i_] == '>')
            {
                bump();
                break;
            }

            std::string key = name();
            skip_space();
            if (i_ >= s_.size() || s_[i_] != '=')
                fail(line_, "attribute '" + key + "' has no value");
            bump();
            skip_space();
            if (i_ >= s_.size() || (s_[i_] != '"' && s_[i_] != '\''))
                fail(line_, "attribute '" + key + "' is not quoted");
            const char q = s_[i_];
            bump();
            const size_t from = i_;
            const int    at_line = line_;
            while (i_ < s_.size() && s_[i_] != q)
                bump();
            if (i_ >= s_.size())
                fail(at_line, "unterminated attribute '" + key + "'");
            const std::string raw = s_.substr(from, i_ - from);
            bump();   // the quote

            if (key.compare(0, 6, "xmlns:") == 0)
            {
                // Bound to SVG's namespace, this prefix is SVG from here down.
                std::string uri = raw;
                if (uri.find('&') != std::string::npos)
                {
                    try
                    {
                        uri = decode(raw, at_line);
                    }
                    catch (const Failure&)
                    {
                        uri.clear();   // an entity never declared: not SVG's, and not drawn
                    }
                }
                if (uri == "http://www.w3.org/2000/svg")
                    svg_prefixes.push_back(key.substr(6));
            }
            // xlink:, inkscape:, xmlns: are not drawn; nor is xmlns itself,
            // which may name an entity that is never declared.
            else if (key.find(':') == std::string::npos && key != "xmlns")
                n.attrs.emplace_back(key, decode(raw, at_line));
        }
        n.foreign = !n.prefix.empty() &&
                    std::find(svg_prefixes.begin(), svg_prefixes.end(), n.prefix) == svg_prefixes.end();

        // A <style>'s text is its CSS, kept (dilc review 2026-10-21c #3):
        // CDATA as written, the rest with its entities decoded.
        if (n.name == "style" && !n.foreign)
        {
            std::string chunk;
            int         chunk_line = line_;
            auto flush = [&] {
                n.text += decode(chunk, chunk_line);
                chunk.clear();
            };
            for (;;)
            {
                if (i_ >= s_.size())
                    fail(line_, "<style> is never closed");
                if (at("<![CDATA["))
                {
                    flush();
                    i_ += 9;
                    const size_t e = s_.find("]]>", i_);
                    if (e == std::string::npos)
                        fail(line_, "unterminated CDATA section");
                    n.text += s_.substr(i_, e - i_);
                    while (i_ < e + 3)
                        bump();
                    chunk_line = line_;
                }
                else if (at("<!--"))
                {
                    flush();
                    skip_to("-->", "comment");
                    chunk_line = line_;
                }
                else if (at("</"))
                {
                    flush();
                    break;
                }
                else if (s_[i_] == '<')
                    fail(line_, "an element inside <style>");
                else
                {
                    chunk += s_[i_];
                    bump();
                }
            }
        }

        // Content: elements and things to skip, until the matching close.
        for (;;)
        {
            skip_misc();
            if (i_ >= s_.size())
                fail(line_, "<" + n.name + "> is never closed");
            if (at("</"))
            {
                bump();
                bump();
                std::string close = name();
                const size_t c2 = close.find(':');
                if (c2 != std::string::npos)
                    close = close.substr(c2 + 1);
                skip_space();
                if (i_ >= s_.size() || s_[i_] != '>')
                    fail(line_, "expected '>'");
                bump();
                if (close != n.name)
                    fail(line_, "</" + close + "> closes <" + n.name + ">");
                return n;
            }
            n.kids.push_back(element(depth + 1, svg_prefixes));
        }
    }
};

//-----------------------------------------------------------------------------
// Numbers, lengths, colours, transforms
//-----------------------------------------------------------------------------

struct Mat
{
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    void apply(double x, double y, double& ox, double& oy) const
    {
        ox = a * x + c * y + e;
        oy = b * x + d * y + f;
    }

    // this * n: n is applied first.
    Mat operator*(const Mat& n) const
    {
        Mat r;
        r.a = a * n.a + c * n.b;
        r.b = b * n.a + d * n.b;
        r.c = a * n.c + c * n.d;
        r.d = b * n.c + d * n.d;
        r.e = a * n.e + c * n.f + e;
        r.f = b * n.e + d * n.f + f;
        return r;
    }

    double scale() const { return sqrt(fabs(a * d - b * c)); }
};

// Reads numbers the way SVG lets them be written: "1.5.5" is two, "-1-2" is
// two, and a comma is a space.
struct Scan
{
    const char* p;
    int         line;

    void skip() { while (*p && (isspace((unsigned char)*p) || *p == ',')) ++p; }
    void skip_space() { while (*p && isspace((unsigned char)*p)) ++p; }
    bool end() { skip(); return *p == 0; }

    bool number_ahead()
    {
        skip();
        return *p == '-' || *p == '+' || *p == '.' || isdigit((unsigned char)*p);
    }

    double number()
    {
        skip();
        const char* s = p;
        if (*p == '-' || *p == '+') ++p;
        bool digits = false;
        while (isdigit((unsigned char)*p)) { ++p; digits = true; }
        if (*p == '.')
        {
            ++p;
            while (isdigit((unsigned char)*p)) { ++p; digits = true; }
        }
        if (!digits)
            fail(line, "a number was expected here: '" + std::string(s).substr(0, 12) + "'");
        if ((*p == 'e' || *p == 'E') && (isdigit((unsigned char)p[1]) ||
            ((p[1] == '-' || p[1] == '+') && isdigit((unsigned char)p[2]))))
        {
            p += 2;
            while (isdigit((unsigned char)*p)) ++p;
        }
        return strtod(std::string(s, p).c_str(), nullptr);
    }

    // An arc's flag: one character, with nothing needed after it.
    bool flag()
    {
        skip();
        if (*p != '0' && *p != '1')
            fail(line, "an arc flag, 0 or 1, was expected here");
        return *p++ == '1';
    }
};

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) ++a;
    while (b > a && isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

// A length: a number and, optionally, a unit, in dp (a CSS pixel is one).
double length(const std::string& text, int line, const char* what)
{
    const std::string t = trim(text);
    char*             end = nullptr;
    const double      v   = strtod(t.c_str(), &end);
    if (end == t.c_str())
        fail(line, std::string(what) + " '" + t + "' is not a length");
    const std::string unit = trim(end);
    if (unit.empty() || unit == "px") return v;
    if (unit == "pt") return v * 96.0 / 72.0;
    if (unit == "pc") return v * 16.0;
    if (unit == "mm") return v * 96.0 / 25.4;
    if (unit == "cm") return v * 96.0 / 2.54;
    if (unit == "in") return v * 96.0;
    fail(line, std::string(what) + " '" + t + "' uses a unit, '" + unit + "', that an icon "
                   "cannot resolve at build time; write it in px");
}

// CSS Color 4's named colours, all 148 (the 147 of SVG 1.1 and rebeccapurple):
// `darkgray` was refused with only 20 of them (dilc review 2026-10-19).
struct Named { const char* name; uint32_t rgb; };   // 0xRRGGBB
const Named kNamed[] = {
    { "aliceblue", 0xF0F8FF }, { "antiquewhite", 0xFAEBD7 }, { "aqua", 0x00FFFF },
    { "aquamarine", 0x7FFFD4 }, { "azure", 0xF0FFFF }, { "beige", 0xF5F5DC },
    { "bisque", 0xFFE4C4 }, { "black", 0x000000 }, { "blanchedalmond", 0xFFEBCD },
    { "blue", 0x0000FF }, { "blueviolet", 0x8A2BE2 }, { "brown", 0xA52A2A },
    { "burlywood", 0xDEB887 }, { "cadetblue", 0x5F9EA0 }, { "chartreuse", 0x7FFF00 },
    { "chocolate", 0xD2691E }, { "coral", 0xFF7F50 }, { "cornflowerblue", 0x6495ED },
    { "cornsilk", 0xFFF8DC }, { "crimson", 0xDC143C }, { "cyan", 0x00FFFF },
    { "darkblue", 0x00008B }, { "darkcyan", 0x008B8B }, { "darkgoldenrod", 0xB8860B },
    { "darkgray", 0xA9A9A9 }, { "darkgreen", 0x006400 }, { "darkgrey", 0xA9A9A9 },
    { "darkkhaki", 0xBDB76B }, { "darkmagenta", 0x8B008B }, { "darkolivegreen", 0x556B2F },
    { "darkorange", 0xFF8C00 }, { "darkorchid", 0x9932CC }, { "darkred", 0x8B0000 },
    { "darksalmon", 0xE9967A }, { "darkseagreen", 0x8FBC8F }, { "darkslateblue", 0x483D8B },
    { "darkslategray", 0x2F4F4F }, { "darkslategrey", 0x2F4F4F }, { "darkturquoise", 0x00CED1 },
    { "darkviolet", 0x9400D3 }, { "deeppink", 0xFF1493 }, { "deepskyblue", 0x00BFFF },
    { "dimgray", 0x696969 }, { "dimgrey", 0x696969 }, { "dodgerblue", 0x1E90FF },
    { "firebrick", 0xB22222 }, { "floralwhite", 0xFFFAF0 }, { "forestgreen", 0x228B22 },
    { "fuchsia", 0xFF00FF }, { "gainsboro", 0xDCDCDC }, { "ghostwhite", 0xF8F8FF },
    { "gold", 0xFFD700 }, { "goldenrod", 0xDAA520 }, { "gray", 0x808080 },
    { "green", 0x008000 }, { "greenyellow", 0xADFF2F }, { "grey", 0x808080 },
    { "honeydew", 0xF0FFF0 }, { "hotpink", 0xFF69B4 }, { "indianred", 0xCD5C5C },
    { "indigo", 0x4B0082 }, { "ivory", 0xFFFFF0 }, { "khaki", 0xF0E68C },
    { "lavender", 0xE6E6FA }, { "lavenderblush", 0xFFF0F5 }, { "lawngreen", 0x7CFC00 },
    { "lemonchiffon", 0xFFFACD }, { "lightblue", 0xADD8E6 }, { "lightcoral", 0xF08080 },
    { "lightcyan", 0xE0FFFF }, { "lightgoldenrodyellow", 0xFAFAD2 }, { "lightgray", 0xD3D3D3 },
    { "lightgreen", 0x90EE90 }, { "lightgrey", 0xD3D3D3 }, { "lightpink", 0xFFB6C1 },
    { "lightsalmon", 0xFFA07A }, { "lightseagreen", 0x20B2AA }, { "lightskyblue", 0x87CEFA },
    { "lightslategray", 0x778899 }, { "lightslategrey", 0x778899 }, { "lightsteelblue", 0xB0C4DE },
    { "lightyellow", 0xFFFFE0 }, { "lime", 0x00FF00 }, { "limegreen", 0x32CD32 },
    { "linen", 0xFAF0E6 }, { "magenta", 0xFF00FF }, { "maroon", 0x800000 },
    { "mediumaquamarine", 0x66CDAA }, { "mediumblue", 0x0000CD }, { "mediumorchid", 0xBA55D3 },
    { "mediumpurple", 0x9370DB }, { "mediumseagreen", 0x3CB371 }, { "mediumslateblue", 0x7B68EE },
    { "mediumspringgreen", 0x00FA9A }, { "mediumturquoise", 0x48D1CC }, { "mediumvioletred", 0xC71585 },
    { "midnightblue", 0x191970 }, { "mintcream", 0xF5FFFA }, { "mistyrose", 0xFFE4E1 },
    { "moccasin", 0xFFE4B5 }, { "navajowhite", 0xFFDEAD }, { "navy", 0x000080 },
    { "oldlace", 0xFDF5E6 }, { "olive", 0x808000 }, { "olivedrab", 0x6B8E23 },
    { "orange", 0xFFA500 }, { "orangered", 0xFF4500 }, { "orchid", 0xDA70D6 },
    { "palegoldenrod", 0xEEE8AA }, { "palegreen", 0x98FB98 }, { "paleturquoise", 0xAFEEEE },
    { "palevioletred", 0xDB7093 }, { "papayawhip", 0xFFEFD5 }, { "peachpuff", 0xFFDAB9 },
    { "peru", 0xCD853F }, { "pink", 0xFFC0CB }, { "plum", 0xDDA0DD },
    { "powderblue", 0xB0E0E6 }, { "purple", 0x800080 }, { "rebeccapurple", 0x663399 },
    { "red", 0xFF0000 }, { "rosybrown", 0xBC8F8F }, { "royalblue", 0x4169E1 },
    { "saddlebrown", 0x8B4513 }, { "salmon", 0xFA8072 }, { "sandybrown", 0xF4A460 },
    { "seagreen", 0x2E8B57 }, { "seashell", 0xFFF5EE }, { "sienna", 0xA0522D },
    { "silver", 0xC0C0C0 }, { "skyblue", 0x87CEEB }, { "slateblue", 0x6A5ACD },
    { "slategray", 0x708090 }, { "slategrey", 0x708090 }, { "snow", 0xFFFAFA },
    { "springgreen", 0x00FF7F }, { "steelblue", 0x4682B4 }, { "tan", 0xD2B48C },
    { "teal", 0x008080 }, { "thistle", 0xD8BFD8 }, { "tomato", 0xFF6347 },
    { "turquoise", 0x40E0D0 }, { "violet", 0xEE82EE }, { "wheat", 0xF5DEB3 },
    { "white", 0xFFFFFF }, { "whitesmoke", 0xF5F5F5 }, { "yellow", 0xFFFF00 },
    { "yellowgreen", 0x9ACD32 },
};
static_assert(sizeof(kNamed) / sizeof(kNamed[0]) == 148, "CSS Color 4 names 148 colours");

uint32_t pack(int r, int g, int b, int a)
{
    auto c = [](int v) { return (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v); };
    return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}

int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// A paint. `none` is alpha 0; currentColor is black, which the tint the icon is
// drawn with replaces anyway.
uint32_t colour(const std::string& text, int line, const char* what)
{
    std::string t = trim(text);
    std::string low;
    for (char c : t) low += (char)tolower((unsigned char)c);

    if (low == "none" || low == "transparent")
        return 0;
    if (low == "currentcolor")
        return pack(0, 0, 0, 255);

    if (!t.empty() && t[0] == '#')
    {
        int v[8];
        const size_t n = t.size() - 1;
        for (size_t i = 0; i < n && i < 8; ++i)
            if ((v[i] = hexval(t[i + 1])) < 0)
                fail(line, std::string(what) + " '" + t + "' is not a colour");
        if (n == 3 || n == 4)
            return pack(v[0] * 17, v[1] * 17, v[2] * 17, n == 4 ? v[3] * 17 : 255);
        if (n == 6 || n == 8)
            return pack(v[0] * 16 + v[1], v[2] * 16 + v[3], v[4] * 16 + v[5],
                        n == 8 ? v[6] * 16 + v[7] : 255);
        fail(line, std::string(what) + " '" + t + "' is not a colour");
    }

    if (low.compare(0, 4, "rgb(") == 0 || low.compare(0, 5, "rgba(") == 0)
    {
        const size_t open = low.find('(');
        const size_t close = low.find(')');
        if (close == std::string::npos)
            fail(line, std::string(what) + " '" + t + "' is missing its ')'");
        Scan sc{ low.c_str() + open + 1, line };
        double ch[3];
        for (int i = 0; i < 3; ++i)
        {
            ch[i] = sc.number();
            sc.skip_space();
            if (*sc.p == '%')
            {
                ch[i] = ch[i] * 255.0 / 100.0;
                ++sc.p;
            }
        }
        double a = 1.0;
        sc.skip();
        if (*sc.p == '/') ++sc.p;
        if (sc.number_ahead())
        {
            a = sc.number();
            sc.skip_space();
            if (*sc.p == '%')
                a /= 100.0;
        }
        return pack((int)lround(ch[0]), (int)lround(ch[1]), (int)lround(ch[2]),
                    (int)lround(a * 255.0));
    }

    if (low.compare(0, 4, "url(") == 0)
        fail(line, std::string(what) + " refers to a gradient or pattern ('" + t +
                       "'), which an icon cannot use; give the shape a colour");

    for (const Named& n : kNamed)
        if (low == n.name)
            return pack((n.rgb >> 16) & 255, (n.rgb >> 8) & 255, n.rgb & 255, 255);

    fail(line, std::string(what) + " '" + t + "' is not a colour DIL knows");
}

Mat transform(const std::string& text, int line)
{
    Mat  m;
    Scan sc{ text.c_str(), line };
    for (;;)
    {
        sc.skip();
        if (!*sc.p)
            return m;
        const char* s = sc.p;
        while (isalpha((unsigned char)*sc.p)) ++sc.p;
        const std::string fn(s, sc.p);
        sc.skip_space();
        if (fn.empty() || *sc.p != '(')
            fail(line, "transform '" + trim(text) + "' cannot be read");
        ++sc.p;
        std::vector<double> a;
        while (sc.number_ahead())
            a.push_back(sc.number());
        sc.skip_space();
        if (*sc.p != ')')
            fail(line, "transform '" + trim(text) + "' is missing its ')'");
        ++sc.p;

        Mat t;
        auto need = [&](size_t lo, size_t hi) {
            if (a.size() < lo || a.size() > hi)
                fail(line, fn + "() in a transform takes a different number of arguments");
        };
        if (fn == "translate")
        {
            need(1, 2);
            t.e = a[0];
            t.f = a.size() > 1 ? a[1] : 0.0;
        }
        else if (fn == "scale")
        {
            need(1, 2);
            t.a = a[0];
            t.d = a.size() > 1 ? a[1] : a[0];
        }
        else if (fn == "rotate")
        {
            need(1, 3);
            const double r = a[0] * M_PI / 180.0;
            t.a = cos(r); t.b = sin(r); t.c = -sin(r); t.d = cos(r);
            if (a.size() == 3)
            {
                Mat to;   to.e = a[1];  to.f = a[2];
                Mat back; back.e = -a[1]; back.f = -a[2];
                t = to * t * back;
            }
        }
        else if (fn == "skewX")
        {
            need(1, 1);
            t.c = tan(a[0] * M_PI / 180.0);
        }
        else if (fn == "skewY")
        {
            need(1, 1);
            t.b = tan(a[0] * M_PI / 180.0);
        }
        else if (fn == "matrix")
        {
            need(6, 6);
            t.a = a[0]; t.b = a[1]; t.c = a[2]; t.d = a[3]; t.e = a[4]; t.f = a[5];
        }
        else
            fail(line, "'" + fn + "' is not a transform");

        m = m * t;   // written left to right, so each one is applied before those before it
    }
}

//-----------------------------------------------------------------------------
// Style
//-----------------------------------------------------------------------------

struct Style
{
    uint32_t fill         = pack(0, 0, 0, 255);
    uint32_t stroke       = 0;
    double   stroke_width = 1.0;
    double   miter        = 4.0;
    uint8_t  cap          = 0;
    uint8_t  join         = 0;
    bool     even_odd     = false;
    double   fill_opacity = 1.0, stroke_opacity = 1.0, opacity = 1.0;
    // Inherited, and a child may say visible inside a hidden group (dilc
    // review 2026-10-21c #5); only display: none cuts what is inside.
    bool     visible      = true;
};

const char* const kStyleProps[] = {
    "fill", "stroke", "stroke-width", "stroke-linecap", "stroke-linejoin", "stroke-miterlimit",
    "fill-rule", "fill-opacity", "stroke-opacity", "opacity", "display", "visibility",
    "stroke-dasharray", "clip-path", "mask", "filter", "vector-effect", "fill-rule",
    "marker", "marker-start", "marker-mid", "marker-end", "paint-order",
};

// `name: value; ...` into `out`, a later one winning; one marked `!important`
// goes into `imp` instead, which the cascade lays over everything else (dilc
// review 2026-10-21d #5: it beats the style attribute).
void declarations(const std::string& st, std::map<std::string, std::string>& out,
                  std::map<std::string, std::string>& imp)
{
    size_t i = 0;
    while (i < st.size())
    {
        size_t semi = st.find(';', i);
        if (semi == std::string::npos)
            semi = st.size();
        const std::string decl  = st.substr(i, semi - i);
        const size_t      colon = decl.find(':');
        if (colon != std::string::npos)
        {
            std::string  v    = trim(decl.substr(colon + 1));
            const size_t bang = v.rfind('!');
            const bool   important = bang != std::string::npos && trim(v.substr(bang + 1)) == "important";
            if (important)
                v = trim(v.substr(0, bang));
            (important ? imp : out)[trim(decl.substr(0, colon))] = v;
        }
        i = semi + 1;
    }
}

// A <style>'s rules, as an exported icon writes them (dilc review 2026-10-21c
// #3, user's decision): a selector is `.class`, `#id`, an element name, `*`,
// or an element name with classes (`path.st0`); a comma lists several. A
// combinator, an attribute or pseudo-class selector, or an @-rule other than
// @charset/@namespace is refused: the icon would draw wrong without a word.
struct Rule
{
    std::string                        tag;       // "" for any
    std::string                        id;
    std::vector<std::string>           classes;
    int                                specificity = 0;
    int                                order       = 0;
    std::map<std::string, std::string> decls;
    std::map<std::string, std::string> important;
};

struct Sheet
{
    std::vector<Rule> rules;
};

bool css_ident_char(char c)
{
    return isalnum((unsigned char)c) || c == '-' || c == '_';
}

Rule selector(const std::string& sel_in, int line)
{
    const std::string sel = trim(sel_in);
    Rule r;
    size_t i = 0;
    auto ident = [&]() {
        const size_t from = i;
        while (i < sel.size() && css_ident_char(sel[i]))
            ++i;
        if (i == from)
            fail(line, "the <style> selector '" + sel + "' is not one DIL reads; write .class, #id, an "
                       "element name, or an element name with classes");
        return sel.substr(from, i - from);
    };
    if (sel.empty())
        fail(line, "an empty selector in <style>");
    if (sel[0] == '*')
        ++i;
    else if (sel[0] != '.' && sel[0] != '#')
        r.tag = ident();
    while (i < sel.size())
    {
        const char c = sel[i++];
        if (c == '.')
            r.classes.push_back(ident());
        else if (c == '#' && r.id.empty())
            r.id = ident();
        else
            fail(line, "the <style> selector '" + sel + "' uses '" + std::string(1, c) + "', which DIL does "
                       "not read in an icon (no combinators, attribute or pseudo-class selectors); "
                       "put the colours on the shapes, or give them a class");
    }
    r.specificity = (r.id.empty() ? 0 : 100) + 10 * (int)r.classes.size() + (r.tag.empty() ? 0 : 1);
    return r;
}

void read_sheet(const std::string& css_in, int line, Sheet& sheet)
{
    // Comments out first.
    std::string css;
    for (size_t i = 0; i < css_in.size(); ++i)
    {
        if (css_in.compare(i, 2, "/*") == 0)
        {
            const size_t e = css_in.find("*/", i + 2);
            if (e == std::string::npos)
                fail(line, "an unterminated comment in <style>");
            i = e + 1;
            continue;
        }
        css += css_in[i];
    }
    size_t i = 0;
    for (;;)
    {
        while (i < css.size() && isspace((unsigned char)css[i]))
            ++i;
        if (i >= css.size())
            return;
        if (css[i] == '@')
        {
            const size_t semi = css.find(';', i), brace = css.find('{', i);
            const std::string at = trim(css.substr(i, std::min(semi, brace) - i));
            if ((at.compare(0, 8, "@charset") == 0 || at.compare(0, 10, "@namespace") == 0) &&
                semi != std::string::npos && semi < brace)
            {
                i = semi + 1;
                continue;
            }
            fail(line, "'" + at.substr(0, at.find(' ')) + "' in <style> is not supported in an icon");
        }
        const size_t open = css.find('{', i);
        if (open == std::string::npos)
            fail(line, "a rule in <style> has no '{'");
        const size_t close = css.find('}', open);
        if (close == std::string::npos)
            fail(line, "a rule in <style> has no '}'");
        std::map<std::string, std::string> decls, important;
        declarations(css.substr(open + 1, close - open - 1), decls, important);
        const std::string sels = css.substr(i, open - i);
        size_t s = 0;
        for (;;)
        {
            size_t comma = sels.find(',', s);
            if (comma == std::string::npos)
                comma = sels.size();
            Rule r  = selector(sels.substr(s, comma - s), line);
            r.order = (int)sheet.rules.size();
            r.decls     = decls;
            r.important = important;
            sheet.rules.push_back(std::move(r));
            if (comma >= sels.size())
                break;
            s = comma + 1;
        }
        i = close + 1;
    }
}

bool matches(const Rule& r, const Node& n)
{
    if (!r.tag.empty() && r.tag != n.name)
        return false;
    if (!r.id.empty())
    {
        const std::string* id = n.attr("id");
        if (!id || trim(*id) != r.id)
            return false;
    }
    if (!r.classes.empty())
    {
        const std::string* cl = n.attr("class");
        if (!cl)
            return false;
        std::vector<std::string> has;
        for (const char* p = cl->c_str(); *p;)
        {
            while (*p && isspace((unsigned char)*p)) ++p;
            const char* b = p;
            while (*p && !isspace((unsigned char)*p)) ++p;
            if (p > b)
                has.emplace_back(b, p);
        }
        for (const std::string& want : r.classes)
            if (std::find(has.begin(), has.end(), want) == has.end())
                return false;
    }
    return true;
}

// An element's presentation attributes, then the <style> rules that match it
// (by specificity, then order), then its `style`; then, over all of those, the
// `!important` declarations of the rules and then of the `style`: CSS's
// cascade (dilc review 2026-10-21d #5).
std::map<std::string, std::string> presentation(const Node& n, const Sheet* sheet)
{
    std::map<std::string, std::string> out;
    for (const char* p : kStyleProps)
        if (const std::string* v = n.attr(p))
            out[p] = *v;

    std::vector<const Rule*> hit;
    if (sheet)
    {
        for (const Rule& r : sheet->rules)
            if (matches(r, n))
                hit.push_back(&r);
        std::stable_sort(hit.begin(), hit.end(), [](const Rule* a, const Rule* b) {
            return a->specificity != b->specificity ? a->specificity < b->specificity : a->order < b->order;
        });
        for (const Rule* r : hit)
            for (const auto& d : r->decls)
                out[d.first] = d.second;
    }

    std::map<std::string, std::string> style_imp;
    if (const std::string* st = n.attr("style"))
        declarations(*st, out, style_imp);
    for (const Rule* r : hit)
        for (const auto& d : r->important)
            out[d.first] = d.second;
    for (const auto& d : style_imp)
        out[d.first] = d.second;
    return out;
}

double fraction(const std::string& text, int line, const char* what)
{
    const std::string t = trim(text);
    char*             end = nullptr;
    double            v   = strtod(t.c_str(), &end);
    if (end == t.c_str())
        fail(line, std::string(what) + " '" + t + "' is not a number");
    if (*end == '%')
        v /= 100.0;
    return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

// Applies an element's settings to what it inherited. Returns false when it,
// and so what is inside it, is not drawn.
bool apply_style(const Node& n, Style& st, const Sheet* sheet)
{
    const std::map<std::string, std::string> p = presentation(n, sheet);
    auto has = [&](const char* k) { return p.find(k) != p.end(); };
    auto get = [&](const char* k) -> const std::string& { return p.find(k)->second; };

    if (has("display") && trim(get("display")) == "none")
        return false;
    if (has("visibility"))
    {
        const std::string v = trim(get("visibility"));
        if (v == "hidden" || v == "collapse")
            st.visible = false;
        else if (v == "visible")
            st.visible = true;
    }

    // CSS's `transform` property (a <style> rule's or style="") was ignored
    // without a word; the attribute is what DIL reads (dilc review 2026-10-21d
    // #4). presentation() takes `transform` from CSS only.
    if (has("transform") && trim(get("transform")) != "none")
        fail(n.line, "a CSS transform (in <style> or style=\"\") is not read in an icon; write it as the "
                     "element's transform attribute, as in transform=\"rotate(45)\"");

    if (has("clip-path") && trim(get("clip-path")) != "none")
        fail(n.line, "clip-path is not supported in an icon; draw the shape already cut");
    if (has("mask") && trim(get("mask")) != "none")
        fail(n.line, "mask is not supported in an icon");
    if (has("filter") && trim(get("filter")) != "none")
        fail(n.line, "filter is not supported in an icon");
    if (has("stroke-dasharray") && trim(get("stroke-dasharray")) != "none")
        fail(n.line, "dashed strokes are not supported in an icon; draw the dashes as shapes");
    // Markers (arrowheads) and a stroke painted under the fill vanished
    // silently (dilc review 2026-10-19 T-11): refused like the rest.
    for (const char* mk : { "marker", "marker-start", "marker-mid", "marker-end" })
        if (has(mk) && trim(get(mk)) != "none")
            fail(n.line, std::string(mk) + " is not supported in an icon; draw the arrowhead as a shape");
    if (has("paint-order"))
    {
        const std::string v = trim(get("paint-order"));
        if (v != "normal" && v.compare(0, 4, "fill") != 0)
            fail(n.line, "paint-order '" + v + "' (the stroke under the fill) is not supported in an icon; "
                         "draw the stroke as a shape beneath");
    }

    if (has("fill"))         st.fill   = colour(get("fill"), n.line, "fill");
    if (has("stroke"))       st.stroke = colour(get("stroke"), n.line, "stroke");
    if (has("stroke-width")) st.stroke_width = length(get("stroke-width"), n.line, "stroke-width");
    if (has("stroke-miterlimit"))
        st.miter = strtod(get("stroke-miterlimit").c_str(), nullptr);
    if (has("stroke-linecap"))
    {
        const std::string v = trim(get("stroke-linecap"));
        if (v == "butt") st.cap = 0;
        else if (v == "square") st.cap = 1;
        else if (v == "round") st.cap = 2;
        else fail(n.line, "stroke-linecap '" + v + "' is not butt, round or square");
    }
    if (has("stroke-linejoin"))
    {
        const std::string v = trim(get("stroke-linejoin"));
        if (v == "miter" || v == "miter-clip") st.join = 0;
        else if (v == "bevel") st.join = 1;
        else if (v == "round") st.join = 2;
        else fail(n.line, "stroke-linejoin '" + v + "' is not miter, round or bevel");
    }
    if (has("fill-rule"))
    {
        const std::string v = trim(get("fill-rule"));
        if (v == "evenodd") st.even_odd = true;
        else if (v == "nonzero") st.even_odd = false;
        else fail(n.line, "fill-rule '" + v + "' is not nonzero or evenodd");
    }
    if (has("fill-opacity"))   st.fill_opacity   = fraction(get("fill-opacity"), n.line, "fill-opacity");
    if (has("stroke-opacity")) st.stroke_opacity = fraction(get("stroke-opacity"), n.line, "stroke-opacity");
    if (has("opacity"))        st.opacity        = st.opacity * fraction(get("opacity"), n.line, "opacity");
    return true;
}

uint32_t with_opacity(uint32_t col, double o)
{
    const uint32_t a = (uint32_t)lround((double)(col >> 24) * o);
    return (col & 0x00FFFFFFu) | (a << 24);
}

//-----------------------------------------------------------------------------
// Shapes
//-----------------------------------------------------------------------------

// Builds one path in absolute coordinates, transformed as it goes. Everything
// SVG can say about a shape reduces to the four calls at the top.
class Builder
{
public:
    Builder(SvgPath& out, const Mat& m) : out_(out), m_(m) {}

    void move(double x, double y)
    {
        out_.ops.push_back(0);
        put(x, y);
        cx_ = sx_ = x;
        cy_ = sy_ = y;
        need_move_ = false;
    }
    void line(double x, double y)
    {
        restart();
        out_.ops.push_back(1);
        put(x, y);
        cx_ = x;
        cy_ = y;
    }
    void cubic(double x1, double y1, double x2, double y2, double x, double y)
    {
        restart();
        out_.ops.push_back(2);
        put(x1, y1);
        put(x2, y2);
        put(x, y);
        cx_ = x;
        cy_ = y;
    }
    void close()
    {
        if (out_.ops.empty() || need_move_)
            return;
        out_.ops.push_back(3);
        cx_        = sx_;
        cy_        = sy_;
        need_move_ = true;   // a drawing command with no moveto begins where this began
    }

    double x() const { return cx_; }
    double y() const { return cy_; }
    double start_x() const { return sx_; }
    double start_y() const { return sy_; }

    void quad(double x1, double y1, double x, double y)
    {
        const double x0 = cx_, y0 = cy_;
        cubic(x0 + 2.0 / 3.0 * (x1 - x0), y0 + 2.0 / 3.0 * (y1 - y0),
              x + 2.0 / 3.0 * (x1 - x), y + 2.0 / 3.0 * (y1 - y), x, y);
    }

    // An elliptical arc from the current point (SVG 1.1, F.6.5), as cubics.
    void arc(double rx, double ry, double phi_deg, bool large, bool sweep, double x, double y)
    {
        const double x1 = cx_, y1 = cy_;
        if (x1 == x && y1 == y)
            return;
        rx = fabs(rx);
        ry = fabs(ry);
        if (rx == 0.0 || ry == 0.0)
        {
            line(x, y);
            return;
        }

        const double phi = phi_deg * M_PI / 180.0;
        const double cp = cos(phi), sp = sin(phi);
        const double dx2 = (x1 - x) / 2.0, dy2 = (y1 - y) / 2.0;
        const double x1p = cp * dx2 + sp * dy2;
        const double y1p = -sp * dx2 + cp * dy2;

        const double lambda = x1p * x1p / (rx * rx) + y1p * y1p / (ry * ry);
        if (lambda > 1.0)
        {
            rx *= sqrt(lambda);
            ry *= sqrt(lambda);
        }

        const double num  = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
        const double den  = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
        double       coef = den == 0.0 ? 0.0 : sqrt(fmax(0.0, num / den));
        if (large == sweep)
            coef = -coef;
        const double cxp = coef * (rx * y1p / ry);
        const double cyp = coef * (-ry * x1p / rx);
        const double cx  = cp * cxp - sp * cyp + (x1 + x) / 2.0;
        const double cy  = sp * cxp + cp * cyp + (y1 + y) / 2.0;

        auto angle = [](double ux, double uy, double vx, double vy) {
            const double a = atan2(ux * vy - uy * vx, ux * vx + uy * vy);
            return a;
        };
        const double theta1 = angle(1.0, 0.0, (x1p - cxp) / rx, (y1p - cyp) / ry);
        double dtheta = angle((x1p - cxp) / rx, (y1p - cyp) / ry,
                              (-x1p - cxp) / rx, (-y1p - cyp) / ry);
        if (!sweep && dtheta > 0.0) dtheta -= 2.0 * M_PI;
        if (sweep && dtheta < 0.0)  dtheta += 2.0 * M_PI;

        // At least one segment: a sub-nanoradian sweep would otherwise make
        // n = 0, divide by it, and never land on the endpoint.
        const int    n     = std::max(1, (int)ceil(fabs(dtheta) / (M_PI / 2.0) - 1e-9));
        const double delta = dtheta / n;
        const double t     = 4.0 / 3.0 * tan(delta / 4.0);

        auto map = [&](double ux, double uy, double& ox, double& oy) {
            ox = cx + rx * cp * ux - ry * sp * uy;
            oy = cy + rx * sp * ux + ry * cp * uy;
        };
        for (int i = 0; i < n; ++i)
        {
            const double a1 = theta1 + i * delta, a2 = a1 + delta;
            double c1x, c1y, c2x, c2y, ex, ey;
            map(cos(a1) - t * sin(a1), sin(a1) + t * cos(a1), c1x, c1y);
            map(cos(a2) + t * sin(a2), sin(a2) - t * cos(a2), c2x, c2y);
            if (i == n - 1)
            {
                ex = x;
                ey = y;
            }
            else
                map(cos(a2), sin(a2), ex, ey);
            cubic(c1x, c1y, c2x, c2y, ex, ey);
        }
    }

private:
    void restart()
    {
        if (need_move_)
            move(cx_, cy_);
    }
    void put(double x, double y)
    {
        double ox, oy;
        m_.apply(x, y, ox, oy);
        out_.pts.push_back((float)ox);
        out_.pts.push_back((float)oy);
    }

    SvgPath&  out_;
    Mat       m_;
    double    cx_ = 0, cy_ = 0, sx_ = 0, sy_ = 0;
    bool      need_move_ = false;
};

// The `d` of a path.
void path_data(const std::string& d, Builder& b, int line)
{
    Scan   sc{ d.c_str(), line };
    char   cmd = 0;
    double lcx = 0, lcy = 0;   // the last control point, for S and T
    char   prev = 0;

    for (;;)
    {
        sc.skip();
        if (!*sc.p)
            return;

        if (isalpha((unsigned char)*sc.p))
            cmd = *sc.p++;
        else if (!cmd)
            fail(line, "path data has to begin with a command");
        else if (cmd == 'M') cmd = 'L';   // more pairs after a moveto are linetos
        else if (cmd == 'm') cmd = 'l';
        else if (cmd == 'Z' || cmd == 'z')
            fail(line, "a number follows a closepath in the path data");

        const bool   rel = islower((unsigned char)cmd) != 0;
        const double ox  = rel ? b.x() : 0.0, oy = rel ? b.y() : 0.0;

        switch (cmd)
        {
        case 'M': case 'm':
        {
            const double x = sc.number() + ox, y = sc.number() + oy;
            b.move(x, y);
            break;
        }
        case 'L': case 'l':
        {
            const double x = sc.number() + ox, y = sc.number() + oy;
            b.line(x, y);
            break;
        }
        case 'H': case 'h':
            b.line(sc.number() + ox, b.y());
            break;
        case 'V': case 'v':
            b.line(b.x(), sc.number() + oy);
            break;
        case 'C': case 'c':
        {
            const double x1 = sc.number() + ox, y1 = sc.number() + oy;
            const double x2 = sc.number() + ox, y2 = sc.number() + oy;
            const double x  = sc.number() + ox, y  = sc.number() + oy;
            b.cubic(x1, y1, x2, y2, x, y);
            lcx = x2;
            lcy = y2;
            break;
        }
        case 'S': case 's':
        {
            const bool   after = prev == 'C' || prev == 'S';
            const double x1 = after ? 2 * b.x() - lcx : b.x();
            const double y1 = after ? 2 * b.y() - lcy : b.y();
            const double x2 = sc.number() + ox, y2 = sc.number() + oy;
            const double x  = sc.number() + ox, y  = sc.number() + oy;
            b.cubic(x1, y1, x2, y2, x, y);
            lcx = x2;
            lcy = y2;
            break;
        }
        case 'Q': case 'q':
        {
            const double x1 = sc.number() + ox, y1 = sc.number() + oy;
            const double x  = sc.number() + ox, y  = sc.number() + oy;
            b.quad(x1, y1, x, y);
            lcx = x1;
            lcy = y1;
            break;
        }
        case 'T': case 't':
        {
            const bool   after = prev == 'Q' || prev == 'T';
            const double x1 = after ? 2 * b.x() - lcx : b.x();
            const double y1 = after ? 2 * b.y() - lcy : b.y();
            const double x  = sc.number() + ox, y = sc.number() + oy;
            b.quad(x1, y1, x, y);
            lcx = x1;
            lcy = y1;
            break;
        }
        case 'A': case 'a':
        {
            const double rx = sc.number(), ry = sc.number(), rot = sc.number();
            const bool   large = sc.flag(), sweep = sc.flag();
            const double x = sc.number() + ox, y = sc.number() + oy;
            b.arc(rx, ry, rot, large, sweep, x, y);
            break;
        }
        case 'Z': case 'z':
            b.close();
            break;
        default:
            fail(line, std::string("'") + cmd + "' is not a path command");
        }
        prev = (char)toupper((unsigned char)cmd);
    }
}

//-----------------------------------------------------------------------------
// The tree
//-----------------------------------------------------------------------------

class Compiler
{
public:
    Compiler(SvgIcon& out) : out_(out) {}

    void root(const Node& n)
    {
        if (n.foreign)
            fail(n.line, "the file's root is <" + n.prefix + ":" + n.name + ">, and '" + n.prefix +
                             "' is not bound to SVG's namespace; write <svg xmlns=\"http://www.w3.org/2000/svg\">");
        if (n.name != "svg")
            fail(n.line, "the file's root is <" + n.name + ">, not <svg>");

        double w = 0, h = 0;
        if (const std::string* v = n.attr("width"))
            if (v->find('%') == std::string::npos)
                w = length(*v, n.line, "width");
        if (const std::string* v = n.attr("height"))
            if (v->find('%') == std::string::npos)
                h = length(*v, n.line, "height");

        if (const std::string* vb = n.attr("viewBox"))
        {
            Scan sc{ vb->c_str(), n.line };
            const double x = sc.number(), y = sc.number(), vw = sc.number(), vh = sc.number();
            if (vw <= 0 || vh <= 0)
                fail(n.line, "the viewBox has no area");
            out_.vb_x = (float)x;
            out_.vb_y = (float)y;
            out_.vb_w = (float)vw;
            out_.vb_h = (float)vh;
            if (w <= 0 && h <= 0) { w = vw; h = vh; }
            else if (w <= 0)      w = h * vw / vh;
            else if (h <= 0)      h = w * vh / vw;
        }
        else
        {
            if (w <= 0 || h <= 0)
                fail(n.line, "the <svg> has neither a viewBox nor a width and a height");
            out_.vb_w = (float)w;
            out_.vb_h = (float)h;
        }
        out_.width  = (float)w;
        out_.height = (float)h;

        // Every <style> in the file, wherever it is (most often in <defs>),
        // before anything is drawn: a rule applies to shapes above it too.
        collect_sheets(n);

        Style st;
        Mat   m;
        if (!apply_style(n, st, &sheet_))
            return;
        // SVG 2 lets the root <svg> carry a transform too, applied inside its
        // viewBox like a <g>'s; it was ignored silently (dilc review 2026-10-19).
        if (const std::string* tr = n.attr("transform"))
            m = transform(*tr, n.line);
        children(n, st, m, 0);
    }

private:
    SvgIcon& out_;
    Sheet    sheet_;

    void collect_sheets(const Node& n)
    {
        if (n.foreign)
            return;
        if (n.name == "style")
        {
            if (const std::string* ty = n.attr("type"))
                if (trim(*ty) != "text/css" && !trim(*ty).empty())
                    fail(n.line, "a <style> of type '" + trim(*ty) + "' is not CSS");
            read_sheet(n.text, n.line, sheet_);
            return;
        }
        for (const Node& k : n.kids)
            collect_sheets(k);
    }

    // Whether any of `n` would be drawn, `visible` being what it inherits:
    // display: none cuts it, visibility hides it until something inside says
    // visible.
    bool shows(const Node& n, bool visible) const
    {
        if (n.foreign)
            return false;
        const std::map<std::string, std::string> p = presentation(n, &sheet_);
        if (const auto d = p.find("display"); d != p.end() && trim(d->second) == "none")
            return false;
        if (const auto v = p.find("visibility"); v != p.end())
        {
            const std::string w = trim(v->second);
            if (w == "hidden" || w == "collapse")
                visible = false;
            else if (w == "visible")
                visible = true;
        }
        if (visible)
            return true;
        for (const Node& k : n.kids)
            if (shows(k, visible))
                return true;
        return false;
    }

    void children(const Node& n, const Style& st, const Mat& m, int depth)
    {
        for (const Node& k : n.kids)
            node(k, st, m, depth + 1);
    }

    void node(const Node& n, Style st, Mat m, int depth)
    {
        if (n.foreign)
            return;   // an editor's own bookkeeping

        const std::string& t = n.name;
        // A <style> was read before drawing (collect_sheets()).
        if (t == "title" || t == "desc" || t == "metadata" || t == "defs" || t == "style")
            return;
        static const char* const kNo[] = { "use", "image", "text", "tspan", "linearGradient",
            "radialGradient", "pattern", "clipPath", "mask", "filter", "switch",
            "symbol", "marker", "foreignObject", "script", "a", "animate", "set" };
        for (const char* no : kNo)
            if (t == no)
            {
                // Nothing of it would be drawn -- hidden, and nothing inside
                // says visible -- so it is skipped, as before visibility was
                // inherited (dilc review 2026-10-21d #3).
                if (!shows(n, st.visible))
                    return;
                fail(n.line, "<" + t + "> is not supported in an icon; DIL compiles shapes, "
                                 "their colours and their strokes");
            }

        if (t != "svg" && t != "g" && t != "path" && t != "rect" && t != "circle" &&
            t != "ellipse" && t != "line" && t != "polyline" && t != "polygon")
            fail(n.line, "<" + t + "> is not an element DIL knows");
        if (t == "svg")
            fail(n.line, "an <svg> inside an <svg> is not supported");

        if (!apply_style(n, st, &sheet_))
            return;
        if (const std::string* tr = n.attr("transform"))
            m = m * transform(*tr, n.line);

        if (t == "g")
        {
            children(n, st, m, depth);
            return;
        }

        SvgPath p;
        Builder b(p, m);
        auto num = [&](const char* a, double dflt = 0.0) {
            const std::string* v = n.attr(a);
            return v ? length(*v, n.line, a) : dflt;
        };

        if (t == "path")
        {
            const std::string* d = n.attr("d");
            if (!d)
                return;
            path_data(*d, b, n.line);
        }
        else if (t == "rect")
        {
            const double x = num("x"), y = num("y"), w = num("width"), h = num("height");
            if (w <= 0 || h <= 0)
                return;
            double rx = n.attr("rx") ? num("rx") : -1.0, ry = n.attr("ry") ? num("ry") : -1.0;
            if (rx < 0 && ry < 0) rx = ry = 0;
            else if (rx < 0)      rx = ry;
            else if (ry < 0)      ry = rx;
            rx = fmin(rx, w / 2);
            ry = fmin(ry, h / 2);
            if (rx <= 0 || ry <= 0)
            {
                b.move(x, y);
                b.line(x + w, y);
                b.line(x + w, y + h);
                b.line(x, y + h);
                b.close();
            }
            else
            {
                b.move(x + rx, y);
                b.line(x + w - rx, y);
                b.arc(rx, ry, 0, false, true, x + w, y + ry);
                b.line(x + w, y + h - ry);
                b.arc(rx, ry, 0, false, true, x + w - rx, y + h);
                b.line(x + rx, y + h);
                b.arc(rx, ry, 0, false, true, x, y + h - ry);
                b.line(x, y + ry);
                b.arc(rx, ry, 0, false, true, x + rx, y);
                b.close();
            }
        }
        else if (t == "circle" || t == "ellipse")
        {
            const double cx = num("cx"), cy = num("cy");
            double rx, ry;
            if (t == "circle")
                rx = ry = num("r");
            else
            {
                rx = num("rx");
                ry = num("ry");
            }
            if (rx <= 0 || ry <= 0)
                return;
            b.move(cx + rx, cy);
            b.arc(rx, ry, 0, false, true, cx, cy + ry);
            b.arc(rx, ry, 0, false, true, cx - rx, cy);
            b.arc(rx, ry, 0, false, true, cx, cy - ry);
            b.arc(rx, ry, 0, false, true, cx + rx, cy);
            b.close();
        }
        else if (t == "line")
        {
            b.move(num("x1"), num("y1"));
            b.line(num("x2"), num("y2"));
        }
        else   // polyline, polygon
        {
            const std::string* pts = n.attr("points");
            if (!pts)
                return;
            Scan sc{ pts->c_str(), n.line };
            bool first = true;
            while (!sc.end())
            {
                const double x = sc.number(), y = sc.number();
                if (first)
                    b.move(x, y);
                else
                    b.line(x, y);
                first = false;
            }
            if (t == "polygon")
                b.close();
        }

        if (p.ops.empty() || !st.visible)
            return;

        p.fill         = with_opacity(st.fill, st.fill_opacity * st.opacity);
        p.stroke       = with_opacity(st.stroke, st.stroke_opacity * st.opacity);
        p.stroke_width = (float)(st.stroke_width * m.scale());
        p.miter_limit  = (float)(st.miter < 1.0 ? 1.0 : st.miter);
        p.cap          = st.cap;
        p.join         = st.join;
        p.even_odd     = st.even_odd ? 1 : 0;

        // A line has no inside, whatever its fill says.
        if (t == "line")
            p.fill = 0;

        const bool fills   = (p.fill >> 24) != 0;
        const bool strokes = (p.stroke >> 24) != 0 && p.stroke_width > 0.0f;
        if (fills || strokes)
            out_.paths.push_back(std::move(p));
    }
};

} // namespace

bool compile_svg(const std::string& text, SvgIcon& out, std::string& error)
{
    out = SvgIcon();
    try
    {
        Xml  xml(text);
        Node root = xml.parse();
        Compiler(out).root(root);
        if (out.paths.empty())
            fail(1, "nothing in the file is drawn");
        // dil::VectorIcon counts its shapes and each shape its commands in 16
        // bits: more wrote C++ that does not compile, far from the icon (dilc
        // review 2026-10-19 T-2).
        if (out.paths.size() > 65535)
            fail(1, "the icon has " + std::to_string(out.paths.size()) +
                        " shapes, more than the 65535 an icon may hold; simplify it");
        for (size_t i = 0; i < out.paths.size(); ++i)
            if (out.paths[i].ops.size() > 65535)
                fail(1, "shape " + std::to_string(i + 1) + " of the icon has " +
                            std::to_string(out.paths[i].ops.size()) +
                            " path commands, more than the 65535 a shape may hold; simplify it");
        // ...and a number that overflows to infinity (1e999) or comes out NaN
        // (inf - inf) was written as `inff` / `nan(ind)f` (T-8).
        const auto finite = [](float v) { return std::isfinite(v); };
        if (!finite(out.vb_x) || !finite(out.vb_y) || !finite(out.vb_w) || !finite(out.vb_h) ||
            !finite(out.width) || !finite(out.height))
            fail(1, "the icon's size or viewBox is not a finite number");
        for (size_t i = 0; i < out.paths.size(); ++i)
        {
            const SvgPath& p = out.paths[i];
            if (!finite(p.stroke_width) || !finite(p.miter_limit))
                fail(1, "shape " + std::to_string(i + 1) + "'s stroke width is not a finite number");
            for (const float v : p.pts)
                if (!finite(v))
                    fail(1, "shape " + std::to_string(i + 1) +
                                " has a point that is not a finite number (too large, or worked out from one)");
        }
        return true;
    }
    catch (const Failure& f)
    {
        error = "line " + std::to_string(f.line) + ": " + f.what;
        return false;
    }
}

//-----------------------------------------------------------------------------
// C++
//-----------------------------------------------------------------------------

std::string svg_ident(const std::string& name)
{
    std::string out;
    for (char c : name)
        out += isalnum((unsigned char)c) ? c : '_';
    return out;
}

namespace {

std::string cfloat(float v)
{
    char buf[40];
    // (nine digits: six do not give the float back -- 12.343146 was written 12.3431;
    // as cxx_float in dil_emit.cpp. Found porting icons to rdil, 2026-12-08)
    snprintf(buf, sizeof(buf), "%.9g", (double)v);
    std::string s = buf;
    if (s.find_first_of(".eEn") == std::string::npos)
        s += ".0";
    return s + "f";
}

std::string cstr(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + "\"";
}

} // namespace

void emit_svg_data(std::ostream& o, const std::string& ident, const std::string& name,
                   const SvgIcon& icon)
{
    o << "\n// " << name << " -- " << icon.paths.size() << " shape"
      << (icon.paths.size() == 1 ? "" : "s") << ", viewBox " << cfloat(icon.vb_x) << " "
      << cfloat(icon.vb_y) << " " << cfloat(icon.vb_w) << " " << cfloat(icon.vb_h) << "\n";

    for (size_t i = 0; i < icon.paths.size(); ++i)
    {
        const SvgPath& p = icon.paths[i];
        o << "const uint8_t kVecOps_" << ident << "_" << i << "[] = {";
        for (size_t k = 0; k < p.ops.size(); ++k)
            o << (int)p.ops[k] << (k + 1 < p.ops.size() ? "," : "");
        o << "};\n"
             "const float kVecPts_" << ident << "_" << i << "[] = {";
        for (size_t k = 0; k < p.pts.size(); ++k)
            o << (k % 12 == 0 ? "\n    " : " ") << cfloat(p.pts[k]) << ",";
        o << "\n};\n";
    }

    o << "const dil::VectorPath kVecPaths_" << ident << "[] = {\n";
    for (size_t i = 0; i < icon.paths.size(); ++i)
    {
        const SvgPath& p = icon.paths[i];
        char col[64];
        o << "    { kVecOps_" << ident << "_" << i << ", kVecPts_" << ident << "_" << i << ", "
          << p.ops.size() << ", ";
        snprintf(col, sizeof(col), "0x%08Xu, 0x%08Xu", (unsigned)p.fill, (unsigned)p.stroke);
        o << col << ", " << cfloat(p.stroke_width) << ", " << cfloat(p.miter_limit) << ", "
          << (int)p.cap << ", " << (int)p.join << ", " << (int)p.even_odd << " },\n";
    }
    o << "};\n"
         "const dil::VectorIcon kVec_" << ident << " = { " << cstr(name) << ", "
      << cfloat(icon.vb_x) << ", " << cfloat(icon.vb_y) << ", " << cfloat(icon.vb_w) << ", "
      << cfloat(icon.vb_h) << ", " << cfloat(icon.width) << ", " << cfloat(icon.height)
      << ", kVecPaths_" << ident << ", " << icon.paths.size() << " };\n";
}

void emit_svg_registry(std::ostream& o, const std::vector<SvgEntry>& icons)
{
    if (icons.empty())
        return;

    o << "\nnamespace {\n";
    std::vector<std::string> idents;
    for (size_t i = 0; i < icons.size(); ++i)
    {
        idents.push_back("i" + std::to_string(i) + "_" + svg_ident(icons[i].name));
        emit_svg_data(o, idents.back(), icons[i].name, icons[i].icon);
    }

    o << "\nconst dil::VectorIcon* const kVecList[] = {\n";
    for (const std::string& id : idents)
        o << "    &kVec_" << id << ",\n";
    o << "};\n"
         "\n// Static, so the icons are findable by name before any screen asks for one.\n"
         "const dil::VectorIconInstaller kVecInstall(kVecList, " << icons.size() << ");\n"
         "\n} // namespace\n";
}

} // namespace dilc
