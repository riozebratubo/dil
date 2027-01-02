// Prints what the controls of pointer-probe.dil do with the right and middle
// mouse buttons, two fingers at once, a pen, and with controls written inside
// or over other things that listen. It asserts nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil pointer-probe.dil -Cpp pointer_probe_dtest.cpp [-Style neu]
#include "pointer-probe.dil.h"

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::PointerProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M  = dil::PointerDevice::Mouse;
static const dil::PointerDevice T  = dil::PointerDevice::Touch;
static const dil::PointerDevice PN = dil::PointerDevice::Stylus;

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
Pt at(S& s, const char* sel, float fx = 0.5f, float fy = 0.5f)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * fx, r.y + r.h * fy};
}
// A mouse button other than the left one, down and up.
void button_down(S& s, Pt p, uint8_t button)
{
    dil::input::press(1, p.x, p.y, s.now(), M, button, 1.0f, s.session());
    s.frame();
}
void button_up(S& s, Pt p, uint8_t button)
{
    dil::input::release(1, p.x, p.y, s.now(), M, button, s.session());
    s.frame();
}
void button_click(S& s, Pt p, uint8_t button)
{
    s.hover(p.x, p.y);
    button_down(s, p, button);
    button_up(s, p, button);
    s.frames(3);
}
void click(S& s, Pt p, dil::PointerDevice d = M)
{
    if (d != T)
        s.hover(p.x, p.y);
    s.press(1, p.x, p.y, d);
    s.release(1, p.x, p.y, d);
    s.frames(3);
}
void settle(S& s) { s.advance(600); s.frames(3); }
void state(S& s, const char* what)
{
    printf("PROBE %-30s A %d box %d switch %d slider %g spin %d combo open %d tabs %d seg %d dial %g field focus %d\n", what,
           (int)s->aClicks(), (int)s->boxOn(), (int)s->swOn(), (double)s->slValue(), (int)s->spinValue(),
           (int)s->comboOpen(), (int)s->tabIndex(), (int)s->segIndex(), (double)s->dialValue(), (int)s->fieldFocus());
}
void other_button(S& s, uint8_t button, const char* name)
{
    button_click(s, at(s, "#a"), button);
    button_click(s, at(s, "#cb", 0.2f), button);
    button_click(s, at(s, "#sw", 0.15f), button);
    button_click(s, at(s, "#sl", 0.8f), button);
    dil::Rect sp = s.find("#spin").rect();
    button_click(s, {sp.x + sp.w - 12.0f, sp.y + sp.h * 0.5f}, button);
    button_click(s, at(s, "#combo"), button);
    settle(s);
    button_click(s, at(s, "#tabs", 0.5f), button);
    button_click(s, at(s, "#seg", 0.5f), button);
    dil::Rect d = s.find("#dl").rect();
    button_click(s, {d.x + d.w * 0.5f, d.y + 8.0f}, button);
    button_click(s, at(s, "#tf"), button);
    button_click(s, at(s, "#row", 0.1f), button);
    settle(s);
    state(s, name);
    printf("PROBE   ...and the row: clicks %d\n", (int)s->rowClicks());
}
} // namespace

DIL_TEST(Pointer, right_and_middle_buttons)
{
    {
        S s(opts());
        s.frames(5);
        state(s, "as it starts:");
        other_button(s, dil::kRightButton, "right button on each:");
    }
    {
        S s(opts());
        s.frames(5);
        other_button(s, dil::kMiddleButton, "middle button on each:");
    }
    {
        S s(opts());
        s.frames(5);
        // Left held on A, the right goes down and up, then the left lifts --
        // sent raw, as no host sends it: every desktop host keeps one point
        // for the mouse and drops a second button pressed meanwhile
        // (feed_pointer in dil_desktop_win32.cpp), so a real window does not
        // lose the click this prints as lost.
        Pt a = at(s, "#a");
        s.hover(a.x, a.y);
        s.press(1, a.x, a.y, M);
        button_down(s, a, dil::kRightButton);
        button_up(s, a, dil::kRightButton);
        printf("PROBE left held on A, right pressed meanwhile (raw: a host drops it): pressed %d clicks %d\n", (int)s->aPressed(), (int)s->aClicks());
        s.release(1, a.x, a.y, M);
        s.frames(3);
        printf("PROBE   ...left let go: pressed %d clicks %d\n", (int)s->aPressed(), (int)s->aClicks());
        // A slider dragged with the right button.
        dil::Rect r = s.find("#sl").rect();
        float     y = r.y + r.h * 0.5f;
        button_down(s, {r.x + r.w * 0.5f, y}, dil::kRightButton);
        s.move(1, r.x + r.w * 0.8f, y, M);
        button_up(s, {r.x + r.w * 0.8f, y}, dil::kRightButton);
        s.frames(3);
        printf("PROBE slider dragged with the right button: %g (was 20)\n", (double)s->slValue());
        CALL(fn_openMenu(c));
        settle(s);
        button_click(s, at(s, "#mi"), dil::kRightButton);
        settle(s);
        printf("PROBE menu item right-clicked: picks %d, menu open %d\n", (int)s->menuPicks(), (int)s->menuOpen());
    }
}

