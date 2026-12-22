// Pair kerning in dil_font.cpp: which table a face's pairs come from (GPOS, or
// the kern table when GPOS has none, as Open Sans has it), and that every walk
// along a line -- measuring, wrapping, eliding, drawing, hit-testing, the complex
// path without a shaper, and an editor's sums of advances -- kerns the same way.
// Also, as the harness draws lines both ways: spans of two sizes on one
// baseline (font::Line::base), plain and complex.
// On the faces in the repository (Open Sans, Roboto Flex), so nothing is skipped.
//
//   .\tests\text-layout\kern-dtest.ps1
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_gpu.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "dil/test/dil_test.h"

namespace dil {
namespace gpu {

bool init() { return true; }
void shutdown() {}
void lost() {}
int  generation() { return 1; }
bool ready() { return true; }

static TextureId g_next = 1;
TextureId create_texture(int, int, Format, const void*) { return g_next++; }
void update_texture(TextureId, int, int, int, int, Format, const void*) {}
void destroy_texture(TextureId) {}
void render(const DrawList&, int, int) {}

const FrameStats& last_stats()
{
    static FrameStats s;
    return s;
}

} // namespace gpu
} // namespace dil

using namespace dil;

namespace {

constexpr float kPx = 40.0f;

std::string repo(const char* rel)
{
    std::string here = __FILE__;   // <repo>\tests\text-layout\kern_dtest.cpp
    for (int up = 0; up < 3; ++up)
    {
        const size_t cut = here.find_last_of("/\\");
        here = cut == std::string::npos ? std::string(".") : here.substr(0, cut);
    }
    return here + "/" + rel;
}

font::Face* open_sans()
{
    static font::Face* f = font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    return f;
}

font::Face* roboto()
{
    static font::Face* f = font::load_file(repo("dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    return f;
}

std::string str(float v)
{
    char b[32];
    snprintf(b, sizeof b, "%.3f", v);
    return b;
}

bool close(float a, float b, float slack = 0.001f) { return fabsf(a - b) <= slack; }

font::Style style(font::Face* f)
{
    font::Style st;
    st.face = f;
    st.px   = kPx;
    return st;
}

font::Layout lay(const font::Style& st, const std::string& s, float wrap_w = 0.0f, int max_lines = 0,
                 font::Elide elide = font::Elide::None)
{
    font::Layout l;
    font::lay_out(l, st, s.c_str(), s.c_str() + s.size(), wrap_w, font::Wrap::Word, max_lines, elide);
    return l;
}

// Where each character of an ASCII string is drawn from, as the rule has it:
// its kerning to the one before is added before it.
std::vector<float> pens(font::Face* f, const std::string& s)
{
    std::vector<float> x(s.size() + 1, 0.0f);
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (i > 0)
            x[i] += font::kern(f, (char32_t)s[i - 1], (char32_t)s[i], kPx);
        x[i + 1] = x[i] + font::advance(f, (char32_t)s[i], kPx);
    }
    return x;
}

// The left edge of each glyph quad drawn, in order.
std::vector<float> quad_lefts(const DrawList& dl)
{
    std::vector<float> out;
    const std::vector<DrawVert>& v = dl.vertices();
    for (size_t i = 0; i + 3 < v.size(); i += 4)
        out.push_back(fminf(fminf(v[i].pos.x, v[i + 1].pos.x), fminf(v[i + 2].pos.x, v[i + 3].pos.x)));
    return out;
}

std::vector<float> drawn(const font::Style& st, const std::string& s)
{
    const font::Layout l = lay(st, s);
    DrawList dl;
    dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
    font::frame_begin();
    font::draw(&dl, st, l, s.c_str(), nullptr, 0, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
    return quad_lefts(dl);
}

struct KerningOff
{
    KerningOff() { font::set_kerning(false); }
    ~KerningOff() { font::set_kerning(true); }
};

} // namespace

// Open Sans keeps its 18,694 pairs in the kern table and ships an empty GPOS,
// which stb asks first: it kerned nothing until the kern table answered.
DIL_TEST(Kern, open_sans_kerns_from_its_kern_table)
{
    font::Face* f = open_sans();
    EXPECT2(f != nullptr, "Open Sans loads from the repository");
    if (!f)
        return;
    const float s = font::detail::unit_scale(f, kPx);
    // Its kern table's own values, in font units.
    EXPECT2(close(font::kern(f, 'T', 'o', kPx), -143 * s), "To: " + str(font::kern(f, 'T', 'o', kPx)));
    EXPECT2(close(font::kern(f, 'P', '.', kPx), -266 * s), "P.: " + str(font::kern(f, 'P', '.', kPx)));
    EXPECT2(close(font::kern(f, 'A', 'V', kPx), -82 * s), "AV: " + str(font::kern(f, 'A', 'V', kPx)));
    EXPECT2(font::kern(f, 'a', 'v', kPx) == 0.0f, "av is not a pair");
    // ...and PathText's per-glyph kerning gets the same.
    const float g = font::detail::kern_px(f, font::detail::glyph_of(f, 'T'), font::detail::glyph_of(f, 'o'), kPx);
    EXPECT2(close(g, -143 * s), "PathText's To: " + str(g));
}

// Roboto Flex has no kern table: its pairs are GPOS pair adjustments.
DIL_TEST(Kern, roboto_kerns_from_gpos)
{
    font::Face* f = roboto();
    EXPECT2(f != nullptr, "Roboto Flex loads from the repository");
    if (!f)
        return;
    EXPECT2(font::kern(f, 'T', 'o', kPx) < -0.5f, "To: " + str(font::kern(f, 'T', 'o', kPx)));
    EXPECT2(font::kern(f, 'A', 'V', kPx) < -0.5f, "AV: " + str(font::kern(f, 'A', 'V', kPx)));
}

// The ASCII table and the map remember what the font says, for every pair.
DIL_TEST(Kern, remembered_pairs_are_the_fonts)
{
    for (font::Face* f : { open_sans(), roboto() })
    {
        if (!f)
            continue;
        int wrong = 0, pairs = 0;
        for (int round = 0; round < 2; ++round)   // asked, then remembered
            for (char32_t a = 0x20; a < 0x7F; ++a)
                for (char32_t b = 0x20; b < 0x7F; ++b)
                {
                    const float want = font::detail::kern_px(f, font::detail::glyph_of(f, a),
                                                             font::detail::glyph_of(f, b), kPx);
                    pairs += want != 0.0f && round == 0;
                    wrong += !close(font::kern(f, a, b, kPx), want);
                }
        const char32_t e = 0xE9, c = 0xE7;   // é, ç: past ASCII
        for (int round = 0; round < 2; ++round)
            for (char32_t a : { (char32_t)'T', (char32_t)'V', e, c })
                for (char32_t b : { e, c, (char32_t)'o' })
                {
                    const float want = font::detail::kern_px(f, font::detail::glyph_of(f, a),
                                                             font::detail::glyph_of(f, b), kPx);
                    wrong += !close(font::kern(f, a, b, kPx), want);
                }
        EXPECT2(wrong == 0, std::to_string(wrong) + " pairs differ from the font's");
        EXPECT2(pairs > 100, std::to_string(pairs) + " kerned ASCII pairs");
    }
    font::Face* f = open_sans();
    if (f)
        EXPECT2(font::kern(f, 'T', 0xE9, kPx) < 0.0f, "Té is kerned: " + str(font::kern(f, 'T', 0xE9, kPx)));
}

// A line is as wide as its advances and the kerning between them; with kerning
// off, its advances alone, as before DIL kerned.
DIL_TEST(Kern, line_width)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string s = "To P. AVATAR";
    const std::vector<float> x = pens(f, s);
    const float kerned = lay(style(f), s).lines[0].width;
    EXPECT2(close(kerned, x.back(), 0.01f), "kerned: " + str(kerned) + ", want " + str(x.back()));
    float plain = 0.0f;
    for (char c : s)
        plain += font::advance(f, (char32_t)c, kPx);
    EXPECT2(kerned < plain - 5.0f, "narrower than its advances: " + str(kerned) + " < " + str(plain));
    KerningOff off;
    const float unkerned = lay(style(f), s).lines[0].width;
    EXPECT2(close(unkerned, plain, 0.01f), "kerning off: " + str(unkerned) + ", want " + str(plain));
}

// A line breaks where the kerned text stops fitting.
DIL_TEST(Kern, wraps_where_kerned_text_fits)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string s = "To To To To";
    const float w = lay(style(f), s).lines[0].width;
    EXPECT2(lay(style(f), s, w + 0.01f).lines.size() == 1, "fits at its kerned width");
    KerningOff off;
    EXPECT2(lay(style(f), s, w + 0.01f).lines.size() == 2, "kerning off: the last word wraps");
}

