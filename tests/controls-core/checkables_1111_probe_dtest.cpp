// The checkables as recorded (checkables-1111-probe.dil): a
// ButtonGroup's checkState written, a RadioButton outside any set, a tristate
// CheckBox in an exclusive group. Each expectation is what is expected in the
// comparison of 2026-11-11c.
//
//   .\tests\controls-core\checkables-1111-dtest.ps1
#include "checkables-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

template <class T, class F>
void run(Screen<T>& s, F fn)
{
    s.call_with([&](T& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(4);
}

} // namespace

DIL_TEST(Chk1111, a_groups_check_state_written)
{
    using P = ui::Chk1111Group;
    Screen<P> s(opts());
    s.frames(4);
    DIL_EXPECT_COMPARE(s->oneState(), 1);
    DIL_EXPECT_COMPARE(s->manyState(), 1);

    // Checked cannot be, of a group that holds one at a time: nothing changes,
    // and the property still says what the controls do.
    run(s, &P::fn_fillOne);
    DIL_EXPECT_COMPARE(s->aOn(), true);
    DIL_EXPECT_COMPARE(s->oneState(), 1);   // 2: the number written, kept

    // Unchecked turns its checked control off.
    run(s, &P::fn_clearOne);
    DIL_EXPECT_COMPARE(s->aOn(), false);    // true: an exclusive group took no write at all
    DIL_EXPECT_COMPARE(s->oneState(), 0);
    run(s, &P::fn_checkA);
    DIL_EXPECT_COMPARE(s->oneState(), 1);   // 0: left at the 0 written while a was still on

    // A group that is not exclusive: partial changes nothing, the others all.
    run(s, &P::fn_partMany);
    DIL_EXPECT_COMPARE(s->cOn(), true);
    DIL_EXPECT_COMPARE(s->dOn(), false);
    DIL_EXPECT_COMPARE(s->manyState(), 1);
    run(s, &P::fn_fillMany);
    DIL_EXPECT_COMPARE(s->dOn(), true);
    DIL_EXPECT_COMPARE(s->manyState(), 2);
    run(s, &P::fn_partMany);
    DIL_EXPECT_COMPARE(s->manyState(), 2);  // 1: the number written, over two checked controls
    run(s, &P::fn_clearMany);
    DIL_EXPECT_COMPARE(s->cOn(), false);
    DIL_EXPECT_COMPARE(s->manyState(), 0);
}

DIL_TEST(Chk1111, a_click_on_what_no_set_holds)
{
    Screen<ui::Chk1111Clicks> s(opts());
    s.frames(4);

    // Outside any set, a radio button is a checkable button.
    s.tap("#free");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->freeOn(), false);   // true: no click turned a RadioButton off
    s.tap("#free");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->freeOn(), true);

    // One of a set stays on.
    s.tap("#r1");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->r1On(), true);

    // A tristate box goes round its states in an exclusive group too...
    DIL_EXPECT_COMPARE(s->triState(), 2);
    s.tap("#tri");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->triState(), 0);     // 2: held on, as a plain box of the group is
    s.tap("#tri");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->triState(), 1);
    // ...while a plain one, once checked, stays.
    s.tap("#plain");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->plainOn(), true);
    s.tap("#plain");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->plainOn(), true);
}
