#include "probe2.dil.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"
#include <stdio.h>

using dil::test::Screen;

DIL_TEST(Probe2, dump)
{
    dil::test::ScreenOptions o;
    o.width = 640.0f; o.height = 480.0f; o.scale = 1.0f; o.dt = 1.0f / 60.0f;
    Screen<ui::Probe2> s(o);
    EXPECT2(s.settle(), "settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "grabs");
    const char* out = getenv("PROBE_OUT");
    FILE* f = fopen(out ? out : "probe.rgba", "wb");
    int wh[2] = { bm.w, bm.h };
    fwrite(wh, sizeof wh, 1, f);
    fwrite(bm.rgba.data(), 1, bm.rgba.size(), f);
    fclose(f);
}
