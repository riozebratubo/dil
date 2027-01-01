// Photographs the pages of audit-long.dil (long labels, long text in popups,
// empty and degenerate controls), light and dark, into the folder
// DIL_AUDIT_OUT names. Run with -update-goldens, as audit_shots.cpp.
//
//   .\tools\controls-audit\pictures\shoot-long.ps1
#include "audit-long.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_input.h"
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

template <class T>
static void page_show(const char* name, int show, float w = 412.0f, float h = 900.0f)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        Screen<T> s(opts(w, h));
        s.frames(3);
        ui::Theme::set_dark(dark != 0);
        s.frames(8);
        if (show > 0)
            s->set_show(show);
        s.frames(40);
        s.grab().matches(out_dir() + "/" + name + (dark ? "-dark" : "-light") + ".png");
    }
}

// DIL_AUDIT_ONLY: "long", "odd" or a popup's number -- that page alone (to
// find which one a crash comes from).
static bool wanted(const char* what)
{
    const char* only = getenv("DIL_AUDIT_ONLY");
    return !only || !*only || std::string(only) == what;
}

DIL_TEST(AuditLong, pages)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        if (wanted("long"))
        {
            Screen<ui::AuditLong> s(opts(412.0f, 900.0f));
            s.frames(3);
            ui::Theme::set_dark(dark != 0);
            s.frames(40);
            s.grab().matches(out_dir() + "/l-long" + (dark ? "-dark" : "-light") + ".png");
        }
        if (wanted("odd"))
        {
            Screen<ui::AuditOdd> s(opts(412.0f, 900.0f));
            s.frames(3);
            ui::Theme::set_dark(dark != 0);
            s.frames(40);
            s.grab().matches(out_dir() + "/l-odd" + (dark ? "-dark" : "-light") + ".png");
        }
    }
    for (int i = 1; i <= 7; ++i)
        if (wanted(std::to_string(i).c_str()))
            page_show<ui::AuditLongPopups>(("l-pop-" + std::to_string(i)).c_str(), i, 412.0f, 700.0f);
    ui::Theme::set_dark(false);
}

} // namespace audit
