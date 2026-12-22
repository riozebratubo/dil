// Where the app's shape puts things when a page is taller than the screen:
//
//   tests\controls-core\screen-test.ps1 -Name stack-probe
#include "stack-probe.dil.h"
#include "theme.dil.h"

#include <stdio.h>

#include <vector>

namespace {

const float kDt   = 0.016f;
double      g_now = 0.0;
const dil::Rect kRegion{ 0.0f, 0.0f, 1080.0f, 2170.0f };

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, 2.75f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::StackProbe s;
    for (int i = 0; i < 6; ++i)
        frame(s);

    const float bottom = kRegion.y + kRegion.h;
    const dil::Rect pages = s.pages().frame;
    const std::vector<dil::Item*>* rk = s.root().child_list();
    const dil::Rect tail = (rk && rk->size() >= 3) ? rk->back()->frame : dil::Rect{};
    const dil::Rect view  = s.view().frame;

    printf("region bottom %.0f\n", bottom);
    printf("pages  y %.0f h %.0f bottom %.0f%s\n", pages.y, pages.h, pages.y + pages.h,
           pages.y + pages.h > bottom + 0.5f ? "   <-- past the screen" : "");
    printf("view   y %.0f h %.0f bottom %.0f%s\n", view.y, view.h, view.y + view.h,
           view.y + view.h > bottom + 0.5f ? "   <-- past the screen" : "");
    printf("tail   y %.0f h %.0f bottom %.0f%s\n", tail.y, tail.h, tail.y + tail.h,
           tail.y + tail.h > bottom + 0.5f ? "   <-- past the screen" : "");
    return 0;
}
