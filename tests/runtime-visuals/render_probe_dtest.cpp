// What the renderer draws, read back as pixels from a real GL frame and
// compared with what it draws (from the rendering reviews of 2026-10-24,
// tests/regress/render-1024/findings.md, and 2026-10-25, render-1025,
// render-1025b and render-1025c, and 2026-10-26, render-1026).
// render-probe.dil has the screens.
//
//   .\tests\runtime-visuals\render-probe-dtest.ps1
#include "render-probe.dil.h"


#include "dil/runtime/dil_grab.h"
#include "dil/runtime/dil_png.h"
#include "dil/support/dil_desktop.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

using dil::test::Screen;
using Probe = ui::RenderProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 480.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

struct Px
{
    int r = 0, g = 0, b = 0;
};

Px at(const dil::test::Bitmap& bm, int x, int y)
{
    Px p;
    if (!bm.ok() || x < 0 || y < 0 || x >= bm.w || y >= bm.h)
        return p;
    const uint8_t* q = &bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
    p.r = q[0];
    p.g = q[1];
    p.b = q[2];
    return p;
}

std::string str(const Px& p)
{
    return "rgb(" + std::to_string(p.r) + ", " + std::to_string(p.g) + ", " + std::to_string(p.b) + ")";
}

bool red(const Px& p) { return p.r > 200 && p.g < 60 && p.b < 60; }
bool blue(const Px& p) { return p.b > 200 && p.r < 60 && p.g < 60; }
bool black(const Px& p) { return p.r < 30 && p.g < 30 && p.b < 30; }

} // namespace

DIL_TEST(Render, hard_edge_gradient_stays_hard)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The box is y 10..110: the second half, 60..110, is the blue stop's.
    for (int y : { 65, 85, 105 })
    {
        const Px p = at(bm, 60, y);
        EXPECT2(blue(p), "gradient at y " + std::to_string(y) + " (t " + std::to_string((y - 10) / 100.0) +
                             ") is " + str(p) + "; past a hard edge at 0.5 the blue stop (two stops at one place kept as "
                             "written; swaps them and draws two fades)");
    }
    EXPECT2(red(at(bm, 60, 30)), "gradient at t 0.2 is " + str(at(bm, 60, 30)) + "; want red");
}

DIL_TEST(Render, transform_list_first_entry_acts_first)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // expected: the 20 x 20 box at (200, 10) turned 90 degrees about its corner,
    // then moved 100 right: x 280..300, y 10..30. Turned after moving, it
    // would land at x 180..200, y 110..130 instead.
    const Px got = at(bm, 290, 20), other = at(bm, 190, 120);
    EXPECT2(red(got), "where it puts [Rotation, Translate] (290, 20): " + str(got) + "; want the red box");
    EXPECT2(!red(other), "where the reversed order puts it (190, 120): " + str(other) + "; want nothing");
}

DIL_TEST(Render, scaled_layer_keeps_what_was_off_screen)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The red box sits at x 960..1040 of a 1280-wide item scaled by half about
    // its top-left: on screen at x 480..520, y 300..330.
    const Px p = at(bm, 500, 315);
    EXPECT2(red(p), "the scaled layer at (500, 315): " + str(p) +
                        "; want the red box, which the unscaled frame put past the screen's edge");
}

namespace {

bool near(const Px& p, int want, int tol)
{
    return abs(p.r - want) <= tol && abs(p.g - want) <= tol && abs(p.b - want) <= tol;
}

} // namespace

DIL_TEST(Render, desaturate_takes_the_plain_average)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // (255 + 0 + 0) / 3; Rec.601's weights would give 76.
    const Px p = at(bm, 420, 30);
    EXPECT2(near(p, 85, 3), "desaturated red is " + str(p) + "; want rgb(85, 85, 85), the reference's");
}

DIL_TEST(Render, multieffect_contrast_before_brightness)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // (0.502 - 0.5) * 1.5 + 0.5 + 0.25 = 0.753: 192. Brightness first would
    // give (0.752 - 0.5) * 1.5 + 0.5 = 0.878: 224.
    const Px p = at(bm, 480, 30);
    EXPECT2(near(p, 192, 4), "#808080 through contrast 0.5, brightness 0.25 is " + str(p) + "; want about 192");
}

// ---- from the review of 2026-10-25 -------------------------------------------

namespace {

bool white(const Px& p) { return p.r > 240 && p.g > 240 && p.b > 240; }

} // namespace

