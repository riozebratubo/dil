// Clicks a 9 x 9 grid over each of closed-probe.dil's screens (one popup kind
// each, over a MouseArea that fills the screen) and prints which clicks reached
// the area ('.') and which something swallowed ('#'): before the popup was
// ever opened, and after it was opened and closed again. It asserts nothing.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil closed-probe.dil -Cpp closed_probe_dtest.cpp [-Style neu]
#include "closed-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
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
template <class S> void settle(S& s) { s.advance(700); s.frames(3); }
template <class S> int grid(S& s, const char* kind, const char* when, dil::PointerDevice d)
{
    int         lost = 0;
    std::string map;
    for (int row = 0; row < 9; ++row)
    {
        for (int col = 0; col < 9; ++col)
        {
            const float x = 50.0f + 100.0f * col, y = 50.0f + 100.0f * row;
            const int   before = (int)s->heard();
            if (d == M)
                s.hover(x, y);
            s.press(1, x, y, d);
            s.release(1, x, y, d);
            s.frames(2);
            s.advance(500);   // never a double click
            const bool got = (int)s->heard() > before;
            map += got ? '.' : '#';
            lost += got ? 0 : 1;
        }
        map += ' ';
    }
    printf("PROBE %-12s %-22s swallowed %2d of 81  %s\n", kind, when, lost, lost ? map.c_str() : "");
    return lost;
}
template <class T> void run(const char* kind)
{
    {
        Screen<T> s(opts());
        s.set_size(900, 900);
        s.frames(5);
        grid(s, kind, "never opened, mouse:", M);
    }
    {
        Screen<T> s(opts());
        s.set_size(900, 900);
        s.frames(5);
        grid(s, kind, "never opened, finger:", dil::PointerDevice::Touch);
    }
    Screen<T> s(opts());
    s.set_size(900, 900);
    s.frames(5);
    s.call_with([](T& p, const dil::Ctx& c) { p.fn_openIt(c); });
    settle(s);
    settle(s);
    s.call_with([](T& p, const dil::Ctx& c) { p.fn_closeIt(c); });
    settle(s);
    settle(s);
    settle(s);
    grid(s, kind, "opened and closed:", M);
}
template <class T> void flip(const char* kind)
{
    Screen<T> s(opts());
    s.set_size(900, 900);
    s.frames(5);
    grid(s, kind, "shut, as written:", M);
    s.call_with([](T& p, const dil::Ctx& c) { p.fn_flip(c); });
    s.frames(5);
    grid(s, kind, "shut, flipped:", M);
    s.call_with([](T& p, const dil::Ctx& c) { p.fn_flip(c); });
    s.frames(5);
    grid(s, kind, "shut, flipped back:", M);
}
} // namespace

DIL_TEST(Closed, Sheet) { run<ui::ClosedSheet>("Sheet"); }
DIL_TEST(Closed, SheetModal) { run<ui::ClosedSheetModal>("SheetModal"); }
DIL_TEST(Closed, DrawerPlain) { run<ui::ClosedDrawerPlain>("DrawerPlain"); }
DIL_TEST(Closed, DrawerModal) { run<ui::ClosedDrawerModal>("DrawerModal"); }
DIL_TEST(Closed, DrawerRight) { run<ui::ClosedDrawerRight>("DrawerRight"); }
DIL_TEST(Closed, PopupPlain) { run<ui::ClosedPopupPlain>("PopupPlain"); }
DIL_TEST(Closed, PopupModal) { run<ui::ClosedPopupModal>("PopupModal"); }
DIL_TEST(Closed, DialogPlain) { run<ui::ClosedDialogPlain>("DialogPlain"); }
DIL_TEST(Closed, DialogModal) { run<ui::ClosedDialogModal>("DialogModal"); }
DIL_TEST(Closed, MenuOne) { run<ui::ClosedMenuOne>("MenuOne"); }
DIL_TEST(Closed, ComboOne) { run<ui::ClosedComboOne>("ComboOne"); }
DIL_TEST(Closed, DateDialog) { run<ui::ClosedDateDialog>("DateDialog"); }
DIL_TEST(Closed, TimeDialog) { run<ui::ClosedTimeDialog>("TimeDialog"); }
DIL_TEST(Closed, ColorDlg) { run<ui::ClosedColorDlg>("ColorDlg"); }
DIL_TEST(Closed, MessageDlg) { run<ui::ClosedMessageDlg>("MessageDlg"); }
DIL_TEST(Closed, PopupModalFlip) { flip<ui::ClosedPopupModalFlip>("PopupModalFlip"); }
DIL_TEST(Closed, PopupEnabledFlip) { flip<ui::ClosedPopupEnabledFlip>("PopupEnabledFlip"); }
DIL_TEST(Closed, DialogModalFlip) { flip<ui::ClosedDialogModalFlip>("DialogModalFlip"); }
DIL_TEST(Closed, DialogEnabledFlip) { flip<ui::ClosedDialogEnabledFlip>("DialogEnabledFlip"); }
DIL_TEST(Closed, DrawerModalFlip) { flip<ui::ClosedDrawerModalFlip>("DrawerModalFlip"); }
DIL_TEST(Closed, DrawerEnabledFlip) { flip<ui::ClosedDrawerEnabledFlip>("DrawerEnabledFlip"); }
DIL_TEST(Closed, SheetEnabledFlip) { flip<ui::ClosedSheetEnabledFlip>("SheetEnabledFlip"); }
