// The DIL framework review of 2026-11-03c: each check failed before its fix.
// Built and run by tests\regress\dtest-run.ps1, in
// tests\regress\probes-material-bundle.ps1's exe.
//
//   .\tests\regress\framework-1103c\framework-1103c-dtest.ps1
#include "framework-1103c.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts1103c(float w, float h, float scale)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = scale;
    return o;
}

bool near(float a, float b) { return fabsf(a - b) < 0.5f; }

} // namespace

// The first layout was of "<b>Hi</b>" as written; after a change, the width
// was the previous text's for good. Now both follow at once, in the frame the
// text changes in.
DIL_TEST(RichLag, size_follows_the_text)
{
    Screen<ui::RichLag> s(opts1103c(600.0f, 200.0f, 1.0f));
    s.frames(2);
    EXPECT2(s->refW() > 0.0f, "the reference has a width");
    EXPECT_COMPARE(s->richW(), s->refW());

    s->set_body("<b>Hello there, a much longer line</b>");
    s->set_words("Hello there, a much longer line");
    s.frame();
    EXPECT_COMPARE(s->richW(), s->refW());

    s->set_body("<b>Short</b>");
    s->set_words("Short");
    s.frame();
    EXPECT_COMPARE(s->richW(), s->refW());
}

DIL_TEST(RichLag, markdown_size_follows_the_text)
{
    Screen<ui::MdLag> s(opts1103c(600.0f, 200.0f, 1.0f));
    s.frames(2);
    EXPECT_COMPARE(s->mdW(), s->refW());

    s->set_body("**Hello there, a much longer line**");
    s->set_words("Hello there, a much longer line");
    s.frame();
    EXPECT_COMPARE(s->mdW(), s->refW());
}

DIL_TEST(RichLag, nbsp_does_not_break)
{
    Screen<ui::RichNbsp> s(opts1103c(600.0f, 200.0f, 1.0f));
    s.frames(3);
    EXPECT_COMPARE(s->lines(), 1);
}

// At 2 px a dp, a wheel turned 30 dp into the MouseArea, 30 dp down it, said
// (60, 60) -- and the WheelHandler's said where it was on the screen.
DIL_TEST(WheelDp, wheel_position_is_in_dp_from_the_items_corner)
{
    Screen<ui::WheelDp> s(opts1103c(300.0f, 300.0f, 2.0f));
    s.frames(2);
    s.wheel(30.0f, 130.0f, 0.0f, 1.0f);
    EXPECT2(near(s->maX(), 30.0f) && near(s->maY(), 30.0f), "MouseArea");
    s.wheel(80.0f, 220.0f, 0.0f, 1.0f);
    EXPECT2(near(s->whX(), 30.0f) && near(s->whY(), 20.0f), "WheelHandler");
}

DIL_TEST(DropDp, drag_position_is_in_dp_from_the_areas_corner)
{
    Screen<ui::DropDp> s(opts1103c(300.0f, 300.0f, 2.0f));
    s.frames(2);
    s->set_dragging(true);
    s.frames(2);
    EXPECT2(near(s->enX(), 30.0f) && near(s->enY(), 40.0f), "onEntered");
    s.call(&ui::DropDp::fn_drop);
    s.frames(2);
    EXPECT2(near(s->drX(), 30.0f) && near(s->drY(), 40.0f), "onDropped");
}
