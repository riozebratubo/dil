// Complex-text stage T: the complex path of dil_font.cpp (dil_textcx.cpp) -- bidi
// reordering, shaping with HarfBuzz, wrapping, eliding, hit-testing and drawing --
// on real faces from C:\Windows\Fonts (a test is skipped when its face is missing).
//
//   .\tests\text-layout\text-dtest.ps1 [-Shaping:$false]
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/render/dil_hyphen.h"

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

font::Face* face(const char* file)
{
    return font::load_file((std::string("C:/Windows/Fonts/") + file).c_str());
}

struct Laid
{
    font::Layout lay;
    std::string  text;
    font::Style  st;
};

Laid lay(font::Face* f, const char* utf8, float wrap_w = 0.0f, font::Wrap wrap = font::Wrap::Word,
         int max_lines = 0, font::Elide elide = font::Elide::None, uint8_t dir = 0, bool rtl_default = false)
{
    Laid l;
    l.text      = utf8;
    l.st.face   = f;
    l.st.px     = 20.0f;
    l.st.dir    = dir;
    l.st.rtl_default = rtl_default;
    font::lay_out(l.lay, l.st, l.text.c_str(), l.text.c_str() + l.text.size(), wrap_w, wrap, max_lines, elide);
    return l;
}

// The byte offsets of a line's clusters, left to right.
std::vector<uint32_t> visual_bytes(const Laid& l, size_t line)
{
    std::vector<uint32_t> out;
    const font::Line& ln = l.lay.lines[line];
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
        out.push_back(l.lay.clusters[i].byte_from);
    return out;
}

std::string str(const std::vector<uint32_t>& v)
{
    std::string s;
    for (uint32_t x : v)
        s += std::to_string(x) + " ";
    return s;
}

} // namespace

// "abc אבג def": the Hebrew word turns round in the middle of an LTR line.
DIL_TEST(Text, hebrew_in_latin)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // bytes: a0 b1 c2 ' '3 | א4-5 ב6-7 ג8-9 | ' '10 d11 e12 f13
    Laid l = lay(f, "abc \xD7\x90\xD7\x91\xD7\x92 def");
    EXPECT2(l.lay.lines.size() == 1 && l.lay.lines[0].cx, "one complex line");
    EXPECT2(!l.lay.lines[0].rtl, "left to right paragraph");
    const auto v = visual_bytes(l, 0);
    EXPECT2(str(v) == "0 1 2 3 8 6 4 10 11 12 13 ", "visual order: " + str(v));
    EXPECT2(l.lay.lines[0].width > 0.0f, "has a width");
}

// Review 2026-11-05c: a Text keeps its Layout and lays out into it again
// whenever its width or text changes. lay_out() started the lines over but
// not the complex lines' glyphs and clusters, which every relayout appended
// to -- a Hebrew label whose width animated grew by a line's glyphs a frame.
// A line limit that falls on a line break: it elides the last line alone, and the
// paragraphs after it were run together onto it ("abc", no ellipsis).
DIL_TEST(Text, a_line_limit_at_a_line_break_keeps_to_that_line)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid r = lay(f, "a\nb\nc", 1000.0f, font::Wrap::Word, 1, font::Elide::Right);
    EXPECT2(r.lay.lines.size() == 1 && r.lay.truncated, "one line, cut");
    EXPECT2(r.lay.lines[0].to == 1, "the line stops at its own line break");
    EXPECT2(r.lay.lines[0].ellipsis == 3, "and says there is more");
    Laid l = lay(f, "a\nb\nc", 1000.0f, font::Wrap::Word, 1, font::Elide::Left);
    EXPECT2(l.lay.lines[0].to == 1 && l.lay.lines[0].ellipsis == 0, "only Right elides across lines");
    Laid w = lay(f, "wwwwwwwwww\nb", 60.0f, font::Wrap::WordOrAny, 1, font::Elide::Right);
    EXPECT2(w.lay.lines[0].ellipsis == 3 && w.lay.lines[0].to < 10 && w.lay.lines[0].width <= 60.0f, "cut to fit inside the paragraph");

    // The same in a script that takes the complex path: its last line was laid
    // out by layout_elided(), which put an ellipsis only where the text did not
    // fit, so Hebrew cut at a line break said nothing of the lines after it.
    const char* heb = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D\n\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D";
    auto ellipsis_cluster = [](const Laid& x) {
        const font::Line& ln = x.lay.lines[0];
        bool has = false;
        for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
            has |= x.lay.clusters[i].byte_from == x.lay.clusters[i].byte_to;
        return has;
    };
    Laid h = lay(f, heb, 1000.0f, font::Wrap::Word, 1, font::Elide::Right);
    VERIFY2(h.lay.lines.size() == 1 && h.lay.truncated && h.lay.lines[0].cx, "one complex line, cut");
    EXPECT2(h.lay.lines[0].to == 8, "the complex line stops at its own line break");
    EXPECT2(ellipsis_cluster(h), "and says there is more, as a Latin line does");
    Laid hl = lay(f, heb, 1000.0f, font::Wrap::Word, 1, font::Elide::Left);
    EXPECT2(!ellipsis_cluster(hl), "only Right elides across lines, in complex text too");
    Laid all = lay(f, "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", 1000.0f, font::Wrap::Word, 1, font::Elide::Right);
    EXPECT2(!all.lay.truncated && !ellipsis_cluster(all), "a complex line that is the whole text gets none");
}

