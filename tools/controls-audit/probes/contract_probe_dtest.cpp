// Prints the signals the controls of contract-probe.dil fire for a click, a
// tap, a key and a written value, and whether a screen's binding still reaches
// a control after the user changed it. It asserts nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil contract-probe.dil -Cpp contract_probe_dtest.cpp [-Style neu]
#include "contract-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::ContractProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M = dil::PointerDevice::Mouse;
static const dil::PointerDevice T = dil::PointerDevice::Touch;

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
struct Pt { float x, y; };
Pt mid(S& s, const char* sel)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
}
Pt at(S& s, const char* sel, float fx, float fy = 0.5f)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * fx, r.y + r.h * fy};
}
void out(S& s, const char* what)
{
    s.frames(3);
    printf("PROBE %-34s %s\n", what, s->log().c_str());
    CALL(fn_clearLog(c));
}
void quiet(S& s)
{
    s.frames(3);
    CALL(fn_clearLog(c));
}
void click(S& s, Pt p, dil::PointerDevice d = M)
{
    if (d == M)
        s.hover(p.x, p.y);
    s.press(1, p.x, p.y, d);
    s.release(1, p.x, p.y, d);
    s.frames(3);
}
void focus(S& s, int n)
{
    CALL(fn_focusOn(c, n));
    s.frames(2);
}
void settle(S& s) { s.advance(600); s.frames(3); }
} // namespace

DIL_TEST(Contract, button_signals)
{
    S s(opts());
    s.frames(5);
    Pt b = mid(s, "#b");
    click(s, b, M);
    out(s, "Button, mouse click:");
    settle(s);
    click(s, b, T);
    out(s, "Button, finger tap:");
    settle(s);
    focus(s, 0);
    s.key(K::Key_Space);
    out(s, "Button, Space:");
    s.key(K::Key_Return);
    out(s, "Button, Return:");
    settle(s);
    click(s, b, M);
    click(s, b, M);
    out(s, "Button, two quick mouse clicks:");
    settle(s);
    s.hover(b.x, b.y);
    s.press(1, b.x, b.y, M);
    s.advance(1200);
    s.frames(2);
    out(s, "Button, held 1.2 s:");
    s.release(1, b.x, b.y, M);
    out(s, "  ...then let go:");
    s.press(1, b.x, b.y, M);
    s.move(1, b.x, b.y + 200.0f, M);
    out(s, "Button, pressed, dragged off:");
    s.move(1, b.x, b.y, M);
    out(s, "  ...dragged back on:");
    s.release(1, b.x, b.y, M);
    out(s, "  ...let go over it:");
    s.press(1, b.x, b.y, M);
    s.move(1, b.x, b.y + 200.0f, M);
    s.release(1, b.x, b.y + 200.0f, M);
    out(s, "Button, pressed, let go outside:");
    s.press(1, b.x, b.y, T);
    s.move(1, b.x, b.y + 200.0f, T);
    out(s, "Button, finger down, slid off:");
    s.move(1, b.x, b.y, T);
    s.release(1, b.x, b.y, T);
    out(s, "  ...slid back, lifted:");
    CALL(fn_callClicks(c));
    out(s, "click() on Button/Box/Switch/Row:");

    Pt d = mid(s, "#db");
    s.hover(d.x, d.y);
    s.press(1, d.x, d.y, M);
    s.advance(100);
    s.release(1, d.x, d.y, M);
    out(s, "DelayButton, short click:");
    settle(s);
    s.press(1, d.x, d.y, M);
    s.advance(700);
    s.frames(3);
    out(s, "DelayButton, held past its delay:");
    s.release(1, d.x, d.y, M);
    out(s, "  ...then let go:");
    settle(s);
    focus(s, 18);
    s.key_down(K::Key_Space);
    s.advance(700);
    s.frames(3);
    s.key_up(K::Key_Space);
    out(s, "DelayButton, Space held, let go:");

    Pt i = mid(s, "#idel");
    click(s, i, M);
    out(s, "ItemDelegate, mouse click:");
    settle(s);
    click(s, i, M);
    click(s, i, M);
    out(s, "ItemDelegate, two quick clicks:");
}

