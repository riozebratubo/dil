// Controls review 2026-11-23e:
// handlers that fight the control. Three checks failed before the fixes:
// spin_grows_range (dilc: a binding reading an instance property the holder
// gives a value and a handler then writes never updated),
// editable_combo_adds_typed (the acceptInput makes the row the app added in
// onAccepted current) and button_pressed_signal (Button had no pressed()).
// The rest guard handlers that veto, clamp, re-open or remove the control.
//
//   .\tests\controls-core\review-1123e-dtest.ps1
#include "review-1123e-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"

#include <cmath>
#include <stdio.h>
#include <string>

using dil::test::Screen;
namespace K = dil::keys;
using M = dil::PointerDevice;

namespace r1123e {

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}

// Tap row i of n of the open popup (rows of equal height, from its top).
template <class S> void tap_popup_row(S& s, int i, int n)
{
    const dil::Rect tf = dil::popup_top_frame();
    printf("popup frame %.0f,%.0f %.0fx%.0f\n", tf.x, tf.y, tf.w, tf.h);
    const float rh = tf.h / n;
    s.tap(tf.x + tf.w / 2, tf.y + rh * (i + 0.5f));
}

namespace fight {
using P = ui::Review1123eFight;
using S = Screen<P>;

DIL_TEST(Ctl1123e, slider_clamped_in_handler)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#sl").rect();
    // Drag the handle from the left to 90%.
    s.press(1, r.x + 2, r.y + r.h / 2, M::Mouse);
    for (int i = 1; i <= 10; ++i) s.move(1, r.x + 2 + (r.w * 0.9f - 2) * i / 10, r.y + r.h / 2, M::Mouse);
    printf("mid-drag: value %.2f position %.3f visual %.3f\n", s->slValue(), s->slPos(), s->slVis());
    s.release(1, r.x + r.w * 0.9f, r.y + r.h / 2, M::Mouse);
    s.frames(3);
    printf("released: value %.2f position %.3f visual %.3f\n", s->slValue(), s->slPos(), s->slVis());
    COMPARE(s->slValue(), 50.0);
    VERIFY(s->slPos() > 0.49 && s->slPos() < 0.51);
    // Keys from 50 go nowhere.
    s.key(K::Key_Right);
    s.frames(2);
    printf("after Right: value %.2f position %.3f\n", s->slValue(), s->slPos());
    COMPARE(s->slValue(), 50.0);
    VERIFY(s->slPos() > 0.49 && s->slPos() < 0.51);
}

DIL_TEST(Ctl1123e, checkbox_vetoed)
{
    S s(opts());
    s.frames(2);
    s.tap("#cb");
    s.frames(3);
    printf("checkbox: checked %d state %d\n", (int)s->cbChecked(), s->cbState());
    VERIFY(!s->cbChecked());
    COMPARE(s->cbState(), 0);
    s.key(K::Key_Space);
    s.frames(3);
    printf("checkbox after Space: checked %d state %d\n", (int)s->cbChecked(), s->cbState());
    VERIFY(!s->cbChecked());
    COMPARE(s->cbState(), 0);
}

DIL_TEST(Ctl1123e, switch_reverted)
{
    S s(opts());
    s.frames(2);
    s.tap("#sw");
    s.frames(3);
    s.advance(400);
    printf("switch: checked %d position %.3f\n", (int)s->swChecked(), s->swPos());
    VERIFY(!s->swChecked());
    VERIFY(s->swPos() < 0.01);
}

DIL_TEST(Ctl1123e, spinbox_clamped)
{
    S s(opts());
    s.frames(2);
    s.tap("#sp");
    s.frames(2);
    s.key(K::Key_Up);
    s.key(K::Key_Up);
    s.key(K::Key_Up);
    s.frames(2);
    printf("spin after 3 Up: value %d text '%s'\n", s->spValue(), s->spText().c_str());
    COMPARE(s->spValue(), 50);
    COMPARE(s->spText(), std::string("50"));
    s.key(K::Key_A, K::ControlModifier);
    s.type("77");
    s.key(K::Key_Return);
    s.frames(3);
    printf("spin after typing 77: value %d text '%s'\n", s->spValue(), s->spText().c_str());
    COMPARE(s->spValue(), 50);
    COMPARE(s->spText(), std::string("50"));
}