DIL_TEST(Text, relayout_into_the_same_layout_starts_over)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    const std::string text = "abc \xD7\x90\xD7\x91\xD7\x92 def";
    font::Style st;
    st.face = f;
    st.px   = 20.0f;
    font::Layout lay;
    font::lay_out(lay, st, text.c_str(), text.c_str() + text.size(), 0.0f, font::Wrap::None, 0, font::Elide::None);
    const size_t glyphs = lay.glyphs.size(), clusters = lay.clusters.size();
    VERIFY2(glyphs > 0 && clusters > 0, "a complex line");
    for (int i = 0; i < 5; ++i)
        font::lay_out(lay, st, text.c_str(), text.c_str() + text.size(), 300.0f + (float)i, font::Wrap::Word, 0,
                      font::Elide::None);
    EXPECT2(lay.glyphs.size() == glyphs, "the glyphs are the one line's: " + std::to_string(lay.glyphs.size()));
    EXPECT2(lay.clusters.size() == clusters, "and the clusters: " + std::to_string(lay.clusters.size()));
    EXPECT2(lay.lines.size() == 1 && lay.lines[0].g_from == 0, "the line's glyphs start at the first");
}

DIL_TEST(Text, latin_in_hebrew)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // אבג abc: RTL paragraph: from the left abc, space, then ג ב א.
    Laid l = lay(f, "\xD7\x90\xD7\x91\xD7\x92 abc");
    EXPECT2(l.lay.lines[0].rtl, "right to left paragraph");
    const auto v = visual_bytes(l, 0);
    EXPECT2(str(v) == "7 8 9 6 4 2 0 " || str(v) == "7 8 9 6 4 2 0 ", "visual order: " + str(v));
    // ...with that written out: a b c, the space (6), then ג (4) ב (2) א (0).
}

DIL_TEST(Text, plain_latin_is_untouched)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "Hello world, this is plain text", 120.0f);
    bool any_cx = false;
    for (const font::Line& ln : l.lay.lines)
        any_cx |= ln.cx;
    EXPECT2(!any_cx && l.lay.glyphs.empty(), "Latin text never takes the complex path");
}

DIL_TEST(Text, forced_direction)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // "ab!" forced right to left: the paragraph is level 1, so the ! goes to the left.
    Laid l = lay(f, "ab!", 0.0f, font::Wrap::None, 0, font::Elide::None, 2);
    EXPECT2(l.lay.lines[0].cx && l.lay.lines[0].rtl, "forced RTL runs the complex path");
    const auto v = visual_bytes(l, 0);
    EXPECT2(str(v) == "2 0 1 ", "! first, then ab: " + str(v));
}

DIL_TEST(Text, rtl_default_for_neutral_text)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // "123" has no strong character: the default decides.
    Laid a = lay(f, "123", 0.0f, font::Wrap::None, 0, font::Elide::None, 0, false);
    EXPECT2(!a.lay.lines[0].cx, "digits alone stay simple");
    Laid b = lay(f, "\xD7\x90 123", 0.0f, font::Wrap::None, 0, font::Elide::None, 0, true);
    EXPECT2(b.lay.lines[0].rtl, "a Hebrew letter makes it RTL");
}

DIL_TEST(Text, wraps_right_to_left_text)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    std::string heb;
    for (int i = 0; i < 12; ++i)
        heb += "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D ";
    Laid l = lay(f, heb.c_str(), 160.0f);
    EXPECT2(l.lay.lines.size() > 3, "wrapped into several lines: " + std::to_string(l.lay.lines.size()));
    bool fits = true, contiguous = true;
    size_t prev_to = 0;
    for (const font::Line& ln : l.lay.lines)
    {
        if (ln.width > 160.5f)
            fits = false;
        if (ln.from < prev_to)
            contiguous = false;
        prev_to = ln.to;
        EXPECT2(ln.rtl, "each line is RTL");
    }
    EXPECT2(fits, "no line is wider than the box");
    EXPECT2(contiguous, "lines follow each other in the text");
}

