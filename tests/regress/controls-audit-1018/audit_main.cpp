// Controls audit (2026-10-18): memory, frame cost, draw-list shape and an
// input storm for every public control, probe by probe. Built by the
// CMakeLists.txt beside it (dil_add_test ... NO_MAIN); gen_probes.py writes
// the probes and the registry this file X-macros over.
//
//   controls_audit --sizes             sizeof every control component type
//   controls_audit --perf              frame cost per instance (Release)
//   controls_audit --mem               heap and items per instance (Debug CRT)
//   controls_audit --exercise          input storm per control (for ASAN runs)
//   controls_audit --gallery           the same against the full ControlsGallery
//   controls_audit --list              the probes
//
//   --only <substr>   just the controls whose name contains it
//   --csv <path>      append machine-readable rows
//   --font <path>     the face text is measured with (RobotoFlex by default)
//   --quick           fewer frames per phase, for a smoke run

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(_DEBUG) && !defined(__SANITIZE_ADDRESS__)
#define AUDIT_CRT_MEM 1
#include <crtdbg.h>
#else
#define AUDIT_CRT_MEM 0
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <psapi.h>
#endif

#include "dil/render/dil_path.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_expressive.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test_screen.h"

#include "controls_gallery.dil.h"
#include "includes.inc"
#include "sizes_includes.inc"

namespace {

using Clock = std::chrono::steady_clock;

double ms_between(Clock::time_point a, Clock::time_point b)
{
    return std::chrono::duration<double, std::milli>(b - a).count();
}

double median(std::vector<double> v)
{
    if (v.empty())
        return 0.0;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int count_items(const dil::Item& it)
{
    int n = 1;
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (const dil::Item* k : *kids)
            n += count_items(*k);
    return n;
}

size_t process_private_bytes()
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX c{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&c, sizeof c))
        return (size_t)c.PrivateUsage;
#endif
    return 0;
}

struct Options
{
    std::string only;
    std::string csv;
    bool        quick = false;
};
Options g_opt;
FILE*   g_csv = nullptr;

void csv(const char* mode, const char* control, const char* metric, double value)
{
    if (g_csv)
        fprintf(g_csv, "%s,%s,%s,%.6f\n", mode, control, metric, value);
}

bool selected(const char* name)
{
    if (g_opt.only.empty())
        return true;
    std::string n(name);
    std::string o(g_opt.only);
    for (char& c : n) c = (char)tolower((unsigned char)c);
    for (char& c : o) c = (char)tolower((unsigned char)c);
    return n.find(o) != std::string::npos;
}

// Does T have fn_openMain(const dil::Ctx&)?
template <typename T, typename = void>
struct has_open : std::false_type {};
template <typename T>
struct has_open<T, std::void_t<decltype(std::declval<T&>().fn_openMain(std::declval<const dil::Ctx&>()))>>
    : std::true_type {};

//-----------------------------------------------------------------------------
// perf: bare frames, as tests/runtime-platform/rep-probe.cpp drives them, so build()
// and dil::end() are timed apart.
//-----------------------------------------------------------------------------

constexpr float kW = 400.0f, kH = 800.0f, kScale = 2.625f;

template <class T>
struct Bare
{
    T*     c   = new T();
    double now = 0.0;
    double build_ms = 0.0, end_ms = 0.0;

    void frame()
    {
        dil::run_frame_tasks();
        now += 1.0 / 60.0;
        dil::set_frame_time(1.0f / 60.0f, now);
        const dil::Rect r{ 0.0f, 0.0f, kW * kScale, kH * kScale };
        dil::set_display(r);
        const auto t0 = Clock::now();
        dil::Frame f  = dil::begin_region(r, kScale);
        c->build(f.ctx);
        const auto t1 = Clock::now();
        dil::end(f);
        const auto t2 = Clock::now();
        build_ms = ms_between(t0, t1);
        end_ms   = ms_between(t1, t2);
    }

    ~Bare()
    {
        dil::cancel_all_timers();
        delete c;
    }
};