// An elided line is cut to what fits kerned, and is as wide as it is drawn.
DIL_TEST(Kern, elides_to_fit)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string s = "AVATAR To To To To To";
    for (font::Elide e : { font::Elide::Right, font::Elide::Left, font::Elide::Middle })
    {
        const float          box = 200.0f;   // the text is about 300
        const font::Layout   l   = lay(style(f), s, box, 1, e);
        const font::Line&    ln  = l.lines[0];
        EXPECT2(ln.ellipsis != 0 && ln.width <= box, "elided within the box: " + str(ln.width));
        const float ew = font::advance(f, 0x2026, kPx);
        float want = ew + pens(f, s.substr(ln.from, ln.to - ln.from)).back();
        if (ln.ellipsis == 2)
            want += pens(f, s.substr(ln.from2, ln.to2 - ln.from2)).back();
        EXPECT2(close(ln.width, want, 0.01f), "width " + str(ln.width) + ", the pieces kerned " + str(want));
    }
}

// Each glyph is drawn where the line was measured to have it.
DIL_TEST(Kern, draws_where_it_measures)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string s = "AVATAR To P.";
    const std::vector<float> kerned = drawn(style(f), s);
    std::vector<float> unkerned;
    {
        KerningOff off;
        unkerned = drawn(style(f), s);
    }
    // A glyph moves by the kerning before it and before every glyph to its left.
    std::vector<float> moved;
    const std::vector<float> x = pens(f, s);
    float plain = 0.0f;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != ' ')
            moved.push_back(x[i] - plain);
        plain += font::advance(f, (char32_t)s[i], kPx);
    }
    EXPECT2(kerned.size() == moved.size() && unkerned.size() == moved.size(),
            "a quad a glyph: " + std::to_string(kerned.size()) + " of " + std::to_string(moved.size()));
    int wrong = 0;
    for (size_t i = 0; i < moved.size() && i < kerned.size() && i < unkerned.size(); ++i)
        wrong += !close(kerned[i] - unkerned[i], moved[i], 0.01f);
    EXPECT2(wrong == 0, std::to_string(wrong) + " glyphs drawn away from where they were measured");
}