DIL_TEST(Ctl1123e, combo_reset_on_activated)
{
    S s(opts());
    s.frames(2);
    s.tap("#co");
    s.frames(5);
    s.advance(300);
    printf("combo open %d at %.0f,%.0f\n", (int)dil::popup_any_open(), s.find("#co").rect().x, s.find("#co").rect().y);
    tap_popup_row(s, 2, 4);
    s.frames(5);
    s.advance(300);
    printf("combo: index %d text '%s' popup %d\n", s->coIndex(), s->coText().c_str(), (int)dil::popup_any_open());
    COMPARE(s->coIndex(), 0);
    COMPARE(s->coText(), std::string("A"));
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(Ctl1123e, combo_refuses_row)
{
    S s(opts());
    s.frames(2);
    s.tap("#co2");
    s.frames(3);
    s.advance(300);
    s.key(K::Key_Escape);
    s.frames(3);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.frames(3);
    printf("combo2 after Down Down: index %d text '%s'\n", s->co2Index(), s->co2Text().c_str());
    COMPARE(s->co2Index(), 1);
    COMPARE(s->co2Text(), std::string("B"));
}

DIL_TEST(Ctl1123e, tabbar_refuses_tab)
{
    S s(opts());
    s.frames(2);
    s.tap("#t2");
    s.frames(3);
    s.advance(400);
    printf("tabbar: index %d t0 %d t2 %d\n", s->tbIndex(), (int)s->t0Checked(), (int)s->t2Checked());
    COMPARE(s->tbIndex(), 0);
    VERIFY(s->t0Checked());
    VERIFY(!s->t2Checked());
}

DIL_TEST(Ctl1123e, textfield_upper)
{
    S s(opts());
    s.frames(2);
    s.tap("#tf");
    s.frames(2);
    s.type("abc");
    s.frames(2);
    printf("tf: '%s' cursor %d\n", s->tfText().c_str(), s->tfCursor());
    COMPARE(s->tfText(), std::string("ABC"));
    COMPARE(s->tfCursor(), 3);
    s.key(K::Key_Left);
    s.type("x");
    s.frames(2);
    printf("tf after Left x: '%s' cursor %d\n", s->tfText().c_str(), s->tfCursor());
    COMPARE(s->tfText(), std::string("ABXC"));
}

DIL_TEST(Ctl1123e, textfield_cut)
{
    S s(opts());
    s.frames(2);
    s.tap("#tf2");
    s.frames(2);
    s.type("abcdef");
    s.frames(2);
    printf("tf2: '%s' cursor %d\n", s->tf2Text().c_str(), s->tf2Cursor());
    COMPARE(s->tf2Text(), std::string("abcd"));
    COMPARE(s->tf2Cursor(), 4);
}

DIL_TEST(Ctl1123e, dial_snapped_back)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#dl").rect();
    const float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    s.press(1, cx + 1, cy - r.h * 0.4f, M::Mouse);
    for (int i = 1; i <= 8; ++i) s.move(1, cx + r.w * 0.05f * i, cy - r.h * 0.4f + r.h * 0.05f * i, M::Mouse);
    printf("dial mid-drag: value %.2f position %.3f\n", s->dlValue(), s->dlPos());
    s.release(1, cx + r.w * 0.4f, cy, M::Mouse);
    s.frames(3);
    printf("dial released: value %.2f position %.3f\n", s->dlValue(), s->dlPos());
    COMPARE(s->dlValue(), 0.0);
    VERIFY(s->dlPos() < 0.01);
}

DIL_TEST(Ctl1123e, tumbler_capped)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#tu").rect();
    s.swipe_at(r.x + r.w / 2, r.y + r.h * 0.8f, 0, -r.h * 0.7f, 300);
    s.frames(10);
    s.advance(1500);
    s.settle();
    printf("tumbler: index %d\n", s->tuIndex());
    COMPARE(s->tuIndex(), 3);
}

