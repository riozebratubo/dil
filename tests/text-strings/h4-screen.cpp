// Drives tests\text-strings\h4-screen.dil with fingers.
//
//   tests\text-strings\screen-test.ps1 -Name h4-screen
#include <math.h>
#include <stdio.h>

#include <string>

#include "h4-screen.dil.h"

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void near(double got, double want, const std::string& what, double tol = 0.5)
{
    check(fabs(got - want) <= tol, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H4Screen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

// One finger from (x0, y0) to (x1, y1) in `steps` moves, a frame each, held
// still a while so it leaves without a fling, then lifted.
void drag(ui::H4Screen& s, int id, float x0, float y0, float x1, float y1, int steps = 12)
{
    dil::input::press(id, x0, y0, g_now);
    frame(s);
    for (int k = 1; k <= steps; ++k)
    {
        const float t = (float)k / (float)steps;
        dil::input::move(id, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, g_now);
        frame(s);
    }
    for (int k = 0; k < 8; ++k)
    {
        dil::input::move(id, x1, y1, g_now);
        frame(s);
    }
    dil::input::release(id, x1, y1, g_now);
    for (int k = 0; k < 4; ++k)
        frame(s);
}

} // namespace

int main()
{
    ui::H4Screen s;
    for (int i = 0; i < 3; ++i)
        frame(s);

    // A DragHandler moves the item it is in, from where it was, by the drag
    // from where it started (past the threshold).
    near(s.tDx(), 10, "dragged starts at its binding's x");
    drag(s, 1, 30, 30, 130, 30);
    check(s.tDx() > 90 && s.tDx() < 112, "the default target followed the finger (x " + std::to_string(s.tDx()) + ")");
    const double moved = s.tDx();
    s.set_base(300);
    for (int i = 0; i < 3; ++i)
        frame(s);
    near(s.tDx(), moved, "the drag replaced x's binding: a new base does not move it");

    // target: null moves nothing and reports the drag.
    drag(s, 2, 120, 30, 200, 30);
    near(s.tFx(), 100, "target: null leaves the item where it is");
    check(s.tTrans() > 50, "...and reports the translation (" + std::to_string(s.tTrans()) + ")");

    // xAxis.maximum clamps; yAxis.enabled: false keeps y.
    drag(s, 3, 30, 120, 160, 170);
    near(s.tCx(), 50, "xAxis.maximum clamps the target");
    near(s.tCy(), 100, "yAxis.enabled: false leaves y");

    // drag.filterChildren: the inner area's press becomes the outer's drag.
    near(s.tBoxX(), 200, "box before the drag");
    drag(s, 4, 230, 150, 290, 150);
    check(s.tBoxX() > 240 && s.tBoxX() < 262, "the outer MouseArea took the drag over and moved box, smoothed (x " +
                                                  std::to_string(s.tBoxX()) + ")");
    check(s.canceled() == 1, "the inner area heard its press canceled (" + std::to_string(s.canceled()) + ")");
    check(s.clicks() == 0, "...and no click");
    // A tap on the inner one is still its click.
    dil::input::press(5, 240, 150, g_now);
    frame(s);
    dil::input::release(5, 240, 150, g_now);
    frame(s);
    frame(s);
    check(s.clicks() == 1, "a tap is still the inner area's click (" + std::to_string(s.clicks()) + ")");

    // A pinch spreading two fingers twice as far apart scales its target by 2,
    // about the fingers' centroid, which is its centre here: it does not move.
    dil::input::press(10, 130, 300, g_now);
    dil::input::press(11, 170, 300, g_now);
    frame(s);
    for (int k = 1; k <= 10; ++k)
    {
        const float d = 20.0f + 2.0f * (float)k;   // half the distance, 20 to 40
        dil::input::move(10, 150 - d, 300, g_now);
        dil::input::move(11, 150 + d, 300, g_now);
        frame(s);
    }
    near(s.tScale(), 2.0, "the pinch scaled its target by the spread", 0.05);
    near(s.tPicX(), 100, "about the centroid at its centre: x stays", 1.0);
    dil::input::release(10, 110, 300, g_now);
    dil::input::release(11, 190, 300, g_now);
    for (int k = 0; k < 3; ++k)
        frame(s);

    // Three fingers, each half as far again from their centroid: 1.5.
    const float cx = 310, cy = 310;
    const float dirs[3][2] = { { 0.0f, -1.0f }, { 0.866f, 0.5f }, { -0.866f, 0.5f } };
    for (int i = 0; i < 3; ++i)
        dil::input::press(20 + i, cx + 20 * dirs[i][0], cy + 20 * dirs[i][1], g_now);
    frame(s);
    check(s.tCount3() == 3, "three points followed (" + std::to_string(s.tCount3()) + ")");
    for (int k = 1; k <= 10; ++k)
    {
        const float r = 20.0f + (float)k;
        for (int i = 0; i < 3; ++i)
            dil::input::move(20 + i, cx + r * dirs[i][0], cy + r * dirs[i][1], g_now);
        frame(s);
    }
    near(s.tScale3(), 1.5, "three fingers spread: the mean distance from the centroid", 0.05);
    for (int i = 0; i < 3; ++i)
        dil::input::release(20 + i, cx + 30 * dirs[i][0], cy + 30 * dirs[i][1], g_now);
    frame(s);

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
