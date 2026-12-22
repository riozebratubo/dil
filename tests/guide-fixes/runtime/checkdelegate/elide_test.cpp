// Runtime item 9: the indicator of an elided CheckDelegate stays in line.

#include "elide_probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;

DIL_TEST(ElideProbe, boxes_line_up)
{
    dil::test::ScreenOptions o;
    o.width  = 360;
    o.height = 400;
    Screen<ui::ElideProbe> s(o);
    VERIFY(s.settle());
    const dil::Rect a = s.find("#shortRow CheckIndicator").rect();
    const dil::Rect b = s.find("#longRow CheckIndicator").rect();
    const dil::Rect r = s.find("#longRow").rect();
    printf("short box x %.1f..%.1f, long box x %.1f..%.1f, row right %.1f\n", (double)a.x, (double)(a.x + a.w),
           (double)b.x, (double)(b.x + b.w), (double)(r.x + r.w));
    VERIFY(fabsf(a.x - b.x) < 1.0f);
}
