// Review 2026-11-15 (framework-1115.dil): what a control is does not follow
// the pointer's kind, the display's scale, how many frames pass between two
// events, or how long the machine has been up.
//
//   .\tests\regress\framework-1115\framework-1115-dtest.ps1
//
// R1115_SEEDS=<n> plays that many random histories instead of the few kept
// here; R1115_OUT=<file> writes every history's states there, to compare one
// style's with another's (the styles share the controls' code).
#include "framework-1115.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Screen;

namespace {

struct Variant
{
    const char*        name;
    dil::PointerDevice dev;
    double             start;
    float              scale;
    int                gap;   // frames after each event
};

struct Rng
{
    uint32_t s;
    uint32_t next()
    {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
    int   pick(int n) { return (int)(next() % (uint32_t)n); }
};

using P = ui::R1115Parity;

template <class T>
struct Player
{
    Screen<T>& s;
    Variant    v;

    // Until nothing asks for the very next frame (a caret's blink asks for a
    // later one, for as long as it has the keyboard).
    bool busy = false;
    void settle()
    {
        s.frames(v.gap);
        for (int i = 0; i < 400; ++i)
        {
            s.frame();
            if (!dil::take_frame_wants().next)
                return;
        }
        busy = true;
    }
    void press(float x, float y)
    {
        const float k = v.scale;
        if (v.dev == dil::PointerDevice::Mouse)
            s.hover(x / k, y / k);
        s.press(v.dev == dil::PointerDevice::Mouse ? 0 : 1, x / k, y / k, v.dev);
        s.frames(v.gap);
    }
    void move(float x, float y)
    {
        s.move(v.dev == dil::PointerDevice::Mouse ? 0 : 1, x / v.scale, y / v.scale, v.dev);
        s.frames(v.gap);
    }
    void release(float x, float y)
    {
        s.release(v.dev == dil::PointerDevice::Mouse ? 0 : 1, x / v.scale, y / v.scale, v.dev);
        s.frames(v.gap);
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
    bool drag(const std::string& sel, float fx0, float fy0, float fx1, float fy1, int hold_ms = 0)
    {
        float x0, y0, x1, y1;
        if (!at(sel, fx0, fy0, x0, y0) || !at(sel, fx1, fy1, x1, y1))
            return false;
        press(x0, y0);
        if (hold_ms)
            s.advance(hold_ms);
        for (int i = 1; i <= 8; ++i)
            move(x0 + (x1 - x0) * (float)i / 8.0f, y0 + (y1 - y0) * (float)i / 8.0f);
        release(x1, y1);
        settle();
        return true;
    }
    void key(int k, int mods = 0, const char* text = nullptr)
    {
        s.key(k, mods, text);
        settle();
    }
};

const char* kTaps[] = { "#b0", "#b1", "#b2", "#c0", "#c1", "#sw", "#r0", "#r1", "#r2", "#cb", "#tf",
                        "#d0", "#d1", "#mo", "#go", "TabButton:nth(0)", "TabButton:nth(1)",
                        "TabButton:nth(2)", "#db" };
const char* kDrags[] = { "#sl", "#rs", "#dl", "#sw" };
const float kEnds[]  = { 0.02f, 0.5f, 0.98f };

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

bool has(const std::string& st, const char* what) { return st.find(what) != std::string::npos; }

std::vector<std::string> play(uint32_t seed, const Variant& v, int ops)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = v.scale;
    o.start  = v.start;
    Screen<P> s(o);
    Player<P> p{ s, v };
    p.settle();
    Rng    r{ seed * 2654435761u + 12345u };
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
            // What a popup holds, or a place beside every one of them.
            const int w = r.pick(6);
            const std::string sel = w < 3 ? "MenuItem:nth(" + std::to_string(w) + ")"
                                  : w == 3 ? "Dialog Button:nth(0)" : w == 4 ? "Dialog Button:nth(1)" : "";
            if (sel.empty())
            {
                what = "tap outside";
                p.press(396.0f * v.scale, 896.0f * v.scale);
                p.release(396.0f * v.scale, 896.0f * v.scale);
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
            // Held past the delay, and let go.
            what = std::string(p.drag("#db", 0.5f, 0.5f, 0.5f, 0.5f, 500) ? "hold " : "no ") + "#db";
        }
        else
        {
            const KeyOp& ko = kKeys[r.pick((int)(sizeof kKeys / sizeof *kKeys))];
            p.key(ko.key, ko.mods, ko.text);
            what = std::string("key ") + ko.name;
        }
        out.push_back(what + (p.busy ? " BUSY | " : " | ") + s->fn_state());
        p.busy = false;
    }
    return out;
}

const Variant kBase = { "finger", dil::PointerDevice::Touch, 0.0, 1.0f, 1 };
const Variant kOthers[] = {
    { "mouse", dil::PointerDevice::Mouse, 0.0, 1.0f, 1 },
    { "up 40 days", dil::PointerDevice::Touch, 40.0 * 86400.0, 1.0f, 1 },
    { "scale 2.625", dil::PointerDevice::Touch, 0.0, 2.625f, 1 },
    { "4 frames apart", dil::PointerDevice::Touch, 0.0, 1.0f, 4 },
};

// The state without the dial's value (` dl=N`) and without the `moved` the
// slider, the range slider and the dial said (the `sl`, `rs` and `dl` of the
// log). A mouse's press on one of them moves it there and then, as a
// desktop's does, where a finger's press waits for the drag and a tap on a
// dial turns nothing (controls review 2026-12-25c): the one thing a mouse
// and a finger are meant to do differently here -- a `moved` more, and a
// dial turned by a click -- so it is left out of that comparison. Where the
// slider and the range slider end up is still compared.
std::string without_dial(const std::string& s)
{
    std::string out = s;
    const size_t at = out.find(" dl=");
    if (at != std::string::npos)
    {
        const size_t end = out.find(' ', at + 1);
        out = out.substr(0, at) + (end == std::string::npos ? std::string() : out.substr(end));
    }
    const size_t log = out.find(" log=");
    if (log == std::string::npos)
        return out;
    std::string head = out.substr(0, log + 5), kept;
    size_t i = log + 5;
    while (i < out.size())
    {
        size_t j = out.find(' ', i);
        if (j == std::string::npos)
            j = out.size();
        const std::string word = out.substr(i, j - i);
        if (!word.empty() && word != "sl" && word != "rs" && word != "dl")
            kept += word + " ";
        i = j + 1;
    }
    return head + kept;
}

int seeds()
{
    const char* e = getenv("R1115_SEEDS");
    return e ? atoi(e) : 6;
}

} // namespace

