// Controls review PASS 4 (2026-10-06): each check states the expected behaviour, so a
// FAIL is a finding confirmed. See controls-1006-probe.dil for what each part
// of the screen holds.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1006 -Dil controls-1006-probe.dil -Cpp controls_1006_dtest.cpp
#include "controls-1006-probe.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1006;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

float cx(const dil::Rect& r) { return r.x + r.w * 0.5f; }
float cy(const dil::Rect& r) { return r.y + r.h * 0.5f; }

} // namespace

// AbstractButton::nextCheckState: a checked button in an exclusive
// ButtonGroup is not unchecked by its own tap -- the group keeps one on.
DIL_TEST(ControlsPass4, exclusive_group_keeps_its_checked_checkbox)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->aOn() && !s->bOn(), "A starts checked");

    s.tap("#cbA");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->aOn(), "A is still checked: the exclusive group keeps one on");
}

DIL_TEST(ControlsPass4, auto_exclusive_button_stays_checked)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->tAOn(), "one starts checked");

    s.tap("#tbA");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->tAOn(), "one is still checked: autoExclusive keeps one on");
}

// A checkable MenuItem in a trailing-check style (material: CheckDelegate
// row). Tapped once, then unchecked by the app; the next tap must check it.
DIL_TEST(ControlsPass4, menu_check_follows_programmatic_uncheck)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&Probe::fn_chkOpen);
    EXPECT2(s.settle(), "the menu opens");
    s.tap("#chkItem");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->chkOn(), "the first tap checked it");

    s.call(&Probe::fn_chkReset);
    EXPECT2(s.settle(), "the reset settles");
    EXPECT2(!s->chkOn(), "the app unchecked it");

    s.call(&Probe::fn_chkOpen);
    EXPECT2(s.settle(), "the menu opens again");
    s.tap("#chkItem");
    EXPECT2(s.settle(), "the second tap settles");
    EXPECT2(s->chkOn(), "the second tap checked it again");
}

// Picking an item closes the item's own menu, whatever its closePolicy, and
// nothing else (expected: the MenuItem's menu dismisses itself).
DIL_TEST(ControlsPass4, menu_item_closes_its_own_menu)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&Probe::fn_polOpen);
    EXPECT2(s.settle(), "both open");
    EXPECT2(s->underUp() && s->polUp(), "the dialog and the menu are up");

    s.tap("#polItem");
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->polPicked(), 1);
    EXPECT2(!s->polUp(), "the menu closed");
    EXPECT2(s->underUp(), "the dialog under it stayed up");
}

// A revealed swipe.right is pressable, as SwipeDelegate's is.
DIL_TEST(ControlsPass4, swipe_side_takes_its_taps)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#sd").rect();
    s.swipe_at(cx(r), cy(r), -200.0f, 0.0f);
    EXPECT2(s.settle(), "the swipe settles");
    EXPECT2(fabsf((float)s->rowPos() + 1.0f) < 0.01f, "the row opened");

    s.tap("#delBtn");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT_COMPARE((int)s->delHits(), 1);
}

// Escape on a Dialog is reject().
DIL_TEST(ControlsPass4, dialog_escape_rejects)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&Probe::fn_escOpen);
    EXPECT2(s.settle(), "the dialog opens");
    EXPECT2(s->escUp(), "it is up");

    s.key(dil::keys::Key_Escape);
    EXPECT2(s.settle(), "the key settles");
    EXPECT2(!s->escUp(), "Escape closed it");
    EXPECT_COMPARE((int)s->escClosed(), 1);
    EXPECT_COMPARE((int)s->escRejected(), 1);
}

// ComboBox: Space on a focused box opens the list.
DIL_TEST(ControlsPass4, combo_space_opens)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&Probe::fn_cbFocus);
    EXPECT2(s.settle(), "focus settles");
    s.key(dil::keys::Key_Space, 0, " ");
    EXPECT2(s.settle(), "the key settles");
    EXPECT2(s->cbUp(), "Space opened the list");
}