DIL_TEST(Text, elides_complex_text)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    std::string heb;
    for (int i = 0; i < 10; ++i)
        heb += "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D ";
    Laid r = lay(f, heb.c_str(), 100.0f, font::Wrap::None, 0, font::Elide::Right);
    EXPECT2(r.lay.truncated, "truncated");
    EXPECT2(r.lay.lines.size() == 1 && r.lay.lines[0].width <= 100.5f, "fits in 100 px: " + std::to_string(r.lay.lines[0].width));
    // The last cluster drawn is the ellipsis, which stands for no text.
    const font::Line& ln = r.lay.lines[0];
    bool has_ellipsis = false;
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
        has_ellipsis |= r.lay.clusters[i].byte_from == r.lay.clusters[i].byte_to;
    EXPECT2(has_ellipsis, "an ellipsis cluster");

    Laid m = lay(f, heb.c_str(), 100.0f, font::Wrap::None, 0, font::Elide::Middle);
    EXPECT2(m.lay.lines[0].width <= 100.5f, "middle elide fits");
    Laid lft = lay(f, heb.c_str(), 100.0f, font::Wrap::None, 0, font::Elide::Left);
    EXPECT2(lft.lay.lines[0].width <= 100.5f, "left elide fits");

    // Two lines of Arabic cut to one.
    Laid two = lay(f, (heb + heb).c_str(), 150.0f, font::Wrap::Word, 1, font::Elide::Right);
    EXPECT2(two.lay.lines.size() == 1 && two.lay.truncated, "max_lines 1");
    EXPECT2(two.lay.lines[0].width <= 150.5f, "and the one line fits");
}

DIL_TEST(Text, hit_testing)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "abc \xD7\x90\xD7\x91\xD7\x92 def");
    const font::Line& ln = l.lay.lines[0];
    // Every cluster's middle hits its own byte.
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const font::Cluster& c = l.lay.clusters[i];
        if (c.x1 - c.x0 < 1.0f)
            continue;
        const size_t at = font::hit(l.st, l.lay, l.text.c_str(), nullptr, 0, Vec2(0, 0), 0, 0.0f,
                                    Vec2((c.x0 + c.x1) * 0.5f, 2.0f));
        EXPECT2(at == c.byte_from, "hit " + std::to_string(c.byte_from) + " got " + std::to_string(at));
    }
}

DIL_TEST(Text, draws_glyphs)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85");   // سلام
    DrawList dl;
    dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
    font::frame_begin();
    font::draw(&dl, l.st, l.lay, l.text.c_str(), nullptr, 0, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
    EXPECT2(dl.vertices().size() >= 3 * 4, "quads were drawn: " + std::to_string(dl.vertices().size()));
}

// Review 2026-11-21d: a complex line's underline found each cluster's glyphs
// by a search from the line's start (clusters x glyphs per line, per paint);
// now one cursor moves along both. Every underlined cluster still gets its
// piece of line -- the right-to-left run's clusters too, which come in visual
// order -- and the clusters outside the span get none.
DIL_TEST(Text, underline_every_cluster_of_a_complex_line)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // bytes: a0 b1 c2 ' '3 | א4-5 ב6-7 ג8-9 | ' '10 d11 e12 f13
    const std::string text = "abc \xD7\x90\xD7\x91\xD7\x92 def";
    font::Style       st;
    st.face = f;
    st.px   = 20.0f;
    const auto vertices = [&](size_t from, size_t to, uint8_t deco) {
        font::Span sp;
        sp.from = from;
        sp.to   = to;
        sp.deco = deco;
        font::Layout lay;
        font::lay_out(lay, st, text.c_str(), text.c_str() + text.size(), &sp, 1, 0.0f, font::Wrap::None, 0,
                      font::Elide::None);
        EXPECT2(lay.lines.size() == 1 && lay.lines[0].cx, "one complex line");
        DrawList dl;
        dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
        font::frame_begin();
        font::draw(&dl, st, lay, text.c_str(), &sp, 1, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
        return dl.vertices().size();
    };
    const size_t plain = vertices(0, text.size(), 0);
    const size_t all   = vertices(0, text.size(), font::kUnderline);
    const size_t heb   = vertices(4, 10, font::kUnderline);
    const size_t tail  = vertices(10, text.size(), font::kStrikeOut);
    EXPECT2(all == plain + 11 * 4, "all 11 clusters underlined: " + std::to_string(all) + " vs " + std::to_string(plain));
    EXPECT2(heb == plain + 3 * 4, "the 3 Hebrew clusters: " + std::to_string(heb) + " vs " + std::to_string(plain));
    EXPECT2(tail == plain + 4 * 4, "' def' struck out: " + std::to_string(tail) + " vs " + std::to_string(plain));
}

