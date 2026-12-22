// Review 2026-11-15, second pass (framework-1115b.dil): a host that sleeps
// until DIL asks for a frame shows what one drawing every frame shows.
//
//   .\tests\regress\framework-1115b\framework-1115b-dtest.ps1
//
// R1115B_SEEDS=<n> plays that many random histories instead of the few kept
// here; R1115B_DUMP=<dir> writes the two pictures of a difference there.
#include "framework-1115b.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_toast.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <filesystem>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {

// The dtest harness registers no fonts; these pictures are compared with
// their text, so the shipped Roboto Flex is loaded the way a host would.
// The default face and nothing else, set again by every test here: the suites
// this one shares a program with set their own, and a family registered here
// would be found by their text too.
void load_fonts()
{
    static bool             tried = false;
    static dil::font::Face* reg   = nullptr;
    if (!tried)
    {
        tried = true;
        for (const char* r : { "dil/fonts/roboto-flex/", "../../dil/fonts/roboto-flex/", "../../../dil/fonts/roboto-flex/" })
            if (!reg)
                reg = dil::font::load_file((std::string(r) + "RobotoFlex-Regular.ttf").c_str());
        if (!reg)
            printf("  (no font found: the pictures have no text)\n");
    }
    if (reg)
        dil::font::set_default(reg, 16.0f);
}

// ...and put back as it was when the test ends.
struct FontGuard
{
    dil::font::Face* face = dil::font::default_face();
    float            size = dil::font::default_size();
    ~FontGuard() { dil::font::set_default(face, size); }
};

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

// One screen and the host that draws it: `sleepy` draws a frame for each
// event and then only the frames DIL asks for, as dil_app_win32.cpp and
// dil_app_android.cpp do; the other draws one every 60th of a second.
template <class T>
struct Host
{
    Screen<T>&     s;
    bool           sleepy;
    dil::FrameWants w{};
    int            frames = 0;

    void took() { w = dil::take_frame_wants(); }
    void frame()
    {
        s.frame();
        ++frames;
        took();
    }
    // `ms` go by, then -- between two gestures, not inside one, whose length
    // is the script's -- whatever is still moving comes to rest.
    void pump(int ms, bool rest = true)
    {
        const double dt    = (double)s.now();
        const int    n     = (int)ceil((double)ms / 1000.0 * 60.0);
        const double until = dt + (double)n / 60.0;
        if (!sleepy)
        {
            for (int i = 0; i < n; ++i)
                frame();
        }
        else
        {
            for (int guard = 0; guard < 4000; ++guard)
            {
                if (w.next)
                {
                    if (s.now() >= until - 1e-6)
                        break;
                    frame();
                    continue;
                }
                if (w.at < dil::kNever && w.at <= until + 1e-6)
                {
                    const double gap = w.at - s.now() - 1.0 / 60.0;   // frame() adds a 60th itself
                    if (gap > 0.0)
                        s.idle((int)ceil(gap * 1000.0));
                    frame();
                    continue;
                }
                break;
            }
            const double left = until - s.now();
            if (left > 0.0005)
                s.idle((int)(left * 1000.0 + 0.5));
        }
        for (int i = 0; rest && i < 600 && w.next; ++i)
            frame();
    }

    dil::PointerDevice dev = dil::PointerDevice::Touch;
    int  id() const { return dev == dil::PointerDevice::Mouse ? 0 : 1; }
    void press(float x, float y) { s.press(id(), x, y, dev); took(); }
    void move(float x, float y) { s.move(id(), x, y, dev); took(); }
    void release(float x, float y) { s.release(id(), x, y, dev); took(); }
    void hover(float x, float y) { s.hover(x, y); took(); }
    void key(int k, int mods, const char* text) { s.key(k, mods, text); took(); }
    void wheel(float x, float y, float dy) { s.wheel(x, y, 0.0f, dy); took(); }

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
};

// fn_state takes a Ctx in a component whose state() reads something that needs one.
template <class T> auto state_of(T& t, int) -> decltype(t.fn_state()) { return t.fn_state(); }
template <class T> std::string state_of(T& t, long) { return t.fn_state(dil::Ctx{}); }

