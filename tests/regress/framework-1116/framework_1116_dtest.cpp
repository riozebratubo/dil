// Review 2026-11-16 (framework-1116.dil): a window is the same whatever goes
// on in another window of the program. One history of taps, drags and keys is
// played on a screen alone, and again with a second screen alive beside it
// that takes touches, cancels and keys of its own between the first one's
// frames; what the first one says after each step must be the same.
//
// The two screens' clocks go frame for frame, as two windows of one host do.
//
//   .\tests\regress\framework-1116\framework-1116-dtest.ps1
//
// R1116_SEEDS=<n> plays that many random histories instead of the few kept here.
#include "framework-1116.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Screen;

namespace {

struct Rng
{
    uint32_t s;
    uint32_t next()
    {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
    int pick(int n) { return (int)(next() % (uint32_t)n); }
};

using P = ui::R1116Two;

struct KeyOp { const char* name; int key; int mods; const char* text; };
const KeyOp kKeys[] = {
    { "Tab", dil::keys::Key_Tab, 0, nullptr },
    { "Tab", dil::keys::Key_Tab, 0, nullptr },
    { "Backtab", dil::keys::Key_Backtab, dil::keys::ShiftModifier, nullptr },
    { "Space", dil::keys::Key_Space, 0, " " },
    { "Return", dil::keys::Key_Return, 0, nullptr },
    { "Escape", dil::keys::Key_Escape, 0, nullptr },
    { "Left", dil::keys::Key_Left, 0, nullptr },
    { "Right", dil::keys::Key_Right, 0, nullptr },
    { "Up", dil::keys::Key_Up, 0, nullptr },
    { "Down", dil::keys::Key_Down, 0, nullptr },
    { "Home", dil::keys::Key_Home, 0, nullptr },
    { "End", dil::keys::Key_End, 0, nullptr },
    { "PageUp", dil::keys::Key_PageUp, 0, nullptr },
    { "PageDown", dil::keys::Key_PageDown, 0, nullptr },
    { "g", 'G', 0, "g" },
    { "7", '7', 0, "7" },
};

// What the other window does: 0 nothing (there is none), 1 touches and
// cancels, 2 keys as well.
struct Player
{
    Screen<P>&                 s;
    std::unique_ptr<Screen<P>> other;
    int                        noise;
    Rng                        nr;
    bool                       down[3] = { false, false, false };
    float                      at_x[3] = {}, at_y[3] = {};

