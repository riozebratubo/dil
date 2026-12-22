// Controls review PASS 9 (2026-10-07): geometry -- widths, paddings, where
// the label lands. Each check states the expected behaviour; a failure is a finding.
// See controls-1007d-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007d -Dil controls-1007d-probe.dil -Cpp controls_1007d_dtest.cpp
#include "controls-1007d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007d;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

// The pixel's RGB, as "r,g,b" for a message.
std::string rgb(const dil::test::Bitmap& b, int x, int y)
{
    const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
    return std::to_string(p[0]) + "," + std::to_string(p[1]) + "," + std::to_string(p[2]);
}

// How far apart two bitmaps' RGB are at one pixel (the biggest channel).
int px_diff(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int x, int y)
{
    const uint8_t* pa = &a.rgba[((size_t)y * a.w + x) * 4];
    const uint8_t* pb = &b.rgba[((size_t)y * b.w + x) * 4];
    int d = 0;
    for (int i = 0; i < 3; ++i)
        d = std::max(d, abs((int)pa[i] - (int)pb[i]));
    return d;
}

// ...and within one bitmap, between two pixels.
int px_diff_at(const dil::test::Bitmap& a, int x1, int y1, int x2, int y2)
{
    const uint8_t* p1 = &a.rgba[((size_t)y1 * a.w + x1) * 4];
    const uint8_t* p2 = &a.rgba[((size_t)y2 * a.w + x2) * 4];
    int d = 0;
    for (int i = 0; i < 3; ++i)
        d = std::max(d, abs((int)p1[i] - (int)p2[i]));
    return d;
}

} // namespace

// expected: a Button's content item spans leftPadding .. width - rightPadding; a
// label with less room than it wants is elided inside that span, never drawn
// left of the padding (or off the button altogether).
DIL_TEST(ControlsPass9, narrow_button_label_inside_the_padding)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#bn").rect();
    const dil::Rect t = s.find("text:'A very long caption indeed'").rect();
    const float lo = b.x + (float)s->bnLeftPad();
    const float hi = b.x + b.w - (float)s->bnRightPad();
    EXPECT2(t.x >= lo - 2.0f,
            "the label starts at the left padding: label x " + num(t.x) +
            ", padding edge " + num(lo));
    EXPECT2(t.x + t.w <= hi + 2.0f,
            "the label ends inside the right padding: label end " + num(t.x + t.w) +
            ", padding edge " + num(hi));
}

// a Button wider than its label centres the label.
DIL_TEST(ControlsPass9, wide_button_label_centred)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#bw").rect();
    const dil::Rect t = s.find("text:'Save'").rect();
    const float bc = b.x + b.w * 0.5f;
    const float tc = t.x + t.w * 0.5f;
    EXPECT2(fabsf(bc - tc) <= 1.5f,
            "the label sits in the middle: button centre " + num(bc) + ", label centre " + num(tc));
}

// A TabButton outside a bar hugs its label (the file says so), and its width
// holds frame after frame: the text cap reads the tab's own width, which must
// not feed back into the tab's size and shrink it a padding per pass.
DIL_TEST(ControlsPass9, standalone_tab_button_width_holds)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const float w1 = (float)s->tbaW();
    EXPECT2(w1 > 60.0f, "a standalone tab is about its label's width; got " + num(w1));
    s.frames(30);
    const float w2 = (float)s->tbaW();
    EXPECT2(fabsf(w1 - w2) <= 0.5f,
            "the width holds over 30 frames: " + num(w1) + " then " + num(w2));
    EXPECT2(s.settle(), "the screen settles again");
    const float w3 = (float)s->tbaW();
    EXPECT2(fabsf(w1 - w3) <= 0.5f,
            "the width holds across another settle: " + num(w1) + " then " + num(w3));
}

// expected: a CheckBox's label sits at the leading edge, clear of the indicator
// (indicator.width + spacing), however wide the box is -- not centred in the
// leftover room.
DIL_TEST(ControlsPass9, wide_check_box_label_at_the_leading_edge)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#cbw").rect();
    const dil::Rect t = s.find("text:'Wrap long lines'").rect();
    const float want = b.x + (float)s->cbwLeftPad() + (float)s->cbwInd() + (float)s->cbwGap();
    EXPECT2(fabsf(t.x - want) <= 2.0f,
            "the label starts beside the indicator: label x " + num(t.x) + ", wanted " + num(want));
}

// a Switch's label the same.
DIL_TEST(ControlsPass9, wide_switch_label_at_the_leading_edge)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#sww").rect();
    const dil::Rect t = s.find("text:'Mobile data'").rect();
    const float want = b.x + (float)s->swwLeftPad() + (float)s->swwInd() + (float)s->swwGap();
    EXPECT2(fabsf(t.x - want) <= 2.0f,
            "the label starts beside the indicator: label x " + num(t.x) + ", wanted " + num(want));
}

// The ripple stays inside the control's rounded silhouette: a press beside a
// rounded corner used to draw a square block over the curve (the box was too
// small to hold the corner's radius and the renderer clamped it).
DIL_TEST(ControlsPass9, ripple_stays_inside_the_rounded_corner)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#rip").rect();
    const float r = (float)s->ripRadius();
    // A style whose buttons are square-ish has no curve to poke past.
    if (r < 8.0f)
        return;

    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");

    // A press in the bottom-left corner region, held while the ripple grows.
    const float px = b.x + 0.2f * r;
    const float py = b.y + b.h - 0.2f * r;
    s.press(0, px, py);
    s.frames(3);
    dil::test::Bitmap during = s.grab();
    EXPECT2(during.ok(), "the pressed screen grabs");
    s.release(0, px, py);
    s.frames(40);   // the ripple and its fade finish

    // Outside the silhouette (1.13 r from the corner arc's centre) but inside
    // the box: nothing may change there. Inside it (0.71 r): the ripple shows.
    const int ox = (int)(b.x + 0.2f * r);
    const int oy = (int)(b.y + b.h - 0.2f * r) - 1;
    const int ix = (int)(b.x + 0.5f * r);
    const int iy = (int)(b.y + b.h - 0.5f * r);
    EXPECT2(px_diff(before, during, ox, oy) <= 2,
            "the corner outside the curve stays the page's (" + rgb(before, ox, oy) +
            " before, " + rgb(during, ox, oy) + " pressed)");
    EXPECT2(px_diff(before, during, ix, iy) >= 3,
            "the ripple shows inside the curve (" + rgb(before, ix, iy) +
            " before, " + rgb(during, ix, iy) + " pressed)");
}

// it draws a Rectangle's border entirely inside the item: a 6 px border's
// outer edge sits on the frame (it used to reach 2.5 px outside, where a
// clipping ancestor shaved it and neighbours were overlapped).
DIL_TEST(ControlsPass9, thick_border_stays_inside_the_frame)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#bord").rect();
    dil::test::Bitmap shot = s.grab();
    EXPECT2(shot.ok(), "the screen grabs");

    const int y = (int)(b.y + b.h * 0.5f);
    const int page = (int)(b.x - 10.0f);       // far enough left to be the page
    EXPECT2(px_diff_at(shot, (int)b.x - 2, y, page, y) <= 2,
            "two px left of the frame is the page (" + rgb(shot, (int)b.x - 2, y) +
            " vs " + rgb(shot, page, y) + ")");
    EXPECT2(px_diff_at(shot, (int)b.x + 2, y, page, y) >= 3,
            "two px right of the frame is the stroke (" + rgb(shot, (int)b.x + 2, y) +
            " vs " + rgb(shot, page, y) + ")");
}
