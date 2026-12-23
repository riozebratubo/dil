// Controls review 2026-11-23f:
// controls at a large text size, with a real face so text measures.
// Every shown Text inside each control must sit inside it, fit its own box
// and not be elided, at 100%, at 200% and after a change from one to the
// other while the screen is up; the same for an open Menu, Dialog and
// ComboBox list. Two failed before the fixes: a Menu never grew past
// menuWidth (dil_popup.cpp took the least width as the most, and MenuItem
// had no implicitWidth), and Fluent's Tumbler kept 32 dp rows under 36 px
// lines at 200% (texts_fit_at_scale_2 in -Style fluent).
//
//   .\tests\controls-core\review-1123f-dtest.ps1
#include "review-1123f-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_screen.h"
#include "dil/render/dil_font.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace r1123f {

using P = ui::Review1123fScale;
using S = Screen<P>;

// The app's text size for one test, put back however the test ends.
struct FontScale
{
    explicit FontScale(float f) { dil::screen::set_app_font_scale(f); }
    ~FontScale() { dil::screen::set_app_font_scale(1.0f); }
};

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    static dil::font::Face* face = nullptr;
    if (!tried)
    {
        tried = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)   // tests/controls-core/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    EXPECT2(face != nullptr, "the bundled RobotoFlex face");
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 1400.0f;
    o.height = 1400.0f;
    o.scale  = 1.0f;
    return o;
}

// Every shown Text under `it`: inside `box`, as tall as its lines, not elided.
static int check_texts(dil::Item* it, const dil::Rect& box, const char* name)
{
    int bad = 0;
    if (!it || !it->effective_visible())
        return 0;
    if (auto* t = dynamic_cast<dil::Text*>(it))
    {
        if (!t->text.empty())
        {
            const dil::Rect f = t->frame;
            const bool inside = f.x >= box.x - 1 && f.y >= box.y - 1 && f.x + f.w <= box.x + box.w + 1 &&
                                f.y + f.h <= box.y + box.h + 1;
            const bool tall  = t->content_height() <= f.h + 1.0f;
            const bool whole = !t->truncated();
            if (!inside || !tall || !whole)
            {
                printf("  %s: Text '%s' %.1f,%.1f %.1fx%.1f content_h %.1f elided %d, box %.1f,%.1f %.1fx%.1f\n", name,
                       t->text.c_str(), f.x, f.y, f.w, f.h, t->content_height(), (int)t->truncated(), box.x, box.y,
                       box.w, box.h);
                ++bad;
            }
        }
    }
    if (auto* kids = it->child_list())
        for (dil::Item* k : *kids)
            bad += check_texts(k, box, name);
    return bad;
}

static const char* kIds[] = { "bt", "cb", "rb", "sw", "tbn", "rbn", "dbn", "idl", "cdl", "sdl", "lb", "co",
                              "sp", "tf", "ta", "tb", "gb", "tlb", "mb", "tu", "fr", "pn", "dtb" };

static int check_all(S& s)
{
    int bad = 0;
    for (const char* id : kIds)
    {
        dil::Item* it = s.find(std::string("#") + id).item();
        bad += check_texts(it, it->frame, id);
    }
    return bad;
}

template <class Owner> static int check_popup(Owner* owner, const char* name, dil::Rect* frame = nullptr)
{
    dil::Popup& p = dil::popup_for(owner);
    if (!p.content)
    {
        printf("%s: no content\n", name);
        return 1;
    }
    const dil::Rect fr = dil::popup_top_frame();
    if (frame)
        *frame = fr;
    printf("%s: %.1f,%.1f %.1fx%.1f\n", name, fr.x, fr.y, fr.w, fr.h);
    return check_texts(p.content, fr, name);
}

DIL_TEST_SUITE_HOOKS(Ctl1123f, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(Ctl1123f, texts_fit_at_scale_1)
{
    FontScale f(1.0f);
    S s(opts());
    s.frames(3);
    COMPARE(check_all(s), 0);
}

DIL_TEST(Ctl1123f, texts_fit_at_scale_2)
{
    FontScale f(2.0f);
    S s(opts());
    s.frames(3);
    COMPARE(check_all(s), 0);
}

DIL_TEST(Ctl1123f, texts_follow_a_scale_change)
{
    FontScale f(1.0f);
    S s(opts());
    s.frames(3);
    dil::screen::set_app_font_scale(2.0f);
    s.frames(3);
    COMPARE(check_all(s), 0);
}

DIL_TEST(Ctl1123f, popups_fit_at_scale_2)
{
    FontScale f(2.0f);
    S s(opts());
    s.frames(3);
    int bad = 0;
    s.call(&P::fn_openMenu);
    s.frames(10);
    bad += check_popup(&s->menu(), "menu");
    s.key(K::Key_Escape);
    s.frames(10);
    s.call(&P::fn_openDialog);
    s.frames(20);
    bad += check_popup(&s->dlg(), "dialog");
    s.key(K::Key_Escape);
    s.frames(20);
    s.call(&P::fn_openCombo);
    s.frames(10);
    bad += check_popup(&s->co(), "combo");
    COMPARE(bad, 0);
}

DIL_TEST(Ctl1123f, open_menu_follows_a_scale_change)
{
    FontScale f(1.0f);
    S s(opts());
    s.frames(3);
    s.call(&P::fn_openMenu);
    s.frames(10);
    dil::screen::set_app_font_scale(2.0f);
    s.frames(10);
    COMPARE(check_popup(&s->menu(), "menu"), 0);
}

// A Menu is at least menuWidth and grows to its widest row (the reference's
// max(background, content)), but material2's (menuFixedWidth) is exactly
// menuWidth and elides, as the own Material Menu does.
DIL_TEST(Ctl1123f, menus_grow_to_long_rows)
{
    FontScale f(1.0f);
    S s(opts());
    s.frames(3);
    dil::Rect r;
    s.call(&P::fn_openMenu);
    s.frames(10);
    check_popup(&s->menu(), "short", &r);
    COMPARE(r.w >= (float)s->menuWidth() - 0.5f, true);
    s.key(K::Key_Escape);
    s.frames(10);
    if (s->menuFixed())
    {
        printf("this style's menus are menuWidth exactly, long rows elided\n");
        return;
    }
    int bad = 0;
    s.call(&P::fn_openMenuLong);
    s.frames(10);
    bad += check_popup(&s->menuLong(), "plain");
    s.key(K::Key_Escape);
    s.frames(10);
    s.call(&P::fn_openMenuLongC);
    s.frames(10);
    bad += check_popup(&s->menuLongC(), "checkable");
    COMPARE(bad, 0);
}

} // namespace r1123f
