// Runtime item 4: a non-wrapping Tumbler opened on a row past the first shows
// that row in its middle (the wrapping one is the control).

#include "tumbler_probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;

namespace {

template <class S>
void check(S& s, const char* tumbler, const char* row, const char* label)
{
    const dil::Rect t = s.find(tumbler).rect();
    const dil::Rect r = s.find(row).rect();
    const float mid_t = t.y + t.h * 0.5f, mid_r = r.y + r.h * 0.5f;
    printf("%s: tumbler mid %.1f, row mid %.1f\n", label, (double)mid_t, (double)mid_r);
    VERIFY(fabsf(mid_t - mid_r) < 2.0f);
}

} // namespace

DIL_TEST(TumblerProbe, opens_on_current_row)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 600;
    Screen<ui::TumblerProbe> s(o);
    VERIFY(s.settle());
    printf("currentIndex a %d, b %d\n", (int)s->ia(), (int)s->ib());
    COMPARE((int)s->ia(), 2);
    COMPARE((int)s->ib(), 3);
    check(s, "#a", "text:'30'", "nowrap 3 rows");
    check(s, "#b", "text:'a3'", "nowrap 5 rows");
    check(s, "#c", "text:'w3'", "wrap 3 rows");
}