struct PerfRow
{
    const char* name;
    int         k;
    int         items_per;       // items each instance adds
    double      first_ms;        // the frame that builds K instances
    double      build_us_per;    // steady build per instance (us)
    double      end_us_per;      // steady end (layout+paint+draw) per instance (us)
    double      end_nc_us_per;   // the same with dynamic paint caching off
    double      churn_ms;        // frame that removes+rebuilds one instance
    double      vtx_per, cmd_per; // draw list per instance
    double      replays_per_frame;
};

// Does T have set_tick(int) (the probes do; the gallery does not)?
template <typename T, typename = void>
struct has_tick : std::false_type {};
template <typename T>
struct has_tick<T, std::void_t<decltype(std::declval<T&>().set_tick(0))>> : std::true_type {};

template <class T>
void perf_steady(Bare<T>& b, int frames, std::vector<double>& build, std::vector<double>& end)
{
    static int tick = 0;
    for (int i = 0; i < frames; ++i)
    {
        // A one-pixel colour toggle, so no steady frame is idle-skipped: what
        // is measured is a frame that really replays and draws the screen.
        if constexpr (has_tick<T>::value)
            b.c->set_tick(++tick);
        b.frame();
        build.push_back(b.build_ms);
        end.push_back(b.end_ms);
    }
}

template <class T>
PerfRow run_perf(const char* name, int k)
{
    const int steady = g_opt.quick ? 12 : 48;
    PerfRow   row{};
    row.name = name;
    row.k    = k;

    // Phase 1: the raw record cost -- dynamic caching off and every
    // recording thrown out before each frame, so the paint statements all
    // run: what a frame costs when everything must be painted afresh.
    double end_nc0, end_nc_k;
    {
        dil::set_dynamic_paint_caching(false);
        Bare<T> b;
        b.c->set_n(0);
        std::vector<double> build0, end0;
        for (int i = 0; i < steady / 2; ++i)
        {
            dil::repaint_all();
            perf_steady(b, 1, build0, end0);
        }
        b.c->set_n(k);
        b.frame();
        std::vector<double> buildk, endk;
        for (int i = 0; i < steady; ++i)
        {
            dil::repaint_all();
            perf_steady(b, 1, buildk, endk);
        }
        end_nc0 = median(end0);
        end_nc_k = median(endk);
        dil::set_dynamic_paint_caching(true);
    }

    // Phase 2: shipping configuration, fresh component.
    {
        Bare<T> b;
        b.c->set_n(0);
        std::vector<double> build0, end0;
        perf_steady(b, steady / 2, build0, end0);
        const int items0 = count_items(b.c->root());

        b.c->set_n(k);
        b.frame();
        row.first_ms = b.build_ms + b.end_ms;

        std::vector<double> buildk, endk;
        const dil::PaintCacheCounters before = dil::paint_cache_counters();
        perf_steady(b, steady, buildk, endk);
        const dil::PaintCacheCounters after = dil::paint_cache_counters();

        const int items_k = count_items(b.c->root());
        row.items_per     = (items_k - items0 + k / 2) / k;
        row.build_us_per  = (median(buildk) - median(build0)) * 1000.0 / k;
        row.end_us_per    = (median(endk) - median(end0)) * 1000.0 / k;
        row.end_nc_us_per = (end_nc_k - end_nc0) * 1000.0 / k;
        row.replays_per_frame =
            (double)(after.replayed - before.replayed) / (double)steady;

        const dil::DrawList& dl = dil::draw_list();
        row.vtx_per = (double)dl.vertices().size() / k;
        row.cmd_per = (double)dl.commands().size() / k;

        // Churn: one instance leaves, comes back -- the repeated block's
        // erase/build path and the relayout it forces.
        std::vector<double> churn;
        for (int i = 0; i < steady / 2; ++i)
        {
            b.c->set_n(i % 2 ? k : k - 1);
            b.frame();
            churn.push_back(b.build_ms + b.end_ms);
        }
        row.churn_ms = median(churn);
    }
    return row;
}

