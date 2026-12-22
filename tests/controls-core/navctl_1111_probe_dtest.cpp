// ComboBox and Menu as recorded (navctl-1111-probe.dil). Each
// expectation is what is expected in the comparison of 2026-11-11f.
//
//   .\tests\controls-core\navctl-1111-dtest.ps1
#include "navctl-1111-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    return o;
}

template <class T, class F>
void run(Screen<T>& s, F fn)
{
    s.call_with([&](T& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(4);
}

template <class T>
void key(Screen<T>& s, int code, const char* text = nullptr)
{
    s.key(code, 0, text);
    s.frames(4);
}

} // namespace

DIL_TEST(Nav1111, space_on_the_open_list_takes_the_highlighted_row)
{
    using P = ui::Nav1111Combo;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusCb);
    key(s, dil::keys::Key_Space);
    DIL_EXPECT_COMPARE(s->cbOpen(), true);
    key(s, dil::keys::Key_Down);
    DIL_EXPECT_COMPARE(s->cbLit(), 1);
    key(s, dil::keys::Key_Space);
    DIL_EXPECT_COMPARE(s->cbOpen(), false);
    DIL_EXPECT_COMPARE(s->cbIndex(), 1);                    // 0: Space only closed the list
    DIL_EXPECT_COMPARE(s->log(), std::string("a1 "));
}

DIL_TEST(Nav1111, a_key_that_lands_on_the_current_row_is_no_pick)
{
    using P = ui::Nav1111Combo;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusCb);
    key(s, dil::keys::Key_Home);
    DIL_EXPECT_COMPARE(s->log(), std::string(""));          // "a0 ": the row it was on, said again
    key(s, dil::keys::Key_End);
    DIL_EXPECT_COMPARE(s->log(), std::string("a2 "));
    key(s, dil::keys::Key_End);
    DIL_EXPECT_COMPARE(s->log(), std::string("a2 "));
    // The only row starting with c is the one it is on.
    key(s, 'C', "c");
    DIL_EXPECT_COMPARE(s->cbIndex(), 2);
    DIL_EXPECT_COMPARE(s->log(), std::string("a2 "));
    key(s, 'B', "b");
    DIL_EXPECT_COMPARE(s->log(), std::string("a2 a1 "));
}

DIL_TEST(Nav1111, open_on_an_open_list_leaves_the_highlight)
{
    using P = ui::Nav1111Combo;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusCb);
    run(s, &P::fn_openCb);
    key(s, dil::keys::Key_Down);
    key(s, dil::keys::Key_Down);
    DIL_EXPECT_COMPARE(s->cbLit(), 2);
    run(s, &P::fn_openCb);
    DIL_EXPECT_COMPARE(s->cbOpen(), true);
    DIL_EXPECT_COMPARE(s->cbLit(), 2);                      // 0: back on the current row
}

DIL_TEST(Nav1111, an_editable_box_reached_by_tab_takes_the_typing)
{
    using P = ui::Nav1111Combo;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusCb);
    key(s, dil::keys::Key_Tab);
    key(s, 'X', "x");
    DIL_EXPECT_COMPARE(s->edText(), std::string("Applex")); // "Apple": the box had the focus, not its field
    key(s, dil::keys::Key_Return);
    DIL_EXPECT_COMPARE(s->log(), std::string("acc "));
    DIL_EXPECT_COMPARE(s->edIndex(), -1);
}

DIL_TEST(Nav1111, a_row_taken_from_an_editable_boxs_list_is_shown)
{
    using P = ui::Nav1111Combo;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusCb);
    key(s, dil::keys::Key_Tab);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_typeEd(c, "zzz"); });
    s.frames(4);
    run(s, &P::fn_openEd);
    DIL_EXPECT_COMPARE(s->edOpen(), true);
    key(s, dil::keys::Key_Return);
    DIL_EXPECT_COMPARE(s->edOpen(), false);
    DIL_EXPECT_COMPARE(s->edIndex(), 0);
    DIL_EXPECT_COMPARE(s->edText(), std::string("Apple"));  // "zzz": the row was current already
}

DIL_TEST(Nav1111, open_on_an_open_menu_leaves_its_row)
{
    using P = ui::Nav1111Menu;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openM);
    DIL_EXPECT_COMPARE(s->up(), true);
    key(s, dil::keys::Key_Down);
    key(s, dil::keys::Key_Down);
    DIL_EXPECT_COMPARE(s->cur(), 1);
    run(s, &P::fn_openM);
    DIL_EXPECT_COMPARE(s->up(), true);
    DIL_EXPECT_COMPARE(s->cur(), 1);                        // -1: no row
}

DIL_TEST(Nav1111, checking_a_tab_moves_its_bar)
{
    using P = ui::Nav1112Tabs;
    Screen<P> s(opts());
    s.frames(4);
    DIL_EXPECT_COMPARE(s->at(), 0);
    DIL_EXPECT_COMPARE(s->c0(), true);

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_check(c, 2); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->at(), 2);          // 0: only the tab was checked
    DIL_EXPECT_COMPARE(s->c2(), true);
    DIL_EXPECT_COMPARE(s->c0(), false);

    // The bar moving on unchecks it again, and checking the tab the bar is
    // already on changes nothing.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_go(c, 1); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->at(), 1);
    DIL_EXPECT_COMPARE(s->c1(), true);
    DIL_EXPECT_COMPARE(s->c2(), false);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_check(c, 1); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->at(), 1);
    DIL_EXPECT_COMPARE(s->c1(), true);
}