// A point hits the character drawn there, and a character owns everything up
// to the next one, so a kerned pair leaves no gap.
DIL_TEST(Kern, hit_testing)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string  s = "AVATAR To";
    const font::Style  st = style(f);
    const font::Layout l = lay(st, s);
    const std::vector<float> x = pens(f, s);
    int wrong = 0;
    for (size_t i = 0; i < s.size(); ++i)
        for (float at : { x[i] + 0.05f, (x[i] + x[i + 1]) * 0.5f, x[i + 1] - 0.05f })
        {
            const size_t h = font::hit(st, l, s.c_str(), nullptr, 0, Vec2(0, 0), 0, 0.0f, Vec2(at, kPx * 0.5f));
            if (h != i)
            {
                ++wrong;
                fprintf(stderr, "  x %.2f: hit %d, want %d\n", at, (int)h, (int)i);
            }
        }
    EXPECT2(wrong == 0, std::to_string(wrong) + " points hit the wrong character");
}

// What TextInput and TextEdit lean on: they sum advances and kerning for the
// caret, and draw a selection or a rich run as a piece of the line from its
// caret position. The pieces land where the whole line draws them.
DIL_TEST(Kern, editor_pieces_line_up)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::u32string s  = U"AVATAR To P.";
    const std::string    u8 = "AVATAR To P.";
    const std::vector<float> x = pens(f, u8);
    const font::Style st = style(f);
    auto draw_pieces = [&](std::initializer_list<size_t> cuts) {
        DrawList dl;
        dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
        font::frame_begin();
        size_t from = 0;
        for (size_t to : cuts)
        {
            font::draw(&dl, st, Vec2(100.0f + x[from], 0.0f), 0xFFFFFFFFu, s, from, to);
            from = to;
        }
        return quad_lefts(dl);
    };
    const std::vector<float> whole = draw_pieces({ s.size() });
    const std::vector<float> cut   = draw_pieces({ 1, 2, 4, 7, 9, s.size() });   // inside kerned pairs
    EXPECT2(whole.size() == cut.size(), "the same glyphs");
    int wrong = 0;
    for (size_t i = 0; i < whole.size() && i < cut.size(); ++i)
        wrong += fabsf(whole[i] - cut[i]) > 1.0f;   // a piece starts on a whole pixel
    EXPECT2(wrong == 0, std::to_string(wrong) + " glyphs of a piece away from the whole line's");
}

