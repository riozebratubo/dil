// Checks that a picture decoded on a worker makes the layout run again,
// ported onto dil/test. Same two screens as
// async-test.cpp, generated the same way by async-dtest.ps1; each of its two
// checks is now its own registered test.
//
//   tests\runtime-visuals\async-dtest.ps1
//
// An Image with no width or height of its own is 0 x 0 until its pixels
// arrive. Nothing in the reactive graph knows that they have -- no binding
// named the picture, so no slot goes dirty -- and without something else the
// item would stay 0 x 0 for good. dil::content_revision() is that something
// else: the runtime bumps it when a decode lands, and every screen watches
// it.
//
// The screens driven here are written so the counter is the only thing that
// can move anything: two coloured bands with the Image between them, one
// property reporting where the lower band is, and not one binding that reads
// the Image. The two name different files so that neither finds the other's
// pixels in the cache -- they are the same picture, so what the one settles
// at is what the other has from the start.
#include "dil/test/dil_test.h"

#include "dil/runtime/dil.h"

#include "AsyncCheck.dil.h"
#include "AsyncCheckSync.dil.h"

#include <math.h>

#include <chrono>
#include <thread>

namespace {

const float kBand = 24.0f;   // the upper band's height, from the .dil

// One frame, with no GL anywhere: the draw list is filled and thrown away.
template <class Screen>
void frame(Screen& s, int n)
{
    const dil::Rect screen{ 0.0f, 0.0f, 400.0f, 800.0f };
    dil::set_display(screen);
    dil::set_frame_time(1.0f / 60.0f, n / 60.0);
    dil::Frame f = dil::begin_fullscreen(1.0f, screen);
    s.build(f.ctx);
    dil::end(f);
}

// Frames until the lower band moves, or until the patience runs out. Real
// time passes between them, because a real worker is doing the decoding.
template <class Screen>
int settle(Screen& s, float from, int max_frames)
{
    for (int i = 1; i <= max_frames; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        frame(s, i);
        if (fabsf(s.bandY() - from) > 0.01f)
            return i;
    }
    return -1;
}

} // namespace

DIL_TEST(Async, synchronous_has_the_picture_at_once)
{
    ui::SyncScreen s;
    frame(s, 0);
    EXPECT2(s.bandY() > kBand + 1.0f,
            "the lower band is where it would be with no picture at all");
}

DIL_TEST(Async, asynchronous_relays_when_the_decode_lands)
{
    // What the same picture comes to synchronously, measured first so the
    // asynchronous screen has a number to reach.
    float want = 0.0f;
    {
        ui::SyncScreen s;
        frame(s, 0);
        want = s.bandY();
    }

    ui::Screen s;
    frame(s, 0);
    const float first = s.bandY();
    EXPECT2(fabsf(first - kBand) < 0.01f, "the picture is not there on the first frame");

    const int took = settle(s, first, 600);
    VERIFY2(took > 0, "the layout ran again when the picture landed");
    EXPECT2(took > 1, "and not on the very next frame, which would be no worker at all");
    EXPECT2(fabsf(s.bandY() - want) < 0.01f, "it ends up where the same picture put it synchronously");

    // And stays: the counter is read once, not re-read every frame.
    const float settled = s.bandY();
    for (int i = 0; i < 30; ++i)
        frame(s, 1000 + i);
    EXPECT2(fabsf(s.bandY() - settled) < 0.01f, "and stays where it landed");
}
