// DIL - dil::doc::Document: the parser, the cascade, the model and the layout
// put together, and what is asked of a laid-out document -- painting, hit
// testing, positions.
#include "dil/doc/dil_doc.h"

#include <math.h>

#include <algorithm>
#include <map>

#include "dil/doc/dil_layout.h"
#include "dil/render/dil_font_detail.h"
#include "dil/runtime/dil_case.h"

namespace dil {
namespace doc {

namespace {

SourcePainter g_source_painter = nullptr;

std::map<std::string, PageSource*>& page_sources()
{
    static std::map<std::string, PageSource*> sources;
    return sources;
}

int u16_units(char32_t c) { return c > 0xFFFF ? 2 : 1; }

std::string roman(int n)
{
    static const std::pair<int, const char*> steps[] = {
        { 1000, "m" }, { 900, "cm" }, { 500, "d" }, { 400, "cd" }, { 100, "c" }, { 90, "xc" }, { 50, "l" },
        { 40, "xl" }, { 10, "x" }, { 9, "ix" }, { 5, "v" }, { 4, "iv" }, { 1, "i" },
    };
    std::string out;
    for (const auto& s : steps)
        for (; n >= s.first; n -= s.first)
            out += s.second;
    return out;
}

// What a numbered marker says (CSS Counter Styles: out of range, decimal).
std::string marker_text(css::ListType type, int n)
{
    std::string out;
    if ((type == css::ListType::LowerRoman || type == css::ListType::UpperRoman) && n >= 1 && n <= 3999)
        out = roman(n);
    else if ((type == css::ListType::LowerAlpha || type == css::ListType::UpperAlpha) && n >= 1)
        for (int k = n; k > 0; k = (k - 1) / 26)
            out.insert(out.begin(), (char)('a' + (k - 1) % 26));
    else
        out = std::to_string(n);
    if (type == css::ListType::UpperRoman || type == css::ListType::UpperAlpha)
        for (char& c : out)
            c = (char)ucase::to_upper((uint32_t)(unsigned char)c);
    return out + ".";
}

} // namespace

void          set_source_painter(SourcePainter painter) { g_source_painter = painter; }
SourcePainter source_painter() { return g_source_painter; }

void add_page_source(const std::string& name, PageSource* source) { page_sources()[name] = source; }
void remove_page_source(const std::string& name) { page_sources().erase(name); }

PageSource* find_page_source(const std::string& name)
{
    const auto it = page_sources().find(name);
    return it == page_sources().end() ? nullptr : it->second;
}

std::string to_utf8(const std::u32string& s)
{
    std::string out;
    for (char32_t c : s)
        html::append_utf8(out, (uint32_t)c);
    return out;
}

class DocumentImpl
{
public:
    Pictures    pictures;
    Options     options;
    html::Dom   dom;
    std::vector<css::Style> styles;
    flow::Flow  flow;
    layout::Result result;
    bool styled = false;
    bool laid = false;

    void layout()
    {
        if (laid)
            return;
        if (!styled)
        {
            css::Env env;
            env.font_px = options.font_px;
            env.text = options.text;
            env.link = options.link;
            env.page_w = options.page_w;
            env.page_h = options.page_h > 0.0f ? options.page_h : 0.0f;
            styles = css::compute(dom, env);
            flow = flow::build(dom, styles);
            styled = true;
        }
        result = layout::run(dom, styles, flow, options, pictures);
        laid = true;
    }

    float page_height() const { return options.page_h > 0.0f ? options.page_h : result.height; }

    // The block holding a position.
    int block_at(int pos) const
    {
        int lo = 0, hi = (int)flow.blocks.size() - 1;
        while (lo < hi)
        {
            const int mid = (lo + hi + 1) / 2;
            if (flow.blocks[(size_t)mid].pos <= pos)
                lo = mid;
            else
                hi = mid - 1;
        }
        return lo;
    }

    // The position before character `at` of a block.
    int position(int block, int at) const
    {
        const flow::Block& b = flow.blocks[(size_t)block];
        int pos = b.pos;
        for (int i = 0; i < at && i < (int)b.text.size(); ++i)
            pos += u16_units(b.text[(size_t)i]);
        return pos;
    }

