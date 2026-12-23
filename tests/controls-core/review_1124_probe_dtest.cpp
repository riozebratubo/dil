// Controls review 2026-11-24 (pass 39):
// path independence, with a real face so text draws and measures.
// - Ctl1124Theme: built dark == built light then turned dark, light -> dark ->
//   light == light, with a ComboBox, Menu or Dialog up through the flip; an
//   accent and primary set live == built with them; touched controls then
//   flipped. Failed before the fix in material2 (dialog_open_through_flip):
//   Popup, Menu and Dialog read their scrim only as they opened, and the reference
//   Material's dim colour is another one in dark. dialog_scrim_follows_while_open
//   checks scrimOpacity and dim changed while up in every style.
// - Ctl1124Resize: a window resized (or turned), popups up or not, lays out
//   and draws as one built at that size (Screen::set_size).
// - Ctl1124Edge: a ComboBox list, a Menu at a point, a Popup and a ToolTip at
//   36 places across the screen stay on it and by what opened them.
// - Ctl1124Window: a popup in a window of its own (a desktop host's) is given
//   its final window as it opens, not grown a frame later. Failed before the
//   fix: the shadow room was measured only in the window's first frame, and
//   the Fluent/Cupertino/Material You card's glow took the card's last frame
//   (the whole window) -- an app's first right click flashed the menu 160 px off.
//
//   .\tests\controls-core\review-1124-dtest.ps1 [-Style fluent]
#include "review-1124-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_screen.h"
#include "dil/render/dil_font.h"

#include <functional>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <typeinfo>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {
// What these suites change of the whole process, put back for the next suite
// in a bundle: the default face, the screen's size, the theme.
dil::screen::Metrics g_metrics;
void save_all()
{
    dtest_bundle::save_fonts();
    g_metrics = dil::screen::metrics();
}
void restore_all()
{
    dtest_bundle::restore_fonts();
    dil::screen::set_metrics(g_metrics);
    ui::Theme::set_dark(false);
}
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1124Theme, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124Resize, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124Edge, save_all, restore_all, nullptr, nullptr);