DIL_TEST(Contract, checkable_signals)
{
    S s(opts());
    s.frames(5);
    const char* ids[]   = {"#pb", "#tb", "#cb", "#sw", "#r2", "#cd"};
    const char* names[] = {"Button checkable", "Button bound", "CheckBox", "Switch", "RadioButton R2", "CheckDelegate"};
    const int   foc[]   = {15, -1, 1, 2, 3, 13};
    for (int k = 0; k < 6; ++k)
    {
        char label[96];
        Pt   p = at(s, ids[k], 0.2f);
        if (k == 3)
            p = at(s, ids[k], 0.12f);
        click(s, p, M);
        snprintf(label, sizeof label, "%s, mouse click:", names[k]);
        out(s, label);
        settle(s);
        quiet(s);
        if (k == 4)
        {
            click(s, p, M);
            out(s, "  ...clicked again while checked:");
            settle(s);
        }
        if (foc[k] >= 0)
        {
            focus(s, foc[k]);
            quiet(s);
            s.key(K::Key_Space);
            snprintf(label, sizeof label, "%s, Space:", names[k]);
            out(s, label);
            settle(s);
            s.key(K::Key_Return);
            snprintf(label, sizeof label, "%s, Return:", names[k]);
            out(s, label);
            settle(s);
        }
        quiet(s);
    }
    // The switch's thumb dragged across, not clicked.
    dil::Rect r = s.find("#sw").rect();
    float     y = r.y + r.h * 0.5f;
    bool      before = s->cSwitch();
    s.press(1, r.x + 10.0f, y, M);
    for (int i = 1; i <= 6; ++i)
        s.move(1, r.x + 10.0f + 10.0f * i, y, M);
    s.release(1, r.x + 70.0f, y, M);
    s.frames(3);
    settle(s);
    printf("PROBE   (switch was %d before the drag)\n", (int)before);
    out(s, "Switch, thumb dragged right:");

    CALL(fn_writeBools(c, true));
    out(s, "checked written true:");
    CALL(fn_writeBools(c, true));
    out(s, "checked written true again:");
    CALL(fn_writeBools(c, false));
    out(s, "checked written false:");
    CALL(fn_callToggles(c));
    out(s, "toggle() on Check/Box/Switch:");
    printf("PROBE   radio after all that: R1=%d R2=%d\n", (int)s->cRadio1(), (int)s->cRadio());
}

DIL_TEST(Contract, value_signals)
{
    S s(opts());
    s.frames(5);
    dil::Rect r = s.find("#sl").rect();
    float     y = r.y + r.h * 0.5f;
    s.press(1, r.x + r.w * 0.5f, y, M);
    out(s, "Slider, pressed at the middle:");
    s.move(1, r.x + r.w * 0.52f, y, M);
    out(s, "  ...moved 2% (same step):");
    s.move(1, r.x + r.w * 0.7f, y, M);
    out(s, "  ...moved to 70%:");
    s.release(1, r.x + r.w * 0.7f, y, M);
    out(s, "  ...released:");
    focus(s, 4);
    quiet(s);
    s.key(K::Key_Right);
    out(s, "Slider, Right:");
    s.key(K::Key_End);
    out(s, "Slider, End:");
    s.key(K::Key_Right);
    out(s, "Slider, Right at the end:");
    s.wheel(r.x + r.w * 0.5f, y, 0, -3);
    out(s, "Slider, one wheel notch:");

    dil::Rect q = s.find("#rs").rect();
    float     qy = q.y + q.h * 0.5f;
    s.press(1, q.x + q.w * 0.2f, qy, M);
    s.move(1, q.x + q.w * 0.4f, qy, M);
    s.release(1, q.x + q.w * 0.4f, qy, M);
    out(s, "RangeSlider, first dragged to 40%:");
    focus(s, 12);
    s.key(K::Key_Right);
    out(s, "RangeSlider, Right:");

    dil::Rect d = s.find("#dl").rect();
    s.press(1, d.x + d.w * 0.5f, d.y + 8.0f, M);
    s.move(1, d.x + d.w * 0.5f + 20.0f, d.y + 10.0f, M);
    s.release(1, d.x + d.w * 0.5f + 20.0f, d.y + 10.0f, M);
    out(s, "Dial, dragged:");
    focus(s, 11);
    s.key(K::Key_Up);
    out(s, "Dial, Up:");

    dil::Rect sp = s.find("#spin").rect();
    Pt        up = {sp.x + sp.w - 12.0f, sp.y + sp.h * 0.5f};
    click(s, up, M);
    out(s, "SpinBox, click near its right end:");
    Pt dn = {sp.x + 12.0f, sp.y + sp.h * 0.5f};
    click(s, dn, M);
    out(s, "SpinBox, click near its left end:");
    focus(s, 5);
    quiet(s);
    s.key(K::Key_Up);
    out(s, "SpinBox, Up:");
    s.wheel(sp.x + sp.w * 0.5f, sp.y + sp.h * 0.5f, 0, -3);
    out(s, "SpinBox, one wheel notch:");

    CALL(fn_writeValues(c, 40));
    out(s, "value written 40:");
    CALL(fn_writeValues(c, 40));
    out(s, "value written 40 again:");
    CALL(fn_callSteps(c));
    out(s, "increase()/step() called:");
    CALL(fn_writeValues(c, 500));
    out(s, "value written 500 (past the end):");
    printf("PROBE   held after 500: slider %g dial %g low %g spin %d hour %d\n", (double)s->cSlider(), (double)s->cDial(),
           (double)s->cLow(), (int)s->cSpin(), (int)s->cHour());
}

