// Prints what the controls of scroll-probe.dil and the scroller around them
// do with a finger, a mouse and a wheel that start on a control. It asserts
// nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil scroll-probe.dil -Cpp scroll_probe_dtest.cpp [-Style neu]
#include "scroll-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::ScrollProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M = dil::PointerDevice::Mouse;
static const dil::PointerDevice T = dil::PointerDevice::Touch;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 1200.0f;
    o.scale  = 1.0f;
    return o;
}
struct Pt { float x, y; };
Pt mid(S& s, const char* sel)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
}
// A finger (or the mouse's button) dragged by (dx, dy) in 12 moves over 240 ms.
void drag(S& s, Pt p, float dx, float dy, dil::PointerDevice d)
{
    if (d == M)
        s.hover(p.x, p.y);
    s.press(1, p.x, p.y, d);
    for (int i = 1; i <= 12; ++i)
    {
        s.idle(20);
        s.move(1, p.x + dx * (float)i / 12.0f, p.y + dy * (float)i / 12.0f, d);
    }
    s.idle(200);   // no fling
    s.release(1, p.x + dx, p.y + dy, d);
    s.settle(600);
}
std::string full(S& s)
{
    char b[600];
    snprintf(b, sizeof b,
             "scrollY=%.0f btn=%d sl=%.0f rs=%.0f sw=%d chk=%d dial=%.0f vsl=%.0f spin=%d combo=%d open=%d tumbler=%d swipe=%.2f swipeClick=%d "
             "row=%d seg=%d tab=%d radio=%d tool=%d tfSel='%s'",
             (double)s->scrollY(), (int)s->btnClicks(), (double)s->slValue(), (double)s->rsFirst(), (int)s->swChecked(),
             (int)s->chkChecked(), (double)s->dialValue(), (double)s->vslValue(), (int)s->spinValue(), (int)s->comboIndex(),
             (int)s->comboOpen(), (int)s->tumblerIndex(), (double)s->swipePos(), (int)s->swipeClicks(), (int)s->delClicks(),
             (int)s->segIndex(), (int)s->tabIndex(), (int)s->radioClicks(), (int)s->tbClicks(), s->tfSelected().c_str());
    return b;
}
// Only what differs from a screen nobody touched.
std::string state(S& s)
{
    static const std::string base =
        "scrollY=0 btn=0 sl=50 rs=25 sw=0 chk=0 dial=50 vsl=50 spin=5 combo=0 open=0 tumbler=10 swipe=0.00 swipeClick=0 "
        "row=0 seg=0 tab=0 radio=0 tool=0 tfSel=''";
    std::string now = full(s), out;
    size_t i = 0, j = 0;
    while (i < now.size())
    {
        size_t e  = now.find(' ', i);
        size_t eb = base.find(' ', j);
        std::string a = now.substr(i, e == std::string::npos ? e : e - i);
        std::string b = base.substr(j, eb == std::string::npos ? eb : eb - j);
        if (a != b)
            out += a + " ";
        if (e == std::string::npos || eb == std::string::npos)
            break;
        i = e + 1;
        j = eb + 1;
    }
    return out.empty() ? "(nothing)" : out;
}
const char* kAll[] = {"#btn", "#sl", "#rs", "#sw", "#chk", "#dl", "#vsl", "#spin", "#combo", "#tumbler",
                      "#sdel", "#idel", "#tf", "#ta", "#seg", "#tabs", "#radio", "#tb"};
} // namespace

// A finger dragged up by 120 dp from the middle of each control: the page
// should scroll and the control should neither click nor change.
DIL_TEST(Scroll, finger_up_from_each_control)
{
    for (const char* sel : kAll)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        drag(s, p, 0.0f, -120.0f, T);
        std::string after = state(s);
        printf("PROBE finger up 120 on %-9s: %s\n", sel, after.c_str());
    }
}

// The same with the mouse's button held: on a desktop a drag with the mouse
// does not scroll a page, so only the control may answer.
DIL_TEST(Scroll, mouse_up_from_each_control)
{
    for (const char* sel : kAll)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        drag(s, p, 0.0f, -120.0f, M);
        printf("PROBE mouse up 120 on %-9s: %s\n", sel, state(s).c_str());
    }
}

// A finger dragged sideways by 100 dp: the page must stay and the controls
// that move sideways must move.
DIL_TEST(Scroll, finger_sideways_on_each_control)
{
    for (const char* sel : kAll)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        drag(s, p, 100.0f, 0.0f, T);
        printf("PROBE finger right 100 on %-9s: %s\n", sel, state(s).c_str());
    }
}

