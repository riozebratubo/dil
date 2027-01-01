// Prints what the controls of mid-probe.dil are left holding when something
// changes under them mid-press, mid-drag, mid-hover or with a popup open. It
// asserts nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil mid-probe.dil -Cpp mid_probe_dtest.cpp [-Style neu]
#include "mid-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "dil/render/dil_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::MidProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M = dil::PointerDevice::Mouse;

namespace {
dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tools/controls-audit/probes/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
            dil::font::set_default(f, 16.0f);
    }
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
struct Pt { float x, y; };
Pt mid(S& s, const char* sel)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
}
void shot(S& s, const char* name)
{
    if (const char* dir = getenv("DIL_PROBE_SHOTS"))
    {
        char path[512];
        snprintf(path, sizeof path, "%s/%s.png", dir, name);
        s.grab().matches(path);
    }
}
#define CALL(expr) s.call_with([&](P& p, const dil::Ctx& c) { p.expr; })
} // namespace

DIL_TEST(Mid, button_disabled_while_pressed)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#b1");
    s.hover(b.x, b.y);
    s.press(1, b.x, b.y, M);
    printf("PROBE button down: pressed=%d down=%d\n", (int)s->bPressed(), (int)s->bDown());
    CALL(fn_b1Enabled(c, false));
    s.frames(2);
    printf("PROBE  disabled under the finger: pressed=%d down=%d hovered=%d canceled=%d\n", (int)s->bPressed(),
           (int)s->bDown(), (int)s->bHovered(), (int)s->cancels());
    CALL(fn_b1Enabled(c, true));
    s.frames(2);
    printf("PROBE  enabled again, finger still down: pressed=%d hovered=%d\n", (int)s->bPressed(), (int)s->bHovered());
    s.release(1, b.x, b.y, M);
    s.frames(2);
    printf("PROBE  released: clicks=%d released=%d canceled=%d pressed=%d hovered=%d\n", (int)s->clicks(),
           (int)s->releases(), (int)s->cancels(), (int)s->bPressed(), (int)s->bHovered());
}

DIL_TEST(Mid, button_hidden_while_pressed)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#b1");
    s.hover(b.x, b.y);
    s.press(1, b.x, b.y, M);
    CALL(fn_b1Visible(c, false));
    s.frames(2);
    printf("PROBE button hidden under the finger: pressed=%d hovered=%d canceled=%d\n", (int)s->bPressed(),
           (int)s->bHovered(), (int)s->cancels());
    CALL(fn_b1Visible(c, true));
    s.frames(2);
    printf("PROBE  shown again, finger still down: pressed=%d hovered=%d\n", (int)s->bPressed(), (int)s->bHovered());
    s.release(1, b.x, b.y, M);
    s.frames(2);
    printf("PROBE  released: clicks=%d canceled=%d pressed=%d\n", (int)s->clicks(), (int)s->cancels(), (int)s->bPressed());
}

DIL_TEST(Mid, button_moved_from_under_the_pointer)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#b1");
    s.hover(b.x, b.y);
    s.frames(2);
    printf("PROBE button hovered=%d\n", (int)s->bHovered());
    CALL(fn_b1Move(c, 600.0f));
    s.frames(3);
    printf("PROBE  moved 590 dp away, pointer still: hovered=%d\n", (int)s->bHovered());
    CALL(fn_b1Move(c, 10.0f));
    CALL(fn_b1Visible(c, false));
    s.frames(2);
    printf("PROBE  hidden under a still pointer: hovered=%d\n", (int)s->bHovered());
    CALL(fn_b1Visible(c, true));
    s.frames(2);
    printf("PROBE  shown under a still pointer: hovered=%d\n", (int)s->bHovered());
    CALL(fn_b1Enabled(c, false));
    s.frames(2);
    printf("PROBE  disabled under a still pointer: hovered=%d\n", (int)s->bHovered());
    CALL(fn_b1Enabled(c, true));
    s.frames(2);
    printf("PROBE  enabled under a still pointer: hovered=%d\n", (int)s->bHovered());
}

