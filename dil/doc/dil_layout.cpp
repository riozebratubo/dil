// DIL - document layout. See dil_layout.h.
//
// Specs: CSS 2.1 sections 8 (the box model, collapsing margins), 9 and 10
// (block and line layout), 17.5 (tables), and CSS Fragmentation 3 (breaks,
// widows and orphans, repeated table headers).
//
// Where DIL differs, on purpose: padding counts only on lists and table cells;
// a word wider than the column is broken between characters; CSS line-height is
// not read (Options::line_height is the reader's setting, over every block);
// pictures are kept within the page.
#include "dil/doc/dil_layout.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>

#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_hyphen.h"
#include "dil/render/dil_linebreak.h"
#include "dil/runtime/dil_case.h"
#ifdef DIL_TEXT_HYPHEN
#include "dil/runtime/dil_i18n.h"
#endif

namespace dil {
namespace doc {
namespace layout {

namespace {

constexpr float kSlack = 0.01f;
constexpr float kUnbounded = 1.0e7f;
constexpr float kMost = 10000.0f;       // a length a book asks for, at most: some pages
constexpr int   kRetries = 4000;        // of boxes moved to stay whole, a document
constexpr int   kTables = 24;           // tables laid out inside one another; past it, their text only

int u16_units(char32_t c) { return c > 0xFFFF ? 2 : 1; }

bool element(const html::Node& n, const char* name)
{
    return n.kind == html::Kind::Element && n.ns == html::Ns::Html && n.name == name;
}

bool is_space(char32_t c)
{
    return c == ' ' || c == '\t' || c == 0x1680 || (c >= 0x2000 && c <= 0x200A && c != 0x2007) || c == 0x205F
        || c == 0x3000;
}

bool zero_width(char32_t c)
{
    return c == 0xAD || (c >= 0x200B && c <= 0x200F) || c == 0x2028 || c == 0x2060 || c == 0xFEFF;
}

bool preserves(css::WhiteSpace w) { return w == css::WhiteSpace::Pre || w == css::WhiteSpace::PreWrap; }
bool wraps(css::WhiteSpace w) { return w != css::WhiteSpace::Pre && w != css::WhiteSpace::NoWrap; }

float resolve(const css::Length& l, float of)
{
    const float v = l.is_auto ? 0.0f : l.percent ? l.value * of / 100.0f : l.value;
    return std::max(-kMost, std::min(v, kMost));
}

// A character of a block, measured, before it has a place.
struct Char
{
    char32_t cp = 0;
    float    advance = 0.0f;
    int      at = 0;
    int      look = 0;
    int      link = -1;
    int      picture = -1;
    float    height = 0.0f;     // a picture's
};

struct Broken
{
    int   from = 0, to = 0;     // into the characters
    float width = 0.0f;         // without trailing spaces
    bool  hyphen = false;
    bool  hard = false;         // the block's last line, or ends in a break
};

// A column's boxes: the elements around its blocks and tables.
struct Tree
{
    int node = -1;              // the element, or -1
    int block = -1, table = -1; // a leaf
    std::vector<Tree> children;
};

struct State
{
    size_t glyphs, lines, boxes, markers;
    float  y, plus, minus;
    int    page;
    bool   force;
    std::vector<int> unplaced;
};

struct Widths
{
    float min = 0.0f, max = 0.0f;
    void take(const Widths& w)
    {
        min = std::max(min, w.min);
        max = std::max(max, w.max);
    }
};

class Engine
{
public:
    Engine(const html::Dom& dom, const std::vector<css::Style>& styles, const flow::Flow& flow, const Options& o,
           const Pictures& pictures)
        : dom_(dom), styles_(styles), flow_(flow), o_(o), pictures_(pictures), look_of_(dom.nodes.size(), -1),
          paged_(o.page_h > 2.0f * o.margin + 1.0f), measured_(flow.tables.size()), is_measured_(flow.tables.size())
    {
        out_.blocks.resize(flow.blocks.size());
    }

    Result run()
    {
        y_ = o_.margin;
        const float left = o_.margin, right = std::max(left + 1.0f, o_.page_w - o_.margin);
        Tree root = tree(flow_.body, 0);
        children(root, left, right);
        flush_margin();
        out_.height = y_ + o_.margin;
        finish();
        return std::move(out_);
    }

private:
    const html::Dom& dom_;
    const std::vector<css::Style>& styles_;
    const flow::Flow& flow_;
    const Options& o_;
    const Pictures& pictures_;
    Result out_;
    std::vector<int> look_of_;
    const bool paged_;

    float y_ = 0.0f;                    // the bottom of what is placed
    float plus_ = 0.0f, minus_ = 0.0f;  // the margin waiting under it, collapsed
    int   page_ = 0;
    bool  force_ = false;               // a break asked for after what is placed
    bool  repeating_ = false;
    int   retries_ = kRetries;
    int   nesting_ = 0;                 // of tables, being laid out or measured
    std::vector<int> unplaced_;         // boxes opened, their top not yet known
    std::vector<Widths> measured_;
    std::vector<bool>   is_measured_;

    //-- pages ----------------------------------------------------------------

    float page_top(int p) const { return (float)p * o_.page_h + o_.margin; }
    float page_bottom(int p) const { return (float)(p + 1) * o_.page_h - o_.margin; }
    float page_room() const { return paged_ ? o_.page_h - 2.0f * o_.margin : kUnbounded; }
    int   page_at(float y) const { return paged_ ? std::max(0, (int)floorf((y + kSlack) / o_.page_h)) : 0; }
    float margin() const { return plus_ + minus_; }
    bool  at_top() const { return !paged_ || y_ <= page_top(page_) + kSlack; }
    bool  fits(float h) const { return !paged_ || y_ + margin() + h <= page_bottom(page_) + kSlack; }

    void add_margin(float m)
    {
        plus_ = std::max(plus_, m);
        minus_ = std::min(minus_, m);
    }

    // To the top of the next page; the margin at an unforced break is dropped.
    void break_page()
    {
        if (!paged_)
            return;
        int p = page_ + 1;
        while (page_top(p) < y_ - kSlack)
            ++p;
        page_ = p;
        y_ = page_top(p);
        plus_ = minus_ = 0.0f;
    }

    void forced_break()
    {
        force_ = false;
        plus_ = minus_ = 0.0f;
        if (!at_top())
            break_page();
    }

    void flush_margin()
    {
        y_ += margin();
        plus_ = minus_ = 0.0f;
    }

    // Room for `h` of something that is not split: the margin is used up, and
    // the boxes waiting for a top get theirs.
    float place(float h)
    {
        if (force_)
            forced_break();
        if (!fits(h) && !at_top())
            break_page();
        flush_margin();
        page_ = std::max(page_, page_at(y_));
        for (int b : unplaced_)
            out_.boxes[(size_t)b].y0 = y_;
        unplaced_.clear();
        return y_;
    }

    State save() const
    {
        return { out_.glyphs.size(), out_.lines.size(), out_.boxes.size(), out_.markers.size(),
                 y_, plus_, minus_, page_, force_, unplaced_ };
    }

