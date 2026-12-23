// A Menu row hidden between two openings: the menu must be as tall as the
// rows it shows (menu-hidden-row-probe.dil). an app's window menu kept the
// room of its "Force close" row once that row was switched off (2026-11-27).
//
//   .\tests\controls-core\menu-hidden-row-dtest.ps1
#include "menu-hidden-row-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_flick.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <typeinfo>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;

namespace menuhidden {

using P = ui::MenuHiddenRowProbe;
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
    o.width  = 800.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    return o;
}

// The popup's items, a few levels down: which are shown and how tall each is.
static void dump(const dil::Item* it, int depth)
{
    if (!it || depth > 5)
        return;
    printf("%*s%s visible=%d no_layout=%d h=%.1f\n", depth * 2, "", typeid(*it).name(), it->visible ? 1 : 0,
           it->no_layout ? 1 : 0, it->frame.h);
    if (const std::vector<dil::Item*>* k = const_cast<dil::Item*>(it)->child_list())
        for (const dil::Item* ch : *k)
            dump(ch, depth + 1);
}

// The open menu's height, and that of its content's root, as each frame has it.
static float open_height(S& s, bool shown, const char* what, int frames)
{
    s.call(shown ? &P::fn_openShown : &P::fn_openHidden);
    s.frames(frames);
    const dil::Rect fr = dil::popup_top_frame();
    const dil::Popup& p = dil::popup_for(&s->menu());
    printf("%s (last row %s, %d frames): popup %.1fx%.1f, content %.1f high\n", what, shown ? "shown" : "hidden",
           frames, fr.w, fr.h, p.content ? p.content->frame.h : -1.0f);
    if (getenv("MENU_PROBE_DUMP"))   // the popup's items, to see which are laid out
        dump(p.content, 1);
    s.key(K::Key_Escape);
    s.frames(10);
    return fr.h;
}

DIL_TEST_SUITE_HOOKS(MenuHiddenRow, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

// Opened with the row, then without it: shorter by a row the second time --
// as short as a menu opened without it from the start.
DIL_TEST(MenuHiddenRow, hidden_after_shown)
{
    S s(opts());
    s.frames(3);
    const float with    = open_height(s, true, "first", 10);
    const float without = open_height(s, false, "second", 10);
    const float again   = open_height(s, true, "third", 10);
    printf("with %.1f, without %.1f, with again %.1f\n", with, without, again);
    COMPARE(without < with - 1.0f, true);
    COMPARE(again > without + 1.0f, true);
}

DIL_TEST(MenuHiddenRow, hidden_from_the_start)
{
    S s(opts());
    s.frames(3);
    const float without = open_height(s, false, "first", 10);
    const float with    = open_height(s, true, "second", 10);
    printf("without %.1f, with %.1f\n", without, with);
    COMPARE(without < with - 1.0f, true);
}

// The first frame after the opening already the right size (an app's
// menu is a window of its own, sized as it opens).
DIL_TEST(MenuHiddenRow, right_at_the_first_frame)
{
    S s(opts());
    s.frames(3);
    const float with    = open_height(s, true, "first", 1);
    const float without = open_height(s, false, "second", 1);
    printf("with %.1f, without %.1f (one frame each)\n", with, without);
    COMPARE(without < with - 1.0f, true);
}

// The open menu's ScrollView: the Flickable under the popup's content.
static dil::Flickable* menu_scroll(S& s)
{
    std::vector<dil::Item*> todo;
    if (dil::Item* c = dil::popup_for(&s->menu()).content)
        todo.push_back(c);
    while (!todo.empty())
    {
        dil::Item* it = todo.back();
        todo.pop_back();
        if (dynamic_cast<dil::ScrollView*>(it))
            return it->as_flickable();
        if (const std::vector<dil::Item*>* k = it->child_list())
            todo.insert(todo.end(), k->begin(), k->end());
    }
    return nullptr;
}

// 2026-12-14: a menu whose rows all fit took a swipe all the same and was
// pulled about inside its card (its ScrollView took every drag on its axis);
// written Flickable.AutoFlickIfNeeded, it scrolls only when the room cut it
// short.
DIL_TEST(MenuHiddenRow, swiped_only_when_cut_short)
{
    S s(opts());
    s.frames(3);
    s.call(&P::fn_openShown);
    s.frames(10);
    dil::Flickable* sv = menu_scroll(s);
    EXPECT2(sv != nullptr, "the menu's ScrollView");
    if (!sv)
        return;
    const bool fits = !sv->can_flick_v();
    // A finger dragged down through the first row: the most the rows were
    // pulled from their place while it was down.
    const float x = 150.0f, y = 115.0f;
    float       most = 0.0f;
    s.press(1, x, y);
    for (int i = 1; i <= 12; ++i)
    {
        s.move(1, x, y + 60.0f * i / 12.0f);
        most = fmaxf(most, fabsf(sv->content_y()));
    }
    s.release(1, x, y + 60.0f);
    s.frames(30);
    printf("all rows fit: can flick %d, pulled %.1fpx\n", fits ? 0 : 1, most);
    COMPARE(fits, true);
    COMPARE(most < 0.5f, true);
}

DIL_TEST(MenuHiddenRow, cut_short_still_scrolls)
{
    // A window too short for the three rows: the popup cuts the menu to it.
    dil::test::ScreenOptions o = opts();
    o.height = 110.0f;
    S s(o);
    s.frames(3);
    s.call(&P::fn_openShown);
    s.frames(10);
    dil::Flickable* sv = menu_scroll(s);
    EXPECT2(sv != nullptr, "the menu's ScrollView");
    if (!sv)
        return;
    const dil::Rect fr = dil::popup_top_frame();
    printf("cut short: popup %.1fx%.1f at y %.1f, can flick %d, max %.1f\n", fr.w, fr.h, fr.y,
           sv->can_flick_v() ? 1 : 0, sv->max_y());
    COMPARE(sv->can_flick_v(), true);
    COMPARE(sv->max_y() > 0.5f, true);
    // A finger dragged up from near the bottom moves the rows towards the end.
    const float x = fr.x + fr.w * 0.5f, y = fr.y + fr.h - 5.0f;
    s.press(1, x, y);
    for (int i = 1; i <= 12; ++i)
        s.move(1, x, y - 60.0f * i / 12.0f);
    const float at = sv->content_y();
    s.release(1, x, y - 60.0f);
    s.frames(30);
    printf("cut short: dragged up, contentY %.1f\n", at);
    COMPARE(at > 0.5f, true);
}

} // namespace menuhidden
