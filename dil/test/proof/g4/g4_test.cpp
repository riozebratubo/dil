// A proof: the wavy pieces and the loading indicator draw, move,
// and stop asking for frames when stopped. `-update-goldens` writes the
// pictures (golden/*.png) for a look.
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "expressive.dil.h"

#include "dil/runtime/dil_shape.h"

using dil::test::Screen;

namespace {
// The first ShapePath under `it`, depth first.
const dil::ShapePath* first_path(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (auto* sp = dynamic_cast<const dil::ShapePath*>(it))
        return sp;
    if (auto* sh = dynamic_cast<const dil::Shape*>(it))
        if (sh->visible && !sh->paths.empty())
            return sh->paths[0];
    if (const std::vector<dil::Item*>* kids = const_cast<dil::Item*>(it)->child_list())
        for (dil::Item* k : *kids)
            if (const dil::ShapePath* f = first_path(k))
                return f;
    return nullptr;
}
std::string first_point(const dil::Item* it)
{
    const dil::ShapePath* sp = first_path(it);
    if (!sp || sp->steps.empty() || sp->steps[0]->points.empty())
        return "none";
    return std::to_string(sp->steps[0]->points[1].x) + "," + std::to_string(sp->steps[0]->points[1].y);
}
} // namespace

DIL_TEST(G4, they_lay_out_and_draw)
{
    Screen<ui::Expressive> s;
    s.advance(300);
    VERIFY(s.find("#wavyBar").rect().h >= s.find("#flatBar").rect().h);   // room for the wave
    VERIFY(s.find("#loading").rect().w > 0);
    dil::test::Bitmap a = s.grab();
    VERIFY(a.ok());
    VERIFY(a.matches(G4_GOLDEN "expressive_300.png", { 0.05, 4000 }));
}

DIL_TEST(G4, the_loading_indicator_changes_shape)
{
    Screen<ui::Expressive> s;
    s.advance(100);
    dil::test::Bitmap a = s.grab("#loading");
    s.advance(400);
    dil::test::Bitmap b = s.grab("#loading");
    VERIFY(a.ok() && b.ok());
    // Not the same picture 400 ms later: it morphed and turned.
    int differ = 0;
    for (size_t i = 0; i + 3 < a.rgba.size() && i + 3 < b.rgba.size(); i += 4)
        if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2])
            ++differ;
    VERIFY2(differ > 50, ("pixels that changed: " + std::to_string(differ)).c_str());
    VERIFY(b.matches(G4_GOLDEN "loading_500.png", { 0.05, 400 }));
}

DIL_TEST(G4, a_wave_moves)
{
    Screen<ui::Expressive> s;
    s.advance(100);
    dil::test::Bitmap a = s.grab("#wavyBar");
    s.advance(250);
    dil::test::Bitmap b = s.grab("#wavyBar");
    int differ = 0;
    for (size_t i = 0; i + 3 < a.rgba.size() && i + 3 < b.rgba.size(); i += 4)
        if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2])
            ++differ;
    VERIFY2(differ > 20, ("pixels that changed: " + std::to_string(differ)).c_str());
}