    void restore(const State& s)
    {
        out_.glyphs.resize(s.glyphs);
        out_.lines.resize(s.lines);
        out_.boxes.resize(s.boxes);
        out_.markers.resize(s.markers);
        y_ = s.y;
        plus_ = s.plus;
        minus_ = s.minus;
        page_ = s.page;
        force_ = s.force;
        unplaced_ = s.unplaced;
    }

    //-- looks ----------------------------------------------------------------

    font::Selected face_of(const css::Style& s) const
    {
        std::string family = s.family.substr(0, s.family.find(','));
        if (family == "serif" || family == "sans-serif")
            family.clear();
        if (family.empty())
            family = o_.family;
        return font::select(family.empty() ? nullptr : family.c_str(), s.weight, s.italic);
    }

    int look(int node)
    {
        int& slot = look_of_[(size_t)node];
        if (slot >= 0)
            return slot;
        const css::Style& s = styles_[(size_t)node];
        const font::Selected sel = face_of(s);
        Look l;
        l.face = sel.face;
        l.bold = sel.fake_bold;
        l.slant = sel.fake_italic;
        l.px = std::max(1.0f, std::min(s.font_size, 1000.0f));
        l.small_caps = s.small_caps;
        l.visible = s.visible;
        l.color = s.color;
        l.lines = s.lines;
        l.white_space = s.white_space;
        l.transform = s.transform;
        l.letter_spacing = s.letter_spacing;
        l.word_spacing = s.word_spacing;
        // What the inline elements around the text add: a background, a shift.
        for (int i = node; i >= 0 && dom_[i].kind == html::Kind::Element; i = dom_[i].parent)
        {
            const css::Style& a = styles_[(size_t)i];
            if (a.display != css::Display::Inline)
                break;
            const int parent = dom_[i].parent;
            const float parent_px = parent >= 0 ? styles_[(size_t)parent].font_size : a.font_size;
            if (a.has_background && !l.has_background)
            {
                l.has_background = true;
                l.background = a.background;
            }
            if (a.valign == css::VAlign::Super)
                l.rise += parent_px / 3.0f;
            else if (a.valign == css::VAlign::Sub)
                l.rise -= parent_px / 5.0f;
            if (l.valign == css::VAlign::Baseline)
                l.valign = a.valign;
        }
        l.ascent = font::ascent(l.face, l.px);
        l.below = -font::descent(l.face, l.px) + font::line_gap(l.face, l.px);
        slot = (int)out_.looks.size();
        out_.looks.push_back(l);
        return slot;
    }

    //-- characters -----------------------------------------------------------

    // The size a picture is shown at, in a column `room` wide.
    bool picture_size(int node, float room, float& w, float& h) const
    {
        const html::Node& n = dom_[node];
        const css::Style& s = styles_[(size_t)node];
        const std::string* src = n.attr("src");
        float nw = 0.0f, nh = 0.0f;
        const bool known = src && pictures_.size && pictures_.size(*src, nw, nh) && nw > 0.0f && nh > 0.0f;
        const bool bounded = room < kUnbounded;
        const bool has_w = !s.width.is_auto && (!s.width.percent || bounded);
        const bool has_h = !s.height.is_auto && !s.height.percent;
        w = has_w ? resolve(s.width, room) : 0.0f;
        h = has_h ? resolve(s.height, 0.0f) : 0.0f;
        if (!has_w && !has_h)
        {
            if (!known)
                return false;
            w = nw;
            h = nh;
        }
        else if (!has_w)
            w = known ? h * nw / nh : h;
        else if (!has_h)
            h = known ? w * nh / nw : w;
        const float ratio = w > 0.0f ? h / w : 0.0f;
        if (!s.max_width.is_auto && (!s.max_width.percent || bounded))
        {
            const float most = resolve(s.max_width, room);
            if (w > most)
            {
                w = most;
                h = w * ratio;
            }
        }
        if (o_.scale_images && bounded && w > room)
        {
            w = room;
            h = w * ratio;
        }
        if (o_.scale_images && paged_ && h > page_room() && h > 0.0f)
        {
            w *= page_room() / h;
            h = page_room();
        }
        w = std::max(0.0f, std::min(w, kMost));
        h = std::max(0.0f, std::min(h, kMost));
        return true;
    }

    std::vector<Char> characters(const flow::Block& b, float room)
    {
        std::vector<Char> out;
        out.reserve(b.text.size());
        size_t run = 0, picture = 0;
        int look_now = look(b.node), link = -1;
        bool word_start = true;
        for (size_t i = 0; i < b.text.size(); ++i)
        {
            while (run < b.runs.size() && b.runs[run].at <= (int)i)
            {
                look_now = look(b.runs[run].node);
                link = b.runs[run].link;
                ++run;
            }
            const Look& l = out_.looks[(size_t)look_now];
            Char c;
            c.cp = b.text[i];
            c.at = (int)i;
            c.look = look_now;
            c.link = link;
            if (c.cp == flow::kPicture && picture < b.pictures.size())
            {
                c.picture = b.pictures[picture++];
                float w = 0.0f, h = 0.0f;
                if (picture_size(c.picture, room, w, h))
                {
                    c.advance = w;
                    c.height = h;
                }
                out.push_back(c);
                word_start = false;
                continue;
            }
            if (l.transform == css::Transform::Uppercase || (l.transform == css::Transform::Capitalize && word_start))
                c.cp = (char32_t)ucase::to_upper((uint32_t)c.cp);
            else if (l.transform == css::Transform::Lowercase)
                c.cp = (char32_t)ucase::to_lower((uint32_t)c.cp);
            word_start = is_space(c.cp) || c.cp == flow::kLineBreak || c.cp == 0xA0;
            if (!zero_width(c.cp))
            {
                char32_t shown = c.cp == '\t' ? (char32_t)' ' : c.cp;
                float px = l.px;
                if (l.small_caps)
                {
                    const char32_t up = (char32_t)ucase::to_upper((uint32_t)shown);
                    if (up != shown)
                    {
                        shown = up;
                        px *= 0.7f;
                    }
                }
                c.advance = font::advance(l.face, shown, px) + l.letter_spacing;
                if (l.bold)
                    c.advance += font::embolden_by(px, l.bold);
                if (c.cp == ' ' || c.cp == 0xA0)
                    c.advance += l.word_spacing;
            }
            out.push_back(c);
        }
        return out;
    }

    //-- lines ----------------------------------------------------------------

    // Where the lines of `chars` may or must end (UAX #14, and white-space).
    std::vector<uint8_t> opportunities(const std::vector<Char>& chars) const
    {
        std::vector<char32_t> cps(chars.size());
        for (size_t i = 0; i < chars.size(); ++i)
            cps[i] = chars[i].cp;
        std::vector<uint8_t> at(chars.size() + 1, linebreak::kNone);
        linebreak::breaks(cps.data(), cps.size(), at.data());
        for (size_t i = 1; i < chars.size(); ++i)
            if (at[i] == linebreak::kAllowed && !wraps(out_.looks[(size_t)chars[i - 1].look].white_space))
                at[i] = linebreak::kNone;
        return at;
    }

    float hyphen_width(const Char& c) const
    {
        const Look& l = out_.looks[(size_t)c.look];
        return font::advance(l.face, U'-', l.px);
    }

