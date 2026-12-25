// Buttons, SpinBox, Drawer and Tumbler as recorded
// (ctl-1112-probe.dil). Each expectation is what is expected in the comparison
// of 2026-11-12b, but where the comment says the answer is DIL's own.
//
//   .\tests\controls-core\ctl-1112-dtest.ps1
#include "ctl-1112-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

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

const dil::PointerDevice kMouse = dil::PointerDevice::Mouse;

template <class T, class F>
void run(Screen<T>& s, F fn)
{
    s.call_with([&](T& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(4);
}

std::string tag(char what, int i) { return std::string(1, what) + std::to_string(i) + " "; }

} // namespace

DIL_TEST(Ctl1112, a_press_let_go_off_a_button_is_canceled)
{
    using P = ui::Ctl1112Buttons;
    for (int i = 0; i < 8; ++i)
    {
        Screen<P> s(opts());
        s.frames(4);
        const float y = (float)i * 50.0f + 25.0f;
        // Sideways is a Switch's own drag (which is released, and toggles):
        // it is left downwards.
        const float ox = i == 3 ? 100.0f : 300.0f;
        const float oy = i == 3 ? 475.0f : y;
        s.press(0, 100.0f, y, kMouse);
        s.frames(2);
        s.move(0, ox, oy, kMouse);
        s.frames(2);
        s.release(0, ox, oy, kMouse);
        s.frames(4);
        DIL_EXPECT_COMPARE(s->log(), tag('x', i));          // "r<i> ": released, though the press had left
    }
}

DIL_TEST(Ctl1112, a_release_is_where_the_pointer_is)
{
    using P = ui::Ctl1112Buttons;
    Screen<P> s(opts());
    s.frames(4);
    // Off the button and let go back over it, with no move saying so first.
    s.press(0, 100.0f, 25.0f, kMouse);
    s.frames(2);
    s.move(0, 300.0f, 25.0f, kMouse);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->held(), false);
    s.release(0, 100.0f, 25.0f, kMouse);
    s.frames(4);
    DIL_EXPECT_COMPARE(s->log(), std::string("r0 c0 "));    // "x0 c0 ": canceled, and clicked all the same
}

DIL_TEST(Ctl1112, a_button_disabled_under_the_finger_lets_go)
{
    using P = ui::Ctl1112Buttons;
    Screen<P> s(opts());
    s.frames(4);
    s.press(0, 100.0f, 25.0f, kMouse);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->held(), true);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_disable(c, 0); });
    s.frames(4);
    DIL_EXPECT_COMPARE(s->held(), false);
    DIL_EXPECT_COMPARE(s->log(), std::string("x0 "));
    s.release(0, 100.0f, 25.0f, kMouse);
    s.frames(4);
    DIL_EXPECT_COMPARE(s->log(), std::string("x0 "));       // "r0 c0 ": a disabled button clicked
}

DIL_TEST(Ctl1112, a_delay_button_disabled_under_the_finger_does_not_activate)
{
    using P = ui::Ctl1112Buttons;
    Screen<P> s(opts());
    s.frames(4);
    s.press(0, 100.0f, 375.0f, kMouse);
    s.advance(100);
    DIL_EXPECT_COMPARE(s->delayHeld(), true);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_disable(c, 7); });
    s.advance(800);
    DIL_EXPECT_COMPARE(s->delayHeld(), false);
    DIL_EXPECT_COMPARE(s->delayProgress(), 0.0);
    DIL_EXPECT_COMPARE(s->log(), std::string("x7 "));       // "A7 ": activated while disabled
}

DIL_TEST(Ctl1112, a_spin_box_takes_no_more_digits_than_its_range)
{
    using P = ui::Ctl1112Spin;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_focusIt);
    s.key('A', dil::keys::ControlModifier);
    s.key('1', 0, "1");
    s.key('2', 0, "2");
    s.key('0', 0, "0");                                     // refused: 0..99
    s.key('E', 0, "e");                                     // and no exponent
    s.key(dil::keys::Key_Return);
    s.frames(4);
    DIL_EXPECT_COMPARE(s->value(), 12);                     // 99: "120" was typed and clamped
}