// Right to left (the Control.mirrored follows the locale's direction): a
// horizontal Slider runs from the right, and the TabBar's underline sits under
// the current tab wherever the mirrored row put it.
DIL_TEST(ControlsPass4, rtl_slider_and_tab_underline)
{
    dil::i18n::set_language("ar");
    {
        Screen<Probe> s(opts());
        EXPECT2(s.settle(), "the screen settles");

        const dil::Rect sl = s.find("#sl").rect();
        s.tap(sl.x + sl.w - 4.0f, cy(sl));
        EXPECT2(s.settle(), "the tap settles");
        EXPECT2((float)s->slVal() < 0.1f,
                "a press at the right end of a mirrored slider is its start (got " +
                    std::to_string((float)s->slVal()) + ")");

        const dil::Rect ta = s.find("#tA").rect();
        dil::Item* bar = s.find("#bar").item();
        dil::Rect under{};
        if (bar)
            if (const std::vector<dil::Item*>* kids = bar->child_list())
                for (const dil::Item* k : *kids)
                    if (k && k->frame.h > 0.0f && k->frame.h <= 4.0f && k->frame.w > 0.0f)
                        under = k->frame;
        EXPECT2(under.w > 0.0f, "the underline was found");
        EXPECT2(fabsf(cx(under) - cx(ta)) < 2.0f,
                "the underline is under the first tab (tab centre " + std::to_string(cx(ta)) +
                    ", underline centre " + std::to_string(cx(under)) + ")");
    }
    dil::i18n::set_language("en");
}

// The revealed side's empty part is still the row's: a tap there closes it.
DIL_TEST(ControlsPass4, swipe_side_padding_tap_closes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sd").rect();
    s.swipe_at(cx(r), cy(r), -200.0f, 0.0f);
    EXPECT2(s.settle(), "the swipe settles");
    // A tap on the revealed side away from its Button: nothing there takes
    // it, so it is the row's, and closes it as a tap on the row does.
    s.tap(r.x + 30.0f, cy(r));
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(fabsf((float)s->rowPos()) < 0.01f, "the row closed");
    EXPECT_COMPARE((int)s->delHits(), 0);
}

// DelayButton: activated at a full hold, checked by that release,
// unchecked by the next click.
DIL_TEST(ControlsPass4, delay_button_checks_on_release_and_unchecks)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#db").rect();
    s.press(1, cx(r), cy(r));
    s.frames(30);
    EXPECT_COMPARE((int)s->dbActivated(), 1);
    s.release(1, cx(r), cy(r));
    EXPECT2(s.settle(), "the release settles");
    EXPECT2(s->dbChecked(), "the release checked it");

    s.tap(cx(r), cy(r));
    EXPECT2(s.settle(), "the click settles");
    EXPECT2(!s->dbChecked(), "the next click unchecked it");
    EXPECT2((float)s->dbProgress() < 0.01f, "and the progress went back");
}

// the Tumbler wraps when it has at least visibleItemCount values; Up from
// the first is the last.
DIL_TEST(ControlsPass4, tumbler_wraps_and_takes_keys)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->tumWrap(), "five values over three rows wrap");
    s.call(&Probe::fn_tumFocus);
    s.key(dil::keys::Key_Up);
    EXPECT2(s.settle(), "the key settles");
    EXPECT_COMPARE((int)s->tumIndex(), 4);
    s.key(dil::keys::Key_Down);
    EXPECT2(s.settle(), "the key settles");
    EXPECT_COMPARE((int)s->tumIndex(), 0);
}

// the interactive PageIndicator moves its own currentIndex.
DIL_TEST(ControlsPass4, page_indicator_moves_current)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#pind").rect();
    s.tap(r.x + r.w * (2.5f / 4.0f), cy(r));
    EXPECT2(s.settle(), "the tap settles");
    EXPECT_COMPARE((int)s->pindIndex(), 2);
}