    float tab_advance(const Char& c, float x) const
    {
        const Look& l = out_.looks[(size_t)c.look];
        const float stop = 8.0f * font::advance(l.face, U' ', l.px);
        return stop > 0.0f ? stop - fmodf(x, stop) : 0.0f;
    }

    // Where the language's patterns let the word holding `i` break, as late as
    // still fits before `limit`; -1: nowhere. `x` holds each character's left.
    int hyphenation_break(const std::vector<Char>& chars, const std::vector<float>& x, int from, int i,
                          float limit) const
    {
#ifdef DIL_TEXT_HYPHEN
        const std::string language = o_.hyph_language.empty() ? i18n::current_language() : o_.hyph_language;
        const hyph::Patterns* p = hyph::find(language.c_str());
        if (!p)
            return -1;
        const auto letter = [](char32_t c) { return ucase::to_upper((uint32_t)c) != ucase::to_lower((uint32_t)c); };
        int a = i, b = i;
        while (a > from && letter(chars[(size_t)a - 1].cp))
            --a;
        while (b < (int)chars.size() && letter(chars[(size_t)b].cp))
            ++b;
        if (b - a < 4 || b - a > 100)
            return -1;
        std::vector<char32_t> word;
        for (int k = a; k < b; ++k)
            word.push_back(chars[(size_t)k].cp);
        std::vector<uint8_t> allowed(word.size() + 1);
        hyph::hyphenate(*p, word.data(), word.size(), allowed.data());
        for (int k = std::min(i, b - 1); k > a && k > from; --k)
            if (allowed[(size_t)(k - a)] && x[(size_t)k] + hyphen_width(chars[(size_t)k - 1]) <= limit)
                return k;
#else
        (void)chars;
        (void)x;
        (void)from;
        (void)i;
        (void)limit;
#endif
        return -1;
    }

    std::vector<Broken> break_lines(const std::vector<Char>& chars, float width, float indent) const
    {
        std::vector<Broken> out;
        const std::vector<uint8_t> at = opportunities(chars);
        const int n = (int)chars.size();
        std::vector<float> x((size_t)n + 1);
        int from = 0;
        while (from < n)
        {
            const float limit = width - (out.empty() ? indent : 0.0f) + kSlack;
            float pen = 0.0f, solid = 0.0f;
            int i = from, allowed = -1;
            float allowed_solid = 0.0f;
            bool hyphen = false, allowed_hyphen = false, hard = false;
            int to = n;
            float w = 0.0f;
            for (; i < n; ++i)
            {
                const Char& c = chars[(size_t)i];
                const Look& l = out_.looks[(size_t)c.look];
                x[(size_t)i] = pen;
                const float adv = c.cp == '\t' ? tab_advance(c, pen) : c.advance;
                const bool hangs = is_space(c.cp) || c.cp == flow::kLineBreak;
                if (!hangs && i > from && pen + adv > limit && wraps(l.white_space))
                {
                    int cut = -1;
                    if (o_.hyphenate)
                        cut = hyphenation_break(chars, x, from, i, limit);
                    if (cut > from && cut > allowed)
                    {
                        to = cut;
                        w = x[(size_t)cut];
                        hyphen = true;
                        break;
                    }
                    if (allowed > from)
                    {
                        to = allowed;
                        w = allowed_solid;
                        hyphen = allowed_hyphen;
                        break;
                    }
                    // One word wider than the column: between characters, but
                    // not before a mark that belongs to the one before.
                    const linebreak::Class k = linebreak::class_of(c.cp);
                    if (k != linebreak::CM && k != linebreak::ZWJ)
                    {
                        to = i;
                        w = solid;
                        break;
                    }
                }
                pen += adv;
                if (!hangs)
                    solid = pen;
                if (i + 1 < n && at[(size_t)i + 1] == linebreak::kMandatory)
                {
                    to = i + 1;
                    w = solid;
                    hard = true;
                    break;
                }
                if (i + 1 < n && at[(size_t)i + 1] == linebreak::kAllowed)
                {
                    const bool shy = c.cp == 0xAD;
                    const float need = shy ? solid + hyphen_width(c) : solid;
                    if (!shy || need <= limit)
                    {
                        allowed = i + 1;
                        allowed_solid = solid;
                        allowed_hyphen = shy;
                    }
                }
            }
            if (i == n)
            {
                to = n;
                w = solid;
                hard = true;
            }
            if (to <= from)
                to = from + 1;
            out.push_back({ from, to, w + (hyphen ? hyphen_width(chars[(size_t)to - 1]) : 0.0f), hyphen,
                            hard || to == n });
            from = to;
        }
        return out;
    }

    // The line's height and baseline (from its top), and its glyphs.
    Line make_line(int block, const std::vector<Char>& chars, const std::vector<int>& u16, const Broken& br,
                   float x0, float width,
                   float indent, css::Align align)
    {
        const flow::Block& b = flow_.blocks[(size_t)block];
        const Look strut = out_.looks[(size_t)look(b.node)];
        float above = strut.ascent, below = strut.below;
        for (int i = br.from; i < br.to; ++i)
        {
            const Char& c = chars[(size_t)i];
            const Look& l = out_.looks[(size_t)c.look];
            if (c.picture >= 0)
            {
                const css::VAlign v = styles_[(size_t)c.picture].valign;
                const float under = picture_drop(v, c.height, strut);
                above = std::max(above, c.height - under);
                below = std::max(below, under);
                continue;
            }
            above = std::max(above, l.ascent + l.rise);
            below = std::max(below, l.below - l.rise);
        }
        Line line;
        line.block = block;
        line.from = chars.empty() ? 0 : chars[(size_t)br.from].at;
        line.to = chars.empty() ? 0 : br.to < (int)chars.size() ? chars[(size_t)br.to].at : (int)b.text.size();
        line.start = u16[(size_t)line.from];
        line.len = u16[(size_t)line.to] - line.start;
        const float natural = ceilf(above + below - kSlack);
        line.h = std::max(0.0f, natural * o_.line_height);
        line.base = (line.h - (above + below)) * 0.5f + above;
        line.w = br.width;

        const float room = width - indent;
        float shift = indent, stretch = 0.0f;
        const float spare = room - br.width;
        if (align == css::Align::Right)
            shift += std::max(0.0f, spare);
        else if (align == css::Align::Center)
            shift += std::max(0.0f, spare * 0.5f);
        else if (align == css::Align::Justify && !br.hard && spare > 0.0f)
        {
            int last = br.to;
            while (last > br.from && is_space(chars[(size_t)last - 1].cp))
                --last;
            int spaces = 0;
            for (int i = br.from; i < last; ++i)
                spaces += chars[(size_t)i].cp == ' ' || chars[(size_t)i].cp == 0xA0;
            stretch = spaces ? spare / (float)spaces : 0.0f;
        }
        line.x = x0 + shift;
        line.g0 = (int)out_.glyphs.size();
        float pen = 0.0f;
        for (int i = br.from; i < br.to; ++i)
        {
            const Char& c = chars[(size_t)i];
            Glyph g;
            g.x = line.x + pen;
            g.advance = c.cp == '\t' ? tab_advance(c, pen) : c.advance;
            if (c.cp == ' ' || c.cp == 0xA0)
                g.advance += stretch;
            g.cp = zero_width(c.cp) || c.cp == '\t' || c.picture >= 0 ? 0 : c.cp;
            g.at = c.at;
            g.look = c.look;
            g.link = c.link;
            g.picture = c.picture;
            g.height = c.height;
            pen += g.advance;
            out_.glyphs.push_back(g);
        }
        if (br.hyphen)
        {
            Glyph g = out_.glyphs.back();
            g.x = line.x + br.width - hyphen_width(chars[(size_t)br.to - 1]);
            g.advance = hyphen_width(chars[(size_t)br.to - 1]);
            g.cp = U'-';
            g.picture = -1;
            out_.glyphs.push_back(g);
        }
        line.g1 = (int)out_.glyphs.size();
        line.repeat = repeating_;
        return line;
    }

