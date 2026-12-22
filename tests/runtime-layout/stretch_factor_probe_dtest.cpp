// Layout.horizontalStretchFactor and verticalStretchFactor (review 2026-11-05f:
// DIL had neither). Once a child of a layout gives one above 0, the room is
// shared as a CSS flex line shares it: the filling children that give one aim
// at the factors' proportions, none below its preferred size or above its
// maximum; a child with no factor, or 0, keeps its preferred size. A
// GridLayout's column takes the largest of its children's factors.
//
// In a grid only the filling children are compared.
//
//   .\tests\runtime-layout\stretch-factor-dtest.ps1
#include "stretch-factor-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1100.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

struct Want
{
    const char* id;
    bool        vertical;
    float       size;
};

const Want kWant[] = {
    { "#la0h_0", false, 131.67f },
    { "#la0h_1", false, 263.33f },
    { "#la1h_0", false, 331.67f },
    { "#la1h_1", false, 663.33f },
    { "#lb0h_0", false, 197.5f },
    { "#lb0h_1", false, 197.5f },
    { "#lb1h_0", false, 497.5f },
    { "#lb1h_1", false, 497.5f },
    { "#lc0h_0", false, 98.75f },
    { "#lc0h_1", false, 296.25f },
    { "#lc1h_0", false, 248.75f },
    { "#lc1h_1", false, 746.25f },
    { "#ld0h_0", false, 340.0f },
    { "#ld0h_1", false, 10.0f },
    { "#ld0h_2", false, 40.0f },
    { "#ld1h_0", false, 940.0f },
    { "#ld1h_1", false, 10.0f },
    { "#ld1h_2", false, 40.0f },
    { "#le0h_0", false, 60.0f },
    { "#le0h_1", false, 335.0f },
    { "#le1h_0", false, 60.0f },
    { "#le1h_1", false, 935.0f },
    { "#lf0h_0", false, 63.0f },
    { "#lf0h_1", false, 292.0f },
    { "#lf0h_2", false, 25.0f },
    { "#lf1h_0", false, 183.0f },
    { "#lf1h_1", false, 772.0f },
    { "#lf1h_2", false, 25.0f },
    { "#lg0h_0", false, 190.0f },
    { "#lg0h_1", false, 190.0f },
    { "#lg0h_2", false, 10.0f },
    { "#lg1h_0", false, 490.0f },
    { "#lg1h_1", false, 490.0f },
    { "#lg1h_2", false, 10.0f },
    { "#lh0h_0", false, 329.17f },
    { "#lh0h_1", false, 65.83f },
    { "#lh1h_0", false, 829.17f },
    { "#lh1h_1", false, 165.83f },
    { "#la0v_0", true, 131.67f },
    { "#la0v_1", true, 263.33f },
    { "#la1v_0", true, 331.67f },
    { "#la1v_1", true, 663.33f },
    { "#lb0v_0", true, 197.5f },
    { "#lb0v_1", true, 197.5f },
    { "#lb1v_0", true, 497.5f },
    { "#lb1v_1", true, 497.5f },
    { "#lc0v_0", true, 98.75f },
    { "#lc0v_1", true, 296.25f },
    { "#lc1v_0", true, 248.75f },
    { "#lc1v_1", true, 746.25f },
    { "#ld0v_0", true, 340.0f },
    { "#ld0v_1", true, 10.0f },
    { "#ld0v_2", true, 40.0f },
    { "#ld1v_0", true, 940.0f },
    { "#ld1v_1", true, 10.0f },
    { "#ld1v_2", true, 40.0f },
    { "#le0v_0", true, 60.0f },
    { "#le0v_1", true, 335.0f },
    { "#le1v_0", true, 60.0f },
    { "#le1v_1", true, 935.0f },
    { "#lf0v_0", true, 63.0f },
    { "#lf0v_1", true, 292.0f },
    { "#lf0v_2", true, 25.0f },
    { "#lf1v_0", true, 183.0f },
    { "#lf1v_1", true, 772.0f },
    { "#lf1v_2", true, 25.0f },
    { "#lg0v_0", true, 190.0f },
    { "#lg0v_1", true, 190.0f },
    { "#lg0v_2", true, 10.0f },
    { "#lg1v_0", true, 490.0f },
    { "#lg1v_1", true, 490.0f },
    { "#lg1v_2", true, 10.0f },
    { "#lh0v_0", true, 329.17f },
    { "#lh0v_1", true, 65.83f },
    { "#lh1v_0", true, 829.17f },
    { "#lh1v_1", true, 165.83f },
    { "#gc0_0", false, 216.0f },
    { "#gc0_1", false, 144.0f },
    { "#gc0_3", false, 216.0f },
    { "#gc1_0", false, 576.0f },
    { "#gc1_1", false, 384.0f },
    { "#gc1_3", false, 576.0f },
    { "#gr0_0", true, 83.33f },
    { "#gr0_1", true, 166.67f },
    { "#gr1_0", true, 250.0f },
    { "#gr1_1", true, 500.0f },
};

} // namespace

DIL_TEST(StretchFactor, shares_room_by_the_factors)
{
    Screen<ui::StretchFactorProbe> s(opts());
    s.frames(3);
    int bad = 0;
    for (const Want& w : kWant)
    {
        const dil::Rect r   = s.find(w.id).rect();
        const float     got = w.vertical ? r.h : r.w;
        if (fabsf(got - w.size) > 0.5f)
        {
            printf("  %s: got %.2f, want %.2f\n", w.id, got, w.size);
            ++bad;
        }
    }
    COMPARE(bad, 0);
}
