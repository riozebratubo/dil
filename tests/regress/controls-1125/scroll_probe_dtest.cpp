// Controls review 2026-11-25 (pass 43): every control in a page that scrolls.
// A finger or the mouse dragged up from a control, and the wheel over it, should
// move the page as they do from bare page, and leave the control as it was
// (nothing clicked, nothing changed, nothing drawn held). A tool: prints a row
// per control and gesture.
#include "scroll-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;
using dil::PointerDevice;

namespace sc1125 {
using P = ui::Scroll1125;
using S = Screen<P>;

struct Cell { const char* name; float fx; };
static const Cell kCells[] = {
#include "scroll-cells.txt"
};
static const int kCount = (int)(sizeof kCells / sizeof kCells[0]);

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width = 400.0f; o.height = 600.0f; o.scale = 1.0f;
    return o;
}

static std::string snap(S& s)
{
    std::string out;
    s.call_with([&](P& p, const dil::Ctx& c) { out = p.fn_snap(); });
    return out;
}

static int diff(const Bitmap& a, const Bitmap& b)
{
    int n = 0;
    for (size_t i = 0; i + 3 < a.rgba.size() && i + 3 < b.rgba.size(); i += 4)
    {
        int m = 0;
        for (int k = 0; k < 3; ++k) m = std::max(m, abs((int)a.rgba[i + k] - (int)b.rgba[i + k]));
        if (m > 4) ++n;
    }
    return n;
}

// 0 finger up, 1 mouse up, 2 wheel, 3 finger down (the page going back)
static void gesture(S& s, int g, float x, float y)
{
    if (g == 2)
    {
        for (int k = 0; k < 3; ++k) { s.wheel(x, y, 0.0f, -1.0f); s.advance(30); }
        s.advance(1500);
        return;
    }
    const PointerDevice d = g == 1 ? PointerDevice::Mouse : PointerDevice::Touch;
    const int   id  = g == 1 ? 0 : 1;
    const float dir = g == 3 ? 1.0f : -1.0f;
    const bool  h   = g == 4;
    s.press(id, x, y, d);
    s.advance(30);
    for (int k = 1; k <= 12; ++k) { s.move(id, x + (h ? -12.0f * k : 0.0f), y + (h ? 0.0f : dir * 12.0f * k), d); s.advance(16); }
    s.advance(300);   // no fling: the finger rests before it lifts
    s.release(id, x + (h ? -144.0f : 0.0f), y + (h ? 0.0f : dir * 144.0f), d);
    s.advance(1500);
}

static void one(int i, int g, bool& header)
{
    static const char* gn[] = { "finger", "mouse", "wheel", "fingerDn", "fingerLeft" };
    double base = 0;
    {
        S s(opts());
        s.frames(5);
        const dil::Rect r = s.find("#c" + std::to_string(i)).rect();
        const float want = r.y + r.h * 0.5f - 300.0f;
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scrollTo(c, want); });
        s.frames(5);
        const double cy0 = g == 4 ? s->cx() : s->cy();
        gesture(s, g, 392.0f, 300.0f);
        base = (g == 4 ? s->cx() : s->cy()) - cy0;
    }
    S s(opts());
    s.frames(5);
    dil::Rect r = s.find("#c" + std::to_string(i)).rect();
    const float want = r.y + r.h * 0.5f - 300.0f;
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scrollTo(c, want); });
    s.frames(5);
    r = s.find("#c" + std::to_string(i)).rect();
    const float x = r.x + r.w * kCells[i].fx, y = r.y + r.h * 0.5f;
    if (g == 2 || g == 1) { s.hover(x, y); s.advance(600); }
    const double      cy0 = g == 4 ? s->cx() : s->cy();
    const double      cyv = s->cy();
    const std::string st0 = snap(s);
    const Bitmap      ref = s.grab();
    gesture(s, g, x, y);
    const double      d   = (g == 4 ? s->cx() : s->cy()) - cy0;
    const std::string st1 = snap(s);
    const std::string log = s->log();
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scrollTo(c, (float)cyv); p.fn_scrollX(c, 0.0); });
    if (g == 2 || g == 1) s.hover(x, y);
    s.advance(1500);
    const int px = diff(ref, s.grab());
    const bool odd = fabs(d - base) > 1.0 || !log.empty() || st0 != st1 || px > 0;
    (void)header;
    printf("%c %-13s %-8s page %+7.1f (bare %+7.1f) log[%s] state %s pixels %d\n", odd ? '!' : ' ', kCells[i].name, gn[g],
           d, base, log.c_str(), st0 == st1 ? "same" : "CHANGED", px);
    if (st0 != st1) printf("      %s\n      %s\n", st0.c_str(), st1.c_str());
    fflush(stdout);
}

DIL_TEST(Scroll1125, all)
{
    bool h = false;
    const char* only = getenv("SCROLL_ONLY");
    for (int g = 0; g < 5; ++g)
        for (int i = 0; i < kCount; ++i)
            if (!only || std::string(only) == kCells[i].name)
                one(i, g, h);
}
} // namespace sc1125

// The page's place after each notch over one control (SCROLL_ONLY names it).
namespace sc1125 {
DIL_TEST(Scroll1125, notches)
{
    const char* only = getenv("SCROLL_ONLY");
    for (int i = 0; i < kCount; ++i)
    {
        if (!only || std::string(only) != kCells[i].name) continue;
        for (int dir = -1; dir <= 1; dir += 2)
        {
            S s(opts());
            s.frames(5);
            dil::Rect r = s.find("#c" + std::to_string(i)).rect();
            const float want = r.y + r.h * 0.5f - 300.0f;
            s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scrollTo(c, want); });
            s.frames(5);
            r = s.find("#c" + std::to_string(i)).rect();
            const float x = r.x + r.w * kCells[i].fx, y = r.y + r.h * 0.5f;
            s.hover(x, y);
            s.advance(600);
            printf("N %s dir %d start %.1f:", kCells[i].name, dir, s->cy());
            for (int k = 0; k < 5; ++k)
            {
                s.wheel(x, y, 0.0f, (float)dir);
                s.advance(200);
                printf(" %.1f", s->cy());
            }
            printf("  state %s\n", snap(s).c_str());
        }
    }
}
}