    // How far a picture reaches under the baseline (CSS vertical-align).
    static float picture_drop(css::VAlign v, float h, const Look& strut)
    {
        switch (v)
        {
        case css::VAlign::Middle: return std::max(0.0f, h * 0.5f - strut.px * 0.25f);
        case css::VAlign::Top:    return std::max(0.0f, h - strut.ascent);
        case css::VAlign::Bottom: return std::min(h, strut.below);
        default:                  return 0.0f;
        }
    }

    //-- blocks ---------------------------------------------------------------

    void text_block(int index, float x0, float x1)
    {
        const flow::Block& b = flow_.blocks[(size_t)index];
        const css::Style& s = styles_[(size_t)b.node];
        BlockBox& geometry = out_.blocks[(size_t)index];
        const float width = x1 - x0;

        // A block with nothing in it takes no room, except as a blank line of
        // preformatted text.
        if (b.text.empty() && !b.marked && !preserves(s.white_space) && s.white_space != css::WhiteSpace::PreLine)
        {
            Line line;
            line.block = index;
            line.x = x0;
            line.y = y_ + margin();
            line.base = line.y;
            line.page = page_;
            line.g0 = line.g1 = (int)out_.glyphs.size();
            line.repeat = repeating_;
            geometry.top = geometry.bottom = line.y;
            out_.lines.push_back(line);
            return;
        }

        const float indent = resolve(s.text_indent, width);
        const std::vector<Char> chars = characters(b, width);
        std::vector<Broken> broken = break_lines(chars, width, indent);
        // A <br> at the very end of a block ends its line and starts none.
        if (broken.empty())
            broken.push_back({ 0, 0, 0.0f, false, true });

        const css::Align align = o_.justify ? css::Align::Justify : s.align;
        std::vector<int> u16(b.text.size() + 1);
        for (size_t i = 0; i < b.text.size(); ++i)
            u16[i + 1] = u16[i] + u16_units(b.text[i]);
        std::vector<Line> lines;
        for (size_t i = 0; i < broken.size(); ++i)
            lines.push_back(make_line(index, chars, u16, broken[i], x0, width, i ? 0.0f : indent, align));

        const int count = (int)lines.size();
        const int orphans = std::max<int>(1, s.orphans), widows = std::max<int>(1, s.widows);
        if (force_)
            forced_break();
        int next = 0;
        while (next < count)
        {
            int fit = 0;
            float tall = 0.0f;
            while (next + fit < count && fits(tall + lines[(size_t)(next + fit)].h))
                tall += lines[(size_t)(next + fit++)].h;
            const int left = count - next;
            int take = fit;
            if (fit < left)
            {
                take = std::min(fit, left - widows);
                if (next == 0 && take < orphans)
                    take = 0;
                if (take < 1)
                {
                    if (!at_top())
                    {
                        break_page();
                        continue;
                    }
                    take = std::max(1, fit);    // no page could do better
                }
            }
            for (int k = 0; k < take; ++k, ++next)
            {
                Line line = lines[(size_t)next];
                line.y = place(line.h);
                line.base += line.y;
                line.page = page_;
                if (next == 0)
                {
                    geometry.top = line.y;
                    if (b.marked)
                        out_.markers.push_back({ (int)out_.lines.size(), look(b.node), b.marker, b.number, x0 });
                }
                y_ += line.h;
                geometry.bottom = y_;
                out_.lines.push_back(line);
            }
            if (next < count)
                break_page();
        }
    }

    Box box_of(const css::Style& s) const
    {
        Box b;
        b.has_background = s.has_background && s.visible;
        b.background = s.background;
        for (int side = 0; side < 4; ++side)
        {
            b.border[side] = s.border_width[side];
            b.style[side] = s.visible ? s.border_style[side] : css::BorderStyle::None;
            b.color[side] = s.border_color[side];
        }
        return b;
    }

    static bool paints(const Box& b)
    {
        return b.has_background || b.border[0] > 0 || b.border[1] > 0 || b.border[2] > 0 || b.border[3] > 0;
    }

    bool pads(int node) const
    {
        const html::Node& n = dom_[node];
        return element(n, "ul") || element(n, "ol") || element(n, "menu") || element(n, "dir");
    }

    struct Sides
    {
        float left = 0, right = 0;          // margins
        float inner_left = 0, inner_right = 0;  // border and padding
        float width = 0;                    // of the content
    };

    // CSS 2.1 10.3: the widths across a block in a column `room` wide.
    Sides across(int node, float room, float replaced) const
    {
        const css::Style& s = styles_[(size_t)node];
        Sides out;
        out.left = resolve(s.margin[css::kLeft], room);
        out.right = resolve(s.margin[css::kRight], room);
        out.inner_left = s.border_width[css::kLeft] + (pads(node) ? resolve(s.padding[css::kLeft], room) : 0.0f);
        out.inner_right = s.border_width[css::kRight] + (pads(node) ? resolve(s.padding[css::kRight], room) : 0.0f);
        const float taken = out.left + out.right + out.inner_left + out.inner_right;
        const bool sized = !s.width.is_auto || replaced >= 0.0f;
        float width = replaced >= 0.0f ? replaced : !s.width.is_auto ? resolve(s.width, room) : room - taken;
        if (!s.max_width.is_auto && replaced < 0.0f)
            width = std::min(width, resolve(s.max_width, room));
        width = std::max(1.0f, width);
        if (sized || width < room - taken)
        {
            const float spare = std::max(0.0f, room - width - out.inner_left - out.inner_right);
            const bool la = s.margin[css::kLeft].is_auto, ra = s.margin[css::kRight].is_auto;
            if (la && ra)
                out.left = spare * 0.5f;
            else if (la)
                out.left = std::max(0.0f, spare - out.right);
        }
        out.width = width;
        return out;
    }

