// The attached ToolTip's shared hosts (dil_tip.h), one a window (2026-11-17).
//
// Before: one global host, the last window to make its tip took it, an item
// of any window was shown by that one, and closing it left every window with
// none. Now each window's tip registers with the item it was written in, and
// an item's tip goes to the host of its own window (dil::window_of_hook()),
// else the one registered last.
//
// Windows are stood in for by a window_of_hook over plain items: no host, no
// frames -- what is checked is which host is asked to show and to hide.

#include "tips_probe.dil.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_tip.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

namespace {

// Two windows, A and B: the items written in each, and their "WindowState"s
// (only compared, never read).
// The items live in each test's Setup: a global dil::Item outlived the
// runtime's own statics and crashed on its way out.
int               g_state_a = 0, g_state_b = 0;
const dil::Item*  g_in_a[2] = {};
const dil::Item*  g_in_b[2] = {};
bool              g_two_windows = true;

const dil::WindowState* fake_window_of(const dil::Item* it)
{
    if (!g_two_windows || !it)
        return nullptr;
    if (it == g_in_a[0] || it == g_in_a[1])
        return reinterpret_cast<const dil::WindowState*>(&g_state_a);
    if (it == g_in_b[0] || it == g_in_b[1])
        return reinterpret_cast<const dil::WindowState*>(&g_state_b);
    return nullptr;
}

// What each host was asked: "show:<text>" / "hide".
struct FakeHost
{
    std::vector<std::string> said;
};
FakeHost g_a, g_b;

void show(void* h, const dil::Ctx&, dil::Item*, const std::string& text, float after, float)
{
    static_cast<FakeHost*>(h)->said.push_back((after == dil::kTipWordsOnly ? "words:" : "show:") + text);
}

void hide(void* h, const dil::Ctx&)
{
    static_cast<FakeHost*>(h)->said.push_back("hide");
}

std::string last(const FakeHost& h) { return h.said.empty() ? std::string("-") : h.said.back(); }

struct Setup
{
    dil::Rectangle   a_root, a_item, b_root, b_item;
    dil::TipAttached ta, tb;
    dil::Ctx         c{};

    Setup()
    {
        g_two_windows = true;
        g_in_a[0] = &a_root;
        g_in_a[1] = &a_item;
        g_in_b[0] = &b_root;
        g_in_b[1] = &b_item;
        dil::set_window_of_hook(&fake_window_of);
        a_item.tip = &ta;
        b_item.tip = &tb;
        g_a.said.clear();
        g_b.said.clear();
        dil::tip_host(&g_a, &a_root, &show, &hide);
        dil::tip_host(&g_b, &b_root, &show, &hide);
    }
    ~Setup()
    {
        dil::tip_host_drop(&g_a);
        dil::tip_host_drop(&g_b);
        a_item.tip = nullptr;
        b_item.tip = nullptr;
        dil::set_window_of_hook(nullptr);
        g_in_a[0] = g_in_a[1] = g_in_b[0] = g_in_b[1] = nullptr;
    }
};

} // namespace

DIL_TEST(Tips, item_shown_by_its_own_windows_tip)
{
    Setup s;
    dil::tip_text(s.c, s.a_item, "A tip");
    dil::tip_visible(s.c, s.a_item, true);
    EXPECT2(last(g_a) == "show:A tip", "window A's item is shown by A's tip, got " + last(g_a));
    EXPECT2(g_b.said.empty(), "B's tip (registered last) is not asked, got " + last(g_b));

    dil::tip_text(s.c, s.b_item, "B tip");
    dil::tip_visible(s.c, s.b_item, true);
    EXPECT2(last(g_b) == "show:B tip", "window B's item is shown by B's tip, got " + last(g_b));
    EXPECT2(last(g_a) == "hide", "moving to B's item takes A's tip down, got " + last(g_a));

    dil::tip_visible(s.c, s.b_item, false);
    EXPECT2(last(g_b) == "hide", "visible false takes B's tip down, got " + last(g_b));
}

DIL_TEST(Tips, closing_one_window_keeps_the_others_tip)
{
    Setup s;
    // B made its tip last: before, dropping it left no host at all, and
    // dropping A's (not the global one) did nothing while A's items went to B.
    dil::tip_host_drop(&g_b);
    dil::tip_text(s.c, s.a_item, "still");
    dil::tip_visible(s.c, s.a_item, true);
    EXPECT2(last(g_a) == "show:still", "A's tip works after B's window closed, got " + last(g_a));
    dil::tip_visible(s.c, s.a_item, false);
    EXPECT2(last(g_a) == "hide", "and goes down, got " + last(g_a));

    // An item of a window with no tip of its own: the one registered last.
    dil::tip_text(s.c, s.b_item, "orphan");
    dil::tip_visible(s.c, s.b_item, true);
    EXPECT2(last(g_a) == "show:orphan", "an item of a window with no tip falls back, got " + last(g_a));
}

DIL_TEST(Tips, one_window_app_unchanged)
{
    Setup s;
    // No Window element: no hook, every item is the app's own window's.
    g_two_windows = false;
    dil::tip_show(s.c, s.a_item, "now", -1.0f);
    EXPECT2(last(g_b) == "show:now", "with one window the last tip registered shows, got " + last(g_b));
    dil::tip_hide(s.c, s.a_item);
    EXPECT2(last(g_b) == "hide", "and hides, got " + last(g_b));
}

// Review 2026-11-21d: ToolTip.text changing while the tip is up was a fresh
// showing -- a tip that had timed out came back, and one that was up had its
// timeout restarted. Now it is the new words alone (kTipWordsOnly), which the
// shared ToolTip takes without opening or restarting anything; and nothing at
// all once the tip is someone else's or down.
DIL_TEST(Tips, new_words_are_not_a_new_showing)
{
    Setup s;
    dil::tip_text(s.c, s.a_item, "45%");
    dil::tip_visible(s.c, s.a_item, true);
    EXPECT2(last(g_a) == "show:45%", "shown, got " + last(g_a));
    dil::tip_text(s.c, s.a_item, "46%");
    EXPECT2(last(g_a) == "words:46%", "new words while up are only words, got " + last(g_a));
    EXPECT2(g_a.said.size() == 2, "and nothing else, got " + std::to_string(g_a.said.size()) + " calls");

    dil::tip_visible(s.c, s.a_item, false);
    EXPECT2(last(g_a) == "hide", "down, got " + last(g_a));
    const size_t before = g_a.said.size();
    dil::tip_text(s.c, s.a_item, "47%");
    EXPECT2(g_a.said.size() == before, "new words while down ask nothing, got " + last(g_a));
}

// The probe's two Windows each made a tip: they build, and register and drop
// cleanly beside the stand-ins above.
DIL_TEST(Tips, windows_with_tips_build)
{
    dil::test::Screen<ui::TipsProbe> s;
    EXPECT2(true, "a screen with two Windows holding ToolTip.* builds and lays out");
}

DIL_TEST(Tips, destroyed_attached_hides_its_tip)
{
    Setup s;
    {
        dil::TipAttached gone;
        s.a_item.tip = &gone;
        dil::tip_text(s.c, s.a_item, "bye");
        dil::tip_visible(s.c, s.a_item, true);
        EXPECT2(last(g_a) == "show:bye", "shown, got " + last(g_a));
        s.a_item.tip = &s.ta;
    }
    EXPECT2(last(g_a) == "hide", "an item going away takes its tip down in its window, got " + last(g_a));
}