DIL_TEST(R1115Parity, a_control_is_the_same_whatever_drives_it)
{
    const int   n    = seeds();
    const char* path = getenv("R1115_OUT");
    FILE*       f    = path ? fopen(path, "wb") : nullptr;
    int         bad  = 0;
    for (int seed = 1; seed <= n; ++seed)
    {
        const std::vector<std::string> base = play((uint32_t)seed, kBase, 60);
        if (f)
            for (size_t i = 0; i < base.size(); ++i)
                fprintf(f, "%d.%d %s\n", seed, (int)i, base[i].c_str());
        for (const Variant& v : kOthers)
        {
            const std::vector<std::string> got = play((uint32_t)seed, v, 60);
            const bool mouse = v.dev == dil::PointerDevice::Mouse;
            for (size_t i = 0; i < base.size() && i < got.size(); ++i)
                if (mouse ? without_dial(base[i]) != without_dial(got[i]) : base[i] != got[i])
                {
                    if (++bad <= 40)
                        printf("seed %d op %d, %s:\n   before  %s\n   finger  %s\n   other   %s\n", seed, (int)i, v.name,
                               i ? base[i - 1].c_str() : "", base[i].c_str(), got[i].c_str());
                    break;
                }
        }
    }
    if (f)
        fclose(f);
    DIL_EXPECT_COMPARE(bad, 0);
}

DIL_TEST(R1115Parity, tab_goes_round_every_control_and_shift_tab_back)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.frames(4);
    std::string fwd, back;
    for (int i = 0; i < 30; ++i)
    {
        s.key(dil::keys::Key_Tab);
        s.frames(2);
        fwd += s->fn_focus() + " ";
    }
    for (int i = 0; i < 30; ++i)
    {
        s.key(dil::keys::Key_Backtab, dil::keys::ShiftModifier);
        s.frames(2);
        back += s->fn_focus() + " ";
    }
    // A RangeSlider's two handles are each a stop; a set that keeps one
    // checked -- the three radio buttons, a TabBar's three tabs -- is one,
    // on its checked member, and the arrows walk it (controls review
    // 2026-12-25d: each member was a stop, DIL's own departure here).
    DIL_EXPECT_COMPARE(fwd, std::string("b0 b1 b2 c0 c1 sw r0 sl rs rs sp cb tf tb dl tm db d0 d1 mo go "
                                        "b0 b1 b2 c0 c1 sw r0 sl rs "));
    DIL_EXPECT_COMPARE(back, std::string("sl r0 sw c1 c0 b2 b1 b0 go mo d1 d0 db tm dl tb tf cb sp rs rs "
                                         "sl r0 sw c1 c0 b2 b1 b0 go "));
}

