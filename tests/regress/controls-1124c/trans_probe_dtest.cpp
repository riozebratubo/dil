// Controls review 2026-11-24c (pass 41): transitions recorded frame by frame.
// Prints one line per transition; a tool, not a pass/fail test.
//   TRANS_DT=120 (frames per second), TRANS_DUMP=<name> TRANS_OUT=<dir> writes PNGs.
#include "trans-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <functional>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace t1124c {

using P = ui::Trans1124c;
using S = Screen<P>;

static float env_f(const char* name, float dflt)
{
    const char* v = getenv(name);
    return v && *v ? (float)atof(v) : dflt;
}

static dil::test::ScreenOptions opts()
{
    static bool             tried = false;
    static dil::font::Face* face  = nullptr;
    const float scale = env_f("TRANS_SCALE", 1.0f);
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
        if (!face)
            printf("NO FACE under %s\n", dir.c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f * scale);
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = scale;
    o.dt     = 1.0f / env_f("TRANS_DT", 60.0f);
    return o;
}

struct Box
{
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    bool empty() const { return x1 < x0; }
    void add(int x, int y)
    {
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
    }
    void add(const Box& b)
    {
        if (b.empty()) return;
        add(b.x0, b.y0);
        add(b.x1, b.y1);
    }
};

// Sum over pixels of the largest channel difference, in whole pixels (255 = 1).
static double dist(const Bitmap& a, const Bitmap& b, Box* box = nullptr)
{
    double sum = 0;
    const size_t n = (size_t)a.w * a.h;
    const uint8_t* p = a.rgba.data();
    const uint8_t* q = b.rgba.data();
    if (memcmp(p, q, n * 4) == 0)
        return 0;
    for (int y = 0; y < a.h; ++y)
    {
        const uint8_t* pr = p + (size_t)y * a.w * 4;
        const uint8_t* qr = q + (size_t)y * a.w * 4;
        if (memcmp(pr, qr, (size_t)a.w * 4) == 0)
            continue;
        for (int x = 0; x < a.w; ++x)
        {
            int m = 0;
            for (int ch = 0; ch < 3; ++ch)
            {
                const int d = abs((int)pr[x * 4 + ch] - (int)qr[x * 4 + ch]);
                if (d > m) m = d;
            }
            if (m)
            {
                sum += m / 255.0;
                if (box) box->add(x, y);
            }
        }
    }
    return sum;
}

static void dump(const std::string& name, const std::vector<Bitmap>& fr, const Box& b)
{
    const char* want = getenv("TRANS_DUMP");
    const char* out  = getenv("TRANS_OUT");
    if (!want || !out || b.empty() || (std::string(",") + want + ",").find("," + name + ",") == std::string::npos)
        return;
    const int pad = 6;
    for (size_t i = 0; i < fr.size(); ++i)
    {
        dil::Rect r{ (float)(b.x0 - pad), (float)(b.y0 - pad), (float)(b.x1 - b.x0 + 1 + 2 * pad), (float)(b.y1 - b.y0 + 1 + 2 * pad) };
        Bitmap c = fr[i].crop(r);
        std::vector<uint8_t> png = dil::encode_png(c.rgba.data(), c.w, c.h);
        char path[512];
        snprintf(path, sizeof path, "%s/%s-%03d.png", out, name.c_str(), (int)i);
        if (FILE* f = fopen(path, "wb"))
        {
            fwrite(png.data(), 1, png.size(), f);
            fclose(f);
        }
    }
}

static void rest(S& s)
{
    // Until nothing wants the next frame, three frames running.
    int quiet = 0;
    for (int i = 0; i < 600 && quiet < 3; ++i)
    {
        s.frame();
        quiet = dil::take_frame_wants().next ? 0 : quiet + 1;
    }
    s.idle(3000);
    s.frames(3);
    for (int i = 0; i < 600 && quiet < 6; ++i)
    {
        s.frame();
        quiet = dil::take_frame_wants().next ? 0 : quiet + 1;
    }
}

typedef std::function<void()> Step;