DIL_TEST(Render, canvas_clear_rect_inside_a_clip)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The Canvas is at (10, 140); its clip is (20, 20)..(80, 80) of it.
    const Px in = at(bm, 60, 190), out = at(bm, 20, 150);
    EXPECT2(white(in), "inside the clip after clearRect (60, 190): " + str(in) +
                           "; want the white under the Canvas -- the red fill made before the clip, cleared");
    EXPECT2(red(out), "outside the clip (20, 150): " + str(out) + "; want the red fill, untouched");
}

DIL_TEST(Render, canvas_is_point_in_path_takes_canvas_coordinates)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // rect(0, 0, 10, 10) under translate(50, 0) covers canvas x 50..60.
    EXPECT2((*s).pipCanvas(), "isPointInPath(55, 5) under translate(50, 0) is false; expected true");
    EXPECT2(!(*s).pipUser(), "isPointInPath(5, 5) under translate(50, 0) is true; expected false");
}

DIL_TEST(Render, canvas_conical_gradient_starts_at_its_angle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Centre (290, 190). Start straight up, counter-clockwise: just left of
    // up is the start (black), just right of it the end (white).
    const Px left = at(bm, 285, 150), right = at(bm, 295, 150);
    EXPECT2(near(left, 0, 30), "just counter-clockwise of up (285, 150): " + str(left) + "; want about black");
    EXPECT2(near(right, 255, 30), "just clockwise of up (295, 150): " + str(right) + "; want about white");
}

DIL_TEST(Render, conical_gradient_item_starts_up_clockwise)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Centre (410, 190). Reference: 0 straight up for angle 0, clockwise, so
    // a quarter of the way round at the right.
    const Px after = at(bm, 415, 150), before = at(bm, 405, 150), side = at(bm, 455, 190);
    EXPECT2(near(after, 0, 30), "just clockwise of up (415, 150): " + str(after) + "; want about black");
    EXPECT2(near(before, 255, 30), "just counter-clockwise of up (405, 150): " + str(before) + "; want about white");
    EXPECT2(near(side, 64, 12), "at the right (455, 190): " + str(side) + "; want about 64, a quarter round");
}

DIL_TEST(Render, radial_gradient_item_radii_default_to_its_size)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Centre (550, 180), horizontal radius = width = 160: 40 to the right is a
    // quarter of the way out.
    const Px p = at(bm, 590, 180);
    EXPECT2(near(p, 64, 12), "40 px right of the centre (590, 180): " + str(p) +
                                 "; want about 64, a quarter of the way out at the default radius");
}

DIL_TEST(Render, path_curve_after_a_line_leaves_straight)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The Shape is at (10, 350): the line ends at x 110 and the curve runs
    // straight down from there (the reference run: pointAtPercent's x never passes
    // 100). Taken from the line's start, the tangent bulged it to x 117.
    int rightmost = -1;
    for (int y = 355; y < 445; ++y)
        for (int x = 105; x < 140; ++x)
        {
            const Px p = at(bm, x, y);
            if (p.b > 150 && p.r < 150 && x > rightmost)
                rightmost = x;
        }
    EXPECT2(rightmost >= 109 && rightmost <= 111,
            "the curve's rightmost stroke pixel is at x " + std::to_string(rightmost) + "; want 110, straight down");
}

DIL_TEST(Render, layer_source_rect_is_squeezed_into_the_item)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // the reference (the reference run): the 300-wide source rectangle drawn over the item's 100,
    // so the item's red half lands at 353..370 and its blue half at 370..387.
    // Drawn where it is, red covered 320..370 and blue 370..420.
    EXPECT2(black(at(bm, 335, 360)), "(335, 360) is " + str(at(bm, 335, 360)) + "; it leaves it empty");
    EXPECT2(red(at(bm, 362, 360)), "(362, 360) is " + str(at(bm, 362, 360)) + "; expected the red half");
    EXPECT2(blue(at(bm, 378, 360)), "(378, 360) is " + str(at(bm, 378, 360)) + "; expected the blue half");
    EXPECT2(black(at(bm, 405, 360)), "(405, 360) is " + str(at(bm, 405, 360)) + "; it leaves it empty");
}

