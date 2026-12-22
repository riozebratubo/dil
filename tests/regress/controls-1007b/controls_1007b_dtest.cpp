// Controls review PASS 7 (2026-10-07): each check states the expected behaviour, so a
// FAIL is a finding confirmed. See controls-1007b-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007b -Dil controls-1007b-probe.dil -Cpp controls_1007b_dtest.cpp
#include "controls-1007b-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007b;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string rs(const dil::Rect& r)
{
    return "(" + std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
           std::to_string(r.h) + ")";
}

// Every Text under `it`, depth first.
void texts(const dil::Item* it, std::vector<const dil::Text*>& out)
{
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
        {
            if (!k || !k->visible)
                continue;
            if (const dil::Text* t = dynamic_cast<const dil::Text*>(k))
                out.push_back(t);
            texts(k, out);
        }
}

} // namespace

// the Dialog header (material) elides its title to the card
// (elide: Label.ElideRight): nothing of it is painted past the card's edge.
// DIL's title Label has neither elide nor wrap, and a Text with neither is
// laid out at its natural width (dil.cpp paint_text: wrap_w = 0), drawn from
// its left edge -- so its paint reaches frame.x + natural width.
DIL_TEST(ControlsPass7, dialog_long_title_stays_on_the_card)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_dlgOpen);
    s.frames(20);
    EXPECT2(s->dlgUp(), "the dialog is up");
    const dil::Rect card = s.find("#dlg").rect();
    EXPECT2(card.w > 0.0f, "the dialog has a frame, got " + rs(card));

    float worst = -1e9f;          // the furthest right any text's paint reaches
    float worstNatural = 0.0f, worstFrame = 0.0f;
    s.call_with([&](Probe&, const dil::Ctx& c) {
        std::vector<const dil::Text*> all;
        texts(s.find("#dlg").item(), all);
        for (const dil::Text* t : all)
        {
            dil::Text& m = const_cast<dil::Text&>(*t);
            const dil::Size nat = m.implicit_size(c);
            // Only a Text with neither wrap nor elide is painted at its
            // natural width; wrapped or elided, the paint meets its box.
            const bool  free  = t->wrap_mode == dil::font::Wrap::None && !t->wrap &&
                                t->elide == dil::font::Elide::None;
            const float right = t->frame.x + (free ? fmaxf(t->frame.w, nat.w) : t->frame.w);
            if (right > worst)
            {
                worst        = right;
                worstNatural = nat.w;
                worstFrame   = t->frame.w;
            }
        }
    });
    EXPECT2(worst <= card.x + card.w + 0.5f,
            "every text stays on the card " + rs(card) + "; one is painted to x " +
                std::to_string(worst) + " (natural " + std::to_string(worstNatural) + ", frame " +
                std::to_string(worstFrame) + ")");
}

// TabBar is a Container: removing the current tab walks currentIndex
// down, an emptied bar ends at -1, and the first tab added to an empty bar
// becomes current (0).
DIL_TEST(ControlsPass7, tab_bar_emptied_and_refilled_resets_index)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->tbeCount(), 3);
    s.call(&Probe::fn_tbeTo2);
    EXPECT2(s.settle(), "the index settles");
    EXPECT_COMPARE((int)s->tbeIdx(), 2);

    s.call(&Probe::fn_tbeEmpty);
    EXPECT2(s.settle(), "the emptied bar settles");
    EXPECT_COMPARE((int)s->tbeCount(), 0);
    EXPECT2((int)s->tbeIdx() == -1,
            "an emptied bar has no current tab (expected: -1); got " + std::to_string((int)s->tbeIdx()));

    s.call(&Probe::fn_tbeRefill);
    EXPECT2(s.settle(), "the refilled bar settles");
    EXPECT_COMPARE((int)s->tbeCount(), 3);
    EXPECT2((int)s->tbeIdx() == 0,
            "the first tab added to an empty bar is current (expected: 0); got " +
                std::to_string((int)s->tbeIdx()));
}

// ToolTip.show(text, 0): only a timeout > 0 starts the hide timer, so
// the tip stays up until hide().
DIL_TEST(ControlsPass7, tool_tip_shown_with_timeout_zero_stays)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tipShow0);
    s.frames(10);
    EXPECT2(s->tip0Up(), "the tip is up");
    s.frames(120);   // two seconds' worth of frames
    EXPECT2(s->tip0Up(), "the tip is still up after the frames");
}

// ---- after the fixes: regression checks -------------------------------------

// SpinBox.wrap: a step past `to` comes back in at `from`, and the ends
// never grey out.
DIL_TEST(ControlsPass7, spin_box_wraps)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->swVal(), 59);
    EXPECT2(s->swUpOn(), "up stays enabled at the top when it wraps");
    s.call(&Probe::fn_swUp);
    EXPECT2(s.settle(), "the step settles");
    EXPECT_COMPARE((int)s->swVal(), 0);
}

