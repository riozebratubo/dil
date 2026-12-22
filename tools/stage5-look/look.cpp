// Grabs look.dil into OUT_DIR/*.png (run with -update-goldens).
#include "look.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;

DIL_TEST(Look, screens)
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 760.0f;
    o.scale  = 2.0f;
    Screen<ui::Look> s(o);
    s.settle();
    s.advance(600);
    VERIFY(s.grab().matches(std::string(OUT_DIR) + "/all.png"));

    s->set_popped(false);
    s.settle();

    // The last Dial, dragged round: to the right of its middle, then below it
    // into the gap, then across to the left (which it ignores).
    const dil::Rect d  = s.find("#d3").rect();
    // rect() is in screen px; press() takes dp.
    const float     cx = (d.x + d.w * 0.5f) / o.scale, cy = (d.y + d.h * 0.5f) / o.scale, r = d.w * 0.4f / o.scale;
    auto at = [&](float deg, float& x, float& y) {
        x = cx + r * sinf(deg * 3.14159265f / 180.0f);
        y = cy - r * cosf(deg * 3.14159265f / 180.0f);
    };
    float x = 0, y = 0;
    at(0, x, y);
    s.press(1, x, y);
    for (float deg : { 30.0f, 60.0f, 90.0f, 130.0f, 165.0f })
    {
        at(deg, x, y);
        s.move(1, x, y);
    }
    s.advance(300);
    VERIFY(s.grab().matches(std::string(OUT_DIR) + "/dial_in_gap.png"));
    printf("dial in the gap: %.3f\n", s->dragged());
    at(-165, x, y);
    s.move(1, x, y);
    at(-130, x, y);
    s.move(1, x, y);
    s.advance(300);
    VERIFY(s.grab().matches(std::string(OUT_DIR) + "/dial_across.png"));
    printf("dial across: %.3f\n", s->dragged());
    s.release(1, x, y);
}
