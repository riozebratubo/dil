// A Button repeated by `for` gets the width of its text, as one outside a `for`
// does. See repbutton.dil.
//
//   .\tests\regress\repeat-button-1014\repbutton-dtest.ps1

// The copies are private members of the generated class; this probe reads
// them directly rather than adding test hooks for one check. Everything else
// is included first, so only the generated class sees the define.
#define _ALLOW_KEYWORD_MACROS
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"
#include "theme.dil.h"
#define private public
#include "icon_label.dil.h"
#include "button.dil.h"
#include "repbutton.dil.h"
#undef private
#include "theme.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

} // namespace

DIL_TEST(RepeatButton, fits_its_text_like_a_plain_one)
{
    Screen<ui::RepButton> s(opts());
    for (int f = 0; f < 6; ++f)
    {
        float w = -1;
        for (auto* r : s->rep0_)
            if (r->i_ == 3)
                w = r->item().frame.w;
        printf("frame %d: plain %.1f, repeated 'newpost' %.1f\n", f, s->single().root().frame.w, w);
        s.frames(1);
    }

    const float plain = s->single().root().frame.w;
    for (auto* r : s->rep0_)
        if (r->i_ == 3)
            COMPARE_NEAR(r->item().frame.w, plain, 0.5f);
}

DIL_TEST(RepeatButton, fits_its_text_when_the_list_comes_later)
{
    Screen<ui::RepButton> s(opts());
    s.frames(3);
    s->set_late({ "common", "users", "posts", "newpost" });
    s.frames(3);

    const float plain = s->single().root().frame.w;
    int seen = 0;
    for (auto* r : s->rep1_)
        if (r->i_ == 3)
        {
            ++seen;
            COMPARE_NEAR(r->item().frame.w, plain, 0.5f);
        }
    COMPARE(seen, 1);
}