DIL_TEST(Ctl1112, a_drawer_that_is_not_interactive_is_the_apps_to_shut)
{
    using P = ui::Ctl1112Drawer;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_freeze);
    run(s, &P::fn_open);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), true);
    s.press(0, 320.0f, 420.0f, kMouse);
    s.frames(2);
    s.release(0, 320.0f, 420.0f, kMouse);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), true);                      // false: the press beside it shut it
    s.key(dil::keys::Key_Escape);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), true);
    run(s, &P::fn_close);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), false);
}

DIL_TEST(Ctl1112, an_interactive_drawer_is_shut_by_a_press_beside_it)
{
    using P = ui::Ctl1112Drawer;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_open);
    s.advance(600);
    s.press(0, 320.0f, 420.0f, kMouse);
    s.frames(2);
    s.release(0, 320.0f, 420.0f, kMouse);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), false);
    run(s, &P::fn_open);
    s.advance(600);
    s.key(dil::keys::Key_Escape);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), false);
}

DIL_TEST(Ctl1112, a_drawers_signals_come_in_pairs)
{
    using P = ui::Ctl1112Drawer;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_openClose);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->log(), std::string("s h C "));    // "s ": and no aboutToShow from then on
    run(s, &P::fn_clear);
    run(s, &P::fn_open);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->log(), std::string("s O "));
    run(s, &P::fn_clear);
    // Sent back in before it had moved: it says closed() too here, which DIL
    // does not -- it never was shut.
    run(s, &P::fn_closeOpen);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->log(), std::string("h s O "));    // "h "
    DIL_EXPECT_COMPARE(s->up(), true);
    run(s, &P::fn_clear);
    run(s, &P::fn_close);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->log(), std::string("h C "));
}

DIL_TEST(Ctl1112, a_tumbler_takes_no_row_that_is_not_there)
{
    using P = ui::Ctl1112Tumbler;
    Screen<P> s(opts());
    s.advance(300);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_ringPut(c, 2); });
    s.advance(700);
    DIL_EXPECT_COMPARE(s->ringCur(), 2);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_ringPut(c, -1); });
    s.advance(700);
    DIL_EXPECT_COMPARE(s->ringCur(), 2);                    // 5: round the ring to the last
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_ringPut(c, 9); });
    s.advance(700);
    DIL_EXPECT_COMPARE(s->ringCur(), 2);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_put(c, -1); });
    s.advance(700);
    DIL_EXPECT_COMPARE(s->cur(), 0);                        // -1, and no row shown as current
}

DIL_TEST(Ctl1112, a_tumbler_keeps_its_row_as_wrap_comes_on)
{
    using P = ui::Ctl1112Tumbler;
    Screen<P> s(opts());
    s.advance(300);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_put(c, 4); });
    s.advance(700);
    DIL_EXPECT_COMPARE(s->cur(), 4);
    run(s, &P::fn_widen);
    s.advance(700);
    DIL_EXPECT_COMPARE(s->cur(), 4);                        // 0
    s.key(dil::keys::Key_Down);
    s.advance(700);
    DIL_EXPECT_COMPARE(s->cur(), 4);                        // no focus: the key is not its
}

DIL_TEST(Ctl1112, a_popup_takes_its_padding_side_by_side)
{
    using P = ui::Ctl1112PopupPads;
    Screen<P> s(opts());
    s.frames(4);
    run(s, &P::fn_open);
    DIL_EXPECT_COMPARE(s->lp(), 0.0);                       // 12: only `padding` existed
    DIL_EXPECT_COMPARE(s->tp(), 8.0);
    DIL_EXPECT_COMPARE(s->pw(), 100.0);                     // 124
    DIL_EXPECT_COMPARE(s->ph(), 56.0);                      // 64
    // One side over the set (20 + 100 + 12), and `padding` alone still all round.
    DIL_EXPECT_COMPARE(s->ow(), 132.0);
    DIL_EXPECT_COMPARE(s->oh(), 64.0);
    DIL_EXPECT_COMPARE(s->qw(), 124.0);
    DIL_EXPECT_COMPARE(s->qr(), 12.0);
    // Where the content starts, whatever margin places the popups: the first
    // dp across that reaches it is 12 further in with the sides padded.
    auto first = [&](float y, auto count) {
        for (int x = 0; x < 80; ++x)
        {
            const int before = (int)count();
            s.press(0, (float)x + 0.5f, y, kMouse);
            s.frames(2);
            s.release(0, (float)x + 0.5f, y, kMouse);
            s.frames(2);
            if ((int)count() != before) return x;
        }
        return -1;
    };
    const int bare   = first(30.0f, [&] { return s->hits(); });
    const int padded = first(330.0f, [&] { return s->plainHits(); });
    DIL_EXPECT(bare >= 0);
    DIL_EXPECT_COMPARE(padded - bare, 12);                  // 0: both inset by 12
}

