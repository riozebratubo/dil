// The controls-review fixes of 2026-10-02, each held in place by a check that
// failed before its fix: Tumbler read-back and centring, RangeSlider's stuck
// pair, Slider's the reference snapMode and live, SpinBox's typed clamp and its shown
// number, Button's autoRepeat flag leak, SwipeDelegate's one-sided gating, and
// MessageDialog.accept().
//
//   .\tests\regress\controls-1002\controls-fixes-dtest.ps1
#include "controls-fixes-test.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp: the drives below speak frame coordinates
    return o;
}

void near(float got, float want, const std::string& what, float tol = 0.5f)
{
    EXPECT2(fabsf(got - want) <= tol,
            what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

float cx(const dil::Rect& r) { return r.x + r.w * 0.5f; }
float cy(const dil::Rect& r) { return r.y + r.h * 0.5f; }

// The first TextInput under `it`, for reading what a SpinBox shows.
dil::TextInput* text_input_in(dil::Item* it)
{
    if (dil::TextInput* t = dynamic_cast<dil::TextInput*>(it))
        return t;
    if (const std::vector<dil::Item*>* k = it->child_list())
        for (dil::Item* c : *k)
            if (dil::TextInput* t = text_input_in(c))
                return t;
    return nullptr;
}

} // namespace

// A spin reports its row, and the current row rests in the middle. Before the
// fix nothing carried the view's settling back into `currentIndex`, and the
// highlight range was 0.5 px (a PathView fraction read as ListView pixels), so
// the current row rested at the top.
DIL_TEST(ControlsFixes, tumbler_reports_and_centres)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    EXPECT_COMPARE(s->tumblerIndex(), 2);
    // The view's first poll reports the starting row, so the watcher has
    // already fired once; what matters is that a spin moves it (below).
    EXPECT_COMPARE(s->tumblerPicked(), 2);

    // The current row's text sits in the middle of the tumbler's window.
    const dil::Rect window = s.find("#tum").rect();
    near(cy(s.find("text:'two'").rect()), cy(window), "the current row rests in the middle", 2.0f);

    // One flick up: SnapOneItem moves one row on, and the control says so.
    s.swipe_at(cx(window), cy(window), 0.0f, -40.0f);
    EXPECT2(s.settle(), "the spin settles");
    EXPECT_COMPARE(s->tumblerIndex(), 3);
    EXPECT_COMPARE(s->tumblerPicked(), 3);
    near(cy(s.find("text:'three'").rect()), cy(window), "the picked row rests in the middle", 2.0f);
}

// Two handles parked together at `from` can be pulled apart again. Before the
// fix the tie always went to the first handle, which can never pass the
// second: the pair was stuck for good.
DIL_TEST(ControlsFixes, range_slider_parked_pair_comes_apart)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#band").rect();
    s.press(1, cx(r), cy(r));                    // midway: beyond both, the second's
    s.move(1, r.x + r.w * 0.8f, cy(r));
    s.release(1, r.x + r.w * 0.8f, cy(r));
    EXPECT2(s.settle(), "the drag settles");

    near((float)s->bandLo(), 0.0f, "the first handle stayed at from");
    EXPECT2(s->bandHi() > 50.0, "the second handle came away (got " +
                                std::to_string(s->bandHi()) + ")");
}

// the snapMode: NoSnap never snaps -- not even as the finger lets go.
// Before the fix every release settled on a step.
DIL_TEST(ControlsFixes, slider_no_snap_keeps_the_release_value)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#slNo").rect();
    // the touch slider (pass 15): the press moves nothing; the finger has
    // to go past the drag threshold (8 dp) along the slider first.
    const float     at = r.x + r.w * 0.47f;
    s.press(1, at - 14.0f, cy(r));
    s.move(1, at - 7.0f, cy(r));
    s.move(1, at, cy(r));
    const double held = s->noSnapValue();
    EXPECT2(fabs(held - 10.0 * floor(held / 10.0 + 0.5)) > 0.5,
            "the drag landed off a step (got " + std::to_string(held) + ")");
    s.release(1, at, cy(r));
    EXPECT2(s.settle(), "the release settles");
    near((float)s->noSnapValue(), (float)held, "NoSnap left the value where the finger did", 0.01f);
}

// ...and SnapOnRelease moves freely, then settles on a step.
DIL_TEST(ControlsFixes, slider_snap_on_release_snaps_then)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#slRel").rect();
    // the touch slider (pass 15): the press moves nothing; the finger has
    // to go past the drag threshold (8 dp) along the slider first.
    const float     at = r.x + r.w * 0.47f;
    s.press(1, at - 14.0f, cy(r));
    s.move(1, at - 7.0f, cy(r));
    s.move(1, at, cy(r));
    const double held = s->relValue();
    EXPECT2(fabs(held - 10.0 * floor(held / 10.0 + 0.5)) > 0.5,
            "the drag is free of the steps (got " + std::to_string(held) + ")");
    s.release(1, at, cy(r));
    EXPECT2(s.settle(), "the release settles");
    near((float)s->relValue(), (float)(10.0 * floor(held / 10.0 + 0.5)),
         "SnapOnRelease settled on the nearest step", 0.01f);
}

