// The DIL framework review of 2026-11-10 (the minor items left after the
// whole-DIL read): each check failed before its fix. Built and run by
// tests\regress\dtest-run.ps1 (and by tests\regress\probes-material-bundle.ps1).
//
//   .\tests\regress\framework-1110\framework-1110-dtest.ps1
#include "framework-1110.dil.h"

#include "dil/runtime/dil_canvas.h"
#include "dil/runtime/dil_window.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <limits.h>
#include <math.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts(float w, float h)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// rgb()/hsl() took strtof's numbers as they came: "nan" and "inf" read, and
// (uint8_t)NaN is undefined. A browser does not read those as numbers at all,
// so the colour is not one and the style stays as it was.
DIL_TEST(R1110Canvas, a_colour_with_a_number_that_is_none_is_ignored)
{
    const dil::Color red = dil::Color::rgba(255, 0, 0, 255);
    for (const char* bad : { "rgb(nan, 0, 0)", "rgba(0, 0, 0, nan)", "rgb(inf, 0, 0)", "hsl(nan, 50%, 50%)",
                             "hsla(0, 50%, 50%, -inf)", "rgb(1e999, 0, 0)" })
    {
        dil::CanvasStyle st;
        st = red;
        st = std::string(bad);
        VERIFY2(st.color.u32() == red.u32(), std::string("kept the colour for ") + bad);
    }
    dil::CanvasStyle ok;
    ok = std::string("rgb(0, 128, 255)");
    VERIFY2(ok.color.u32() == dil::Color::rgba(0, 128, 255, 255).u32(), "a real colour still reads");
}

// window_set() cast its double to int as it came: a script's x = NaN or 1e300
// was undefined (MSVC gave INT_MIN). Saturated now, as Math's conversions are.
DIL_TEST(R1110Window, a_window_number_past_an_int_is_held_to_one)
{
    Screen<ui::R1110Tap> s(opts(200.0f, 100.0f));
    s.frames(1);
    dil::window_set(&s->root(), 'x', NAN);
    COMPARE(dil::main_window().x, 0);
    dil::window_set(&s->root(), 'y', 1e300);
    COMPARE(dil::main_window().y, INT_MAX);
    dil::window_set(&s->root(), 'y', -1e300);
    COMPARE(dil::main_window().y, INT_MIN);
}

// A held TapHandler asked for the next frame every frame, timeHeld read or
// not. Unread, it asks only for the frame its long press is due in.
DIL_TEST(R1110Tap, a_held_press_wants_only_the_long_press_frame)
{
    Screen<ui::R1110Tap> s(opts(200.0f, 100.0f));
    s.frames(2);
    s.press(1, 50.0f, 50.0f);
    s.frames(3);
    dil::take_frame_wants();
    s.frame();
    const dil::FrameWants w = dil::take_frame_wants();
    VERIFY2(!w.next, "nothing shows timeHeld: no frame after frame");
    VERIFY2(w.at < dil::kNever, "but the long press's own frame is asked for");
    s.advance(1000);
    COMPARE(s->longs(), 1);
    s.release(1, 50.0f, 50.0f);
}

DIL_TEST(R1110Held, a_shown_time_held_still_grows_every_frame)
{
    Screen<ui::R1110Held> s(opts(200.0f, 100.0f));
    s.frames(2);
    s.press(1, 50.0f, 50.0f);
    s.frames(3);
    dil::take_frame_wants();
    s.frame();
    VERIFY2(dil::take_frame_wants().next, "timeHeld is shown: every frame");
    const double before = s->held();
    s.advance(200);
    VERIFY2(s->held() > before, "and it grows");
    s.release(1, 50.0f, 50.0f);
}
