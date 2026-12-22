// Measures what a wrapping Flow of buttons reports to the ScrollView above it:
//
//   tests\controls-core\screen-test.ps1 -Name flow-probe
//
// The gallery's last row is such a Flow, and the page would not scroll far
// enough to show its second line.
#include "flow-probe.dil.h"
#include "theme.dil.h"

#include <stdio.h>

namespace {

const float kDt   = 0.016f;
double      g_now = 0.0;
const dil::Rect kRegion{ 0.0f, 0.0f, 400.0f, 500.0f };

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::FlowProbe s;
    for (int i = 0; i < 6; ++i)
        frame(s);

    const dil::Rect flow = s.row().frame;
    const dil::Rect b1   = s.b1().root().frame;
    const dil::Rect b3   = s.b3().root().frame;
    const dil::Rect col  = s.column().frame;

    printf("flow   y %.0f h %.0f\n", flow.y, flow.h);
    printf("b1     y %.0f h %.0f\n", b1.y, b1.h);
    printf("b3     y %.0f h %.0f\n", b3.y, b3.h);
    printf("column y %.0f h %.0f\n", col.y, col.h);
    printf("wrapped: %s\n", b3.y > b1.y + 1.0f ? "yes" : "no");
    printf("flow covers its lines: %s\n",
           flow.y + flow.h >= b3.y + b3.h - 0.5f ? "yes" : "NO");
    printf("column covers the flow: %s\n",
           col.y + col.h >= flow.y + flow.h - 0.5f ? "yes" : "NO");
    return 0;
}