DIL_TEST(Ctl1123e, button_disabled_on_press)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#bd").rect();
    s.press(1, r.x + r.w / 2, r.y + r.h / 2, M::Mouse);
    s.frames(2);
    printf("bd after press: pressed %d down %d\n", (int)s->bdPressed(), (int)s->bdDown());
    s.release(1, r.x + r.w / 2, r.y + r.h / 2, M::Mouse);
    s.frames(2);
    printf("bd after release: pressed %d down %d clicks %d\n", (int)s->bdPressed(), (int)s->bdDown(), s->bdClicks());
    VERIFY(!s->bdPressed());
    VERIFY(!s->bdDown());
    COMPARE(s->bdClicks(), 0);
    s.call(&P::fn_enableBd);
    s.frames(2);
    printf("bd re-enabled: pressed %d down %d\n", (int)s->bdPressed(), (int)s->bdDown());
    VERIFY(!s->bdPressed());
    VERIFY(!s->bdDown());
    int before = s->taps();
    s.tap("#after");
    s.frames(2);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, button_pressed_signal)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#bp").rect();
    s.press(1, r.x + r.w / 2, r.y + r.h / 2, M::Mouse);
    printf("bp after press: pressed signals %d clicks %d\n", s->bpCount(), s->bpClicks());
    COMPARE(s->bpCount(), 1);
    COMPARE(s->bpClicks(), 0);
    s.release(1, r.x + r.w / 2, r.y + r.h / 2, M::Mouse);
    s.frames(2);
    COMPARE(s->bpCount(), 1);
    COMPARE(s->bpClicks(), 1);
    // Tab to it and press Space.
    for (int i = 0; i < 30 && s->bpCount() < 2; ++i) {
        s.key(K::Key_Tab);
        s.key_down(K::Key_Space, 0, " ");
        s.frames(1);
        if (s->bpCount() < 2) s.key_up(K::Key_Space, 0, " ");
    }
    s.key_up(K::Key_Space, 0, " ");
    s.frames(2);
    printf("bp after Space: pressed signals %d clicks %d\n", s->bpCount(), s->bpClicks());
    COMPARE(s->bpCount(), 2);
    COMPARE(s->bpClicks(), 2);
    // autoRepeat: one at the press and one after each repeat.
    const dil::Rect q = s.find("#br").rect();
    s.press(1, q.x + q.w / 2, q.y + q.h / 2, M::Mouse);
    for (int i = 0; i < 20; ++i) s.advance(50);   // 1 s: delay 300 + repeats every 100
    s.release(1, q.x + q.w / 2, q.y + q.h / 2, M::Mouse);
    s.frames(2);
    printf("br pressed signals over 1 s: %d\n", s->brCount());
    VERIFY(s->brCount() >= 5);
}

DIL_TEST(Ctl1123e, rangeslider_first_kept_below)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#rs").rect();
    // first handle at 10%; drag it to 90%.
    const float y = r.y + r.h / 2;
    float x0 = r.x + r.w * 0.10f;
    s.press(1, x0, y, M::Mouse);
    for (int i = 1; i <= 10; ++i) s.move(1, x0 + r.w * 0.08f * i, y, M::Mouse);
    printf("rs mid-drag: first %.2f pos %.3f\n", s->rsFirst(), s->rsFirstPos());
    s.release(1, x0 + r.w * 0.8f, y, M::Mouse);
    s.frames(3);
    printf("rs released: first %.2f pos %.3f\n", s->rsFirst(), s->rsFirstPos());
    VERIFY(s->rsFirst() <= 50.01);
}

} // namespace fight