// A click on a SpinBox's number lands in its (read-only) field, and Up and
// Down step it from there: the box says it has the keyboard.
DIL_TEST(R1115Parity, a_spin_box_clicked_on_its_number_has_the_focus)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.frames(4);
    s.tap("#sp");
    s.frames(4);
    DIL_EXPECT_COMPARE(s->fn_focus(), std::string("sp"));       // "-": no control had it
    const std::string before = s->fn_state();
    s.key(dil::keys::Key_Up);
    s.frames(4);
    DIL_EXPECT(before != s->fn_state());
    DIL_EXPECT(s->fn_state().find("sp=6") != std::string::npos);
}

DIL_TEST(R1115Raf, the_time_counts_from_the_first_animation_frame)
{
    using R = ui::R1115Raf;
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    o.start  = 40.0 * 86400.0;   // a phone that has been up for 40 days
    Screen<R> s(o);
    s.frames(4);
    s.call_with([](R& r, const dil::Ctx& c) { r.fn_go(c); });
    s.frames(40);
    DIL_EXPECT_COMPARE(s->calls(), 20);
    DIL_EXPECT(s->first() >= 0.0 && s->first() < 1000.0);        // 3456000128: the host's clock
    DIL_EXPECT(s->widest() < 16.7 && s->narrowest() > 16.6);     // 0 and 256: a float's steps up there
    DIL_EXPECT(s->lastInt() >= 0 && s->lastInt() < 1000);        // -2147483648
}

// ---------------------------------------------------------------------------
// Popups in and over each other.
// ---------------------------------------------------------------------------
namespace {

using Q = ui::R1115Popups;

struct Ctl { const char* id; int in; bool text; };   // in: -1 the page, else the popup (d1 d2 m0 m1 p0)
const Ctl kCtls[] = {
    { "tf0", -1, true }, { "od1", -1, false }, { "om0", -1, false }, { "op0", -1, false }, { "pb", -1, false },
    { "cb0", -1, false }, { "ck0", -1, false }, { "sl0", -1, false },
    { "tf1", 0, true }, { "cb1", 0, false }, { "od2", 0, false }, { "om1", 0, false }, { "x1", 0, false }, { "ck1", 0, false },
    { "tf2", 1, true }, { "x2", 1, false }, { "xx", 1, false }, { "xb", 1, false },
    { "i0", 2, false }, { "i1", 2, false }, { "i2", 2, false },
    { "j0", 3, false }, { "j1", 3, false },
    { "pin", 4, false }, { "tfp", 4, true },
};
const int kCtlCount = (int)(sizeof kCtls / sizeof *kCtls);

std::vector<bool> flags(const std::string& s)
{
    std::vector<bool> out;
    for (size_t i = 0; i < s.size();)
        if (s.compare(i, 4, "true") == 0) { out.push_back(true); i += 4; }
        else { out.push_back(false); i += 5; }
    return out;
}

std::vector<std::string> split(const std::string& s, char by)
{
    std::vector<std::string> out(1);
    for (char ch : s)
        if (ch == by) out.emplace_back();
        else out.back() += ch;
    return out;
}

struct PopRun
{
    Screen<Q>&               s;
    Variant                  v;
    Player<Q>                p;
    std::vector<int>         stack;      // the popups up, the top one last (by aboutToShow)
    size_t                   seen = 0;   // of `order`
    std::vector<std::string> bad;
    std::string              trail;

    PopRun(Screen<Q>& s_, const Variant& v_) : s(s_), v(v_), p{ s_, v_ } {}

    void fail(const std::string& what) { bad.push_back(what + "   after: " + trail); }

