// The seventh audit: what a screen reader is told about every page, and the
// pages at display scales between the whole ones.
//
//   tree   a11y-<page>.txt in DIL_AUDIT_OUT: one line a node of
//          dil::a11y::tree(), indented by depth:
//            role | name | description | flags | x,y,w,h
//          (flags: c clickable, a adjustable, k checkable, K checked,
//          d disabled, f focused). Needs dtest-run.ps1 -Accessibility.
//   scale  z-<page>-<scale>-light.png: the page at 1.25, 1.5 and 1.75.
//
//   .\tools\controls-audit\pictures\shoot-seven.ps1 [-Only tree|scale]
#include "audit-seven.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_a11y.h"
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
#include <vector>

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

static dil::font::Face* face()
{
    static dil::font::Face* f = nullptr;
    static bool tried = false;
    if (!tried)
    {
        tried = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    return f;
}

static dil::test::ScreenOptions opts(float w, float h, float scale)
{
    if (dil::font::Face* f = face())
        dil::font::set_default(f, 16.0f * scale);
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = scale;
    return o;
}

template <class S>
static auto set_show(S& s, int show, int) -> decltype(s->set_show(show), void())
{
    s->set_show(show);
}
template <class S>
static void set_show(S&, int, long) {}

static std::string one_line(std::string s)
{
    for (char& ch : s)
        if (ch == '\n' || ch == '\r' || ch == '|')
            ch = ' ';
    return s;
}

static void write_tree(dil::Item& root, const std::string& name)
{
    const std::vector<dil::a11y::Node> nodes = dil::a11y::tree(root);
    FILE* f = fopen((out_dir() + "/a11y-" + name + ".txt").c_str(), "wb");
    if (!f)
        return;
    for (const dil::a11y::Node& n : nodes)
    {
        int depth = 0;
        for (int p = n.parent; p >= 0; p = nodes[(size_t)p].parent)
            ++depth;
        std::string flags;
        if (n.clickable)  flags += 'c';
        if (n.adjustable) flags += 'a';
        if (n.checkable)  flags += 'k';
        if (n.checked)    flags += 'K';
        if (!n.enabled)   flags += 'd';
        if (n.focused)    flags += 'f';
        fprintf(f, "%*s%s | %s | %s | %s | %.0f,%.0f,%.0f,%.0f\n", depth * 2, "",
                dil::a11y::role_name(n.role), one_line(n.name).c_str(), one_line(n.description).c_str(),
                flags.c_str(), n.bounds.x, n.bounds.y, n.bounds.w, n.bounds.h);
    }
    fclose(f);
}

template <class T>
static void tree(const char* name, int show = 0, float w = 412.0f, float h = 900.0f)
{
    if (!wanted("tree"))
        return;
    ui::Theme::set_dark(false);
    Screen<T> s(opts(w, h, 1.0f));
    s.set_size(w, h);
    s.frames(3);
    ui::Theme::set_dark(false);
    s.frames(8);
    if (show > 0)
        set_show(s, show, 0);
    s.advance(900);
    s.frames(10);
    write_tree(s.root(), name);
}

template <class T>
static void scaled(const char* name, int show = 0, float w = 412.0f, float h = 900.0f)
{
    if (!wanted("scale"))
        return;
    static const float kScales[] = { 1.25f, 1.5f, 1.75f };
    for (float scale : kScales)
    {
        ui::Theme::set_dark(false);
        Screen<T> s(opts(w, h, scale));
        s.set_size(w, h);
        s.frames(3);
        ui::Theme::set_dark(false);
        s.frames(8);
        if (show > 0)
            set_show(s, show, 0);
        s.advance(900);
        s.frames(10);
        char tag[16];
        snprintf(tag, sizeof tag, "%.0f", scale * 100.0f);
        s.grab().matches(out_dir() + "/z-" + name + "-" + tag + "-light.png");
    }
    if (dil::font::Face* f = face())
        dil::font::set_default(f, 16.0f);
}

DIL_TEST(AuditSeven, trees)
{
    tree<ui::GalleryButtons>("buttons");
    tree<ui::GalleryChecks>("checks");
    tree<ui::GalleryText>("text");
    tree<ui::GalleryCode>("code");
    tree<ui::GallerySliders>("sliders");
    tree<ui::GalleryTime>("time");
    tree<ui::GalleryTime24>("time24");
    tree<ui::GalleryColor>("color");
    tree<ui::GalleryColor>("color-dialog", 1);
    tree<ui::GalleryIndicators>("indicators");
    tree<ui::GalleryIndicators>("indicators-tip", 1);
    tree<ui::GalleryContainers>("containers");
    tree<ui::GallerySplit>("split");
    tree<ui::GalleryNavigation>("navigation");
    tree<ui::GalleryNavigation>("navigation-drawer", 1);
    tree<ui::GalleryStack>("stack");
    tree<ui::GalleryStack>("stack-detail", 1);
    tree<ui::GalleryPopups>("popups");
    for (int i = 1; i <= 6; ++i)
        tree<ui::GalleryPopups>(("popups-" + std::to_string(i)).c_str(), i);
    tree<ui::GalleryDelegates>("delegates");
    tree<ui::AuditDates>("x-dates");
    tree<ui::AuditDateRange>("x-daterange");
    tree<ui::AuditDateTime>("x-datetime");
    tree<ui::AuditNav>("x-nav", 0, 412, 520);
    tree<ui::AuditFields>("x-fields");
    tree<ui::AuditDisabled>("x-disabled");
    tree<ui::AuditLoading>("x-loading", 0, 412, 420);
    tree<ui::AuditSheet>("x-sheet", 1, 412, 520);
    tree<ui::FiveSuite>("n-suite-bar", 0, 412, 520);
    tree<ui::FiveSuite>("n-suite-rail", 0, 700, 520);
    tree<ui::FiveEditBar>("n-editbar", 0, 412, 260);
    tree<ui::FiveEditBar>("n-editbar-edit", 1, 412, 260);
    tree<ui::FiveTools>("n-tools");
    for (int i = 1; i <= 6; ++i)
        tree<ui::FivePickers>(("n-pick-" + std::to_string(i)).c_str(), i, 412, 760);
    tree<ui::FivePull>("n-pull", 0, 412, 420);
    tree<ui::FiveColor>("n-color", 0, 412, 520);
    tree<ui::SixFocus>("s-focus", 0, 1160, 1500);
    for (int i = 1; i <= 9; ++i)
        tree<ui::SixShort>(("s-short-" + std::to_string(i)).c_str(), i, 740, 360);
    tree<ui::SixNew>("s-new", 1, 1000, 760);
}

DIL_TEST(AuditSeven, scales)
{
    scaled<ui::GalleryButtons>("buttons");
    scaled<ui::GalleryChecks>("checks");
    scaled<ui::GalleryText>("text");
    scaled<ui::GallerySliders>("sliders");
    scaled<ui::GalleryIndicators>("indicators");
    scaled<ui::GalleryContainers>("containers");
    scaled<ui::GalleryDelegates>("delegates");
    scaled<ui::GalleryPopups>("popups-3", 3);
    scaled<ui::AuditDates>("x-dates");
    scaled<ui::AuditFields>("x-fields");
    scaled<ui::AuditDisabled>("x-disabled");
    scaled<ui::AuditNav>("x-nav", 0, 412, 520);
    scaled<ui::FiveTools>("n-tools");
}

} // namespace audit