DIL_TEST(Mid, whole_box_disabled_while_pressed)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#b1");
    s.press(1, b.x, b.y, M);
    CALL(fn_box(c, true, false));
    s.frames(2);
    printf("PROBE parent disabled under the finger: pressed=%d canceled=%d\n", (int)s->bPressed(), (int)s->cancels());
    s.release(1, b.x, b.y, M);
    CALL(fn_box(c, true, true));
    s.frames(2);
    printf("PROBE  released, enabled: clicks=%d pressed=%d\n", (int)s->clicks(), (int)s->bPressed());
    s.press(1, b.x, b.y, M);
    CALL(fn_box(c, false, true));
    s.frames(2);
    printf("PROBE parent hidden under the finger: pressed=%d canceled=%d\n", (int)s->bPressed(), (int)s->cancels());
    s.release(1, b.x, b.y, M);
    CALL(fn_box(c, true, true));
    s.frames(2);
    printf("PROBE  released, shown: clicks=%d pressed=%d\n", (int)s->clicks(), (int)s->bPressed());
}

DIL_TEST(Mid, repeat_button_disabled_or_hidden_mid_hold)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#rep");
    s.press(1, b.x, b.y, M);
    s.advance(1000);
    int before = (int)s->repClicks();
    CALL(fn_repEnabled(c, false));
    s.advance(1000);
    printf("PROBE autoRepeat: %d clicks in 1 s, then disabled for 1 s: %d more, pressed=%d\n", before,
           (int)s->repClicks() - before, (int)s->repPressed());
    s.release(1, b.x, b.y, M);
    CALL(fn_repEnabled(c, true));
    s.frames(2);
    int at = (int)s->repClicks();
    s.press(1, b.x, b.y, M);
    s.advance(1000);
    int mid_ = (int)s->repClicks();
    CALL(fn_repVisible(c, false));
    s.advance(1000);
    printf("PROBE autoRepeat: %d clicks in 1 s, then hidden for 1 s: %d more, pressed=%d\n", mid_ - at,
           (int)s->repClicks() - mid_, (int)s->repPressed());
    s.release(1, b.x, b.y, M);
}

DIL_TEST(Mid, a_checkable_that_repeats)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#repChk");
    s.press(1, b.x - 20.0f, b.y, M);
    s.advance(1000);
    printf("PROBE CheckBox autoRepeat held 1 s: toggled %d times, checked=%d\n", (int)s->chkToggles(), (int)s->chkChecked());
    s.release(1, b.x - 20.0f, b.y, M);
    s.frames(2);
    printf("PROBE  released: toggled %d times, checked=%d\n", (int)s->chkToggles(), (int)s->chkChecked());
}

DIL_TEST(Mid, two_fingers_two_buttons)
{
    S s(opts());
    s.frames(3);
    Pt a = mid(s, "#b1");
    Pt b = mid(s, "#b2");
    s.press(1, a.x, a.y);
    s.press(2, b.x, b.y);
    printf("PROBE two fingers: one pressed=%d two pressed=%d\n", (int)s->bPressed(), (int)s->b2Pressed());
    s.release(2, b.x, b.y);
    s.release(1, a.x, a.y);
    s.frames(2);
    printf("PROBE  both lifted: one clicks=%d two clicks=%d\n", (int)s->clicks(), (int)s->b2Clicks());
}

DIL_TEST(Mid, space_held_then_tab)
{
    S s(opts());
    s.frames(3);
    CALL(fn_focusB1(c));
    s.key_down(K::Key_Space);
    printf("PROBE Space down: pressed=%d\n", (int)s->bPressed());
    s.key(K::Key_Tab);
    printf("PROBE  Tab with Space held: one pressed=%d focus=%d canceled=%d\n", (int)s->bPressed(), (int)s->bFocus(),
           (int)s->cancels());
    s.key_up(K::Key_Space);
    s.frames(2);
    printf("PROBE  Space up: one clicks=%d two clicks=%d\n", (int)s->clicks(), (int)s->b2Clicks());
}

