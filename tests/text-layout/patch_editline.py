"""One-off patch (kept per the intermediary-artifacts policy): the editor-line API
(caret, hit-testing, selection and drawing over a complex line) in dil_font.{h,cpp},
and not trimming a paragraph's last blanks in the complex path."""
import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def patch(path, edits):
    s = open(os.path.join(ROOT, path), encoding="utf-8", newline="").read()
    crlf = "\r\n" in s
    s = s.replace("\r\n", "\n")
    for old, new in edits:
        assert old in s, (path, old[:80])
        s = s.replace(old, new, 1)
    open(os.path.join(ROOT, path), "w", encoding="utf-8", newline="").write(s.replace("\n", "\r\n") if crlf else s)


patch("dil/render/dil_font.h", [
    ('''//-----------------------------------------------------------------------------
// The simple forms, which most text uses
//-----------------------------------------------------------------------------''', '''//-----------------------------------------------------------------------------
// A line of an editor
//-----------------------------------------------------------------------------
//
// What TextInput and TextEdit hold their text as -- code points -- laid out as one
// line, for the three things an editor asks of it: where the caret is at a
// position, which position is at an x, and where a selection is drawn. A line of
// plain left-to-right text is not laid out here (`cx` false): the editor goes on
// summing advances for it, as it always did. A line with a right-to-left
// character, a shaped script or an emoji (TEXT bidi, shaping, emoji) is, and then
// positions and x are not in the same order, so only these functions know.
struct EditLine
{
    bool                  cx  = false;
    bool                  rtl = false;      // the line's paragraph direction
    Layout                lay;              // one line
    std::string           u8;               // the text of [from, to)
    std::vector<uint32_t> cp_byte;          // byte of each code point of the range, then the end
    size_t                from = 0;         // where the range starts in the editor's text
};

// Whether code points [from, to) of `s` need the complex path.
bool edit_complex(const Style& st, const std::u32string& s, size_t from, size_t to);

// Lays them out into `e`, as one line however long, trailing blanks included.
void edit_layout(EditLine& e, const Style& st, const std::u32string& s, size_t from, size_t to);

float  edit_width(const EditLine& e);
// The x of the caret at position `pos` (from <= pos <= to), from the line's left edge.
float  edit_caret_x(const EditLine& e, size_t pos);
// The position nearest `x`.
size_t edit_position_at(const EditLine& e, float x);
// The stretches of the line [a, b) is drawn over, left to right: one or more.
void   edit_selection(const EditLine& e, size_t a, size_t b, std::vector<std::pair<float, float>>& out);
// Draws the line at `at`, [sel_a, sel_b) in `sel_col`.
void   edit_draw(DrawList* dl, const Style& st, const EditLine& e, Vec2 at, uint32_t col, size_t sel_a,
                 size_t sel_b, uint32_t sel_col);

//-----------------------------------------------------------------------------
// The simple forms, which most text uses
//-----------------------------------------------------------------------------'''),
    ('#include <string>\n#include <vector>\n', '#include <string>\n#include <utility>\n#include <vector>\n'),
])

