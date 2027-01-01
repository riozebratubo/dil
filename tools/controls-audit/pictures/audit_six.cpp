// Photographs the sixth audit's pages (audit-six.dil), light and dark, into
// the folder DIL_AUDIT_OUT names, as s-*.png. Not a test of anything: it is
// run with -update-goldens so that Bitmap::matches() writes the pictures.
//
//   .\tools\controls-audit\pictures\shoot-six.ps1
#include "audit-six.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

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

template <class S>
static auto set_show(S& s, int show, int) -> decltype(s->set_show(show), void())
{
    s->set_show(show);
}
template <class S>
static void set_show(S&, int, long) {}

template <class T>
static void page(const char* name, int show, float w, float h)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        Screen<T> s(opts(w, h));
        // Screen.width and .height are a phone's until they are set: a dialog
        // that fits itself to a short window reads them.
        s.set_size(w, h);
        s.frames(3);
        ui::Theme::set_dark(dark != 0);
        s.frames(8);
        if (show > 0)
            set_show(s, show, 0);
        s.advance(900);
        s.frames(10);
        s.grab().matches(out_dir() + "/s-" + name + (dark ? "-dark" : "-light") + ".png");
    }
    ui::Theme::set_dark(false);
}

DIL_TEST(AuditSix, surfaces)
{
    if (!wanted("surfaces"))
        return;
    page<ui::SixSurfaces>("surfaces", 0, 824, 1040);
    page<ui::SixInDialog>("in-dialog", 1, 460, 1100);
}

DIL_TEST(AuditSix, edges)
{
    if (!wanted("edges"))
        return;
    for (int i = 1; i <= 8; ++i)
        page<ui::SixEdges>(("edge-" + std::to_string(i)).c_str(), i, 412, 420);
}

DIL_TEST(AuditSix, short_window)
{
    if (!wanted("short"))
        return;
    for (int i = 1; i <= 9; ++i)
        page<ui::SixShort>(("short-" + std::to_string(i)).c_str(), i, 740, 360);
}

DIL_TEST(AuditSix, what_is_new)
{
    if (!wanted("new"))
        return;
    page<ui::SixNew>("new", 1, 1000, 760);
}

DIL_TEST(AuditSix, focus_walk)
{
    if (!wanted("focus"))
        return;
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        Screen<ui::SixFocus> s(opts(1160, 1500));
        s.set_size(1160, 1500);
        s.frames(3);
        ui::Theme::set_dark(dark != 0);
        s.frames(20);
        const std::string stem = out_dir() + "/w-focus-" + (dark ? "dark" : "light") + "-";
        s.grab().matches(stem + "00.png");
        for (int i = 1; i <= 48; ++i)
        {
            s.key(dil::keys::Key_Tab);
            s.advance(500);
            s.frames(4);
            char n[8];
            snprintf(n, sizeof n, "%02d", i);
            s.grab().matches(stem + n + ".png");
        }
    }
    ui::Theme::set_dark(false);
}

} // namespace audit