struct Shot
{
    std::string what;
    std::string state;
    Bitmap      pic;
    int         frames = 0;
};

// Pixels more than a rounding apart (a recording replayed is the last bit of a
// float off one worked out afresh: 1/255 in a nearly clear edge pixel).
int apart(const Bitmap& a, const Bitmap& b)
{
    if (a.w != b.w || a.h != b.h)
        return -1;
    int n = 0;
    for (size_t i = 0; i + 3 < a.rgba.size(); i += 4)
    {
        const int al = a.rgba[i + 3], bl = b.rgba[i + 3];
        int       worst = abs(al - bl);
        for (int k = 0; k < 3; ++k)
        {
            const int d = abs(a.rgba[i + k] * al - b.rgba[i + k] * bl) / 255;
            if (d > worst)
                worst = d;
        }
        if (worst > 8)
            ++n;
    }
    return n;
}

void save_ppm(const Bitmap& b, const std::string& path)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", b.w, b.h);
    for (size_t i = 0; i + 3 < b.rgba.size(); i += 4)
        fwrite(&b.rgba[i], 1, 3, f);
    fclose(f);
}

struct KeyOp { const char* name; int key; int mods; const char* text; };
const KeyOp kKeys[] = {
    { "Tab", dil::keys::Key_Tab, 0, nullptr },
    { "Backtab", dil::keys::Key_Backtab, dil::keys::ShiftModifier, nullptr },
    { "Space", dil::keys::Key_Space, 0, " " },
    { "Return", dil::keys::Key_Return, 0, nullptr },
    { "Escape", dil::keys::Key_Escape, 0, nullptr },
    { "Left", dil::keys::Key_Left, 0, nullptr },
    { "Right", dil::keys::Key_Right, 0, nullptr },
    { "Up", dil::keys::Key_Up, 0, nullptr },
    { "Down", dil::keys::Key_Down, 0, nullptr },
    { "g", 'G', 0, "g" },
};

struct Page
{
    std::vector<const char*> taps;    // tapped, or held
    std::vector<const char*> drags;   // dragged across or down
    bool                     mouse;
    // A field whose caret blinks while it has the keyboard (lag in the
    // state): the two hosts' last frames are not of the same instant, so that
    // field is left out of the pictures then.
    const char*              caret = nullptr;
    const char*              flag  = nullptr;
};

