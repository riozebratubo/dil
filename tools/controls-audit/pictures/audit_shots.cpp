// Photographs every page of audit-shots.dil, light and dark, into the folder
// DIL_AUDIT_OUT names (one PNG a page and state). Not a test of anything: it
// is run with -update-goldens so that Bitmap::matches() writes the pictures.
//
//   .\tools\controls-audit\pictures\shoot.ps1
#include "audit-shots.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

// dtest-run.ps1 does not link the vector icon table the gallery's icons are in.
#include "dil/runtime/dil_vicon.cpp"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace audit {

static std::string out_dir()
{
    const char* e = getenv("DIL_AUDIT_OUT");
    return e ? e : ".";
}

static dil::test::ScreenOptions opts(float w = 412.0f, float h = 900.0f)
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        // DIL_AUDIT_LANG: the language the pages are laid out in ("ar": right to left).
        if (const char* lang = getenv("DIL_AUDIT_LANG"))
            if (*lang)
                dil::i18n::set_language(lang);
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tools/controls-audit/pictures/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
            dil::font::set_default(f, 16.0f);
    }
    // DIL_AUDIT_WIDTH: the pages of the usual phone width at this one instead.
    if (const char* ww = getenv("DIL_AUDIT_WIDTH"))
        if (atof(ww) > 0.0 && w == 412.0f)
            w = (float)atof(ww);
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

template <class S>
static void save(S& s, const std::string& name)
{
    s.grab().matches(out_dir() + "/" + name + ".png");
}

// One page, light then dark; `prep` puts it in the state to photograph.
template <class T, class F>
static void page_with(const char* name, F prep, float w = 412.0f, float h = 900.0f)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        // Theme.dark itself, not the page's `dark`: simple starts dark, so a
        // page told dark: false there sees no change and stays dark.
        // Set again once the window is up: an ApplicationWindow whose style
        // follows the system writes Screen.darkMode into it as it starts.
        ui::Theme::set_dark(dark != 0);
        Screen<T> s(opts(w, h));
        s.frames(3);
        ui::Theme::set_dark(dark != 0);
        s.frames(8);
        prep(s);
        s.frames(40);
        save(s, std::string(name) + (dark ? "-dark" : "-light"));
    }
}

template <class T>
static void page(const char* name, float w = 412.0f, float h = 900.0f)
{
    page_with<T>(name, [](Screen<T>&) {}, w, h);
}

template <class T>
static void page_show(const char* name, int show, float w = 412.0f, float h = 900.0f)
{
    page_with<T>(name, [show](Screen<T>& s) { s->set_show(show); }, w, h);
}

DIL_TEST(Audit, gallery)
{
    page<ui::GalleryButtons>("buttons");
    page<ui::GalleryChecks>("checks");
    page<ui::GalleryText>("text");
    page<ui::GalleryCode>("code");
    page<ui::GallerySliders>("sliders");
    page<ui::GalleryTime>("time");
    page<ui::GalleryTime24>("time24");
    page<ui::GalleryColor>("color");
    page_show<ui::GalleryColor>("color-dialog", 1);
    page<ui::GalleryIndicators>("indicators");
    page_show<ui::GalleryIndicators>("indicators-tip", 1);
    page<ui::GalleryContainers>("containers");
    page<ui::GallerySplit>("split");
    page<ui::GalleryNavigation>("navigation");
    page_show<ui::GalleryNavigation>("navigation-drawer", 1);
    page<ui::GalleryStack>("stack");
    page_show<ui::GalleryStack>("stack-detail", 1);
    page<ui::GalleryPopups>("popups");
    for (int i = 1; i <= 6; ++i)
        page_show<ui::GalleryPopups>(("popups-" + std::to_string(i)).c_str(), i);
    page<ui::GalleryDelegates>("delegates");
}

DIL_TEST(Audit, extra)
{
    page<ui::AuditDates>("x-dates");
    page<ui::AuditDateRange>("x-daterange");
    page<ui::AuditDateTime>("x-datetime");
    page<ui::AuditNav>("x-nav", 412, 520);
    page<ui::AuditFields>("x-fields");
    page<ui::AuditDisabled>("x-disabled");
    page<ui::AuditLoading>("x-loading", 412, 420);
    page_show<ui::AuditSheet>("x-sheet", 1, 412, 520);
}

// AuditStates' controls, each at rest, under the mouse, held down and with
// the keyboard's focus: one small picture a control and state, which
// states.py lays out as a table.
static const char* const kStates[] = {
    "Button:nth(0)", "Button:nth(1)", "Button:nth(2)", "CheckBox", "RadioButton", "Switch",
    "TextField:nth(0)", "ComboBox", "Slider", "ItemDelegate", "SpinBox", "TabButton:nth(0)",
};
static const char* const kStateNames[] = {
    "button", "highlighted", "flat", "checkbox", "radio", "switch",
    "textfield", "combobox", "slider", "delegate", "spinbox", "tab",
};

static dil::Rect around(const dil::Rect& r)
{
    const float m = 8.0f;
    dil::Rect o{ r.x - m, r.y - m, r.w + m * 2.0f, r.h + m * 2.0f };
    if (o.w > 240.0f)
        o.w = 240.0f;
    return o;
}

DIL_TEST(Audit, states)
{
    using S = Screen<ui::AuditStates>;
    const int n = (int)(sizeof kStates / sizeof kStates[0]);
    for (int dark = 0; dark < 2; ++dark)
    {
        const std::string mode = dark ? "-dark" : "-light";
        auto fresh = [&](S& s) {
            s.frames(3);
            ui::Theme::set_dark(dark != 0);
            s.frames(8);
        };
        ui::Theme::set_dark(dark != 0);
        for (int i = 0; i < n; ++i)
        {
            char num[8];
            snprintf(num, sizeof num, "%02d", i);
            const std::string stem = out_dir() + "/st-" + num + "-" + kStateNames[i];
            {
                S s(opts());
                fresh(s);
                const dil::Rect r = s.find(kStates[i]).rect();
                s.grab().crop(around(r)).matches(stem + "-0rest" + mode + ".png");
                s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
                s.frames(30);
                s.grab().crop(around(r)).matches(stem + "-1hover" + mode + ".png");
                s.press(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, dil::PointerDevice::Mouse);
                s.frames(30);
                s.grab().crop(around(r)).matches(stem + "-2pressed" + mode + ".png");
                s.release(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, dil::PointerDevice::Mouse);
                s.frames(4);
            }
            {
                S s(opts());
                fresh(s);
                for (int k = 0; k <= i; ++k)
                    s.key(K::Key_Tab);
                s.frames(30);
                const dil::Rect r = s.find(kStates[i]).rect();
                s.grab().crop(around(r)).matches(stem + "-3focus" + mode + ".png");
            }
        }
    }
    ui::Theme::set_dark(false);
}

} // namespace audit