namespace fightpop {
using P = ui::Review1123eFightPop;
using S = Screen<P>;

DIL_TEST(Ctl1123e, dialog_reopened_from_accepted)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openDlg);
    s.frames(5);
    s.advance(400);
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("dlg after first Ok: acc %d opened %d visible %d any %d\n", s->acc(), (int)s->dlgOpen(), (int)s->dlgVisible(), (int)dil::popup_any_open());
    COMPARE(s->acc(), 1);
    VERIFY(s->dlgOpen());
    VERIFY(s->dlgVisible());
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("dlg after second Ok: acc %d opened %d visible %d any %d\n", s->acc(), (int)s->dlgOpen(), (int)s->dlgVisible(), (int)dil::popup_any_open());
    COMPARE(s->acc(), 2);
    VERIFY(!s->dlgVisible());
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(Ctl1123e, popup_reopened_from_closed)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openPop);
    s.frames(5);
    s.advance(400);
    s.key(K::Key_Escape);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("pop after Esc: pc %d opened %d visible %d any %d\n", s->pc(), (int)s->popOpen(), (int)s->popVisible(), (int)dil::popup_any_open());
    COMPARE(s->pc(), 1);
    VERIFY(s->popOpen());
    VERIFY(s->popVisible());
    s.key(K::Key_Escape);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("pop after 2nd Esc: pc %d opened %d visible %d any %d\n", s->pc(), (int)s->popOpen(), (int)s->popVisible(), (int)dil::popup_any_open());
    COMPARE(s->pc(), 2);
    VERIFY(!s->popVisible());
}

DIL_TEST(Ctl1123e, popup_closed_from_opened)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openPop2);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("pop2: po2 %d opened %d visible %d any %d\n", s->po2(), (int)s->pop2Open(), (int)s->pop2Visible(), (int)dil::popup_any_open());
    VERIFY(!s->pop2Visible());
    VERIFY(!dil::popup_any_open());
    int before = s->taps();
    s.tap("#after");
    s.frames(2);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, dialog_rejected_from_opened)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openDlg2);
    s.frames(5);
    s.advance(600);
    s.frames(3);
    printf("dlg2: opened %d visible %d any %d\n", (int)s->dlg2Open(), (int)s->dlg2Visible(), (int)dil::popup_any_open());
    VERIFY(!s->dlg2Visible());
    VERIFY(!dil::popup_any_open());
    int before = s->taps();
    s.tap("#after");
    s.frames(2);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, combo_model_swapped_on_activated)
{
    S s(opts());
    s.frames(2);
    s.tap("#co");
    s.frames(5);
    s.advance(300);
    printf("combo open %d at %.0f,%.0f\n", (int)dil::popup_any_open(), s.find("#co").rect().x, s.find("#co").rect().y);
    tap_popup_row(s, 2, 4);
    s.frames(5);
    s.advance(300);
    printf("combo swap: index %d text '%s' count %d any %d\n", s->coIndex(), s->coText().c_str(), s->coCount(), (int)dil::popup_any_open());
    COMPARE(s->coCount(), 2);
    VERIFY(s->coIndex() < 2);
    VERIFY(!dil::popup_any_open());
}

} // namespace fightpop

namespace fightgone {
using P = ui::Review1123eFightGone;
using S = Screen<P>;

static void after_gone(S& s, const char* what)
{
    s.frames(5);
    s.advance(500);
    printf("%s: any popup %d\n", what, (int)dil::popup_any_open());
    VERIFY(!dil::popup_any_open());
    s.key(K::Key_Tab);
    s.key(K::Key_Escape);
    s.key(K::Key_Return);
    s.frames(3);
    const int before = s->taps();
    s.tap("#after");
    s.frames(3);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, gone_on_own_click)
{
    S s(opts());
    s.frames(2);
    s.tap("Button{text='Gone on click'}");
    s.frames(2);
    COMPARE(s->showB(), false);
    after_gone(s, "selfClick");
}

DIL_TEST(Ctl1123e, gone_on_own_press)
{
    S s(opts());
    s.frames(2);
    s.tap("Button{text='Gone on press'}");
    s.frames(2);
    COMPARE(s->showP(), false);
    after_gone(s, "selfPress");
}

DIL_TEST(Ctl1123e, combo_gone_on_activated)
{
    S s(opts());
    s.frames(2);
    s.tap("ComboBox");
    s.frames(5);
    s.advance(300);
    tap_popup_row(s, 1, 3);
    s.frames(3);
    COMPARE(s->showCo(), false);
    after_gone(s, "combo");
}

DIL_TEST(Ctl1123e, dialog_gone_on_accepted)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openDlg);
    s.frames(5);
    s.advance(400);
    s.key(K::Key_Return);
    s.frames(3);
    COMPARE(s->showDlg(), false);
    after_gone(s, "dialog");
}

