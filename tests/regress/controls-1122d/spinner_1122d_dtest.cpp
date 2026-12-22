// Controls review 30 (2026-11-22) #1, Material You only:
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122d -Dil spinner-1122d-probe.dil -Cpp spinner_1122d_dtest.cpp -Style materialyou
#include "spinner-1122d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;
using P = ui::Spinner1122dProbe;
using S = Screen<P>;

namespace {

double sweep_at(S& s, double g)
{
    s.call_with([&](P& x, const dil::Ctx& c) { x.fn_setGrow(c, g); });
    s.frames(1);
    return s->sweep();
}

} // namespace

// 10 degrees at the ends of the cycle and 290 in its middle, as before; at
// both ends of the sweep it comes to rest (little change over 1 % of the
// cycle), and it is fastest between them. Before, it changed by ~11 degrees
// in the 1 % before full length and by ~0 at the sliver.
DIL_TEST(R30Spinner, the_sweep_rests_at_both_ends)
{
    S s;
    s.frames(1);
    COMPARE_NEAR(sweep_at(s, 0.0), 10.0, 0.01);
    COMPARE_NEAR(sweep_at(s, 0.5), 290.0, 0.01);
    COMPARE_NEAR(sweep_at(s, 1.0), 10.0, 0.01);
    const double near_full   = sweep_at(s, 0.5) - sweep_at(s, 0.49);
    const double near_sliver = sweep_at(s, 0.01) - sweep_at(s, 0.0);
    const double middle      = sweep_at(s, 0.26) - sweep_at(s, 0.25);
    printf("  change over 1%%: at full %.3f, at sliver %.3f, between %.3f\n", near_full, near_sliver, middle);
    VERIFY(near_full < 0.5);
    VERIFY(near_sliver < 0.5);
    VERIFY(middle > 10.0);
    // ...and the way back down mirrors the way up.
    COMPARE_NEAR(sweep_at(s, 0.75), sweep_at(s, 0.25), 0.01);
}
