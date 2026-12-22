// Path elements as the reference has them (path-1112-probe.dil): each expectation
// is what the reference path did in the comparison of 2026-11-12; the comment
// beside a check is what DIL said before.
//
//   .\tests\runtime-visuals\path-1112-dtest.ps1
#include "path-1112-probe.dil.h"

#include "dil/runtime/dil_shape.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

dil::Shape* shape_in(dil::Item* it)
{
    if (!it)
        return nullptr;
    if (auto* s = dynamic_cast<dil::Shape*>(it))
        return s;
    if (const auto* kids = it->child_list())
        for (dil::Item* k : *kids)
            if (auto* s = shape_in(k))
                return s;
    return nullptr;
}

bool at(dil::Vec2 p, float x, float y)
{
    return fabsf(p.x - x) < 0.05f && fabsf(p.y - y) < 0.05f;
}

// The last contour of a path that holds more than its starting point.
struct Last
{
    const dil::Vec2* p = nullptr;
    int              n = 0;
    bool             closed = false;
};

Last last_drawn(const dil::Path& path)
{
    Last l;
    for (int i = 0; i < path.contour_count(); ++i)
        if (path.contour_size(i) > 1)
        {
            l.p      = path.contour(i);
            l.n      = path.contour_size(i);
            l.closed = path.contour_closed(i);
        }
    return l;
}

} // namespace

DIL_TEST(Path1112, a_sweep_past_a_turn_ends_where_it_began)
{
    Screen<ui::Path1112Sweep> s(opts());
    s.frames(3);
    dil::Shape* sh = shape_in(&s.root());
    DIL_VERIFY(sh && sh->paths.size() == 2);

    // 400 degrees from 0: the line to (250, 250) leaves from angle 0.
    const dil::Path& a = sh->paths[0]->flattened(1.0f);
    DIL_VERIFY(a.contour_count() >= 1);
    const int n = a.contour_size(0);
    DIL_VERIFY(n > 3);
    DIL_EXPECT(at(a.contour(0)[n - 1], 250.0f, 250.0f));
    DIL_EXPECT(at(a.contour(0)[n - 2], 150.0f, 100.0f));   // (138.3, 132.1): 40 degrees on

    // -720 from 90: back at 90.
    const dil::Path& b = sh->paths[1]->flattened(1.0f);
    const int m = b.contour_size(0);
    DIL_VERIFY(m > 3);
    DIL_EXPECT(at(b.contour(0)[m - 2], 100.0f, 150.0f));
}

DIL_TEST(Path1112, a_rounded_rectangle_leaves_the_path_where_it_began)
{
    Screen<ui::Path1112Rect> s(opts());
    s.frames(3);
    dil::Shape* sh = shape_in(&s.root());
    DIL_VERIFY(sh && sh->paths.size() == 2);

    const Last round = last_drawn(sh->paths[0]->flattened(1.0f));
    DIL_VERIFY(round.n == 2);
    DIL_EXPECT(at(round.p[0], 30.0f, 20.0f));   // (20, 20)
    DIL_EXPECT(at(round.p[1], 200.0f, 200.0f));

    // A square top-left corner: the corner itself.
    const Last square = last_drawn(sh->paths[1]->flattened(1.0f));
    DIL_VERIFY(square.n == 2);
    DIL_EXPECT(at(square.p[0], 20.0f, 20.0f));
}

DIL_TEST(Path1112, an_element_after_a_closed_svg_string_starts_its_own_contour)
{
    Screen<ui::Path1112SvgClosed> s(opts());
    s.frames(3);
    dil::Shape* sh = shape_in(&s.root());
    DIL_VERIFY(sh && sh->paths.size() == 1);

    const dil::Path& p = sh->paths[0]->flattened(1.0f);
    int tri = -1;
    for (int i = 0; i < p.contour_count(); ++i)
        if (p.contour_closed(i))
            tri = i;
    DIL_VERIFY(tri >= 0);
    DIL_EXPECT_COMPARE(p.contour_size(tri), 3);   // 4: the line's end was in it

    const Last line = last_drawn(p);
    DIL_VERIFY(line.n == 2);
    DIL_EXPECT(!line.closed);
    DIL_EXPECT(at(line.p[0], 10.0f, 10.0f));
    DIL_EXPECT(at(line.p[1], 200.0f, 200.0f));
}