DIL_TEST(Render, multieffect_mask_spread)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // the reference run: 0 at x 70, 10 at 84, 131 at 100, 219 at 110, 255 at 130 along
    // the ramp. The thresholds taken as they are (a ramp twice as wide)
    // gave 12, 58, 177 and 244.
    struct Want
    {
        int x, r, tol;
    };
    const Want want[] = { { 70, 0, 6 }, { 84, 10, 12 }, { 100, 131, 20 }, { 110, 219, 20 }, { 130, 255, 6 } };
    for (const Want& w : want)
    {
        const Px p = at(bm, 220 + w.x, 390);
        EXPECT2(abs(p.r - w.r) <= w.tol,
                "mask at x " + std::to_string(w.x) + " is " + str(p) + "; it draws red " + std::to_string(w.r));
    }
}

DIL_TEST(Render, multieffect_mask_inverted)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // the reference turns the masked result over, not the mask's alpha: with the default
    // thresholds every pixel the mask touches at all is in, so none is shown.
    for (int x : { 40, 100, 160 })
    {
        const Px p = at(bm, 220 + x, 415);
        EXPECT2(black(p), "inverted mask at x " + std::to_string(x) + " is " + str(p) + "; it shows nothing");
    }
}

DIL_TEST(Render, mirrored_underline_follows_the_text)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The underline is a filled rectangle: count its rows at the box's ends.
    int left = 0, right = 0;
    for (int y = 430; y < 470; ++y)
    {
        left += red(at(bm, 223, y)) ? 1 : 0;
        right += red(at(bm, 516, y)) ? 1 : 0;
    }
    EXPECT2(right > 0, "no underline under the text at the box's right (x 516)");
    EXPECT2(left == 0, "an underline at the box's left (x 223), where there is no text: " + std::to_string(left) +
                           " rows");
}

DIL_TEST(Render, canvas_shader_composite_mode_blends)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // |white - red| is cyan. Nothing registered the blend shader for a
    // Canvas, so the mode was drawn as source-over: red.
    const Px p = at(bm, 580, 375);
    EXPECT2(p.r < 30 && p.g > 220 && p.b > 220, "red 'difference' white is " + str(p) + "; want cyan");
}

DIL_TEST(Render, grab_to_file_wider_than_the_window)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const char* tmp = getenv("TEMP");
    const std::string path = std::string(tmp ? tmp : ".") + "/dil-render-probe-grab.png";
    remove(path.c_str());
    int done = 0;   // 1 written, 2 failed
    dil::grab_to_file(*s.find("#grb").item(), path, 0.0f, 0.0f, [&done](bool ok) { done = ok ? 1 : 2; });
    for (int i = 0; i < 400 && done == 0; ++i)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    VERIFY2(done == 1, "grab_to_file finished and wrote the file");

    std::vector<uint8_t> png, rgba;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        uint8_t buf[4096];
        size_t  n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            png.insert(png.end(), buf, buf + n);
        fclose(f);
    }
    remove(path.c_str());
    int         w = 0, h = 0;
    std::string err;
    VERIFY2(dil::decode_png(png.data(), png.size(), rgba, w, h, err), "the picture decodes: " + err);
    COMPARE(w, 1000);
    COMPARE(h, 40);
    auto px = [&](int x, int y) {
        const uint8_t* q = &rgba[((size_t)y * (size_t)w + (size_t)x) * 4];
        Px p;
        p.r = q[0];
        p.g = q[1];
        p.b = q[2];
        return p;
    };
    // The clipRadius makes it a layer, and a layer was cut to the window's
    // 640 px: the blue end, at 900..1000, came out empty.
    EXPECT2(red(px(300, 20)), "the picture at x 300 is " + str(px(300, 20)));
    EXPECT2(red(px(800, 20)), "the picture at x 800 is " + str(px(800, 20)) + "; want red, past the window's width");
    EXPECT2(blue(px(950, 20)), "the picture at x 950 is " + str(px(950, 20)) + "; want the blue end");
}

// ---- the third pass of 2026-10-25 (tests/regress/render-1025c) --------------

DIL_TEST(Render, gradient_edge_follows_its_stops)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Red, green, red down the box: half way down it is green right to its
    // edges (the reference run). The fringe round the outline was coloured at the
    // corners alone and ran red down the right edge.
    for (int x : { 520, 619 })
    {
        const Px p = at(bm, x, 60);
        EXPECT2(p.g > 200 && p.r < 60, "the gradient's edge column x " + std::to_string(x) + " half way down is " +
                                           str(p) + "; expected the green stop");
    }
}