//-----------------------------------------------------------------------------
// mem: the CRT debug heap across checkpoints (Debug builds only).
//-----------------------------------------------------------------------------

struct MemRow
{
    const char* name;
    int         k;
    long long   base_bytes;   // Screen + 1 instance, after warm-up
    long long   per_bytes;    // marginal, averaged over K more instances
    int         per_items;
    long long   left_bytes;   // still held after the screen is destroyed (2nd cycle)
    size_t      type_size;    // sizeof(ui::ProbeX)
};

#if AUDIT_CRT_MEM
long long crt_live_delta(_CrtMemState* a, _CrtMemState* b)
{
    _CrtMemState d;
    // _CrtMemDifference answers whether anything differs; the sizes are what
    // is wanted either way.
    _CrtMemDifference(&d, a, b);
    long long bytes = 0;
    for (int i = 0; i < _MAX_BLOCKS; ++i)
        if (i != _CRT_BLOCK && i != _FREE_BLOCK)
            bytes += (long long)d.lSizes[i];
    return bytes;
}
#endif

template <class T>
MemRow run_mem(const char* name, int k)
{
    MemRow row{};
    row.name      = name;
    row.k         = k;
    row.type_size = sizeof(T);
#if AUDIT_CRT_MEM
    // Warm the globals this control touches (atlas glyphs, pools, theme) so
    // the measured screen pays only for itself.
    for (int cycle = 0; cycle < 2; ++cycle)
    {
        _CrtMemState s0, s1, s2, s3;
        _CrtMemCheckpoint(&s0);
        {
            dil::test::Screen<T> s;
            s.frames(3);
            _CrtMemCheckpoint(&s1);
            (*s).set_n(1 + k);
            s.frames(3);
            _CrtMemCheckpoint(&s2);
        }
        _CrtMemCheckpoint(&s3);
        if (cycle == 1)
        {
            row.base_bytes = crt_live_delta(&s0, &s1);
            row.per_bytes  = (crt_live_delta(&s1, &s2) + k / 2) / k;
            row.left_bytes = crt_live_delta(&s0, &s3);
        }
    }
    {
        dil::test::Screen<T> s;
        s.frames(2);
        const int i1 = count_items(s.root());
        (*s).set_n(1 + k);
        s.frames(2);
        const int i2  = count_items(s.root());
        row.per_items = (i2 - i1 + k / 2) / k;
    }
#endif
    return row;
}

//-----------------------------------------------------------------------------
// exercise: the input storm, one screen per control. Meant to be run under
// ASAN and the Debug CRT; the checks are the sanitizers', not asserts here.
//-----------------------------------------------------------------------------

struct Flags
{
    bool animated, opener, typed, dragx, dragy;
};

template <class T>
void storm_common(dil::test::Screen<T>& s, const Flags& f)
{
    using namespace dil::keys;

    // Taps across the whole screen: whatever is there gets pressed, released,
    // overlapped by the next press.
    for (int gy = 0; gy < 8; ++gy)
        for (int gx = 0; gx < 4; ++gx)
            s.tap(kW * (0.125f + 0.25f * (float)gx), kH * (0.0625f + 0.125f * (float)gy));

    // Keyboard: focus walks, arrows, the acting keys, text.
    for (int i = 0; i < 4; ++i)
        s.key(Key_Tab);
    s.key(Key_Left);
    s.key(Key_Right);
    s.key(Key_Up);
    s.key(Key_Down);
    s.key(Key_Home);
    s.key(Key_End);
    s.key(Key_Space);
    s.key(Key_Return);
    if (f.typed)
    {
        s.tap(kW * 0.5f, 40.0f);
        s.type(u8"Hej världen \U0001F600 end");
        s.key(Key_Return);
        s.key(Key_Escape);
    }

    // Gestures: flicks and slow mouse drags, along both axes, plus a cancel
    // mid-gesture and a wheel.
    if (f.dragx)
        for (float y : { 0.2f, 0.5f, 0.8f })
        {
            s.swipe_at(kW * 0.2f, kH * y, kW * 0.6f, 0.0f);
            s.mouse_drag(kW * 0.8f, kH * y, kW * 0.2f, kH * y);
        }
    if (f.dragy)
    {
        s.swipe_at(kW * 0.5f, kH * 0.6f, 0.0f, -kH * 0.3f);
        s.mouse_drag(kW * 0.5f, kH * 0.3f, kW * 0.5f, kH * 0.7f);
    }
    s.swipe_at(kW * 0.5f, kH * 0.7f, 0.0f, -200.0f);
    s.wheel(kW * 0.5f, kH * 0.5f, 0.0f, -3.0f);
    s.press(7, kW * 0.3f, kH * 0.3f);
    s.move(7, kW * 0.4f, kH * 0.4f);
    s.cancel_input();

    // A long press in the middle.
    s.press(1, kW * 0.5f, kH * 0.25f);
    s.advance(900);
    s.release(1, kW * 0.5f, kH * 0.25f);
    s.frames(2);

    s.back();
    s.frames(2);
}