// A slanted drag (mostly down, a little sideways) on the sideways controls.
DIL_TEST(Scroll, finger_slanted_on_sliders)
{
    const char* sels[] = {"#sl", "#rs", "#sw", "#sdel", "#tabs", "#seg"};
    for (const char* sel : sels)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        drag(s, p, 40.0f, -120.0f, T);
        printf("PROBE finger up 120 right 40 on %-6s: %s\n", sel, state(s).c_str());
    }
}

// The wheel over each control, unfocused then focused: which take it.
DIL_TEST(Scroll, wheel_over_each_control)
{
    for (const char* sel : kAll)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        s.hover(p.x, p.y);
        s.wheel(p.x, p.y, 0.0f, -3.0f);
        s.settle(600);
        printf("PROBE wheel over %-9s: %s\n", sel, state(s).c_str());
    }
    for (int n = 0; n <= 7; ++n)
    {
        const char* names[] = {"#sl", "#spin", "#combo", "#tumbler", "#dl", "#tabs", "#ta", "#tf"};
        S s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_focusOn(c, n); });
        s.frames(2);
        Pt p = mid(s, names[n]);
        s.hover(p.x, p.y);
        s.wheel(p.x, p.y, 0.0f, -3.0f);
        s.settle(600);
        printf("PROBE wheel over focused %-9s: %s\n", names[n], state(s).c_str());
    }
}

// Hover after a touch tap: a finger has no hover, nothing should stay lit.
DIL_TEST(Scroll, hover_left_by_a_finger)
{
    S s(opts());
    s.frames(3);
    const char* sels[] = {"#btn", "#sl", "#sw", "#chk", "#idel", "#tb"};
    for (const char* sel : sels)
    {
        Pt p = mid(s, sel);
        s.press(1, p.x, p.y, T);
        s.idle(40);
        s.release(1, p.x, p.y, T);
        s.settle(600);
    }
    printf("PROBE hovered after finger taps: btn=%d sl=%d sw=%d chk=%d row=%d tool=%d\n", (int)s->btnHovered(),
           (int)s->slHovered(), (int)s->swHovered(), (int)s->chkHovered(), (int)s->delHovered(), (int)s->tbHovered());
}

// A press held still on a button while the page is scrolled from code or by
// the wheel: the button leaves the finger.
DIL_TEST(Scroll, page_scrolled_under_a_held_press)
{
    S s(opts());
    s.frames(3);
    Pt p = mid(s, "#btn");
    s.hover(p.x, p.y);
    s.press(1, p.x, p.y, M);
    s.wheel(p.x, p.y, 0.0f, -3.0f);
    s.settle(600);
    printf("PROBE held on the button, wheel scrolled the page: scrollY=%.0f pressed=%d hovered=%d\n", (double)s->scrollY(),
           (int)s->btnPressed(), (int)s->btnHovered());
    s.release(1, p.x, p.y, M);
    s.settle(600);
    printf("PROBE  released where the button no longer is: clicks=%d hovered=%d\n", (int)s->btnClicks(), (int)s->btnHovered());
}

// Hover left behind when the page scrolls under a still mouse.
DIL_TEST(Scroll, hover_after_the_page_scrolls)
{
    S s(opts());
    s.frames(3);
    Pt p = mid(s, "#btn");
    s.hover(p.x, p.y);
    s.frames(2);
    printf("PROBE mouse on the button: hovered=%d\n", (int)s->btnHovered());
    s.call_with([](P& q, const dil::Ctx& c) { q.fn_scrollTo(c, 70.0f); });
    s.settle(600);
    printf("PROBE  page scrolled 70 from code, mouse still: button hovered=%d slider hovered=%d (the slider is now under it)\n",
           (int)s->btnHovered(), (int)s->slHovered());
}

// Sideways pages: a finger dragged left by 200 dp from each control.
DIL_TEST(Scroll, pages_finger_left_from_each)
{
    const char* sels[] = {"#pageSl", "#pageRs", "#pageSw", "#pageDel", "#pageTum", "#innerTabs"};
    for (const char* sel : sels)
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, sel);
        drag(s, p, -300.0f, 0.0f, T);
        printf("PROBE pages, finger left 300 on %-10s: page=%d slider=%.0f range=%.0f switch=%d swipe=%.2f tumbler=%d tabs=%d\n", sel,
               (int)s->pageIndex(), (double)s->pageSlValue(), (double)s->pageRsFirst(), (int)s->pageSwChecked(),
               (double)s->pageSwipePos(), (int)s->pageTumbler(), (int)s->innerIndex());
    }
    S s(opts());
    s.frames(3);
    drag(s, Pt{460.0f + 250.0f, 390.0f}, -300.0f, 0.0f, T);
    printf("PROBE pages, finger left 300 on plain ground: page=%d\n", (int)s->pageIndex());
}