DIL_TEST(Mid, space_held_then_disabled)
{
    S s(opts());
    s.frames(3);
    CALL(fn_focusB1(c));
    s.key_down(K::Key_Space);
    CALL(fn_b1Enabled(c, false));
    s.frames(2);
    printf("PROBE Space held, button disabled: pressed=%d focus=%d canceled=%d\n", (int)s->bPressed(), (int)s->bFocus(),
           (int)s->cancels());
    s.key_up(K::Key_Space);
    CALL(fn_b1Enabled(c, true));
    s.frames(2);
    printf("PROBE  Space up, enabled: clicks=%d pressed=%d focus=%d\n", (int)s->clicks(), (int)s->bPressed(), (int)s->bFocus());
}

DIL_TEST(Mid, slider_disabled_or_hidden_mid_drag)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#sl").rect();
    float y = r.y + r.h * 0.5f;
    s.press(1, r.x + r.w * 0.2f, y, M);
    s.move(1, r.x + r.w * 0.5f, y, M);
    printf("PROBE slider dragged to the middle: value=%g pressed=%d\n", (double)s->slValue(), (int)s->slPressed());
    CALL(fn_slEnabled(c, false));
    s.frames(2);
    s.move(1, r.x + r.w * 0.8f, y, M);
    printf("PROBE  disabled, finger goes on to 80%%: value=%g pressed=%d\n", (double)s->slValue(), (int)s->slPressed());
    CALL(fn_slEnabled(c, true));
    s.frames(2);
    s.move(1, r.x + r.w * 0.9f, y, M);
    printf("PROBE  enabled, finger at 90%%: value=%g pressed=%d\n", (double)s->slValue(), (int)s->slPressed());
    s.release(1, r.x + r.w * 0.9f, y, M);
    s.frames(2);
    printf("PROBE  released: value=%g pressed=%d\n", (double)s->slValue(), (int)s->slPressed());

    s.press(1, r.x + r.w * 0.2f, y, M);
    s.move(1, r.x + r.w * 0.5f, y, M);
    CALL(fn_slSet(c, 10.0f));
    s.frames(2);
    printf("PROBE slider mid-drag at 50%%, value written 10: value=%g\n", (double)s->slValue());
    s.move(1, r.x + r.w * 0.52f, y, M);
    printf("PROBE  finger moves on to 52%%: value=%g\n", (double)s->slValue());
    s.release(1, r.x + r.w * 0.52f, y, M);
    s.frames(2);

    dil::Rect q = s.find("#rs").rect();
    float qy = q.y + q.h * 0.5f;
    s.press(1, q.x + q.w * 0.2f, qy, M);
    s.move(1, q.x + q.w * 0.4f, qy, M);
    CALL(fn_rsEnabled(c, false));
    s.frames(2);
    printf("PROBE range slider disabled mid-drag: first=%g pressed=%d\n", (double)s->rsFirst(), (int)s->rsPressed());
    s.release(1, q.x + q.w * 0.4f, qy, M);
    CALL(fn_rsEnabled(c, true));
    s.frames(2);
    printf("PROBE  released, enabled: first=%g pressed=%d\n", (double)s->rsFirst(), (int)s->rsPressed());

    Pt d = mid(s, "#dl");
    dil::Rect dr = s.find("#dl").rect();
    s.press(1, d.x, dr.y + 8.0f, M);
    s.move(1, d.x + 20.0f, dr.y + 10.0f, M);
    CALL(fn_dialEnabled(c, false));
    s.frames(2);
    printf("PROBE dial disabled mid-drag: value=%g pressed=%d\n", (double)s->dialValue(), (int)s->dialPressed());
    s.release(1, d.x + 20.0f, dr.y + 10.0f, M);
    CALL(fn_dialEnabled(c, true));
    s.frames(2);
    printf("PROBE  released, enabled: pressed=%d\n", (int)s->dialPressed());
}