    void box(const Tree& t, float x0, float x1)
    {
        const int node = t.node;
        const css::Style& s = styles_[(size_t)node];
        const html::Node& n = dom_[node];
        const float room = x1 - x0;

        if (s.break_before == css::Break::Always)
            force_ = true;
        if (force_)
            forced_break();

        if (element(n, "hr"))
        {
            rule(t, x0, x1);
        }
        else if (s.display == css::Display::Table)
        {
            // The wrapper: its margins go around the captions and the grid,
            // which does its own widths and borders.
            add_margin(resolve(s.margin[css::kTop], room));
            children(t, x0, x1);
            add_margin(resolve(s.margin[css::kBottom], room));
        }
        else
        {
            float replaced = -1.0f;
            if (element(n, "img"))
            {
                float w = 0.0f, h = 0.0f;
                if (picture_size(node, room, w, h))
                    replaced = w;
            }
            const Sides a = across(node, room, replaced);
            const float pt = pads(node) ? resolve(s.padding[css::kTop], room) : 0.0f;
            const float pb = pads(node) ? resolve(s.padding[css::kBottom], room) : 0.0f;
            const float above = s.border_width[css::kTop] + pt, under = s.border_width[css::kBottom] + pb;

            Box b = box_of(s);
            b.x0 = x0 + a.left;
            b.x1 = b.x0 + a.inner_left + a.width + a.inner_right;
            const bool is_root = element(n, "html") || element(n, "body");
            if (is_root && b.has_background)
            {
                out_.has_background = true;
                out_.background = b.background;
                b.has_background = false;
            }
            const size_t index = out_.boxes.size();
            out_.boxes.push_back(b);
            add_margin(resolve(s.margin[css::kTop], room));
            unplaced_.push_back((int)index);
            const bool sized = !s.height.is_auto && !s.height.percent && !element(n, "img") && !is_root;
            if (above > 0.0f)
            {
                place(above);
                y_ += above;
            }
            children(t, b.x0 + a.inner_left, b.x0 + a.inner_left + a.width);
            const auto waiting = std::find(unplaced_.begin(), unplaced_.end(), (int)index);
            if (under > 0.0f || sized)
            {
                if (waiting != unplaced_.end())
                    place(0.0f);
                if (under > 0.0f)
                    place(under);
                if (sized)
                {
                    flush_margin();
                    y_ = out_.boxes[index].y0 + above + resolve(s.height, 0.0f) + under;
                    page_ = std::max(page_, page_at(y_));
                }
                else
                    y_ += under;
                out_.boxes[index].y1 = y_;
            }
            else if (waiting != unplaced_.end())
                unplaced_.erase(waiting);       // empty: its margins go through it
            else
                out_.boxes[index].y1 = y_;
            add_margin(resolve(s.margin[css::kBottom], room));
        }

        if (s.break_after == css::Break::Always)
            force_ = true;
    }

    void rule(const Tree& t, float x0, float x1)
    {
        const css::Style& s = styles_[(size_t)t.node];
        const float room = x1 - x0;
        float width = s.width.is_auto ? room : std::max(1.0f, resolve(s.width, room));
        const float thick = std::max(s.border_width[css::kTop], resolve(s.height, 0.0f));
        const std::string* align = dom_[t.node].attr("align");
        float left = x0 + (room - width) * 0.5f;
        if (align && *align == "left")
            left = x0;
        else if (align && *align == "right")
            left = x1 - width;
        add_margin(resolve(s.margin[css::kTop], room));
        const float y = place(thick);
        if (s.visible && thick > 0.0f)
        {
            Box b;
            b.x0 = left;
            b.x1 = left + width;
            b.y0 = y;
            b.y1 = y + thick;
            b.has_background = true;
            b.background = s.border_color[css::kTop];
            out_.boxes.push_back(b);
        }
        for (const Tree& c : t.children)
            if (c.block >= 0)
            {
                Line line;
                line.block = c.block;
                line.x = left;
                line.y = line.base = y;
                line.h = thick;
                line.page = page_;
                line.g0 = line.g1 = (int)out_.glyphs.size();
                line.repeat = repeating_;
                out_.lines.push_back(line);
                out_.blocks[(size_t)c.block] = { y, y + thick };
            }
        y_ += thick;
        add_margin(resolve(s.margin[css::kBottom], room));
    }

    css::Break break_of(const Tree& t, bool after) const
    {
        if (t.node < 0)
            return css::Break::Auto;
        const css::Style& s = styles_[(size_t)t.node];
        return after ? s.break_after : s.break_before;
    }

    void item(const Tree& t, float x0, float x1)
    {
        if (t.block >= 0)
            text_block(t.block, x0, x1);
        else if (t.table >= 0)
            table(t.table, x0, x1);
        else
            box(t, x0, x1);
    }

    // The page of the first and the last thing placed from line `from` on.
    bool span_of(size_t from, int& first, int& last) const
    {
        bool any = false;
        for (size_t i = from; i < out_.lines.size(); ++i)
        {
            const Line& l = out_.lines[i];
            if (l.h <= 0.0f || l.repeat)
                continue;
            first = any ? std::min(first, l.page) : l.page;
            last = any ? std::max(last, l.page) : l.page;
            any = true;
        }
        return any;
    }

    bool left_behind(size_t box, int first_page) const
    {
        if (box >= out_.boxes.size())
            return false;
        const Box& b = out_.boxes[box];
        return paints(b) && b.y1 > b.y0 && b.y0 < page_top(first_page) - o_.margin;
    }

    void children(const Tree& t, float x0, float x1)
    {
        // What was there before the previous child, should it have to move to
        // stay with this one (break-after: avoid).
        State before_previous = {};
        bool have_previous = false;
        for (size_t i = 0; i < t.children.size(); ++i)
        {
            const Tree& c = t.children[i];
            const State before = save();
            item(c, x0, x1);
            if (!paged_)
                continue;
            int first = 0, last = 0;
            const bool any = span_of(before.lines, first, last);

            // Once more from the next page: break-inside: avoid, if it fits one;
            // and a box whose border or background would be left behind with
            // all it holds on the page after.
            if (any && retries_ > 0 && !(before.y <= page_top(before.page) + kSlack)
                && (left_behind(before.boxes, first)
                    || (first != last && c.node >= 0 && styles_[(size_t)c.node].break_inside == css::Break::Avoid
                        && y_ - out_.lines[before.lines].y <= page_room())))
            {
                --retries_;
                restore(before);
                force_ = true;
                item(c, x0, x1);
                span_of(before.lines, first, last);
            }

            int was_first = 0, was_last = 0;
            if (any && have_previous && retries_ > 0
                && (break_of(t.children[i - 1], true) == css::Break::Avoid || break_of(c, false) == css::Break::Avoid))
            {
                const size_t mine = before.lines;
                const bool had = span_of(before_previous.lines, was_first, was_last);
                // The previous child ended on an earlier page than this begins.
                int previous_last = -1;
                for (size_t k = before_previous.lines; k < mine; ++k)
                    if (out_.lines[k].h > 0.0f && !out_.lines[k].repeat)
                        previous_last = std::max(previous_last, out_.lines[k].page);
                if (had && previous_last >= 0 && first > previous_last
                    && !(before_previous.y <= page_top(before_previous.page) + kSlack))
                {
                    --retries_;
                    restore(before_previous);
                    force_ = true;
                    item(t.children[i - 1], x0, x1);
                    item(c, x0, x1);
                }
            }
            before_previous = before;
            have_previous = any;
        }
    }

    //-- the box tree ----------------------------------------------------------