template <class T>
void run_exercise(const char* name, int k, const Flags& f)
{
    printf("  %-18s ...", name);
    fflush(stdout);
    {
        dil::test::Screen<T> s;
        (*s).set_n(k < 6 ? k : 6);
        s.frames(4);

        if constexpr (has_open<T>::value)
        {
            // Open what opens, storm into it, close it with Back, twice.
            for (int i = 0; i < 2; ++i)
            {
                s.call(&T::fn_openMain);
                s.frames(8);
                s.tap(kW * 0.5f, kH * 0.5f);
                s.key(dil::keys::Key_Down);
                s.key(dil::keys::Key_Return);
                s.back();
                s.frames(4);
            }
        }
        storm_common(s, f);

        // Repeated-block churn: all gone, back again, half, the erase and
        // rebuild paths delegates go through in a live list.
        (*s).set_n(0);
        s.frames(2);
        (*s).set_n(k);
        s.frames(2);
        (*s).set_n(k / 2 + 1);
        s.frames(2);

        // Theme flip: every Theme.* binding re-evaluates, twice.
        ui::Theme::set_dark(true);
        s.frames(3);
        ui::Theme::set_dark(false);
        s.frames(3);
    }
    // A second, smaller screen: a fresh build at another size, then gone.
    {
        dil::test::ScreenOptions o;
        o.width  = 320.0f;
        o.height = 480.0f;
        o.scale  = 2.0f;
        dil::test::Screen<T> s(o);
        (*s).set_n(2);
        s.frames(3);
    }
    printf(" done\n");
}

//-----------------------------------------------------------------------------
// gallery: the same storm against samples/demo's ControlsGallery.
//-----------------------------------------------------------------------------

void tap_all(dil::test::Screen<ui::ControlsGallery>& s, const char* type, int cap = 40)
{
    std::vector<dil::test::Found> hits = s.find_all(type);
    int n = 0;
    for (const dil::test::Found& h : hits)
    {
        if (++n > cap)
            break;
        s.tap(h);
    }
}

