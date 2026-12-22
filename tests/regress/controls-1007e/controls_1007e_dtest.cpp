// Controls review PASS 10 (2026-10-07): two suspected findings, probed.
// Each check states the expected behaviour; a failure is a finding, not a regression.
// See controls-1007e-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007e -Dil controls-1007e-probe.dil -Cpp controls_1007e_dtest.cpp
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007e -Dil controls-1007e-probe.dil -Cpp controls_1007e_dtest.cpp -Style material2
#include "controls-1007e-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007e;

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

} // namespace

// the reference : each handle's value is clamped
// against the OTHER handle as it is written -- second.value lives in
// [first.value, to] -- so writing second.value below first brings the WRITE
// back up to first.value, and first stays where it was.
DIL_TEST(ControlsPass10, range_slider_write_clamps_the_written_handle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabs(s->rsbFirst() - 20.0) < 0.001 && fabs(s->rsbSecond() - 80.0) < 0.001,
            "the pair starts at 20/80: " + num((float)s->rsbFirst()) + "/" +
            num((float)s->rsbSecond()));

    s.call(&Probe::fn_rsbWriteSecondLow);   // second.value = 10
    EXPECT2(s.settle(), "the write settles");
    EXPECT2(fabs(s->rsbSecond() - 20.0) < 0.001,
            "second comes back to first (it clamps the write to [first, to]): got " +
            num((float)s->rsbSecond()));
    EXPECT2(fabs(s->rsbFirst() - 20.0) < 0.001,
            "first stays where it was: got " + num((float)s->rsbFirst()));
}

// The symmetric case: first.value written past second comes back to second,
// and second stays -- which DIL's ordering happens to get right already.
DIL_TEST(ControlsPass10, range_slider_write_clamps_first_against_second)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_rsbWriteFirstHigh);   // first.value = 95
    EXPECT2(s.settle(), "the write settles");
    EXPECT2(fabs(s->rsbFirst() - 80.0) < 0.001,
            "first comes back to second (it clamps the write to [from, second]): got " +
            num((float)s->rsbFirst()));
    EXPECT2(fabs(s->rsbSecond() - 80.0) < 0.001,
            "second stays where it was: got " + num((float)s->rsbSecond()));
}

// material2's Ripple maps the control's press point into the background it
// is drawn in (its anchor), so the wave is centred on the finger. In a style
// whose Button has insets (material2: 6 dp top and bottom), the background
// art is 6 dp lower than the control -- a press point handed over in control
// coordinates draws the wave topInset BELOW the finger.
//
// The check: press the pill's background centre and hold three frames. Rows
// an equal distance above and below the press point, inside the pill, must
// then look the same -- the growing circle covers both or neither. An origin
// 6 px low covers the lower row first and leaves the upper one bare.
DIL_TEST(ControlsPass10, ripple_centred_on_the_finger_despite_insets)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const float inset = (float)s->qripTopInset();
    // Only a style whose buttons keep insets can show the offset.
    if (inset < 4.0f)
        return;

    const dil::Rect b = s.find("#qrip").rect();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");

    // The centre of the background box (the control less its insets).
    const float bgTop = b.y + inset;
    const float bgBot = b.y + b.h - (float)s->qripBottomInset();
    const float cx = b.x + b.w * 0.5f;
    const float cy = (bgTop + bgBot) * 0.5f;

    s.press(0, cx, cy);
    s.frames(3);
    dil::test::Bitmap during = s.grab();
    EXPECT2(during.ok(), "the pressed screen grabs");
    s.release(0, cx, cy);
    s.frames(40);   // the ripple and its fade finish

    // +-12 dp of the press point: with the ~14 px wave three frames in, a
    // centred one covers both rows; one drawn 6 px low covers only the lower.
    const int x  = (int)cx;
    const int up = (int)(cy - 12.0f);
    const int dn = (int)(cy + 12.0f);
    const int du = px_diff(before, during, x, up);
    const int dd = px_diff(before, during, x, dn);
    EXPECT2(abs(du - dd) <= 2,
            "rows 12 dp above and below the finger changed alike (the wave is centred): "
            "above " + num((float)du) + ", below " + num((float)dd));
}