DIL_TEST(Mid, switch_disabled_mid_drag)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#sw").rect();
    float y = r.y + r.h * 0.5f;
    s.press(1, r.x + 14.0f, y, M);
    s.move(1, r.x + 30.0f, y, M);
    s.move(1, r.x + 60.0f, y, M);
    printf("PROBE switch thumb dragged: position=%g checked=%d pressed=%d\n", (double)s->swPos(), (int)s->swChecked(),
           (int)s->swPressed());
    CALL(fn_swEnabled(c, false));
    s.frames(2);
    printf("PROBE  disabled mid-drag: position=%g checked=%d pressed=%d\n", (double)s->swPos(), (int)s->swChecked(),
           (int)s->swPressed());
    s.release(1, r.x + 60.0f, y, M);
    CALL(fn_swEnabled(c, true));
    s.advance(500);
    printf("PROBE  released, enabled: position=%g checked=%d pressed=%d\n", (double)s->swPos(), (int)s->swChecked(),
           (int)s->swPressed());
    // Written while the thumb is held.
    s.press(1, r.x + 14.0f, y, M);
    s.move(1, r.x + 30.0f, y, M);
    CALL(fn_swSet(c, true));
    s.frames(2);
    printf("PROBE switch held, checked written true: position=%g checked=%d\n", (double)s->swPos(), (int)s->swChecked());
    s.release(1, r.x + 30.0f, y, M);
    s.advance(500);
    printf("PROBE  released near the start: position=%g checked=%d\n", (double)s->swPos(), (int)s->swChecked());
}

DIL_TEST(Mid, spin_box_disabled_or_hidden_mid_hold)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#spin").rect();
    // The up button: at the right end in most styles.
    float x = r.x + r.w - 16.0f;
    float y = r.y + r.h * 0.5f;
    s.press(1, x, y, M);
    s.advance(1500);
    int v = (int)s->spinValue();
    printf("PROBE spin box held 1.5 s at its right end: value=%d up.pressed=%d\n", v, (int)s->spinUp());
    CALL(fn_spinEnabled(c, false));
    s.advance(1500);
    printf("PROBE  disabled, held 1.5 s more: value=%d up.pressed=%d\n", (int)s->spinValue(), (int)s->spinUp());
    s.release(1, x, y, M);
    CALL(fn_spinEnabled(c, true));
    s.advance(500);
    printf("PROBE  released, enabled, 0.5 s: value=%d up.pressed=%d\n", (int)s->spinValue(), (int)s->spinUp());
    s.press(1, x, y, M);
    s.advance(1000);
    v = (int)s->spinValue();
    CALL(fn_spinVisible(c, false));
    s.advance(1500);
    printf("PROBE spin box hidden mid-hold: %d then %d after 1.5 s, up.pressed=%d\n", v, (int)s->spinValue(), (int)s->spinUp());
    s.release(1, x, y, M);
    CALL(fn_spinVisible(c, true));
    s.advance(1000);
    printf("PROBE  released, shown, 1 s: value=%d up.pressed=%d\n", (int)s->spinValue(), (int)s->spinUp());
}

DIL_TEST(Mid, delay_button_disabled_mid_hold)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#db");
    s.press(1, b.x, b.y, M);
    s.advance(500);
    printf("PROBE delay button held 0.5 s of 1: progress=%g\n", (double)s->delayProgress());
    CALL(fn_delayEnabled(c, false));
    s.advance(800);
    printf("PROBE  disabled, 0.8 s more: progress=%g activated=%d pressed=%d\n", (double)s->delayProgress(),
           (int)s->delayActs(), (int)s->delayPressed());
    s.release(1, b.x, b.y, M);
    CALL(fn_delayEnabled(c, true));
    s.advance(800);
    printf("PROBE  released, enabled, 0.8 s: progress=%g activated=%d\n", (double)s->delayProgress(), (int)s->delayActs());
}

