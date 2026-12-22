// Controls review PASS 18 (2026-10-21): logic and edge cases, probed. See
// controls-1021-probe.dil for the screen and findings.md for the results.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1021 -Dil controls-1021-probe.dil -Cpp controls_1021_dtest.cpp
#include "controls-1021-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/test/dil_test_grab.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_toast.h"
#include "dil/runtime/dil_a11y.h"

#include <stdio.h>
#include <stdlib.h>
#include <vector>

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1021;

namespace {

dil::test::ScreenOptions opts(float hz = 60.0f)
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / hz;
    return o;
}

std::string num(double v) { return std::to_string(v); }

std::string hex(uint32_t c)
{
    char b[16];
    snprintf(b, sizeof b, "%08x", c);
    return b;
}

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

} // namespace

// RangeSlider keeps a value written while it loads (isPendingValue) and
// bounds both at componentComplete, so a declaration's order does not matter.
DIL_TEST(ControlsPass18, range_slider_keeps_declared_values_whatever_their_order)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabs(s->rng1First() - 20) < 0.001 && fabs(s->rng1Second() - 80) < 0.001,
            "RangeSlider { to: 100; first.value: 20; second.value: 80 } starts at "
            + num(s->rng1First()) + ".." + num(s->rng1Second()) + "; want 20..80");
    EXPECT2(fabs(s->rng2First() - 20) < 0.001 && fabs(s->rng2Second() - 80) < 0.001,
            "RangeSlider { first.value: 20; second.value: 80; to: 100 } starts at "
            + num(s->rng2First()) + ".." + num(s->rng2Second()) + "; want 20..80");
}

// The picker's own box holds what it draws: the dial's centre ("12" at its
// top) is the control's centre, and the PM label ends inside it.
DIL_TEST(ControlsPass18, twelve_hour_time_picker_is_as_wide_as_its_header)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect tp = s.find("#tp").rect();
    const dil::Rect twelve = s.find("text:'12'").rect();
    const dil::Rect pm = s.find("text:'PM'").rect();
    const float dialMid = twelve.x + twelve.w * 0.5f;
    EXPECT2(fabsf(dialMid - (tp.x + tp.w * 0.5f)) <= 1.0f,
            "the dial is centred at x " + num(dialMid) + " in a picker " + box(tp)
            + " (middle " + num(tp.x + tp.w * 0.5f) + ")");
    EXPECT2(pm.x + pm.w <= tp.x + tp.w + 0.5f,
            "the PM label ends at x " + num(pm.x + pm.w) + ", past the picker's right edge "
            + num(tp.x + tp.w) + " (picker " + box(tp) + ")");
}

// `edited` says the person changed the time: a finger resting on one minute
// and trembling a pixel either way changes nothing and should say nothing.
DIL_TEST(ControlsPass18, time_picker_says_edited_once_per_change_not_per_move)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tpMinutes);
    EXPECT2(s->tpMode() == "minute", "the picker is in minute mode");
    // The minute dial's "15" label sits outerR (dialSize / 2 - 30 = 98) right of
    // the centre; the press goes on the dial at 12 o'clock, inside the labels.
    const dil::Rect fifteen = s.find("text:'15'").rect();
    const float dcx = fifteen.x + fifteen.w * 0.5f - 98.0f, dcy = fifteen.y + fifteen.h * 0.5f;
    const float x = dcx, y = dcy - 80.0f;
    s.press(1, x, y);
    for (int i = 0; i < 6; ++i)
        s.move(1, x + ((i & 1) ? 1.0f : -1.0f), y);
    s.release(1, x, y);
    s.frames(3);
    EXPECT2(s->tpMinute() == 0, "the minute stayed 0 (got " + num(s->tpMinute()) + ")");
    // The press lands on the minute it already has: no change, so no edit.
    EXPECT2(s->tpEdits() == 0,
            "edited was said " + num(s->tpEdits()) + " times for one press that never left minute 0");

    // The press does land: a drag round to 3 o'clock is minute 15.
    const float cx = dcx, cy = dcy;
    s.press(1, x, y);
    s.move(1, cx + 60.0f, cy - 60.0f);
    s.move(1, cx + 98.0f, cy);
    s.release(1, cx + 98.0f, cy);
    s.frames(3);
    EXPECT2(s->tpMinute() == 15, "a drag to 3 o'clock picked minute " + num(s->tpMinute()));
    EXPECT2(s->tpEdits() >= 2, "...and said edited " + num(s->tpEdits()) + " times in all");
}

