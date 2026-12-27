// A desktop's dialog is as wide as what it holds, not as its window.
#include "dialog-width-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_popup.h"

#include <stdio.h>

using dil::test::Screen;

DIL_TEST_SUITE_HOOKS(DialogWidth, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}
template <class P> float opened_width()
{
    Screen<P> s(opts());
    s.frames(5);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.advance(600);
    dil::Item* top = dil::overlay::key_root();
    const float w = top ? top->frame.w : -1.0f;
    printf("dialog width: %.1f\n", w);
    return w;
}
} // namespace

DIL_TEST(DialogWidth, fixedContent)
{
    const float w = opened_width<ui::DialogWidthFixed>();
    VERIFY(w >= 460.0f && w < 600.0f);
}

DIL_TEST(DialogWidth, shortText)
{
    const float w = opened_width<ui::DialogWidthShort>();
    VERIFY(w > 0.0f && w < 400.0f);
}