DIL_TEST(Ctl1123e, menu_gone_on_triggered)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(5);
    s.advance(300);
    tap_popup_row(s, 0, 2);
    s.frames(3);
    COMPARE(s->showMenu(), false);
    after_gone(s, "menu");
}

DIL_TEST(Ctl1123e, swipe_to_delete)
{
    S s(opts());
    s.frames(2);
    // Swipe row 1 left to show Delete, tap it.
    const dil::Rect r = s.find("SwipeDelegate:nth(1)").rect();
    s.swipe_at(r.x + r.w * 0.8f, r.y + r.h / 2, -r.w * 0.7f, 0, 300);
    s.frames(5);
    s.advance(500);
    s.tap("Button{text='Delete'}");
    s.frames(5);
    s.advance(500);
    printf("swipe delete: removed %d n %d\n", s->removed(), s->n());
    COMPARE(s->removed(), 1);
    COMPARE(s->n(), 4);
    // The row now at index 1 (formerly "Row 2" by position) must not be left open.
    for (int i = 0; i < 4; ++i) {
        const dil::Rect ri = s.find("SwipeDelegate:nth(" + std::to_string(i) + ")").rect();
        printf("row%d at %.0f,%.0f %.0fx%.0f\n", i, ri.x, ri.y, ri.w, ri.h);
    }
    after_gone(s, "swipe");
}

} // namespace fightgone

namespace fight2 {
using P = ui::Review1123eFight2;
using S = Screen<P>;

DIL_TEST(Ctl1123e, sliders_kept_together)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#a").rect();
    s.press(1, r.x + 2, r.y + r.h / 2, M::Mouse);
    for (int i = 1; i <= 10; ++i) s.move(1, r.x + 2 + r.w * 0.037f * i, r.y + r.h / 2, M::Mouse);
    printf("pair mid-drag: a %.2f/%.3f b %.2f/%.3f\n", s->aValue(), s->aPos(), s->bValue(), s->bPos());
    s.release(1, r.x + 2 + r.w * 0.37f, r.y + r.h / 2, M::Mouse);
    s.frames(3);
    printf("pair released: a %.2f/%.3f b %.2f/%.3f\n", s->aValue(), s->aPos(), s->bValue(), s->bPos());
    COMPARE(s->aValue(), s->bValue());
    VERIFY(std::abs(s->aPos() - s->aValue() / 100.0) < 0.01);
    VERIFY(std::abs(s->bPos() - s->bValue() / 100.0) < 0.01);
}

DIL_TEST(Ctl1123e, editable_combo_adds_typed)
{
    S s(opts());
    s.frames(2);
    s.tap("#ec");
    s.frames(2);
    if (dil::popup_any_open()) { s.key(K::Key_Escape); s.frames(3); }
    s.key(K::Key_A, K::ControlModifier);
    s.type("Plum");
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(100);
    s.frames(3);
    printf("editable: index %d count %d edit '%s' current '%s'\n", s->ecIndex(), s->ecCount(), s->ecEdit().c_str(), s->ecText().c_str());
    COMPARE(s->ecCount(), 3);
    COMPARE(s->ecIndex(), 2);            // expected: the row just added is made current
    COMPARE(s->ecEdit(), std::string("Plum"));
    COMPARE(s->ecText(), std::string("Plum"));
}

