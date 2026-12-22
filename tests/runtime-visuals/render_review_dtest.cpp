// What the renderer draws, read back from a real GL frame (the rendering
// review's fourth pass, 2026-10-25): a stencil fill's layer told apart by its
// fill rule, a layer on whole pixels, Layer.Shadow without its layer under a
// child over the corners and with mixed radii, a picture with no halo where
// it meets transparency, and an editor whose glyphs hold still as a selection
// splits its line. From the fifth pass: a picture shrunk to its sourceSize
// with no dark edge, and a Text.Outline as wide on every side.
// render-review.dil has the screens.
//
//   .\tests\runtime-visuals\render-review-dtest.ps1
#include "render-review.dil.h"

#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <string>
#include <chrono>
#include <thread>
#include <vector>

using dil::test::Screen;
using Review = ui::RenderReview;

namespace {

// A face of its own: with none, text draws nothing headless.
void use_face()
{
    const char* const kFonts[] = { "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/segoeui.ttf",
                                   "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                   "/System/Library/Fonts/Supplemental/Arial.ttf" };
    static dil::font::Face* face = dil::font::load_first(kFonts, 4);
    EXPECT2(face != nullptr, "a system font to draw text with");
    dil::font::set_default(face, 16.0f);
}

dil::test::ScreenOptions opts(float scale = 1.0f)
{
    use_face();
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 260.0f;
    o.scale  = scale;
    o.dt     = 1.0f / 60.0f;
    return o;
}

// How much black is over the white at (x, y): 255 less the red.
int ink(const dil::test::Bitmap& bm, int x, int y)
{
    return 255 - bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
}

std::string at(int x, int y) { return "(" + std::to_string(x) + ", " + std::to_string(y) + ")"; }

// The most two boxes `dy` apart differ by, and where.
int worst(const dil::test::Bitmap& bm, int x0, int y0, int w, int h, int dy, std::string& where)
{
    int d = 0;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
        {
            const int k = abs(ink(bm, x, y) - ink(bm, x, y + dy));
            if (k > d)
            {
                d     = k;
                where = at(x, y) + " " + std::to_string(ink(bm, x, y)) + " against " + std::to_string(ink(bm, x, y + dy));
            }
        }
    return d;
}

// Where the editor's glyphs are, in drawing order: every textured vertex in
// its box (the selection behind them samples the white texel).
std::vector<float> glyph_xs()
{
    std::vector<float> out;
    const dil::Vec2 white = dil::draw_shared().white_uv;
    for (const dil::DrawVert& v : dil::draw_list().vertices())
        if (v.pos.y >= 228.0f && v.pos.y <= 258.0f && v.pos.x < 320.0f && (v.uv.x != white.x || v.uv.y != white.y))
            out.push_back(v.pos.x);
    return out;
}

} // namespace

DIL_TEST(RenderReview, stencil_fill_layer_follows_its_fill_rule)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap a = s.grab();
    VERIFY2(a.ok(), "the screen grabs");
    EXPECT2(ink(a, 110, 120) > 225, "nonzero's middle at (110, 120) is " + std::to_string(ink(a, 110, 120)));
    // The odd-even star in its place: the same vertices, counted another way.
    (*s).set_oe(true);
    EXPECT2(s.settle(), "the screen settles");
    s.frame();
    const dil::test::Bitmap b = s.grab();
    VERIFY2(b.ok(), "the screen grabs");
    EXPECT2(ink(b, 110, 120) < 30, "odd-even's middle at (110, 120) is " + std::to_string(ink(b, 110, 120)) +
                                       "; the nonzero star's layer was drawn again");
    EXPECT2(ink(b, 110, 40) > 225, "odd-even's top point at (110, 40) is " + std::to_string(ink(b, 110, 40)));
}

DIL_TEST(RenderReview, layer_lands_on_whole_pixels)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The line at x 230.5..231.5: column 230 black, 231 white, with or
    // without the layer. Resampled half a texel off, it was 128 and 128.
    std::string layered, plain;
    for (int x = 229; x <= 232; ++x)
    {
        layered += std::to_string(ink(bm, x, 30)) + " ";
        plain += std::to_string(ink(bm, x, 80)) + " ";
    }
    EXPECT2(ink(bm, 230, 30) > 225 && ink(bm, 231, 30) < 30,
            "the layered line over x 229..232 is " + layered + "; without the layer " + plain);
    EXPECT2(abs(ink(bm, 230, 30) - ink(bm, 230, 80)) < 30 && abs(ink(bm, 231, 30) - ink(bm, 231, 80)) < 30,
            "the layered line (" + layered + ") as the plain one (" + plain + ")");
}