DIL_TEST(Pointer, pen)
{
    S s(opts());
    s.frames(5);
    click(s, at(s, "#a"), PN);
    click(s, at(s, "#cb", 0.2f), PN);
    click(s, at(s, "#sw", 0.15f), PN);
    dil::Rect r = s.find("#sl").rect();
    float     y = r.y + r.h * 0.5f;
    s.press(1, r.x + r.w * 0.2f, y, PN);
    s.move(1, r.x + r.w * 0.5f, y, PN);
    s.move(1, r.x + r.w * 0.8f, y, PN);
    s.release(1, r.x + r.w * 0.8f, y, PN);
    click(s, at(s, "#tf"), PN);
    click(s, at(s, "#tabs", 0.5f), PN);
    settle(s);
    state(s, "a pen on each:");
    printf("PROBE   pen lifted from A: hovered %d\n", (int)s->aHovered());
}

DIL_TEST(Pointer, two_fingers)
{
    S s(opts());
    s.frames(5);
    Pt a = at(s, "#a"), b = at(s, "#b");
    s.press(1, a.x, a.y, T);
    s.press(2, b.x, b.y, T);
    printf("PROBE a finger on A and one on B: A pressed %d, B pressed %d\n", (int)s->aPressed(), (int)s->bPressed());
    s.release(2, b.x, b.y, T);
    s.release(1, a.x, a.y, T);
    s.frames(3);
    printf("PROBE   ...both lifted: A clicks %d, B clicks %d\n", (int)s->aClicks(), (int)s->bClicks());
    settle(s);

    s.press(1, a.x - 20.0f, a.y, T);
    s.press(2, a.x + 20.0f, a.y, T);
    s.release(2, a.x + 20.0f, a.y, T);
    printf("PROBE two fingers on A, the second lifted: pressed %d clicks %d (was 1)\n", (int)s->aPressed(), (int)s->aClicks());
    s.release(1, a.x - 20.0f, a.y, T);
    s.frames(3);
    printf("PROBE   ...the first lifted: pressed %d clicks %d\n", (int)s->aPressed(), (int)s->aClicks());
    settle(s);

    dil::Rect r = s.find("#sl").rect(), q = s.find("#sl2").rect();
    float     y = r.y + r.h * 0.5f, qy = q.y + q.h * 0.5f;
    s.press(1, r.x + r.w * 0.2f, y, T);
    s.press(2, q.x + q.w * 0.2f, qy, T);
    for (int i = 1; i <= 6; ++i)
    {
        s.move(1, r.x + r.w * (0.2f + 0.1f * i), y, T);
        s.move(2, q.x + q.w * (0.2f + 0.05f * i), qy, T);
    }
    s.release(1, r.x + r.w * 0.8f, y, T);
    s.release(2, q.x + q.w * 0.5f, qy, T);
    s.frames(3);
    printf("PROBE two sliders, a finger each (to 80%% and 50%%): %g and %g\n", (double)s->slValue(), (double)s->sl2Value());

    // One slider, two fingers: the second lands further right while the first drags.
    s.press(1, r.x + r.w * 0.3f, y, T);
    s.move(1, r.x + r.w * 0.4f, y, T);
    s.move(1, r.x + r.w * 0.5f, y, T);
    s.press(2, r.x + r.w * 0.9f, y, T);
    s.frames(2);
    printf("PROBE one slider dragged to 50%%, a second finger lands at 90%%: %g\n", (double)s->slValue());
    s.release(2, r.x + r.w * 0.9f, y, T);
    s.move(1, r.x + r.w * 0.55f, y, T);
    printf("PROBE   ...second lifted, first moves to 55%%: %g\n", (double)s->slValue());
    s.release(1, r.x + r.w * 0.55f, y, T);
    s.frames(3);

    // A finger holds a button while another taps the check box.
    Pt c = at(s, "#cb", 0.2f);
    s.press(1, a.x, a.y, T);
    s.press(2, c.x, c.y, T);
    s.release(2, c.x, c.y, T);
    s.frames(2);
    printf("PROBE a finger holds A, another taps the box: box %d\n", (int)s->boxOn());
    s.release(1, a.x, a.y, T);
    s.frames(3);
}

DIL_TEST(Pointer, touch_leaves_no_hover)
{
    S s(opts());
    s.frames(5);
    Pt a = at(s, "#a"), r = at(s, "#row", 0.1f);
    click(s, a, T);
    click(s, r, T);
    settle(s);
    printf("PROBE after a finger tapped A and the row: A hovered %d, row hovered %d\n", (int)s->aHovered(), (int)s->rowHovered());
    s.hover(a.x, a.y);
    s.frames(2);
    s.press(1, a.x, a.y, M);
    s.release(1, a.x, a.y, M);
    s.frames(2);
    printf("PROBE after a mouse clicked A, still over it: hovered %d\n", (int)s->aHovered());
    click(s, a, T);
    settle(s);
    printf("PROBE   ...then a finger tapped it (mouse has not moved): hovered %d\n", (int)s->aHovered());
}