    // The elements that are boxes around `node`, outermost first, inside `root`.
    std::vector<int> chain(int node, int root) const
    {
        std::vector<int> out;
        for (int i = node; i > 0 && i != root; i = dom_[i].parent)
        {
            const css::Display d = styles_[(size_t)i].display;
            if (dom_[i].kind == html::Kind::Element && d != css::Display::Inline && d != css::Display::RowGroup
                && d != css::Display::Row && d != css::Display::Cell)
                out.push_back(i);
        }
        std::reverse(out.begin(), out.end());
        return out;
    }

    Tree tree(const std::vector<flow::Item>& items, int root) const
    {
        Tree top;
        std::vector<Tree*> open{ &top };
        for (const flow::Item& it : items)
        {
            const int node = it.block >= 0 ? flow_.blocks[(size_t)it.block].node : flow_.tables[(size_t)it.table].node;
            const std::vector<int> around = chain(node, root);
            size_t keep = 0;
            while (keep < around.size() && keep + 1 < open.size() && open[keep + 1]->node == around[keep])
                ++keep;
            open.resize(keep + 1);
            for (size_t i = keep; i < around.size(); ++i)
            {
                open.back()->children.emplace_back();
                open.back()->children.back().node = around[i];
                open.push_back(&open.back()->children.back());
            }
            open.back()->children.emplace_back();
            open.back()->children.back().block = it.block;
            open.back()->children.back().table = it.table;
        }
        return top;
    }

    //-- tables ---------------------------------------------------------------

    struct Padding
    {
        float side[4];
    };

    Padding cell_edges(int node, float room) const
    {
        Padding p{ { 0, 0, 0, 0 } };
        if (node < 0)
            return p;
        const css::Style& s = styles_[(size_t)node];
        for (int side = 0; side < 4; ++side)
            p.side[side] = s.border_width[side] + resolve(s.padding[side], room);
        return p;
    }

    // What a column of blocks would like to be across, and the least it can be.
    Widths measure(const Tree& t)
    {
        Widths w;
        if (t.block >= 0)
        {
            const flow::Block& b = flow_.blocks[(size_t)t.block];
            const std::vector<Char> chars = characters(b, kUnbounded);
            const std::vector<uint8_t> at = opportunities(chars);
            float line = 0.0f, word = 0.0f, spaces = 0.0f, word_spaces = 0.0f;
            for (size_t i = 0; i < chars.size(); ++i)
            {
                const Char& c = chars[i];
                const float adv = c.cp == '\t' ? tab_advance(c, line) : c.advance;
                if (at[i] == linebreak::kMandatory)
                    line = word = spaces = word_spaces = 0.0f;
                else if (at[i] == linebreak::kAllowed)
                    word = word_spaces = 0.0f;
                if (is_space(c.cp) || c.cp == flow::kLineBreak)
                {
                    spaces += adv;
                    word_spaces += adv;
                    continue;
                }
                line += spaces + adv;
                word += word_spaces + adv;
                spaces = word_spaces = 0.0f;
                w.max = std::max(w.max, line);
                w.min = std::max(w.min, word);
            }
            const float indent = resolve(styles_[(size_t)b.node].text_indent, 0.0f);
            w.min += std::max(0.0f, indent);
            w.max += std::max(0.0f, indent);
            return w;
        }
        if (t.table >= 0)
            return table_widths(t.table);
        for (const Tree& c : t.children)
            w.take(measure(c));
        if (t.node >= 0 && styles_[(size_t)t.node].display != css::Display::Table)
        {
            const css::Style& s = styles_[(size_t)t.node];
            const Sides a = across(t.node, 0.0f, -1.0f);
            const float edges = a.inner_left + a.inner_right + resolve(s.margin[css::kLeft], 0.0f)
                + resolve(s.margin[css::kRight], 0.0f);
            if (!s.width.is_auto && !s.width.percent)
                w.min = w.max = std::max(w.min, resolve(s.width, 0.0f));
            w.min += edges;
            w.max += edges;
        }
        return w;
    }

    struct Columns
    {
        std::vector<Widths> widths;
        std::vector<float> fixed, percent;      // 0: not said
    };

    static void spread(std::vector<Widths>& w, int from, int count, float need, bool least)
    {
        float have = 0.0f, weight = 0.0f;
        for (int i = from; i < from + count; ++i)
        {
            have += least ? w[(size_t)i].min : w[(size_t)i].max;
            weight += w[(size_t)i].max;
        }
        if (need <= have)
            return;
        for (int i = from; i < from + count; ++i)
        {
            const float share = weight > 0.0f ? w[(size_t)i].max / weight : 1.0f / (float)count;
            (least ? w[(size_t)i].min : w[(size_t)i].max) += (need - have) * share;
        }
    }

    Columns columns(int index)
    {
        const flow::Table& t = flow_.tables[(size_t)index];
        const css::Style& ts = styles_[(size_t)t.node];
        const float spacing = ts.border_collapse ? 0.0f : ts.border_spacing;
        Columns out;
        out.widths.resize((size_t)t.columns);
        out.fixed.resize((size_t)t.columns);
        out.percent.resize((size_t)t.columns);
        std::vector<Widths> of_cell(t.cells.size());
        for (size_t k = 0; k < t.cells.size(); ++k)
        {
            const flow::Cell& c = t.cells[k];
            const Tree inside = tree(c.items, c.node >= 0 ? c.node : t.node);
            Widths w = measure(inside);
            const Padding p = cell_edges(c.node, 0.0f);
            const float edges = p.side[css::kLeft] + p.side[css::kRight];
            w.min += edges;
            w.max += edges;
            if (c.node >= 0)
            {
                const css::Length& said = styles_[(size_t)c.node].width;
                if (!said.is_auto && c.columns == 1)
                {
                    float& slot = (said.percent ? out.percent : out.fixed)[(size_t)c.column];
                    slot = std::max(slot, std::min(said.value + (said.percent ? 0.0f : edges), kMost));
                }
            }
            of_cell[k] = w;
            if (c.columns == 1)
                out.widths[(size_t)c.column].take(w);
        }
        // <col width>, in the order the columns come.
        int column = 0;
        const auto col = [&](int node) {
            int span = 1;
            if (const std::string* a = dom_[node].attr("span"))
                span = std::max(1, std::min(1000, atoi(a->c_str())));
            const css::Length& said = styles_[(size_t)node].width;
            for (int i = 0; i < span && column < t.columns; ++i, ++column)
                if (!said.is_auto)
                    (said.percent ? out.percent : out.fixed)[(size_t)column] =
                        std::max((said.percent ? out.percent : out.fixed)[(size_t)column], std::min(said.value, kMost));
        };
        for (int i = dom_[t.node].first_child; i >= 0; i = dom_[i].next)
        {
            if (element(dom_[i], "col"))
                col(i);
            else if (element(dom_[i], "colgroup"))
                for (int j = dom_[i].first_child; j >= 0; j = dom_[j].next)
                    if (element(dom_[j], "col"))
                        col(j);
        }
        for (size_t k = 0; k < t.cells.size(); ++k)
        {
            const flow::Cell& c = t.cells[k];
            if (c.columns == 1)
                continue;
            const float gaps = spacing * (float)(c.columns - 1);
            spread(out.widths, c.column, c.columns, of_cell[k].min - gaps, true);
            spread(out.widths, c.column, c.columns, of_cell[k].max - gaps, false);
        }
        for (Widths& w : out.widths)
            w.max = std::max(w.max, w.min);
        return out;
    }