// A 1000 ms DelayButton held 1100 ms has activated -- at 60 Hz and at the
// 90 Hz many phones run at (the runtime's Timer fires at most once a frame
// and drops the remainder, so a 16 ms repeat ticks every other 11.1 ms frame).
static void delay_button_at(float hz)
{
    Screen<Probe> s(opts(hz));
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#dly").rect();
    s.press(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.advance(1100);
    const double p = s->dlyProgress();
    s.release(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    EXPECT2(s->dlyActs() == 1,
            "at " + num(hz) + " Hz a 1000 ms DelayButton held 1100 ms reached progress " + num(p)
            + " and activated " + num(s->dlyActs()) + " times");
}
DIL_TEST(ControlsPass18, delay_button_activates_on_time_at_60hz) { delay_button_at(60.0f); }
DIL_TEST(ControlsPass18, delay_button_activates_on_time_at_90hz) { delay_button_at(90.0f); }
DIL_TEST(ControlsPass18, delay_button_activates_on_time_at_30hz) { delay_button_at(30.0f); }

// SplitView { orientation: Dil.Vertical } stacks its panes.
DIL_TEST(ControlsPass18, split_view_takes_orientation)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(!s->spvHorizontal(), "SplitView { orientation: Dil.Vertical } lays its panes out horizontally");
}

//-----------------------------------------------------------------------------
// The fixes' own checks (2026-10-21, after the review)
//-----------------------------------------------------------------------------

// RangeSlider.setValues(): 20..80 to 85..95 in one call. One write after
// the other would stop the first handle at the second's old 80.
DIL_TEST(ControlsPass18Fixes, range_slider_set_values_moves_a_whole_range)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_rngMove);
    EXPECT2(fabs(s->rng1First() - 85) < 0.001 && fabs(s->rng1Second() - 95) < 0.001,
            "setValues(85, 95) on 20..80 gave " + num(s->rng1First()) + ".." + num(s->rng1Second()));
}

// from: 10; to: 0 -- Right moves the handle right, toward `to`: the value goes
// down a step.
DIL_TEST(ControlsPass18Fixes, inverted_slider_right_key_moves_the_handle_right)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_invFocus);
    s.key(dil::keys::Key_Right);
    s.frames(2);
    EXPECT2(fabs(s->invValue() - 4) < 0.001,
            "Right on Slider { from: 10; to: 0; value: 5 } gave " + num(s->invValue()) + "; want 4 (handle right)");
}

// SpinBox default: an integer validator. ".7" after "5" leaves the "."
// out, so Return takes 57; a "." let in made "5.7", which nothing parses, and
// the value went back to 5.
DIL_TEST(ControlsPass18Fixes, spin_box_default_validator_takes_whole_numbers)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#spn");
    s.key(dil::keys::Key_End);
    s.type("7");
    s.key(dil::keys::Key_Return);
    s.frames(3);
    EXPECT2(s->spnValue() == 57, "typing \"7\" after 5 and Return gave " + num(s->spnValue()) + "; want 57 (typing reaches it)");
    s.tap("#spn");
    s.key(dil::keys::Key_End);
    s.key(dil::keys::Key_Backspace);
    s.type(".7");
    s.key(dil::keys::Key_Return);
    s.frames(3);
    EXPECT2(s->spnValue() == 57, "typing \".7\" after 5 and Return gave " + num(s->spnValue()) + "; want 57");
}

// font.capitalization is how the text is drawn: AllUppercase with bold and
// italic compiles on a TextField (and Font.* with it), and displayText stays
// the typed "abc". (A headless grab draws no glyphs and its
// advances do not tell cases apart, so the drawn "ABC" is not measured here.)
DIL_TEST(ControlsPass18Fixes, text_field_capitalization_keeps_display_text)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->upper().displayText() == "abc",
            "displayText of \"abc\" shown AllUppercase is \"" + s->upper().displayText() + "\"; expected the typed text");
}

// Toast.show() draws in the style's look: the theme hands its toast* knobs to
// the runtime (dil::toast::look()), not Android's grey in every style.
DIL_TEST(ControlsPass18Fixes, runtime_toast_takes_the_style_look)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::toast::Look l = dil::toast::look();
    EXPECT2(l.fill == ui::Theme::toastColor().u32(),
            "the runtime toast's fill is " + hex(l.fill) + "; Theme.toastColor is " + hex(ui::Theme::toastColor().u32()));
    EXPECT2(l.ink == ui::Theme::toastTextColor().u32(), "the runtime toast's ink is the style's");
    EXPECT2(fabsf(l.radius - (float)ui::Theme::toastRadius()) < 0.01f &&
            fabsf(l.min_h - (float)ui::Theme::toastMinHeight()) < 0.01f &&
            fabsf(l.bottom - (float)ui::Theme::toastMargin()) < 0.01f,
            "the runtime toast's radius, height and margin are the style's");
}

#if DIL_ACCESSIBILITY
// A ToastManager's toast and a Toast.show() toast are each said once to a
// screen reader (Change::announce), and not again while they stay.
DIL_TEST(ControlsPass18Fixes, toasts_are_announced_once)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    std::vector<dil::a11y::Node> nodes;
    dil::a11y::Change            ch;
    dil::a11y::rebuild(s.root(), nodes, ch);
    s.call(&Probe::fn_tmShow);
    s.frames(3);
    dil::a11y::rebuild(s.root(), nodes, ch);
    EXPECT2(ch.announce == "Saved", "a ToastManager toast announced \"" + ch.announce + "\"; want \"Saved\"");
    s.frames(3);
    const bool changed = dil::a11y::rebuild(s.root(), nodes, ch);
    EXPECT2(ch.announce.empty(), "said again while it stays: \"" + ch.announce + "\"");
    (void)changed;
    dil::toast::show("Copied");
    s.frames(3);
    const bool pushed = dil::a11y::rebuild(s.root(), nodes, ch);
    EXPECT2(ch.announce.find("Copied") != std::string::npos,
            "a Toast.show() toast announced \"" + ch.announce + "\"; want \"Copied\"");
    EXPECT2(pushed, "a toast to say counts as a change, so a host pushes it");
    dil::toast::cancel_all();
}
#endif