namespace {
dil::input::Session* room_open(dil::Popup&) { return dil::input::new_session(); }
void room_close(dil::Popup&) {}
} // namespace

// Review 2026-11-13c: the see-through room round a popup's own window is as
// wide as what the popup throws (a glow of 30 + 40 dp here), not a fixed 24 dp
// that cut a wide shadow off square -- the Fluent dialog's, in an app.
DIL_TEST(Ctl1113, a_popup_window_leaves_room_for_the_shadow_it_throws)
{
    static const dil::PopupHost host = { &room_open, &room_close, nullptr, true };
    dil::set_popup_host(&host);
    {
        Screen<ui::Ctl1113PopupRoom> s(opts());
        run(s, &ui::Ctl1113PopupRoom::fn_open);
        double wide = 0.0, flat = 0.0, shadowed = 0.0, layered = 0.0;
        for (int i = 0; i < 3; ++i)
        {
            s.call_with([&](ui::Ctl1113PopupRoom& p, const dil::Ctx& c) { wide = p.fn_room(c, 0); flat = p.fn_room(c, 1);
                                                                           shadowed = p.fn_room(c, 2); layered = p.fn_room(c, 3); });
            s.frames(3);
        }
        DIL_COMPARE(flat, 24.0);          // nothing thrown: the usual room
        DIL_VERIFY(wide >= 70.0);         // 24: the glow cut at the window's edge
        DIL_VERIFY(wide <= 160.0);
        DIL_VERIFY(shadowed >= 52.0);     // a RectangularShadow: 40 of blur, 12 down
        DIL_VERIFY(layered > 24.0);       // a layer's MultiEffect shadow
        DIL_VERIFY(shadowed <= 160.0 && layered <= 160.0);
    }
    dil::set_popup_host(nullptr);
}

// Review 2026-11-13c: a modal Dialog has the keyboard while it is up. Tab
// went to the page behind it (the field under it took what was typed) and
// never to its own buttons.
DIL_TEST(Ctl1113, a_dialog_keeps_the_keyboard_while_it_is_up)
{
    using namespace dil::keys;
    Screen<ui::Ctl1113Keys> s(opts());
    s.key(Key_Tab);
    s.frames(3);
    DIL_VERIFY(s->firstHas());
    run(s, &ui::Ctl1113Keys::fn_openDialog);
    s.frames(30);
    DIL_VERIFY(s->dialogUp());
    for (int i = 0; i < 3; ++i)
    {
        s.key(Key_Tab);
        s.frames(3);
        DIL_VERIFY(!s->underHas());   // true after the first Tab
        s.type("z");
        s.frames(3);
    }
    DIL_COMPARE(std::string(s->typed()), std::string());   // "zz"
    // Its own buttons are what Tab reaches: one of them takes Space.
    s.key(Key_Space, 0, " ");
    s.frames(30);
    DIL_VERIFY(!s->dialogUp());
    DIL_VERIFY(std::string(s->log()) == "accepted " || std::string(s->log()) == "rejected ");
    // ...and the page has its keys back, where they were.
    DIL_VERIFY(s->firstHas());
}

// Review 2026-11-17: a mnemonic presses only the button it marks. Typed text
// with no key code ("z" from type(), an input method's characters) and a
// label with no mnemonic ("Keep") match nothing; "z" used to accept.
DIL_TEST(Ctl1117, a_dialog_mnemonic_presses_only_its_button)
{
    using namespace dil::keys;
    Screen<ui::Ctl1117Mnemonic> s(opts());
    run(s, &ui::Ctl1117Mnemonic::fn_openDialog);
    s.frames(30);
    DIL_VERIFY(s->dialogUp());
    s.type("z");
    s.frames(3);
    DIL_VERIFY(s->dialogUp());
    DIL_COMPARE(std::string(s->log()), std::string());
    s.key('K', AltModifier);   // "Keep" marks no letter
    s.frames(3);
    DIL_VERIFY(s->dialogUp());
    DIL_COMPARE(std::string(s->log()), std::string());
    s.key('D', AltModifier);   // "&Delete"
    s.frames(30);
    DIL_VERIFY(!s->dialogUp());
    DIL_COMPARE(std::string(s->log()), std::string("accepted "));
}