DIL_TEST(Mid, combo_box_changes_while_open)
{
    {
        S s(opts());
        s.frames(3);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        printf("PROBE combo open=%d highlighted=%d\n", (int)s->comboOpen(), (int)s->comboHi());
        CALL(fn_comboEnabled(c, false));
        s.advance(400);
        printf("PROBE  disabled while open: open=%d\n", (int)s->comboOpen());
        shot(s, "combo-disabled-open");
        s.key(K::Key_Down);
        s.key(K::Key_Return);
        s.advance(400);
        printf("PROBE  Down, Return: open=%d index=%d\n", (int)s->comboOpen(), (int)s->comboIndex());
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        CALL(fn_comboVisible(c, false));
        s.advance(400);
        printf("PROBE combo hidden while open: open=%d\n", (int)s->comboOpen());
        shot(s, "combo-hidden-open");
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        CALL(fn_box(c, false, true));
        s.advance(400);
        printf("PROBE combo's parent hidden while open: open=%d\n", (int)s->comboOpen());
        shot(s, "combo-parent-hidden-open");
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        CALL(fn_empty(c));
        s.advance(400);
        printf("PROBE combo's model emptied while open: open=%d index=%d highlighted=%d text='%s'\n", (int)s->comboOpen(),
               (int)s->comboIndex(), (int)s->comboHi(), s->comboText().c_str());
        shot(s, "combo-emptied-open");
        s.key(K::Key_Down);
        s.key(K::Key_Return);
        s.advance(400);
        printf("PROBE  Down, Return: open=%d index=%d\n", (int)s->comboOpen(), (int)s->comboIndex());
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        CALL(fn_grow(c));
        s.advance(400);
        printf("PROBE combo's model given a new first row while open (was Linus, 2): index=%d text='%s' highlighted=%d\n",
               (int)s->comboIndex(), s->comboText().c_str(), (int)s->comboHi());
    }
    {
        S s(opts());
        s.frames(3);
        s.set_size(900.0f, 900.0f);
        CALL(fn_comboOpenIt(c));
        s.advance(400);
        s.set_size(900.0f, 430.0f);
        s.advance(400);
        printf("PROBE window made 430 high with the combo (at y 380) open: open=%d\n", (int)s->comboOpen());
        shot(s, "combo-window-shrunk");
    }
}

DIL_TEST(Mid, menu_host_hidden_and_window_shrunk)
{
    {
        S s(opts());
        s.frames(3);
        CALL(fn_menuOpenIt(c));
        s.advance(400);
        CALL(fn_menuHostVisible(c, false));
        s.advance(400);
        printf("PROBE menu's parent hidden while open: open=%d\n", (int)s->menuOpen());
        shot(s, "menu-parent-hidden");
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_menuOpenIt(c));
        s.advance(400);
        CALL(fn_box(c, true, false));
        s.advance(400);
        printf("PROBE menu's page disabled while open: open=%d\n", (int)s->menuOpen());
        Pt b = mid(s, "#menuB");
        s.hover(b.x + 10.0f, b.y + 60.0f);
        s.press(1, b.x + 10.0f, b.y + 60.0f, M);
        s.release(1, b.x + 10.0f, b.y + 60.0f, M);
        s.advance(400);
        printf("PROBE  a row clicked: open=%d\n", (int)s->menuOpen());
    }
    {
        S s(opts());
        s.frames(3);
        CALL(fn_menuOpenIt(c));
        s.advance(400);
        s.set_size(400.0f, 420.0f);
        s.advance(400);
        printf("PROBE window made 400x420 with the menu (at 340,380) open: open=%d\n", (int)s->menuOpen());
        shot(s, "menu-window-shrunk");
    }
}

DIL_TEST(Mid, dialog_in_a_small_window)
{
    S s(opts());
    s.frames(3);
    CALL(fn_dlgOpenIt(c));
    s.advance(500);
    printf("PROBE dialog (content 500 wide, 560+ high) in 900x900: %gx%g\n", (double)s->dlgW(), (double)s->dlgH());
    shot(s, "dialog-900");
    s.set_size(360.0f, 400.0f);
    s.advance(500);
    printf("PROBE  window made 360x400: %gx%g open=%d\n", (double)s->dlgW(), (double)s->dlgH(), (int)s->dlgOpen());
    shot(s, "dialog-360x400");
}