DIL_TEST(RenderReview, padding_rect_layer_lands_on_whole_pixels)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // A MultiEffect with autoPaddingEnabled: false made its box from
    // paddingRect after Item::render() had put its own on whole pixels:
    // frame.x 220.5 less 4, and the line came out 128 and 128.
    std::string row;
    for (int x = 229; x <= 232; ++x)
        row += std::to_string(ink(bm, x, 130)) + " ";
    EXPECT2(ink(bm, 230, 130) > 220 && ink(bm, 231, 130) < 30,
            "the line under the paddingRect MultiEffect over x 229..232 is " + row);
}

DIL_TEST(RenderReview, layer_shadow_without_its_layer_minds_a_child_over_the_corners)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    std::string where;
    const int d = worst(bm, 285, 15, 130, 90, 120, where);
    EXPECT2(d <= 8, "the shadow drawn without the layer differs from the layer's by " + std::to_string(d) + " at " +
                        where + "; the child's square corners cast it");
}

DIL_TEST(RenderReview, layer_shadow_without_its_layer_keeps_mixed_radii)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    std::string where;
    const int d = worst(bm, 438, 18, 124, 64, 120, where);
    EXPECT2(d <= 8, "the shadow drawn without the layer differs from the layer's by " + std::to_string(d) + " at " +
                        where + "; a corner of 30 on a box 40 high was clamped to 20");
}

DIL_TEST(RenderReview, scaled_picture_has_no_halo)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // The picture is decoded off the frame: frames until its red middle shows.
    auto green = [](const dil::test::Bitmap& b, int x, int y) { return (int)b.rgba[((size_t)y * (size_t)b.w + (size_t)x) * 4 + 1]; };
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && bm.ok() && green(bm, 600, 200) > 30; ++i)
    {
        s.frame();
        bm = s.grab();
    }
    VERIFY2(bm.ok(), "the screen grabs");
    VERIFY2(green(bm, 600, 200) < 30, "the picture shows: green at (600, 200) is " + std::to_string(green(bm, 600, 200)));
    // Red over white keeps its red channel full wherever it fades: anything
    // less is the transparent black around it filtered in.
    int most = 0, where = 0;
    for (int x = 560; x < 640; ++x)
    {
        const int k = ink(bm, x, 200);
        if (k > most)
        {
            most  = k;
            where = x;
        }
    }
    // (the reference run, the RHI on D3D11) draws such a picture, white in
    // the middle, white everywhere. Filtered straight and premultiplied
    // after, the ring was up to 64 dark.
    EXPECT2(most < 10, "red picture over white: its red " + std::to_string(most) + " short at " + at(where, 200));
}

DIL_TEST(RenderReview, selecting_moves_no_glyph)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TextInput* ti = dynamic_cast<dil::TextInput*>(s.find("#sel").item());
    VERIFY2(ti != nullptr, "the editor is there");
    s.frame();
    const std::vector<float> plain = glyph_xs();
    VERIFY2(plain.size() >= 4 * 10, "the line draws its glyphs: " + std::to_string(plain.size() / 4));
    // A selection from each place on: three runs where there was one. Each
    // run started on its own whole pixel, so glyphs moved by up to 0.87 px.
    float most  = 0.0f;
    int   split = -1;
    for (int k = 1; k < 19; ++k)
    {
        ti->select(k, 19);
        s.frame();
        const std::vector<float> now = glyph_xs();
        VERIFY2(now.size() == plain.size(), "the same glyphs selected from " + std::to_string(k));
        for (size_t i = 0; i < now.size(); ++i)
            if (fabsf(now[i] - plain[i]) > most)
            {
                most  = fabsf(now[i] - plain[i]);
                split = k;
            }
    }
    EXPECT2(most < 0.01f, "a selection from " + std::to_string(split) + " moved a glyph by " + std::to_string(most) +
                              " px");
}

DIL_TEST(RenderReview, selection_starts_where_the_glyphs_do)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::TextInput* ti = dynamic_cast<dil::TextInput*>(s.find("#sel").item());
    VERIFY2(ti != nullptr, "the editor is there");
    ti->select(0, 19);
    s.frame();
    // The highlight: the white texel in #ff8000 (premultiplied, opaque).
    const dil::Vec2 white = dil::draw_shared().white_uv;
    float x0 = 1e9f;
    for (const dil::DrawVert& v : dil::draw_list().vertices())
        if (v.col == 0xFF0080FFu && v.uv.x == white.x && v.uv.y == white.y)
            x0 = fminf(x0, v.pos.x);
    // font::draw() starts the line on the pixel at or before 10.3; the
    // highlight started at 10.3 itself, and the caret with it.
    EXPECT2(x0 == 10.0f, "the selection starts at " + std::to_string(x0) + ", its glyphs' line at 10");
}