// A line the complex path lays out without a shaper (TEXT bidi) is kerned as
// a plain one is: here, Latin in a right-to-left paragraph.
DIL_TEST(Kern, complex_line_kerns_as_plain)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    font::Style rtl = style(f);
    rtl.dir = 2;
    const std::string  s = "AVATAR To";
    const font::Layout c = lay(rtl, s);
    EXPECT2(c.lines.size() == 1 && c.lines[0].cx, "the complex path");
    const float plain = lay(style(f), s).lines[0].width;
    EXPECT2(close(c.lines[0].width, plain, 0.01f),
            "complex " + str(c.lines[0].width) + ", plain " + str(plain));
}

// A span three times the text's size: the line is as tall as it, and the small
// x and the big one sit on one baseline (font::Line::base) -- on a plain line
// and on one the complex path lays out alike. Before line boxes the big x hung
// from the line's top, its foot about 2 x 32 px below the small one's.
DIL_TEST(Kern, spans_of_two_sizes_share_a_baseline)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    const std::string s = "xx";
    font::Span big;
    big.from = 1;
    big.to   = 2;
    big.px   = kPx * 3.0f;
    for (int dir : { 0, 2 })
    {
        font::Style st = style(f);
        st.dir         = dir;
        font::Layout l;
        font::lay_out(l, st, s.c_str(), s.c_str() + s.size(), &big, 1, 0.0f, font::Wrap::None, 0,
                      font::Elide::None);
        const std::string path = dir ? "complex" : "plain";
        VERIFY2(l.lines.size() == 1 && l.lines[0].cx == (dir != 0), path + ": one line, on that path");
        const float want = floorf(font::ascent(f, big.px) + 0.5f);
        EXPECT2(close(l.lines[0].base, want) && l.lines[0].h > kPx * 2.0f && close(l.h, l.lines[0].h),
                path + ": baseline " + str(l.lines[0].base) + " (the big x's ascent " + str(want) + "), height " +
                    str(l.lines[0].h));

        DrawList dl;
        dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
        font::frame_begin();
        font::draw(&dl, st, l, s.c_str(), &big, 1, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
        // Each quad's height and foot: the taller one is the big x.
        const std::vector<DrawVert>& v = dl.vertices();
        VERIFY2(v.size() == 8, path + ": two glyph quads, " + std::to_string(v.size() / 4));
        float h[2], foot[2];
        for (int q = 0; q < 2; ++q)
        {
            float y0 = 1e9f, y1 = -1e9f;
            for (int k = 0; k < 4; ++k)
            {
                y0 = fminf(y0, v[(size_t)(q * 4 + k)].pos.y);
                y1 = fmaxf(y1, v[(size_t)(q * 4 + k)].pos.y);
            }
            h[q]    = y1 - y0;
            foot[q] = y1;
        }
        const int small = h[0] < h[1] ? 0 : 1;
        EXPECT2(fabsf(foot[small] - foot[1 - small]) <= 2.0f,
                path + ": the small x's foot at " + str(foot[small]) + ", the big one's at " + str(foot[1 - small]));
    }
}