// Lines a fractional height apart each start on a whole pixel, as the first
// does: a glyph bitmap between two rows is smeared across both. And a point
// hits the line that is drawn there.
DIL_TEST(Text, lines_land_on_whole_pixels)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    font::Style st;
    st.face        = f;
    st.px          = 20.0f;
    st.line_height = 17.5f;
    const std::string text = "Hx\nHx\nHx\nHx";
    font::Layout lay;
    font::lay_out(lay, st, text.c_str(), text.c_str() + text.size(), 0.0f, font::Wrap::None, 0,
                  font::Elide::None);
    VERIFY2(lay.lines.size() == 4, "four lines");

    DrawList dl;
    dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
    font::frame_begin();
    font::draw(&dl, st, lay, text.c_str(), nullptr, 0, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
    VERIFY2(!dl.vertices().empty(), "glyphs were drawn");
    const float first = dl.vertices()[0].pos.y - floorf(dl.vertices()[0].pos.y);
    bool same = true;
    for (const DrawVert& v : dl.vertices())
        same &= fabsf((v.pos.y - floorf(v.pos.y)) - first) < 0.001f;
    EXPECT2(same, "every line's glyphs sit as the first line's do");

    for (size_t i = 0; i < lay.lines.size(); ++i)
    {
        const float top = font::line_offset(i, 17.5f);
        EXPECT2(top == floorf(top), "line " + std::to_string(i) + " starts on a whole pixel");
        // Its first row and its last, the one before the next line's.
        for (float y : { top, font::line_offset(i + 1, 17.5f) - 0.5f })
        {
            const size_t at = font::hit(st, lay, text.c_str(), nullptr, 0, Vec2(0, 0), 0, 0.0f, Vec2(2.0f, y));
            EXPECT2(at == lay.lines[i].from,
                    "y " + std::to_string(y) + " hits line " + std::to_string(i) + ", got byte " +
                        std::to_string(at));
        }

    }
}


#ifdef DIL_TEXT_SHAPING
// لا is lam + alef: Arial joins them into one glyph (the lam-alef ligature).
DIL_TEST(Text, arabic_ligature)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "\xD9\x84\xD8\xA7");
    const font::Line& ln = l.lay.lines[0];
    EXPECT2(ln.c_to - ln.c_from == 1, "one cluster for lam-alef: " + std::to_string(ln.c_to - ln.c_from));
    EXPECT2(ln.g_to - ln.g_from == 1, "one glyph: " + std::to_string(ln.g_to - ln.g_from));
}

// A joined word is not the isolated letters: the last letter of a word is drawn with a
// different glyph from the one in the middle.
DIL_TEST(Text, arabic_joining)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid word = lay(f, "\xD8\xA8\xD8\xA8\xD8\xA8");   // بببب three beh
    Laid one  = lay(f, "\xD8\xA8");
    std::vector<uint32_t> g3, g1;
    for (uint32_t i = word.lay.lines[0].g_from; i < word.lay.lines[0].g_to; ++i)
        g3.push_back(word.lay.glyphs[i].gid);
    g1.push_back(one.lay.glyphs[one.lay.lines[0].g_from].gid);
    std::string ids;
    for (uint32_t g : g3)
        ids += std::to_string(g) + " ";
    EXPECT2(g3.size() == 3, "three glyphs: " + ids + "| isolated " + std::to_string(g1[0]));
    EXPECT2(g3.size() == 3 && g3[0] != g3[1],
            "the final form is not the medial one: " + ids + "isolated " + std::to_string(g1[0]));
}

// Devanagari "कि": the i-matra is drawn before its consonant.
DIL_TEST(Text, devanagari_reordering)
{
    font::Face* f = face("Nirmala.ttc");
    if (!f)
        return;
    Laid l = lay(f, "\xE0\xA4\x95\xE0\xA4\xBF");
    const font::Line& ln = l.lay.lines[0];
    EXPECT2(ln.c_to - ln.c_from == 1, "one cluster: " + std::to_string(ln.c_to - ln.c_from));
    EXPECT2(ln.g_to - ln.g_from == 2, "two glyphs: " + std::to_string(ln.g_to - ln.g_from));
}

// A combining accent is placed over its base, not after it.
DIL_TEST(Text, combining_mark)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "e\xCC\x81");   // e + combining acute
    const font::Line& ln = l.lay.lines[0];
    EXPECT2(ln.c_to - ln.c_from == 1, "one cluster for base and mark");
}
#endif

namespace {
std::u32string u32(const char* utf8)
{
    std::u32string out;
    for (const char* s = utf8; *s;)
    {
        const unsigned char c = (unsigned char)*s;
        char32_t cp;
        int n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else { cp = c & 0x07; n = 4; }
        for (int i = 1; i < n; ++i)
            cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
        out += cp;
        s += n;
    }
    return out;
}
} // namespace

