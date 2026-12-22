// Controls review 31 (2026-11-22): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122e -Dil controls-1122e-probe.dil -Cpp controls_1122e_dtest.cpp [-Style x]
#include "controls-1122e-probe.dil.h"

#include "dil/runtime/dil_expressive.h"
#include "dil/runtime/dil_menubar.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;
using P = ui::Controls1122eProbe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

float handle_w() { return (float)ui::Theme::splitHandleWidth(); }

} // namespace

// ---- 1. ToolBar: its padding counts in its height ----------------------------

DIL_TEST(R31ToolBar, padding_counts_in_the_height)
{
    S s(opts());
    s.frames(4);
    printf("  bar %.1f, button y %.1f h %.1f\n", s->tbH(), s->tbBtnY(), s->tbBtnH());
    VERIFY(s->tbBtnH() > 0.0);
    // 12 above and 12 below the button, and the button not squashed.
    COMPARE_NEAR(s->tbH(), s->tbBtnH() + 24.0, 1.0);
}

// ---- 2. SplitView: the last pane fills; limits hold ---------------------------

DIL_TEST(R31Split, with_no_fill_pane_the_last_takes_the_resize)
{
    S s(opts());
    s.frames(6);
    const float h = handle_w();
    COMPARE_NEAR(s->paW(), 200.0, 1.0);
    COMPARE_NEAR(s->pbW(), 500.0 - 200.0 - h, 1.0);
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setSvW(c, 1000.0); });
    s.frames(6);
    printf("  at 1000: a %.1f b %.1f\n", s->paW(), s->pbW());
    // Before: every pane scaled by 2, A at 400 past its maximum 250.
    COMPARE_NEAR(s->paW(), 200.0, 1.0);
    COMPARE_NEAR(s->pbW(), 1000.0 - 200.0 - h, 1.0);
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setSvW(c, 400.0); });
    s.frames(6);
    COMPARE_NEAR(s->paW(), 200.0, 1.0);
    COMPARE_NEAR(s->pbW(), 400.0 - 200.0 - h, 1.0);
}

DIL_TEST(R31Split, a_fill_pane_at_its_maximum_leaves_the_rest_inside_their_limits)
{
    S s(opts());
    s.frames(6);
    const float h = handle_w();
    // 1400: B stops at 400, and the 784 left shared out evenly (A and C ask
    // 100 each) would put A at 492; it stops at 300 and C takes the rest.
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setSv2W(c, 1400.0); });
    s.frames(6);
    printf("  at 1400: a %.1f b %.1f c %.1f\n", s->qaW(), s->qbW(), s->qcW());
    VERIFY(s->qbW() <= 400.5);
    VERIFY(s->qaW() <= 300.5);
    COMPARE_NEAR(s->qbW(), 400.0, 1.0);
    // Within their limits, and still filling the view.
    COMPARE_NEAR(s->qaW() + s->qbW() + s->qcW(), 1400.0 - 2.0 * h, 1.5);
    COMPARE_NEAR(s->qaW(), 300.0, 1.0);
}

// ---- 3. Alt: only a bar of the window the key came to -------------------------

DIL_TEST(R31MenuBar, alt_focuses_this_windows_bar_and_not_another)
{
    S s(opts());
    s.frames(4);
    VERIFY(!s->fileFocus());
    // From a tree that is not this screen's (another window's frame): no bar.
    s.call_with([&](P&, const dil::Ctx& c) {
        dil::Rectangle other;
        dil::menubar::toggle_keys(c, other);
    });
    s.frames(2);
    VERIFY(!s->fileFocus());
    VERIFY(!dil::menubar::keys_on());
    // The Alt tap delivered to this screen: its bar.
    s.key(dil::keys::Key_Alt);
    s.frames(2);
    VERIFY(s->fileFocus());
    VERIFY(dil::menubar::keys_on());
    s.key(dil::keys::Key_Alt);
    s.frames(2);
    VERIFY(!dil::menubar::keys_on());
}