// live: false: the handle follows the finger, the value waits for the release.
// Before the fix `live` was accepted and ignored.
DIL_TEST(ControlsFixes, slider_live_off_sets_value_on_release)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#slLive").rect();
    s.press(1, r.x + r.w * 0.1f, cy(r));
    s.move(1, r.x + r.w * 0.6f, cy(r));
    near((float)s->liveValue(), 0.0f, "the value waits while the finger is down", 0.01f);
    EXPECT2(s->livePos() > 0.4, "the handle follows the finger anyway (got " +
                                std::to_string(s->livePos()) + ")");
    s.release(1, r.x + r.w * 0.6f, cy(r));
    EXPECT2(s.settle(), "the release settles");
    EXPECT2(s->liveValue() > 40.0, "letting go set the value (got " +
                                   std::to_string(s->liveValue()) + ")");
}

// A typed number out of range is clamped into it, junk goes back to what was
// there, and the shown number keeps following step() after a typed edit --
// before the fix the first take() broke the text binding and the - and +
// buttons stopped updating the display.
DIL_TEST(ControlsFixes, spin_box_clamps_and_keeps_showing)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsFixesTest::fn_typeBig);
    EXPECT_COMPARE(s->spinValue(), 200);   // 999, clamped to `to`

    s.call(&ui::ControlsFixesTest::fn_typeJunk);
    EXPECT_COMPARE(s->spinValue(), 200);   // not a number: left as it was

    s.call(&ui::ControlsFixesTest::fn_bumpDown);
    EXPECT_COMPARE(s->spinValue(), 199);
    dil::TextInput* shown = text_input_in(s.find("#sp").item());
    EXPECT2(shown != nullptr, "the SpinBox holds a TextInput");
    if (shown)
        EXPECT_COMPARE(shown->text(), std::string("199"));
}

// An autoRepeat hold whose release lands off the button must not eat the next
// tap: before the fix `repeating` was only cleared by a click or a cancel, and
// a release outside is neither.
DIL_TEST(ControlsFixes, auto_repeat_release_outside_eats_no_tap)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#rep").rect();
    s.press(1, cx(r), cy(r));
    s.advance(400);   // past autoRepeatDelay: the repeat has said clicked
    EXPECT2(s->clicks() >= 1, "holding repeated (got " + std::to_string(s->clicks()) + ")");
    s.move(1, cx(r), r.y + r.h + 120.0f);
    s.release(1, cx(r), r.y + r.h + 120.0f);
    EXPECT2(s.settle(), "the hold settles");

    const int before = (int)s->clicks();
    s.tap(cx(r), cy(r));
    EXPECT2(s.settle(), "the tap settles");
    EXPECT_COMPARE((int)s->clicks(), before + 1);
}

// A SwipeDelegate given only swipe.right opens that way and no other
// does. Before the fix both sides always swiped, revealing a placeholder.
DIL_TEST(ControlsFixes, swipe_delegate_only_the_written_side)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#sd").rect();
    s.swipe_at(cx(r), cy(r), -160.0f, 0.0f);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->rowPos(), -1.0f, "it opened to show swipe.right", 0.01f);

    s.tap(cx(r), cy(r));   // a tap on an open row closes it
    EXPECT2(s.settle(), "the close settles");
    near((float)s->rowPos(), 0.0f, "the tap closed it", 0.01f);

    s.swipe_at(cx(r), cy(r), 160.0f, 0.0f);
    EXPECT2(s.settle(), "the other swipe settles");
    near((float)s->rowPos(), 0.0f, "no swipe.left, no move that way", 0.01f);
}

// accept() called from a handler says accepted, once; a dismissal -- Back --
// says rejected. Before the fix a programmatic accept() closed unanswered and
// came out as rejected.
DIL_TEST(ControlsFixes, message_dialog_accept_accepts)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsFixesTest::fn_dlgOpen);
    s.frames(5);
    s.call(&ui::ControlsFixesTest::fn_dlgAccept);
    EXPECT2(s.settle(), "the dialog settles");
    EXPECT_COMPARE((int)s->dlgAccepted(), 1);
    EXPECT_COMPARE((int)s->dlgRejected(), 0);

    s.call(&ui::ControlsFixesTest::fn_dlgOpen);
    s.frames(5);
    EXPECT2(s.back(), "Back lands on the open dialog");
    EXPECT2(s.settle(), "the dismissal settles");
    EXPECT_COMPARE((int)s->dlgAccepted(), 1);
    EXPECT_COMPARE((int)s->dlgRejected(), 1);
}

// A MessageDialog's buttons say the words the app gives them, as a Dialog's do.
DIL_TEST(ControlsFixes, message_dialog_button_words)
{
    Screen<ui::ControlsFixesTest> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::ControlsFixesTest::fn_dlgWordsOpen);
    EXPECT2(s.settle(), "the dialog opens");
    EXPECT_COMPARE(s.find("#mdWords/dlg").prop("yesText"), std::string("Sim"));
    EXPECT_COMPARE(s.find("#mdWords/dlg").prop("noText"), std::string("Não"));
    EXPECT_COMPARE(s.find("#mdWords/dlg").prop("cancelText"), std::string("Cancel"));
}