DIL_TEST(Contract, index_signals)
{
    S s(opts());
    s.frames(5);
    click(s, mid(s, "#combo"), M);
    settle(s);
    out(s, "ComboBox, clicked open:");
    s.key(K::Key_Down);
    out(s, "  ...Down in the list:");
    s.key(K::Key_Return);
    settle(s);
    out(s, "  ...Return:");
    printf("PROBE   combo open=%d index=%d\n", (int)s->comboOpen(), (int)s->cCombo());
    focus(s, 6);
    quiet(s);
    s.key(K::Key_Down);
    out(s, "ComboBox closed, Down:");
    dil::Rect cr = s.find("#combo").rect();
    s.wheel(cr.x + cr.w * 0.5f, cr.y + cr.h * 0.5f, 0, -3);
    out(s, "ComboBox closed, wheel notch:");
    click(s, mid(s, "#combo"), M);
    settle(s);
    quiet(s);
    s.key(K::Key_Return);
    settle(s);
    out(s, "ComboBox, opened, Return on the row it had:");
    s.key(K::Key_Escape);
    settle(s);
    quiet(s);

    click(s, at(s, "#tabs", 0.5f), M);
    settle(s);
    out(s, "TabBar, second tab clicked:");
    click(s, at(s, "#tabs", 0.5f), M);
    settle(s);
    out(s, "  ...clicked again:");
    focus(s, 7);
    quiet(s);
    s.key(K::Key_Right);
    settle(s);
    out(s, "TabBar, Right:");

    click(s, at(s, "#seg", 0.5f), M);
    settle(s);
    out(s, "SegmentedButton, middle clicked:");
    click(s, at(s, "#seg", 0.5f), M);
    settle(s);
    out(s, "  ...clicked again:");
    focus(s, 8);
    quiet(s);
    s.key(K::Key_Right);
    settle(s);
    out(s, "SegmentedButton, Right:");

    click(s, at(s, "#nav", 0.5f), M);
    settle(s);
    out(s, "NavigationBar, middle clicked:");
    click(s, at(s, "#nav", 0.5f), M);
    settle(s);
    out(s, "  ...clicked again:");

    dil::Rect dr = s.find("#dots").rect();
    click(s, {dr.x + dr.w - 6.0f, dr.y + dr.h * 0.5f}, M);
    settle(s);
    out(s, "PageIndicator, last dot clicked:");
    click(s, {dr.x + dr.w - 6.0f, dr.y + dr.h * 0.5f}, M);
    settle(s);
    out(s, "  ...clicked again:");

    focus(s, 9);
    quiet(s);
    s.key(K::Key_Down);
    settle(s);
    out(s, "Tumbler, Down:");
    dil::Rect tr = s.find("#tum").rect();
    s.wheel(tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f, 0, -3);
    settle(s);
    out(s, "Tumbler, wheel notch:");
    s.swipe_at(tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f, 0.0f, -40.0f, 200);
    settle(s);
    settle(s);
    out(s, "Tumbler, finger flick up:");

    dil::Rect pr = s.find("#pages").rect();
    s.swipe_at(pr.x + pr.w * 0.8f, pr.y + pr.h * 0.5f, -180.0f, 0.0f, 150);
    settle(s);
    settle(s);
    out(s, "SwipeView, swiped to the next:");

    CALL(fn_writeIndexes(c, 0));
    settle(s);
    out(s, "index written 0:");
    CALL(fn_writeIndexes(c, 2));
    settle(s);
    out(s, "index written 2:");
    CALL(fn_writeIndexes(c, 2));
    settle(s);
    out(s, "index written 2 again:");
}

