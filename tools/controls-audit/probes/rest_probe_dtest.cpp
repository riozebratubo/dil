// Prints, for rest-probe.dil, how many frames the screen keeps asking for
// after each thing done to a control, and whether the controls that move by
// themselves stop when told to, hidden or out of sight. It asserts nothing.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil rest-probe.dil -Cpp rest_probe_dtest.cpp [-Style neu]
#include "rest-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::RestProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M = dil::PointerDevice::Mouse;

namespace {
dil::test::ScreenOptions opts()
{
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
// Frames until rest and the time they took on the screen's clock, or -1
// after 15 seconds of them.
struct Rest { int frames; double ms; };
Rest rest(S& s)
{
    const double t0 = s.now();
    s.frame();
    for (int i = 1; i < 900; ++i)
    {
        if (s.at_rest(dil::take_frame_wants()))
            return {i, (s.now() - t0) * 1000.0};
        s.frame();
    }
    return {-1, 0.0};
}
void say(S& s, const char* what)
{
    Rest r = rest(s);
    if (r.frames < 0)
        printf("PROBE %-46s NEVER at rest\n", what);
    else
        printf("PROBE %-46s %3d frames, %4.0f ms\n", what, r.frames, r.ms);
}
void click(S& s, Pt p)
{
    s.hover(p.x, p.y);
    s.press(1, p.x, p.y, M);
    s.release(1, p.x, p.y, M);
}
void away(S& s) { s.hover(880.0f, 880.0f); }
#define SET(expr) s.call_with([&](P& p, const dil::Ctx&) { p.expr; })
#define CALL(expr) s.call_with([&](P& p, const dil::Ctx& c) { p.expr; })
} // namespace

DIL_TEST(Rest, after_each_thing)
{
    S s(opts());
    say(s, "a fresh screen");
    const char* sels[] = {"#btn", "#sw", "#chk", "#radio", "#tab2", "#seg", "#spin", "#idel", "#dots", "#delay", "#still"};
    for (const char* sel : sels)
    {
        Pt p = mid(s, sel);
        s.hover(p.x, p.y);
        char what[80];
        snprintf(what, sizeof what, "mouse over %s", sel);
        say(s, what);
        away(s);
        snprintf(what, sizeof what, " and away");
        say(s, what);
        click(s, p);
        snprintf(what, sizeof what, " clicked");
        say(s, what);
        away(s);
        snprintf(what, sizeof what, " and away again");
        say(s, what);
    }
    Pt p = mid(s, "#sl");
    s.mouse_drag(p.x, p.y, p.x + 80.0f, p.y);
    say(s, "slider dragged");
    away(s);
    say(s, " and away");
    p = mid(s, "#rs");
    s.mouse_drag(p.x - 70.0f, p.y, p.x - 20.0f, p.y);
    say(s, "range slider dragged");
    away(s);
    say(s, " and away");
    p = mid(s, "#dl");
    s.mouse_drag(p.x, p.y - 20.0f, p.x + 20.0f, p.y);
    say(s, "dial dragged");
    away(s);
    say(s, " and away");
    p = mid(s, "#tumbler");
    s.swipe_at(p.x, p.y, 0.0f, -60.0f);
    say(s, "tumbler flicked");
    p = mid(s, "#delay");
    s.hover(p.x, p.y);
    s.press(1, p.x, p.y, M);
    s.advance(800);
    s.release(1, p.x, p.y, M);
    say(s, "delay button held 0.8 of 2 s, let go");
    away(s);
    say(s, " and away");
}

DIL_TEST(Rest, popups)
{
    S s(opts());
    say(s, "a fresh screen");
    Pt p = mid(s, "#combo");
    click(s, p);
    say(s, "combo box opened");
    s.key(K::Key_Escape);
    say(s, " closed with Escape");
    away(s);
    say(s, " and away");
    CALL(fn_openMenu(c));
    say(s, "menu opened");
    CALL(fn_closeMenu(c));
    say(s, " closed");
    CALL(fn_openDlg(c));
    say(s, "dialog opened");
    CALL(fn_closeDlg(c));
    say(s, " closed");
    CALL(fn_openDrawer(c));
    say(s, "drawer opened");
    CALL(fn_closeDrawer(c));
    say(s, " closed");
    CALL(fn_openSheet(c));
    say(s, "sheet opened");
    CALL(fn_closeSheet(c));
    say(s, " closed");
    CALL(fn_toast(c));
    say(s, "a toast of 1.5 s shown (until it has gone)");
    p = mid(s, "#btn");
    s.hover(p.x, p.y);
    say(s, "tool tip shown (mouse resting on the button)");
    away(s);
    say(s, " mouse away");
}

DIL_TEST(Rest, focus)
{
    S s(opts());
    say(s, "a fresh screen");
    s.key(K::Key_Tab);
    say(s, "Tab to the first control (a ring)");
    s.key(K::Key_Tab);
    say(s, "Tab to the next");
    CALL(fn_focusOn(c, 1));
    say(s, "slider focused from code");
    CALL(fn_focusOn(c, 2));
    say(s, "text field focused (a caret blinks: never is right)");
    CALL(fn_focusOn(c, 3));
    say(s, "read-only field focused (no caret)");
    CALL(fn_focusOn(c, 0));
    say(s, "button focused again");
}

DIL_TEST(Rest, the_ones_that_move)
{
    struct Case { const char* name; void (*run)(P&, bool); void (*show)(P&, bool); };
    const Case cases[] = {
        {"BusyIndicator", [](P& p, bool v) { p.set_busyRun(v); }, [](P& p, bool v) { p.set_busyShown(v); }},
        {"ProgressBar indeterminate", [](P& p, bool v) { p.set_barRun(v); }, [](P& p, bool v) { p.set_barShown(v); }},
        {"LoadingIndicator", [](P& p, bool v) { p.set_loadRun(v); }, [](P& p, bool v) { p.set_loadShown(v); }},
        {"Skeleton", [](P& p, bool v) { p.set_skelRun(v); }, [](P& p, bool v) { p.set_skelShown(v); }},
    };
    for (const Case& k : cases)
    {
        S s(opts());
        char what[96];
        snprintf(what, sizeof what, "%s, not running", k.name);
        say(s, what);
        s.call_with([&](P& p, const dil::Ctx&) { k.run(p, true); });
        say(s, " running (never is right)");
        s.call_with([&](P& p, const dil::Ctx&) { k.show(p, false); });
        say(s, " running, visible: false");
        s.call_with([&](P& p, const dil::Ctx&) { k.show(p, true); k.run(p, false); });
        say(s, " shown again, running: false");
    }
    {
        S s(opts());
        say(s, "BusyIndicator inside a box, not running");
        SET(set_innerRun(true));
        SET(set_groupShown(false));
        say(s, " running, its box hidden");
    }
    {
        S s(opts());
        SET(set_pageBusy(true));
        say(s, "BusyIndicator on a SwipeView page not shown");
    }
    {
        S s(opts());
        CALL(fn_pushPage(c));
        say(s, "StackView with a second page pushed");
        SET(set_stackBusy(true));
        say(s, " BusyIndicator on the page underneath");
    }
    {
        S s(opts());
        SET(set_farBusy(true));
        say(s, "BusyIndicator scrolled out of a Flickable's sight");
    }
    {
        S s(opts());
        SET(set_clearBusy(true));
        say(s, "BusyIndicator in a box of opacity 0");
    }
}

// The slide of a sheet and of a drawer, frame by frame.
DIL_TEST(Rest, slides_frame_by_frame)
{
    S s(opts());
    s.frames(3);
    for (int round = 0; round < 2; ++round)
    {
        s->set_cmd(1);
        printf("PROBE sheet open() %s: height by frame:", round ? "a second time" : "the first time");
        for (int i = 0; i < 20; ++i)
        {
            s.frame();
            printf(" %.0f", (double)s->sheetH());
        }
        printf("\n");
        s->set_cmd(2);
        printf("PROBE sheet close(): height by frame:");
        for (int i = 0; i < 20; ++i)
        {
            s.frame();
            printf(" %.0f", (double)s->sheetH());
        }
        printf("\n");
    }
    s->set_cmd(3);
    printf("PROBE drawer open(): position by frame:");
    for (int i = 0; i < 14; ++i)
    {
        s.frame();
        printf(" %.2f", (double)s->drawerPos());
    }
    printf("\n");
    s->set_cmd(4);
    printf("PROBE drawer close(): position by frame:");
    for (int i = 0; i < 14; ++i)
    {
        s.frame();
        printf(" %.2f", (double)s->drawerPos());
    }
    printf("\n");
    const char* names[] = {"sheet open", "sheet close", "drawer open", "drawer close", "dialog open", "dialog close", "menu open", "menu close"};
    for (int cmd = 1; cmd <= 8; ++cmd)
    {
        s->set_cmd(cmd);
        Rest r = rest(s);
        printf("PROBE %-13s %3d frames, %4.0f ms\n", names[cmd - 1], r.frames, r.ms);
    }
}

// The first frame against the screen at rest: anything that differs moved by
// itself at start (DIL_PROBE_SHOTS and -update-goldens write the two pictures).
DIL_TEST(Rest, the_first_frame)
{
    const char* dir = getenv("DIL_PROBE_SHOTS");
    if (!dir)
        return;
    S s(opts());
    s.frame();
    s.grab().matches(std::string(dir) + "/start-first.png");
    s.frames(60);
    s.grab().matches(std::string(dir) + "/start-rest.png");
}

// Out of sight and back: the indicator must start again.
DIL_TEST(Rest, back_in_sight)
{
    {
        S s(opts());
        SET(set_farBusy(true));
        say(s, "BusyIndicator scrolled out of sight");
        CALL(fn_farTo(c, 780.0f));
        say(s, " scrolled into sight (never is right)");
        CALL(fn_farTo(c, 0.0f));
        say(s, " and out again");
    }
    {
        S s(opts());
        SET(set_pageBusy(true));
        say(s, "BusyIndicator on a page not shown");
        CALL(fn_pageTo(c, 1));
        say(s, " its page turned to (never is right)");
        CALL(fn_pageTo(c, 0));
        say(s, " and away again");
    }
    {
        S s(opts());
        SET(set_clearBusy(true));
        say(s, "BusyIndicator in a box of opacity 0");
        CALL(fn_clearTo(c, 0.5f));
        say(s, " opacity 0.5 (never is right)");
        CALL(fn_clearTo(c, 0.0f));
        say(s, " and 0 again");
    }
}

// Pictures of a segment under the pointer and held (DIL_PROBE_SHOTS, -update-goldens).
DIL_TEST(Rest, segment_pictures)
{
    const char* dir = getenv("DIL_PROBE_SHOTS");
    if (!dir)
        return;
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#seg").rect();
    const float y = r.y + r.h * 0.5f;
    s.hover(r.x + r.w * 5.0f / 6.0f, y);
    s.frames(30);
    s.grab().matches(std::string(dir) + "/seg-hover-end.png");
    s.press(1, r.x + r.w * 5.0f / 6.0f, y, M);
    s.frames(6);
    s.grab().matches(std::string(dir) + "/seg-press-end.png");
    s.frames(40);
    s.grab().matches(std::string(dir) + "/seg-held-end.png");
    s.cancel_input();
    s.hover(r.x + r.w * 0.5f, y);
    s.press(1, r.x + r.w * 0.5f, y, M);
    s.frames(40);
    s.grab().matches(std::string(dir) + "/seg-held-mid.png");
    s.cancel_input();
}
