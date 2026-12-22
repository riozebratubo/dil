// DIL Test's proof. See CMakeLists.txt for how this is built and
// how to regenerate the goldens in golden/.
//
// controls_gallery has two controls that never go idle (a running
// BusyIndicator, an indeterminate ProgressBar), so settle() -- which loops
// until nothing wants a frame -- would spin to its cap and fail every run.
// A fixed frame count is used there instead: both animations are driven off
// this Screen's own virtual clock (dt is exact, not wall time), so the same
// count always lands them at the same phase, and the golden stays exact
// between one run and the next.

#include "blank.dil.h"
#include "controls_gallery.dil.h"
#include "stat_card.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <filesystem>
#include <system_error>

using dil::test::Screen;

DIL_TEST(Pictures, controls_gallery_light)
{
    ui::Theme::set_dark(false);
    Screen<ui::ControlsGallery> s;
    s.frames(5);
    // The goldens come from Windows; Mesa's llvmpipe differs on a few glyph-edge pixels (8 of 2.2M, by up to 9/255).
    VERIFY(s.grab().matches("golden/controls_gallery_light.png", dil::test::MatchOptions{ 0.02, 20 }));
}

DIL_TEST(Pictures, controls_gallery_dark)
{
    ui::Theme::set_dark(true);
    Screen<ui::ControlsGallery> s;
    s.frames(5);
    // Two rounded-corner pixels differ from the Windows golden on Mesa's llvmpipe (64 against 51 of 255).
    VERIFY(s.grab().matches("golden/controls_gallery_dark.png", dil::test::MatchOptions{ 0.02, 20 }));
    ui::Theme::set_dark(false);   // leave the global as every other test finds it
}

DIL_TEST(Pictures, blank)
{
    // Light, whatever ran before: the dark gallery's screen writes Theme.dark back after its own reset (its
    // theme toggle answers the change), so the global is not left as the test found it.
    ui::Theme::set_dark(false);
    Screen<ui::Blank> s;
    s.settle();
    VERIFY(s.grab().matches("golden/blank.png"));
}

DIL_TEST(Pictures, stat_card)
{
    ui::Theme::set_dark(false);
    Screen<ui::StatCard> s;
    s.settle();
    // Subpixel colour fringes on 42 glyph-edge pixels differ between the Windows golden and Mesa's llvmpipe.
    VERIFY(s.grab().matches("golden/stat_card.png", dil::test::MatchOptions{ 0.02, 60 }));
}

// ---- what every Screen sets up (2026-10-19) ----------------------------------

// A test program has no host to load a font: dil_add_test() embeds Roboto Flex
// and every Screen installs it, so text measures and draws.
DIL_TEST(Pictures, a_screen_has_a_default_font)
{
    Screen<ui::StatCard> s;
    s.settle();
    VERIFY(dil::font::default_face() != nullptr);
}

// Each Screen starts from an empty glyph atlas: the same screen grabs the same
// pixels whatever another screen drew in between.
DIL_TEST(Pictures, the_same_picture_whatever_ran_before)
{
    ui::Theme::set_dark(false);
    std::vector<uint8_t> first;
    {
        Screen<ui::StatCard> a;
        a.settle();
        first = a.grab().rgba;
    }
    {
        Screen<ui::ControlsGallery> g;   // a lot of other text into the atlas
        g.frames(5);
        VERIFY(g.grab().ok());
    }
    Screen<ui::StatCard> b;
    b.settle();
    const dil::test::Bitmap second = b.grab();
    VERIFY(!first.empty());
    VERIFY(second.rgba == first);
}

// A missing golden's .actual.png lands even when its directory does not exist.
DIL_TEST(Pictures, a_missing_golden_directory_is_made)
{
    if (dil::test::update_goldens())
        SKIP("-update-goldens writes goldens rather than checking");
    const std::string dir = "golden_missing_dir_probe";
    std::error_code   ec;
    std::filesystem::remove_all(dir, ec);
    Screen<ui::Blank> s;
    s.settle();
    VERIFY(!s.grab().matches(dir + "/nested/blank.png"));   // no golden: fails, as it should
    VERIFY(std::filesystem::exists(dir + "/nested/blank.actual.png"));
    std::filesystem::remove_all(dir, ec);
}