DIL_TEST(Render, border_wider_than_radius_keeps_the_corner)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // the reference run: radius 8, border 20 -- the outer corner is round, its first
    // row empty out to x + 5. Stroked along its middle at radius 0, it was
    // square.
    for (int dx : { 0, 1, 3 })
    {
        const Px p = at(bm, 130 + dx, 50);
        EXPECT2(white(p), "corner pixel (" + std::to_string(130 + dx) + ", 50) is " + str(p) + "; the reference rounds it off");
    }
    EXPECT2(red(at(bm, 145, 60)), "the border at (145, 60) is " + str(at(bm, 145, 60)) + "; want red");
}

DIL_TEST(Render, border_wider_than_radius_does_not_fold)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Black at half alpha over white: 127 wherever the border is, and the
    // corner no darker (the reference run's least is 127). The stroke's inner side
    // folded over itself inside the corner and drew it up to three times (31).
    int least = 255, lx = 0, ly = 0;
    for (int y = 50; y < 62; ++y)
        for (int x = 200; x < 212; ++x)
        {
            const Px p = at(bm, x, y);
            if (p.g < least)
            {
                least = p.g;
                lx    = x;
                ly    = y;
            }
        }
    EXPECT2(least >= 115, "the corner's darkest pixel (" + std::to_string(lx) + ", " + std::to_string(ly) + ") is " +
                              str(at(bm, lx, ly)) + "; the border is 127 all through");
}

DIL_TEST(Render, border_under_opacity_hides_the_fill)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Opacity 0.5: black border over white is 127 grey, the red fill beside
    // it (255, 127, 127), as the reference run draws them. The fill under the border
    // showed through it: (127, 63, 63).
    const Px b = at(bm, 283, 70), f = at(bm, 310, 70);
    EXPECT2(near(b, 127, 12),
            "the border at (283, 70) is " + str(b) + "; it draws it grey (127, 127, 127)");
    EXPECT2(f.r > 240 && abs(f.g - 127) <= 12, "the fill at (310, 70) is " + str(f) + "; want (255, 127, 127)");
}

DIL_TEST(Render, image_pad_lands_on_whole_pixels)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // The picture is decoded off the frame: frames until it shows.
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && !red(at(bm, 367, 70)); ++i)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bm = s.grab();
    }
    VERIFY2(red(at(bm, 367, 70)), "the picture shows: (367, 70) is " + str(at(bm, 367, 70)));
    // 10 px in 21: the offset is int(11 / 2) = 5, red over 365..369 and
    // blue over 370..374, each column one colour. Half a pixel further, the
    // middle column was smeared purple (128, 0, 128).
    EXPECT2(red(at(bm, 369, 70)), "(369, 70) is " + str(at(bm, 369, 70)) + "; expected the red half's last column");
    EXPECT2(blue(at(bm, 370, 70)), "(370, 70) is " + str(at(bm, 370, 70)) + "; expected the blue half's first column");
    EXPECT2(white(at(bm, 364, 70)) && white(at(bm, 375, 70)),
            "outside the picture (364 and 375, 70): " + str(at(bm, 364, 70)) + ", " + str(at(bm, 375, 70)));
}

DIL_TEST(Render, canvas_line_after_close_path_starts_anew)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // moveTo(5, 5), lineTo(45, 5), lineTo(45, 45), closePath(), lineTo(5, 45):
    // the triangle's closing edge runs back to (5, 5), and the last line
    // starts from there (the reference run). Added to the closed contour, the line went
    // from (45, 45) to (5, 45) instead and the closing edge from there.
    EXPECT2(red(at(bm, 145, 270)), "the closing edge at (145, 270) is " + str(at(bm, 145, 270)) + "; want red");
    EXPECT2(white(at(bm, 145, 290)), "(145, 290), under the triangle, is " + str(at(bm, 145, 290)) +
                                          "; it draws no line there");
    EXPECT2(red(at(bm, 125, 270)), "the line from the start at (125, 270) is " + str(at(bm, 125, 270)));
}

// ---- RenderProbe2: the review of 2026-10-26 (tests/regress/render-1026) -------

namespace {

// A screen whose pictures have landed: they decode off the frame.
dil::test::Bitmap settled_grab(Screen<ui::RenderProbe2>& s, int x, int y)
{
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && white(at(bm, x, y)); ++i)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bm = s.grab();
    }
    return bm;
}

} // namespace

