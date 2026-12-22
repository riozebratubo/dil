// DIL - the rich-text subset: <b>, <i>, <font color size>, <br> and the usual
// entities, parsed into a plain string and the runs of look over it.
//
// Shared with dilc, which parses markup written as a literal at build time, so
// this file knows nothing of the rest of DIL -- no dil.h, no Color. See
// dil_rich.h.

#include "dil/runtime/dil_rich.h"

#include <stdlib.h>
#include <string.h>

namespace dil {
namespace rich {
namespace {

bool starts(const char* s, const char* end, const char* word)
{
    const size_t n = strlen(word);
    if ((size_t)(end - s) < n)
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        const char a = s[i], b = word[i];
        const char la = (a >= 'A' && a <= 'Z') ? (char)(a + 32) : a;
        const char lb = (b >= 'A' && b <= 'Z') ? (char)(b + 32) : b;
        if (la != lb)
            return false;
    }
    return true;
}

// 0xAABBGGRR, which is the layout every colour in DIL is packed in.
uint32_t packed(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r;
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// #rgb, #rrggbb and #aarrggbb, plus the handful of names markup actually uses.
bool parse_color(const std::string& s, uint32_t& out)
{
    if (!s.empty() && s[0] == '#')
    {
        const size_t n = s.size() - 1;
        uint32_t v[8];
        for (size_t i = 0; i < n && i < 8; ++i)
        {
            const int d = hex_digit(s[i + 1]);
            if (d < 0)
                return false;
            v[i] = (uint32_t)d;
        }
        if (n == 3)
        {
            out = packed((uint8_t)(v[0] * 17), (uint8_t)(v[1] * 17), (uint8_t)(v[2] * 17), 255);
            return true;
        }
        if (n == 6)
        {
            out = packed((uint8_t)(v[0] * 16 + v[1]), (uint8_t)(v[2] * 16 + v[3]),
                              (uint8_t)(v[4] * 16 + v[5]), 255);
            return true;
        }
        if (n == 8)
        {
            out = packed((uint8_t)(v[2] * 16 + v[3]), (uint8_t)(v[4] * 16 + v[5]),
                              (uint8_t)(v[6] * 16 + v[7]), (uint8_t)(v[0] * 16 + v[1]));
            return true;
        }
        return false;
    }

    struct Named { const char* name; uint8_t r, g, b; };
    static const Named kNames[] = {
        { "black", 0, 0, 0 },        { "white", 255, 255, 255 }, { "red", 255, 0, 0 },
        { "green", 0, 128, 0 },      { "blue", 0, 0, 255 },      { "gray", 128, 128, 128 },
        { "grey", 128, 128, 128 },   { "yellow", 255, 255, 0 },  { "orange", 255, 165, 0 },
        { "silver", 192, 192, 192 }, { "cyan", 0, 255, 255 },    { "magenta", 255, 0, 255 },
    };
    for (const Named& n : kNames)
        if (s == n.name)
        {
            out = packed(n.r, n.g, n.b, 255);
            return true;
        }
    return false;
}

void append_utf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80)
    {
        out += (char)cp;
    }
    else if (cp < 0x800)
    {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
    else if (cp <= 0x10FFFF)
    {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
    else
    {
        out += "\xEF\xBF\xBD";   // not a code point: U+FFFD
    }
}

// The look in force, which nesting pushes and popping restores.
struct Look
{
    int8_t bold   = -1;
    int8_t italic = -1;
    float  px     = 0.0f;
    uint32_t color = 0;
    bool   has_color = false;
    float  scale  = 0.0f;
    int16_t link  = -1;
    int8_t underline = -1;
    int8_t strike    = -1;

    bool plain() const
    {
        return bold < 0 && italic < 0 && px <= 0.0f && !has_color && scale <= 0.0f && link < 0 &&
               underline < 0 && strike < 0;
    }
};

inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// The next attribute of a tag from `a` on: name="value", name='value',
// name=value or a bare name, and `a` moved past it. Walked one attribute at a
// time, so a name is never found inside another (href in hreflang, color in
// bgcolor) or inside a quoted value.
bool next_attribute(const char*& a, const char* gt, const char*& name, size_t& name_len, std::string& value)
{
    while (a < gt && (is_space(*a) || *a == '/'))
        ++a;
    if (a >= gt)
        return false;
    name = a;
    while (a < gt && !is_space(*a) && *a != '=' && *a != '/')
        ++a;
    name_len = (size_t)(a - name);
    value.clear();
    const char* eq = a;
    while (eq < gt && is_space(*eq))
        ++eq;
    if (eq >= gt || *eq != '=')
        return true;   // a bare name
    ++eq;
    while (eq < gt && is_space(*eq))
        ++eq;
    char quote = 0;
    if (eq < gt && (*eq == '"' || *eq == '\''))
        quote = *eq++;
    const char* v = eq;
    while (v < gt && (quote ? *v != quote : !is_space(*v)))
        ++v;
    value.assign(eq, v);
    a = v < gt && quote ? v + 1 : v;
    return true;
}

bool is_name(const char* name, size_t len, const char* word)
{
    return strlen(word) == len && starts(name, name + len, word);
}

// One attribute's value inside a tag: name="value", name='value' or name=value.
bool attribute(const char* from, const char* gt, const char* want, std::string& value)
{
    const char* name;
    size_t      len;
    while (next_attribute(from, gt, name, len, value))
        if (is_name(name, len, want))
            return true;
    value.clear();
    return false;
}

// An address as written in an attribute, with the entities markup escapes it
// with turned back.
std::string unescape(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '&')
        {
            const size_t semi = s.find(';', i);
            if (semi != std::string::npos)
            {
                const std::string name = s.substr(i + 1, semi - i - 1);
                const char        c    = name == "amp" ? '&' : name == "lt" ? '<' : name == "gt" ? '>'
                                       : name == "quot" ? '"' : name == "apos" ? '\'' : 0;
                if (c)
                {
                    out += c;
                    i = semi;
                    continue;
                }
            }
        }
        out += s[i];
    }
    return out;
}

} // namespace

