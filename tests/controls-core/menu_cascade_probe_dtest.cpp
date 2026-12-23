// Cascading submenus (the Menu.cascade, 2026-11-28; menu-cascade-probe.dil).
// A cascading submenu opens beside its row with its menu staying up; a pick
// closes both, Escape and Left only the submenu, which gives the keyboard
// back; the pointer resting on a row opens its submenu or closes another's
// after the menu delay, but not once it went on into the submenu; a press
// on the submenu's own row leaves it up; it flips to the left at the
// screen's right edge. With cascade off the submenu takes its menu's place,
// as before. openBeside() cascades a row's own menu.
//
//   .\tests\controls-core\menu-cascade-dtest.ps1
#include "menu-cascade-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace menucascade {

using P = ui::MenuCascadeProbe;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool             tried = false;
    static dil::font::Face* face  = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)   // tests/controls-core/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    EXPECT2(face != nullptr, "the bundled RobotoFlex face");
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

static dil::Rect frame_of(void* menu) { return dil::popup_for(menu).frame(); }

static void show(const char* what, const dil::Rect& r)
{
    printf("%s: %.0f,%.0f %.0fx%.0f\n", what, r.x, r.y, r.w, r.h);
}

// The middle of row `i` of an open menu, in dp (scale 1): its frame, the
// style's top padding and row height (the screen's find() does not reach
// into popups).
static void row_at(void* menu, int i, float& x, float& y)
{
    const dil::Rect r = frame_of(menu);
    const float     h = (float)ui::Theme::menuItemHeight();
    x = r.x + r.w * 0.5f;
    y = r.y + (float)ui::Theme::menuPadding() + h * ((float)i + 0.5f);
}

// Opened with the keyboard on "More" (Down, Down), then Right.
static void open_sub_by_keys(S& s)
{
    s.call(&P::fn_openMenu);
    s.frames(3);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.key(K::Key_Right);
    s.frames(5);
}

// Long enough for the menu delay (Theme.menuShowDelay) to run out.
static void rest(S& s) { s.advance((int)ui::Theme::menuShowDelay() + 250); }