// 2026-11-24: a dialog asked by Shift+Delete (an app's) takes Shift+Enter as
// Enter when it sets dil_shiftEnter; others keep the Enter-without-modifiers.
DIL_TEST(Ctl1124, shift_enter_answers_only_where_the_dialog_takes_it)
{
    using namespace dil::keys;
    Screen<ui::Ctl1117Mnemonic> s(opts());
    run(s, &ui::Ctl1117Mnemonic::fn_openDialog);
    s.frames(30);
    DIL_VERIFY(s->dialogUp());
    s.key(Key_Return, ShiftModifier);
    s.frames(30);
    DIL_VERIFY(s->dialogUp());   // off: Shift+Enter is not Enter
    DIL_COMPARE(std::string(s->log()), std::string());
    run(s, &ui::Ctl1117Mnemonic::fn_allowShiftEnter);
    s.frames(2);
    s.key(Key_Return, ShiftModifier);
    s.frames(30);
    DIL_VERIFY(!s->dialogUp());
    DIL_COMPARE(std::string(s->log()), std::string("accepted "));
}

// Review 2026-11-20: Alt let go where the dialog does not hear it (Alt+Tab
// away, back by a click) left the underlines up. The app losing the
// foreground takes them away, and so does a key without Alt.
DIL_TEST(Ctl1120, a_dialogs_alt_underlines_go_when_alt_is_let_go_elsewhere)
{
    using namespace dil::keys;
    Screen<ui::Ctl1117Mnemonic> s(opts());
    run(s, &ui::Ctl1117Mnemonic::fn_openDialog);
    s.frames(30);
    DIL_VERIFY(s->dialogUp());
    s.key_down(Key_Alt, AltModifier);
    s.frames(2);
    DIL_VERIFY(s->altShown());
    dil::app::set_state(dil::app::State::Inactive);   // Alt+Tab: the release goes elsewhere
    s.frames(2);
    DIL_VERIFY(!s->altShown());
    dil::app::set_state(dil::app::State::Active);
    s.frames(2);

    s.key_down(Key_Alt, AltModifier);
    s.frames(2);
    DIL_VERIFY(s->altShown());
    s.key(Key_Right);   // a key, Alt no longer held
    s.frames(2);
    DIL_VERIFY(!s->altShown());
    DIL_VERIFY(s->dialogUp());
}

// The same for a Drawer that is out -- and once it is shut the keys are the
// page's again, though its layer stays up for the strip along the edge.
DIL_TEST(Ctl1113, a_drawer_keeps_the_keyboard_only_while_it_is_out)
{
    using namespace dil::keys;
    Screen<ui::Ctl1113Keys> s(opts());
    s.key(Key_Tab);
    s.frames(3);
    run(s, &ui::Ctl1113Keys::fn_openDrawer);
    s.frames(60);
    DIL_VERIFY(s->drawerUp());
    s.key(Key_Tab);
    s.frames(3);
    DIL_VERIFY(!s->underHas());       // the page's next stop took it
    s.key(Key_Space, 0, " ");
    s.frames(10);
    DIL_COMPARE(std::string(s->log()), std::string("in "));
    run(s, &ui::Ctl1113Keys::fn_closeDrawer);
    s.frames(60);
    DIL_VERIFY(!s->drawerUp());
    run(s, &ui::Ctl1113Keys::fn_clear);
    s.key(Key_Tab);
    s.frames(3);
    DIL_VERIFY(s->underHas());        // the page's again
    s.key(Key_Space, 0, " ");
    s.frames(10);
    DIL_COMPARE(std::string(s->log()), std::string());   // not the drawer's button
}