// What an editor asks of a complex line: where the caret is, and the position at an x.
DIL_TEST(EditLine, caret_and_position)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    font::Style st;
    st.face = f;
    st.px   = 20.0f;
    // abc אבג def: a b c _ | alef bet gimel | _ d e f
    const std::u32string s = u32("abc אבג def");
    EXPECT2(font::edit_complex(st, s, 0, s.size()), "needs the complex path");
    font::EditLine e;
    font::edit_layout(e, st, s, 0, s.size());
    EXPECT2(e.cx && !e.rtl, "a complex left-to-right line");

    // The caret before each Latin letter is where that letter starts, left to right.
    const float x_a = font::edit_caret_x(e, 0), x_b = font::edit_caret_x(e, 1), x_c = font::edit_caret_x(e, 2);
    EXPECT2(x_a == 0.0f && x_b > x_a && x_c > x_b, "abc runs to the right");
    // The Hebrew run reads right to left: position 4 (alef) is at its right edge, 6 (gimel's end) at its left.
    const float x_alef = font::edit_caret_x(e, 4), x_gimel_end = font::edit_caret_x(e, 7);
    EXPECT2(x_alef > x_gimel_end, "alef is to the right of the end of gimel");
    const float x_d = font::edit_caret_x(e, 8);
    EXPECT2(x_d > x_alef - 0.5f, "d starts where the Hebrew ends on the right");
    // The end of the text.
    EXPECT2(font::edit_caret_x(e, s.size()) >= x_d, "the end is past d");

    // Every position's own x finds that position again.
    for (size_t p = 0; p <= s.size(); ++p)
    {
        const size_t at = font::edit_position_at(e, font::edit_caret_x(e, p));
        // Two positions can share an x where direction changes; the x must be the same.
        EXPECT2(font::edit_caret_x(e, at) == font::edit_caret_x(e, p),
                "position " + std::to_string(p) + " found " + std::to_string(at));
    }

    // Selecting the Hebrew word gives one stretch as wide as the word.
    std::vector<std::pair<float, float>> rects;
    font::edit_selection(e, 4, 7, rects);
    EXPECT2(rects.size() == 1, "one stretch for a word: " + std::to_string(rects.size()));
    if (!rects.empty())
        EXPECT2(fabsf(rects[0].second - rects[0].first - (x_alef - x_gimel_end)) < 0.6f, "as wide as the word");

    // A selection that runs across the direction change is two stretches.
    font::edit_selection(e, 2, 6, rects);   // c, space, alef, bet
    EXPECT2(rects.size() == 2, "two stretches across a turn: " + std::to_string(rects.size()));
}

DIL_TEST(EditLine, right_to_left_line)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    font::Style st;
    st.face = f;
    st.px   = 20.0f;
    const std::u32string s = u32("אבג");   // alef bet gimel
    font::EditLine e;
    font::edit_layout(e, st, s, 0, s.size());
    EXPECT2(e.cx && e.rtl, "a right-to-left line");
    // The first letter is at the right edge, the end of the text at the left.
    EXPECT2(font::edit_caret_x(e, 0) > font::edit_caret_x(e, 2), "alef is right of bet");
    EXPECT2(font::edit_caret_x(e, 3) == 0.0f, "the end is at the left");
    EXPECT2(font::edit_caret_x(e, 0) == font::edit_width(e), "the start is at the right");
    EXPECT2(font::edit_position_at(e, 0.0f) == 3, "the far left is the end");
    EXPECT2(font::edit_position_at(e, font::edit_width(e)) == 0, "the far right is the start");
}

// Text.WordWrap breaks only between words: a word wider than the line
// runs past it, on a line of its own. Text.Wrap breaks it where it must. Both
// on the plain path and on a complex (right-to-left) paragraph.
DIL_TEST(Text, word_wrap_never_breaks_inside_a_word)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    const char* const long_word = "Supercalifragilisticexpialidocious";
    const std::string text      = std::string("hi ") + long_word + " end";
    Laid w = lay(f, text.c_str(), 120.0f, font::Wrap::Word);
    VERIFY2(w.lay.lines.size() == 3, "hi / the word / end: " + std::to_string(w.lay.lines.size()) + " lines");
    const font::Line& ln = w.lay.lines[1];
    EXPECT2(w.text.substr(ln.from, ln.to - ln.from) == long_word, "the long word whole on its own line");
    EXPECT2(ln.width > 120.0f, "and past the width");

    Laid a = lay(f, text.c_str(), 120.0f, font::Wrap::WordOrAny);
    EXPECT2(a.lay.lines.size() > 3, "Text.Wrap breaks it");
    for (const font::Line& l : a.lay.lines)
        EXPECT2(l.width <= 120.5f, "every Text.Wrap line fits");

    // A word that fits still moves to the next line whole.
    Laid two = lay(f, "alpha beta gamma", 70.0f, font::Wrap::Word);
    for (const font::Line& l : two.lay.lines)
        EXPECT2(two.text.substr(l.from, l.to - l.from).find(' ') == std::string::npos ||
                    l.width <= 70.5f, "words that fit wrap as before");

    // Hebrew, laid out by the complex path: one long word after a short one.
    const std::string heb_word = "אבגדהוזחטיכלמנסעפצקרשת";
    const std::string heb      = "אב " + heb_word;
    Laid h = lay(f, heb.c_str(), 60.0f, font::Wrap::Word);
    VERIFY2(h.lay.lines.size() == 2, "the short word, then the long one: " + std::to_string(h.lay.lines.size()));
    EXPECT2(h.lay.lines[1].width > 60.0f, "the long Hebrew word is not broken");
}