namespace {

void put16(std::vector<uint8_t>& o, unsigned v)
{
    o.push_back((uint8_t)(v >> 8));
    o.push_back((uint8_t)v);
}

void put32(std::vector<uint8_t>& o, uint32_t v)
{
    put16(o, v >> 16);
    put16(o, v & 0xFFFF);
}

unsigned be16(const std::vector<uint8_t>& d, size_t at) { return ((unsigned)d[at] << 8) | d[at + 1]; }
uint32_t be32(const std::vector<uint8_t>& d, size_t at) { return ((uint32_t)be16(d, at) << 16) | be16(d, at + 2); }

// A GPOS whose one lookup, the `kern` feature's for every script, is an
// Extension (type 9) holding a pair adjustment of `first` then `second` by
// `units`: how Arial and Calibri keep their pairs, which stb does not read.
std::vector<uint8_t> extension_gpos(int first, int second, int units)
{
    std::vector<uint8_t> o;
    put16(o, 1), put16(o, 0);                       // version 1.0
    put16(o, 10), put16(o, 30), put16(o, 44);       // script, feature, lookup lists
    // ScriptList: DFLT, whose default LangSys has feature 0.
    put16(o, 1), put32(o, 0x44464C54), put16(o, 8);
    put16(o, 4), put16(o, 0);
    put16(o, 0), put16(o, 0xFFFF), put16(o, 1), put16(o, 0);
    // FeatureList: `kern`, lookup 0.
    put16(o, 1), put32(o, 0x6B65726E), put16(o, 8);
    put16(o, 0), put16(o, 1), put16(o, 0);
    // LookupList: one Extension lookup, its subtable a pair adjustment.
    put16(o, 1), put16(o, 4);
    put16(o, 9), put16(o, 0), put16(o, 1), put16(o, 8);
    put16(o, 1), put16(o, 2), put32(o, 8);
    // PairPos format 1: coverage at 18, the pair set at 12, x advance only.
    put16(o, 1), put16(o, 18), put16(o, 4), put16(o, 0), put16(o, 1), put16(o, 12);
    put16(o, 1), put16(o, (unsigned)second), put16(o, (unsigned)(units & 0xFFFF));
    put16(o, 1), put16(o, 1), put16(o, (unsigned)first);
    return o;
}

// `font` with its GPOS replaced by `gpos`: the table directory written again,
// each table 4-aligned. Checksums are left as they were; nothing here reads them.
std::vector<uint8_t> with_gpos(const std::vector<uint8_t>& font, const std::vector<uint8_t>& gpos)
{
    const unsigned count = be16(font, 4);
    struct Table
    {
        uint32_t             tag;
        std::vector<uint8_t> bytes;
    };
    std::vector<Table> tables;
    for (unsigned i = 0; i < count; ++i)
    {
        const size_t   rec = 12 + 16 * (size_t)i;
        const uint32_t tag = be32(font, rec);
        const uint32_t off = be32(font, rec + 8), len = be32(font, rec + 12);
        tables.push_back({ tag, tag == 0x47504F53 ? gpos
                                                  : std::vector<uint8_t>(font.begin() + off, font.begin() + off + len) });
    }
    std::vector<uint8_t> o(font.begin(), font.begin() + 12);
    size_t at = 12 + 16 * tables.size();
    for (const Table& t : tables)
    {
        put32(o, t.tag), put32(o, 0), put32(o, (uint32_t)at), put32(o, (uint32_t)t.bytes.size());
        at += (t.bytes.size() + 3) & ~(size_t)3;
    }
    for (const Table& t : tables)
    {
        o.insert(o.end(), t.bytes.begin(), t.bytes.end());
        o.resize((o.size() + 3) & ~(size_t)3, 0);
    }
    return o;
}

std::vector<uint8_t> read_all(const std::string& path)
{
    std::vector<uint8_t> d;
    if (FILE* fp = fopen(path.c_str(), "rb"))
    {
        uint8_t b[65536];
        for (size_t n; (n = fread(b, 1, sizeof b, fp)) > 0;)
            d.insert(d.end(), b, b + n);
        fclose(fp);
    }
    return d;
}

} // namespace