DIL_TEST(Contract, text_and_menu_signals)
{
    S s(opts());
    s.frames(5);
    click(s, at(s, "#tf", 0.9f), M);
    quiet(s);
    s.type("d");
    out(s, "TextField, a letter typed:");
    s.key(K::Key_Backspace);
    out(s, "TextField, Backspace:");
    s.key(K::Key_Return);
    out(s, "TextField, Return:");
    s.key(K::Key_Tab);
    out(s, "TextField, Tab away:");
    CALL(fn_writeText(c, "xyz"));
    out(s, "text written:");
    CALL(fn_writeText(c, "xyz"));
    out(s, "text written again, the same:");

    CALL(fn_openMenu(c));
    settle(s);
    out(s, "Menu, open():");
    click(s, mid(s, "#mi"), M);
    settle(s);
    out(s, "Menu, checkable item clicked:");
    printf("PROBE   menu open=%d item checked=%d\n", (int)s->menuOpen(), (int)s->cMenu());
    CALL(fn_openMenu(c));
    settle(s);
    quiet(s);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    settle(s);
    out(s, "Menu, Down Down Return:");
    CALL(fn_openMenu(c));
    settle(s);
    quiet(s);
    s.key(K::Key_Escape);
    settle(s);
    out(s, "Menu, Escape:");
    CALL(fn_openMenu(c));
    settle(s);
    quiet(s);
    click(s, {880.0f, 880.0f}, M);
    settle(s);
    out(s, "Menu, click outside:");

    CALL(fn_writeValues(c, 11));
    out(s, "TimePicker, hour written:");
}

// A control bound to a property of the screen, changed by the user, then the
// property written: does the control still follow?
DIL_TEST(Contract, bindings_after_the_user)
{
    S s(opts());
    s.frames(5);
    click(s, at(s, "#tb", 0.5f), M);
    click(s, at(s, "#cb", 0.2f), M);
    click(s, at(s, "#sw", 0.12f), M);
    click(s, at(s, "#r2", 0.2f), M);
    click(s, at(s, "#cd", 0.2f), M);
    CALL(fn_openMenu(c));
    settle(s);
    click(s, mid(s, "#mi"), M);
    settle(s);
    printf("PROBE bound bools, each clicked once: button %d box %d switch %d radio %d row %d menu item %d (screen's are all 0)\n",
           (int)s->cButton(), (int)s->cCheck(), (int)s->cSwitch(), (int)s->cRadio(), (int)s->cDelegate(), (int)s->cMenu());
    CALL(fn_setBools(c, true));
    s.frames(3);
    CALL(fn_setBools(c, false));
    settle(s);
    printf("PROBE   screen's written true, then false: button %d box %d switch %d radio %d row %d menu item %d (0 = still bound)\n",
           (int)s->cButton(), (int)s->cCheck(), (int)s->cSwitch(), (int)s->cRadio(), (int)s->cDelegate(), (int)s->cMenu());

    focus(s, 4);
    s.key(K::Key_Right);
    focus(s, 11);
    s.key(K::Key_Up);
    focus(s, 12);
    s.key(K::Key_Right);
    focus(s, 5);
    s.key(K::Key_Up);
    s.frames(3);
    printf("PROBE bound values after a key each: slider %g dial %g low %g spin %d (screen's: 20 20 20 5)\n",
           (double)s->cSlider(), (double)s->cDial(), (double)s->cLow(), (int)s->cSpin());
    CALL(fn_setValues(c, 60));
    settle(s);
    printf("PROBE   screen's written 60: slider %g dial %g low %g spin %d hour(never touched) %d\n", (double)s->cSlider(),
           (double)s->cDial(), (double)s->cLow(), (int)s->cSpin(), (int)s->cHour());

    focus(s, 6);
    s.key(K::Key_Down);
    click(s, at(s, "#tabs", 0.5f), M);
    click(s, at(s, "#seg", 0.5f), M);
    click(s, at(s, "#nav", 0.5f), M);
    focus(s, 9);
    s.key(K::Key_Down);
    dil::Rect pr = s.find("#pages").rect();
    s.swipe_at(pr.x + pr.w * 0.8f, pr.y + pr.h * 0.5f, -180.0f, 0.0f, 150);
    dil::Rect dr = s.find("#dots").rect();
    click(s, {dr.x + dr.w * 0.5f, dr.y + dr.h * 0.5f}, M);
    settle(s);
    settle(s);
    printf("PROBE bound indexes after the user chose 1: combo %d tabs %d seg %d nav %d tumbler %d pages %d dots %d\n",
           (int)s->cCombo(), (int)s->cTabs(), (int)s->cSeg(), (int)s->cNav(), (int)s->cTumbler(), (int)s->cPages(),
           (int)s->cDots());
    CALL(fn_setIndexes(c, 2));
    settle(s);
    settle(s);
    printf("PROBE   screen's written 2: combo %d tabs %d seg %d nav %d tumbler %d pages %d dots %d\n", (int)s->cCombo(),
           (int)s->cTabs(), (int)s->cSeg(), (int)s->cNav(), (int)s->cTumbler(), (int)s->cPages(), (int)s->cDots());

    click(s, at(s, "#tf", 0.9f), M);
    s.type("d");
    s.frames(2);
    printf("PROBE bound text after a letter: '%s'\n", s->cField().c_str());
    CALL(fn_setText(c, "xyz"));
    s.frames(3);
    printf("PROBE   screen's written 'xyz': '%s'\n", s->cField().c_str());
}
