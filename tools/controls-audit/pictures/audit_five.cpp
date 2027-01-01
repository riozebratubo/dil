// The fifth audit's pictures and checks (2027-01-01), into the folder
// DIL_AUDIT_OUT names. Run with -update-goldens, as audit_shots.cpp.
//
//   n-*   the pages of audit-five.dil: controls no earlier audit photographed
//   t-*   every gallery and audit-extra page at 1.5x text size (light only)
//   f-*   a page whose picture after a light/dark flip while it is up differs
//         from the picture of one started in that mode (both are kept, and
//         the count of differing pixels printed: "FLIP <page> <mode> <n>")
//
// DIL_AUDIT_ONLY: "new", "text" or "flip" -- that part alone.
//
//   .\tools\controls-audit\pictures\shoot-five.ps1
#include "audit-five.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

// dtest-run.ps1 does not link the vector icon table the pages' icons are in.
#include "dil/runtime/dil_vicon.cpp"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;

namespace audit {

static std::string out_dir()
{
    const char* e = getenv("DIL_AUDIT_OUT");
    return e ? e : ".";
}

static bool wanted(const char* what)
{
    const char* only = getenv("DIL_AUDIT_ONLY");
    return !only || !*only || std::string(only) == what;
}

static dil::test::ScreenOptions opts(float w, float h)
{
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        if (const char* lang = getenv("DIL_AUDIT_LANG"))
            if (*lang)
                dil::i18n::set_language(lang);
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
            dil::font::set_default(f, 16.0f);
    }
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

// A page as it looks `settle` frames after it was put in `mode`, having been
// started in `from` (the same mode: a fresh page; the other: a flipped one).
// Both ways run the same number of frames, so what moves by the clock is at
// the same place in the two pictures.
// set_show() on a page that has a `show` property; nothing on one without.
template <class S>
static auto set_show(S& s, int show, int) -> decltype(s->set_show(show), void())
{
    s->set_show(show);
}
template <class S>
static void set_show(S&, int, long) {}

template <class T>
static dil::test::Bitmap shot(int show, bool from, bool mode, float w, float h)
{
    ui::Theme::set_dark(from);
    Screen<T> s(opts(w, h));
    s.frames(3);
    ui::Theme::set_dark(from);
    s.frames(8);
    if (show > 0)
        set_show(s, show, 0);
    s.frames(40);
    ui::Theme::set_dark(mode);
    s.frames(60);
    return s.grab();
}

static int differing(const dil::test::Bitmap& a, const dil::test::Bitmap& b)
{
    if (a.w != b.w || a.h != b.h)
        return -1;
    int n = 0;
    for (size_t i = 0; i + 3 < a.rgba.size(); i += 4)
    {
        int d = 0;
        for (int k = 0; k < 3; ++k)
        {
            const int e = abs((int)a.rgba[i + k] - (int)b.rgba[i + k]);
            if (e > d)
                d = e;
        }
        if (d > 8)
            ++n;
    }
    return n;
}


template <class T>
static void one_show(const char* name, int show, float w = 412.0f, float h = 900.0f)
{
    if (wanted("flip"))
        for (int dark = 0; dark < 2; ++dark)
        {
            const dil::test::Bitmap fresh = shot<T>(show, dark != 0, dark != 0, w, h);
            const dil::test::Bitmap flip  = shot<T>(show, dark == 0, dark != 0, w, h);
            const int n = differing(fresh, flip);
            if (n != 0)
            {
                const std::string stem = out_dir() + "/f-" + name + (dark ? "-dark" : "-light");
                printf("FLIP %s %s %d\n", name, dark ? "dark" : "light", n);
                fflush(stdout);
                fresh.matches(stem + "-0fresh.png");
                flip.matches(stem + "-1flip.png");
            }
        }
    if (wanted("text"))
    {
        dil::screen::set_app_font_scale(1.5f);
        shot<T>(show, false, false, w, h).matches(out_dir() + "/t-" + name + "-light.png");
        dil::screen::set_app_font_scale(1.0f);
    }
}

template <class T>
static void one(const char* name, float w = 412.0f, float h = 900.0f)
{
    one_show<T>(name, 0, w, h);
}

template <class T>
static void fresh_show(const char* name, int show, float w = 412.0f, float h = 900.0f)
{
    for (int dark = 0; dark < 2; ++dark)
        shot<T>(show, dark != 0, dark != 0, w, h).matches(out_dir() + "/n-" + name + (dark ? "-dark" : "-light") + ".png");
}

template <class T>
static void fresh(const char* name, float w = 412.0f, float h = 900.0f)
{
    fresh_show<T>(name, 0, w, h);
}

DIL_TEST(AuditFive, fresh_pages)
{
    if (!wanted("new"))
        return;
    fresh<ui::FiveSuite>("suite-bar", 412, 520);
    fresh<ui::FiveSuite>("suite-rail", 700, 520);
    fresh_show<ui::FiveEditBar>("editbar", 0, 412, 260);
    fresh_show<ui::FiveEditBar>("editbar-edit", 1, 412, 260);
    fresh<ui::FiveTools>("tools");
    for (int i = 1; i <= 6; ++i)
        fresh_show<ui::FivePickers>(("pick-" + std::to_string(i)).c_str(), i, 412, 760);
    fresh<ui::FivePull>("pull", 412, 420);
    fresh<ui::FiveColor>("color", 412, 520);
    ui::Theme::set_dark(false);
}

DIL_TEST(AuditFive, flip_and_text)
{
    if (!wanted("flip") && !wanted("text"))
        return;
    one<ui::GalleryButtons>("buttons");
    one<ui::GalleryChecks>("checks");
    one<ui::GalleryText>("text");
    one<ui::GalleryCode>("code");
    one<ui::GallerySliders>("sliders");
    one<ui::GalleryTime>("time");
    one<ui::GalleryTime24>("time24");
    one<ui::GalleryColor>("color");
    one_show<ui::GalleryColor>("color-dialog", 1);
    one<ui::GalleryIndicators>("indicators");
    one_show<ui::GalleryIndicators>("indicators-tip", 1);
    one<ui::GalleryContainers>("containers");
    one<ui::GallerySplit>("split");
    one<ui::GalleryNavigation>("navigation");
    one_show<ui::GalleryNavigation>("navigation-drawer", 1);
    one<ui::GalleryStack>("stack");
    one_show<ui::GalleryStack>("stack-detail", 1);
    one<ui::GalleryPopups>("popups");
    for (int i = 1; i <= 6; ++i)
        one_show<ui::GalleryPopups>(("popups-" + std::to_string(i)).c_str(), i);
    one<ui::GalleryDelegates>("delegates");
    one<ui::AuditDates>("x-dates");
    one<ui::AuditDateRange>("x-daterange");
    one<ui::AuditDateTime>("x-datetime");
    one<ui::AuditNav>("x-nav", 412, 520);
    one<ui::AuditFields>("x-fields");
    one<ui::AuditDisabled>("x-disabled");
    one<ui::AuditLoading>("x-loading", 412, 420);
    one_show<ui::AuditSheet>("x-sheet", 1, 412, 520);
    one<ui::FiveTools>("tools");
    one<ui::FiveEditBar>("editbar", 412, 260);
    one<ui::FiveSuite>("suite-bar", 412, 520);
    for (int i = 1; i <= 6; ++i)
        one_show<ui::FivePickers>(("pick-" + std::to_string(i)).c_str(), i, 412, 760);
    ui::Theme::set_dark(false);
}

} // namespace audit