    // What the popups said since the last look, into the stack.
    void follow()
    {
        const std::string all = s->order();
        const std::string now = all.size() >= seen ? all.substr(seen) : all;
        seen = all.size();
        for (const std::string& t : split(now, ' '))
        {
            if (t.size() < 2)
                continue;
            const int k = t[1] - '0';
            if (t[0] == 's' || t[0] == 'C')
                for (size_t i = 0; i < stack.size(); ++i)
                    if (stack[i] == k) { stack.erase(stack.begin() + (long)i); break; }
            if (t[0] == 's')
                stack.push_back(k);
        }
    }
    void check_counts(const std::string& what)
    {
        // In turn: aboutToShow, opened, aboutToHide, closed. An open() and a
        // close() in one handler take the show back (no `opened`), and a
        // close() and an open() the hide (no `closed`): ctl-1112-probe.dil.
        const std::vector<bool> up  = flags(s->fn_up());
        const std::vector<bool> vis = flags(s->fn_vis());
        const std::string all = s->order();
        char last[5] = { 'C', 'C', 'C', 'C', 'C' };
        for (const std::string& t : split(all, ' '))
        {
            if (t.size() < 2)
                continue;
            const int  k = t[1] - '0';
            const char w = t[0], was = last[k];
            const bool ok = (w == 's' && (was == 'C' || was == 'h')) || (w == 'O' && was == 's') ||
                            (w == 'h' && (was == 's' || was == 'O')) || (w == 'C' && was == 'h');
            if (!ok)
            {
                fail(what + ": popup " + std::to_string(k) + " said " + std::string(1, w) + " after " + std::string(1, was));
                return;
            }
            last[k] = w;
        }
        // At rest: an open one said `opened` last, a shut one `closed`.
        for (int k = 0; k < 5; ++k)
        {
            if (last[k] != (up[(size_t)k] ? 'O' : 'C'))
                fail(what + ": popup " + std::to_string(k) + (up[(size_t)k] ? " is open" : " is shut") + " and said " +
                     std::string(1, last[k]) + " last (" + s->fn_counts() + ")");
            if (vis[(size_t)k] != up[(size_t)k])
                fail(what + ": popup " + std::to_string(k) + " opened and visible differ");
        }
    }
};

// The topmost modal dialog's place in the stack, or -1.
int top_modal(const std::vector<int>& stack)
{
    for (int i = (int)stack.size() - 1; i >= 0; --i)
        if (stack[(size_t)i] == 0 || stack[(size_t)i] == 1)
            return i;
    return -1;
}
// Under a modal dialog: the page, or a popup lower in the stack.
bool blocked(const std::vector<int>& stack, int in)
{
    const int m = top_modal(stack);
    if (m < 0)
        return false;
    int place = -1;
    for (int i = 0; i < (int)stack.size(); ++i)
        if (stack[(size_t)i] == in)
            place = i;
    return in < 0 || place < m;
}

int pop_seeds()
{
    const char* e = getenv("R1115_SEEDS");
    return e ? atoi(e) : 12;
}

std::vector<std::string> pop_play(uint32_t seed, const Variant& v, int ops, std::string* trace)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = v.scale;
    o.start  = v.start;
    Screen<Q> s(o);
    PopRun    r(s, v);
    r.p.settle();
    Rng rng{ seed * 2246822519u + 7u };
    std::string focus_before;   // who had the keyboard when the first popup came up
    bool        focus_moved = false;
    for (int i = 0; i < ops && r.bad.size() < 3; ++i)
    {
        r.follow();
        const std::vector<int>  stack0 = r.stack;
        const std::string       log0 = s->log(), texts0 = s->fn_texts(), vals0 = s->fn_vals(), up0 = s->fn_up();
        const std::string       focus0 = s->fn_focus();
        const std::vector<bool> upb = flags(up0);
        const bool              combo0 = upb[5] || upb[6];
        if (stack0.empty() && !combo0)
        {
            focus_before = focus0;
            focus_moved  = false;
        }
        std::string what;
        const int   k = rng.pick(100);
        const Ctl*  target = nullptr;
        bool        typed = false, escape = false;
        if (k < 45)
        {
            target = &kCtls[rng.pick(kCtlCount)];
            const bool hit = r.p.tap(std::string("#") + target->id);
            what = std::string(hit ? "tap " : "no ") + target->id;
            if (!hit)
                target = nullptr;
            else
                focus_moved = true;
        }
        else if (k < 60)
        {
            const int a = rng.pick(12);
            s.call_with([a](Q& q, const dil::Ctx& c) { q.fn_act(c, a); });
            r.p.settle();
            what = "act " + std::to_string(a);
        }
        else if (k < 72)
        {
            r.p.key(dil::keys::Key_Escape);
            what   = "key Escape";
            escape = true;
        }
        else if (k < 82)
        {
            r.p.key('A', 0, "a");
            what  = "key a";
            typed = true;
        }
        else
        {
            const KeyOp& ko = kKeys[rng.pick(10)];   // Tab .. Down
            r.p.key(ko.key, ko.mods, ko.text);
            what = std::string("key ") + ko.name;
            if (ko.key == dil::keys::Key_Tab || ko.key == dil::keys::Key_Backtab)
                focus_moved = true;
        }
        r.trail += what + "; ";
        if (r.trail.size() > 300)
            r.trail = r.trail.substr(r.trail.size() - 300);
        if (trace)
            *trace += std::to_string(seed) + "." + std::to_string(i) + " " + what + " | up=" + s->fn_up() + " f=" + s->fn_focus() +
                      " t=" + s->fn_texts() + " " + s->fn_vals() + " log=" + s->log() + " order=" + s->order() + "\n";

        const std::string log1 = s->log();
        const std::string said = log1.size() >= log0.size() ? log1.substr(log0.size()) : log1;
        // Nothing under a modal dialog heard the tap (what was up before it decides).
        if (target && blocked(stack0, target->in))
        {
            if (said.find(std::string(target->id) + " ") != std::string::npos)
                r.fail(what + ": under a modal dialog, and it said '" + said + "'");
            // (A ComboBox's list is over the dialog it is in, and takes the tap.)
            if (!combo0 && s->fn_vals() != vals0)
                r.fail(what + ": under a modal dialog, and " + vals0 + " became " + s->fn_vals());
        }
        // What is typed lands in no field under a modal dialog.
        if (typed && s->fn_texts() != texts0)
        {
            const std::vector<std::string> a = split(texts0, '|'), b = split(s->fn_texts(), '|');
            const int holder[4] = { -1, 0, 1, 4 };
            for (int f = 0; f < 4; ++f)
                if (a[(size_t)f] != b[(size_t)f] && blocked(stack0, holder[f]))
                    r.fail(what + ": typed into a field under a modal dialog (" + texts0 + " -> " + s->fn_texts() + ")");
        }
        // Keys do nothing to what is under a modal dialog.
        if (!target && what.compare(0, 3, "key") == 0 && top_modal(stack0) >= 0)
        {
            for (const Ctl& c : kCtls)
                if (blocked(stack0, c.in) && said.find(std::string(c.id) + " ") == 0)
                    r.fail(what + ": '" + said + "' from under a modal dialog");
            if (s->fn_vals() != vals0)
            {
                // cb1/ck1 are d1's: only when d1 is itself under d2.
                const std::vector<std::string> a = split(vals0, ' '), b = split(s->fn_vals(), ' ');
                const int holder[6] = { -1, 0, -1, 0, -1, 2 };
                for (int f = 0; f < 6; ++f)
                    if (a[(size_t)f] != b[(size_t)f] && blocked(stack0, holder[f]))
                        r.fail(what + ": under a modal dialog, " + a[(size_t)f] + " became " + b[(size_t)f]);
            }
        }
        r.follow();
        // Escape shuts the top one, and only it.
        if (escape && !stack0.empty() && !combo0)
        {
            std::vector<int> want = stack0;
            want.pop_back();
            if (r.stack != want)
            {
                std::string a, b;
                for (int x : stack0) a += std::to_string(x);
                for (int x : r.stack) b += std::to_string(x);
                r.fail("Escape with popups " + a + " up left " + b);
            }
        }
        r.check_counts(what);
        // The keyboard goes back where it was.
        const std::vector<bool> up1 = flags(s->fn_up());
        if (!stack0.empty() && r.stack.empty() && !up1[5] && !up1[6] && !focus_moved && s->fn_focus() != focus_before)
            r.fail(what + ": the popups gone, the keyboard is with '" + s->fn_focus() + "', was with '" + focus_before + "'");
    }
    return r.bad;
}

} // namespace