void run_gallery()
{
    printf("gallery: ControlsGallery storm\n");
    size_t priv0 = process_private_bytes();
#if AUDIT_CRT_MEM
    _CrtMemState m0, m1;
    _CrtMemCheckpoint(&m0);
#endif
    for (int cycle = 0; cycle < 2; ++cycle)
    {
        dil::test::Screen<ui::ControlsGallery> s;
        s.frames(8);
        printf("  items %d\n", count_items(s.root()));

        // Every press target the gallery holds, type family by type family.
        for (const char* t : { "Button", "ToolButton", "RoundButton", "CheckBox", "RadioButton",
                               "Switch", "ItemDelegate", "CheckDelegate", "TabButton" })
            tap_all(s, t);

        // The values: drag across each slider-like control.
        for (const char* t : { "Slider", "RangeSlider", "Dial" })
            for (const dil::test::Found& h : s.find_all(t))
            {
                const dil::Rect r = h.rect();
                const float     scale = 2.625f;
                s.mouse_drag(r.x / scale + 4.0f, (r.y + r.h * 0.5f) / scale,
                             (r.x + r.w) / scale - 4.0f, (r.y + r.h * 0.5f) / scale);
            }

        // Text: into the field and the area.
        {
            std::vector<dil::test::Found> fields = s.find_all("TextField");
            if (!fields.empty())
            {
                s.tap(fields.front());
                s.type(u8"Audit \U0001F9EA text");
                s.key(dil::keys::Key_Return);
            }
            std::vector<dil::test::Found> areas = s.find_all("TextArea");
            if (!areas.empty())
            {
                s.tap(areas.front());
                s.type("Line one\nLine two");
                s.key(dil::keys::Key_Escape);
            }
        }

        // What opens over the screen: each opener, a tap into it, Back out.
        for (const char* sel : { "Button{text='Popup'}", "Button{text='Dialog'}",
                                 "Button{text='Drawer'}", "ToolButton{text='Menu'}" })
        {
            std::vector<dil::test::Found> b = s.find_all(sel);
            if (b.empty())
                continue;
            s.tap(b.front());
            s.frames(8);
            s.tap(kW * 0.5f, kH * 0.5f);
            s.back();
            s.frames(4);
        }

        // The ComboBox: open, pick the row below it.
        {
            std::vector<dil::test::Found> combos = s.find_all("ComboBox");
            if (!combos.empty())
            {
                s.tap(combos.front());
                s.frames(6);
                const dil::Rect r = combos.front().rect();
                s.tap(r.x / 2.625f + 20.0f, (r.y + r.h) / 2.625f + 30.0f);
                s.frames(4);
            }
        }

        // The Tumbler: a flick.
        {
            std::vector<dil::test::Found> t = s.find_all("Tumbler");
            if (!t.empty())
            {
                const dil::Rect r = t.front().rect();
                s.swipe_at((r.x + r.w * 0.5f) / 2.625f, (r.y + r.h * 0.5f) / 2.625f, 0.0f, -60.0f);
            }
        }

        // The SwipeDelegates: aside and back.
        for (const dil::test::Found& h : s.find_all("SwipeDelegate"))
        {
            const dil::Rect r = h.rect();
            s.swipe_at((r.x + r.w * 0.5f) / 2.625f, (r.y + r.h * 0.5f) / 2.625f, -120.0f, 0.0f);
        }

        // Scroll the whole page down and back while things animate.
        for (int i = 0; i < 12; ++i)
            s.swipe_at(kW * 0.5f, kH * 0.7f, 0.0f, -300.0f);
        for (int i = 0; i < 12; ++i)
            s.swipe_at(kW * 0.5f, kH * 0.3f, 0.0f, 300.0f);

        // StackView push/pop.
        for (const char* sel : { "Button{text='Open detail'}", "Button{text='Back'}" })
        {
            std::vector<dil::test::Found> b = s.find_all(sel);
            if (!b.empty())
            {
                s.tap(b.front());
                s.frames(6);
            }
        }

        // Theme, both ways.
        tap_all(s, "Button{text='Dark'}", 1);
        s.frames(4);
        tap_all(s, "Button{text='Light'}", 1);
        s.frames(4);

        s.back();

#if AUDIT_CRT_MEM
        if (cycle == 0)
            _CrtMemCheckpoint(&m1);
#endif
    }
#if AUDIT_CRT_MEM
    _CrtMemState m2;
    _CrtMemCheckpoint(&m2);
    printf("  heap after cycle 1 +%lld B, after cycle 2 +%lld B more (a leak repeats; a cache stops)\n",
           crt_live_delta(&m0, &m1), crt_live_delta(&m1, &m2));
    csv("gallery", "ControlsGallery", "cycle2_leak_bytes", (double)crt_live_delta(&m1, &m2));
#endif
    printf("  private bytes %zu -> %zu\n", priv0, process_private_bytes());

    // Frame cost of the whole gallery, built and steady.
    {
        Bare<ui::ControlsGallery> b;
        b.frame();
        const double first = b.build_ms + b.end_ms;
        std::vector<double> build, end;
        perf_steady(b, 48, build, end);
        const dil::DrawList& dl = dil::draw_list();
        printf("  first frame %.2f ms; steady build %.3f ms + end %.3f ms; %zu vtx %zu cmds\n",
               first, median(build), median(end), dl.vertices().size(), dl.commands().size());
        csv("gallery", "ControlsGallery", "steady_build_ms", median(build));
        csv("gallery", "ControlsGallery", "steady_end_ms", median(end));
    }
}