DIL_TEST(Mid, text_field_disabled_or_hidden_while_focused)
{
    S s(opts());
    s.frames(3);
    CALL(fn_tfFocusIt(c));
    s.type("d");
    printf("PROBE field focused, typed: '%s' focus=%d\n", s->tfText().c_str(), (int)s->tfFocus());
    CALL(fn_tfEnabled(c, false));
    s.frames(2);
    s.type("e");
    printf("PROBE  disabled, typed e: '%s' focus=%d editingFinished=%d\n", s->tfText().c_str(), (int)s->tfFocus(),
           (int)s->tfFinished());
    CALL(fn_tfEnabled(c, true));
    s.frames(2);
    s.type("f");
    printf("PROBE  enabled, typed f: '%s' focus=%d\n", s->tfText().c_str(), (int)s->tfFocus());
    CALL(fn_tfFocusIt(c));
    CALL(fn_tfVisible(c, false));
    s.frames(2);
    s.type("g");
    printf("PROBE  hidden while focused, typed g: '%s' focus=%d editingFinished=%d\n", s->tfText().c_str(),
           (int)s->tfFocus(), (int)s->tfFinished());
    CALL(fn_tfVisible(c, true));
    CALL(fn_tfFocusIt(c));
    CALL(fn_tfReadOnly(c, true));
    s.type("h");
    s.key(K::Key_Backspace);
    printf("PROBE  read only, typed h and Backspace: '%s'\n", s->tfText().c_str());
    CALL(fn_tfReadOnly(c, false));
    CALL(fn_box(c, false, true));
    s.frames(2);
    s.type("i");
    printf("PROBE  parent hidden while focused, typed i: '%s' focus=%d\n", s->tfText().c_str(), (int)s->tfFocus());
}

DIL_TEST(Mid, wheel_under_a_still_pointer)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#list").rect();
    float x = r.x + r.w * 0.5f, y = r.y + 20.0f;
    s.hover(x, y);
    s.frames(2);
    printf("PROBE pointer on the list's first row: hovered row=%d\n", (int)s->rowHover());
    s.wheel(x, y, 0.0f, -3.0f);
    s.advance(800);
    printf("PROBE  wheel turned, pointer still: hovered row=%d\n", (int)s->rowHover());
    s.press(1, x, y, M);
    s.release(1, x, y, M);
    s.frames(2);
    printf("PROBE  clicked there: row %d\n", (int)s->lastRow());
    s.hover(x + 1.0f, y);
    s.frames(2);
    printf("PROBE  pointer moved 1 dp: hovered row=%d\n", (int)s->rowHover());
}

DIL_TEST(Mid, radio_set_from_code)
{
    S s(opts());
    s.frames(3);
    CALL(fn_rbEnabled(c, false));
    CALL(fn_rbSet(c));
    s.frames(2);
    printf("PROBE disabled radio B checked from code: A=%d B=%d\n", (int)s->raChecked(), (int)s->rbChecked());
    CALL(fn_focusRa(c));
    s.key(K::Key_Right);
    s.frames(2);
    printf("PROBE  focus on A, Right (B disabled, C disabled): A=%d B=%d\n", (int)s->raChecked(), (int)s->rbChecked());
}

DIL_TEST(Mid, tip_host_hidden)
{
    S s(opts());
    s.frames(3);
    Pt b = mid(s, "#tipB");
    s.hover(b.x, b.y);
    s.advance(800);
    shot(s, "tip-shown");
    CALL(fn_tipVisible(c, false));
    s.advance(800);
    printf("PROBE tip's button hidden under the pointer: hovered=%d\n", (int)s->tipHover());
    shot(s, "tip-host-hidden");
}