void parse(const char* begin, const char* end, std::string& out, std::vector<Run>& spans,
           std::vector<std::string>* links)
{
    out.clear();
    spans.clear();
    if (links)
        links->clear();
    if (!begin || begin >= end)
        return;

    // What each open tag changed, and which tag it was: a closing tag goes
    // back to before its own opening -- closing whatever was left open inside
    // it, as HTML does -- not to before whatever opened last ("<b><i>x</b>y"
    // left y bold), and one that closes nothing open is ignored (review
    // 2026-11-02h).
    struct Pushed
    {
        Look before;
        char kind;   // 'b' bold, 'i' italic, 'u', 's', 'f' font, 'a'
    };
    std::vector<Pushed> stack;
    // How many of each kind are open: a closing tag with none of its kind open
    // has nothing to look for. Without it every such tag walked the whole
    // stack, so n `<b>` and then n `</i>` -- text from somewhere else, shown
    // as rich text -- cost n * n (review 2026-11-16).
    uint32_t open_count[128] = {};
    Look now;
    size_t run_from = 0;
    auto open_tag = [&](char kind) {
        stack.push_back(Pushed{ now, kind });
        ++open_count[(unsigned char)kind & 127];
    };
    auto close_tag = [&](char kind) {
        if (open_count[(unsigned char)kind & 127] == 0)
            return;
        for (size_t j = stack.size(); j-- > 0;)
        {
            const char k = stack[j].kind;
            --open_count[(unsigned char)k & 127];   // closed with it, or it
            if (k == kind)
            {
                now = stack[j].before;
                stack.resize(j);
                return;
            }
        }
    };

    auto close_run = [&]() {
        if (out.size() > run_from && !now.plain())
        {
            Run s;
            s.from      = (uint32_t)run_from;
            s.to        = (uint32_t)out.size();
            s.bold      = now.bold;
            s.italic    = now.italic;
            s.px        = now.px;
            s.color     = now.color;
            s.has_color = now.has_color;
            s.scale     = now.scale;
            s.link      = now.link;
            s.underline = now.underline;
            s.strike    = now.strike;
            spans.push_back(s);
        }
        run_from = out.size();
    };

    const char* s        = begin;
    const char* next_gt  = nullptr;   // the first '>' at or after a '<' asked about, or `end`
    bool        gt_known = false;
    while (s < end)
    {
        if (*s == '&')
        {
            const char* semi = s + 1;
            while (semi < end && semi < s + 12 && *semi != ';')
                ++semi;
            if (semi < end && *semi == ';')
            {
                const std::string name(s + 1, semi);
                if (name == "amp")        out += '&';
                else if (name == "lt")    out += '<';
                else if (name == "gt")    out += '>';
                else if (name == "quot")  out += '"';
                else if (name == "apos")  out += '\'';
                else if (name == "nbsp")  out += "\xC2\xA0";   // U+00A0: no line break there
                else if (name.size() > 1 && name[0] == '#')
                {
                    // A character by number. What is no character -- NUL, a
                    // surrogate, past U+10FFFF, digits that overflow -- is
                    // U+FFFD, as HTML reads it; it went into the text as a NUL
                    // or as bytes that are not UTF-8.
                    const bool hex  = name[1] == 'x' || name[1] == 'X';
                    uint32_t   cp   = 0;
                    bool       bad  = false;
                    size_t     k    = hex ? 2 : 1;
                    const size_t first = k;
                    for (; k < name.size(); ++k)
                    {
                        const int d = hex ? hex_digit(name[k]) : (name[k] >= '0' && name[k] <= '9' ? name[k] - '0' : -1);
                        if (d < 0)
                            break;
                        cp = cp * (hex ? 16u : 10u) + (uint32_t)d;
                        if (cp > 0x10FFFF)
                            bad = true, cp = 0x10FFFF;
                    }
                    if (k == first || k != name.size())
                        out.append(s, semi + 1);   // not a number: left alone
                    else
                        append_utf8(out, bad || cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF) ? 0xFFFD : cp);
                }
                else
                {
                    out.append(s, semi + 1);   // not one we know: leave it alone
                }
                s = semi + 1;
                continue;
            }
            out += *s++;
            continue;
        }

        if (*s != '<')
        {
            out += *s++;
            continue;
        }

        // A tag. Everything up to the '>' -- markup DIL does not know is simply
        // dropped, which is what a subset has to do with the rest.
        // The next '>' found last stands while the parse has not passed it
        // (s only goes forward): searched afresh, text of '<' that never
        // close scanned the rest of the text once for each -- quadratic.
        const char* tag = s + 1;
        if (!gt_known || next_gt < tag)
        {
            next_gt = tag;
            while (next_gt < end && *next_gt != '>')
                ++next_gt;
            gt_known = true;
        }
        const char* gt = next_gt;
        if (gt >= end)
        {
            out += *s++;   // a '<' with no '>' after it is just a '<'
            continue;
        }

        const bool closing = tag < gt && *tag == '/';
        const char* name = closing ? tag + 1 : tag;

        // The tag's name is the word at the front of it; what follows is its
        // attributes, or nothing.
        const char* ne = name;
        while (ne < gt && ((*ne >= 'a' && *ne <= 'z') || (*ne >= 'A' && *ne <= 'Z') ||
                           (*ne >= '0' && *ne <= '9')))
            ++ne;
        std::string tag_name(name, ne);
        for (char& ch : tag_name)
            if (ch >= 'A' && ch <= 'Z')
                ch = (char)(ch + 32);

        // <b/> and the like open nothing (they close at once).
        // The '/' must stand alone: in <a href=http://x/> it ends the address.
        const bool self_closing = !closing && gt > tag && gt[-1] == '/' &&
                                  (gt - 1 == ne || is_space(gt[-2]) || gt[-2] == '"' || gt[-2] == '\'');

        if (tag_name == "br")
        {
            close_run();
            out += '\n';
            run_from = out.size();
        }
        else if (self_closing)
        {
            // An empty element of a kind that holds text: no text, no look.
        }
        else if (tag_name == "b" || tag_name == "strong")
        {
            close_run();
            if (closing) close_tag('b');
            else         { open_tag('b'); now.bold = 1; }
        }
        else if (tag_name == "i" || tag_name == "em")
        {
            close_run();
            if (closing) close_tag('i');
            else         { open_tag('i'); now.italic = 1; }
        }
        else if (tag_name == "u" || tag_name == "s" || tag_name == "del")
        {
            // StyledText: <u> underlines, <s> and <del> strike out.
            close_run();
            const char kind = tag_name == "u" ? 'u' : 's';
            if (closing) close_tag(kind);
            else
            {
                open_tag(kind);
                if (kind == 'u')
                    now.underline = 1;
                else
                    now.strike = 1;
            }
        }
        else if (tag_name == "font")
        {
            close_run();
            if (closing)
            {
                close_tag('f');
            }
            else
            {
                open_tag('f');
                // color="..." and size="...", in either order, quoted or not.
                const char* a = ne;
                const char* an;
                size_t      an_len;
                std::string value;
                while (next_attribute(a, gt, an, an_len, value))
                {
                    const bool is_color = is_name(an, an_len, "color");
                    if (!is_color && !is_name(an, an_len, "size"))
                        continue;
                    if (is_color)
                    {
                        uint32_t c = 0;
                        if (parse_color(value, c))
                        {
                            now.color     = c;
                            now.has_color = true;
                        }
                    }
                    // Deliberate departure from HTML's sizes (decided 2026-11-03, pinned
                    // by md-test): StyledText reads size on the HTML 1..7
                    // scale (3 = normal, 1 ~0.7x .. 7 ~2.4x; "+n"/"-n" step
                    // from 3; anything else ignored). DIL reads an absolute
                    // size as pixels and a relative one as fifths of the
                    // element's size, so <font size="16"> is 16 px here.
                    // Markup ported from elsewhere that uses 1..7 needs px.
                    else if (!value.empty() && (value[0] == '+' || value[0] == '-'))
                    {
                        // Relative: a step is a fifth of the element's size
                        // either way, floored at 0.2x.
                        const float step = (float)atof(value.c_str());
                        const float f    = 1.0f + 0.2f * step;
                        now.scale        = f > 0.2f ? f : 0.2f;
                    }
                    else
                    {
                        // Absolute: pixels, not the HTML 1..7 scale.
                        now.px = (float)atof(value.c_str());
                    }
                }
            }
        }
        else if (tag_name == "a")
        {
            close_run();
            if (closing)
            {
                close_tag('a');
            }
            else
            {
                open_tag('a');
                std::string href;
                attribute(ne, gt, "href", href);
                if (links)
                {
                    // A run holds its link in 16 bits: past that many, the
                    // text shows without being one rather than as another's.
                    if (links->size() < 32767)
                    {
                        links->push_back(unescape(href));
                        now.link = (int16_t)(links->size() - 1);
                    }
                }
                else
                {
                    now.link = 0;   // still a link to look at, with nowhere kept to go
                }
            }
        }
        // Anything else: dropped, tag and all.

        s = gt + 1;
    }

    close_run();
}


// Text.AutoText asks this: anything that would be read as a tag or an entity.
bool looks_like_markup(const char* begin, const char* end)
{
    for (const char* s = begin; s && s < end; ++s)
        if (*s == '<' || *s == '&')
            return true;
    return false;
}

} // namespace rich
} // namespace dil