// A line a newline ends is as wide as its last character that is not a blank,
// as in the reference (the reference run: "abc   \nxy" lays its first line out 32.2 wide, as "abc"),
// so an alignment lines up the text and not the blanks after it. The text's
// last line keeps them, as the does (48.9 for "abc   "). A right-to-left
// line has them at its left end, where they hang off the line.
DIL_TEST(Text, newline_drops_trailing_blanks_from_width)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    const float abc = lay(f, "abc", 0.0f, font::Wrap::None).lay.lines[0].width;

    Laid two = lay(f, "abc   \nxy", 0.0f, font::Wrap::None);
    VERIFY2(two.lay.lines.size() == 2, "two lines");
    EXPECT2(fabsf(two.lay.lines[0].width - abc) < 0.01f,
            "the first line is as wide as \"abc\": " + std::to_string(two.lay.lines[0].width));
    EXPECT2(two.lay.lines[0].to == 6, "its blanks are still on it");
    EXPECT2(fabsf(two.lay.w - abc) < 0.01f, "and the text is no wider");

    Laid crlf = lay(f, "abc \t\r\nxy", 0.0f, font::Wrap::None);
    EXPECT2(fabsf(crlf.lay.lines[0].width - abc) < 0.01f, "a tab and a CR before the break as well");

    Laid last = lay(f, "abc   ", 0.0f, font::Wrap::None);
    EXPECT2(last.lay.lines[0].width > abc + 1.0f, "the last line keeps its blanks");

    const char* heb = "אבג";
    const float hw  = lay(f, heb, 0.0f, font::Wrap::None).lay.lines[0].width;
    Laid rtl = lay(f, (std::string(heb) + "   \nxy").c_str(), 0.0f, font::Wrap::None);
    VERIFY2(rtl.lay.lines.size() == 2 && rtl.lay.lines[0].cx && rtl.lay.lines[0].rtl, "a right-to-left line");
    const font::Line& r0 = rtl.lay.lines[0];
    EXPECT2(fabsf(r0.width - hw) < 0.01f, "as wide as its letters: " + std::to_string(r0.width));
    float letters0 = 1e9f, blanks1 = -1e9f;
    for (uint32_t i = r0.c_from; i < r0.c_to; ++i)
    {
        const font::Cluster& c = rtl.lay.clusters[i];
        if (rtl.text[c.byte_from] == ' ')
            blanks1 = fmaxf(blanks1, c.x1);
        else
            letters0 = fminf(letters0, c.x0);
    }
    EXPECT2(fabsf(letters0) < 0.01f, "its letters start the line: " + std::to_string(letters0));
    EXPECT2(blanks1 <= 0.01f, "and its blanks hang off its left end: " + std::to_string(blanks1));
}

// maximumLineCount with no elide shows the first lines and nothing else: the
// rest is not run together onto the last line.
DIL_TEST(Text, line_limit_without_elide_drops_the_rest)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid para = lay(f, "one\ntwo\nthree\nfour", 0.0f, font::Wrap::None, 2);
    VERIFY2(para.lay.lines.size() == 2 && para.lay.truncated, "two lines, truncated");
    const font::Line& last = para.lay.lines[1];
    EXPECT2(para.text.substr(last.from, last.to - last.from) == "two", "the second line is \"two\" alone");

    Laid wrapped = lay(f, "alpha beta gamma delta epsilon zeta eta theta", 120.0f, font::Wrap::Word, 2);
    VERIFY2(wrapped.lay.lines.size() == 2, "two lines");
    EXPECT2(wrapped.lay.w <= 120.5f, "no line past the width: " + std::to_string(wrapped.lay.w));

    // With an ellipsis the last line still carries on to it, and fits.
    Laid el = lay(f, "alpha beta gamma delta epsilon zeta eta theta", 120.0f, font::Wrap::Word, 2,
                  font::Elide::Right);
    VERIFY2(el.lay.lines.size() == 2, "two lines, elided");
    EXPECT2(el.lay.lines[1].ellipsis == 3 && el.lay.lines[1].width <= 120.5f, "the last ends in an ellipsis");
}