    // The line nearest a point: by height first, then across.
    const layout::Line* line_near(float x, float y) const
    {
        const layout::Line* best = nullptr;
        float best_dy = 0.0f, best_dx = 0.0f;
        for (const layout::Line& l : result.lines)
        {
            if (l.h <= 0.0f)
                continue;
            const float dy = y < l.y ? l.y - y : y >= l.y + l.h ? y - (l.y + l.h) + 0.001f : 0.0f;
            float right = l.x + l.w;
            const float dx = x < l.x ? l.x - x : x > right ? x - right : 0.0f;
            if (!best || dy < best_dy || (dy == best_dy && dx < best_dx))
            {
                best = &l;
                best_dy = dy;
                best_dx = dx;
            }
        }
        return best;
    }

    // The glyph at a point, or null.
    const layout::Glyph* glyph_at(float x, float y) const
    {
        for (const layout::Line& l : result.lines)
        {
            if (y < l.y || y >= l.y + l.h)
                continue;
            for (int i = l.g0; i < l.g1; ++i)
            {
                const layout::Glyph& g = result.glyphs[(size_t)i];
                if (x >= g.x && x < g.x + g.advance)
                    return &g;
            }
        }
        return nullptr;
    }

    void draw_picture(DrawList* dl, int node, Vec2 a, Vec2 b) const
    {
        const std::string* src = dom[node].attr("src");
        const std::string href = src ? *src : std::string();
        if (pictures.draw)
        {
            pictures.draw(dl, href, a, b);
            return;
        }
        if (pictures.source && g_source_painter)
        {
            const int status = g_source_painter(dl, pictures.source(href), a, b);
            if (status != 3)
                return;
        }
        dl->add_rect(a, b, 0xFFC0C0C0u);
    }

    void draw_marker(DrawList* dl, const layout::Marker& m, const layout::Line& l, Vec2 origin, float scale) const
    {
        const layout::Look& look = result.looks[(size_t)m.look];
        if (!look.visible)
            return;
        const float base = origin.y + l.base * scale;
        const float right = origin.x + (m.right - look.px * 0.5f) * scale;
        const float px = look.px * scale;
        if (m.type == css::ListType::Disc || m.type == css::ListType::Circle || m.type == css::ListType::Square)
        {
            const float d = px * 0.35f, cy = base - px * 0.3f;
            const Vec2 centre{ right - d * 0.5f, cy };
            if (m.type == css::ListType::Disc)
                dl->add_circle_filled(centre, d * 0.5f, look.color);
            else if (m.type == css::ListType::Square)
                dl->add_rect_filled({ centre.x - d * 0.5f, cy - d * 0.5f }, { centre.x + d * 0.5f, cy + d * 0.5f },
                                    look.color);
            else
                dl->add_rect({ centre.x - d * 0.5f, cy - d * 0.5f }, { centre.x + d * 0.5f, cy + d * 0.5f },
                             look.color, d * 0.5f, std::max(1.0f, scale));
            return;
        }
        const std::string text = marker_text(m.type, m.number);
        float width = 0.0f;
        for (char c : text)
            width += font::advance(look.face, (char32_t)c, px);
        float x = right - width;
        for (char c : text)
        {
            put(dl, look, (char32_t)c, px, x, base, look.color);
            x += font::advance(look.face, (char32_t)c, px);
        }
    }

    static void put(DrawList* dl, const layout::Look& look, char32_t cp, float px, float x, float base, uint32_t color)
    {
        font::Face* face = font::detail::face_for_cp(look.face, cp);
        font::detail::put_gid(dl, face, px, font::detail::glyph_of(face, cp), look.bold, look.slant, x,
                              floorf(base + 0.5f) - font::ascent(face, px), color);
    }