    float table_edges(int index) const
    {
        const flow::Table& t = flow_.tables[(size_t)index];
        const css::Style& s = styles_[(size_t)t.node];
        const float spacing = s.border_collapse ? 0.0f : s.border_spacing;
        return s.border_width[css::kLeft] + s.border_width[css::kRight] + spacing * (float)(t.columns + 1);
    }

    Widths table_widths(int index)
    {
        if (is_measured_[(size_t)index])
            return measured_[(size_t)index];
        if (nesting_ >= kTables)
            return {};
        ++nesting_;
        const Columns c = columns(index);
        --nesting_;
        Widths w;
        for (size_t i = 0; i < c.widths.size(); ++i)
        {
            const float min = c.widths[i].min;
            w.min += std::max(min, c.fixed[i]);
            w.max += c.fixed[i] > 0.0f ? std::max(min, c.fixed[i]) : c.widths[i].max;
        }
        const css::Style& s = styles_[(size_t)flow_.tables[(size_t)index].node];
        const float edges = table_edges(index);
        w.min += edges;
        w.max += edges;
        if (!s.width.is_auto && !s.width.percent)
            w.min = w.max = std::max(w.min, resolve(s.width, 0.0f));
        measured_[(size_t)index] = w;
        is_measured_[(size_t)index] = true;
        return w;
    }

    // CSS 2.1 17.5.2.2, with the room shared as browsers do: each column its
    // least, and what is left by how much more each would like.
    std::vector<float> column_widths(const Columns& c, float total, bool stated)
    {
        const size_t n = c.widths.size();
        std::vector<float> w(n);
        std::vector<size_t> free;
        float taken = 0.0f;
        for (size_t i = 0; i < n; ++i)
        {
            const float want = c.percent[i] > 0.0f ? c.percent[i] * total / 100.0f : c.fixed[i];
            if (want > 0.0f)
            {
                w[i] = std::max(want, c.widths[i].min);
                taken += w[i];
            }
            else
                free.push_back(i);
        }
        float least = 0.0f, most = 0.0f;
        for (size_t i : free)
        {
            least += c.widths[i].min;
            most += c.widths[i].max;
        }
        const float rest = total - taken;
        for (size_t i : free)
        {
            const Widths& cw = c.widths[i];
            if (rest >= most)
                w[i] = cw.max + (rest - most) * (most > 0.0f ? cw.max / most : 1.0f / (float)free.size());
            else if (rest > least)
                w[i] = cw.min + (rest - least) * (cw.max - cw.min) / (most - least);
            else
                w[i] = cw.min;
        }
        if (free.empty() && stated && taken > 0.0f && taken < total)
            for (float& v : w)
                v *= total / taken;
        return w;
    }

    struct Placed
    {
        size_t cell;
        size_t box, lines, lines_end, boxes_end, markers, markers_end;
        float  end;             // where its content ends
        int    last_row;
        int    first_page, end_page;
    };

    void shift(const Placed& p, float dy)
    {
        for (size_t i = p.lines; i < p.lines_end; ++i)
        {
            out_.lines[i].y += dy;
            out_.lines[i].base += dy;
            out_.blocks[(size_t)out_.lines[i].block].top += 0.0f;
        }
        for (size_t i = p.box + 1; i < p.boxes_end; ++i)
        {
            out_.boxes[i].y0 += dy;
            out_.boxes[i].y1 += dy;
        }
        // Each block once: its lines are together.
        int block = -1;
        for (size_t i = p.lines; i < p.lines_end; ++i)
            if (out_.lines[i].block != block)
            {
                block = out_.lines[i].block;
                out_.blocks[(size_t)block].top += dy;
                out_.blocks[(size_t)block].bottom += dy;
            }
    }

    bool header_row(const flow::Table& t, int row) const
    {
        for (const flow::Cell& c : t.cells)
            if (c.row == row && c.node >= 0)
            {
                const int tr = dom_[c.node].parent;
                return tr >= 0 && dom_[tr].parent >= 0 && element(dom_[dom_[tr].parent], "thead");
            }
        return false;
    }

    struct Grid
    {
        const flow::Table* table;
        std::vector<float> x, w;        // of the columns
        float spacing = 0.0f;
        std::vector<std::vector<size_t>> rows;  // the cells starting in each
    };

    Box cell_box(const flow::Table& t, const flow::Cell& c) const
    {
        if (c.node < 0)
            return Box{};
        const css::Style& s = styles_[(size_t)c.node];
        Box b = box_of(s);
        // A row's or a row group's background shows through its cells.
        for (int i = dom_[c.node].parent; !b.has_background && i >= 0 && i != t.node; i = dom_[i].parent)
        {
            b.has_background = styles_[(size_t)i].has_background;
            b.background = styles_[(size_t)i].background;
        }
        if (styles_[(size_t)t.node].border_collapse)
        {
            // Neighbours share a line: each draws its right and bottom.
            if (c.column > 0)
                b.border[css::kLeft] = 0.0f;
            if (c.row > 0)
                b.border[css::kTop] = 0.0f;
        }
        return b;
    }

    // One row from where the cursor is; rowspan cells are carried in `open`.
    void row(const Grid& g, int r, std::vector<Placed>& open)
    {
        const flow::Table& t = *g.table;
        const float top = y_;
        const int page = page_;
        float bottom = top;
        int end_page = page;
        for (size_t k : g.rows[(size_t)r])
        {
            const flow::Cell& c = t.cells[k];
            const float x = g.x[(size_t)c.column];
            const float width = g.x[(size_t)(c.column + c.columns - 1)] + g.w[(size_t)(c.column + c.columns - 1)] - x;
            const Padding p = cell_edges(c.node, width);
            y_ = top;
            page_ = page;
            plus_ = minus_ = 0.0f;
            Placed placed{};
            placed.cell = k;
            placed.box = out_.boxes.size();
            Box b = cell_box(t, c);
            b.x0 = x;
            b.x1 = x + width;
            b.y0 = top;
            out_.boxes.push_back(b);
            placed.lines = out_.lines.size();
            placed.markers = out_.markers.size();
            y_ += p.side[css::kTop];
            const Tree inside = tree(c.items, c.node >= 0 ? c.node : t.node);
            children(inside, x + p.side[css::kLeft], std::max(x + p.side[css::kLeft] + 1.0f, x + width - p.side[css::kRight]));
            flush_margin();             // a cell's margins stay in it
            force_ = false;
            y_ += p.side[css::kBottom];
            if (c.node >= 0)
            {
                const css::Length& h = styles_[(size_t)c.node].height;
                if (!h.is_auto && !h.percent)
                    y_ = std::max(y_, top + resolve(h, 0.0f) + p.side[css::kTop] + p.side[css::kBottom]);
            }
            placed.lines_end = out_.lines.size();
            placed.boxes_end = out_.boxes.size();
            placed.markers_end = out_.markers.size();
            placed.end = y_;
            placed.last_row = c.row + c.rows - 1;
            placed.first_page = page;
            placed.end_page = page_;
            end_page = std::max(end_page, page_);
            open.push_back(placed);
        }
        for (const Placed& p : open)
            if (p.last_row <= r)
                bottom = std::max(bottom, p.end);
        // The row's own height.
        for (size_t k : g.rows[(size_t)r])
            if (const int node = t.cells[k].node; node >= 0)
            {
                const css::Length& h = styles_[(size_t)dom_[node].parent].height;
                if (!h.is_auto && !h.percent)
                    bottom = std::max(bottom, top + resolve(h, 0.0f));
                break;
            }
        y_ = bottom;
        page_ = std::max(end_page, page_at(bottom));
        for (size_t i = 0; i < open.size();)
        {
            const Placed& p = open[i];
            if (p.last_row > r)
            {
                ++i;
                continue;
            }
            out_.boxes[p.box].y1 = bottom;
            const flow::Cell& c = t.cells[p.cell];
            if (c.node >= 0 && p.first_page == p.end_page)
            {
                const css::VAlign v = styles_[(size_t)c.node].valign;
                const float spare = bottom - p.end;
                if (spare > 0.0f && v == css::VAlign::Middle)
                    shift(p, spare * 0.5f);
                else if (spare > 0.0f && v == css::VAlign::Bottom)
                    shift(p, spare);
            }
            open.erase(open.begin() + (std::ptrdiff_t)i);
        }
    }