// A tab moves to the next stop, 80 px apart from the line's start (the reference's
// default tabStopDistance, measured with the reference run), and draws nothing: no face
// has a glyph for it, and its missing-glyph box was drawn. An editor's style
// (tab_stops off) keeps it a space wide, as its caret measures it.
DIL_TEST(Text, tab_moves_to_the_next_stop)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    const float b = font::advance(f, U'b', 20.0f);
    Laid one = lay(f, "a\tb", 0.0f, font::Wrap::None);
    VERIFY2(one.lay.lines.size() == 1, "one line");
    EXPECT2(fabsf(one.lay.lines[0].width - (80.0f + b)) < 0.5f,
            "b starts on the stop at 80: width " + std::to_string(one.lay.lines[0].width));
    Laid two = lay(f, "a\t\tb", 0.0f, font::Wrap::None);
    EXPECT2(fabsf(two.lay.lines[0].width - (160.0f + b)) < 0.5f,
            "two tabs, the second stop: width " + std::to_string(two.lay.lines[0].width));
    Laid lines = lay(f, "abc\n\tb", 0.0f, font::Wrap::None);
    VERIFY2(lines.lay.lines.size() == 2, "two lines");
    EXPECT2(fabsf(lines.lay.lines[1].width - (80.0f + b)) < 0.5f, "each line counts from its own start");

    const size_t at = font::hit(one.st, one.lay, one.text.c_str(), nullptr, 0, Vec2(0, 0), 0, 0.0f,
                                Vec2(80.0f + b * 0.5f, 2.0f));
    EXPECT2(at == 2, "a point on the b hits it: " + std::to_string(at));

    // Drawn: the same glyphs as "ab".
    auto quads = [&](const Laid& l) {
        DrawList dl;
        dl.begin(ClipRect{ 0.0f, 0.0f, 4000.0f, 4000.0f });
        font::frame_begin();
        font::draw(&dl, l.st, l.lay, l.text.c_str(), nullptr, 0, Vec2(0, 0), 0xFFFFFFFFu, 0, 0.0f);
        return dl.vertices().size();
    };
    const size_t ab = quads(lay(f, "ab", 0.0f, font::Wrap::None));
    EXPECT2(quads(one) == ab, "no glyph for the tab: " + std::to_string(quads(one)) + " vertices, \"ab\" " +
                                  std::to_string(ab));
    // A shaped line (Hebrew) draws it as the space it is shaped as.
    EXPECT2(quads(lay(f, "\xD7\x90\t\xD7\x91", 0.0f, font::Wrap::None)) ==
                quads(lay(f, "\xD7\x90 \xD7\x91", 0.0f, font::Wrap::None)),
            "a shaped line draws no box for the tab");

    Laid ed;
    ed.text         = "a\tb";
    ed.st.face      = f;
    ed.st.px        = 20.0f;
    ed.st.tab_stops = false;
    font::lay_out(ed.lay, ed.st, ed.text.c_str(), ed.text.c_str() + ed.text.size(), 0.0f, font::Wrap::None, 0,
                  font::Elide::None);
    const float sp = font::advance(f, U'a', 20.0f) + font::advance(f, U' ', 20.0f) + b;
    EXPECT2(fabsf(ed.lay.lines[0].width - sp) < 0.5f, "tab_stops off: a space wide");
    EXPECT2(fabsf(font::advance(f, U'\t', 20.0f) - font::advance(f, U' ', 20.0f)) < 0.01f,
            "and advance() says so");
}

#ifdef DIL_TEXT_HYPHEN
namespace {
// The break points of a word as "hy-phen-ation".
std::string broken(const char* lang, const char* word)
{
    const hyph::Patterns* p = hyph::find(lang);
    if (!p)
        return "(no patterns)";
    std::u32string w;
    for (const char* s = word; *s; ++s)
        w += (char32_t)(unsigned char)*s;
    std::vector<uint8_t> allowed(w.size() + 1);
    hyph::hyphenate(*p, w.data(), w.size(), allowed.data());
    std::string out;
    for (size_t i = 0; i < w.size(); ++i)
    {
        if (i && allowed[i])
            out += '-';
        out += (char)w[i];
    }
    return out;
}
} // namespace

DIL_TEST(Hyphen, english_patterns)
{
    EXPECT2(broken("en", "hyphenation") == "hy-phen-ation", "hyphenation: " + broken("en", "hyphenation"));
    EXPECT2(broken("en", "algorithm") == "al-go-rithm", "algorithm: " + broken("en", "algorithm"));
    EXPECT2(broken("en", "associate") == "as-so-ciate", "an exception: " + broken("en", "associate"));
    EXPECT2(broken("en", "cat") == "cat", "short words are left alone");
    EXPECT2(broken("en-US", "algorithm") == "al-go-rithm", "en-US finds en");
    EXPECT2(broken("fr", "x") == "(no patterns)", "no table linked for fr");
}

DIL_TEST(Hyphen, german_patterns)
{
    EXPECT2(broken("de", "Silbentrennung") == "Sil-ben-tren-nung", "Silbentrennung: " + broken("de", "Silbentrennung"));
}

DIL_TEST(Hyphen, breaks_a_line)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l;
    l.text = "hyphenation algorithms internationalization";
    l.st.face = f;
    l.st.px = 20.0f;
    l.st.hyphenate = true;
    l.st.lang = "en";
    font::lay_out(l.lay, l.st, l.text.c_str(), l.text.c_str() + l.text.size(), 110.0f, font::Wrap::Word, 0,
                  font::Elide::None);
    bool any = false, fits = true;
    for (const font::Line& ln : l.lay.lines)
    {
        any |= ln.hyphen;
        fits &= ln.width <= 110.5f;
    }
    EXPECT2(l.lay.lines.size() >= 3, "several lines: " + std::to_string(l.lay.lines.size()));
    EXPECT2(any, "a word was broken with a hyphen");
    EXPECT2(fits, "every line, hyphen included, fits");

    // The same text without hyphenation has none.
    Laid n = l;
    n.st.hyphenate = false;
    font::lay_out(n.lay, n.st, n.text.c_str(), n.text.c_str() + n.text.size(), 110.0f, font::Wrap::Word, 0,
                  font::Elide::None);
    bool none = true;
    for (const font::Line& ln : n.lay.lines)
        none &= !ln.hyphen;
    EXPECT2(none, "no hyphens unless asked");
}