    void draw_line(DrawList* dl, const layout::Line& l, Vec2 origin, float scale) const
    {
        const float base = origin.y + l.base * scale;
        // Backgrounds first, so none covers a neighbour's ink.
        for (int i = l.g0; i < l.g1; ++i)
        {
            const layout::Glyph& g = result.glyphs[(size_t)i];
            const layout::Look& look = result.looks[(size_t)g.look];
            if (look.has_background && look.visible && g.picture < 0)
                dl->add_rect_filled({ origin.x + g.x * scale, origin.y + l.y * scale },
                                    { origin.x + (g.x + g.advance) * scale, origin.y + (l.y + l.h) * scale },
                                    look.background);
        }
        for (int i = l.g0; i < l.g1; ++i)
        {
            const layout::Glyph& g = result.glyphs[(size_t)i];
            const layout::Look& look = result.looks[(size_t)g.look];
            if (!look.visible)
                continue;
            const float x = origin.x + g.x * scale;
            if (g.picture >= 0)
            {
                if (g.advance <= 0.0f || g.height <= 0.0f)
                    continue;
                float drop = 0.0f;
                const css::VAlign v = styles[(size_t)g.picture].valign;
                if (v == css::VAlign::Middle)
                    drop = std::max(0.0f, g.height * 0.5f - look.px * 0.25f);
                else if (v == css::VAlign::Top)
                    drop = std::max(0.0f, g.height - look.ascent);
                else if (v == css::VAlign::Bottom)
                    drop = std::min(g.height, look.below);
                const float bottom = base + drop * scale;
                draw_picture(dl, g.picture, { x, bottom - g.height * scale }, { x + g.advance * scale, bottom });
                continue;
            }
            if (!g.cp || g.cp == ' ' || g.cp == 0xA0)
                continue;
            float px = look.px * scale;
            char32_t cp = g.cp;
            if (look.small_caps)
            {
                const char32_t up = (char32_t)ucase::to_upper((uint32_t)cp);
                if (up != cp)
                {
                    cp = up;
                    px *= 0.7f;
                }
            }
            put(dl, look, cp, px, x, base - look.rise * scale, look.color);
        }
        // Underlines and strikes, over each stretch of one look.
        for (int i = l.g0; i < l.g1;)
        {
            const int first = i;
            const int key = result.glyphs[(size_t)i].look;
            const layout::Look& look = result.looks[(size_t)key];
            float x1 = 0.0f;
            for (; i < l.g1 && result.glyphs[(size_t)i].look == key; ++i)
            {
                const layout::Glyph& g = result.glyphs[(size_t)i];
                // Spaces left hanging at the end of a line are not lined.
                if (g.x < l.x + l.w - 0.01f)
                    x1 = g.x + g.advance;
            }
            if (!look.lines || !look.visible || x1 <= 0.0f)
                continue;
            const float a = origin.x + result.glyphs[(size_t)first].x * scale, b = origin.x + x1 * scale;
            const float line_base = base - look.rise * scale;
            const uint8_t deco = (uint8_t)((look.lines & css::kUnderline ? font::kUnderline : 0)
                                           | (look.lines & css::kLineThrough ? font::kStrikeOut : 0));
            font::draw_decoration(dl, look.face, look.px * scale, look.bold, deco, a, b, line_base, look.color);
            if (look.lines & css::kOverline)
            {
                const float y = floorf(line_base - look.ascent * scale + 0.5f);
                dl->add_rect_filled({ a, y }, { b, y + std::max(1.0f, look.px * scale / 16.0f) }, look.color);
            }
        }
    }

    // One side of a box's border, along the strip from a to b.
    static void draw_edge(DrawList* dl, Vec2 a, Vec2 b, css::BorderStyle style, uint32_t color, bool across)
    {
        if (b.x <= a.x || b.y <= a.y || style == css::BorderStyle::None || (color >> 24) == 0)
            return;
        const float thick = across ? b.y - a.y : b.x - a.x;
        const float length = across ? b.x - a.x : b.y - a.y;
        const auto piece = [&](float from, float to, float inner0, float inner1) {
            if (across)
                dl->add_rect_filled({ a.x + from, a.y + inner0 }, { a.x + to, a.y + inner1 }, color);
            else
                dl->add_rect_filled({ a.x + inner0, a.y + from }, { a.x + inner1, a.y + to }, color);
        };
        if (style == css::BorderStyle::Double && thick >= 3.0f)
        {
            piece(0.0f, length, 0.0f, floorf(thick / 3.0f));
            piece(0.0f, length, thick - floorf(thick / 3.0f), thick);
        }
        else if (style == css::BorderStyle::Dashed || style == css::BorderStyle::Dotted)
        {
            const float dash = std::max(1.0f, style == css::BorderStyle::Dashed ? thick * 3.0f : thick);
            for (float at = 0.0f; at < length; at += dash * 2.0f)
                piece(at, std::min(length, at + dash), 0.0f, thick);
        }
        else
            piece(0.0f, length, 0.0f, thick);
    }