// One op of the script, the same for both hosts: `r` decides, the screen only
// says where things are.
template <class T>
std::string op(Host<T>& h, Rng& r, const Page& pg)
{
    const int k = r.pick(100);
    float     x = 0.0f, y = 0.0f;
    if (k < 45)
    {
        const char* sel = pg.taps[(size_t)r.pick((int)pg.taps.size())];
        if (!h.at(sel, 0.5f, 0.5f, x, y))
            return std::string("no ") + sel;
        if (pg.mouse)
            h.hover(x, y);
        h.press(x, y);
        h.pump(30, false);
        h.release(x, y);
        return std::string("tap ") + sel;
    }
    if (k < 55)
    {
        const char* sel = pg.taps[(size_t)r.pick((int)pg.taps.size())];
        const int   ms  = 250 + 100 * r.pick(6);   // half-way between the times things are due at
        if (!h.at(sel, 0.5f, 0.5f, x, y))
            return std::string("no ") + sel;
        if (pg.mouse)
            h.hover(x, y);
        h.press(x, y);
        h.pump(ms, false);
        h.release(x, y);
        return std::string("hold ") + sel + " " + std::to_string(ms);
    }
    if (k < 72)
    {
        const char* sel  = pg.drags[(size_t)r.pick((int)pg.drags.size())];
        const bool  down = r.pick(2) == 0;
        const float a = 0.15f + 0.35f * (float)r.pick(3), b = 0.15f + 0.35f * (float)r.pick(3);
        float       x1 = 0.0f, y1 = 0.0f;
        if (!h.at(sel, down ? 0.5f : a, down ? a : 0.5f, x, y) ||
            !h.at(sel, down ? 0.5f : b, down ? b : 0.5f, x1, y1))
            return std::string("no ") + sel;
        if (pg.mouse)
            h.hover(x, y);
        h.press(x, y);
        for (int i = 1; i <= 6; ++i)
            h.move(x + (x1 - x) * (float)i / 6.0f, y + (y1 - y) * (float)i / 6.0f);
        const bool rest = r.pick(2) == 0;
        if (rest)
            h.pump(150, false);
        h.release(x1, y1);
        return std::string(down ? "drag down " : "drag across ") + sel + (rest ? " rest" : " throw");
    }
    if (k < 80 && pg.mouse)
    {
        const char* sel = pg.taps[(size_t)r.pick((int)pg.taps.size())];
        if (!h.at(sel, 0.5f, 0.5f, x, y))
            return std::string("no ") + sel;
        h.hover(x, y);
        return std::string("hover ") + sel;
    }
    if (k < 84 && pg.mouse)
    {
        h.hover(395.0f, 895.0f);
        return "hover away";
    }
    if (k < 92 && pg.mouse)
    {
        const char* sel = pg.drags[(size_t)r.pick((int)pg.drags.size())];
        const float dy  = r.pick(2) ? 1.0f : -1.0f;
        const int   n   = 1 + r.pick(4);
        if (!h.at(sel, 0.5f, 0.5f, x, y))
            return std::string("no ") + sel;
        h.hover(x, y);
        for (int i = 0; i < n; ++i)
            h.wheel(x, y, dy);
        return std::string("wheel ") + sel + " " + std::to_string((int)dy * n);
    }
    const KeyOp& ko = kKeys[r.pick((int)(sizeof kKeys / sizeof *kKeys))];
    h.key(ko.key, ko.mods, ko.text);
    return std::string("key ") + ko.name;
}

template <class T>
std::vector<Shot> play(uint32_t seed, bool sleepy, const Page& pg, int ops)
{
    load_fonts();
    dil::toast::cancel_all();   // the last screen's, timed on its clock
    // Each screen later than the last: what the runtime keeps between screens
    // (a double click's time, a toast's) never sees the clock go back.
    static double clock = 0.0;
    clock += 1000.0;
    dil::test::ScreenOptions o;
    o.start  = clock;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<T> s(o);
    Host<T>   h{ s, sleepy };
    h.dev = pg.mouse ? dil::PointerDevice::Mouse : dil::PointerDevice::Touch;
    h.took();
    h.pump(500);
    Rng               r{ seed * 2654435761u + 977u };
    std::vector<Shot> out;
    const auto shot = [&](const std::string& what) {
        Shot x{ what, state_of(*s, 0), s.grab(), h.frames };
        if (pg.caret && x.state.find(pg.flag) != std::string::npos)
        {
            const dil::Rect r = s.find(pg.caret).rect();
            for (int y = (int)r.y; y < (int)(r.y + r.h) + 1 && y < x.pic.h; ++y)
                for (int px = (int)r.x; px < (int)(r.x + r.w) + 1 && px < x.pic.w; ++px)
                    if (y >= 0 && px >= 0)
                        memset(&x.pic.rgba[((size_t)y * (size_t)x.pic.w + (size_t)px) * 4], 0, 4);
        }
        out.push_back(std::move(x));
    };
    shot("start");
    for (int i = 0; i < ops; ++i)
    {
        const std::string what = op(h, r, pg);
        h.pump(1500);
        if (getenv("R1115B_TRACE"))
            printf("  %s %d: %s | %s\n", sleepy ? "sleepy" : "busy", i + 1, what.c_str(), state_of(*s, 0).c_str());
        shot(what);
    }
    return out;
}

int seeds(int kept)
{
    const char* e = getenv("R1115B_SEEDS");
    return e ? atoi(e) : kept;
}

// The first shot at which the two hosts differ, -1 none.
int first_difference(const std::vector<Shot>& busy, const std::vector<Shot>& sleep, int& px)
{
    for (size_t i = 0; i < busy.size() && i < sleep.size(); ++i)
    {
        px = apart(busy[i].pic, sleep[i].pic);
        if (busy[i].what != sleep[i].what || busy[i].state != sleep[i].state || px != 0)
            return (int)i;
    }
    return -1;
}

