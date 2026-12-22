// Drives tests\text-strings\watch-screen.dil: on<Property>Changed on a built-in
// element's properties, whatever changes them.
//
//   tests\text-strings\screen-test.ps1 -Name watch-screen
#include <stdio.h>

#include <string>

#include "watch-screen.dil.h"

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

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

double g_now = 0.0;
float  g_w   = 300.0f;

void frame(ui::WatchScreen& s)
{
    g_now += 0.016;
    dil::set_frame_time(0.016f, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, g_w, 200.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::WatchScreen s;
    frame(s);
    frame(s);
    // What the first frame settles is the value a watch starts from, not a
    // change, as a component property's handler does not run for its own
    // initial value.
    same(s.colorChanges(), 0, "no colour change at start");
    same(s.widthChanges(), 0, "no width change at start");
    same(s.textChanges(), 0, "no text change at start");

    // A binding changes the colour.
    s.set_warm(true);
    frame(s);
    same(s.colorChanges(), 1, "onColorChanged after the binding changed it");
    frame(s);
    same(s.colorChanges(), 1, "and only once");
    s.set_warm(true);
    frame(s);
    same(s.colorChanges(), 1, "the same value again is no change");

    // Layout-decided geometry, from a binding.
    s.set_boxWidth(150);
    frame(s);
    same(s.widthChanges(), 1, "onWidthChanged after the width binding changed");
    check(s.lastWidth() == 150.0f, "the handler read the new width (" + std::to_string(s.lastWidth()) + ")");
    same(s.textChanges(), 1, "the Text's text follows boxWidth");
    check(s.lastText() == "w=150", "the handler read the new text (" + s.lastText() + ")");

    // The root's own width, from the host.
    const int before = s.rootWidthChanges();
    g_w = 320.0f;
    frame(s);
    same(s.rootWidthChanges(), before + 1, "the root's onWidthChanged when the host resizes");

    // A handler writes an element property directly.
    dil::input::press(1, 10.0f, 150.0f, g_now);
    frame(s);
    dil::input::release(1, 10.0f, 150.0f, g_now);
    frame(s);
    frame(s);
    same(s.opacityChanges(), 1, "onOpacityChanged after a handler wrote opacity");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
