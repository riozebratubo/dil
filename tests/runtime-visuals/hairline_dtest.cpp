// Thin lines at every display scale, read back from a real GL frame (the
// graphics review of 2026-11-15d). A line of 1 dp is 1.25 pixels at 125%, 1.5
// at 150% and 2.625 on most phones; hard-edged, it lit one row of pixels or
// two (two or three) by where its edges fell between pixel centres, so the
// separators, underlines and one-dp boxes of one screen came out twice as
// heavy in one place as in the next, and a square box's border was two rows
// of half its colour. hairline.dil has the screen.
//
//   .\tests\runtime-visuals\hairline-dtest.ps1
#include "hairline.dil.h"

#include "dil/runtime/dil.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

const float kScales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.25f, 2.625f, 3.0f, 3.5f };

struct Run
{
    int at = 0, len = 0;   // where it starts, how many pixels
    int kind = 0;          // 1 black, 2 grey
    int ink  = 0;          // how black, summed (255 a pixel)
};

struct Shot
{
    dil::test::Bitmap bm;
    float             scale = 1.0f;

    int level(int x, int y) const { return bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4]; }

    // Runs of ink down the column at `xdp` (or along the row at `ydp`),
    // between `from` and `to` dp.
    std::vector<Run> runs(bool down, float fixed_dp, float from_dp, float to_dp) const
    {
        std::vector<Run> out;
        const int fixed = (int)(fixed_dp * scale);
        const int n     = down ? bm.h : bm.w;
        int       a     = (int)(from_dp * scale), b = (int)ceilf(to_dp * scale);
        a = a < 0 ? 0 : a;
        b = b > n ? n : b;
        Run cur;
        for (int i = a; i <= b; ++i)
        {
            const int v    = i < b ? (down ? level(fixed, i) : level(i, fixed)) : 255;
            const int kind = v < 60 ? 1 : v < 245 ? 2 : 0;
            if (kind != cur.kind)
            {
                if (cur.kind)
                    out.push_back(cur);
                cur      = Run{};
                cur.at   = i;
                cur.kind = kind;
            }
            if (kind)
            {
                ++cur.len;
                cur.ink += 255 - v;
            }
        }
        return out;
    }
};

Shot shot(float scale)
{
    dil::test::ScreenOptions o;
    o.width  = 210.0f;
    o.height = 110.0f;
    o.scale  = scale;
    Screen<ui::HairlineProbe> s(o);
    s.frames(3);
    Shot out;
    out.bm    = s.grab();
    out.scale = scale;
    return out;
}

std::string tag(float scale) { return "at scale " + std::to_string(scale).substr(0, 5) + ": "; }

std::string list(const std::vector<Run>& r)
{
    std::string s;
    for (const Run& k : r)
        s += " " + std::to_string(k.len) + (k.kind == 2 ? "g" : "");
    return s;
}

} // namespace

// Every 1 dp line is as many pixels across as the next: the whole number
// nearest the scale.
DIL_TEST(Hairline, lines_of_one_dp_are_all_as_thick)
{
    for (float scale : kScales)
    {
        const Shot s = shot(scale);
        VERIFY(s.bm.ok());
        const int want = (int)floorf(scale + 0.5f);
        const std::vector<Run> across = s.runs(true, 40.0f, 0.0f, 60.0f);
        bool ok = across.size() == 8;
        for (const Run& r : across)
            ok = ok && r.kind == 1 && r.len == want;
        EXPECT2(ok, tag(scale) + "the eight lines are" + list(across) + " pixels tall, not " + std::to_string(want) + " each");

        const std::vector<Run> down = s.runs(false, 85.0f, 0.0f, 60.0f);
        ok = down.size() == 8;
        for (const Run& r : down)
            ok = ok && r.kind == 1 && r.len == want;
        EXPECT2(ok, tag(scale) + "the eight upright lines are" + list(down) + " pixels wide, not " + std::to_string(want) + " each");
    }
}

