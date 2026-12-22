// Drives tests\text-strings\h3-screen.dil: reads that used to be
// refused, anchor lines chosen while running, and a Flickable's contentY bound.
//
//   tests\text-strings\screen-test.ps1 -Name h3-screen
#include <math.h>
#include <stdio.h>

#include <string>

#include "h3-screen.dil.h"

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

void near(double got, double want, const std::string& what, double tol = 0.5)
{
    check(fabs(got - want) <= tol, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H3Screen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

// A function of the screen, called between frames with the last frame's context.
template <class F>
void call(ui::H3Screen& s, F fn)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    fn(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::H3Screen s;
    for (int i = 0; i < 3; ++i)
        frame(s);

    same(s.tCount(), 3, "StackLayout.count");
    check(s.tFill(), "Layout.fillWidth written true reads true");
    check(!s.tFixed(), "Layout.fillWidth not written reads false");
    check(s.tNested(), "a nested layout whose child fills reads fillWidth true");
    same(s.tDir(), 1, "layoutDirection: Dil.RightToLeft reads 1");
    check(s.tRtl(), "layoutDirection == Dil.RightToLeft");
    check(s.tFlow(), "flow == Flow.TopToBottom");
    check(s.tMirror(), "LayoutMirroring.enabled written true reads true");
    check(!s.tPlain(), "LayoutMirroring.enabled not written reads false");

    // anchors.left: root.wide ? a.right : undefined
    near(s.tBx(), 25, "anchored to a.right: x is a's right edge");
    check(s.tAnchored(), "b.anchors.left != undefined while anchored");
    s.set_wide(false);
    for (int i = 0; i < 2; ++i)
        frame(s);
    near(s.tBx(), 70, "the binding chose undefined: its own x");
    check(!s.tAnchored(), "b.anchors.left == undefined now");
    s.set_wide(true);
    for (int i = 0; i < 2; ++i)
        frame(s);
    near(s.tBx(), 25, "and back to a.right");

    // A handler's anchors.left = a.right / = undefined.
    near(s.tCx(), 50, "c's own x before any anchor");
    check(!s.tCAnchored(), "c not anchored to begin with");
    call(s, [&](const dil::Ctx& c) { s.fn_anchorC(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    near(s.tCx(), 25, "c.anchors.left = a.right from a handler");
    check(s.tCAnchored(), "c anchored now");
    call(s, [&](const dil::Ctx& c) { s.fn_freeC(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    near(s.tCx(), 50, "c.anchors.left = undefined: its own x again");

    // contentY: root.target, as the reference binds it.
    near(s.tCy(), 40, "contentY starts where its binding says");
    dil::input::press(1, 50.0f, 190.0f, g_now);
    for (int k = 1; k <= 10; ++k)
    {
        frame(s);
        dil::input::move(1, 50.0f, 190.0f - 8.0f * (float)k, g_now);
    }
    for (int k = 0; k < 12; ++k)
    {
        dil::input::move(1, 50.0f, 110.0f, g_now);
        frame(s);
    }
    dil::input::release(1, 50.0f, 110.0f, g_now);
    for (int k = 0; k < 40; ++k)
        frame(s);
    check(s.tCy() > 90.0f, "a finger moved the content past where the binding put it (got " +
                               std::to_string(s.tCy()) + ")");
    s.set_target(300);
    for (int i = 0; i < 3; ++i)
        frame(s);
    near(s.tCy(), 300, "the binding moves it again when what it reads changes");
    call(s, [&](const dil::Ctx& c) { s.fn_scrollTo(c, 10.0f); });
    for (int i = 0; i < 3; ++i)
        frame(s);
    near(s.tCy(), 10, "a handler's contentY = 10");
    s.set_target(500);
    for (int i = 0; i < 3; ++i)
        frame(s);
    near(s.tCy(), 10, "...replaced the binding: a new target does not move it");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