DIL_TEST(R1115Popups, popups_over_each_other_keep_their_order_and_what_is_under_them)
{
    const int   n    = pop_seeds();
    const char* path = getenv("R1115_POPOUT");
    int         bad  = 0;
    std::string trace;
    for (int seed = 1; seed <= n; ++seed)
        for (int vi = 0; vi < 2; ++vi)
        {
            const Variant& v = vi ? kOthers[0] : kBase;   // a finger, a mouse
            for (const std::string& b : pop_play((uint32_t)seed, v, 80, path ? &trace : nullptr))
                if (++bad <= 30)
                    printf("seed %d %s: %s\n", seed, v.name, b.c_str());
        }
    if (path)
        if (FILE* f = fopen(path, "wb"))
        {
            fwrite(trace.data(), 1, trace.size(), f);
            fclose(f);
        }
    DIL_EXPECT_COMPARE(bad, 0);
}

// A dialog opened with a popup, a menu or a ComboBox's list still up is drawn
// over it, and what is under a modal dialog hears nothing: the press went
// through the dialog to the dimmed popup under it.
DIL_TEST(R1115Popups, a_modal_dialog_keeps_presses_from_the_popups_under_it)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    const auto act = [](Screen<Q>& s, int a) {
        s.call_with([a](Q& q, const dil::Ctx& c) { q.fn_act(c, a); });
        s.frames(40);
    };
    {
        // A plain popup, then the dialog: its button is not clicked.
        Screen<Q> s(o);
        s.frames(4);
        act(s, 7);
        act(s, 0);
        DIL_EXPECT_COMPARE(s->fn_up(), std::string("truefalsefalsefalsetruefalsefalse"));
        s.tap("#pin");
        s.frames(40);
        DIL_EXPECT_COMPARE(s->log(), std::string(""));                        // "pin "
        // ...and the press beside the dialog shut the dialog, not the popup.
        DIL_EXPECT_COMPARE(s->fn_up(), std::string("falsefalsefalsefalsetruefalsefalse"));
        s.tap("#pin");
        s.frames(40);
        DIL_EXPECT_COMPARE(s->log(), std::string("pin "));
    }
    {
        // A menu, then a dialog: its row is not picked.
        Screen<Q> s(o);
        s.frames(4);
        act(s, 4);
        act(s, 2);
        DIL_EXPECT_COMPARE(s->fn_up(), std::string("falsetruetruefalsefalsefalsefalse"));
        s.tap("#i1");
        s.frames(40);
        DIL_EXPECT_COMPARE(s->log(), std::string(""));                        // "i1 "
        DIL_EXPECT(s->fn_vals().find("i1=false") != std::string::npos);        // checked
    }
    {
        // A ComboBox's list, then a dialog: no row of the list is picked.
        Screen<Q> s(o);
        s.frames(4);
        s.tap("#cb0");
        s.frames(40);
        DIL_EXPECT_COMPARE(s->fn_up(), std::string("falsefalsefalsefalsefalsetruefalse"));
        act(s, 0);
        s.tap("#sl0");   // where the list's second row is
        s.frames(40);
        DIL_EXPECT(s->fn_vals().find("cb0=0") != std::string::npos);           // cb0=1
        DIL_EXPECT_COMPARE(s->log(), std::string(""));
    }
}