// Keys with the page behind: Up/Down/PageDown/Space on a focused control
// should not also scroll the page, and on a button Space should click.
DIL_TEST(Scroll, keys_on_a_focused_control)
{
    const int   ns[]    = {0, 1, 2, 3, 8};
    const char* names[] = {"slider", "spin", "combo", "tumbler", "button"};
    for (int i = 0; i < 5; ++i)
    {
        S s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_focusOn(c, ns[i]); });
        s.frames(2);
        s.key(K::Key_Down);
        s.settle(600);
        printf("PROBE Down on focused %-8s: %s\n", names[i], state(s).c_str());
        s.key(K::Key_PageDown);
        s.settle(600);
        printf("PROBE  then PageDown:          %s\n", state(s).c_str());
        s.key(K::Key_Space);
        s.settle(600);
        printf("PROBE  then Space:             %s\n", state(s).c_str());
        s.key(K::Key_End);
        s.settle(600);
        printf("PROBE  then End:               %s\n", state(s).c_str());
    }
}

// A TextArea in a page: one whose text fits, and one at the end of its own text.
DIL_TEST(Scroll, text_area_in_a_page)
{
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, "#taShort");
        drag(s, p, 0.0f, -120.0f, T);
        printf("PROBE TextArea whose text fits, finger up 120: %s\n", state(s).c_str());
    }
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, "#taShort");
        s.hover(p.x, p.y);
        s.wheel(p.x, p.y, 0.0f, -3.0f);
        s.settle(600);
        printf("PROBE TextArea whose text fits, wheel: %s\n", state(s).c_str());
    }
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, "#ta");
        s.hover(p.x, p.y);
        for (int i = 0; i < 8; ++i)
        {
            s.wheel(p.x, p.y, 0.0f, -3.0f);
            s.settle(600);
            printf("PROBE TextArea of ten lines, wheel notch %d: %s\n", i + 1, state(s).c_str());
        }
    }
    {
        S s(opts());
        s.frames(3);
        Pt p = mid(s, "#ta");
        for (int i = 0; i < 4; ++i)
        {
            drag(s, p, 0.0f, -70.0f, T);
            printf("PROBE TextArea of ten lines, finger up 70, time %d: %s\n", i + 1, state(s).c_str());
        }
    }
}

// A finger on a dial in a page, from its top, its side and its middle.
DIL_TEST(Scroll, dial_by_finger)
{
    struct Case { const char* name; float px, py, dx, dy; };
    // px/py: the press, as a fraction of the dial's box from its middle (-0.5..0.5).
    const Case cases[] = {
        {"middle, up 120", 0.0f, 0.0f, 0.0f, -120.0f},
        {"middle, right 60", 0.0f, 0.0f, 60.0f, 0.0f},
        {"top, up 120 (along the radius)", 0.0f, -0.35f, 0.0f, -120.0f},
        {"top, down 120 (through the middle)", 0.0f, -0.35f, 0.0f, 120.0f},
        {"top, right 50 (round)", 0.0f, -0.35f, 50.0f, 0.0f},
        {"right side, up 50 (round)", 0.35f, 0.0f, 0.0f, -50.0f},
        {"right side, down 50 (round)", 0.35f, 0.0f, 0.0f, 50.0f},
        {"right side, left 40 (along the radius)", 0.35f, 0.0f, -40.0f, 0.0f},
        {"upper right, down and right 40 (round)", 0.25f, -0.25f, 40.0f, 40.0f},
        {"upper right, up and right 40 (along the radius)", 0.25f, -0.25f, 40.0f, -40.0f},
    };
    for (const Case& k : cases)
    {
        S s(opts());
        s.frames(3);
        dil::Rect r = s.find("#dl").rect();
        Pt p{r.x + r.w * (0.5f + k.px), r.y + r.h * (0.5f + k.py)};
        drag(s, p, k.dx, k.dy, T);
        printf("PROBE dial, finger at the %-48s: %s\n", k.name, state(s).c_str());
    }
}