DIL_TEST(Render, radial_gradient_behind_an_outside_focus_is_clear)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Circle r 20 at (60, 50), focus (120, 50) r 0: past the focus, away from
    // the circle, every root of the gradient has a negative radius, and
    // the reference run leaves it white. It was the first stop's red.
    EXPECT2(white(at(bm, 190, 50)), "(190, 50), behind the focus, is " + str(at(bm, 190, 50)) + "; expected: white");
    EXPECT2(blue(at(bm, 60, 50)), "(60, 50), the circle's centre, is " + str(at(bm, 60, 50)) + "; want blue");
}

DIL_TEST(Render, odd_dash_pattern_gets_a_gap_of_one)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // [3] at width 2 is the pen's [3, 1]: dashes over x 0..6, 8..14, 16..22
    // (the reference run). Repeated as [3, 3] the second began at 12; and a flat end
    // smeared half a pixel on put 127 grey at x 6.
    for (int x : { 0, 5, 8, 13, 16, 21 })
        EXPECT2(black(at(bm, x, 130)), "dash pixel (" + std::to_string(x) + ", 130) is " + str(at(bm, x, 130)));
    for (int x : { 6, 7, 14, 15 })
        EXPECT2(white(at(bm, x, 130)), "gap pixel (" + std::to_string(x) + ", 130) is " + str(at(bm, x, 130)));
}

DIL_TEST(Render, canvas_dashes_are_in_line_widths)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_grab(s, 3, 169);
    // [4, 2] at lineWidth 2 is the pen's 8 on, 4 off: dashes over x 0..8,
    // 12..20 (the reference run). In user units it was 4 on, 2 off, so x 5 was a gap
    // and x 9 a dash.
    for (int x : { 0, 5, 7, 12, 19 })
        EXPECT2(black(at(bm, x, 169)), "dash pixel (" + std::to_string(x) + ", 169) is " + str(at(bm, x, 169)));
    for (int x : { 8, 9, 10, 11 })
        EXPECT2(white(at(bm, x, 169)), "gap pixel (" + std::to_string(x) + ", 169) is " + str(at(bm, x, 169)));
}

DIL_TEST(Render, multieffect_blur_spreads)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // Red over white: how much red is 255 less the green. The left edge is
    // at x 40; the reference run has 17 at 6 px out and 242 at 6 px in.
    const int out = 255 - at(bm, 34, 260).g, in = 255 - at(bm, 46, 260).g;
    EXPECT2(out < 45, "6 px outside the blurred edge: " + std::to_string(out) + "; reference 17, want under 45");
    EXPECT2(in > 225, "6 px inside it: " + std::to_string(in) + "; reference 242, want over 225");
}

DIL_TEST(Render, multieffect_default_blur_max_is_in_dp)
{
    dil::test::ScreenOptions o = opts();
    o.width  = 1280.0f;
    o.height = 960.0f;
    o.scale  = 2.0f;
    Screen<ui::RenderProbe2> s(o);
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // mfb (blurMax unwritten) and mfe (blurMax: 32) 120 dp apart, row by row
    // across mfb's left edge at x 80 px.
    int worst = 0, wx = 0;
    for (int x = 40; x < 120; ++x)
    {
        const int d = abs(at(bm, x, 520).g - at(bm, x + 240, 520).g);
        if (d > worst)
        {
            worst = d;
            wx    = x;
        }
    }
    EXPECT2(worst <= 4, "the default blurMax blurs as blurMax: 32 does at scale 2; differs by " +
                            std::to_string(worst) + " at x " + std::to_string(wx));
}

DIL_TEST(Render, multieffect_shadow_without_padding_stays_inside)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The item is 280..320 x 240..280; the shadow 10 px right and down.
    for (const Px& p : { at(bm, 324, 270), at(bm, 300, 284), at(bm, 324, 284) })
        EXPECT2(white(p), "past the item, where the shadow would fall without padding: " + str(p));
}