//-----------------------------------------------------------------------------
// bench-path: where a LoadingIndicator-shaped fill spends its time, stage by
// stage, outside any screen (controls audit follow-up).
//-----------------------------------------------------------------------------

void run_bench_path()
{
    using dil::expressive::loading_points;
    const int reps = 2000;

    // One real frame so the draw list has its clip and white uv.
    dil::set_frame_time(1.0f / 60.0f, 1.0);
    const dil::Rect r{ 0.0f, 0.0f, 400.0f, 800.0f };
    dil::set_display(r);
    dil::Frame f = dil::begin_region(r, 1.0f);

    double t_pts = 0, t_split = 0, t_fill = 0;
    dil::Path    split_out;
    for (int i = 0; i < reps; ++i)
    {
        // A fresh frame now and then, so the draw list stays frame-sized
        // rather than growing over all the reps.
        if (i % 50 == 49)
        {
            dil::end(f);
            dil::set_frame_time(1.0f / 60.0f, 1.0 + i * 0.016);
            f = dil::begin_region(r, 1.0f);
        }
        const float t = (float)(i % 455) / 65.0f;
        auto t0 = Clock::now();
        std::vector<dil::Point> pts = loading_points(t, 48.0f, 48.0f, 38.0f / 48.0f);
        auto t1 = Clock::now();
        dil::Path path;
        path.move_to(dil::Vec2{ pts[0].x, pts[0].y });
        for (size_t k = 1; k < pts.size(); ++k)
            path.line_to(dil::Vec2{ pts[k].x, pts[k].y });
        path.close();
        auto t2 = Clock::now();
        split_out.clear();
        const bool used = dil::split_crossings(path, dil::FillRule::Winding, split_out);
        auto t3 = Clock::now();
        dil::fill_path(*f.ctx.dl, used ? split_out : path, 0xff4040ffu, dil::FillRule::Winding);
        auto t4 = Clock::now();
        t_pts += ms_between(t0, t1) + ms_between(t1, t2);
        t_split += ms_between(t2, t3);
        t_fill += ms_between(t3, t4);
    }
    printf("bench-path over %d reps (us each): points+path %.2f  split %.2f  fill(fringe+earclip+emit) %.2f\n",
           reps, t_pts * 1000.0 / reps, t_split * 1000.0 / reps, t_fill * 1000.0 / reps);
    dil::end(f);
}

//-----------------------------------------------------------------------------
// the registry
//-----------------------------------------------------------------------------