DIL_TEST(Mid, press_then_a_dialog_opens)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#sl").rect();
    float y = r.y + r.h * 0.5f;
    s.press(1, r.x + r.w * 0.2f, y, M);
    s.move(1, r.x + r.w * 0.5f, y, M);
    CALL(fn_dlgOpenIt(c));
    s.advance(500);
    s.move(1, r.x + r.w * 0.8f, y, M);
    printf("PROBE dialog opened mid-drag, finger on to 80%%: slider value=%g pressed=%d\n", (double)s->slValue(),
           (int)s->slPressed());
    s.release(1, r.x + r.w * 0.8f, y, M);
    s.advance(300);
    printf("PROBE  released (outside the dialog): dialog open=%d slider pressed=%d\n", (int)s->dlgOpen(), (int)s->slPressed());
    Pt b = mid(s, "#b1");
    CALL(fn_dlgCloseIt(c));
    s.advance(500);
    s.press(1, b.x, b.y, M);
    CALL(fn_dlgOpenIt(c));
    s.advance(500);
    printf("PROBE dialog opened with a button held: pressed=%d canceled=%d\n", (int)s->bPressed(), (int)s->cancels());
    s.release(1, b.x, b.y, M);
    s.advance(300);
    printf("PROBE  released: clicks=%d dialog open=%d\n", (int)s->clicks(), (int)s->dlgOpen());
}

DIL_TEST(Mid, keys_with_a_sheet_or_drawer_open)
{
    S s(opts());
    s.frames(3);
    CALL(fn_focusB1(c));
    CALL(fn_sheetOpenIt(c));
    s.advance(600);
    s.key(K::Key_Space);
    s.key(K::Key_Return);
    s.frames(2);
    printf("PROBE sheet open=%d, Space and Return: the button under it clicked %d times, focus=%d\n", (int)s->sheetOpen(),
           (int)s->clicks(), (int)s->bFocus());
    s.key(K::Key_Escape);
    s.advance(600);
    printf("PROBE  Escape: sheet open=%d\n", (int)s->sheetOpen());
    int at = (int)s->clicks();
    CALL(fn_focusB1(c));
    CALL(fn_drawerOpenIt(c));
    s.advance(600);
    s.key(K::Key_Space);
    s.key(K::Key_Return);
    s.frames(2);
    printf("PROBE drawer open=%d, Space and Return: the button under it clicked %d times, focus=%d\n", (int)s->drawerOpen(),
           (int)s->clicks() - at, (int)s->bFocus());
    s.key(K::Key_Tab);
    s.key(K::Key_Space);
    s.frames(2);
    printf("PROBE  Tab, Space: button one clicks=%d two clicks=%d\n", (int)s->clicks() - at, (int)s->b2Clicks());
    s.key(K::Key_Escape);
    s.advance(600);
    printf("PROBE  Escape: drawer open=%d\n", (int)s->drawerOpen());
}

DIL_TEST(Mid, dialog_opened_in_a_small_window)
{
    dil::test::ScreenOptions o = opts();
    o.width  = 360.0f;
    o.height = 400.0f;
    S s(o);
    s.frames(3);
    CALL(fn_dlgOpenIt(c));
    s.advance(500);
    printf("PROBE dialog opened in 360x400: %gx%g\n", (double)s->dlgW(), (double)s->dlgH());
    shot(s, "dialog-opened-360x400");
    s.wheel(180.0f, 200.0f, 0.0f, -3.0f);
    s.advance(500);
    shot(s, "dialog-opened-360x400-wheeled");
    s.set_size(900.0f, 900.0f);
    s.advance(500);
    printf("PROBE  window made 900x900: %gx%g\n", (double)s->dlgW(), (double)s->dlgH());
    shot(s, "dialog-grown-900");
}