// Arial and Calibri keep their pairs in Extension lookups and a kern table as
// well. stb reads neither GPOS lookup, so a plain line kerns from the kern
// table; HarfBuzz applies the GPOS pairs, and a shaped run took the kern
// table's on top of them, kerning every pair twice.
DIL_TEST(Kern, gpos_in_an_extension_is_not_added_twice)
{
    font::Face* os = open_sans();
    if (!os)
        return;
    const std::vector<uint8_t> file = read_all(repo("tests/data/fonts/opensans.ttf"));
    const int T = font::detail::glyph_of(os, 'T'), o = font::detail::glyph_of(os, 'o');
    const std::vector<uint8_t> both = with_gpos(file, extension_gpos(T, o, -200));
    font::Face* f = font::load_memory(both.data(), both.size(), true);
    EXPECT2(f != nullptr, "Open Sans with an Extension GPOS loads");
    if (!f)
        return;
    const float s = font::detail::unit_scale(f, kPx);
    EXPECT2(font::detail::kerns_by_table(os), "Open Sans alone: the kern table is DIL's to add");
    EXPECT2(!font::detail::kerns_by_table(f), "with GPOS pairs, HarfBuzz's are the ones a shaped run has");
    EXPECT2(close(font::kern(f, 'T', 'o', kPx), -143 * s), "a plain line still kerns from the kern table: " +
                                                               str(font::kern(f, 'T', 'o', kPx)));
#ifdef DIL_TEXT_SHAPING
    font::Style rtl = style(f);
    rtl.dir = 2;   // the complex path: HarfBuzz shapes the Latin run
    const font::Layout c = lay(rtl, "To");
    const float want = font::advance(f, 'T', kPx) + font::advance(f, 'o', kPx) - 200 * s;
    EXPECT2(c.lines.size() == 1 && c.lines[0].cx, "the complex path");
    EXPECT2(close(c.lines[0].width, want, 0.05f),
            "shaped To: " + str(c.lines[0].width) + ", want " + str(want) + " (GPOS's -200 once)");
#endif
}

// A pair past ASCII is remembered only when the font has pairs starting with
// its first glyph; the rest answer 0 without a map entry, as CJK text, where
// the ideographs start none, filled the map a pair at a time. What is
// remembered is still what the font says.
DIL_TEST(Kern, pairs_nothing_starts_take_no_room)
{
    font::Face* f = open_sans();
    if (!f)
        return;
    int wrong = 0, kerned = 0;
    for (int round = 0; round < 2; ++round)   // asked, then remembered (or not)
        for (char32_t a = 0x0400; a < 0x0460; ++a)   // Cyrillic, which Open Sans kerns
            for (char32_t b = 0x0400; b < 0x0460; ++b)
            {
                const float want = font::detail::kern_px(f, font::detail::glyph_of(f, a),
                                                         font::detail::glyph_of(f, b), kPx);
                wrong += !close(font::kern(f, a, b, kPx), want);
                kerned += want != 0.0f && round == 0;
            }
    EXPECT2(wrong == 0, std::to_string(wrong) + " pairs differ from the font's");
    EXPECT2(kerned > 50, std::to_string(kerned) + " kerned Cyrillic pairs");
    // Ideographs, which Open Sans draws as its missing-glyph mark: no pair starts with it.
    const size_t before = font::detail::kern_pairs_held(f);
    int asked = 0;
    for (char32_t a = 0x4E00; a < 0x4E60; ++a)
        for (char32_t b = 0x4E00; b < 0x4E60; ++b, ++asked)
            wrong += font::kern(f, a, b, kPx) != 0.0f;
    const size_t held = font::detail::kern_pairs_held(f) - before;
    EXPECT2(wrong == 0, std::to_string(wrong) + " ideograph pairs kerned");
    EXPECT2(held == 0, std::to_string(held) + " ideograph pairs remembered of " + std::to_string(asked) + " asked");
}

