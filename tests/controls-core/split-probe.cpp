#include "split-probe.dil.h"
#include "theme.dil.h"
#include <stdio.h>

double g_now = 0.0;
const float kDt = 0.016f;

void frame(ui::SplitProbe& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{0,0,400,200}, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void frames(ui::SplitProbe& s, int n) { for (int i=0;i<n;++i) frame(s); }

int main()
{
    ui::SplitProbe s;
    for (int i = 0; i < 20; ++i)
    {
        frame(s);
        const dil::Item* bars = s.view().root().child_list()->at(1);
        printf("frame %2d: count=%d bars.children=%zu\n", i, s.view().count(),
               bars->child_list()->size());
    }
    printf("left.w=%.1f right.w=%.1f count=%d\n",
           s.left().root().frame.w, s.right().root().frame.w, s.view().count());

    const dil::Item* panesBox = s.view().root().child_list()->at(0);
    printf("left.root=%p right.root=%p panes[0]=%p panes[1]=%p\n",
           (void*)&s.left().root(), (void*)&s.right().root(),
           (void*)panesBox->child_list()->at(0), (void*)panesBox->child_list()->at(1));
    const dil::Item* bars = s.view().root().child_list()->at(1);
    const dil::Item* grip = bars->child_list()->empty() ? nullptr : bars->child_list()->at(0);
    if (!grip) { printf("no handle found\n"); return 1; }
    printf("handle x=%.1f w=%.1f h=%.1f y=%.1f\n", grip->frame.x, grip->frame.w, grip->frame.h, grip->frame.y);

    const float hx = grip->frame.x + grip->frame.w * 0.5f;
    const float hy = grip->frame.y + grip->frame.h * 0.5f;
    dil::input::press(1, hx, hy, g_now);
    frames(s, 2);
    printf("after press: grabX=%.1f grabY=%.1f\n", s.view().grabX(), s.view().grabY());
    for (int i = 1; i <= 8; ++i)
    {
        float t = (float)i / 8.0f;
        dil::input::move(1, hx + 60.0f * t, hy, g_now);
        frames(s, 1);
        printf("step %d left.w=%.1f right.w=%.1f grabX=%.1f\n", i, s.left().root().frame.w,
               s.right().root().frame.w, s.view().grabX());
    }
    dil::input::release(1, hx + 60.0f, hy, g_now);
    frames(s, 4);
    printf("after left.w=%.1f right.w=%.1f\n", s.left().root().frame.w, s.right().root().frame.w);
    printf("raw left w_mode=%d w_off=%.1f frame.w=%.1f max_w=%.1f\n",
           (int)s.left().root().w_mode, s.left().root().w_off, s.left().root().frame.w,
           s.left().root().max_w);
    return 0;
}