DIL_TEST(RenderReview, shrunk_picture_has_no_halo)
{
    Screen<Review> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // Four columns of 15: x 570..585 red, 585..600 the shrink's mix of a red
    // column and a transparent one, then nothing.
    auto chan = [](const dil::test::Bitmap& b, int x, int y, int k) {
        return (int)b.rgba[((size_t)y * (size_t)b.w + (size_t)x) * 4 + (size_t)k];
    };
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && bm.ok() && chan(bm, 577, 40, 1) > 30; ++i)
    {
        s.frame();
        bm = s.grab();
    }
    VERIFY2(bm.ok(), "the screen grabs");
    VERIFY2(chan(bm, 577, 40, 1) < 30, "the picture shows: green at (577, 40) is " + std::to_string(chan(bm, 577, 40, 1)));
    // Red at half alpha over white is (255, 128, 128). Averaged straight, red
    // and transparent black came to dark red at half alpha: (191, 128, 128).
    const int r = chan(bm, 592, 40, 0), g = chan(bm, 592, 40, 1);
    EXPECT2(r > 245 && g > 100 && g < 155, "the mixed column over white is red " + std::to_string(r) + ", green " +
                                               std::to_string(g) + "; (255, 128) is red at half alpha");
}

DIL_TEST(RenderReview, rich_sizes_share_a_baseline)
{
    Screen<ui::RenderReviewRich> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The small x's (line one and line two) in columns 11..15; the big one
    // right of them, in 30..40.
    auto dark = [&](int x, int y) { return ink(bm, x, y) > 128; };
    int big = -1;
    for (int y = 0; y < bm.h; ++y)
        for (int x = 30; x < 40; ++x)
            if (dark(x, y))
                big = y;
    std::vector<std::pair<int, int>> runs;   // rows with ink in the small column, top to bottom
    for (int y = 0; y < bm.h; ++y)
    {
        bool any = false;
        for (int x = 11; x < 16; ++x)
            any = any || dark(x, y);
        if (any && (runs.empty() || runs.back().second != y - 1))
            runs.push_back({ y, y });
        else if (any)
            runs.back().second = y;
    }
    VERIFY2(big >= 0 && runs.size() == 2, "a big x and two small ones: " + std::to_string(runs.size()) + " small");
    // Before line boxes the big x hung from the line's top, 26 px below the
    // small one, and over the second line.
    EXPECT2(abs(runs[0].second - big) <= 1, "the small x ends on row " + std::to_string(runs[0].second) +
                                                ", the big one on " + std::to_string(big));
    EXPECT2(runs[1].first > big, "the second line starts on row " + std::to_string(runs[1].first) +
                                     ", above the big x's foot on " + std::to_string(big));
}

DIL_TEST(RenderReview, text_outline_is_as_wide_on_every_side)
{
    // How far the copies reach each way. At 2.625 they were put 1.575 out,
    // which font::draw() starts on the pixel at or before: -2 and +1.
    for (float scale : { 1.0f, 2.625f })
    {
        Screen<ui::RenderReviewOutline> s(opts(scale));
        EXPECT2(s.settle(), "the screen settles");
        s.frame();
        // Each glyph quad's top-left by colour: blue the text, red its copies.
        const dil::Vec2                white = dil::draw_shared().white_uv;
        const std::vector<dil::DrawVert>& v  = dil::draw_list().vertices();
        float tx = 1e9f, ty = 1e9f;
        std::vector<dil::Vec2> copies;
        for (size_t q = 0; q + 3 < v.size(); ++q)
        {
            if (v[q].uv.x == white.x && v[q].uv.y == white.y)
                continue;
            if (v[q].col == 0xFFFF0000u)
            {
                tx = fminf(tx, v[q].pos.x);
                ty = fminf(ty, v[q].pos.y);
            }
            else if (v[q].col == 0xFF0000FFu)
            {
                copies.push_back(v[q].pos);   // a quad's first vertex is its top-left
                q += 3;
            }
        }
        VERIFY2(copies.size() == 8, "eight copies at " + std::to_string(scale) + ": " + std::to_string(copies.size()));
        float l = 0.0f, r = 0.0f, u = 0.0f, d = 0.0f;
        for (const dil::Vec2& p : copies)
        {
            l = fminf(l, p.x - tx);
            r = fmaxf(r, p.x - tx);
            u = fminf(u, p.y - ty);
            d = fmaxf(d, p.y - ty);
        }
        EXPECT2(fabsf(l + r) < 0.01f && fabsf(u + d) < 0.01f && r >= 1.0f,
                "at scale " + std::to_string(scale) + " the outline reaches " + std::to_string(-l) + " left, " +
                    std::to_string(r) + " right, " + std::to_string(-u) + " up, " + std::to_string(d) + " down");
    }
}

