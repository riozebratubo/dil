// Checks that a picture decoded on a worker makes the layout run again.
//
//   tests\runtime-visuals\async-test.ps1
//
// An Image with no width or height of its own is 0 x 0 until its pixels arrive.
// Nothing in the reactive graph knows that they have -- no binding named the
// picture, so no slot goes dirty -- and without something else the item would
// stay 0 x 0 for good. dil::content_revision() is that something else: the
// runtime bumps it when a decode lands, and every screen watches it.
//
// The screens driven here are written so the counter is the only thing that can
// move anything: two coloured bands with the Image between them, one property
// reporting where the lower band is, and not one binding that reads the Image.
// The two name different files so that neither finds the other's pixels in the
// cache -- they are the same picture, so what the one settles at is what the
// other has from the start.
#include "dil/runtime/dil.h"

#include "AsyncCheck.dil.h"
#include "AsyncCheckSync.dil.h"

#include <math.h>
#include <stdio.h>

#include <chrono>
#include <thread>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what, const char* detail = nullptr)
{
    ++checks;
    if (ok)
    {
        printf("ok   %s\n", what);
        return;
    }
    ++failures;
    printf("FAIL %s%s%s\n", what, detail ? " -- " : "", detail ? detail : "");
}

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

// Frames until the lower band moves, or until the patience runs out. Real time
// passes between them, because a real worker is doing the decoding.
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

const float kBand = 24.0f;   // the upper band's height, from the .dil

} // namespace

int main()
{
    // ---- synchronous: what the picture comes to ----------------------------
    // Done first, so the number the asynchronous one has to reach is measured
    // rather than worked out from what the decoder does about sourceSize.
    float want = 0.0f;
    {
        ui::SyncScreen s;
        frame(s, 0);
        want = s.bandY();
        printf("     synchronous:  lower band at %.1f on the first frame\n", (double)want);
        check(want > kBand + 1.0f, "synchronous has the picture on the first frame",
              "the lower band is where it would be with no picture at all");
    }

    // ---- asynchronous ------------------------------------------------------
    {
        ui::Screen s;
        frame(s, 0);
        const float first = s.bandY();
        printf("     asynchronous: lower band at %.1f on the first frame\n", (double)first);
        check(fabsf(first - kBand) < 0.01f, "the picture is not there on the first frame");

        const int took = settle(s, first, 600);
        printf("     asynchronous: lower band at %.1f after %d frame(s)\n",
               (double)s.bandY(), took);
        check(took > 0, "the layout ran again when the picture landed",
              "the lower band never moved");
        check(took > 1, "and not on the very next frame, which would be no worker at all");
        check(fabsf(s.bandY() - want) < 0.01f,
              "it ends up where the same picture put it synchronously");

        // And stays: the counter is read once, not re-read every frame.
        const float settled = s.bandY();
        for (int i = 0; i < 30; ++i)
            frame(s, 1000 + i);
        check(fabsf(s.bandY() - settled) < 0.01f, "and stays where it landed");
    }

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
