// Pictures of rtl-look.dil, left to right and right to left, for the eye: no
// goldens are kept, so each grab is written as <name>.actual.png beside the
// build (build\dtest-controls-1006\).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1006 -Dil rtl-look.dil -Cpp rtl_look_dtest.cpp
#include "rtl-look.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 560.0f;
    o.scale  = 2.0f;
    return o;
}

void shoot(const char* lang, const char* path)
{
    dil::i18n::set_language(lang);
    {
        Screen<ui::RtlLook> s(opts());
        EXPECT2(s.settle(), "the screen settles");
        const dil::test::Bitmap b = s.grab();
        EXPECT2(b.ok(), "the frame was grabbed");
        (void)b.matches(path);   // no golden: writes <path stem>.actual.png
    }
    dil::i18n::set_language("en");
}

} // namespace

DIL_TEST(RtlLook, pictures)
{
    shoot("en", "build/dtest-controls-1006/look-ltr.png");
    shoot("ar", "build/dtest-controls-1006/look-rtl.png");
}