DIL_TEST(Ctl1123e, chat_send_clears)
{
    S s(opts());
    s.frames(2);
    s.tap("#chat");
    s.frames(2);
    s.type("hello");
    s.key(K::Key_Return);
    s.frames(3);
    printf("chat: '%s' cursor %d sent %d focus %d\n", s->chatText().c_str(), s->chatCursor(), s->sentCount(), (int)s->chatFocus());
    COMPARE(s->chatText(), std::string(""));
    COMPARE(s->chatCursor(), 0);
    COMPARE(s->sentCount(), 1);
    VERIFY(s->chatFocus());
    s.type("again");
    s.key(K::Key_Return);
    s.frames(3);
    printf("chat 2: '%s' cursor %d sent %d\n", s->chatText().c_str(), s->chatCursor(), s->sentCount());
    COMPARE(s->chatText(), std::string(""));
    COMPARE(s->sentCount(), 2);
    // Ctrl+Z after a send: what does it bring back? (expected: setText clears the undo stack.)
    s.key(K::Key_Z, K::ControlModifier);
    s.frames(2);
    printf("chat after undo: '%s'\n", s->chatText().c_str());
}

DIL_TEST(Ctl1123e, phone_format)
{
    S s(opts());
    s.frames(2);
    s.tap("#ph");
    s.frames(2);
    s.type("1234567");
    s.frames(2);
    printf("phone: '%s' cursor %d\n", s->phText().c_str(), s->phCursor());
    COMPARE(s->phText(), std::string("123-4567"));
    COMPARE(s->phCursor(), 8);
    s.key(K::Key_Backspace);
    s.key(K::Key_Backspace);
    s.key(K::Key_Backspace);
    s.key(K::Key_Backspace);
    s.frames(2);
    printf("phone after 4 BS: '%s' cursor %d\n", s->phText().c_str(), s->phCursor());
    s.key(K::Key_Backspace);
    s.frames(2);
    printf("phone after 5 BS: '%s' cursor %d\n", s->phText().c_str(), s->phCursor());
}

DIL_TEST(Ctl1123e, swipeview_refuses_page)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_svTo(c, 1); });
    s.advance(600);
    s.settle();
    printf("sv at 1: index %d pos %.3f\n", s->svIndex(), s->svPos());
    const dil::Rect r = s.find("#sv").rect();
    s.swipe_at(r.x + r.w * 0.8f, r.y + r.h / 2, -r.w * 0.6f, 0, 250);
    s.frames(3);
    s.advance(800);
    s.settle();
    printf("sv after swipe: index %d pos %.3f\n", s->svIndex(), s->svPos());
    COMPARE(s->svIndex(), 1);
    VERIFY(std::abs(s->svPos() - 1.0) < 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_svTo(c, 2); });
    s.advance(800);
    s.settle();
    printf("sv after write 2: index %d pos %.3f\n", s->svIndex(), s->svPos());
    COMPARE(s->svIndex(), 1);
    VERIFY(std::abs(s->svPos() - 1.0) < 0.01);
}

DIL_TEST(Ctl1123e, spin_grows_range)
{
    S s(opts());
    s.frames(2);
    s.tap("#grow");
    s.frames(2);
    for (int i = 0; i < 6; ++i) { s.key(K::Key_Up); s.frames(1); }
    s.frames(2);
    printf("grow: value %d to %d; SpinBox{to=9} found %d, to=3 found %d\n", s->growValue(), s->growTo(), (int)(s.find("SpinBox{to=9}").item() != nullptr), (int)(s.find("SpinBox{to=3}").item() != nullptr)); s.frames(3); printf("grow later: to %d\n", s->growTo());
    COMPARE(s->growValue(), 6);
    COMPARE(s->growTo(), 9);
}

DIL_TEST(Ctl1123e, spin_fought_while_held)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#hold").rect();
    // Up is at the right end in most styles.
    const float ux = r.x + r.w - 10, uy = r.y + r.h / 2;
    s.press(1, ux, uy, M::Mouse);
    for (int i = 0; i < 30; ++i) s.advance(50);
    printf("hold mid: value %d text '%s'\n", s->holdValue(), s->holdText().c_str());
    s.release(1, ux, uy, M::Mouse);
    s.frames(3);
    printf("hold: value %d text '%s'\n", s->holdValue(), s->holdText().c_str());
    COMPARE(s->holdValue(), 10);
    COMPARE(s->holdText(), std::string("10"));
}