    // `top` and `bottom`: the part of the column being shown.
    void draw_box(DrawList* dl, const layout::Box& b, float top, float bottom, Vec2 origin, float scale) const
    {
        const float y0 = std::max(b.y0, top), y1 = std::min(b.y1, bottom);
        if (y1 <= y0)
            return;
        const auto at = [&](float x, float y) { return Vec2{ origin.x + x * scale, origin.y + y * scale }; };
        if (b.has_background)
            dl->add_rect_filled(at(b.x0, y0), at(b.x1, y1), b.background);
        if (b.y0 >= top)
            draw_edge(dl, at(b.x0, y0), at(b.x1, std::min(y1, y0 + b.border[css::kTop])), b.style[css::kTop],
                      b.color[css::kTop], true);
        if (b.y1 <= bottom)
            draw_edge(dl, at(b.x0, std::max(y0, y1 - b.border[css::kBottom])), at(b.x1, y1), b.style[css::kBottom],
                      b.color[css::kBottom], true);
        draw_edge(dl, at(b.x0, y0), at(b.x0 + b.border[css::kLeft], y1), b.style[css::kLeft], b.color[css::kLeft],
                  false);
        draw_edge(dl, at(b.x1 - b.border[css::kRight], y0), at(b.x1, y1), b.style[css::kRight],
                  b.color[css::kRight], false);
    }