    // One frame of the other window, and before it, now and then, something
    // done to it.
    void beside()
    {
        if (!other)
            return;
        Screen<P>&   o   = *other;
        const double now = o.now();
        if (nr.pick(100) < 45)
        {
            // Its own fingers: the system numbers a touch once, whichever
            // window it lands in.
            const int slot = 1 + nr.pick(2);
            const int id   = 4 + slot;
            const int k    = nr.pick(100);
            if (!down[slot] && k < 70)
            {
                at_x[slot] = (float)(4 + nr.pick(392));
                at_y[slot] = (float)(4 + nr.pick(700));
                dil::input::press(id, at_x[slot], at_y[slot], now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f,
                                  o.session());
                down[slot] = true;
            }
            else if (down[slot] && k < 35)
            {
                at_x[slot] += (float)(nr.pick(121) - 60);
                at_y[slot] += (float)(nr.pick(61) - 30);
                dil::input::move(id, at_x[slot], at_y[slot], now, dil::PointerDevice::Touch, 1.0f, o.session());
            }
            else if (down[slot] && k < 85)
            {
                dil::input::release(id, at_x[slot], at_y[slot], now, dil::PointerDevice::Touch, dil::kLeftButton,
                                    o.session());
                down[slot] = false;
            }
            else if (k >= 94)
            {
                dil::input::cancel(now, o.session());
                down[1] = down[2] = false;
            }
            else if (noise >= 2)
            {
                const KeyOp& ko = kKeys[nr.pick((int)(sizeof kKeys / sizeof *kKeys))];
                dil::input::key(true, ko.key, ko.mods, ko.text ? ko.text : "", false, now, o.session());
                dil::input::key(false, ko.key, ko.mods, ko.text ? ko.text : "", false, now, o.session());
            }
        }
        o.frame();
    }
    void frames(int n)
    {
        for (int i = 0; i < n; ++i)
        {
            s.frame();
            beside();
        }
    }
    void settle() { frames(50); }
    void press(float x, float y)
    {
        s.press(1, x, y);
        beside();
        frames(1);
    }
    void move(float x, float y)
    {
        s.move(1, x, y);
        beside();
        frames(1);
    }
    void release(float x, float y)
    {
        s.release(1, x, y);
        beside();
        frames(1);
    }
    bool at(const std::string& sel, float fx, float fy, float& x, float& y)
    {
        dil::test::Found f = s.find(sel);
        if (!f.valid())
            return false;
        const dil::Rect r = f.rect();
        if (r.w <= 0.0f || r.h <= 0.0f)
            return false;
        x = r.x + r.w * fx;
        y = r.y + r.h * fy;
        return true;
    }
    bool tap(const std::string& sel, float fx = 0.5f, float fy = 0.5f)
    {
        float x, y;
        if (!at(sel, fx, fy, x, y))
            return false;
        press(x, y);
        release(x, y);
        settle();
        return true;
    }
    bool drag(const std::string& sel, float fx0, float fy0, float fx1, float fy1, int hold_frames = 0)
    {
        float x0, y0, x1, y1;
        if (!at(sel, fx0, fy0, x0, y0) || !at(sel, fx1, fy1, x1, y1))
            return false;
        press(x0, y0);
        frames(hold_frames);
        for (int i = 1; i <= 8; ++i)
            move(x0 + (x1 - x0) * (float)i / 8.0f, y0 + (y1 - y0) * (float)i / 8.0f);
        release(x1, y1);
        settle();
        return true;
    }
    void key(int k, int mods = 0, const char* text = nullptr)
    {
        s.key(k, mods, text);
        beside();
        settle();
    }
};

const char* kTaps[] = { "#b0", "#b1", "#b2", "#c0", "#c1", "#sw", "#r0", "#r1", "#r2", "#cb", "#tf",
                        "#d0", "#d1", "#mo", "#go", "TabButton:nth(0)", "TabButton:nth(1)",
                        "TabButton:nth(2)", "#db" };
const char* kDrags[] = { "#sl", "#rs", "#dl", "#sw" };
const float kEnds[]  = { 0.02f, 0.5f, 0.98f };

bool has(const std::string& st, const char* what) { return st.find(what) != std::string::npos; }

std::vector<std::string> play(uint32_t seed, int noise, int ops)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    Player    p{ s, nullptr, noise, Rng{ seed * 40503u + 977u } };
    if (noise)
        p.other.reset(new Screen<P>(o));
    p.settle();
    Rng                      r{ seed * 2654435761u + 12345u };
    std::vector<std::string> out;
    out.push_back("start | " + s->fn_state());
    for (int i = 0; i < ops; ++i)
    {
        const std::string before = s->fn_state();
        const bool popup = has(before, "mn=true") || has(before, "dg=true") || has(before, "cbo=true");
        std::string what;
        const int   k = r.pick(100);
        if (popup && k < 40)
        {
            const int w = r.pick(6);
            const std::string sel = w < 3 ? "MenuItem:nth(" + std::to_string(w) + ")"
                                  : w == 3 ? "Dialog Button:nth(0)" : w == 4 ? "Dialog Button:nth(1)" : "";
            if (sel.empty())
            {
                what = "tap outside";
                p.press(396.0f, 896.0f);
                p.release(396.0f, 896.0f);
                p.settle();
            }
            else
                what = (p.tap(sel) ? "tap " : "no ") + sel;
        }
        else if (!popup && k < 35)
        {
            const char* sel = kTaps[r.pick((int)(sizeof kTaps / sizeof *kTaps))];
            what = std::string(p.tap(sel) ? "tap " : "no ") + sel;
        }
        else if (!popup && k < 42)
        {
            const float fx = r.pick(3) == 0 ? 0.08f : r.pick(2) ? 0.5f : 0.92f;
            what = std::string(p.tap("#sp", fx, 0.5f) ? "tap " : "no ") + "#sp@" + std::to_string(fx);
        }
        else if (!popup && k < 55)
        {
            const char* sel = kDrags[r.pick((int)(sizeof kDrags / sizeof *kDrags))];
            const float a = kEnds[r.pick(3)], b = kEnds[r.pick(3)];
            what = std::string(p.drag(sel, a, 0.5f, b, 0.5f) ? "drag " : "no ") + sel + " " +
                   std::to_string(a) + ">" + std::to_string(b);
        }
        else if (!popup && k < 58)
        {
            what = std::string(p.drag("#db", 0.5f, 0.5f, 0.5f, 0.5f, 30) ? "hold " : "no ") + "#db";
        }
        else
        {
            const KeyOp& ko = kKeys[r.pick((int)(sizeof kKeys / sizeof *kKeys))];
            p.key(ko.key, ko.mods, ko.text);
            what = std::string("key ") + ko.name;
        }
        out.push_back(what + " | " + s->fn_state());
    }
    return out;
}

int seeds()
{
    const char* e = getenv("R1116_SEEDS");
    return e ? atoi(e) : 8;
}

int compare(int noise, const char* name)
{
    const int n   = seeds();
    int       bad = 0;
    for (int seed = 1; seed <= n; ++seed)
    {
        const std::vector<std::string> base = play((uint32_t)seed, 0, 40);
        const std::vector<std::string> got  = play((uint32_t)seed, noise, 40);
        for (size_t i = 0; i < base.size() && i < got.size(); ++i)
            if (base[i] != got[i])
            {
                if (++bad <= 12)
                    printf("seed %d op %d, %s:\n   before  %s\n   alone   %s\n   beside  %s\n", seed, (int)i, name,
                           i ? base[i - 1].c_str() : "", base[i].c_str(), got[i].c_str());
                break;
            }
    }
    return bad;
}

} // namespace

DIL_TEST(R1116Two, touches_in_another_window_change_nothing_here)
{
    DIL_EXPECT_COMPARE(compare(1, "touches beside"), 0);
}

DIL_TEST(R1116Two, keys_in_another_window_change_nothing_here)
{
    DIL_EXPECT_COMPARE(compare(2, "touches and keys beside"), 0);
}