DIL_TEST(Ctl1123e, combo_model_swapped_on_index)
{
    S s(opts());
    s.frames(2);
    s.tap("#cm");
    s.frames(3);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(300);
    printf("cm: index %d text '%s' open %d\n", s->cmIndex(), s->cmText().c_str(), (int)s->cmOpen());
    VERIFY(s->cmIndex() >= 0 && s->cmIndex() < 2);
    VERIFY(!s->cmOpen());
}

DIL_TEST(Ctl1123e, menu_item_unchecks_itself)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(5);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(5);
    printf("mi: checked %d menu visible %d\n", (int)s->miChecked(), (int)s->menuVisible());
    VERIFY(!s->miChecked());
}

DIL_TEST(Ctl1123e, drawer_reopens_once)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openDrawer);
    s.advance(600);
    s.settle();
    s.key(K::Key_Escape);
    s.frames(3);
    s.advance(800);
    s.settle();
    printf("drawer after Esc: dc %d open %d pos %.3f\n", s->dc(), (int)s->drOpen(), s->drPos());
    COMPARE(s->dc(), 1);
    VERIFY(s->drOpen());
    VERIFY(s->drPos() > 0.99);
    s.key(K::Key_Escape);
    s.frames(3);
    s.advance(800);
    s.settle();
    printf("drawer after 2nd Esc: dc %d open %d pos %.3f\n", s->dc(), (int)s->drOpen(), s->drPos());
    COMPARE(s->dc(), 2);
    VERIFY(!s->drOpen());
}

DIL_TEST(Ctl1123e, list_rows_remove_themselves)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#lv").rect();
    for (int k = 0; k < 3; ++k) {
        s.tap(r.x + r.w / 2, r.y + 48 * 1.5f);
        s.frames(3);
        printf("lv: count %d current %d\n", s->lvCount(), s->lvIndex());
    }
    COMPARE(s->lvCount(), 2);
    VERIFY(s->lvIndex() < s->lvCount());
}

} // namespace fight2