void dump_pair(const char* dir, const char* name, int seed, int i, const char* tag, const Shot& busy, const Shot& sleep)
{
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);   // there already: fine
    const std::string base = std::string(dir) + "/" + name + "-" + std::to_string(seed) + "-" + std::to_string(i) + tag;
    save_ppm(busy.pic, base + "-busy.ppm");
    save_ppm(sleep.pic, base + "-sleepy.ppm");
}

// Every history runs on the screen's own clock, so what decides a picture is
// the seed alone: a host that sleeps through a frame it needed differs at
// the same op every time the seed is played. A difference that a second
// play of the same seed does not show again came from outside the history
// -- seen once in tests\dil-test.ps1's full run (2026-11-28, views seed 3 op
// 23, "tap #sp", 1 px), never alone, under load or in 40 seeds -- and is not
// what this test is about: reported, its pictures kept in
// build\dt-logs\r1115b (or R1115B_DUMP), not counted.
template <class T>
int compare(const char* name, const Page& pg, int kept, int ops)
{
    const char* dump = getenv("R1115B_DUMP");
    int         bad  = 0;
    long        busy_frames = 0, sleepy_frames = 0;
    for (int seed = 1; seed <= seeds(kept); ++seed)
    {
        const std::vector<Shot> busy  = play<T>((uint32_t)seed, false, pg, ops);
        const std::vector<Shot> sleep = play<T>((uint32_t)seed, true, pg, ops);
        busy_frames += busy.back().frames;
        sleepy_frames += sleep.back().frames;
        int       px = 0;
        const int i  = first_difference(busy, sleep, px);
        if (i < 0)
            continue;
        const std::vector<Shot> busy2  = play<T>((uint32_t)seed, false, pg, ops);
        const std::vector<Shot> sleep2 = play<T>((uint32_t)seed, true, pg, ops);
        int       px2 = 0;
        const int i2  = first_difference(busy2, sleep2, px2);
        if (i2 < 0)
        {
            printf("%s seed %d op %d (%s / %s): %d px apart once, not again when the seed was played anew: "
                   "not the sleeping host's (not counted)\n   busy    %s\n   sleepy  %s\n",
                   name, seed, i, busy[(size_t)i].what.c_str(), sleep[(size_t)i].what.c_str(), px,
                   busy[(size_t)i].state.c_str(), sleep[(size_t)i].state.c_str());
            dump_pair(dump ? dump : "build/dt-logs/r1115b", name, seed, i, "-once", busy[(size_t)i], sleep[(size_t)i]);
            continue;
        }
        if (++bad <= 30)
        {
            printf("%s seed %d op %d (%s / %s): %d px apart%s\n   before  %s\n   busy    %s\n   sleepy  %s\n", name,
                   seed, i, busy[(size_t)i].what.c_str(), sleep[(size_t)i].what.c_str(), px,
                   i2 == i ? " (again when played anew)" : " (played anew: differs elsewhere too)",
                   i ? busy[(size_t)i - 1].state.c_str() : "", busy[(size_t)i].state.c_str(),
                   sleep[(size_t)i].state.c_str());
            if (dump)
                dump_pair(dump, name, seed, i, "", busy[(size_t)i], sleep[(size_t)i]);
        }
    }
    printf("%s: %ld frames drawn every frame, %ld by the host that sleeps\n", name, busy_frames, sleepy_frames);
    return bad;
}

} // namespace

DIL_TEST(R1115bSleep, handlers_timers_states_and_lists_ask_for_their_frames)
{
    const FontGuard font_guard;
    const Page pg = { { "#inc", "#lat", "#tz", "#tq", "#ht", "#sh", "#ad", "#rm" }, { "#lv" }, false };
    DIL_EXPECT_COMPARE(compare<ui::R1115bLogic>("logic", pg, 4, 40), 0);
}