DIL_TEST(R1115StateRest, a_state_leaves_for_the_height_binding_wherever_the_anchor_line_is)
{
    using R = ui::R1115StateRest;
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    Screen<R> s(o);
    s.frames(4);
    DIL_EXPECT_COMPARE(s->tallAfter(), 50.0);
    DIL_EXPECT_COMPARE(s->tallBefore(), 50.0);
    s.call_with([](R& r, const dil::Ctx& c) { r.fn_grow(c, true); });
    DIL_EXPECT_COMPARE(s->tallAfter(), 160.0);
    DIL_EXPECT_COMPARE(s->tallBefore(), 160.0);
    s.call_with([](R& r, const dil::Ctx& c) { r.fn_setTall(c, 80.0); });
    s.call_with([](R& r, const dil::Ctx& c) { r.fn_grow(c, false); });
    DIL_EXPECT_COMPARE(s->tallAfter(), 80.0);       // 50: the height it was built with
    DIL_EXPECT_COMPARE(s->tallBefore(), 80.0);
}

// A key held down repeats: what a press does once (a click, a toggle, a list
// opening) it does once, however long the key is held.
DIL_TEST(R1115Parity, a_key_held_down_clicks_once)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<P> s(o);
    s.frames(4);
    const auto hold = [&](int key, const char* text) {
        dil::input::key(true, key, 0, text, false, s.now(), s.session());
        s.frames(2);
        for (int i = 0; i < 6; ++i)
        {
            dil::input::key(true, key, 0, text, true, s.now(), s.session());
            s.frames(2);
        }
        dil::input::key(false, key, 0, text, false, s.now(), s.session());
        s.frames(6);
    };
    std::string got, ret;
    for (int stop = 0; stop < 25; ++stop)
    {
        s.key(dil::keys::Key_Tab);
        s.frames(2);
        const std::string who = s->fn_focus();
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
        const std::string before = s->fn_state();
        hold(dil::keys::Key_Space, " ");
        got += who + "[" + s->log() + "] ";
        if (s->fn_state().find("mn=true") != std::string::npos || s->fn_state().find("dg=true") != std::string::npos ||
            s->fn_state().find("cbo=true") != std::string::npos)
        {
            got += "(up) ";
            s.key(dil::keys::Key_Escape);
            s.frames(20);
        }
    }
    for (int stop = 0; stop < 25; ++stop)
    {
        s.key(dil::keys::Key_Tab);
        s.frames(2);
        const std::string who = s->fn_focus();
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_clear(c); });
        const std::string before = s->fn_state();
        hold(dil::keys::Key_Return, nullptr);
        ret += who + "[" + s->log() + "] ";
        if (s->fn_state().find("mn=true") != std::string::npos || s->fn_state().find("dg=true") != std::string::npos ||
            s->fn_state().find("cbo=true") != std::string::npos)
        {
            ret += "(up) ";
            s.key(dil::keys::Key_Escape);
            s.frames(20);
        }
    }
    // Space: every button once; a ComboBox's list, a menu and a dialog stay up.
    // (Twenty-one stops a round now that a set of radio buttons or tabs is
    // one: the twenty-five go round into the next.)
    DIL_EXPECT_COMPARE(got, std::string("b0[b0 ] b1[b1 ] b2[b2 ] c0[c0 ] c1[c1 ] sw[sw ] r0[] sl[] rs[] rs[] "
                                        "sp[] cb[] (up) tf[] tb[] dl[] tm[] db[] d0[d0 ] d1[d1 ] mo[] (up) go[] (up) "
                                        "b0[b0 ] b1[b1 ] b2[b2 ] c0[c0 ] "));
    // Return clicks a push button, once however long it is held (controls
    // review 2026-12-25d; it was no button's key) -- not a checkable one; a
    // text field says `accepted` at each repeat.
    DIL_EXPECT_COMPARE(ret, std::string("c1[] sw[] r0[] sl[] rs[] rs[] sp[] cb[] "
                                        "tf[tf tf tf tf tf tf tf ] tb[] dl[] tm[] db[] d0[d0 ] d1[] mo[] (up) go[] (up) "
                                        "b0[b0 ] b1[] b2[b2 ] c0[] c1[] sw[] r0[] sl[] "));
}


