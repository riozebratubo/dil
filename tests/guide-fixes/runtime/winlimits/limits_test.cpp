// Runtime item 10: ApplicationWindow.minimumWidth & co. in dil::main_window().
// The Windows host reads them in WM_GETMINMAXINFO (dil/app/dil_app_win32.cpp).

#include "limits_probe.dil.h"

#include "dil/runtime/dil_window.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

DIL_TEST(LimitsProbe, reach_the_window)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 600;
    Screen<ui::LimitsProbe> s(o);
    VERIFY(s.settle());
    const dil::WindowState& w = dil::main_window();
    printf("min %d x %d, max %d x %d\n", w.min_width, w.min_height, w.max_width, w.max_height);
    COMPARE(w.min_width, 320);
    COMPARE(w.min_height, 240);
    COMPARE(w.max_width, 1600);
    COMPARE(w.max_height, 0);   // the 16777215: no maximum

    s->set_minW(500);
    s.frame();
    VERIFY(s.settle());
    COMPARE(dil::main_window().min_width, 500);
}
