// A divider dragged, then the pane's + button clicked: the menu opens at the
// button and the divider stays (PopRoaster on Linux, 2026-12-24: the click put
// the divider back, and the menu where the button had been).
#include "split-menu-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_popup.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <string>

using dil::test::Screen;

namespace splitmenu {

using P = ui::SplitMenuProbe;
using S = Screen<P>;

static dil::test::ScreenOptions opts(float scale)
{
    static bool             tried = false;
    static dil::font::Face* face  = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 700.0f;
    o.scale  = scale;
    return o;
}

DIL_TEST_SUITE_HOOKS(SplitMenu, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

static void run(float scale, bool restore)
{
    S s(opts(scale));
    s.frames(5);
    if (restore)
        s.call(&P::fn_restore);
    s.frames(5);
    const float w0 = (float)s->leftW();
    s.mouse_drag(w0 + 0.5f, 300.0f, w0 + 120.5f, 300.0f);
    s.frames(10);
    const float w1 = (float)s->leftW();
    printf("scale %.2f restore %d: %.1f dragged to %.1f\n", scale, restore ? 1 : 0, w0, w1);
    EXPECT2(fabsf(w1 - (w0 + 120.0f)) < 3.0f, "the drag moved the divider");
    s.hover(w1 - 34.0f, 700.0f - 34.0f);
    s.frames(40);
    printf("  hovered: %.1f\n", s->leftW());
    s.tap(w1 - 34.0f, 700.0f - 34.0f);
    s.frames(30);
    const dil::Rect f = dil::popup_top_frame();
    printf("  menu up %d: %.1f, menu right edge %.1f\n", s->menuUp() ? 1 : 0, s->leftW(), (f.x + f.w) / scale);
    EXPECT2(s->menuUp(), "the menu is up");
    EXPECT2(fabsf((float)s->leftW() - w1) < 1.0f, "the divider stayed");
    EXPECT2(fabsf((f.x + f.w) / scale - (w1 - 10.0f)) < 2.0f, "the menu ends at the button's right edge");
}

DIL_TEST(SplitMenu, bound)          { run(1.0f, false); }
DIL_TEST(SplitMenu, restored)       { run(1.0f, true); }
DIL_TEST(SplitMenu, bound_125)      { run(1.25f, false); }
DIL_TEST(SplitMenu, restored_125)   { run(1.25f, true); }

// A binding with something new to say is still heard: the box resized. And a
// second drag, after a menu, is kept as the first was.
DIL_TEST(SplitMenu, resize_and_second_drag)
{
    S s(opts(1.0f));
    s.frames(5);
    for (int n = 0; n < 2; ++n)
    {
        const float w = (float)s->leftW();
        s.mouse_drag(w + 0.5f, 300.0f, w + 60.5f, 300.0f);
        s.frames(5);
        s.tap(w + 60.0f - 34.0f, 700.0f - 34.0f);
        s.frames(30);
        EXPECT2(s->menuUp(), "the menu is up");
        EXPECT2(fabsf((float)s->leftW() - (w + 60.0f)) < 3.0f, "the divider stayed");
        s.tap(900.0f, 100.0f);
        s.frames(30);
        EXPECT2(!s->menuUp(), "the menu is gone");
    }
    s.set_size(1200.0f, 700.0f);
    s.frames(10);
    printf("resized: %.1f\n", s->leftW());
    EXPECT2(fabsf((float)s->leftW() - 300.0f) < 1.0f, "a quarter of the new width");
}

// The window on a monitor of another scale: the same share, dragged.
DIL_TEST(SplitMenu, scale_change)
{
    S s(opts(1.0f));
    s.frames(5);
    s.mouse_drag(250.5f, 300.0f, 370.5f, 300.0f);
    s.frames(5);
    s.set_scale(1.5f);
    s.frames(10);
    printf("scaled: %.1f\n", s->leftW());
    EXPECT2(fabsf((float)s->leftW() - 370.0f) < 2.0f, "the divider stayed");
}

} // namespace splitmenu
