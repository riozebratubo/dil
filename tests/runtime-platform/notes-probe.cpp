// Probe: kept as the one that chased two things in the Notes sample.
//  1. whether dil::content_revision() moves on every frame of a settled screen
//     (it does not; the preview's own panel was moving it), and
//  2. whether a ListView row keeps the height it was first measured at after
//     its text arrives (the rows' second line was clipped on screen).
//
//   tests\runtime-platform\sample-test.ps1 -Sample notes -Probe
#include "notes.dil.h"
#include "theme.dil.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_view.h"

#include <stdio.h>

namespace {

dil::ListView* find_list(dil::Item& it)
{
    if (dil::ListView* v = dynamic_cast<dil::ListView*>(&it))
        return v;
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (dil::Item* k : *kids)
            if (dil::ListView* v = find_list(*k))
                return v;
    return nullptr;
}

// The tallest a Text inside `it` wants to be, against the height it got: a
// row too short for its text squeezes the text.
float squeezed(dil::Item& it)
{
    float worst = 0.0f;
    if (dynamic_cast<dil::Text*>(&it))
    {
        const float want = it.measured().h;
        worst = want - it.frame.h;
    }
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (dil::Item* k : *kids)
        {
            const float w = squeezed(*k);
            worst = w > worst ? w : worst;
        }
    return worst;
}

// The lowest bottom edge of any Text inside `it`.
float text_bottom(const dil::Item& it)
{
    float b = 0.0f;
    if (dynamic_cast<const dil::Text*>(&it))
        b = it.frame.y + it.frame.h;
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (const dil::Item* k : *kids)
        {
            const float kb = text_bottom(*k);
            b = kb > b ? kb : b;
        }
    return b;
}

} // namespace

int main()
{
    // The device's own face, as the preview pulled it: without one every Text
    // measures empty and no row could ever be too short for its text.
    if (dil::font::Face* f = dil::font::load_file("build/preview/Roboto-Regular.ttf"))
    {
        dil::font::set_default(f, 16.0f);
        dil::font::register_face("sans-serif", dil::font::WeightNormal, false, f);
    }
    ui::Notes s;
    double now = 0.0;
    const dil::Rect region{ 0.0f, 0.0f, 400.0f, 800.0f };
    for (int i = 0; i < 12; ++i)
    {
        now += 0.016;
        dil::set_frame_time(0.016f, now);
        dil::set_display(region);
        dil::Frame f = dil::begin_region(region, 1.0f);
        s.build(f.ctx);
        dil::end(f);
        printf("frame %2d  content_revision %u", i, dil::content_revision());
        if (dil::ListView* v = find_list(s.root()))
            for (int r = 0; r < 2; ++r)
                if (dil::Item* row = v->item_at_index(r))
                    printf("  | row %d: y %.1f h %.1f, text to %.1f, squeezed %.1f", r,
                           row->frame.y, row->frame.h, text_bottom(*row), squeezed(*row));
        printf("\n");
    }
    return 0;
}
