// Dil.callLater() queued by a component two levels below the root runs, at the
// end of the frame that queued it -- on creation, and from a call later on.
//
//   .\tests\regress\calllater-1012\calllater-dtest.ps1
#include "later_probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

DIL_TEST(CallLater, runs_two_levels_down)
{
    Screen<ui::LaterProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->runs() == 1, "the function queued on creation ran once (" + std::to_string(s->runs()) + ")");

    s.call(&ui::LaterProbe::fn_ask);
    s.frames(3);
    EXPECT2(s->runs() == 2, "and the one queued later (" + std::to_string(s->runs()) + ")");
}