DIL_TEST(Render, canvas_stroke_stretches_with_the_scale)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The ellipse's left end is at x 20 of the canvas (360 + 20): the line
    // runs up and down there, 16 px wide (12..28); across its top (y 30) 4.
    for (int x : { 374, 386 })
        EXPECT2(red(at(bm, x, 350)), "inside the 16 px wide side, (" + std::to_string(x) + ", 350) is " +
                                         str(at(bm, x, 350)));
    for (int x : { 368, 392 })
        EXPECT2(white(at(bm, x, 350)), "outside it, (" + std::to_string(x) + ", 350) is " + str(at(bm, x, 350)));
    EXPECT2(red(at(bm, 460, 330)), "the top, (460, 330), is " + str(at(bm, 460, 330)));
    for (int y : { 325, 335 })
        EXPECT2(white(at(bm, 460, y)), "4 px wide across the top: (460, " + std::to_string(y) + ") is " +
                                           str(at(bm, 460, y)));
}

DIL_TEST(Render, canvas_draw_image_scales_unfiltered)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_grab(s, 20, 445);
    VERIFY2(!white(at(bm, 20, 445)), "the picture shows: (20, 445) is " + str(at(bm, 20, 445)));
    // The blue half, 5 texels over 40 px: blue to its left edge, where the
    // picture's red texel beside it was filtered in (purple).
    for (int x : { 0, 1, 20, 39 })
        EXPECT2(blue(at(bm, x, 445)), "the blue half at (" + std::to_string(x) + ", 445) is " + str(at(bm, x, 445)));
    // The whole picture over x 60..100: red to 79, blue from 80.
    EXPECT2(red(at(bm, 79, 445)), "the whole picture's red half ends at (79, 445): " + str(at(bm, 79, 445)));
    EXPECT2(blue(at(bm, 80, 445)), "and its blue half starts at (80, 445): " + str(at(bm, 80, 445)));
}

DIL_TEST(Render, text_is_black_unless_coloured)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Text* t = dynamic_cast<const dil::Text*>(s.find("#tdc").item());
    VERIFY2(t != nullptr, "the Text is there");
    EXPECT2(t->color.u32() == dil::Color::rgba(0, 0, 0, 255).u32(), "a Text with no colour is black, as usual");
}

DIL_TEST(Render, border_image_mirror_turns_the_picture)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_grab(s, 225, 30);
    VERIFY2(!white(at(bm, 225, 30)), "the picture shows: (225, 30) is " + str(at(bm, 225, 30)));
    EXPECT2(blue(at(bm, 225, 30)), "mirrored, the left (225, 30) is " + str(at(bm, 225, 30)) + "; want blue");
    EXPECT2(red(at(bm, 255, 30)), "and the right (255, 30) is " + str(at(bm, 255, 30)) + "; want red");
}

DIL_TEST(Render, gradient_does_not_show_past_an_opaque_border)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The top-left corner's outside: the border (32, 32, 128) fading into
    // white, red and green equal, as the reference run draws it. The gradient (red
    // there) under the border's anti-aliased edge made them pink: (145, 85, 130).
    int worst = 0, wx = 0, wy = 0;
    for (int y = 10; y < 22; ++y)
        for (int x = 280; x < 292; ++x)
        {
            const Px p = at(bm, x, y);
            if (p.b < p.r)
                continue;   // inside the border, on the gradient
            if (abs(p.r - p.g) > worst)
            {
                worst = abs(p.r - p.g);
                wx    = x;
                wy    = y;
            }
        }
    EXPECT2(worst <= 16, "the corner's edge at (" + std::to_string(wx) + ", " + std::to_string(wy) + ") is " +
                             str(at(bm, wx, wy)) + "; the gradient's red shows through the border");
}

DIL_TEST(Render, image_scoped_alignment_crops_to_the_right)
{
    Screen<ui::RenderProbe2> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled_grab(s, 430, 30);
    // 10 px square in 20 by 40: scaled to 40, cropped across. AlignRight
    // shows the right half, which is blue all the way.
    EXPECT2(blue(at(bm, 422, 30)), "(422, 30) is " + str(at(bm, 422, 30)) + "; AlignRight shows the blue half");
    EXPECT2(blue(at(bm, 437, 30)), "(437, 30) is " + str(at(bm, 437, 30)) + "; want blue");
}

// ---- RenderProbe3: what dilc used to refuse or drop (2026-10-26) ----------

namespace {

bool green_(const Px& p) { return p.g > 200 && p.r < 60 && p.b < 60; }
bool yellow(const Px& p) { return p.r > 200 && p.g > 200 && p.b < 60; }

dil::test::Bitmap settled3(Screen<ui::RenderProbe3>& s, int x, int y)
{
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && white(at(bm, x, y)); ++i)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bm = s.grab();
    }
    return bm;
}

} // namespace