namespace fight3 {
using P = ui::Review1123eFight3;
using S = Screen<P>;

DIL_TEST(Ctl1123e, inline_rename_return)
{
    S s(opts());
    s.frames(2);
    s.tap("#startEdit");
    s.frames(3);
    s.type("New");
    s.key(K::Key_Return);
    s.frames(5);
    printf("rename Return: editing %d name '%s' commits %d\n", (int)s->editing(), s->name().c_str(), s->commits());
    VERIFY(!s->editing());
    COMPARE(s->name(), std::string("OldNew"));
    COMPARE(s->commits(), 1);
    // Keys go on working: Tab then Space presses something.
    s.key(K::Key_Tab);
    s.frames(2);
    const int before = s->taps();
    s.tap("#after");
    s.frames(2);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, inline_rename_tab_away)
{
    S s(opts());
    s.frames(2);
    s.tap("#startEdit");
    s.frames(3);
    s.type("Other");
    s.key(K::Key_Tab);
    s.frames(5);
    s.tap("#after");
    s.frames(3);
    printf("rename click-away: editing %d name '%s' commits %d taps %d\n", (int)s->editing(), s->name().c_str(), s->commits(), s->taps());
    VERIFY(!s->editing());
    COMPARE(s->name(), std::string("OldOther"));
    COMPARE(s->commits(), 1);
    COMPARE(s->taps(), 1);
}

DIL_TEST(Ctl1123e, menu_opens_dialog)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(5);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(400);
    printf("menu->dialog: menu %d ask %d\n", (int)s->menuVisible(), (int)s->askOpen());
    VERIFY(!s->menuVisible());
    VERIFY(s->askOpen());
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(400);
    printf("after Return: ask %d asked %d\n", (int)s->askOpen(), s->asked());
    COMPARE(s->asked(), 1);
    VERIFY(!s->askOpen());
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(Ctl1123e, menuitem_and_swipedelegate_pressed)
{
    S s(opts());
    s.frames(2);
    s.tap("#sd");
    s.frames(2);
    printf("sd pressed %d\n", s->sdp());
    COMPARE(s->sdp(), 1);
    s.call(&P::fn_openMenu);
    s.frames(5);
    s.advance(300);
    tap_popup_row(s, 1, 2);
    s.frames(3);
    printf("menu item pressed %d\n", s->mip());
    COMPARE(s->mip(), 1);
}

DIL_TEST(Ctl1123e, chained_dialogs)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openD1);
    s.frames(5);
    s.advance(400);
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(400);
    printf("chain: d1 %d d2 %d\n", (int)s->d1Open(), (int)s->d2Open());
    VERIFY(!s->d1Open());
    VERIFY(s->d2Open());
    s.key(K::Key_Escape);
    s.frames(5);
    s.advance(400);
    printf("chain after Esc: d1 %d d2 %d second %d any %d\n", (int)s->d1Open(), (int)s->d2Open(), s->second(), (int)dil::popup_any_open());
    VERIFY(!s->d2Open());
    COMPARE(s->second(), -1);
    VERIFY(!dil::popup_any_open());
    const int before = s->taps();
    s.tap("#after");
    s.frames(2);
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123e, tab_removes_itself)
{
    S s(opts());
    s.frames(2);
    s.tap("text:'Gone'");
    s.frames(5);
    s.advance(400);
    printf("tab gone: index %d count %d\n", s->tbIndex(), s->tbCount());
    COMPARE(s->tbCount(), 2);
    VERIFY(s->tbIndex() >= 0 && s->tbIndex() < 2);
    s.tap("text:'One'");
    s.frames(3);
    printf("tab after One: index %d\n", s->tbIndex());
    COMPARE(s->tbIndex(), 1);
}

DIL_TEST(Ctl1123e, combo_model_emptied_on_activated)
{
    S s(opts());
    s.frames(2);
    s.tap("#co");
    s.frames(3);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(5);
    s.advance(300);
    printf("emptied: index %d text '%s' open %d\n", s->coIndex(), s->coText().c_str(), (int)s->coOpen());
    COMPARE(s->coIndex(), -1);
    COMPARE(s->coText(), std::string(""));
    VERIFY(!s->coOpen());
    s.tap("#co");
    s.frames(3);
    s.advance(300);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.key(K::Key_Escape);
    s.frames(3);
    printf("emptied, opened again: index %d open %d\n", s->coIndex(), (int)s->coOpen());
    COMPARE(s->coIndex(), -1);
}

DIL_TEST(Ctl1123e, list_model_replaced_in_click)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#lv").rect();
    s.tap(r.x + r.w / 2, r.y + 48 * 2.5f);
    s.frames(5);
    printf("lv replaced: count %d current %d\n", s->lvCount(), s->lvIndex());
    COMPARE(s->lvCount(), 2);
    VERIFY(s->lvIndex() < 2);
    s.tap(r.x + r.w / 2, r.y + 48 * 0.5f);
    s.frames(5);
    printf("lv replaced again: count %d current %d\n", s->lvCount(), s->lvIndex());
    COMPARE(s->lvIndex(), 0);
}

} // namespace fight3

namespace held {
using P = ui::Review1123eHolder;
using S = Screen<P>;

DIL_TEST(Ctl1123e, holder_writes_given_instance_property)
{
    S s(opts());
    s.frames(2);
    COMPARE(s->seenLim(), 3);
    COMPARE(s->seenCount(), 1);
    s.call(&P::fn_grow);
    s.frames(2);
    s.call(&P::fn_add);
    s.frames(2);
    printf("held: lim %d count %d\n", s->seenLim(), s->seenCount());
    COMPARE(s->seenLim(), 9);
    COMPARE(s->seenCount(), 2);
}

} // namespace held

} // namespace r1123e