// ---------------------------------------------------------------------------
// See and click, over popups that overlap.
// ---------------------------------------------------------------------------
DIL_TEST(R1115Layers, the_popup_seen_at_a_point_is_the_one_that_hears_it)
{
    using L = ui::R1115Layers;
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    const dil::PointerDevice mouse = dil::PointerDevice::Mouse;
    const int  n = getenv("R1115_SEEDS") ? atoi(getenv("R1115_SEEDS")) : 8;
    const bool modal[4] = { false, true, false, true };
    int        bad = 0, looked = 0;
    for (int seed = 1; seed <= n; ++seed)
    {
        Screen<L> s(o);
        s.frames(4);
        Rng              rng{ (uint32_t)seed * 40503u + 99u };
        std::vector<int> order;   // the open ones, the last opened last
        for (int round = 0; round < 6; ++round)
        {
            const int k = rng.pick(4);
            s.call_with([k](L& l, const dil::Ctx& c) { l.fn_flip(c, k); });
            bool was = false;
            for (size_t i = 0; i < order.size(); ++i)
                if (order[i] == k) { order.erase(order.begin() + (long)i); was = true; break; }
            if (!was)
                order.push_back(k);
            s.frames(60);
            const dil::test::Bitmap shot = s.grab();
            for (int at = 0; at < 10; ++at)
            {
                const int x = 5 + rng.pick(390), y = 5 + rng.pick(390);
                const uint8_t* px = &shot.rgba[((size_t)y * (size_t)shot.w + (size_t)x) * 4];
                const int rgb = (px[0] << 16) | (px[1] << 8) | px[2];
                const int seen = rgb == 0xff0000 ? 0 : rgb == 0x00ff00 ? 1 : rgb == 0x0000ff ? 2 : rgb == 0xffff00 ? 3
                               : rgb == 0x101010 ? 4 : -1;
                if (seen < 0)
                    continue;
                // Under a modal popup -- one opened after it -- it hears nothing.
                bool under = false, past = seen == 4;
                for (int id : order)
                {
                    if (past && modal[id])
                        under = true;
                    if (id == seen)
                        past = true;
                }
                const char* const names[5] = { "a ", "b ", "c ", "d ", "page " };
                const std::string want = under ? "" : names[seen];
                ++looked;

                dil::input::leave(s.now(), s.session());
                s.frames(2);
                s.call_with([](L& l, const dil::Ctx& c) { l.fn_clear(c); });
                s.hover((float)x, (float)y);
                s.frames(2);
                const std::string over = s->over();
                s.press(0, (float)x, (float)y, mouse);
                s.frames(2);
                s.release(0, (float)x, (float)y, mouse);
                s.frames(2);
                const std::string log = s->log();
                if ((over != want || log != want) && ++bad <= 12)
                {
                    std::string ord;
                    for (int id : order) ord += names[id];
                    printf("seed %d at %d,%d: sees '%s' (open, in order: %s) wants '%s', hover '%s', press '%s'\n", seed, x, y,
                           names[seen], ord.c_str(), want.c_str(), over.c_str(), log.c_str());
                }
            }
        }
    }
    DIL_EXPECT(looked > n * 20);
    DIL_EXPECT_COMPARE(bad, 0);
}

