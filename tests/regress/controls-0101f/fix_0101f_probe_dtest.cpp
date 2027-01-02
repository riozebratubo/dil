// Fix0101f: the behaviour the ninth controls audit (2027-01-01) fixed -- an
// accent written on a container or on a control is the one they draw with;
// a Pane, Frame, GroupBox, ToolBar, Page and MenuBar are solid to a press;
// a CheckDelegate and a SwipeDelegate take children; Space held says
// pressAndHold as a finger does; ComboBox.step() says nothing; a navigation
// item tapped again says activated; a DatePickerDialog opens and answers, and
// a picker built late has its days once shown.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-0101f -Dil fix-0101f-probe.dil -Cpp fix_0101f_probe_dtest.cpp
#include "fix-0101f-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;
using P = ui::Fix0101fProbe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
#define CALL(expr) s.call_with([&](P& p, const dil::Ctx& c) { p.expr; })
void tap(S& s, const char* sel, float fx = 0.5f, float fy = 0.5f)
{
    const dil::Rect r = s.find(sel).rect();
    s.tap(r.x + r.w * fx, r.y + r.h * fy);
    s.advance(500);   // never a double tap
}
} // namespace

DIL_TEST(Fix0101f, an_accent_written_above_is_the_controls)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    DIL_VERIFY(s->dotsTinted());
    DIL_VERIFY(s->tabsTinted());
    DIL_VERIFY(s->highTinted());
    DIL_VERIFY(s->ownTinted());
    DIL_VERIFY(!s->plainTinted());
    DIL_VERIFY(!s->plainHighTinted());
    // ...and follows it when it changes while running.
    CALL(fn_rebrand(c));
    s.frames(3);
    DIL_VERIFY(s->dotsTinted());
    DIL_VERIFY(s->tabsTinted());
    DIL_VERIFY(s->highTinted());
    DIL_VERIFY(s->ownTinted());
    DIL_VERIFY(!s->plainTinted());
}

DIL_TEST(Fix0101f, containers_are_solid_to_a_press)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    for (const char* id : {"#sPane", "#sFrame", "#sGroup", "#sBar", "#sPage", "#sMenuBar"})
    {
        tap(s, id, 0.9f, 0.8f);
        DIL_COMPARE(s->underClicks(), 0);
    }
    // A Label is text: what is under it still hears.
    tap(s, "#sLabel");
    DIL_COMPARE(s->underClicks(), 1);
}

DIL_TEST(Fix0101f, check_and_swipe_rows_take_children)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    tap(s, "#cdBtn");
    DIL_COMPARE(s->checkInner(), 1);
    DIL_VERIFY(!s->checkRowOn());
    tap(s, "#cdel", 0.1f);
    DIL_VERIFY(s->checkRowOn());
    tap(s, "#swBtn");
    DIL_COMPARE(s->swipeInner(), 1);
    DIL_COMPARE(s->swipeClicks(), 0);
    tap(s, "#swr", 0.1f);
    DIL_COMPARE(s->swipeClicks(), 1);
}

DIL_TEST(Fix0101f, space_held_is_a_hold)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    CALL(fn_focusHold(c));
    s.frames(2);
    s.key_down(K::Key_Space);
    s.advance(1500);
    s.key_up(K::Key_Space);
    s.frames(3);
    DIL_COMPARE(s->holds(), 1);
    DIL_COMPARE(s->holdClicks(), 0);
    // A short Space is still a click there...
    s.key(K::Key_Space);
    s.frames(3);
    DIL_COMPARE(s->holdClicks(), 1);
    DIL_COMPARE(s->holds(), 1);
    // ...and a long one where nobody listens for the hold.
    CALL(fn_focusPlain(c));
    s.frames(2);
    s.key_down(K::Key_Space);
    s.advance(1500);
    s.key_up(K::Key_Space);
    s.frames(3);
    DIL_COMPARE(s->plainClicks(), 1);
}

DIL_TEST(Fix0101f, a_combo_stepped_by_the_screen_says_nothing)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    CALL(fn_comboStep(c));
    s.frames(3);
    DIL_COMPARE(s->comboIndex(), 1);
    DIL_COMPARE(s->comboActs(), 0);
    CALL(fn_focusCombo(c));
    s.frames(2);
    s.key(K::Key_Down);
    s.frames(3);
    DIL_COMPARE(s->comboIndex(), 2);
    DIL_COMPARE(s->comboActs(), 1);
}

DIL_TEST(Fix0101f, a_navigation_item_tapped_again_says_activated)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    tap(s, "#nav", 0.5f);
    DIL_COMPARE(s->navIndex(), 1);
    DIL_COMPARE(s->navActs(), 1);
    tap(s, "#nav", 0.5f);
    DIL_COMPARE(s->navIndex(), 1);
    DIL_COMPARE(s->navActs(), 2);
    CALL(fn_navTo(c, 2));
    s.frames(3);
    DIL_COMPARE(s->navIndex(), 2);
    DIL_COMPARE(s->navActs(), 2);
}

DIL_TEST(Fix0101f, the_date_dialog_opens_with_its_days)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    CALL(fn_dateOpenIt(c));
    s.advance(600);
    DIL_VERIFY(s->dateOpen());
    // The month's grid is there at the first opening: its days can be found.
    // (What a dialog holds is not in the tree a selector walks: the picker
    // the dialog builds late is tried on its own below.)
    CALL(fn_dateAccept(c));
    s.advance(600);
    DIL_VERIFY(!s->dateOpen());
    DIL_COMPARE(s->dateAccepts(), 1);
}

// A picker told to wait (as the dialog tells its own) has no month until it is
// first shown: a shut dialog built the whole calendar with the screen.
DIL_TEST(Fix0101f, a_lazy_picker_builds_its_month_when_shown)
{
    S s(opts());
    s.set_size(900, 900);
    s.frames(3);
    DIL_VERIFY(s.find_all("text:'Wed'").empty());
    CALL(fn_lazyShow(c));
    s.frames(3);
    DIL_VERIFY(s.find_all("text:'Wed'").size() == 1u);
}