// ---- RenderReviewDeco (2026-10-27, second round) ----------------------------

namespace {

// The longest run of dark pixels along row `y` between x0 and x1.
int longest_dark(const dil::test::Bitmap& bm, int y, int x0, int x1)
{
    int best = 0, run = 0;
    for (int x = x0; x < x1 && x < bm.w; ++x)
    {
        run  = ink(bm, x, y) > 128 ? run + 1 : 0;
        best = run > best ? run : best;
    }
    return best;
}

// Whether some row in [y0, y1] is dark for 30 px running inside [x0, x0 + 90).
bool lined(const dil::test::Bitmap& bm, int x0, int y0, int y1)
{
    for (int y = y0; y <= y1; ++y)
        if (longest_dark(bm, y, x0, x0 + 90) >= 30)
            return true;
    return false;
}

dil::test::Bitmap settled_deco(Screen<ui::RenderReviewDeco>& s)
{
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && ink(bm, 370, 120) < 128; ++i)   // the Canvases paint a frame late
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bm = s.grab();
    }
    return bm;
}

} // namespace

DIL_TEST(RenderReview, styled_text_underlines_strikes_and_links)
{
    Screen<ui::RenderReviewDeco> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_deco(s);
    VERIFY2(bm.ok(), "the screen grabs");
    // The plain n's baseline: their lowest inked row (n has no descender).
    int base = -1;
    for (int y = 0; y < 60; ++y)
        for (int x = 10; x < 80; ++x)
            if (ink(bm, x, y) > 128)
                base = y;
    VERIFY2(base > 10, "the plain text has ink, its foot on row " + std::to_string(base));
    EXPECT2(!lined(bm, 10, base + 1, base + 4) && !lined(bm, 10, base - 9, base - 3),
            "plain text has no line under or through it");
    EXPECT2(lined(bm, 110, base + 1, base + 4), "<u> is underlined, as the StyledText has it");
    EXPECT2(!lined(bm, 110, base - 9, base - 3), "and not struck out");
    EXPECT2(lined(bm, 210, base - 9, base - 3), "<s> is struck out through the n's");
    EXPECT2(!lined(bm, 210, base + 1, base + 4), "and not underlined");
    EXPECT2(lined(bm, 310, base + 1, base + 4), "a link is underlined");
    EXPECT2(lined(bm, 410, base - 1, base + 6), "TextEdit's <u> is underlined");
}

DIL_TEST(RenderReview, border_pixel_aligned_rounds_its_width)
{
    Screen<ui::RenderReviewDeco> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_deco(s);
    EXPECT2(ink(bm, 10, 80) > 220, "a border of 0.5 is a whole black pixel: ink " +
                                       std::to_string(ink(bm, 10, 80)));
    EXPECT2(ink(bm, 90, 80) < 20, "one of 0.4 draws no border: ink " + std::to_string(ink(bm, 90, 80)));
}

DIL_TEST(RenderReview, path_rectangle_stroke_adjustment_keeps_the_stroke_inside)
{
    Screen<ui::RenderReviewDeco> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_deco(s);
    EXPECT2(ink(bm, 167, 90) < 20, "nothing outside the rectangle at x 167: ink " + std::to_string(ink(bm, 167, 90)));
    EXPECT2(ink(bm, 172, 90) > 220, "the stroke inside it at x 172: ink " + std::to_string(ink(bm, 172, 90)));
}

DIL_TEST(RenderReview, canvas_miter_written_or_not)
{
    Screen<ui::RenderReviewDeco> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_deco(s);
    // Apexes at (370, 75) and (520, 75); a full miter reaches y 66, a bevel 72.
    EXPECT2(ink(bm, 369, 69) < 60 && ink(bm, 370, 69) < 60,
            "lineJoin \"miter\" with miterLimit 1 is bevelled (SVG's ratio 1.8 is past it): ink " +
                std::to_string(ink(bm, 369, 69)));
    EXPECT2(ink(bm, 519, 69) > 128 || ink(bm, 520, 69) > 128,
            "left unwritten, miterLimit 1 is the pen's and keeps the miter: ink " + std::to_string(ink(bm, 519, 69)));
}