// ---- 5. Swatches: the alpha first ---------------------------------------------

DIL_TEST(R31Swatches, hex_puts_the_alpha_first)
{
    S s(opts());
    s.frames(2);
    std::string got, solid;
    s.call_with([&](P& x, const dil::Ctx& c) {
        got   = x.fn_swHex(c, dil::Color::rgba(255, 0, 0, 128));
        solid = x.fn_swHex(c, dil::Color::rgba(0, 255, 0, 255));
    });
    printf("  %s %s\n", got.c_str(), solid.c_str());
    COMPARE(got, std::string("#80FF0000"));
    COMPARE(solid, std::string("#00FF00"));
}

// ---- 6. LoadingIndicator: shapes in turn, seamless ends ------------------------

DIL_TEST(R31Loading, the_outline_holds_between_morphs_and_steps_round)
{
    S s(opts());
    s.frames(2);
    s.advance(500);
    // 390 ms of morph, then the hold.
    COMPARE_NEAR(s->liMorph(), 1.0, 1e-6);
    const int first = s->liShape();
    s.advance(300);
    COMPARE(s->liShape(), (first + 1) % 7);
    VERIFY(s->liMorph() < 1.0);
}

namespace {

// Frames as a host draws its screen (tests\runtime-fast-frames\fast_dtest.cpp's
// host_for): fast while only fast animations ask, else full. Counts both.
double g_now = 100.0;
constexpr float kDt = 0.016f;

void full_frame(S& s)
{
    const dil::Rect r{ 0.0f, 0.0f, 1200.0f, 900.0f };
    dil::set_display(r);
    dil::Frame f = dil::begin_fullscreen(1.0f, r);
    (*s).build(f.ctx);
    dil::end(f);
}

void host_for(S& s, int ms, int& fast_n, int& full_n)
{
    dil::run_frame_tasks();
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    full_frame(s);
    dil::FrameWants w   = dil::take_frame_wants();
    double          at  = w.at;
    bool            fst = w.next && w.fast_only;
    const double    end = g_now + ms / 1000.0;
    while (g_now < end)
    {
        g_now += kDt;
        dil::set_frame_time(kDt, g_now);
        if (fst && g_now < at && dil::fast_frame(kDt))
        {
            ++fast_n;
            w   = dil::take_frame_wants();
            fst = w.next && w.fast_only;
            if (w.at < at)
                at = w.at;
            continue;
        }
        dil::run_frame_tasks();
        full_frame(s);
        ++full_n;
        w   = dil::take_frame_wants();
        at  = w.at;
        fst = w.next && w.fast_only;
    }
}

} // namespace

// The 260 ms each shape holds turn in fast frames: before, `t` rebuilt the
// screen every frame (0 fast frames).
DIL_TEST(R31Loading, a_held_shape_turns_in_fast_frames)
{
    S s(opts());
    s.frames(4);
    int fast_n = 0, full_n = 0;
    host_for(s, 650 * 4, fast_n, full_n);
    printf("  %d fast, %d full frames in 2.6 s\n", fast_n, full_n);
    VERIFY(fast_n > (fast_n + full_n) / 4);
}

DIL_TEST(R31Loading, a_morph_ends_where_the_next_begins)
{
    using namespace dil::expressive;
    float worst = 0.0f;
    for (int k = 0; k < 7; ++k)
    {
        const std::vector<dil::Point> a = loading_morph_points(k, 1.0f, 48.0f, 48.0f, 38.0f / 48.0f);
        const std::vector<dil::Point> b = loading_morph_points(k + 1, 0.0f, 48.0f, 48.0f, 38.0f / 48.0f);
        COMPARE(a.size(), b.size());
        for (size_t i = 0; i < a.size() && i < b.size(); ++i)
            worst = fmaxf(worst, fmaxf(fabsf(a[i].x - b[i].x), fabsf(a[i].y - b[i].y)));
    }
    printf("  worst seam %.5f dp (6 -> 0 included)\n", worst);
    VERIFY(worst < 0.01f);
}