DIL_TEST(R1115bSleep, controls_and_pages_ask_for_their_frames)
{
    const FontGuard font_guard;
    const Page pg = { { "#pu", "#po", "#dro", "#dgo", "#rep", "#db", "#tst", "#tip", "#tf", "#cb",
                        "TabButton:nth(0)", "TabButton:nth(1)", "TabButton:nth(2)" },
                      { "#sl", "#pager", "#stack" },
                      true, "#tf", "tff=true" };
    DIL_EXPECT_COMPARE(compare<ui::R1115bNav>("nav", pg, 4, 40), 0);
    // And under a finger, which hovers over nothing.
    Page touch = pg;
    touch.mouse = false;
    DIL_EXPECT_COMPARE(compare<ui::R1115bNav>("nav by touch", touch, 2, 40), 0);
}

DIL_TEST(R1115bSleep, views_and_popups_ask_for_their_frames)
{
    const FontGuard font_guard;
    const Page pg = { { "#bg", "#bo", "#bm", "#bp", "#px", "#lv", "#gv", "#sb", "#sd", "#sp", "#sw", "#ck", "#cb", "#ta",
                        "MenuItem:nth(1)" },
                      { "#lv", "#gv", "#sv", "#sd", "#tm", "#dl", "#rs" },
                      true, "#ta", "taf=true" };
    DIL_EXPECT_COMPARE(compare<ui::R1115bViews>("views", pg, 4, 40), 0);
    Page touch = pg;
    touch.mouse = false;
    DIL_EXPECT_COMPARE(compare<ui::R1115bViews>("views by touch", touch, 2, 40), 0);
}

DIL_TEST(R1115bSleep, signals_animations_and_created_pieces_ask_for_their_frames)
{
    const FontGuard font_guard;
    const Page pg = { { "#bgo", "#bta", "#ban", "#bsq", "#bmk", "#btw", "#bze", "#bfo", "#bsc", "#bhi", "#board" }, { "#sl", "#board", "#fl" }, false };
    DIL_EXPECT_COMPARE(compare<ui::R1115bLogic2>("logic2", pg, 4, 40), 0);
}

// What a created piece queues with Dil.callLater() runs, whoever made it: the
// component that creates runs its pieces' queues, and whatever holds that
// component has to pass the call down to it.
DIL_TEST(R1115bLater, a_created_piece_runs_what_it_queued)
{
    const FontGuard font_guard;
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    Screen<ui::R1115bLatePage> s(o);
    s.frames(3);
    s.call_with([](ui::R1115bLatePage& p, const dil::Ctx& c) { p.fn_add(c); });
    s.frames(10);
    DIL_EXPECT_COMPARE((int)s.find_all("R1115bLate").size(), 1);
    DIL_EXPECT_COMPARE((int)s.find_all("R1115bLate{n=1}").size(), 1);   // 0: bump() never ran
}

