// Scrolls the app's gallery to its end in a device-sized region and reports
// whether its last row is fully on the screen.
//
//   tests\controls-core\screen-test.ps1 -Name gallery-probe
#include "gallery-probe.dil.h"
#include "theme.dil.h"

#include "dil/render/dil_font.h"

#include <stdio.h>

#include <string>
#include <vector>

namespace {

const float kDt   = 0.016f;
double      g_now = 0.0;

// <serial>: 1080 x 2400 at 2.75, less the status bar and the navigation bar.
const float kScale = 2.75f;
const dil::Rect kRegion{ 0.0f, 0.0f, 1080.0f, 2170.0f };

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, kScale);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

template <class C>
void drag_up(C& s, float from_y, float to_y)
{
    const float x = kRegion.x + kRegion.w * 0.5f;
    dil::input::press(1, x, from_y, g_now);
    frames(s, 2);
    for (int i = 1; i <= 8; ++i)
    {
        const float t = (float)i / 8.0f;
        dil::input::move(1, x, from_y + (to_y - from_y) * t, g_now);
        frames(s, 1);
    }
    dil::input::release(1, x, to_y, g_now);
    frames(s, 20);
}

// The lowest edge anything under `it` is drawn at.
float deepest(const dil::Item* it)
{
    if (!it)
        return 0.0f;
    float bottom = it->frame.y + it->frame.h;
    if (const std::vector<dil::Item*>* k = it->child_list())
        for (const dil::Item* ch : *k)
            bottom = fmaxf(bottom, deepest(ch));
    return bottom;
}

} // namespace

const std::vector<dil::Item*>& kids(const dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it ? it->child_list() : nullptr;
    return k ? *k : none;
}

dil::Item* kid(const dil::Item* it, size_t i)
{
    const auto& k = kids(it);
    return i < k.size() ? k[i] : nullptr;
}

dil::Item* last_kid(const dil::Item* it)
{
    const auto& k = kids(it);
    return k.empty() ? nullptr : k.back();
}

int main()
{
    // The device's own face, so the text measures here as it does there. The
    // preview pulled it into build\preview.
    if (dil::font::Face* f = dil::font::load_file("build/preview/Roboto-Regular.ttf"))
    {
        dil::font::set_default(f, 16.0f * kScale);
        dil::font::register_face("sans-serif", dil::font::WeightNormal, false, f);
        printf("using the device's Roboto\n");
    }
    else
    {
        printf("no device face; measuring with whatever the host has\n");
    }

    ui::GalleryProbe s;
    frames(s, 6);

    // What the page is made of: the column inside the ScrollView, the panel,
    // and the rows inside it. Each box should cover everything drawn in it.
    const dil::Item* column = kid(&s.page().root(), 0);
    const dil::Item* panel  = kid(column, 0);
    const dil::Item* inner  = kid(panel, 0);
    const dil::Item* rows[] = { column, panel, inner };
    const char* names[] = { "column", "panel", "inner" };
    for (int i = 0; i < 3; ++i)
        printf("%-7s y %.0f h %.0f, bottom %.0f, deepest %.0f%s\n", names[i],
               rows[i]->frame.y, rows[i]->frame.h, rows[i]->frame.y + rows[i]->frame.h,
               deepest(rows[i]),
               deepest(rows[i]) > rows[i]->frame.y + rows[i]->frame.h + 0.5f ? "   <-- OVER" : "");
    if (const dil::Item* flow = last_kid(inner))
        printf("last row y %.0f h %.0f, deepest %.0f%s\n", flow->frame.y, flow->frame.h,
               deepest(flow),
               deepest(flow) > flow->frame.y + flow->frame.h + 0.5f ? "   <-- OVER" : "");

    const float before = deepest(&s.page().root());
    printf("region bottom %.0f, content reaches %.0f\n", kRegion.y + kRegion.h, before);

    for (int i = 0; i < 24; ++i)
        drag_up(s, kRegion.y + kRegion.h - 200.0f, kRegion.y + 200.0f);
    frames(s, 60);

    const float after = deepest(&s.page().root());
    printf("after scrolling to the end, content reaches %.0f\n", after);
    printf("the last row is %s\n",
           after <= kRegion.y + kRegion.h + 0.5f ? "fully on the screen" : "CUT OFF");
    return 0;
}