DIL_TEST(Render, image_mirror_vertically_and_source_clip_rect)
{
    Screen<ui::RenderProbe3> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled3(s, 15, 15);
    EXPECT2(blue(at(bm, 15, 15)), "mirrorVertically puts the blue quarter top left: " + str(at(bm, 15, 15)));
    EXPECT2(yellow(at(bm, 45, 15)), "and the yellow top right: " + str(at(bm, 45, 15)));
    for (const Px& p : { at(bm, 62, 12), at(bm, 98, 12), at(bm, 62, 48), at(bm, 98, 48) })
        EXPECT2(green_(p), "sourceClipRect on the green quarter, stretched, is green everywhere: " + str(p));
    const dil::Item* n = s.find("#isn").item();
    VERIFY2(n != nullptr, "the unsized Image is there");
    EXPECT2(n->frame.w == 4.0f && n->frame.h == 2.0f,
            "an unsized Image takes its sourceClipRect's size: " + std::to_string(n->frame.w) + " x " +
                std::to_string(n->frame.h) + ", want 4 x 2");
    EXPECT2(blue(at(bm, 60, 60)) && yellow(at(bm, 63, 61)), "and shows that part, the bottom half: " +
                                                                str(at(bm, 60, 60)) + " " + str(at(bm, 63, 61)));
}

DIL_TEST(Render, border_image_smooth_and_mirror_vertically)
{
    Screen<ui::RenderProbe3> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled3(s, 128, 28);
    // The middle slice is texels 1..3 over 38 px: at 18, 18 filtering would
    // mix all four quarters; unfiltered it is the red one's texel.
    EXPECT2(red(at(bm, 128, 28)), "smooth: false samples the middle unfiltered: " + str(at(bm, 128, 28)));
    EXPECT2(blue(at(bm, 165, 15)), "mirrorVertically turns the BorderImage over: " + str(at(bm, 165, 15)));
}

DIL_TEST(Render, canvas_fill_rule_both_ways)
{
    Screen<ui::RenderProbe3> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    for (int x0 : { 210, 300, 390 })
    {
        const std::string at_ = " (canvas at x " + std::to_string(x0) + ")";
        EXPECT2(red(at(bm, x0 + 5, 15)), "the ring is filled: " + str(at(bm, x0 + 5, 15)) + at_);
        EXPECT2(white(at(bm, x0 + 30, 40)), "the inner rect is a hole: " + str(at(bm, x0 + 30, 40)) + at_);
    }
    EXPECT2(green_(at(bm, 465, 85)), "isPointInPath(..., \"evenodd\") puts the hole outside: " +
                                         str(at(bm, 465, 85)));
}

DIL_TEST(Render, shader_effect_source_as_an_item)
{
    Screen<ui::RenderProbe3> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled3(s, 70, 130);
    for (const Px& p : { at(bm, 62, 122), at(bm, 118, 122), at(bm, 62, 178), at(bm, 118, 178) })
        EXPECT2(green_(p), "the source's green quarter, stretched over the ShaderEffectSource: " + str(p));
    EXPECT2(white(at(bm, 145, 135)), "hideSource leaves the source out where it is: " + str(at(bm, 145, 135)));
    EXPECT2(red(at(bm, 185, 135)), "and shows it in the ShaderEffectSource: " + str(at(bm, 185, 135)));
    EXPECT2(blue(at(bm, 225, 135)), "a source written visible: false is shown: " + str(at(bm, 225, 135)));
    const dil::Item* n = s.find("#sen").item();
    VERIFY2(n != nullptr, "the unsized ShaderEffectSource is there");
    EXPECT2(n->frame.w == 0.0f && n->frame.h == 0.0f, "with no size it is 0 x 0: " + std::to_string(n->frame.w) +
                                                          " x " + std::to_string(n->frame.h));
}

