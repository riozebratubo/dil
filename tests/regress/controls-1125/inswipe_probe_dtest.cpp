// Controls review 2026-11-25 (pass 43): a sideways drag that begins on a control
// that takes one, on a SwipeView's page. A tool: prints who got the drag.
#include "inswipe-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using dil::PointerDevice;

namespace is1125 {
using P = ui::InSwipe1125;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width = 400.0f; o.height = 700.0f; o.scale = 1.0f;
    return o;
}

DIL_TEST(InSwipe1125, who_gets_the_drag)
{
    const char* ids[] = { "sl", "rs", "sw", "dl", "sd", "tb", "inner", "tf" };
    const float fx[]  = { 0.8f, 0.8f, 0.1f, 0.5f, 0.7f, 0.75f, 0.7f, 0.7f };
    for (int inter = 1; inter >= 0; --inter)
    for (int dev = 0; dev < 2; ++dev)
        for (int k = 0; k < 8; ++k)
            for (int slow = 0; slow < 1; ++slow)
            {
                S s(opts());
                if (!inter) s.call_with([](P& p, const dil::Ctx&) { p.set_inter(false); });
                s.frames(5);
                const dil::Rect r = s.find(std::string("#") + ids[k]).rect();
                const float x = r.x + r.w * fx[k], y = r.y + r.h * 0.5f;
                const PointerDevice d = dev ? PointerDevice::Mouse : PointerDevice::Touch;
                const int id = dev ? 0 : 1;
                std::string a; s.call_with([&](P& p, const dil::Ctx& c) { a = p.fn_snap(c); });
                s.press(id, x, y, d);
                s.advance(slow ? 400 : 30);
                const int   steps = slow ? 60 : 10;
                const float span  = 150.0f;
                for (int i = 1; i <= steps; ++i) { s.move(id, x - span * i / steps, y, d); s.advance(16); }
                const int mid = s->page();
                s.advance(300);
                s.release(id, x - span, y, d);
                s.advance(1500);
                std::string b; s.call_with([&](P& p, const dil::Ctx& c) { b = p.fn_snap(c); });
                printf("%s %-5s %s: page %d (mid-drag %d) log[%s]\n   before %s\n   after  %s\n", dev ? "mouse" : "touch", ids[k],
                       slow ? "slow" : "fast", s->page(), mid, s->log().c_str(), a.c_str(), b.c_str());
            }
}
} // namespace is1125