static void record(S& s, const std::string& name, const std::vector<Step>& steps, int cap = 240)
{
    rest(s);
    std::vector<Bitmap> fr;
    fr.push_back(s.grab());
    for (const Step& st : steps)
    {
        st();
        dil::take_frame_wants();
        fr.push_back(s.grab());
    }
    const size_t input_frames = fr.size() - 1;
    int quiet = 0;
    while ((int)fr.size() < cap && quiet < 4)
    {
        s.frame();
        quiet = dil::take_frame_wants().next ? 0 : quiet + 1;
        fr.push_back(s.grab());
    }
    const bool capped = quiet < 4;
    const size_t n = fr.size();
    std::vector<double> e(n, 0.0), d(n, 0.0), skip(n, 0.0);
    Box box;
    for (size_t i = 1; i < n; ++i)
        e[i] = dist(fr[i], fr[i - 1], &box);
    for (size_t i = 0; i < n; ++i)
        d[i] = dist(fr[i], fr[n - 1]);
    for (size_t i = 2; i < n; ++i)
        skip[i] = (e[i] > 0 && e[i - 1] > 0) ? dist(fr[i], fr[i - 2]) : -1.0;

    size_t first = 0, last = 0;
    for (size_t i = 1; i < n; ++i)
        if (e[i] > 0)
        {
            if (!first) first = i;
            last = i;
        }
    double emax = 0;
    for (size_t i = 1; i < n; ++i)
        if (e[i] > emax) emax = e[i];
    const double floor_ = emax * 0.02 + 3.0;

    std::string flags;
    char buf[160];
    // FLASH: frame i-1 unlike both its neighbours, which are like each other.
    for (size_t i = 2; i < n; ++i)
        if (skip[i] >= 0 && e[i] > floor_ && e[i - 1] > floor_ && skip[i] < 0.35 * std::min(e[i], e[i - 1]))
        {
            snprintf(buf, sizeof buf, " FLASH@%d(%.0f,%.0f->%.0f)", (int)i - 1, e[i - 1], e[i], skip[i]);
            flags += buf;
        }
    // JUMP: one frame's change several times both neighbours', past the input's own frames.
    for (size_t i = input_frames + 2; i + 1 < n; ++i)
        if (e[i] > floor_ * 2 && e[i] > 3.0 * std::max(e[i - 1], e[i + 1]) && e[i] > 0.15 * emax)
        {
            snprintf(buf, sizeof buf, " JUMP@%d(%.0f|%.0f|%.0f)", (int)i, e[i - 1], e[i], e[i + 1]);
            flags += buf;
        }
    // END-JUMP: the last change is large against the one before (snapped to rest).
    if (last >= input_frames + 3 && e[last] > floor_ * 2 && e[last] > 2.5 * e[last - 1] && e[last] > 0.1 * emax)
    {
        snprintf(buf, sizeof buf, " ENDJUMP@%d(%.0f|%.0f)", (int)last, e[last - 1], e[last]);
        flags += buf;
    }
    // STALL: frames that change nothing between ones that do.
    {
        int stall = 0, worst = 0;
        size_t where = 0;
        for (size_t i = first; i <= last && first; ++i)
        {
            stall = e[i] == 0 ? stall + 1 : 0;
            if (stall > worst) { worst = stall; where = i; }
        }
        if (worst >= 2)
        {
            snprintf(buf, sizeof buf, " STALL%dx@%d", worst, (int)where);
            flags += buf;
        }
    }
    // BACK: farther from the end state than the frame before (past the input).
    {
        int back = 0;
        double worst = 0;
        size_t where = 0;
        for (size_t i = input_frames + 1; i < n; ++i)
            if (d[i] > d[i - 1] + floor_)
            {
                ++back;
                if (d[i] - d[i - 1] > worst) { worst = d[i] - d[i - 1]; where = i; }
            }
        if (back)
        {
            snprintf(buf, sizeof buf, " BACK%dx@%d(+%.0f)", back, (int)where, worst);
            flags += buf;
        }
    }
    if (capped) flags += " CAPPED";
    if (!first) flags += " NOCHANGE";
    // Not at rest where it began although the start was at rest: fine. A late start:
    if (first > input_frames + 0 && first > 1 + (steps.size() - 1))
    {
        snprintf(buf, sizeof buf, " LATE%d", (int)(first - input_frames));
        flags += buf;
    }

    const double dt_ms = 1000.0 / env_f("TRANS_DT", 60.0f);
    printf("T %-14s in=%d first=%d last=%d ms=%.0f box=%d,%d %dx%d%s\n", name.c_str(), (int)input_frames, (int)first,
           (int)last, first ? (last - first + 1) * dt_ms : 0.0, box.empty() ? 0 : box.x0, box.empty() ? 0 : box.y0,
           box.empty() ? 0 : box.x1 - box.x0 + 1, box.empty() ? 0 : box.y1 - box.y0 + 1, flags.c_str());
    printf("  e:");
    for (size_t i = 1; i <= last + 1 && i < n; ++i)
        printf(" %.0f", e[i]);
    printf("\n  d:");
    for (size_t i = 0; i <= last + 1 && i < n; ++i)
        printf(" %.0f", d[i]);
    printf("\n");
    fflush(stdout);
    dump(name, fr, box);
}