DIL_TEST(Pointer, controls_inside_rows)
{
    S s(opts());
    s.frames(5);
    click(s, at(s, "#rowBtn"), M);
    settle(s);
    printf("PROBE Button inside an ItemDelegate clicked: inner %d, row %d\n", (int)s->innerClicks(), (int)s->rowClicks());
    click(s, at(s, "#rowSw"), M);
    settle(s);
    printf("PROBE Switch inside it clicked: switch %d, row %d\n", (int)s->innerSwitch(), (int)s->rowClicks());
    click(s, at(s, "#rowCb"), T);
    settle(s);
    printf("PROBE CheckBox inside it tapped: box %d, row %d\n", (int)s->innerBox(), (int)s->rowClicks());
    Pt b = at(s, "#rowBtn");
    s.press(1, b.x, b.y, T);
    printf("PROBE finger down on the inner Button: row pressed %d\n", (int)s->rowPressed());
    s.advance(1200);
    s.frames(2);
    s.release(1, b.x, b.y, T);
    s.frames(3);
    printf("PROBE   ...held 1.2 s and lifted: row holds %d, inner %d, row %d\n", (int)s->rowHolds(), (int)s->innerClicks(),
           (int)s->rowClicks());
    s.hover(b.x, b.y);
    s.frames(2);
    printf("PROBE mouse over the inner Button: row hovered %d\n", (int)s->rowHovered());
    click(s, at(s, "#row", 0.1f), M);
    settle(s);
    printf("PROBE the row itself clicked: row %d\n", (int)s->rowClicks());

    click(s, at(s, "#cdBtn"), M);
    settle(s);
    printf("PROBE Button inside a CheckDelegate clicked: inner %d, row checked %d\n", (int)s->checkDelegateInner(), (int)s->cdOn());

    click(s, at(s, "#swrBtn"), M);
    settle(s);
    printf("PROBE Button inside a SwipeDelegate clicked: inner %d, row %d\n", (int)s->swipeInner(), (int)s->swipeClicks());
}

DIL_TEST(Pointer, what_lets_a_click_through)
{
    S s(opts());
    s.frames(5);
    const char* ids[]   = {"#over", "#overLabel", "#overPane", "#overFrame", "#overGroup", "#overBar", "#overProgress"};
    const char* names[] = {"Button", "Label", "Pane", "Frame", "GroupBox", "ToolBar", "ProgressBar"};
    for (int k = 0; k < 7; ++k)
    {
        int before = (int)s->underClicks();
        click(s, at(s, ids[k], 0.5f, 0.7f), M);
        settle(s);
        printf("PROBE click on a %s over a MouseArea: the area heard %d\n", names[k], (int)s->underClicks() - before);
    }
    const char* ids2[]   = {"#overPage", "#overMenuBar", "#overTabs"};
    const char* names2[] = {"Page", "MenuBar (past its menus)", "TabBar (past its tabs)"};
    for (int k = 0; k < 3; ++k)
    {
        int before = (int)s->underClicks();
        click(s, at(s, ids2[k], 0.9f, 0.7f), M);
        settle(s);
        printf("PROBE click on a %s over a MouseArea: the area heard %d\n", names2[k], (int)s->underClicks() - before);
    }
    {
        CALL(fn_popOpen(c));
        settle(s);
        int before = (int)s->underClicks();
        click(s, {200.0f, 800.0f}, M);
        settle(s);
        printf("PROBE click on a Popup's own empty part (not modal): the area under heard %d\n", (int)s->underClicks() - before);
        CALL(fn_popClose(c));
        settle(s);
        CALL(fn_drawerOpen(c));
        settle(s);
        settle(s);
        before = (int)s->underClicks();
        int aBefore = (int)s->aClicks();
        click(s, {100.0f, 800.0f}, M);
        settle(s);
        Pt a = at(s, "#a");
        click(s, a, M);
        settle(s);
        printf("PROBE click on an open Drawer's empty part (not modal): the area under heard %d; over button A: A heard %d\n",
               (int)s->underClicks() - before, (int)s->aClicks() - aBefore);
        CALL(fn_drawerClose(c));
        settle(s);
        settle(s);
    }
    CALL(fn_overEnabled(c, false));
    s.frames(3);
    int before = (int)s->underClicks();
    click(s, at(s, "#over"), M);
    settle(s);
    printf("PROBE click on a disabled Button over it: the area heard %d, the button %d\n", (int)s->underClicks() - before,
           (int)s->overClicks() - 1);
}