DIL_TEST(Mid, opened_written)
{
    S s(opts());
    s.frames(3);
    CALL(fn_dlgSet(c, true));
    s.advance(500);
    printf("PROBE dialog.opened = true: open=%d opened() said %d times\n", (int)s->dlgOpen(), (int)s->dlgOpens());
    shot(s, "opened-written-dialog");
    CALL(fn_dlgSet(c, false));
    s.advance(500);
    printf("PROBE  = false: open=%d closed() said %d times\n", (int)s->dlgOpen(), (int)s->dlgCloses());
    CALL(fn_comboSet(c, true));
    s.advance(400);
    printf("PROBE combo.opened = true: open=%d\n", (int)s->comboOpen());
    CALL(fn_comboSet(c, false));
    s.advance(400);
    printf("PROBE  = false: open=%d\n", (int)s->comboOpen());
    CALL(fn_empty(c));
    CALL(fn_comboSet(c, true));
    s.advance(400);
    printf("PROBE combo with no rows, opened = true: open=%d\n", (int)s->comboOpen());
    CALL(fn_menuSet(c, true));
    s.advance(400);
    printf("PROBE menu.opened = true: open=%d\n", (int)s->menuOpen());
    CALL(fn_menuSet(c, false));
    s.advance(400);
    printf("PROBE  = false: open=%d\n", (int)s->menuOpen());
    CALL(fn_sheetSet(c, true));
    s.advance(800);
    printf("PROBE sheet.opened = true: open=%d aboutToShow said %d times\n", (int)s->sheetOpen(), (int)s->sheetShows());
    CALL(fn_sheetSet(c, false));
    s.advance(800);
    printf("PROBE  = false: open=%d\n", (int)s->sheetOpen());
    CALL(fn_drawerSet(c, true));
    s.advance(800);
    printf("PROBE drawer.opened = true: open=%d position=%g\n", (int)s->drawerOpen(), (double)s->drawerPos());
    CALL(fn_drawerSet(c, false));
    s.advance(800);
    printf("PROBE  = false: open=%d position=%g\n", (int)s->drawerOpen(), (double)s->drawerPos());
    CALL(fn_sheetOpenIt(c));
    s.advance(800);
    printf("PROBE sheet.open(): open=%d\n", (int)s->sheetOpen());
}

DIL_TEST(Mid, activated_said)
{
    S s(opts());
    s.frames(3);
    CALL(fn_tumTo(c, 2));
    CALL(fn_tabTo(c, 2));
    CALL(fn_pageTo(c, 1));
    s.advance(600);
    printf("PROBE written from code: tumbler=%d said %d, tabs=%d said %d, pages=%d said %d\n", (int)s->tumblerIndex(),
           (int)s->tumActs(), (int)s->tabIndex(), (int)s->tabActs(), (int)s->swipeIndex(), (int)s->pageActs());
    CALL(fn_focusTum(c));
    s.key(K::Key_Down);
    s.advance(600);
    dil::Rect t = s.find("#tabs").rect();
    s.tap(t.x + 40.0f, t.y + t.h * 0.5f);
    s.advance(300);
    dil::Rect r = s.find("#pages").rect();
    s.swipe_at(r.x + r.w * 0.8f, r.y + r.h * 0.5f, -r.w * 0.7f, 0.0f);
    s.advance(800);
    printf("PROBE by hand (Down, a tap on tab one, a swipe): tumbler=%d said %d, tabs=%d said %d, pages=%d said %d\n",
           (int)s->tumblerIndex(), (int)s->tumActs(), (int)s->tabIndex(), (int)s->tabActs(), (int)s->swipeIndex(),
           (int)s->pageActs());
    dil::Rect u = s.find("#tum").rect();
    s.swipe_at(u.x + u.w * 0.5f, u.y + u.h * 0.5f, 0.0f, -60.0f);
    s.advance(1500);
    printf("PROBE tumbler flicked: index=%d said %d\n", (int)s->tumblerIndex(), (int)s->tumActs());
}

DIL_TEST(Mid, a_list_inside_a_dialog)
{
    S s(opts());
    s.frames(3);
    CALL(fn_dlgOpenIt(c));
    s.advance(500);
    CALL(fn_dlgComboOpenIt(c));
    s.advance(500);
    printf("PROBE combo in an open dialog, opened: open=%d\n", (int)s->dlgComboOpen());
    CALL(fn_dlgCloseIt(c));
    s.advance(500);
    printf("PROBE  the dialog closed: combo open=%d\n", (int)s->dlgComboOpen());
}