DIL_TEST(Hyphen, soft_hyphen)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    // Donau + soft hyphen + dampf: unbroken it takes no room; where a line cuts, it breaks there.
    Laid whole = lay(f, "Donau­" "dampf", 0.0f, font::Wrap::None);
    Laid plain = lay(f, "Donaudampf", 0.0f, font::Wrap::None);
    EXPECT2(whole.lay.lines[0].width == plain.lay.lines[0].width, "invisible and no width when unbroken");
    Laid cut = lay(f, "Donau­" "dampf", 60.0f, font::Wrap::Word);
    EXPECT2(cut.lay.lines.size() == 2 && cut.lay.lines[0].hyphen, "broken at the soft hyphen with a hyphen");
    EXPECT2(cut.lay.lines[0].width <= 60.5f, "and the first line fits");
}
#endif

// Text.AlignJustify: a line that wraps has its inner spaces widened until it
// fills the box, drawn and hit so; a paragraph's last line is not.
DIL_TEST(Text, justified_lines_fill_the_box)
{
    font::Face* f = face("arial.ttf");
    if (!f)
        return;
    Laid l = lay(f, "one two three four five six seven eight", 200.0f, font::Wrap::Word);
    VERIFY2(l.lay.lines.size() >= 2, "it wraps: " + std::to_string(l.lay.lines.size()) + " lines");
    const float js = font::justify_space(l.lay, l.text.c_str(), 0, font::kAlignJustify, 200.0f);
    EXPECT2(js > 0.0f, "the first line's spaces are widened: " + std::to_string(js));
    EXPECT2(font::justify_space(l.lay, l.text.c_str(), l.lay.lines.size() - 1, font::kAlignJustify, 200.0f) == 0.0f,
            "the last line's are not");
    EXPECT2(font::justify_space(l.lay, l.text.c_str(), 0, 0, 200.0f) == 0.0f, "nor any left-aligned line's");
    // The first line's last character is hit at the box's right edge.
    const font::Line& ln = l.lay.lines[0];
    size_t last = ln.to;
    while (last > ln.from && l.text[last - 1] == ' ')
        --last;
    const size_t at = font::hit(l.st, l.lay, l.text.c_str(), nullptr, 0, Vec2(0, 0), font::kAlignJustify, 200.0f,
                                Vec2(198.0f, 2.0f));
    EXPECT2(at == last - 1, "a point at the box's right edge hits the line's last letter: " + std::to_string(at) +
                                ", want " + std::to_string(last - 1));
}

// Font.SmallCaps: the face's own small capitals by shaping where it has them
// (OpenType smcp, with HarfBuzz) -- a shaped line, narrower than capitals and
// not the lowercase -- and otherwise capitals at 70% of the size.
DIL_TEST(Text, small_capitals)
{
    for (const char* file : { "arial.ttf", "calibri.ttf" })
    {
        font::Face* f = face(file);
        if (!f)
            continue;
        Laid l;
        l.text          = "Ab";
        l.st.face       = f;
        l.st.px         = 20.0f;
        l.st.small_caps = true;
        font::lay_out(l.lay, l.st, l.text.c_str(), l.text.c_str() + l.text.size(), 0.0f, font::Wrap::None, 0,
                      font::Elide::None);
        const float w    = l.lay.lines[0].width;
        const float caps = font::advance(f, U'A', 20.0f) + font::advance(f, U'B', 20.0f);
        const float low  = font::advance(f, U'A', 20.0f) + font::advance(f, U'b', 20.0f);
        const float synth = font::advance(f, U'A', 20.0f) + font::advance(f, U'B', 14.0f);
        if (!l.lay.lines[0].cx)
            EXPECT2(fabsf(w - synth) < 0.05f, std::string(file) + ": A and a B at 70%: " + std::to_string(w) +
                                                  ", want " + std::to_string(synth));
        else
            EXPECT2(w < caps && fabsf(w - low) > 0.05f, std::string(file) + ": a small capital B, not a B nor a b: " +
                                                            std::to_string(w) + " (AB " + std::to_string(caps) +
                                                            ", Ab " + std::to_string(low) + ")");
#ifdef DIL_TEXT_SHAPING
        if (std::string(file) == "calibri.ttf")
            EXPECT2(l.lay.lines[0].cx, "Calibri's own small capitals come from shaping");
#else
        EXPECT2(!l.lay.lines[0].cx, std::string(file) + ": with no shaper, synthesised");
#endif
    }
}