    // A table too deep to be one: its blocks one under another, without recursion.
    void stacked(int index, float x0, float x1)
    {
        std::vector<flow::Item> open{ { -1, index } };
        while (!open.empty())
        {
            const flow::Item it = open.back();
            open.pop_back();
            if (it.block >= 0)
            {
                text_block(it.block, x0, x1);
                continue;
            }
            const std::vector<flow::Cell>& cells = flow_.tables[(size_t)it.table].cells;
            for (auto c = cells.rbegin(); c != cells.rend(); ++c)
                open.insert(open.end(), c->items.rbegin(), c->items.rend());
        }
    }

    void table(int index, float x0, float x1)
    {
        if (nesting_ >= kTables)
        {
            stacked(index, x0, x1);
            return;
        }
        ++nesting_;
        grid_table(index, x0, x1);
        --nesting_;
    }

    void grid_table(int index, float x0, float x1)
    {
        const flow::Table& t = flow_.tables[(size_t)index];
        const css::Style& s = styles_[(size_t)t.node];
        const float room = x1 - x0;
        const float ml = resolve(s.margin[css::kLeft], room), mr = resolve(s.margin[css::kRight], room);
        const float bl = s.border_width[css::kLeft];
        const Columns c = columns(index);
        const float edges = table_edges(index);

        const bool stated = !s.width.is_auto;
        float least = 0.0f, most = 0.0f, by_percent = 0.0f;
        for (size_t i = 0; i < c.widths.size(); ++i)
        {
            least += std::max(c.widths[i].min, c.fixed[i]);
            most += c.fixed[i] > 0.0f ? std::max(c.widths[i].min, c.fixed[i]) : c.widths[i].max;
            if (c.percent[i] > 0.0f)
                by_percent = std::max(by_percent, c.widths[i].max * 100.0f / c.percent[i]);
        }
        const float avail = room - ml - mr - edges;
        float total = stated ? resolve(s.width, room) - edges : std::min(std::max(most, by_percent), avail);
        total = std::max(total, least);

        Grid g;
        g.table = &t;
        g.w = column_widths(c, total, stated);
        g.spacing = s.border_collapse ? 0.0f : s.border_spacing;
        float width = edges;
        for (float w : g.w)
            width += w;

        float left = x0 + ml;
        const std::string* align = dom_[t.node].attr("align");
        const bool auto_l = s.margin[css::kLeft].is_auto, auto_r = s.margin[css::kRight].is_auto;
        if ((align && *align == "center") || (auto_l && auto_r))
            left = x0 + std::max(0.0f, (room - width) * 0.5f);
        else if ((align && *align == "right") || auto_l)
            left = x0 + std::max(0.0f, room - width - mr);

        float x = left + bl + g.spacing;
        for (float w : g.w)
        {
            g.x.push_back(x);
            x += w + g.spacing;
        }
        g.rows.resize((size_t)t.rows);
        for (size_t k = 0; k < t.cells.size(); ++k)
            g.rows[(size_t)t.cells[k].row].push_back(k);

        const float above = s.border_width[css::kTop] + g.spacing;
        const float under = s.border_width[css::kBottom] + g.spacing;
        place(above);
        const size_t frame = out_.boxes.size();
        Box b = box_of(s);
        b.x0 = left;
        b.x1 = left + width;
        b.y0 = y_;
        out_.boxes.push_back(b);
        y_ += above;

        int header = 0;
        while (header < t.rows && header_row(t, header))
            ++header;
        float header_height = 0.0f;

        std::vector<Placed> open;
        for (int r = 0; r < t.rows; ++r)
        {
            const State before = save();
            const std::vector<Placed> was_open = open;
            if (force_)
                forced_break();
            row(g, r, open);
            // A row that crossed a page starts on the next, if a page can hold it.
            if (paged_ && page_ != before.page && !(before.y <= page_top(before.page) + above + kSlack)
                && retries_ > 0)
            {
                const float tall = y_ - std::max(before.y, page_top(page_));
                float content = tall;
                if (out_.lines.size() > before.lines)
                    content = y_ - out_.lines[before.lines].y;
                const bool repeat = header > 0 && r >= header && header_height < page_room() * 0.5f;
                if (content <= page_room() - (repeat ? header_height : 0.0f))
                {
                    --retries_;
                    restore(before);
                    open = was_open;
                    break_page();
                    if (repeat)
                    {
                        repeating_ = true;
                        std::vector<Placed> head;
                        for (int h = 0; h < header; ++h)
                        {
                            row(g, h, head);
                            y_ += g.spacing;
                        }
                        repeating_ = false;
                    }
                    row(g, r, open);
                }
            }
            y_ += g.spacing;
            if (r < header)
                header_height = y_ - before.y;
        }
        if (t.rows)
            y_ -= g.spacing;
        y_ += under;
        out_.boxes[frame].y1 = y_;
    }

    //-- the end --------------------------------------------------------------

    void finish()
    {
        int last = 0;
        if (paged_)
        {
            for (const Line& l : out_.lines)
                if (l.h > 0.0f)
                    last = std::max(last, l.page);
            for (const Box& b : out_.boxes)
                if (b.y1 > b.y0 && paints(b))
                    last = std::max(last, page_at(b.y1 - 2.0f * kSlack));
        }
        out_.pages = last + 1;
    }
};

} // namespace

Result run(const html::Dom& dom, const std::vector<css::Style>& styles, const flow::Flow& flow,
           const Options& options, const Pictures& pictures)
{
    if (flow.blocks.empty())
        return {};
    return Engine(dom, styles, flow, options, pictures).run();
}

} // namespace layout
} // namespace doc
} // namespace dil