// A RoundButton's and a DelayButton's focus is the Button's inside.
DIL_TEST(Ctl1113, a_button_that_holds_a_button_has_its_focus)
{
    using namespace dil::keys;
    Screen<ui::Ctl1113Keys> s(opts());
    run(s, &ui::Ctl1113Keys::fn_forceRound);
    DIL_VERIFY(s->roundHas());
    s.key(Key_Space, 0, " ");
    s.frames(10);
    DIL_COMPARE(std::string(s->log()), std::string("round "));   // ""
    run(s, &ui::Ctl1113Keys::fn_focusDelay);
    DIL_VERIFY(s->delayHas());
    DIL_VERIFY(!s->roundHas());
    // Brought by Tab, it says so too.
    Screen<ui::Ctl1113Keys> t(opts());
    bool round = false, delay = false;
    for (int i = 0; i < 8; ++i)
    {
        t.key(Key_Tab);
        t.frames(3);
        round = round || t->roundHas();   // never
        delay = delay || t->delayHas();
    }
    DIL_VERIFY(round);
    DIL_VERIFY(delay);
}

// Review 2026-11-13c: a TabBar has the focus while one of its tabs does, and
// asked for the focus itself hands it to its current tab.
DIL_TEST(Ctl1113, a_tab_bar_has_the_focus_its_tabs_have)
{
    using namespace dil::keys;
    {
        Screen<ui::Ctl1113TabFocus> s(opts());
        DIL_VERIFY(!s->barHas());
        s.key(Key_Tab);   // the button before it
        s.frames(3);
        DIL_VERIFY(!s->barHas());
        s.key(Key_Tab);
        s.frames(3);
        DIL_COMPARE(s->tabHas(), 0);
        DIL_VERIFY(s->barHas());   // false
        // The arrows walk the tabs; Tab leaves the bar, which is one stop
        // (controls review 2026-12-25d: each tab was a stop of its own).
        s.key(Key_Right);
        s.frames(3);
        DIL_COMPARE(s->tabHas(), 1);
        DIL_VERIFY(s->barHas());
        s.key(Key_Tab);
        s.frames(3);
        DIL_COMPARE(s->tabHas(), -1);
        DIL_VERIFY(!s->barHas());
    }
    {
        Screen<ui::Ctl1113TabFocus> s(opts());
        run(s, &ui::Ctl1113TabFocus::fn_third);
        run(s, &ui::Ctl1113TabFocus::fn_forceBar);
        DIL_COMPARE(s->tabHas(), 2);   // -1: the bar kept it, and no key did anything
        DIL_VERIFY(s->barHas());
    }
    {
        Screen<ui::Ctl1113TabFocus> s(opts());
        run(s, &ui::Ctl1113TabFocus::fn_focusBar);
        DIL_COMPARE(s->tabHas(), 0);
        DIL_VERIFY(s->barHas());
    }
}

// ...and a Tumbler with the keyboard shows it.
DIL_TEST(Ctl1113, a_tumbler_shows_the_keyboard_focus)
{
    Screen<ui::Ctl1113TabFocus> s(opts());
    s.frames(3);
    const dil::test::Bitmap before = s.grab();
    run(s, &ui::Ctl1113TabFocus::fn_forceTum);
    s.frames(20);
    DIL_VERIFY(s->tumShows());
    const dil::test::Bitmap after = s.grab();
    DIL_VERIFY(before.ok() && after.ok() && before.rgba.size() == after.rgba.size());
    long changed = 0;
    for (size_t i = 0; i + 3 < before.rgba.size(); i += 4)
        if (before.rgba[i] != after.rgba[i] || before.rgba[i + 1] != after.rgba[i + 1] || before.rgba[i + 2] != after.rgba[i + 2])
            ++changed;
    DIL_VERIFY(changed > 100);   // 0: nothing on the screen said so
}

// A shut ComboBox holds no rows; open, it has them all, the current one in view.
DIL_TEST(Ctl1113, a_combo_box_makes_its_rows_as_it_opens)
{
    using P = ui::Ctl1113ComboRows;
    Screen<P> s(opts());
    s.frames(5);
    DIL_COMPARE(s->at(), 100);
    DIL_COMPARE(s->rows(), 0);   // 120: a row for each entry, shut

    run(s, &P::fn_open);
    s.frames(20);
    DIL_VERIFY(s->up());
    DIL_COMPARE(s->rows(), 120);
    // The list opened scrolled to the current row: a tap in the middle of it
    // picks a row near that one, not one of the first few.
    const dil::Rect list = dil::popup_top_frame();
    DIL_VERIFY(list.h > 100.0f);
    s.tap(list.x + list.w * 0.5f, list.y + list.h * 0.5f);
    s.frames(20);
    DIL_VERIFY(!s->up());
    DIL_COMPARE(s->picked(), s->at());
    DIL_VERIFY2(s->at() >= 92 && s->at() <= 108 && s->at() != 100, "picked row " + std::to_string(s->at()));
    DIL_COMPARE(s->rows(), 0);

    // Shut from the program with the list up: the rows go with it.
    run(s, &P::fn_open);
    s.frames(10);
    DIL_COMPARE(s->rows(), 120);
    run(s, &P::fn_close);
    s.frames(10);
    DIL_COMPARE(s->rows(), 0);
}

