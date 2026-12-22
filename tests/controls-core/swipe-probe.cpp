#include "swipe-probe.dil.h"
#include "theme.dil.h"
// Compiled ad hoc; see the header of this file's .ps1 sibling if any.
#include "dil/runtime/dil_flick.h"
#include <stdio.h>

double g_now = 0.0;
const float kDt = 0.016f;

void frame(ui::SwipeProbe& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{0,0,400,160}, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void frames(ui::SwipeProbe& s, int n) { for (int i=0;i<n;++i) frame(s); }

void dbg(ui::SwipeProbe& s)
{
    dil::Flickable& fl = static_cast<dil::Flickable&>(s.view().flick());
    printf("  DBG dragging=%d flicking=%d contentX=%.1f interactive=%d vel=%.1f\n",
           (int)fl.dragging(), (int)fl.flicking(), fl.content_x(), (int)fl.interactive,
           fl.horizontal_velocity());
}

int main()
{
    ui::SwipeProbe s;
    frames(s, 6);
    printf("count=%d position=%.2f\n", s.view().count(), s.view().position());
    dbg(s);

    dil::input::press(1, 380.0f, 80.0f, g_now);
    frames(s, 2);
    dbg(s);
    for (int i = 1; i <= 8; ++i)
    {
        float t = (float)i / 8.0f;
        dil::input::move(1, 380.0f + (40.0f - 380.0f) * t, 80.0f, g_now);
        frames(s, 1);
        printf("step %d\n", i);
        dbg(s);
    }
    dil::input::release(1, 40.0f, 80.0f, g_now);
    for (int i = 0; i < 40; ++i)
    {
        frame(s);
        printf("post %2d: idx=%d pos=%.2f ", i, s.view().currentIndex(), s.view().position());
        dbg(s);
    }
    printf("after: currentIndex=%d position=%.2f\n", s.view().currentIndex(), s.view().position());
    dbg(s);
    return 0;
}
