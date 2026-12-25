// Skeleton.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil skeleton-probe.dil -Cpp skeleton_dtest.cpp [-Style x]
#include "skeleton-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"

#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::SkeletonProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}
std::string shot_path(const char* what)
{
    const char* st = getenv("MOB_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
}
} // namespace

DIL_TEST(MobSkeleton, text_shape_sizes_itself_from_lines)
{
    S s(opts());
    s.frames(2);
    // 3 lines of 12 with 8 between.
    COMPARE((float)s->paraHeight(), 52.0f);
    COMPARE((float)s->avatarRadius(), 24.0f);
}

DIL_TEST(MobSkeleton, phase_runs_and_is_shared)
{
    S s(opts());
    s.frames(2);
    // The shimmer's: the band is drawn from it. (The pulse fades its bones by
    // an animation of their opacity alone, on fast frames, and moves no phase.)
    s.advance(400);
    const float a = (float)s->shimPhase();
    s.advance(300);
    const float b = (float)s->shimPhase();
    VERIFY(a != b);
    VERIFY(a >= 0.0f && a < 1.0f && b >= 0.0f && b < 1.0f);
    COMPARE((float)s->cardPhase(), 0.0f);
    // Held still: no phase.
    COMPARE((float)s->stillPhase(), 0.0f);
}

DIL_TEST(MobSkeleton, picture)
{
    S s(opts());
    s.frames(2);
    s.advance(500);
    dil::test::Bitmap shot = s.grab();
    VERIFY(shot.ok());
    (void)shot.matches(shot_path("skeleton"));
}