// Review 2026-11-13g: popups and the caret of controls in a scaled holder are
// where the controls are drawn.
DIL_TEST(Ctl1113g, what_a_control_in_a_scaled_holder_opens_is_beside_it)
{
    using P = ui::Ctl1113gScaled;
    dil::test::ScreenOptions o = opts();
    o.width  = 600.0f;
    o.height = 700.0f;
    Screen<P> s(o);
    s.frames(5);
    const auto drawn = [](dil::Rect r) { return dil::Rect{ r.x * 1.5f, r.y * 1.5f, r.w * 1.5f, r.h * 1.5f }; };
    const auto near  = [](float a, float b) { return a > b - 1.5f && a < b + 1.5f; };

    // The combo box: a press where it is drawn opens its list under it, as
    // wide as it is drawn; a press on it again shuts the list and no more.
    const dil::Rect cb = drawn(s.find("#cb").rect());
    s.tap(cb.x + cb.w * 0.5f, cb.y + cb.h * 0.5f);
    s.frames(30);
    DIL_VERIFY(s->listUp());
    const dil::Rect list = dil::popup_top_frame();
    DIL_VERIFY2(near(list.x, cb.x) && near(list.w, cb.w), "the list is under the box: x " + std::to_string(list.x) + ", " +
                                                              std::to_string(list.w) + " wide");
    DIL_VERIFY2(list.y > cb.y + cb.h - 1.5f && list.y < cb.y + cb.h + 24.0f, "...just below it: y " + std::to_string(list.y));
    s.tap(cb.x + cb.w * 0.5f, cb.y + cb.h * 0.5f);
    s.frames(30);
    DIL_VERIFY2(!s->listUp(), "a press on the box shuts its list, and does not open it again");

    // The menu under its button.
    const dil::Rect mb = drawn(s.find("#mb").rect());
    run(s, &P::fn_popMenu);
    s.frames(30);
    const dil::Rect menu = dil::popup_top_frame();
    DIL_VERIFY2(near(menu.x, mb.x) && menu.y > mb.y + mb.h - 1.5f && menu.y < mb.y + mb.h + 24.0f,
                "the menu is under its button: " + std::to_string(menu.x) + ", " + std::to_string(menu.y));
    s.key(dil::keys::Key_Escape);
    s.frames(30);

    // mapToGlobal says where the button is drawn, and mapFromGlobal brings a
    // point of the screen back into its own lengths.
    run(s, &P::fn_where);
    DIL_VERIFY2(near(s->gx(), mb.x) && near(s->gy(), mb.y), "mapToGlobal: " + std::to_string(s->gx()) + ", " + std::to_string(s->gy()));
    DIL_VERIFY2(near(s->lx(), 10.0f) && near(s->ly(), 20.0f), "mapFromGlobal: " + std::to_string(s->lx()) + ", " + std::to_string(s->ly()));

    // The caret an input method puts its list beside.
    const dil::Rect tf = drawn(s.find("#tf").rect());
    s.tap(tf.x + tf.w * 0.5f, tf.y + tf.h * 0.5f);
    s.frames(10);
    dil::TextInput* editor = nullptr;
    const auto      look   = [&](const auto& self, dil::Item* it) -> void {
        if (!it || editor)
            return;
        if ((editor = dynamic_cast<dil::TextInput*>(it)) != nullptr)
            return;
        if (const std::vector<dil::Item*>* kids = it->child_list())
            for (dil::Item* k : *kids)
                self(self, k);
    };
    look(look, s.find("#tf").item());
    DIL_VERIFY(editor != nullptr);
    const dil::Rect caret = editor->ime_caret_rect();
    DIL_VERIFY2(caret.x >= tf.x && caret.x <= tf.x + tf.w && caret.y >= tf.y && caret.y + caret.h <= tf.y + tf.h + 1.0f,
                "the caret is inside the field as drawn: " + std::to_string(caret.x) + ", " + std::to_string(caret.y));
}

