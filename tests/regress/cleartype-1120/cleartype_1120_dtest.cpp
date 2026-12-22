// 2026-11-20: font::set_raster(DWrite) against (DWriteClearType), drawn by
// Direct3D 11 offscreen: ClearType's text has colour fringes (each subpixel
// its own coverage), greyscale's has none.
//
//   $env:DIL_TEST_RENDERER='d3d11'
//   .\tests\regress\dtest-run.ps1 -D3D11 -Dir cleartype-1120 -Dil cleartype-1120.dil -Cpp cleartype_1120_dtest.cpp
#include "cleartype-1120.dil.h"

#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;

namespace {

using S = Screen<ui::ClearType1120>;

// DIL_PROBE_SCALE: the display's scale (an app at 125 % or 150 %).
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 200.0f;
    const char* sc = getenv("DIL_PROBE_SCALE");
    o.scale  = sc ? (float)atof(sc) : 1.0f;
    return o;
}

struct Stats
{
    int      ink = 0;       // not white
    int      coloured = 0;  // channels apart by more than 24: a fringe
    uint64_t sum = 0;       // of every channel, to tell two pictures apart
};

Stats stats(const dil::test::Bitmap& b)
{
    Stats s;
    for (size_t i = 0; i + 3 < b.rgba.size(); i += 4)
    {
        const int r = b.rgba[i], g = b.rgba[i + 1], bl = b.rgba[i + 2];
        if (r < 250 || g < 250 || bl < 250)
            ++s.ink;
        const int hi = r > g ? (r > bl ? r : bl) : (g > bl ? g : bl);
        const int lo = r < g ? (r < bl ? r : bl) : (g < bl ? g : bl);
        if (hi - lo > 24)
            ++s.coloured;
        s.sum += (uint64_t)r * 3 + (uint64_t)g * 5 + (uint64_t)bl * 7 + (i % 977);
    }
    return s;
}

// The harness registers no fonts; an app's default, Segoe UI, from the system.
// Regular and bold only: the medium line is the synthetic one (bold level 1).
bool load_fonts()
{
    static dil::font::Face* reg = nullptr;
    if (reg)
        return true;
    reg = dil::font::load_file("C:/Windows/Fonts/segoeui.ttf");
    dil::font::Face* bold = dil::font::load_file("C:/Windows/Fonts/segoeuib.ttf");
    if (!reg)
        return false;
    dil::font::set_default(reg, 14.0f);
    dil::font::set_default_family("sans-serif");
    dil::font::register_face("sans-serif", dil::font::WeightNormal, false, reg);
    if (bold)
        dil::font::register_face("sans-serif", dil::font::WeightBold, false, bold);
    return true;
}

const char* name(dil::font::Raster r)
{
    return r == dil::font::Raster::Stb ? "Stb" : r == dil::font::Raster::DWrite ? "DWrite" : "DWriteClearType";
}

Stats draw_with(S& s, dil::font::Raster mode, dil::test::Bitmap& out)
{
    dil::font::set_raster(mode);
    dil::repaint_all();
    s.frames(3);
    out = s.grab();
    const Stats st = stats(out);
    printf("asked %-16s in force %-16s gpu %d: %dx%d ink %d coloured %d sum %llu\n", name(mode),
           name(dil::font::raster()), (int)dil::gpu::selected(), out.w, out.h, st.ink, st.coloured,
           (unsigned long long)st.sum);
    return st;
}

} // namespace

DIL_TEST(ClearType1120, cleartype_differs_from_greyscale_directwrite)
{
    S s(opts());
    VERIFY(load_fonts());
    dil::relayout_all();
    EXPECT2(s.settle(), "the screen settles");

    dil::test::Bitmap stb, grey, lcd;
    const Stats a = draw_with(s, dil::font::Raster::Stb, stb);
    const Stats b = draw_with(s, dil::font::Raster::DWrite, grey);
    const Stats c = draw_with(s, dil::font::Raster::DWriteClearType, lcd);
    dil::font::set_raster(dil::font::Raster::Stb);

    VERIFY(stb.ok() && grey.ok() && lcd.ok());
    VERIFY(a.ink > 100 && b.ink > 100 && c.ink > 100);
    EXPECT2(a.sum != b.sum, "DirectWrite's greyscale glyphs differ from stb's");
    EXPECT2(b.coloured == 0, "greyscale DirectWrite has no colour fringes");
    EXPECT2(c.sum != b.sum, "ClearType differs from greyscale DirectWrite");
    EXPECT2(c.coloured > 50, "ClearType's text has colour fringes");
}
