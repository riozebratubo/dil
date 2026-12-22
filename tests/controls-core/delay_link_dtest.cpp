// delay-link-test.dil driven through dil::test::Screen<T>: a DelayButton
// and a DelayToolButton given a `progressBar` draw no progress of their own
// and fill that bar instead (scaled to its range); one without draws its own;
// a DelayToolButton is sized as a ToolButton beside it; and a bar filling
// the Item that fills a ToolBar covers the whole row, over the buttons.
//
//   .\tests\controls-core\delay-link-dtest.ps1
#include "delay-link-test.dil.h"
#include "theme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void near(float got, float want, float slack, const std::string& what)
{
    char b[96];
    snprintf(b, sizeof b, " (got %.3f, want %.3f +/- %.3f)", got, want, slack);
    check(got >= want - slack && got <= want + slack, what + b);
}

float mid_x(const dil::Rect& r) { return r.x + r.w * 0.5f; }
float mid_y(const dil::Rect& r) { return r.y + r.h * 0.5f; }

} // namespace

DIL_TEST(DelayLink, PlainDrawsItsOwn)
{
    Screen<ui::DelayLinkTest> s(opts());
    s.frames(2);

    const dil::Rect r = s->plain().root().frame;
    s.press(1, mid_x(r), mid_y(r));
    s.frames(6);
    const float p = s->plain().progress();
    check(p > 0.2f && p < 0.8f, "a held DelayButton is partway after ~100 of 200 ms");
    near(s->plain().dil_shownProgress(), p, 0.001f, "without a progressBar it draws the progress itself");
    check(!s->plain().dil_external(), "and it names no bar");
    near(s->linkedBar().value(), 10.0f, 0.001f, "another button's bar is left alone");
    s.release(1, mid_x(r), mid_y(r));
    s.frames(20);
    near(s->plain().progress(), 0.0f, 0.001f, "let go early, it springs back");
    check(s->plainActs() == 0, "without activating");
}

DIL_TEST(DelayLink, LinkedFillsTheBar)
{
    Screen<ui::DelayLinkTest> s(opts());
    s.frames(2);
    check(s->linked().dil_external(), "a DelayButton given a progressBar knows it");

    const dil::Rect r = s->linked().root().frame;
    s.press(1, mid_x(r), mid_y(r));
    s.frames(6);
    const float p = s->linked().progress();
    check(p > 0.2f && p < 0.8f, "the linked button's hold runs as usual");
    near(s->linked().dil_shownProgress(), 0.0f, 0.001f, "but it draws none of it itself");
    near(s->linkedBar().value(), 10.0f + 10.0f * p, 0.01f, "the bar shows it, scaled to 10..20");

    s.frames(20);
    check(s->linkedActs() == 1, "held to the end, it activates");
    near(s->linkedBar().value(), 20.0f, 0.001f, "with the bar full");
    s.release(1, mid_x(r), mid_y(r));
    s.frames(2);
    check(s->linked().checked(), "the release after a full hold checks it, as the does");
    near(s->linkedBar().value(), 20.0f, 0.001f, "and the bar stays full while checked");

    s.tap(mid_x(r), mid_y(r));
    s.frames(20);
    check(!s->linked().checked(), "a click unchecks it");
    near(s->linkedBar().value(), 10.0f, 0.001f, "and the bar drains back with it");
}

DIL_TEST(DelayLink, ToolButtonOverToolBar)
{
    Screen<ui::DelayLinkTest> s(opts());
    s.frames(2);

    const dil::Rect t   = s->tool().root().frame;
    const dil::Rect ref = s->toolRef().root().frame;
    near(t.h, ref.h, 0.5f, "a DelayToolButton is as tall as the ToolButton beside it");
    near(t.w, ref.w, 0.5f, "and as wide, holding one glyph");
    check(s->tool().flat(), "it is flat, as a ToolButton is");

    const dil::Rect bar = s->toolBar().root().frame;
    check(bar.x <= t.x && bar.x + bar.w >= t.x + t.w && bar.y <= t.y && bar.y + bar.h >= t.y + t.h,
          "the overlay bar covers the tool button");
    check(bar.x <= ref.x && bar.w > s->bar().root().frame.w * 0.9f,
          "and runs across the whole tool bar");

    s.press(1, mid_x(t), mid_y(t));
    s.frames(6);
    const float p = s->tool().progress();
    check(p > 0.2f && p < 0.8f, "a held DelayToolButton is partway");
    near(s->tool().dil_shownProgress(), 0.0f, 0.001f, "and draws nothing on itself");
    near(s->toolFill().frame.w, bar.w * p, 1.0f, "the overlay grows as far across the bar");
    s.frames(20);
    check(s->toolActs() == 1, "held to the end, it activates");
    s.release(1, mid_x(t), mid_y(t));
    s.frames(20);
    check(!s->tool().checked(), "unchecked by its handler, it does not stay checked");
    near(s->toolFill().frame.w, 0.0f, 0.5f, "and the overlay drains away");
}