// ...and so are a field's selection handles: a long press on a word of the
// field as drawn selects it, and its end handle is held where it is drawn.
DIL_TEST(Ctl1113g, selection_handles_in_a_scaled_holder_are_where_they_are_drawn)
{
    using P = ui::Ctl1113gScaled;
    dil::test::ScreenOptions o = opts();
    o.width  = 600.0f;
    o.height = 700.0f;
    Screen<P> s(o);
    s.frames(5);
    dil::TextInput* editor = nullptr;
    const auto      look   = [&](const auto& self, dil::Item* it) -> void {
        if (!it || editor)
            return;
        if ((editor = dynamic_cast<dil::TextInput*>(it)) != nullptr)
            return;
        if (const std::vector<dil::Item*>* kids = it->child_list())
            for (dil::Item* k : *kids)
                self(self, k);
    };
    look(look, s.find("#tf").item());
    DIL_VERIFY(editor != nullptr);
    editor->set_text("hello wide world");
    s.frames(3);

    // A long press on the first word, where the field is drawn.
    const dil::Rect f = editor->drawn(editor->frame);
    s.press(1, f.x + 8.0f, f.y + f.h * 0.5f);
    s.frames(70);
    s.release(1, f.x + 8.0f, f.y + f.h * 0.5f);
    s.frames(3);
    DIL_VERIFY2(editor->handles_shown() && editor->selection_start() == 0 && editor->selection_end() == 5,
                "a long press selects the word: " + std::to_string(editor->selection_start()) + ".." +
                    std::to_string(editor->selection_end()));

    // Its end handle, held where it is drawn and taken to the right.
    const dil::Rect h = editor->drawn(editor->handle_rect(1));
    DIL_VERIFY(h.w > 0.0f);
    const float hx = h.x + h.w * 0.5f, hy = h.y + h.h * 0.5f;
    s.press(1, hx, hy);
    for (int k = 1; k <= 10; ++k)
        s.move(1, hx + 6.0f * (float)k, hy);
    s.release(1, hx + 60.0f, hy);
    s.frames(3);
    DIL_VERIFY2(editor->selection_start() == 0 && editor->selection_end() > 5,
                "the handle takes the selection's end with it: " + std::to_string(editor->selection_end()));
}

// Review 2026-11-13g: a DropArea takes a drag where it shows.
DIL_TEST(Ctl1113g, a_drop_area_takes_a_drag_where_it_shows)
{
    using P = ui::Ctl1113gDrop;
    Screen<P> s(opts());
    s.frames(5);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_scrollTo(c, 40.0f); });
    s.frames(90);   // the list's area: 100..160 down the screen, cut off above 140 by the bar

    // The chip's corner is what is over an area. Taken in hand, and from then
    // on moved by what brings that corner to (x, y).
    float px = 19.0f, py = 19.0f;
    s.press(1, px, py, kMouse);
    const auto move_by = [&](float dx, float dy) {
        for (int k = 1; k <= 8; ++k)
            s.move(1, px + dx * (float)k / 8.0f, py + dy * (float)k / 8.0f, kMouse);
        px += dx;
        py += dy;
        s.frames(3);
    };
    const auto corner_to = [&](float x, float y) { move_by(x - s->chipX(), y - s->chipY()); };
    move_by(10.0f, 40.0f);

    corner_to(32.0f, 120.0f);
    DIL_VERIFY2(!s->overList(), "over the bar, where the list's area is cut off, the drag is over nothing");
    corner_to(32.0f, 150.0f);
    DIL_VERIFY2(s->overList(), "over the strip of it that shows, it is over the area");
    // The scaled area: written at 210..250 x 160..200, drawn at 220..300 x 170..250.
    corner_to(280.0f, 230.0f);
    DIL_VERIFY2(s->overScaled(), "on the scaled area as drawn");
    corner_to(215.0f, 165.0f);
    DIL_VERIFY2(!s->overScaled(), "where it would be unscaled, and is not drawn");

    corner_to(32.0f, 120.0f);
    s.release(1, px, py, kMouse);
    s.frames(5);
    DIL_COMPARE(s->dropped(), 0);   // let go over the bar: 1, into the hidden part
}