patch("dil/render/dil_font.cpp", [
    ('''namespace detail {

int utf8_next(''', '''//-----------------------------------------------------------------------------
// A line of an editor
//-----------------------------------------------------------------------------

namespace {

std::string utf8_of_range(const std::u32string& s, size_t from, size_t to, std::vector<uint32_t>& cp_byte)
{
    std::string u8;
    u8.reserve((to - from) * 2);
    cp_byte.clear();
    for (size_t i = from; i < to; ++i)
    {
        cp_byte.push_back((uint32_t)u8.size());
        const char32_t c = s[i];
        if (c < 0x80)
            u8 += (char)c;
        else if (c < 0x800)
        {
            u8 += (char)(0xC0 | (c >> 6));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            u8 += (char)(0xE0 | (c >> 12));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else
        {
            u8 += (char)(0xF0 | (c >> 18));
            u8 += (char)(0x80 | ((c >> 12) & 0x3F));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
    }
    cp_byte.push_back((uint32_t)u8.size());
    return u8;
}

// The index (0-based, in the range) of the code point that starts at byte `b`, or the
// first one after it.
size_t cp_index_of_byte(const EditLine& e, uint32_t b)
{
    return (size_t)(std::lower_bound(e.cp_byte.begin(), e.cp_byte.end(), b) - e.cp_byte.begin());
}

// A cluster's code points, as indexes into the range: [lo, hi).
void cluster_cps(const EditLine& e, const Cluster& c, size_t& lo, size_t& hi)
{
    lo = cp_index_of_byte(e, c.byte_from);
    hi = cp_index_of_byte(e, c.byte_to);
    if (hi < lo)
        hi = lo;
}

// The x of a position inside a cluster, p in [lo, hi].
float x_in_cluster(const Cluster& c, size_t lo, size_t hi, size_t p)
{
    const float f = hi > lo ? (float)(p - lo) / (float)(hi - lo) : 0.0f;
    return c.rtl ? c.x1 - f * (c.x1 - c.x0) : c.x0 + f * (c.x1 - c.x0);
}

} // namespace

bool edit_complex(const Style& st, const std::u32string& s, size_t from, size_t to)
{
    if (!cx::enabled() || from >= to || to > s.size())
        return false;
    std::vector<uint32_t> unused;
    const std::string u8 = utf8_of_range(s, from, to, unused);
    return cx::needs_complex(u8.c_str(), u8.c_str() + u8.size(), st);
}

void edit_layout(EditLine& e, const Style& st, const std::u32string& s, size_t from, size_t to)
{
    e.from = from;
    e.u8   = utf8_of_range(s, from, to, e.cp_byte);
    e.lay  = Layout();
    Span one;
    one.from = 0;
    one.to   = e.u8.size();
    lay_out(e.lay, st, e.u8.c_str(), e.u8.c_str() + e.u8.size(), &one, 1, 0.0f, Wrap::None, 0, Elide::None);
    e.cx  = !e.lay.lines.empty() && e.lay.lines[0].cx;
    e.rtl = e.cx && e.lay.lines[0].rtl;
}

float edit_width(const EditLine& e)
{
    return e.lay.lines.empty() ? 0.0f : e.lay.lines[0].width;
}

float edit_caret_x(const EditLine& e, size_t pos)
{
    if (!e.cx || e.lay.lines.empty() || pos < e.from)
        return 0.0f;
    const Line& ln  = e.lay.lines[0];
    const size_t idx = pos - e.from;
    const size_t n   = e.cp_byte.size() - 1;
    if (idx >= n)
    {
        // The end of the text: the trailing edge of the last character, logically.
        const Cluster* last = nullptr;
        for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
            if (!last || e.lay.clusters[i].byte_to > last->byte_to)
                last = &e.lay.clusters[i];
        if (!last)
            return e.rtl ? ln.width : 0.0f;
        return last->rtl ? last->x0 : last->x1;
    }
    const uint32_t b = e.cp_byte[idx];
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = e.lay.clusters[i];
        if (b >= c.byte_from && b < c.byte_to)
        {
            size_t lo, hi;
            cluster_cps(e, c, lo, hi);
            return x_in_cluster(c, lo, hi, idx);
        }
    }
    return e.rtl ? ln.width : 0.0f;
}

size_t edit_position_at(const EditLine& e, float x)
{
    if (!e.cx || e.lay.lines.empty())
        return e.from;
    const Line& ln = e.lay.lines[0];
    size_t best = e.from;
    float  best_d = 1e30f;
    // The nearest position of any cluster: each one offers its characters' edges.
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = e.lay.clusters[i];
        if (c.byte_from == c.byte_to)
            continue;
        size_t lo, hi;
        cluster_cps(e, c, lo, hi);
        for (size_t p = lo; p <= hi; ++p)
        {
            const float d = fabsf(x_in_cluster(c, lo, hi, p) - x);
            if (d < best_d)
            {
                best_d = d;
                best   = e.from + p;
            }
        }
    }
    return best;
}

void edit_selection(const EditLine& e, size_t a, size_t b, std::vector<std::pair<float, float>>& out)
{
    out.clear();
    if (!e.cx || e.lay.lines.empty() || b <= a || a >= e.from + e.cp_byte.size() - 1 + 1)
        return;
    const Line& ln = e.lay.lines[0];
    const size_t ra = a > e.from ? a - e.from : 0, rb = b > e.from ? b - e.from : 0;
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = e.lay.clusters[i];
        if (c.byte_from == c.byte_to)
            continue;
        size_t lo, hi;
        cluster_cps(e, c, lo, hi);
        const size_t from = std::max(lo, ra), to = std::min(hi, rb);
        if (from >= to)
            continue;
        float x0 = x_in_cluster(c, lo, hi, from), x1 = x_in_cluster(c, lo, hi, to);
        if (x0 > x1)
            std::swap(x0, x1);
        out.emplace_back(x0, x1);
    }
    std::sort(out.begin(), out.end());
    std::vector<std::pair<float, float>> merged;
    for (const auto& r : out)
    {
        if (!merged.empty() && r.first <= merged.back().second + 0.5f)
            merged.back().second = std::max(merged.back().second, r.second);
        else
            merged.push_back(r);
    }
    out.swap(merged);
}

void edit_draw(DrawList* dl, const Style& st, const EditLine& e, Vec2 at, uint32_t col, size_t sel_a,
               size_t sel_b, uint32_t sel_col)
{
    Span spans[3];
    int  n = 0;
    const size_t cps = e.cp_byte.size() - 1;
    size_t ra = sel_a > e.from ? sel_a - e.from : 0, rb = sel_b > e.from ? sel_b - e.from : 0;
    ra = std::min(ra, cps);
    rb = std::min(rb, cps);
    if (rb > ra)
    {
        spans[n].from = 0;
        spans[n].to   = e.cp_byte[ra];
        ++n;
        spans[n].from    = e.cp_byte[ra];
        spans[n].to      = e.cp_byte[rb];
        spans[n].col     = sel_col;
        spans[n].has_col = true;
        ++n;
        spans[n].from = e.cp_byte[rb];
        spans[n].to   = e.u8.size();
        ++n;
    }
    else
    {
        spans[n].from = 0;
        spans[n].to   = e.u8.size();
        ++n;
    }
    draw(dl, st, e.lay, e.u8.c_str(), spans, n, at, col, 0, 0.0f);
}

namespace detail {

int utf8_next('''),
])

patch("dil/render/dil_textcx.h", [
    ('''#ifdef DIL_TEXT_BIDI

// Whether [b, e)''', '''#ifdef DIL_TEXT_BIDI

inline constexpr bool enabled() { return true; }

// Whether [b, e)'''),
    ('''#else

inline bool needs_complex''', '''#else

inline constexpr bool enabled() { return false; }
inline bool needs_complex'''),
])

patch("dil/render/dil_textcx.cpp", [
    ('''        // Trailing blanks are neither drawn nor measured.
        size_t line_end = end;
        while (line_end > ls && P.cl[(size_t)text[line_end - 1]].space)
            --line_end;''', '''        // The blanks a break drops are neither drawn nor measured; those at the end of
        // the paragraph are, as in a plain line.
        size_t line_end = end;
        if (end < T)
            while (line_end > ls && P.cl[(size_t)text[line_end - 1]].space)
                --line_end;'''),
])
print("patched")