namespace r1124t {

using P = ui::Review1124Theme;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    static dil::font::Face* face = nullptr;
    if (!tried)
    {
        tried = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;
    return o;
}

static const char* kIds[] = { "bt", "btd", "bth", "btf", "btc", "cb", "cbt", "cbd", "rb", "rbd", "sw", "swo",
                              "swd", "tbn", "rbn", "dbn", "sl", "sld", "rs", "pb", "dl", "sp", "spd", "tf",
                              "tfp", "tfd", "ta", "co", "coe", "tb", "gb", "fr", "pn", "tlb", "idl", "cdl",
                              "swd2", "pi", "tu", "lb", "mb", "sc", "pbi", "bi" };

struct Shot
{
    Bitmap                    all;
    std::vector<dil::Rect>    rects;
    dil::Rect                 popup{};
};

enum Pop { None, Combo, MenuP, Dlg };

static void open_pop(S& s, Pop p)
{
    if (p == Combo) s.call(&P::fn_openCombo);
    if (p == MenuP) s.call(&P::fn_openMenu);
    if (p == Dlg)   s.call(&P::fn_openDialog);
    s.settle();
    s.idle(1000);
    s.settle();
}

// start: the theme the screen is built in; flips: dark values set after.
static Shot shoot(bool start_dark, std::vector<bool> flips, Pop pop, bool pop_first)
{
    ui::Theme::set_dark(start_dark);
    S s(opts());
    s.settle();
    if (pop_first)
        open_pop(s, pop);
    for (bool d : flips)
    {
        ui::Theme::set_dark(d);
        s.frame();
        s.settle();
        s.idle(1000);
        s.settle();
    }
    if (!pop_first)
        open_pop(s, pop);
    s.frame();
    Shot r;
    r.all = s.grab();
    for (const char* id : kIds)
        r.rects.push_back(s.find(std::string("#") + id).rect());
    if (pop != None)
        r.popup = dil::popup_top_frame();
    ui::Theme::set_dark(false);
    return r;
}

static int diff_in(const Bitmap& a, const Bitmap& b, const dil::Rect& r, int* fx, int* fy, uint32_t* ca, uint32_t* cb)
{
    int n = 0;
    int x0 = (int)r.x, y0 = (int)r.y, x1 = (int)(r.x + r.w), y1 = (int)(r.y + r.h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > a.w) x1 = a.w;
    if (y1 > a.h) y1 = a.h;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
        {
            const uint8_t* p = &a.rgba[(size_t)(y * a.w + x) * 4];
            const uint8_t* q = &b.rgba[(size_t)(y * b.w + x) * 4];
            bool d = false;
            for (int c = 0; c < 4; ++c)
                if (abs((int)p[c] - (int)q[c]) > 3)
                    d = true;
            if (d)
            {
                if (n == 0)
                {
                    *fx = x;
                    *fy = y;
                    *ca = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
                    *cb = (uint32_t)q[0] << 24 | q[1] << 16 | q[2] << 8 | q[3];
                }
                ++n;
            }
        }
    return n;
}

static int compare(const Shot& want, const Shot& got, const char* what)
{
    if (!want.all.ok() || !got.all.ok())
    {
        printf("%s: no grab\n", what);
        return 1;
    }
    int bad = 0;
    for (size_t i = 0; i < want.rects.size(); ++i)
    {
        int fx = 0, fy = 0;
        uint32_t ca = 0, cb = 0;
        const int n = diff_in(want.all, got.all, want.rects[i], &fx, &fy, &ca, &cb);
        if (n)
        {
            printf("  %s: #%s differs in %d px, first at %d,%d want %08x got %08x\n", what, kIds[i], n, fx, fy, ca, cb);
            ++bad;
        }
    }
    if (want.popup.w > 0)
    {
        int fx = 0, fy = 0;
        uint32_t ca = 0, cb = 0;
        const int n = diff_in(want.all, got.all, want.popup, &fx, &fy, &ca, &cb);
        if (n)
        {
            printf("  %s: popup differs in %d px, first at %d,%d want %08x got %08x\n", what, n, fx, fy, ca, cb);
            ++bad;
        }
    }
    int fx = 0, fy = 0;
    uint32_t ca = 0, cb = 0;
    const int n = diff_in(want.all, got.all, dil::Rect{ 0, 0, (float)want.all.w, (float)want.all.h }, &fx, &fy, &ca, &cb);
    if (n)
        printf("  %s: whole screen differs in %d px, first at %d,%d want %08x got %08x\n", what, n, fx, fy, ca, cb);
    return bad + (n ? 1 : 0);
}

DIL_TEST(Ctl1124Theme, light_then_dark_is_dark)
{
    const Shot want = shoot(true, {}, None, false);
    const Shot got  = shoot(false, { true }, None, false);
    COMPARE(compare(want, got, "L->D"), 0);
}

DIL_TEST(Ctl1124Theme, dark_then_light_is_light)
{
    const Shot want = shoot(false, {}, None, false);
    const Shot got  = shoot(true, { false }, None, false);
    COMPARE(compare(want, got, "D->L"), 0);
}

DIL_TEST(Ctl1124Theme, round_trip_is_light)
{
    const Shot want = shoot(false, {}, None, false);
    const Shot got  = shoot(false, { true, false }, None, false);
    COMPARE(compare(want, got, "L->D->L"), 0);
}

DIL_TEST(Ctl1124Theme, combo_open_through_flip)
{
    const Shot want = shoot(true, {}, Combo, false);
    const Shot got  = shoot(false, { true }, Combo, true);
    COMPARE(compare(want, got, "combo"), 0);
}

DIL_TEST(Ctl1124Theme, menu_open_through_flip)
{
    const Shot want = shoot(true, {}, MenuP, false);
    const Shot got  = shoot(false, { true }, MenuP, true);
    COMPARE(compare(want, got, "menu"), 0);
}

DIL_TEST(Ctl1124Theme, dialog_open_through_flip)
{
    const Shot want = shoot(true, {}, Dlg, false);
    const Shot got  = shoot(false, { true }, Dlg, true);
    COMPARE(compare(want, got, "dialog"), 0);
}

DIL_TEST(Ctl1124Theme, combo_opened_after_flip)
{
    const Shot want = shoot(true, {}, Combo, false);
    const Shot got  = shoot(false, { true }, Combo, false);
    COMPARE(compare(want, got, "combo-after"), 0);
}

DIL_TEST(Ctl1124Theme, menu_opened_after_flip)
{
    const Shot want = shoot(true, {}, MenuP, false);
    const Shot got  = shoot(false, { true }, MenuP, false);
    COMPARE(compare(want, got, "menu-after"), 0);
}

} // namespace r1124t

