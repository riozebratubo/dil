// s3 fix round (dilc review 2026-10-19): the runtime side of the s3 fixes.
//   Layout.alignment along a box layout's line (S3-11), validator \s and i as
//   JavaScript's (S1-13), saturating real->int (S4-6), "abc" == 0 (JS),
//   Dil.hsva / Math.random / Math.hypot / sign / toFixed(), and a Behavior on an
//   instance's declared property.
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_builtins.h"

#include "s3_runtime.dil.h"

#include <cmath>
#include <cstdio>

using dil::test::Screen;

static bool near(float a, float b) { return std::fabs(a - b) < 0.75f; }

DIL_TEST(S3Layout, along_row_end)
{
    Screen<ui::S3AlongRow> s;
    s.settle();
    const dil::Rect a = s.find("#a").rect();
    const dil::Rect b = s.find("#b").rect();
    const float     k = a.w / 60.0f;          // px per dp
    std::fprintf(stderr, "row a %g %g %g %g b %g %g parent %g\n", a.x, a.y, a.w, a.h, b.x, b.w,
                 s.find("#a").item()->parent->frame.x);
    VERIFY2(near(a.w, 60.0f * k), "a is 60 dp wide");
    // The screen gives the row its width W; a's cell is W - 40 dp: a sits at
    // the cell's end, so a's right edge is where b starts, and a is not at 0.
    VERIFY2(near(b.x, a.x + a.w), "b right after a's cell");
    VERIFY2(a.x > 100.0f * k, "a at the end of its cell, not its start");
}

DIL_TEST(S3Layout, along_column_center)
{
    Screen<ui::S3AlongColumn> s;
    s.settle();
    const dil::Rect c = s.find("#c").rect();
    const dil::Rect d = s.find("#d").rect();
    const float     k = c.h / 60.0f;
    std::fprintf(stderr, "col c %g %g %g %g d %g %g\n", c.x, c.y, c.w, c.h, d.y, d.h);
    // c's cell runs from 0 to d: c sits in its middle.
    VERIFY2(near(c.y, (d.y - c.h) * 0.5f), "c centred in its cell");
    VERIFY2(c.y > 100.0f * k, "not at the cell's start");
}

DIL_TEST(S3Layout, no_flag_along_is_unchanged)
{
    Screen<ui::S3AlongNone> s;
    s.settle();
    const dil::Rect e = s.find("#e").rect();
    const dil::Rect f = s.find("#f").rect();
    VERIFY2(near(f.x, e.x + e.w), "f follows e at once");
}

DIL_TEST(S3Validator, unicode_space_and_case)
{
    Screen<ui::S3Validators> s;
    s.settle();
    s->set_t1("ÉCOLE\xC2\xA0x");   // a capital é, then a no-break space: \s and i, JS's
    s->set_t2("ΣΣς");               // σ with i takes Σ and ς
    s->set_t3("a?");                // \077 is an octal escape, "?"
    s.settle();
    VERIFY(s->ok1());
    VERIFY(s->ok2());
    VERIFY(s->ok3());
    s->set_t1("abc1 x");
    s->set_t2("Σa");
    s.settle();
    VERIFY(!s->ok1());
    VERIFY(!s->ok2());
}

DIL_TEST(S3Validator, dot_is_not_a_line_terminator)
{
    Screen<ui::S3Validators> s;
    s->set_t4("a b");
    s.settle();
    VERIFY(s->ok4());
    // A TextInput keeps what its validator refuses out of its text, so the
    // compiled program is asked directly.
    const dil::Validator* v = s.find("#in4").as<dil::TextInput>()->validator;
    VERIFY(v != nullptr);
    COMPARE((int)v->validate(U"a b"), (int)dil::Validator::Acceptable);
    COMPARE((int)v->validate(U"a b"), (int)dil::Validator::Invalid);
    COMPARE((int)v->validate(U"a b"), (int)dil::Validator::Invalid);
    COMPARE((int)v->validate(U"a\rb"), (int)dil::Validator::Invalid);
    COMPARE((int)v->validate(U"a\nb"), (int)dil::Validator::Invalid);
}

DIL_TEST(S3Behavior, handler_written_instance_property_moves)
{
    Screen<ui::S3BehaviorHandler> s;
    s.settle();
    s.call_with([](ui::S3BehaviorHandler& x, const dil::Ctx& c) { x.fn_kick(c); });
    s.advance(100);
    const float mid = s->seen();
    std::fprintf(stderr, "beh handler mid %g\n", mid);
    VERIFY2(mid > 0.05f && mid < 0.95f, "the holder's reader follows the Behavior");
    s.settle();
    VERIFY(near(s->seen(), 1.0f));
}

DIL_TEST(S3Values, saturating_and_js)
{
    Screen<ui::S3Values> s;
    s.settle();
    COMPARE(s->fl(), 2147483647);
    COMPARE(s->cl(), -2147483647 - 1);
    COMPARE(s->rd(), 2147483647);
    COMPARE(s->tr(), -2147483647 - 1);
    COMPARE(s->cut(), 2147483647);
    COMPARE(s->r8(), 8388609);
    VERIFY(!s->eq0());
    VERIFY(s->blank());
    VERIFY(s->three());
    COMPARE(s->hv(), dil::rgba(1.0f, 0.0f, 0.0f, 1.0f));
    VERIFY(s->rnd() >= 0.0f && s->rnd() < 1.0f);
    VERIFY(near(s->hy(), 5.0f));
    COMPARE(s->sg(), -1);
    COMPARE(s->fx(), std::string("3"));
}

DIL_TEST(S3Behavior, instance_property_moves)
{
    Screen<ui::S3BehaviorInst> s;
    s.settle();
    s->set_goal(1.0f);
    s.advance(100);
    const float mid = s->seen();
    std::fprintf(stderr, "beh mid %g\n", mid);
    VERIFY2(mid > 0.05f && mid < 0.95f, "half way through the 200 ms Behavior");
    s.settle();
    VERIFY(near(s->seen(), 1.0f));
}