    // Everything of the column between top and bottom, column (0, 0) at origin.
    void draw(DrawList* dl, float top, float bottom, Vec2 origin, float scale, int page)
    {
        for (const layout::Box& b : result.boxes)
        {
            // A box that crosses pages keeps the page margins clear.
            float from = top, to = bottom;
            if (page >= 0 && options.page_h > 0.0f)
            {
                if (b.y0 < top + options.margin)
                    from = top + options.margin;
                if (b.y1 > bottom - options.margin)
                    to = bottom - options.margin;
            }
            draw_box(dl, b, from, to, origin, scale);
        }
        for (const layout::Line& l : result.lines)
        {
            if (page >= 0 ? l.page != page : l.y + l.h <= top || l.y >= bottom)
                continue;
            draw_line(dl, l, origin, scale);
        }
        for (const layout::Marker& m : result.markers)
        {
            const layout::Line& l = result.lines[(size_t)m.line];
            if (page >= 0 ? l.page != page : l.y + l.h <= top || l.y >= bottom)
                continue;
            draw_marker(dl, m, l, origin, scale);
        }
    }
};

Document::Document() : d_(new DocumentImpl()) {}
Document::~Document() = default;

void Document::set_pictures(Pictures p)
{
    d_->pictures = std::move(p);
    d_->laid = false;
}

void Document::set_html(const char* begin, const char* end)
{
    d_->dom = html::parse(begin, end);
    d_->styled = d_->laid = false;
}

void Document::set_options(const Options& o)
{
    const Options& was = d_->options;
    if (o.font_px != was.font_px || o.text != was.text || o.link != was.link || o.page_w != was.page_w
        || o.page_h != was.page_h)
        d_->styled = false;
    d_->options = o;
    d_->laid = false;
}

const Options& Document::options() const { return d_->options; }

void Document::layout() { d_->layout(); }

int Document::page_count()
{
    layout();
    return d_->result.pages;
}

float Document::document_height()
{
    layout();
    return d_->result.height;
}

float Document::page_height() const { return d_->page_height(); }

int Document::length()
{
    layout();
    return d_->flow.length;
}

void Document::draw_page(DrawList* dl, int page, Vec2 origin, float scale)
{
    layout();
    const Options& o = d_->options;
    if (page < 0 || page >= d_->result.pages)
        return;
    const float height = d_->page_height();
    const float top = o.page_h > 0.0f ? (float)page * o.page_h : 0.0f;
    const Vec2 b{ origin.x + o.page_w * scale, origin.y + height * scale };
    if (d_->result.has_background)
        dl->add_rect_filled(origin, b, d_->result.background);
    else if (o.page_bg)
        dl->add_rect_filled(origin, b, o.page_bg);
    dl->push_clip(origin, b);
    d_->draw(dl, top, top + height, { origin.x, origin.y - top * scale }, scale, o.page_h > 0.0f ? page : -1);
    dl->pop_clip();
}

void Document::draw_range(DrawList* dl, float y0, float y1, Vec2 origin, float scale)
{
    layout();
    const Vec2 b{ origin.x + d_->options.page_w * scale, origin.y + (y1 - y0) * scale };
    dl->push_clip(origin, b);
    d_->draw(dl, y0, y1, { origin.x, origin.y - y0 * scale }, scale, -1);
    dl->pop_clip();
}

int Document::hit_test(float x, float y, bool exact)
{
    layout();
    const layout::Line* l = d_->line_near(x, y);
    if (!l)
        return exact || d_->flow.blocks.empty() ? -1 : 0;
    if (exact && (y < l->y || y >= l->y + l->h || x < l->x || x >= l->x + l->w))
        return -1;
    // Between the characters nearest x.
    int at = l->from;
    const std::u32string& text = d_->flow.blocks[(size_t)l->block].text;
    for (int i = l->g0; i < l->g1; ++i)
    {
        const layout::Glyph& g = d_->result.glyphs[(size_t)i];
        if (x < g.x + g.advance * 0.5f)
            break;
        at = std::min(l->to, g.at + 1);
    }
    // Past the end of a line is before what ended it.
    if (at > l->from && at == l->to && at <= (int)text.size()
        && (text[(size_t)at - 1] == flow::kLineBreak || (at < (int)text.size() && text[(size_t)at - 1] == ' ')))
        --at;
    return d_->position(l->block, at);
}

std::string Document::link_at(float x, float y)
{
    layout();
    const layout::Glyph* g = d_->glyph_at(x, y);
    if (!g || g->link < 0)
        return {};
    const std::string* href = d_->dom[g->link].attr("href");
    return href ? *href : std::string();
}

std::string Document::image_at(float x, float y)
{
    layout();
    const layout::Glyph* g = d_->glyph_at(x, y);
    if (!g || g->picture < 0)
        return {};
    const std::string* src = d_->dom[g->picture].attr("src");
    return src ? *src : std::string();
}

int Document::page_of_position(int pos)
{
    layout();
    if (d_->flow.blocks.empty())
        return 0;
    const int block = d_->block_at(pos);
    int page = 0;
    for (const layout::Line& l : d_->result.lines)
    {
        if (l.block != block || l.repeat)
            continue;
        if (d_->flow.blocks[(size_t)block].pos + l.start > pos)
            break;
        page = l.page;
    }
    return page;
}

int Document::first_position_of_page(int page)
{
    layout();
    int same = -1, later = -1;
    for (const layout::Line& l : d_->result.lines)
    {
        if (l.repeat || l.h <= 0.0f)
            continue;
        const int pos = d_->flow.blocks[(size_t)l.block].pos + l.start;
        if (l.page == page && (same < 0 || pos < same))
            same = pos;
        if (l.page > page && (later < 0 || pos < later))
            later = pos;
    }
    return same >= 0 ? same : later >= 0 ? later : std::max(0, d_->flow.length - 1);
}

int Document::position_of_anchor(const std::string& name)
{
    layout();
    const auto it = d_->flow.anchors.find(!name.empty() && name[0] == '#' ? name.substr(1) : name);
    return it == d_->flow.anchors.end() ? -1 : it->second;
}

float Document::y_of_position(int pos)
{
    layout();
    if (d_->flow.blocks.empty())
        return 0.0f;
    return d_->result.blocks[(size_t)d_->block_at(pos)].top;
}

const std::string& Document::title() const
{
    d_->layout();
    return d_->flow.title;
}

std::vector<BlockInfo> Document::dump()
{
    layout();
    std::vector<BlockInfo> out(d_->flow.blocks.size());
    for (size_t i = 0; i < out.size(); ++i)
    {
        out[i].pos = d_->flow.blocks[i].pos;
        out[i].len = d_->flow.blocks[i].len;
        out[i].top = d_->result.blocks[i].top;
        out[i].bottom = d_->result.blocks[i].bottom;
    }
    for (const layout::Line& l : d_->result.lines)
    {
        if (l.repeat)
            continue;
        BlockInfo& b = out[(size_t)l.block];
        b.lines.push_back({ l.x, l.y, l.w, l.start, l.len });
        for (int i = l.g0; i < l.g1; ++i)
        {
            const layout::Glyph& g = d_->result.glyphs[(size_t)i];
            if (g.picture >= 0)
                b.images.push_back({ d_->position(l.block, g.at), g.advance, g.height });
        }
    }
    return out;
}

} // namespace doc
} // namespace dil