static Step cmd(S& s, int n)
{
    return [&s, n] { s->set_cmd(n); s.frame(); };
}

static void centre(S& s, const char* sel, float fx, float fy, float& x, float& y)
{
    const dil::Rect r = s.find(sel).rect();
    const float sc = env_f("TRANS_SCALE", 1.0f);
    x = (r.x + r.w * fx) / sc;
    y = (r.y + r.h * fy) / sc;
}

static void tap(S& s, const std::string& name, const char* sel, float fx = 0.5f, float fy = 0.5f)
{
    float x, y;
    centre(s, sel, fx, fy, x, y);
    record(s, name, { [&s, x, y] { s.press(1, x, y); }, [&s, x, y] { s.release(1, x, y); } });
}

static void click(S& s, const std::string& name, const char* sel, float fx = 0.5f, float fy = 0.5f)
{
    float x, y;
    centre(s, sel, fx, fy, x, y);
    const dil::PointerDevice m = dil::PointerDevice::Mouse;
    record(s, name, { [&s, x, y] { s.hover(x, y); }, [&s, x, y, m] { s.press(0, x, y, m); },
                      [&s, x, y, m] { s.release(0, x, y, m); } });
}

DIL_TEST(Trans1124c, all)
{
    S s(opts());
    const char* only = getenv("TRANS_ONLY");
    auto want = [&](const char* group) { return !only || !*only || strstr(only, group); };

    if (want("x1")) { tap(s, "x1-button", "#bt"); tap(s, "x1-button2", "#bt"); }
    if (want("x2")) { record(s, "x2-off", { cmd(s, 52) }); record(s, "x2-on", { cmd(s, 53) }); tap(s, "x2-button", "#bt"); tap(s, "x2-button2", "#bt"); }
    if (want("x3")) { record(s, "x3-dark", { cmd(s, 63) }); record(s, "x3-light", { cmd(s, 64) }); tap(s, "x3-button", "#bt"); tap(s, "x3-button2", "#bt"); }
    if (want("x4")) { record(s, "x4-focus", { cmd(s, 34) }); tap(s, "x4-button", "#bt"); tap(s, "x4-button2", "#bt"); tap(s, "x4-high", "#bth"); tap(s, "x4-button3", "#bt"); }
    if (want("x5")) { record(s, "x5-push3", { cmd(s, 71) }); record(s, "x5-push2", { cmd(s, 72) }); record(s, "x5-pop-to3", { cmd(s, 73) }); record(s, "x5-pop-to1", { cmd(s, 74) }); }
    if (want("x6"))
    {
        const dil::Rect r = s.find("#mb").rect();
        printf("mb rect %.0f,%.0f %.0fx%.0f\n", r.x, r.y, r.w, r.h);
        tap(s, "x6-mb-05", "#mb", 0.05f);
        tap(s, "x6-shut", "#root", 0.95f, 0.95f);
        tap(s, "x6-mb-12", "#mb", 0.12f);
        tap(s, "x6-shut2", "#root", 0.95f, 0.95f);
        tap(s, "x6-mb-25", "#mb", 0.25f);
        tap(s, "x6-shut3", "#root", 0.95f, 0.95f);
    }
    if (want("x7")) { record(s, "x7-focus", { cmd(s, 33) }); tap(s, "x7-field2", "#tfl"); tap(s, "x7-field", "#tf"); }
    if (want("cmd"))
    {
        struct { const char* name; int a, b; } pairs[] = {
            { "switch", 1, 2 }, { "check", 3, 4 }, { "radio", 5, 6 }, { "combo", 7, 8 }, { "menu", 9, 10 },
            { "dialog", 11, 12 }, { "drawer", 13, 14 }, { "popup", 15, 16 }, { "tooltip", 17, 18 },
            { "tabbar", 19, 20 }, { "swipeview", 21, 22 }, { "stack", 23, 24 }, { "progress", 25, 26 },
            { "slider", 27, 28 }, { "tumbler", 29, 30 }, { "pageind", 31, 32 }, { "focus", 33, 34 },
            { "swipedel", 35, 36 }, { "btncheck", 37, 38 }, { "busy", 39, 40 }, { "dial", 41, 42 },
            { "msgdialog", 43, 44 }, { "listscroll", 45, 46 }, { "tri-part", 47, 48 }, { "tri-off", 49, 49 },
            { "range", 50, 51 }, { "disable", 52, 53 }, { "checkdel", 54, 55 }, { "delaychk", 56, 57 },
            { "indeterm", 58, 59 }, { "spin", 60, 60 }, { "placeholder", 61, 62 }, { "replace", 65, 66 },
            { "groupoff", 67, 68 }, { "switch2", 69, 70 }, { "dark", 63, 64 },
        };
        for (auto& p : pairs)
        {
            record(s, std::string(p.name) + "+", { cmd(s, p.a) }, p.a == 39 || p.a == 58 ? 90 : 240);
            if (p.b != p.a)
                record(s, std::string(p.name) + "-", { cmd(s, p.b) });
        }
    }
    if (want("tap"))
    {
        tap(s, "t-button", "#bt");
        tap(s, "t-high", "#bth");
        tap(s, "t-flat", "#btf");
        tap(s, "t-btncheck", "#btc");
        tap(s, "t-btncheck2", "#btc");
        tap(s, "t-check", "#cb");
        tap(s, "t-check2", "#cb");
        tap(s, "t-tri", "#cbt");
        tap(s, "t-tri2", "#cbt");
        tap(s, "t-tri3", "#cbt");
        tap(s, "t-radio", "#rb2");
        tap(s, "t-radio-back", "#rb1");
        tap(s, "t-switch", "#sw");
        tap(s, "t-switch2", "#sw");
        tap(s, "t-tool", "#tbn");
        tap(s, "t-round", "#rbn");
        tap(s, "t-tab3", "#tb", 0.84f);
        tap(s, "t-tab1", "#tb", 0.16f);
        tap(s, "t-tab2", "#tb", 0.5f);
        tap(s, "t-tab1b", "#tb", 0.16f);
        tap(s, "t-checkdel", "#cdl");
        tap(s, "t-checkdel2", "#cdl");
        tap(s, "t-swipedel", "#sd");
        tap(s, "t-combo-open", "#co");
        tap(s, "t-combo-shut", "#root", 0.95f, 0.95f);
        tap(s, "t-menubar", "#mb", 0.25f);
        tap(s, "t-menubar-shut", "#root", 0.95f, 0.95f);
        tap(s, "t-spin-up", "#sp", 0.92f);
        tap(s, "t-pageind", "#pi", 0.9f);
        tap(s, "t-field", "#tf");
        tap(s, "t-field2", "#tfl");
        tap(s, "t-slider", "#sl", 0.8f);
        tap(s, "t-row", "#lv", 0.4f, 0.1f);
    }
    if (want("mouse"))
    {
        click(s, "m-button", "#bt");
        click(s, "m-high", "#bth");
        click(s, "m-flat", "#btf");
        click(s, "m-check", "#cb");
        click(s, "m-switch", "#sw");
        click(s, "m-radio", "#rb2");
        click(s, "m-tab3", "#tb", 0.84f);
        click(s, "m-tool", "#tbn");
        click(s, "m-combo-open", "#co");
        click(s, "m-combo-pick", "#root", 0.42f, 0.14f);
        click(s, "m-menubar", "#mb", 0.25f);
        click(s, "m-menubar-shut", "#root", 0.95f, 0.95f);
        click(s, "m-row", "#lv", 0.4f, 0.1f);
        {
            float x, y;
            centre(s, "#root", 0.97f, 0.5f, x, y);
            record(s, "m-leave", { [&s, x, y] { s.hover(x, y); } });
        }
    }
    if (want("hold"))
    {
        float x, y;
        centre(s, "#db", 0.5f, 0.5f, x, y);
        record(s, "h-delay-press", { [&s, x, y] { s.press(1, x, y); } }, 60);
        record(s, "h-delay-release", { [&s, x, y] { s.release(1, x, y); } });
        centre(s, "#bt", 0.5f, 0.5f, x, y);
        record(s, "h-button-press", { [&s, x, y] { s.press(1, x, y); } });
        record(s, "h-button-release", { [&s, x, y] { s.release(1, x, y); } });
        centre(s, "#swv", 0.7f, 0.5f, x, y);
        std::vector<Step> sw;
        sw.push_back([&s, x, y] { s.press(1, x, y); });
        for (int i = 1; i <= 8; ++i)
            sw.push_back([&s, x, y, i] { s.move(1, x - 18.0f * i, y); });
        sw.push_back([&s, x, y] { s.release(1, x - 144.0f, y); });
        record(s, "h-swipeview", sw);
        centre(s, "#lv", 0.5f, 0.7f, x, y);
        std::vector<Step> fl;
        fl.push_back([&s, x, y] { s.press(1, x, y); });
        for (int i = 1; i <= 6; ++i)
            fl.push_back([&s, x, y, i] { s.move(1, x, y - 15.0f * i); });
        fl.push_back([&s, x, y] { s.release(1, x, y - 90.0f); });
        record(s, "h-flick", fl);
    }
    ui::Theme::set_dark(false);
}

} // namespace t1124c