// the Switch: the thumb follows a horizontal drag, and letting go past
// halfway checks it; a wiggle that ends where it began changes nothing.
DIL_TEST(ControlsPass7, switch_thumb_drags)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#swd").rect();
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + 4.0f, y);
    s.move(0, r.x + 14.0f, y);
    s.move(0, r.x + 30.0f, y);
    s.move(0, r.x + r.w + 30.0f, y);
    s.release(0, r.x + r.w + 30.0f, y);
    s.frames(20);   // the settle animation
    EXPECT2(s->swdOn(), "dragged the whole way over, it is on");
    EXPECT2(s->swdPos() > 0.99, "the thumb sits at the end, at " + std::to_string(s->swdPos()));

    // A wiggle: a few px and back short of halfway leaves it on.
    s.press(0, r.x + r.w - 4.0f, y);
    s.move(0, r.x + r.w - 12.0f, y);
    s.release(0, r.x + r.w - 12.0f, y);
    s.frames(20);
    EXPECT2(s->swdOn(), "a wiggle short of halfway leaves it on");
    EXPECT2(s->swdPos() > 0.99, "the thumb went back, at " + std::to_string(s->swdPos()));
}

// the mnemonic label strips only the first &: "A&B&C" shows "AB&C".
DIL_TEST(ControlsPass7, mnemonic_strips_first_only)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s.find("text:'AB&C'").valid(), "the label shows AB&C");
}

// the Tumbler shows five rows unless told otherwise.
DIL_TEST(ControlsPass7, tumbler_default_rows)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->tumVic(), 5);
}

// it holds a button pressed while Space is down on it, and the release
// clicks it once.
DIL_TEST(ControlsPass7, space_holds_the_button_down)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_spbFocus);
    s.frames(3);
    s.key_down(dil::keys::Key_Space);
    s.frames(3);
    EXPECT2(s->spbDown(), "the button is down while Space is held");
    s.key_up(dil::keys::Key_Space);
    s.frames(3);
    EXPECT2(!s->spbDown(), "the button is up again");
    EXPECT_COMPARE((int)s->spbClicks(), 1);
}

// the autoRepeat runs for a held Space as it does for a held finger.
DIL_TEST(ControlsPass7, space_autorepeats)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_sprFocus);
    s.frames(3);
    s.key_down(dil::keys::Key_Space);
    s.frames(30);   // ~480 ms: past the 100 ms delay and a few 50 ms repeats
    s.key_up(dil::keys::Key_Space);
    s.frames(3);
    EXPECT2((int)s->sprClicks() >= 2,
            "the repeat clicked while Space was held; got " + std::to_string((int)s->sprClicks()));
}

// the Dial with a stepSize: NoSnap (the default) takes the value where the
// finger points, SnapAlways snaps it to a step.
DIL_TEST(ControlsPass7, dial_honours_snap_mode)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect n = s.find("#dns").rect();
    // the touch Dial (pass 15): a tap turns nothing; a drag past the
    // threshold does. From inside the ring out to the left edge, on the
    // centre line: 1/6 of the way round.
    s.press(1, n.x + n.w * 0.3f, n.y + n.h * 0.5f);
    s.move(1, n.x + 1.0f, n.y + n.h * 0.5f);
    s.release(1, n.x + 1.0f, n.y + n.h * 0.5f);
    EXPECT2(s.settle(), "the drag settles");
    const double nv = s->dnsVal();
    EXPECT2(nv > 10.0 && nv < 25.0 && fabs(nv - 10.0 * floor(nv / 10.0 + 0.5)) > 0.5,
            "NoSnap leaves the value off the steps; got " + std::to_string(nv));
    const dil::Rect a = s.find("#das").rect();
    // the touch Dial (pass 15): a tap turns nothing; a drag past the
    // threshold does. From inside the ring out to the left edge, on the
    // centre line: 1/6 of the way round.
    s.press(1, a.x + a.w * 0.3f, a.y + a.h * 0.5f);
    s.move(1, a.x + 1.0f, a.y + a.h * 0.5f);
    s.release(1, a.x + 1.0f, a.y + a.h * 0.5f);
    EXPECT2(s.settle(), "the drag settles");
    const double av = s->dasVal();
    EXPECT2(fabs(av - 20.0) < 0.001,
            "SnapAlways lands on a step (20); got " + std::to_string(av));
}

// AbstractButton: pressAndHold is said when someone listens, and the
// press is then no click -- the box stays unchecked.
DIL_TEST(ControlsPass7, check_box_press_and_hold)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#chb").rect();
    s.press(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(70);   // past the hold time
    s.release(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(3);
    EXPECT_COMPARE((int)s->chbHolds(), 1);
    EXPECT2(!s->chbOn(), "the held press did not toggle the box");
    EXPECT_COMPARE((int)s->chbClicks(), 0);
}
