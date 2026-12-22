// Controls review 24 (2026-11-21, second pass): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1121b -Dil controls-1121b-probe.dil -Cpp controls_1121b_dtest.cpp -Style materialyou
#include "controls-1121b-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_expressive.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;
using P = ui::Controls1121bProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// The probe's wavy bar animates for good (by design), so settle() never
// ends: the tests run a fixed 60 frames (1 s) where they wait.

// ---- 1. checkAll on an exclusive group --------------------------------------

DIL_TEST(R24Group, check_all_keeps_an_exclusive_group_to_one)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(s->exOn(), 1);
    s.call(&P::fn_exCheckAll);
    s.frames(2);
    COMPARE(s->exOn(), 1);
    COMPARE(s->exState(), 1);
    // Unchecking all still works there.
    s.call(&P::fn_exUncheckAll);
    s.frames(2);
    COMPARE(s->exOn(), 0);
    COMPARE(s->exState(), 0);
}

DIL_TEST(R24Group, check_all_still_checks_a_group_that_is_not_exclusive)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(s->incOn(), 0);
    s.call(&P::fn_incCheckAll);
    s.frames(2);
    COMPARE(s->incOn(), 2);
}

// ---- 2. members that joined first ------------------------------------------

DIL_TEST(R24Group, checked_before_the_group_was_built_leaves_the_last_on)
{
    Screen<P> s(opts());
    s.frames(2);
    VERIFY(!s->late1On());
    VERIFY(s->late2On());
    COMPARE(s->lateState(), 1);
}

DIL_TEST(R24Group, a_group_turned_exclusive_keeps_one)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE(s->turnOn(), 2);
    s.call(&P::fn_makeExclusive);
    s.frames(2);
    COMPARE(s->turnOn(), 1);
    VERIFY(s->tu2On());
}

// ---- 3. the switch springs past both ends -------------------------------------

DIL_TEST(R24Switch, the_spring_overshoots_turning_off_as_well_as_on)
{
    Screen<P> s(opts());
    s.frames(60);
    const double inset = s->swArt().endInset();
    const double far   = s->swArt().trackW() - inset;
    VERIFY(fabs(s->swArt().cx() - far) < 0.01);
    double lo = 1e9, hi = -1e9;
    s.call(&P::fn_swToggle);   // off
    for (int i = 0; i < 30; ++i)
    {
        s.frames(1);
        lo = fmin(lo, s->swArt().cx());
    }
    printf("  off: lowest cx %.3f, rest %.3f\n", lo, inset);
    VERIFY(lo < inset - 0.3);
    VERIFY(lo > inset - 0.1 * (far - inset) - 0.01);   // within the clamp
    VERIFY(fabs(s->swArt().cx() - inset) < 0.01);       // and it settles
    s.call(&P::fn_swToggle);   // on
    for (int i = 0; i < 30; ++i)
    {
        s.frames(1);
        hi = fmax(hi, s->swArt().cx());
    }
    printf("  on: highest cx %.3f, rest %.3f\n", hi, far);
    VERIFY(hi > far + 0.3);
}

// ---- 7. the Switch hands its mirroring to the art ---------------------------

DIL_TEST(R24Switch, mirrored_reaches_the_art)
{
    Screen<P> s(opts());
    s.frames(2);
    VERIFY(s->swMirror().indicatorArt().mirrored());
    VERIFY(!s->swPlain().indicatorArt().mirrored());
}

// ---- 4. a wavy bar at a low value shows its stub -------------------------------

DIL_TEST(R24Progress, wavy_low_value_draws_the_flat_stub)
{
    Screen<P> s(opts());
    s.frames(2);
    // 1 % of 300 = 3 dp: under the 4 dp bar, too short to wave.
    VERIFY(s->wavyArt().flatFill().visible);
    // 50 %: the wave, not the flat bar.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setPv(c, 0.5); });
    s.frames(2);
    VERIFY(!s->wavyArt().flatFill().visible);
    // 0: nothing.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setPv(c, 0.0); });
    s.frames(2);
    VERIFY(!s->wavyArt().flatFill().visible);
}

// ---- 5. slider ends while held ------------------------------------------------

DIL_TEST(R24Slider, no_sliver_at_either_end_while_held)
{
    Screen<P> s(opts());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setHeld(c, true); });
    s.frames(60);
    VERIFY(!s->sg().activeBar().visible);       // value 0, held
    VERIFY(!s->rg().beforeBar().visible);       // first at 0, held
    VERIFY(!s->rg().afterBar().visible);        // second at 1, held
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setSp(c, 1.0); });
    s.frames(60);
    VERIFY(!s->sg().restBar().visible);         // value 1, held
    VERIFY(s->sg().activeBar().visible);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setSp(c, 0.5); p.fn_setRange(c, 0.25, 0.75); });
    s.frames(60);
    VERIFY(s->sg().activeBar().visible);
    VERIFY(s->sg().restBar().visible);
    VERIFY(s->rg().beforeBar().visible);
    VERIFY(s->rg().afterBar().visible);
}

// ---- 6. the check box fades out ------------------------------------------------

DIL_TEST(R24CheckBox, unchecking_fades_the_fill_out)
{
    Screen<P> s(opts());
    s.frames(60);
    VERIFY(s->cbArt().fillBox().visible);
    s.call(&P::fn_cbToggle);   // off: call() runs a few frames
    VERIFY(s->cbArt().fillBox().visible);   // still fading
    s.frames(60);
    VERIFY(!s->cbArt().fillBox().visible);
    s.call(&P::fn_cbToggle);   // on again
    s.frames(60);
    VERIFY(s->cbArt().fillBox().visible);
}

// ---- 9. loading_points from the table agrees with the trigonometry ---------------

DIL_TEST(R24Loading, table_points_match_the_direct_formula)
{
    using namespace dil::expressive;
    float worst = 0.0f;
    for (int k = 0; k <= 70; ++k)
    {
        const float t = 0.1f * (float)k;
        const std::vector<dil::Point> got = loading_points(t, 48.0f, 48.0f, 38.0f / 48.0f);
        // The formula as it was before the table.
        const int   from = (int)floorf(t);
        const float p    = t - (float)from;
        float       m    = p / 0.6f;
        if (m > 1.0f)
            m = 1.0f;
        const float e    = 1.0f - expf(-6.0f * m) * cosf(9.0f * m);
        const float turn = (float)from * (2.0f * kPi / 7.0f) * 1.4f + e * 0.9f + p * 0.35f;
        const float R    = 0.5f * 48.0f * (38.0f / 48.0f);
        const float* ta  = loading_shape_table(from);
        const float* tb  = loading_shape_table(from + 1);
        COMPARE((int)got.size(), kLoadingPoints + 1);
        for (int i = 0; i <= kLoadingPoints; ++i)
        {
            const float th = 2.0f * kPi * (float)i / (float)kLoadingPoints;
            const float r  = R * (ta[i] + (tb[i] - ta[i]) * e);
            const float wx = 24.0f + r * cosf(th + turn), wy = 24.0f + r * sinf(th + turn);
            worst = fmaxf(worst, fmaxf(fabsf(got[(size_t)i].x - wx), fabsf(got[(size_t)i].y - wy)));
        }
    }
    printf("  worst difference %.6f dp\n", worst);
    VERIFY(worst < 0.001f);
}