DIL_TEST_SUITE_HOOKS(MenuCascade, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(MenuCascade, keyboard_opens_beside_and_escape_goes_back)
{
    S s(opts());
    s.frames(2);
    open_sub_by_keys(s);
    const dil::Rect m = frame_of(&s->menu());
    const dil::Rect u = frame_of(&s->sub());
    show("menu", m);
    show("submenu", u);
    VERIFY(s->menu().opened());
    VERIFY(s->sub().opened());
    // Beside the menu, after its right edge (less the style's overlap), its
    // top within the menu's height.
    VERIFY(u.x >= m.x + m.w - 8.0f);
    VERIFY(u.y >= m.y - 1.0f && u.y < m.y + m.h);
    // Its first row highlighted (opened from the keyboard).
    COMPARE(s->sub().currentIndex(), 0);

    s.key(K::Key_Escape);
    s.frames(5);
    VERIFY(!s->sub().opened());
    VERIFY(s->menu().opened());
    // The keyboard is the menu's again, on the row it was on.
    COMPARE(s->menu().currentIndex(), 1);
    s.key(K::Key_Down);
    s.frames(2);
    COMPARE(s->menu().currentIndex(), 2);
    s.key(K::Key_Escape);
    s.frames(5);
    VERIFY(!s->menu().opened());
}

DIL_TEST(MenuCascade, pick_in_submenu_closes_both)
{
    S s(opts());
    s.frames(2);
    open_sub_by_keys(s);
    VERIFY(s->sub().opened());
    s.key(K::Key_Return);
    s.frames(5);
    COMPARE(s->innerPicked(), 1);
    VERIFY(!s->sub().opened());
    VERIFY(!s->menu().opened());
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(MenuCascade, left_closes_only_the_submenu)
{
    S s(opts());
    s.frames(2);
    open_sub_by_keys(s);
    VERIFY(s->sub().opened());
    s.key(K::Key_Left);
    s.frames(5);
    VERIFY(!s->sub().opened());
    VERIFY(s->menu().opened());
    COMPARE(s->menu().currentIndex(), 1);
    // Right again: open, first row.
    s.key(K::Key_Right);
    s.frames(5);
    VERIFY(s->sub().opened());
    COMPARE(s->sub().currentIndex(), 0);
    s.key(K::Key_Escape);
    s.key(K::Key_Escape);
    s.frames(5);
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(MenuCascade, hover_opens_and_another_row_closes)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(3);
    float x = 0, y = 0;
    row_at(&s->menu(), 1, x, y);
    s.hover(x, y);
    s.frames(2);
    VERIFY(!s->sub().opened());   // not before the delay
    rest(s);
    printf("after resting on More: submenu open %d\n", (int)s->sub().opened());
    VERIFY(s->sub().opened());
    VERIFY(s->menu().opened());
    // Hovered, not keyed: no row of the submenu highlighted.
    COMPARE(s->sub().currentIndex(), -1);

    row_at(&s->menu(), 2, x, y);
    s.hover(x, y);
    s.frames(2);
    VERIFY(s->sub().opened());   // still, until the delay
    rest(s);
    printf("after resting on Plain: submenu open %d\n", (int)s->sub().opened());
    VERIFY(!s->sub().opened());
    VERIFY(s->menu().opened());
}

DIL_TEST(MenuCascade, pointer_gone_into_submenu_keeps_it)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(3);
    float x = 0, y = 0;
    row_at(&s->menu(), 1, x, y);
    s.hover(x, y);
    rest(s);
    VERIFY(s->sub().opened());
    // Across another row of the menu and on into the submenu, faster than
    // the delay.
    row_at(&s->menu(), 2, x, y);
    s.hover(x, y);
    s.frames(1);
    row_at(&s->sub(), 0, x, y);
    s.hover(x, y);
    rest(s);
    printf("after crossing Plain into the submenu: submenu open %d\n", (int)s->sub().opened());
    VERIFY(s->sub().opened());
    VERIFY(s->menu().opened());
}

DIL_TEST(MenuCascade, press_on_its_row_keeps_it_up)
{
    S s(opts());
    s.frames(2);
    open_sub_by_keys(s);
    VERIFY(s->sub().opened());
    {
        float x = 0, y = 0;
        row_at(&s->menu(), 1, x, y);
        s.tap(x, y);
    }
    s.frames(5);
    printf("after a tap on More: submenu open %d, menu open %d\n", (int)s->sub().opened(), (int)s->menu().opened());
    VERIFY(s->sub().opened());
    VERIFY(s->menu().opened());
    // A tap on another row of the menu picks it: everything closes.
    {
        float x = 0, y = 0;
        row_at(&s->menu(), 0, x, y);
        s.tap(x, y);
    }
    s.frames(5);
    COMPARE(s->firstPicked(), 1);
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(MenuCascade, tap_in_submenu_picks_and_closes_both)
{
    S s(opts());
    s.frames(2);
    open_sub_by_keys(s);
    {
        float x = 0, y = 0;
        row_at(&s->sub(), 0, x, y);
        s.tap(x, y);
    }
    s.frames(5);
    COMPARE(s->innerPicked(), 1);
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(MenuCascade, flips_left_at_the_right_edge)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openMenuAt(c, 880.0); });
    s.frames(3);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.key(K::Key_Right);
    s.frames(5);
    const dil::Rect m = frame_of(&s->menu());
    const dil::Rect u = frame_of(&s->sub());
    show("menu at the edge", m);
    show("submenu", u);
    VERIFY(s->sub().opened());
    VERIFY(u.x + u.w <= m.x + 8.0f);
    VERIFY(u.x >= 0.0f);
}

DIL_TEST(MenuCascade, cascade_off_takes_the_menus_place)
{
    S s(opts());
    s->set_cascadeOn(false);
    s.frames(2);
    open_sub_by_keys(s);
    printf("cascade off: menu open %d, submenu open %d\n", (int)s->menu().opened(), (int)s->sub().opened());
    VERIFY(!s->menu().opened());
    VERIFY(s->sub().opened());
    // Left: the menu back, on its row.
    s.key(K::Key_Left);
    s.frames(5);
    VERIFY(!s->sub().opened());
    VERIFY(s->menu().opened());
    COMPARE(s->menu().currentIndex(), 1);
    s.key(K::Key_Escape);
    s.frames(5);
    VERIFY(!dil::popup_any_open());
}

DIL_TEST(MenuCascade, open_beside_a_rows_own_menu)
{
    S s(opts());
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.frames(3);
    s.call(&P::fn_openCtx);
    s.frames(5);
    const dil::Rect m = frame_of(&s->menu());
    const dil::Rect u = frame_of(&s->ctx());
    show("menu", m);
    show("row's menu", u);
    VERIFY(s->menu().opened());
    VERIFY(s->ctx().opened());
    VERIFY(u.x >= m.x + m.w - 8.0f);
    {
        float x = 0, y = 0;
        row_at(&s->ctx(), 0, x, y);
        s.tap(x, y);
    }
    s.frames(5);
    COMPARE(s->ctxPicked(), 1);
    VERIFY(!dil::popup_any_open());
}

} // namespace menucascade