void run_sizes()
{
    printf("%-28s %10s\n", "control type", "sizeof B");
#define AUDIT_SIZE(T)                                      \
    if (selected(#T))                                      \
    {                                                      \
        printf("%-28s %10zu\n", #T, sizeof(ui::T));        \
        csv("sizes", #T, "sizeof", (double)sizeof(ui::T)); \
    }
#include "sizes.inc"
#undef AUDIT_SIZE
}

void run_all_perf()
{
    printf("%-18s %4s %6s | %9s %11s %11s %11s %9s | %8s %7s %8s\n", "control", "K", "items",
           "first ms", "build us/i", "replay u/i", "record u/i", "churn ms", "vtx/i", "cmd/i",
           "replay/f");
    std::vector<PerfRow> rows;
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY) \
    if (selected(NAME))                                         \
        rows.push_back(run_perf<ui::T>(NAME, K));
#include "registry.inc"
#undef AUDIT_PROBE
    for (const PerfRow& r : rows)
    {
        printf("%-18s %4d %6d | %9.2f %11.2f %11.2f %11.2f %9.2f | %8.0f %7.1f %8.1f\n", r.name,
               r.k, r.items_per, r.first_ms, r.build_us_per, r.end_us_per, r.end_nc_us_per,
               r.churn_ms, r.vtx_per, r.cmd_per, r.replays_per_frame);
        csv("perf", r.name, "first_ms", r.first_ms);
        csv("perf", r.name, "items_per", r.items_per);
        csv("perf", r.name, "build_us_per", r.build_us_per);
        csv("perf", r.name, "replay_us_per", r.end_us_per);
        csv("perf", r.name, "record_us_per", r.end_nc_us_per);
        csv("perf", r.name, "churn_ms", r.churn_ms);
        csv("perf", r.name, "vtx_per", r.vtx_per);
        csv("perf", r.name, "cmd_per", r.cmd_per);
        csv("perf", r.name, "replays_per_frame", r.replays_per_frame);
    }
}

void run_all_mem()
{
#if !AUDIT_CRT_MEM
    printf("--mem needs a Debug (CRT debug heap) build without ASAN; this one is not.\n");
#else
    printf("%-18s %4s | %12s %12s %7s %12s %10s\n", "control", "K", "base B", "B/inst",
           "items/i", "left B", "sizeof");
    std::vector<MemRow> rows;
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY) \
    if (selected(NAME))                                         \
        rows.push_back(run_mem<ui::T>(NAME, K));
#include "registry.inc"
#undef AUDIT_PROBE
    for (const MemRow& r : rows)
    {
        printf("%-18s %4d | %12lld %12lld %7d %12lld %10zu\n", r.name, r.k, r.base_bytes,
               r.per_bytes, r.per_items, r.left_bytes, r.type_size);
        csv("mem", r.name, "base_bytes", (double)r.base_bytes);
        csv("mem", r.name, "bytes_per_instance", (double)r.per_bytes);
        csv("mem", r.name, "items_per_instance", r.per_items);
        csv("mem", r.name, "leftover_bytes", (double)r.left_bytes);
        csv("mem", r.name, "sizeof", (double)r.type_size);
    }
#endif
}

void run_all_exercise()
{
    printf("exercise: storms (checks are the sanitizers')\n");
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY)        \
    if (selected(NAME))                                                \
    {                                                                  \
        Flags f{ ANIM != 0, OPEN != 0, TYPED != 0, DX != 0, DY != 0 }; \
        run_exercise<ui::T>(NAME, K, f);                               \
    }
#include "registry.inc"
#undef AUDIT_PROBE
    printf("exercise: all done\n");
}

void run_list()
{
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY) printf("%s\n", NAME);
#include "registry.inc"
#undef AUDIT_PROBE
}

//-----------------------------------------------------------------------------
// peek: does each probe actually show its control? Instances found by type,
// the first one's size, and how much ink the frame leaves on the screen.
//-----------------------------------------------------------------------------

template <class T>
void run_peek(const char* name, const char* sel, int k)
{
    dil::test::Screen<T> s;
    const int want = k < 6 ? k : 6;
    (*s).set_n(want);
    s.frames(4);
    const std::vector<dil::test::Found> hits = s.find_all(sel);
    dil::Rect r{};
    if (!hits.empty())
        r = hits.front().rect();
    const dil::test::Bitmap shot = s.grab();
    long long inked = 0;
    for (size_t i = 3; i < shot.rgba.size(); i += 4)
        if (shot.rgba[i] != 0)
            ++inked;
    const double pct = shot.ok() ? 100.0 * (double)inked / ((double)shot.w * shot.h) : -1.0;
    printf("%-18s %-14s found %2zu/%d  first %4.0fx%-4.0f  ink %5.1f%%%s\n", name, sel,
           hits.size(), want, r.w, r.h, pct,
           hits.size() < (size_t)want || r.w <= 1.0f || r.h <= 1.0f ? "   <-- check" : "");
    csv("peek", name, "found", (double)hits.size());
    csv("peek", name, "ink_pct", pct);
}

