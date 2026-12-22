// Controls review PASS 6 (2026-10-07): an edge-to-edge window's footer ToolBar.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007 -Dil controls-1007-e2e.dil -Cpp controls_1007_e2e_dtest.cpp
#include "controls-1007-e2e.dil.h"

#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007E2e;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    return o;
}

std::string rs(const dil::Rect& r)
{
    return "(" + std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
           std::to_string(r.h) + ")";
}

} // namespace

// ApplicationWindow::setFooter makes a footer ToolBar's position Footer:
// with a 24 dp status bar and a 48 dp navigation bar, its content sits above
// the navigation bar and it pads nothing at its top.
DIL_TEST(ControlsPass6E2e, footer_tool_bar_pads_the_bottom)
{
    Screen<Probe> s(opts());
    dil::screen::set_insets(0.0f, 24.0f, 0.0f, 48.0f);
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->fbarPos(), 1);
    EXPECT2(s->fbarSafeBottom() == 48.0f && s->fbarSafeTop() == 0.0f,
            "safeBottom 48, safeTop 0; got " + std::to_string(s->fbarSafeBottom()) + ", " +
                std::to_string(s->fbarSafeTop()));
    const dil::Rect lab = s.find("#flab").rect();
    EXPECT2(lab.y + lab.h <= 800.0f - 48.0f + 0.5f,
            "the footer's label is above the navigation bar, got " + rs(lab));
}