// Half a dp is a pixel at 100%, not a line that is there in one place and not
// in the next.
DIL_TEST(Hairline, a_line_under_a_pixel_is_one_pixel)
{
    for (float scale : { 1.0f, 1.25f, 1.5f })
    {
        const Shot s = shot(scale);
        const std::vector<Run> r = s.runs(true, 40.0f, 60.5f, 65.0f);
        EXPECT2(r.size() == 1 && r[0].len == 1 && r[0].kind == 1, tag(scale) + "a line of half a dp is" + list(r));
    }
}

// A square box's border: whole pixels of the full colour on every side.
DIL_TEST(Hairline, a_square_border_is_whole_pixels_of_its_colour)
{
    for (float scale : kScales)
    {
        const Shot s = shot(scale);
        const int  want = (int)floorf(scale + 0.5f);
        // Down through the four boxes' top and bottom sides, and across the
        // first one's left and right.
        const std::vector<Run> down = s.runs(true, 95.0f, 0.0f, 85.0f);
        bool ok = down.size() == 8;
        for (const Run& r : down)
            ok = ok && r.kind == 1 && r.len == want && r.ink > 250 * want;
        EXPECT2(ok, tag(scale) + "the boxes' sides down a column are" + list(down) + ", not " + std::to_string(want) + " black each");
        const std::vector<Run> across = s.runs(false, 14.0f, 75.0f, 120.0f);
        ok = across.size() == 2;
        for (const Run& r : across)
            ok = ok && r.kind == 1 && r.len == want && r.ink > 250 * want;
        EXPECT2(ok, tag(scale) + "a box's sides along a row are" + list(across) + ", not " + std::to_string(want) + " black each");
    }
}

// A line along the bottom of a box is the box's last rows, and one along its
// top the first: no row of the box's own colour past it, none of the line
// outside the box.
DIL_TEST(Hairline, a_line_along_an_edge_stays_on_it)
{
    for (float scale : kScales)
    {
        const Shot s = shot(scale);
        const int  want = (int)floorf(scale + 0.5f);
        const std::vector<Run> under = s.runs(true, 145.0f, 0.0f, 90.0f);
        bool ok = under.size() == 10;
        for (size_t i = 0; ok && i + 1 < under.size(); i += 2)
            ok = under[i].kind == 2 && under[i + 1].kind == 1 && under[i + 1].len == want &&
                 under[i + 1].at == under[i].at + under[i].len;
        EXPECT2(ok, tag(scale) + "boxes with a line along the bottom read" + list(under) + " down a column (g: the box)");

        const std::vector<Run> over = s.runs(true, 185.0f, 0.0f, 95.0f);
        ok = over.size() == 10;
        for (size_t i = 0; ok && i + 1 < over.size(); i += 2)
            ok = over[i].kind == 1 && over[i].len == want && over[i + 1].kind == 2 &&
                 over[i + 1].at == over[i].at + over[i].len;
        EXPECT2(ok, tag(scale) + "boxes with a line along the top read" + list(over) + " down a column (g: the box)");

        // And each box with its line is as tall as the same box without one
        // would be: the line took rows of the box, not rows beside it.
        for (size_t i = 0; i + 1 < under.size() && under.size() == 10; i += 2)
        {
            static const float y_dp[5] = { 3.0f, 20.0f, 37.0f, 54.0f, 73.0f }, h_dp[5] = { 11.0f, 11.0f, 12.0f, 13.0f, 10.0f };
            const float top = y_dp[i / 2] * scale, bottom = (y_dp[i / 2] + h_dp[i / 2]) * scale;
            const int   end = under[i + 1].at + under[i + 1].len;
            // Within a pixel centre's tie of where the box's own edge falls.
            EXPECT2(fabsf((float)under[i].at - top) <= 0.5f && fabsf((float)end - bottom) <= 0.5f,
                    tag(scale) + "box " + std::to_string(i / 2) + " runs " + std::to_string(under[i].at) + " to " +
                        std::to_string(end) + ", its frame " + std::to_string(top) + " to " + std::to_string(bottom));
        }
    }
}
