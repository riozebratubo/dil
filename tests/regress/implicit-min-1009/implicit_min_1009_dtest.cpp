// Implicit-min probe (2026-10-09): a read of a text box's height is the box
// layout gave it, never its text and paddings short of minHeight. See
// implicit-min-1009.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir implicit-min-1009 -Dil implicit-min-1009.dil -Cpp implicit_min_1009_dtest.cpp
#include "implicit-min-1009.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ImplicitMin1009;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

void same(const char* what, float read, float laid)
{
    EXPECT2(fabsf(read - laid) <= 0.5f,
            std::string(what) + ": read " + num(read) + ", laid out " + num(laid));
}

} // namespace

DIL_TEST(ImplicitMin, reads_match_layout)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tf  = s.find("#tf").rect();
    const dil::Rect sb  = s.find("#sb").rect();
    const dil::Rect cb  = s.find("#cb").rect();
    const dil::Rect col = s.find("#tfCol").rect();

    EXPECT2(tf.h >= ui::Theme::textFieldMinHeight() - 0.5f,
            "a TextField is " + num(tf.h) + " tall; textFieldMinHeight is " + num(ui::Theme::textFieldMinHeight()));

    same("tf.height", (float)s->tfRead(), tf.h);
    same("tf.height + 10", (float)s->tfPlus(), tf.h + 10.0f);
    same("sb.height", (float)s->sbRead(), sb.h);
    same("cb.height", (float)s->cbRead(), cb.h);
    same("tfCol.height", (float)s->colRead(), col.h);

    same("Rectangle bound to tf.height", s.find("#rTf").rect().h, tf.h);
    same("Rectangle bound to tf.height + 10", s.find("#rTfPlus").rect().h, tf.h + 10.0f);
    same("Rectangle bound to sb.height", s.find("#rSb").rect().h, sb.h);
    same("Rectangle bound to cb.height", s.find("#rCb").rect().h, cb.h);
    same("Rectangle bound to tfCol.height", s.find("#rCol").rect().h, col.h);
}