// A name looked for while running and found nowhere (a Canvas's loadImage(), a
// source a binding works out), then an Image whose picture dilc embedded under
// that same name: the embedded one shows, and so does the Image that looked
// first. The lookup's error was cached under the name and every Image of the
// shipped picture drew nothing after it (2026-10-30: Render's Image tests went
// white when a RenderProbe3 Canvas ran before them).
DIL_TEST(Render, shipped_picture_replaces_a_failed_lookup)
{
    static const uint8_t px[2 * 2 * 4] = { 255, 0, 0, 255, 0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255 };
    const char* name = "render-probe-shipped-after-a-lookup.png";   // in no asset root
    dil::Image looked;
    looked.set_source(name);
    EXPECT2(looked.status() == 3, "found nowhere while running: an error (" + std::to_string(looked.status()) + ")");
    dil::Image shipped;
    shipped.embed_rgba(name, px, 2, 2);
    EXPECT2(shipped.status() == 1, "the shipped picture is ready (" + std::to_string(shipped.status()) + ")");
    EXPECT2(looked.status() == 1, "the Image that looked first has it too (" + std::to_string(looked.status()) + ")");
    EXPECT2(looked.pixel_size().w == 2.0f, "at its size (" + std::to_string(looked.pixel_size().w) + ")");
}

DIL_TEST(Render, canvas_methods_without_its_id)
{
    // The Canvas's loadImage() names render-probe-halves.png, which no Image of
    // RenderProbe3 ships: it is found while running, as an app's asset, here
    // beside the .dil that names it (as the preview adds each .dil's folder).
    // It drew before only when a RenderProbe2 test had run first, its Images
    // having put that picture in the cache.
    static const bool rooted = [] {
        const std::string f = __FILE__;
        dil::desktop::add_asset_root(f.substr(0, f.find_last_of("/\\")));
        return true;
    }();
    (void)rooted;
    Screen<ui::RenderProbe3> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled3(s, 490, 30);
    EXPECT2(red(at(bm, 490, 30)) && blue(at(bm, 510, 30)),
            "loadImage()/requestPaint() with no id drew the picture: " + str(at(bm, 490, 30)) + " " +
                str(at(bm, 510, 30)));
}

// ---- RenderProbe4: the ninth rendering pass (2026-10-27) -------------------

namespace {

dil::test::Bitmap settled4(Screen<ui::RenderProbe4>& s)
{
    // The Canvas paints a frame or two after the rest.
    dil::test::Bitmap bm = s.grab();
    for (int i = 0; i < 50 && white(at(bm, 200, 45)) && white(at(bm, 300, 45)) && white(at(bm, 250, 20)); ++i)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bm = s.grab();
    }
    return bm;
}

} // namespace

DIL_TEST(Render, gradient_stops_out_of_order_are_sorted)
{
    Screen<ui::RenderProbe4> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled4(s);
    // The box is y 10..110: t 0.3 is y 40, t 0.7 is y 80.
    EXPECT2(blue(at(bm, 30, 40)), "at t 0.3 it draws the blue stop: " + str(at(bm, 30, 40)));
    EXPECT2(green_(at(bm, 30, 80)), "at t 0.7 the lime one: " + str(at(bm, 30, 80)));
}

DIL_TEST(Render, shape_miter_limit_is_the_reference_pen_limit)
{
    Screen<ui::RenderProbe4> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled4(s);
    // The apex is (120, 20); a miter reaches up to y 14, a bevel stops at 18.5.
    const Px a = at(bm, 119, 16), b = at(bm, 120, 16);
    EXPECT2(a.r < 100 || b.r < 100, "the miter's tip is inked at y 16: " + str(a) + " " + str(b));
}

DIL_TEST(Render, dashed_canvas_ellipse_has_no_spike)
{
    Screen<ui::RenderProbe4> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled4(s);
    // The ellipse is x 200..300, y 20..90; at y 35 and 75 its edge is 9 px in
    // from x 300, where the spike stood.
    for (int y : { 30, 35, 75, 80 })
        EXPECT2(white(at(bm, 300, y)), "(300, " + std::to_string(y) + ") is " + str(at(bm, 300, y)) +
                                           "; nothing is drawn beside the ellipse");
}

DIL_TEST(Render, reference_linear_gradient_runs)
{
    Screen<ui::RenderProbe4> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled4(s);
    const Px p = at(bm, 449, 10);
    EXPECT2(p.r >= 100 && p.r <= 122, "the top right is " + str(p) + "; it draws (111, 0, 144) there");
}

DIL_TEST(Render, corner_radius_is_held_to_half_the_shorter_side)
{
    Screen<ui::RenderProbe4> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = settled4(s);
    // 40 about (540, 50): (567.5, 77.5) is inside; 45 about (535, 45) left it out.
    EXPECT2(red(at(bm, 567, 77)), "(567, 77) is " + str(at(bm, 567, 77)) + "; the corner of 40 covers it");
}