namespace r1124t {
DIL_TEST(Ctl1124Theme, sanity_dark_differs_from_light)
{
    const Shot a = shoot(true, {}, None, false);
    const Shot b = shoot(false, {}, None, false);
    printf("grab %dx%d\n", a.all.w, a.all.h);
    COMPARE_GT(compare(a, b, "sanity"), 20);
}
}

namespace r1124t {
static uint32_t px(const Bitmap& b, int x, int y)
{
    const uint8_t* p = &b.rgba[(size_t)(y * b.w + x) * 4];
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

// scrimOpacity and dim changed while the dialog is up show at once.
DIL_TEST(Ctl1124Theme, dialog_scrim_follows_while_open)
{
    S s(opts());
    s.settle();
    const uint32_t bare = px(s.grab(), 5, 995);
    open_pop(s, Dlg);
    const uint32_t dim1 = px(s.grab(), 5, 995);
    VERIFY2(dim1 != bare, "the open dialog dims the page");
    s.call(&P::fn_dimMore);
    s.settle();
    const uint32_t dim2 = px(s.grab(), 5, 995);
    printf("bare %08x dim %08x more %08x\n", bare, dim1, dim2);
    VERIFY2(dim2 != dim1, "a new scrimOpacity shows while it is up");
    s.call(&P::fn_noDim);
    s.settle();
    const uint32_t dim3 = px(s.grab(), 5, 995);
    COMPARE(dim3, bare);
}
}

namespace r1124t {
static void accent_on()
{
    ui::Theme::set_accentColor(dil::Color::rgba(0x00, 0x80, 0x70, 255));
    ui::Theme::set_customAccent(true);
    ui::Theme::set_primaryColor(dil::Color::rgba(0xd0, 0x60, 0x10, 255));
    ui::Theme::set_customPrimary(true);
}
static dil::Color g_acc, g_pri;
static bool g_ca, g_cp;
static void accent_save()
{
    g_acc = ui::Theme::accentColor(); g_pri = ui::Theme::primaryColor();
    g_ca = ui::Theme::customAccent(); g_cp = ui::Theme::customPrimary();
}
static void accent_off()
{
    ui::Theme::set_customAccent(g_ca); ui::Theme::set_customPrimary(g_cp);
    ui::Theme::set_accentColor(g_acc); ui::Theme::set_primaryColor(g_pri);
}

static Shot shoot2(std::function<void()> before, std::function<void(S&)> act, std::function<void(S&)> live, Pop pop)
{
    if (before) before();
    S s(opts());
    s.settle();
    if (act) { act(s); s.settle(); s.idle(1000); s.settle(); }
    if (pop != None) open_pop(s, pop);
    if (live) { live(s); s.frame(); s.settle(); s.idle(1000); s.settle(); }
    s.frame();
    Shot r;
    r.all = s.grab();
    for (const char* id : kIds)
        r.rects.push_back(s.find(std::string("#") + id).rect());
    if (pop != None)
        r.popup = dil::popup_top_frame();
    return r;
}

DIL_TEST(Ctl1124Theme, accent_live_is_accent_built)
{
    accent_save();
    const Shot want = shoot2(accent_on, nullptr, nullptr, None);
    accent_off();
    const Shot got = shoot2(nullptr, nullptr, [](S&) { accent_on(); }, None);
    accent_off();
    COMPARE(compare(want, got, "accent"), 0);
}

DIL_TEST(Ctl1124Theme, accent_live_with_popups)
{
    for (Pop p : { Combo, MenuP, Dlg })
    {
        accent_save();
        const Shot want = shoot2(accent_on, nullptr, nullptr, p);
        accent_off();
        const Shot got = shoot2(nullptr, nullptr, [](S&) { accent_on(); }, p);
        accent_off();
        COMPARE(compare(want, got, p == Combo ? "accent-combo" : p == MenuP ? "accent-menu" : "accent-dialog"), 0);
    }
}

// Interacted states: focus in a field, a toggled switch and checkbox, a moved
// slider, a tab picked -- then the flip.
static void interact(S& s)
{
    s.tap("#swo");
    s.tap("#cb");
    s.tap(850.0f, 25.0f);       // the second tab
    s.tap(380.0f, 22.0f);       // the slider, moved
    s.key(dil::keys::Key_Tab);  // a focus ring somewhere
}

DIL_TEST(Ctl1124Theme, interacted_then_dark)
{
    const Shot want = shoot2([] { ui::Theme::set_dark(true); }, interact, nullptr, None);
    ui::Theme::set_dark(false);
    const Shot got = shoot2(nullptr, interact, [](S&) { ui::Theme::set_dark(true); }, None);
    ui::Theme::set_dark(false);
    COMPARE(compare(want, got, "interacted"), 0);
}
}


namespace r1124r {

using P = ui::Review1124Resize;
using S = Screen<P>;

static dil::test::ScreenOptions opts(float w, float h)
{
    static bool tried = false;
    static dil::font::Face* face = nullptr;
    if (!tried)
    {
        tried = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::screen::set_size(w, h);
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

struct Node
{
    std::string path;
    dil::Rect   f;
    bool        vis;
};

static void walk(dil::Item* it, const std::string& path, std::vector<Node>& out)
{
    if (!it)
        return;
    out.push_back(Node{ path + ":" + typeid(*it).name(), it->frame, it->effective_visible() });
    if (!it->effective_visible())
        return;
    if (auto* kids = it->child_list())
    {
        int i = 0;
        for (dil::Item* k : *kids)
            walk(k, path + "/" + std::to_string(i++), out);
    }
}

enum Pop { None, Combo, MenuP, Dlg, PopP, DrawerP, Msg };
static const char* kPopName[] = { "none", "combo", "menu", "dialog", "popup", "drawer", "message" };

struct Shot
{
    std::vector<Node> page;
    std::vector<Node> pop;
    dil::Rect         popf{};
    dil::test::Bitmap img;
};

static void open_pop(S& s, Pop p)
{
    if (p == Combo)   s.call(&P::fn_openCombo);
    if (p == MenuP)   s.call(&P::fn_openMenu);
    if (p == Dlg)     s.call(&P::fn_openDialog);
    if (p == PopP)    s.call(&P::fn_openPopup);
    if (p == DrawerP) s.call(&P::fn_openDrawer);
    if (p == Msg)     s.call(&P::fn_openMsg);
    s.idle(3000);
    s.frames(3);
}

static dil::Item* top_content()
{
    // The newest open popup's content: popup_top_frame() is its frame.
    return nullptr;
}

static Shot shoot(float w0, float h0, float w1, float h1, Pop p, bool pop_first)
{
    S s(opts(w0, h0));
    s.frames(3);
    s.idle(3000);
    s.frames(3);
    if (pop_first && p != None)
        open_pop(s, p);
    if (w1 != w0 || h1 != h0)
    {
        s.set_size(w1, h1);
        s.frames(3);
        s.idle(3000);
        s.frames(3);
    }
    if (!pop_first && p != None)
        open_pop(s, p);
    Shot r;
    walk(&s.root(), "", r.page);
    if (p != None)
        r.popf = dil::popup_top_frame();
    r.img = s.grab();
    (void)top_content;
    return r;
}

static bool near(const dil::Rect& a, const dil::Rect& b)
{
    return fabsf(a.x - b.x) < 0.6f && fabsf(a.y - b.y) < 0.6f && fabsf(a.w - b.w) < 0.6f && fabsf(a.h - b.h) < 0.6f;
}

static int compare(const Shot& want, const Shot& got, const char* what)
{
    int bad = 0;
    if (want.page.size() != got.page.size())
    {
        printf("  %s: %zu items built, %zu after resize\n", what, want.page.size(), got.page.size());
        ++bad;
    }
    const size_t n = want.page.size() < got.page.size() ? want.page.size() : got.page.size();
    int shown = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const Node& a = want.page[i];
        const Node& b = got.page[i];
        const bool empty = a.f.w == 0 && a.f.h == 0 && b.f.w == 0 && b.f.h == 0;
        if (a.path != b.path || a.vis != b.vis || (a.vis && !empty && !near(a.f, b.f)))
        {
            if (shown++ < 12)
                printf("  %s: %s vis %d %.1f,%.1f %.1fx%.1f | got %s vis %d %.1f,%.1f %.1fx%.1f\n", what,
                       a.path.c_str(), (int)a.vis, a.f.x, a.f.y, a.f.w, a.f.h, b.path.c_str(), (int)b.vis, b.f.x,
                       b.f.y, b.f.w, b.f.h);
            ++bad;
        }
    }
    if (want.pop.size() != got.pop.size())
    {
        printf("  %s: popup has %zu items built, %zu after\n", what, want.pop.size(), got.pop.size());
        ++bad;
    }
    for (size_t i = 0; i < want.pop.size() && i < got.pop.size(); ++i)
    {
        const Node& a = want.pop[i];
        const Node& b = got.pop[i];
        const bool empty = a.f.w == 0 && a.f.h == 0 && b.f.w == 0 && b.f.h == 0;
        if (a.path != b.path || a.vis != b.vis || (a.vis && !empty && !near(a.f, b.f)))
        {
            if (shown++ < 24)
                printf("  %s: %s vis %d %.1f,%.1f %.1fx%.1f | got vis %d %.1f,%.1f %.1fx%.1f\n", what, a.path.c_str(),
                       (int)a.vis, a.f.x, a.f.y, a.f.w, a.f.h, (int)b.vis, b.f.x, b.f.y, b.f.w, b.f.h);
            ++bad;
        }
    }
    if (want.img.ok() && got.img.ok() && want.img.w == got.img.w && want.img.h == got.img.h)
    {
        int nd = 0, fx = -1, fy = -1, x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
        uint32_t ca = 0, cb = 0;
        for (int y = 0; y < want.img.h; ++y)
            for (int x = 0; x < want.img.w; ++x)
            {
                const uint8_t* a = &want.img.rgba[(size_t)(y * want.img.w + x) * 4];
                const uint8_t* b = &got.img.rgba[(size_t)(y * got.img.w + x) * 4];
                for (int k = 0; k < 4; ++k)
                    if (abs((int)a[k] - (int)b[k]) > 3)
                    {
                        if (!nd++)
                        {
                            fx = x;
                            fy = y;
                            ca = (uint32_t)a[0] << 24 | a[1] << 16 | a[2] << 8 | a[3];
                            cb = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
                        }
                        x0 = x < x0 ? x : x0; y0 = y < y0 ? y : y0;
                        x1 = x > x1 ? x : x1; y1 = y > y1 ? y : y1;
                        break;
                    }
            }
        if (nd)
        {
            printf("  %s: %d px differ in %d,%d..%d,%d, first at %d,%d want %08x got %08x\n", what, nd, x0, y0, x1,
                   y1, fx, fy, ca, cb);
            ++bad;
        }
    }
    if (!near(want.popf, got.popf))
    {
        printf("  %s: popup %.1f,%.1f %.1fx%.1f | got %.1f,%.1f %.1fx%.1f\n", what, want.popf.x, want.popf.y,
               want.popf.w, want.popf.h, got.popf.x, got.popf.y, got.popf.w, got.popf.h);
        ++bad;
    }
    return bad;
}

static const float BW = 900, BH = 700, SW = 400, SH = 360;

DIL_TEST(Ctl1124Resize, shrink_page)
{
    COMPARE(compare(shoot(SW, SH, SW, SH, None, false), shoot(BW, BH, SW, SH, None, false), "shrink"), 0);
}

DIL_TEST(Ctl1124Resize, grow_page)
{
    COMPARE(compare(shoot(BW, BH, BW, BH, None, false), shoot(SW, SH, BW, BH, None, false), "grow"), 0);
}

DIL_TEST(Ctl1124Resize, turn_page)
{
    COMPARE(compare(shoot(BH, BW, BH, BW, None, false), shoot(BW, BH, BH, BW, None, false), "turn"), 0);
}

DIL_TEST(Ctl1124Resize, popups_through_shrink)
{
    int bad = 0;
    for (Pop p : { Combo, MenuP, Dlg, PopP, DrawerP, Msg })
    {
        const int b = compare(shoot(SW, SH, SW, SH, p, false), shoot(BW, BH, SW, SH, p, true), kPopName[p]);
        bad += b;
    }
    COMPARE(bad, 0);
}

DIL_TEST(Ctl1124Resize, popups_through_grow)
{
    int bad = 0;
    for (Pop p : { Combo, MenuP, Dlg, PopP, DrawerP, Msg })
    {
        const int b = compare(shoot(BW, BH, BW, BH, p, false), shoot(SW, SH, BW, BH, p, true), kPopName[p]);
        bad += b;
    }
    COMPARE(bad, 0);
}

DIL_TEST(Ctl1124Resize, popups_after_shrink)
{
    int bad = 0;
    for (Pop p : { Combo, MenuP, Dlg, PopP, DrawerP, Msg })
        bad += compare(shoot(SW, SH, SW, SH, p, false), shoot(BW, BH, SW, SH, p, false), kPopName[p]);
    COMPARE(bad, 0);
}

DIL_TEST(Ctl1124Resize, sanity_sizes_differ)
{
    const Shot a = shoot(SW, SH, SW, SH, Msg, false);
    const Shot b = shoot(BW, BH, BW, BH, Msg, false);
    printf("msg popup small %.0fx%.0f big %.0fx%.0f, %zu items\n", a.popf.w, a.popf.h, b.popf.w, b.popf.h, a.pop.size());
    COMPARE_GT(compare(a, b, "sanity"), 5);
}

} // namespace r1124r



namespace r1124e {

using P = ui::Review1124Edge;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    static dil::font::Face* face = nullptr;
    if (!tried)
    {
        tried = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    return o;
}

static bool inside(const dil::Rect& f)
{
    return f.w > 1 && f.h > 1 && f.x >= -0.5f && f.y >= -0.5f && f.x + f.w <= 600.5f && f.y + f.h <= 500.5f;
}

static void settle(S& s)
{
    s.frames(3);
    s.idle(1500);
    s.frames(5);
}

DIL_TEST(Ctl1124Edge, popups_stay_on_screen)
{
    const float xs[] = { 0, 2, 225, 450, 560, 598 };
    const float ys[] = { 0, 2, 230, 400, 452, 498 };
    int bad = 0;
    for (float x : xs)
        for (float y : ys)
        {
            S s(opts());
            s->set_px(x);
            s->set_py(y);
            settle(s);
            const dil::Rect co = s.find("#co").rect();
            const dil::Rect tbr = s.find("#tb").rect();

            s.call(&P::fn_openCombo);
            settle(s);
            dil::Rect f = dil::popup_top_frame();
            const bool c_ok = inside(f) && f.x < co.x + co.w && f.x + f.w > co.x;
            if (!c_ok || (x <= 450 && y <= 452 && !inside(co)))
            {
                printf("  combo at %g,%g (box %.1f,%.1f %.1fx%.1f): list %.1f,%.1f %.1fx%.1f\n", x, y, co.x, co.y, co.w,
                       co.h, f.x, f.y, f.w, f.h);
                bad += !c_ok;
            }
            s.call(&P::fn_closeAll);
            settle(s);

            s.call(&P::fn_openMenu);
            settle(s);
            f = dil::popup_top_frame();
            // At the point, or moved in to the screen's margin (it moves a
            // top-level Menu, it does not flip it).
            const bool mx = fabsf(f.x - x) < 1 || f.x <= 17 || f.x + f.w >= 600 - 17;
            const bool my = fabsf(f.y - y) < 1 || f.y <= 17 || f.y + f.h >= 500 - 17;
            if (!inside(f) || !mx || !my)
            {
                printf("  menu at %g,%g: %.1f,%.1f %.1fx%.1f\n", x, y, f.x, f.y, f.w, f.h);
                ++bad;
            }
            s.call(&P::fn_closeAll);
            settle(s);

            s.call(&P::fn_openPop);
            settle(s);
            f = dil::popup_top_frame();
            if (!inside(f))
            {
                printf("  popup at %g,%g: %.1f,%.1f %.1fx%.1f\n", x, y, f.x, f.y, f.w, f.h);
                ++bad;
            }
            s.call(&P::fn_closeAll);
            settle(s);

            s.call(&P::fn_showTip);
            s.frames(5);
            f = dil::popup_top_frame();
            const float dy = f.y > tbr.y + tbr.h ? f.y - (tbr.y + tbr.h) : f.y + f.h < tbr.y ? tbr.y - (f.y + f.h) : 0;
            if (!inside(f) || dy > 24 || !(f.x < tbr.x + tbr.w + 300 && f.x + f.w > tbr.x - 300))
            {
                printf("  tip at %g,%g (button %.1f,%.1f %.1fx%.1f): %.1f,%.1f %.1fx%.1f\n", x, y, tbr.x, tbr.y, tbr.w,
                       tbr.h, f.x, f.y, f.w, f.h);
                ++bad;
            }
            s.call(&P::fn_closeAll);
            settle(s);
        }
    COMPARE(bad, 0);
}

} // namespace r1124e



namespace r1124w {

using P = ui::Review1124Window;
using S = Screen<P>;

dil::input::Session* win_open(dil::Popup&) { return dil::input::new_session(); }
void win_close(dil::Popup&) {}

static dil::Rect window_of(S& s, int which)
{
    double v[4] = {};
    s.call_with([&](P& p, const dil::Ctx& c) {
        for (int i = 0; i < 4; ++i)
            v[i] = p.fn_windowFrame(c, which, i);
    });
    return dil::Rect{ (float)v[0], (float)v[1], (float)v[2], (float)v[3] };
}

// The window the host is first asked for (the opener's frames only: the host
// here draws none of the popup's own) is the one it keeps once that window
// has drawn and measured what the popup throws round itself.
static void first_window_is_final(int which)
{
    static const dil::PopupHost host = { &win_open, &win_close, nullptr, true };
    dil::set_popup_host(&host);
    {
        S s(r1124e::opts());
        s.frames(3);
        if (which == 0)
            s.call(&P::fn_openMenu);
        else
            s.call(&P::fn_openGlow);
        const dil::Rect first = window_of(s, which);
        for (int i = 0; i < 4; ++i)
        {
            s.call_with([&](P& p, const dil::Ctx& c) { p.fn_windowPass(c, which); });
            s.frames(2);
        }
        const dil::Rect last = window_of(s, which);
        printf("  %s window first %.0f,%.0f %.0fx%.0f, then %.0f,%.0f %.0fx%.0f\n", which == 0 ? "menu" : "glow",
               first.x, first.y, first.w, first.h, last.x, last.y, last.w, last.h);
        DIL_VERIFY(first.w > 1.0f && first.h > 1.0f);
        DIL_COMPARE(first.x, last.x);
        DIL_COMPARE(first.y, last.y);
        DIL_COMPARE(first.w, last.w);
        DIL_COMPARE(first.h, last.h);
        s.call(&P::fn_closeAll);
    }
    dil::set_popup_host(nullptr);
}

} // namespace r1124w

DIL_TEST_SUITE_HOOKS(Ctl1124Window, save_all, restore_all, nullptr, nullptr);

// The style's Menu: its card's shadow was sized by a binding off the card's
// last frame, the whole window the first time (Fluent, Cupertino, Material You).
DIL_TEST(Ctl1124Window, menu_window_final_as_it_opens)
{
    r1124w::first_window_is_final(0);
}

// A glow wider than the usual room: measured only in the window's own first
// frame, the window was made with the usual room and grown after.
DIL_TEST(Ctl1124Window, glow_window_final_as_it_opens)
{
    r1124w::first_window_is_final(1);
}

// A window across two monitors: the host says its monitor is A, left of
// x = 400; B is right of it. A menu or a combo box's list opened from the
// part on B opened on A, pushed in to A's edge (user report 2026-11-24): it
// goes on B -- unless B has less room for it than A.
namespace r1124m {

using P = ui::Review1124Monitor;
using S = Screen<P>;

static float     g_b_height = 1000.0f;
static dil::Rect g_first{};   // the window open_one()'s popup was first made with

bool two_monitors(const void*, const dil::Rect* at, dil::Rect& out)
{
    const bool b = at && at->x + at->w * 0.5f >= 400.0f;
    out = b ? dil::Rect{ 400.0f, 0.0f, 1000.0f, g_b_height } : dil::Rect{ -1000.0f, 0.0f, 1400.0f, 1000.0f };
    return true;
}

static dil::Rect frame_of(S& s, int which)
{
    double v[4] = {};
    s.call_with([&](P& p, const dil::Ctx& c) {
        for (int i = 0; i < 4; ++i)
            v[i] = p.fn_popFrame(c, which, i);
    });
    return dil::Rect{ (float)v[0], (float)v[1], (float)v[2], (float)v[3] };
}

static const char* const kNames[] = { "menu", "button menu", "combo", "autocomplete", "palette", "tool tip" };

// Opens popup `which` (0 the context menu, 1 the button's menu, 2 the combo
// box's list, 3 the autocomplete list, 4 the palette's menu, 5 the tool tip)
// and gives back the window the host was asked for.
static dil::Rect open_one(int which, float b_height)
{
    g_b_height = b_height;
    static const dil::PopupHost host = { &r1124w::win_open, &r1124w::win_close, &two_monitors, true };
    dil::set_popup_host(&host);
    dil::Rect f{};
    {
        S s(r1124e::opts());
        s.frames(3);
        static void (P::*const kOpen[])(const dil::Ctx&) = { &P::fn_openMenu, &P::fn_openButtonMenu, &P::fn_openCombo,
                                                              &P::fn_openAuto, &P::fn_openPalette, &P::fn_openTip };
        s.call(kOpen[which]);
        // The window it is first made with is the one it keeps (review 1124's
        // popup-window fix): the other monitor is chosen before it exists.
        const dil::Rect first = frame_of(s, which);
        for (int i = 0; i < 4; ++i)
        {
            s.call_with([&](P& p, const dil::Ctx& c) { p.fn_windowPass(c, which); });
            s.frames(2);
        }
        f = frame_of(s, which);
        printf("  %s (B %.0f tall): first %.0f,%.0f %.0fx%.0f, then %.0f,%.0f %.0fx%.0f\n",
               kNames[which], b_height, first.x, first.y, first.w, first.h,
               f.x, f.y, f.w, f.h);
        g_first = first;
        s.call(&P::fn_closeAll);
        s.frames(2);
    }
    dil::set_popup_host(nullptr);
    return f;
}

// Popup `which`, opened from the part of the window on B: there, and made
// where it stays.
static void opens_on_b(int which)
{
    const dil::Rect f = open_one(which, 1000.0f);
    DIL_COMPARE(g_first.x, f.x);
    DIL_COMPARE(g_first.y, f.y);
    DIL_COMPARE(g_first.w, f.w);
    DIL_COMPARE(g_first.h, f.h);
    DIL_VERIFY(f.w > 1.0f);
    DIL_VERIFY(f.x + f.w * 0.5f >= 400.0f);   // (its window has shadow room round it)
}

} // namespace r1124m

DIL_TEST_SUITE_HOOKS(Ctl1124Monitor, save_all, restore_all, nullptr, nullptr);

DIL_TEST(Ctl1124Monitor, menu_at_point_on_its_monitor)
{
    const dil::Rect f = r1124m::open_one(0, 1000.0f);
    DIL_COMPARE(r1124m::g_first.x, f.x);   // made where it stays
    DIL_COMPARE(r1124m::g_first.y, f.y);
    DIL_COMPARE(r1124m::g_first.w, f.w);
    DIL_COMPARE(r1124m::g_first.h, f.h);
    DIL_VERIFY(f.w > 1.0f);
    DIL_VERIFY(f.x + f.w * 0.5f >= 400.0f);   // (its window has shadow room round it)
}

DIL_TEST(Ctl1124Monitor, button_menu_on_its_monitor)
{
    const dil::Rect f = r1124m::open_one(1, 1000.0f);
    DIL_COMPARE(r1124m::g_first.x, f.x);   // made where it stays
    DIL_COMPARE(r1124m::g_first.y, f.y);
    DIL_COMPARE(r1124m::g_first.w, f.w);
    DIL_COMPARE(r1124m::g_first.h, f.h);
    DIL_VERIFY(f.w > 1.0f);
    DIL_VERIFY(f.x + f.w * 0.5f >= 400.0f);   // (its window has shadow room round it)
}

DIL_TEST(Ctl1124Monitor, combo_list_on_its_monitor)
{
    const dil::Rect f = r1124m::open_one(2, 1000.0f);
    DIL_COMPARE(r1124m::g_first.x, f.x);   // made where it stays
    DIL_COMPARE(r1124m::g_first.y, f.y);
    DIL_COMPARE(r1124m::g_first.w, f.w);
    DIL_COMPARE(r1124m::g_first.h, f.h);
    DIL_VERIFY(f.w > 1.0f);
    DIL_VERIFY(f.x + f.w * 0.5f >= 400.0f);   // (its window has shadow room round it)
    DIL_VERIFY(f.y < 120.0f && f.y + f.h > 120.0f);   // at the box (under or over it, by style)
}

// B too short for the list: it stays on the window's monitor, whole.
DIL_TEST(Ctl1124Monitor, combo_list_short_monitor_keeps_window_one)
{
    const dil::Rect f = r1124m::open_one(2, 30.0f);
    DIL_COMPARE(r1124m::g_first.x, f.x);   // made where it stays
    DIL_COMPARE(r1124m::g_first.y, f.y);
    DIL_COMPARE(r1124m::g_first.w, f.w);
    DIL_COMPARE(r1124m::g_first.h, f.h);
    DIL_VERIFY(f.w > 1.0f);
    DIL_VERIFY(f.x + f.w * 0.5f < 400.0f);   // the window has shadow room round the list
}

DIL_TEST(Ctl1124Monitor, autocomplete_list_on_its_monitor)
{
    r1124m::opens_on_b(3);
}

DIL_TEST(Ctl1124Monitor, palette_menu_on_its_monitor)
{
    r1124m::opens_on_b(4);
}

DIL_TEST(Ctl1124Monitor, tool_tip_on_its_monitor)
{
    r1124m::opens_on_b(5);
}
