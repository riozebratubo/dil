// flow-probe.dil driven through
// dil::test::Screen<T> instead of flow-probe.cpp's hand-rolled frame() loop.
// flow-probe.cpp only ever printed three yes/no lines for a person to read;
// this gives them a real pass/fail, so the probe stops being one of the
// "left as manual" cases T9's own notes named. flow-probe.cpp itself is
// unchanged and still builds and runs, per the intermediary-artifacts policy.
//
//   .\tests\controls-core\flow-dtest.ps1
#include "flow-probe.dil.h"
#include "theme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

} // namespace

DIL_TEST(Flow, wraps_and_stays_covered)
{
    Screen<ui::FlowProbe> s(opts());
    s.frames(5);   // the constructor's own frame is the first of the original's six

    const dil::Rect flow = s->row().frame;
    const dil::Rect b1   = s->b1().root().frame;
    const dil::Rect b3   = s->b3().root().frame;
    const dil::Rect col  = s->column().frame;

    EXPECT2(b3.y > b1.y + 1.0f, "the flow wraps its third button onto a second line");
    EXPECT2(flow.y + flow.h >= b3.y + b3.h - 0.5f, "the flow's own height covers every line it wrapped");
    EXPECT2(col.y + col.h >= flow.y + flow.h - 0.5f, "the column covers the flow");
}
