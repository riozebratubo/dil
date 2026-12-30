// Pages of the sample apps, each drawn once and written as a PNG: see this
// suite's CMakeLists.txt. The pictures are what is compared, by compare.py;
// what this checks itself is only that every page drew.

#include "dil/runtime/dil_encode.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "effects.dil.h"
#include "gallery.dil.h"
#include "gfx.dil.h"

#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

template <class S>
void shoot(const char* name, float scale, int frames = 20)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    o.scale  = scale;
    Screen<S> s(o);
    s.frames(frames);
    const dil::test::Bitmap b = s.grab();
    VERIFY(b.ok());
    if (!b.ok())
        return;
    const std::string path = std::string(SOFT_SHOT_DIR) + "/" + name + ".png";
    VERIFY(dil::write_image_file(path, b.rgba.data(), b.w, b.h));
    printf("%s: %d x %d\n", name, b.w, b.h);
}

} // namespace

DIL_TEST(SoftShots, buttons)     { shoot<ui::GalleryButtons>("buttons", 1.5f); }
DIL_TEST(SoftShots, checks)      { shoot<ui::GalleryChecks>("checks", 1.5f); }
DIL_TEST(SoftShots, text)        { shoot<ui::GalleryText>("text", 1.5f); }
DIL_TEST(SoftShots, sliders)     { shoot<ui::GallerySliders>("sliders", 1.5f); }
DIL_TEST(SoftShots, color)       { shoot<ui::GalleryColor>("color", 1.5f); }
DIL_TEST(SoftShots, indicators)  { shoot<ui::GalleryIndicators>("indicators", 1.5f); }
DIL_TEST(SoftShots, containers)  { shoot<ui::GalleryContainers>("containers", 1.5f); }
DIL_TEST(SoftShots, navigation)  { shoot<ui::GalleryNavigation>("navigation", 1.5f); }
DIL_TEST(SoftShots, delegates)   { shoot<ui::GalleryDelegates>("delegates", 1.5f); }
DIL_TEST(SoftShots, buttons_1x)  { shoot<ui::GalleryButtons>("buttons-1x", 1.0f); }
DIL_TEST(SoftShots, effects)     { shoot<ui::Effects>("effects", 1.5f); }
DIL_TEST(SoftShots, gfx)         { shoot<ui::Gfx>("gfx", 1.5f); }