// stb_truetype reads the tables at the offsets a file gives without a bounds
// check of its own, so a font cut short on its way -- a download, a copy made
// half way -- read past the end of its buffer, and with its table directory
// intact it even loaded (review 2026-11-04e). The file is refused instead;
// the whole of it still loads.
DIL_TEST(Kern, a_font_cut_short_is_refused)
{
    const std::vector<uint8_t> file = read_all(repo("tests/data/fonts/opensans.ttf"));
    if (file.size() < 4096)
        return;
    EXPECT2(font::load_memory(file.data(), file.size(), true) != nullptr, "the whole file loads");
    for (const size_t keep : { file.size() / 2, file.size() - 1, (size_t)4096, (size_t)300, (size_t)11 })
    {
        // A heap block of exactly what is left, so nothing past it is the font.
        std::vector<uint8_t> cut(file.begin(), file.begin() + (std::ptrdiff_t)keep);
        EXPECT2(font::load_memory(cut.data(), cut.size(), true) == nullptr,
                "cut to " + std::to_string(keep) + " of " + std::to_string(file.size()) + " bytes: refused");
    }
    // A table that says it runs past the end, with the file whole.
    std::vector<uint8_t> lying = file;
    const size_t tables = ((size_t)lying[4] << 8) | lying[5];
    for (size_t i = 0; i < tables; ++i)
    {
        uint8_t* rec = lying.data() + 12 + 16 * i;
        if (!memcmp(rec, "hmtx", 4))
        {
            rec[12] = rec[13] = 0x7F;   // its length, 2 GB
            break;
        }
    }
    EXPECT2(font::load_memory(lying.data(), lying.size(), true) == nullptr, "a table past the end: refused");
}

// face_style() and decoration_metrics() read OS/2's fsSelection 62 bytes in
// and post's underline fields 8 and 10 bytes in. A table shorter than that is
// a font that still loads; what lies past its end is not its own, and is the
// file's end for a table there (review 2026-11-05d: read regardless). Here the
// tables say they are short and the bytes past them say "italic" and "a 50 px
// underline": those bytes must not be read.
DIL_TEST(Kern, a_short_os2_or_post_table_is_not_read_past)
{
    std::vector<uint8_t> file = read_all(repo("tests/data/fonts/opensans.ttf"));
    if (file.size() < 4096)
        return;
    auto be16 = [&](size_t at) { return ((unsigned)file[at] << 8) | file[at + 1]; };
    auto be32 = [&](size_t at) { return ((uint32_t)be16(at) << 16) | be16(at + 2); };
    const size_t tables = be16(4);
    bool os2 = false, post = false;
    for (size_t i = 0; i < tables; ++i)
    {
        uint8_t* rec = file.data() + 12 + 16 * i;
        const uint32_t at = be32(12 + 16 * i + 8);
        if (!memcmp(rec, "OS/2", 4))
        {
            file[at + 62] = 0x00;
            file[at + 63] = 0x01;   // fsSelection: ITALIC
            rec[12] = rec[13] = rec[14] = 0;
            rec[15] = 6;            // as long as its version and xAvgCharWidth and usWeightClass
            os2 = true;
        }
        else if (!memcmp(rec, "post", 4))
        {
            file[at + 10] = 0x07;
            file[at + 11] = 0xD0;   // underlineThickness: 2000 units
            rec[12] = rec[13] = rec[14] = 0;
            rec[15] = 8;            // up to underlinePosition, not its thickness
            post = true;
        }
    }
    VERIFY2(os2 && post, "Open Sans has an OS/2 and a post table");

    font::Face* f = font::load_memory(file.data(), file.size(), true);
    VERIFY2(f != nullptr, "the font with short tables still loads");
    int  weight = 0;
    bool italic = true;
    font::face_style(f, &weight, &italic);
    COMPARE(weight, 400);
    EXPECT2(!italic, "fsSelection is past the OS/2 table: not read");

    float under = 0.0f, thick = 0.0f;
    font::decoration_metrics(f, 20.0f, 400, under, thick);
    EXPECT2(thick < 5.0f, "underlineThickness is past the post table: the formula instead (got " +
                              std::to_string(thick) + ")");
}