// The first pixel beside a popup is the page's: the popup took the row and
// the column along its right and bottom edges for its own surface, where
// nothing of its listens, so nobody heard a press or a hover there.
DIL_TEST(R1115Layers, the_pixel_beside_a_popup_is_the_pages)
{
    using L = ui::R1115Layers;
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    Screen<L> s(o);
    s.frames(4);
    s.call_with([](L& l, const dil::Ctx& c) { l.fn_flip(c, 0); });   // 40,40 200x200
    s.frames(60);
    const dil::PointerDevice mouse = dil::PointerDevice::Mouse;
    const float at[4][2] = { { 240.0f, 100.0f }, { 100.0f, 240.0f }, { 239.0f, 100.0f }, { 100.0f, 239.0f } };
    const char* const want[4] = { "page ", "page ", "a ", "a " };
    for (int i = 0; i < 4; ++i)
    {
        dil::input::leave(s.now(), s.session());
        s.frames(2);
        s.call_with([](L& l, const dil::Ctx& c) { l.fn_clear(c); });
        s.hover(at[i][0], at[i][1]);
        s.frames(2);
        DIL_EXPECT_COMPARE(s->over(), std::string(want[i]));     // "" at the first two
        s.press(0, at[i][0], at[i][1], mouse);
        s.frames(2);
        s.release(0, at[i][0], at[i][1], mouse);
        s.frames(2);
        DIL_EXPECT_COMPARE(s->log(), std::string(want[i]));
    }
}

// A popup that opens under a mouse that does not move takes its hover, and
// gives it back when it shuts; a modal one opened elsewhere takes it from the page.
DIL_TEST(R1115Layers, hover_follows_what_opens_under_a_still_mouse)
{
    using L = ui::R1115Layers;
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    Screen<L> s(o);
    s.frames(4);
    s.hover(100.0f, 100.0f);
    s.frames(4);
    std::string t = "start[" + s->over() + "] ";
    s.call_with([](L& l, const dil::Ctx& c) { l.fn_flip(c, 0); });
    s.frames(60);
    t += "opened a[" + s->over() + "] ";
    s.call_with([](L& l, const dil::Ctx& c) { l.fn_flip(c, 0); });
    s.frames(60);
    t += "closed a[" + s->over() + "] ";
    s.call_with([](L& l, const dil::Ctx& c) { l.fn_flip(c, 3); });   // d: modal, 10,150 150x120 -- not under the mouse
    s.frames(60);
    t += "opened d[" + s->over() + "] ";
    s.call_with([](L& l, const dil::Ctx& c) { l.fn_flip(c, 3); });
    s.frames(60);
    t += "closed d[" + s->over() + "] ";
    DIL_EXPECT_COMPARE(t, std::string("start[page ] opened a[page a ] closed a[page a page ] opened d[page a page ] "
                                      "closed d[page a page page ] "));
}