void run_all_peek()
{
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY) \
    if (selected(NAME))                                         \
        run_peek<ui::T>(NAME, SEL, K);
#include "registry.inc"
#undef AUDIT_PROBE
}

//-----------------------------------------------------------------------------
// shot: one PNG per probe into a directory, popups opened too -- the visual
// A/B for a controls change (python compare across two directories).
//-----------------------------------------------------------------------------

template <class T>
void run_shot(const char* name, int k, const std::string& dir)
{
    dil::test::Screen<T> s;
    (*s).set_n(k < 6 ? k : 6);
    s.frames(5);
    const dil::test::Bitmap closed = s.grab();
    dil::write_image_file(dir + "/" + name + ".png", closed.rgba.data(), closed.w, closed.h);
    if constexpr (has_open<T>::value)
    {
        s.call(&T::fn_openMain);
        s.frames(10);
        const dil::test::Bitmap open = s.grab();
        dil::write_image_file(dir + "/" + name + "-open.png", open.rgba.data(), open.w, open.h);
    }
}

void run_all_shot(const std::string& dir)
{
#define AUDIT_PROBE(T, NAME, SEL, K, ANIM, OPEN, TYPED, DX, DY) \
    if (selected(NAME))                                         \
        run_shot<ui::T>(NAME, K, dir);
#include "registry.inc"
#undef AUDIT_PROBE
    printf("shots in %s\n", dir.c_str());
}

} // namespace

int main(int argc, char** argv)
{
    std::string font = std::string(AUDIT_ROOT_DIR) + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf";
    bool sizes = false, mem = false, perf = false, exercise = false, gallery = false, list = false;
    bool peek = false, bench_path = false;
    std::string shot_dir;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--sizes") sizes = true;
        else if (a == "--peek") peek = true;
        else if (a == "--bench-path") bench_path = true;
        else if (a == "--shot" && i + 1 < argc) shot_dir = argv[++i];
        else if (a == "--mem") mem = true;
        else if (a == "--perf") perf = true;
        else if (a == "--exercise") exercise = true;
        else if (a == "--gallery") gallery = true;
        else if (a == "--list") list = true;
        else if (a == "--quick") g_opt.quick = true;
        else if (a == "--only" && i + 1 < argc) g_opt.only = argv[++i];
        else if (a == "--csv" && i + 1 < argc) g_opt.csv = argv[++i];
        else if (a == "--font" && i + 1 < argc) font = argv[++i];
        else
        {
            printf("unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    if (!sizes && !mem && !perf && !exercise && !gallery && !list && !peek && !bench_path &&
        shot_dir.empty())
    {
        printf("one of: --sizes --peek --shot <dir> --mem --perf --exercise --gallery --list  "
               "[--only s] [--csv f] [--font f] [--quick]\n");
        return 2;
    }

    if (!g_opt.csv.empty())
        g_csv = fopen(g_opt.csv.c_str(), "a");

    dil::font::set_default(dil::font::load_file(font.c_str()), 13.0f);

    if (list) run_list();
    if (sizes) run_sizes();
    if (bench_path) run_bench_path();
    if (peek) run_all_peek();
    if (!shot_dir.empty()) run_all_shot(shot_dir);
    if (perf) run_all_perf();
    // Since 2026-10-19 every dil::test::Screen makes the offscreen GPU context
    // before its first frame, so text really draws here: each Text's glyph
    // quads (Text::quads_) and the paint caches' recordings of them are now
    // counted, as on a device. Runs before that drew no glyphs (no texture,
    // add_image() returned early) and undercount text-bearing controls by
    // ~1.5 KB per Label (runs in tests/guide-fixes/heap/).
    if (mem) run_all_mem();
    if (exercise) run_all_exercise();
    if (gallery) run_gallery();

    if (g_csv)
        fclose(g_csv);
    return 0;
}