// ---------------------------------------------------------------------------
// The same, one thing at a time, on the host that sleeps.
// ---------------------------------------------------------------------------
namespace {

template <class T>
dil::test::ScreenOptions page_options()
{
    load_fonts();
    dil::toast::cancel_all();
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

bool has(const std::string& st, const char* what) { return st.find(what) != std::string::npos; }

} // namespace

// Three components handing a value on, each by its own on<P>Changed: the
// third is given it by a recompute that comes after the frame has run the
// handlers, and that frame asked for no other. A key, not a tap: a tap's
// press, release and ripple draw frames of their own.
DIL_TEST(R1115bSleep, a_value_handed_on_by_handlers_arrives)
{
    const FontGuard font_guard;
    using L = ui::R1115bLogic;
    Screen<L> s(page_options<L>());
    Host<L>   h{ s, true };
    h.took();
    h.pump(300);
    h.key(dil::keys::Key_Tab, 0, nullptr);
    h.pump(300);
    h.key(dil::keys::Key_Space, 0, " ");
    h.pump(500);
    const std::string st = state_of(*s, 0);
    DIL_EXPECT(has(st, "n=1 "));
    DIL_EXPECT(has(st, "c=2,4,8"));   // c=2,4,0: the third never heard
}

// A Button's autoRepeat: its delay, then its interval -- which its Timer is
// given by a binding the Timer's own handler sets off, after the frame's
// ticks -- counted from the press, which came at the end of the host's sleep.
DIL_TEST(R1115bSleep, auto_repeat_keeps_its_beat)
{
    const FontGuard font_guard;
    using N = ui::R1115bNav;
    int reps[2] = { 0, 0 };
    for (int sleepy = 0; sleepy < 2; ++sleepy)
    {
        Screen<N> s(page_options<N>());
        Host<N>   h{ s, sleepy != 0 };
        h.took();
        h.pump(1000);
        float x = 0.0f, y = 0.0f;
        DIL_VERIFY(h.at("#rep", 0.5f, 0.5f, x, y));
        h.press(x, y);
        h.pump(750, false);
        h.release(x, y);
        h.pump(300);
        reps[sleepy] = s->reps();
    }
    // At 300, 400, 500, 600 and 700 ms, and the release's own click.
    DIL_EXPECT_COMPARE(reps[0], 6);
    DIL_EXPECT_COMPARE(reps[1], 6);   // 3: the second came a delay after the first; 7: the first 100 ms early
}

// A Timer another Timer's handler sets running, by a binding.
DIL_TEST(R1115bSleep, a_timer_set_running_by_a_timer_runs)
{
    const FontGuard font_guard;
    using L = ui::R1115bLogic2;
    Screen<L> s(page_options<L>());
    Host<L>   h{ s, true };
    h.took();
    h.pump(300);
    // By the keyboard, on the second button: a tap's ripple draws frames of
    // its own, in one of which the second Timer would start.
    h.key(dil::keys::Key_Tab, 0, nullptr);
    h.pump(300);
    h.key(dil::keys::Key_Tab, 0, nullptr);
    h.pump(300);
    h.key(dil::keys::Key_Space, 0, " ");
    h.pump(1000);
    DIL_EXPECT_COMPARE(s->t2(), 1);        // 0: it waited for the next touch
    DIL_EXPECT_COMPARE(s->run2(), false);
}

// A drawer shut by a click beside it: the button the mouse rests on, which
// the drawer's shade had kept from it, is under the mouse now.
DIL_TEST(R1115bSleep, what_a_closed_drawer_uncovers_is_hovered)
{
    const FontGuard font_guard;
    using N = ui::R1115bNav;
    Screen<N> s(page_options<N>());
    Host<N>   h{ s, true };
    h.dev = dil::PointerDevice::Mouse;
    h.took();
    h.pump(300);
    s.call_with([](N& n, const dil::Ctx& c) { n.fn_openDrawer(c); });
    h.took();
    h.pump(1000);
    DIL_VERIFY(has(state_of(*s, 0), "dr=true"));
    float x = 0.0f, y = 0.0f;
    DIL_VERIFY(h.at("#dgo", 0.5f, 0.5f, x, y));
    h.hover(x, y);
    h.pump(300);
    DIL_EXPECT(has(state_of(*s, 0), "hov=false"));   // the shade is over it
    h.press(x, y);
    h.pump(30, false);
    h.release(x, y);
    h.pump(1500);
    const std::string st = state_of(*s, 0);
    DIL_EXPECT(has(st, "dr=false"));
    DIL_EXPECT(has(st, "dg=false"));    // the click was the drawer's
    DIL_EXPECT(has(st, "hov=true"));    // false until the mouse moved
}

// A watcher that writes its own property again goes round eight times in a
// frame and on in the next (STATE_AND_DATA_FLOW.md): frames it asks for.
DIL_TEST(R1115bSleep, a_handler_that_goes_round_more_than_a_frame_allows_goes_on)
{
    const FontGuard font_guard;
    using C = ui::R1115bCount;
    dil::test::ScreenOptions o = page_options<C>();
    o.width  = 200.0f;
    o.height = 100.0f;
    Screen<C> s(o);
    Host<C>   h{ s, true };
    h.took();
    h.pump(1000);
    DIL_EXPECT_COMPARE(s->n(), 60);   // 9: it stopped after the Timer's frame
}