// the Slider: a tenth of the range (0 to 10 here) a key with no stepSize, and
// a horizontal one leaves Up and Down alone.
DIL_TEST(ControlsPass4, slider_keys)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_ksFocus);
    s.key(dil::keys::Key_Right);
    EXPECT2(s.settle(), "the key settles");
    EXPECT2(fabsf((float)s->ksVal() - 6.0f) < 0.001f, "Right stepped a tenth of the range (got " + std::to_string((float)s->ksVal()) + ")");
    s.key(dil::keys::Key_Up);
    EXPECT2(s.settle(), "the key settles");
    EXPECT2(fabsf((float)s->ksVal() - 6.0f) < 0.001f, "Up did nothing on a horizontal slider");
}

DIL_TEST(ControlsPass4, range_slider_and_spin_box_keys)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_rsFocus);
    s.key(dil::keys::Key_Right);
    EXPECT2(s.settle(), "the key settles");
    EXPECT2(fabsf((float)s->rsFirst() - 0.3f) < 0.001f, "Right moved the first handle");

    s.call(&Probe::fn_spinFocus);
    s.key(dil::keys::Key_Up);
    EXPECT2(s.settle(), "the key settles");
    EXPECT_COMPARE((int)s->spinVal(), 4);
}

// AbstractButton: a long press is still a click when nobody listens for
// pressAndHold; with a handler it says pressAndHold and not clicked.
DIL_TEST(ControlsPass4, long_press_clicks_unless_heard)
{
    dil::test::ScreenOptions o = opts();
    o.height = 960.0f;
    Screen<Probe> s(o);
    EXPECT2(s.settle(), "the screen settles");
    s.long_press("#lpPlain");
    EXPECT2(s.settle(), "the hold settles");
    EXPECT_COMPARE((int)s->lpPlainClicks(), 1);

    s.long_press("#lpHeard");
    EXPECT2(s.settle(), "the hold settles");
    EXPECT_COMPARE((int)s->lpHolds(), 1);
    EXPECT_COMPARE((int)s->lpHeardClicks(), 0);
}

// Right to left: a SwipeView still opens on its currentIndex page (0), inside
// the view, whatever its row of pages does with the mirroring.
DIL_TEST(ControlsPass4, rtl_swipe_view_shows_current_page)
{
    dil::i18n::set_language("ar");
    {
        Screen<Probe> s(opts());
        EXPECT2(s.settle(), "the screen settles");
        EXPECT_COMPARE((int)s->svIndex(), 0);
        const dil::Rect box = s.find("#svBox").rect();
        const dil::Rect p0  = s.find("#pg0").rect();
        EXPECT2(fabsf(p0.x - box.x) < 1.0f,
                "page 0 is the one in the view (page x " + std::to_string(p0.x) + ", view x " +
                    std::to_string(box.x) + ")");

        // The next page is to the left: a swipe to the right reaches it.
        s.swipe_at(box.x + 60.0f, cy(box), 200.0f, 0.0f);
        EXPECT2(s.settle(), "the swipe settles");
        EXPECT_COMPARE((int)s->svIndex(), 1);
        const dil::Rect p1 = s.find("#pg1").rect();
        EXPECT2(fabsf(p1.x - box.x) < 1.0f, "page 1 is in the view (x " + std::to_string(p1.x) + ")");

        // A push slides in from the left.
        s.call(&Probe::fn_stPush);
        s.frames(3);
        const dil::Rect sb = s.find("#stBox").rect();
        const dil::Rect in = s.find("#sp1").rect();
        EXPECT2(in.x < sb.x - 1.0f, "the pushed page comes in from the left (x " + std::to_string(in.x) + ")");
        EXPECT2(s.settle(), "the push settles");
    }
    dil::i18n::set_language("en");
}
