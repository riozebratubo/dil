// Writes frames of the guide's SwipeCard, mid-gesture, as PPM files in
// FRAMES_OUT: a finger drags the card 200 dp to the right over 1.5 s and lets
// go, the card flies off and the next one comes up. Every frame is 1/60 s of
// virtual time, so frame N is the same picture on every run.

#include "dil/test/dil_test.h"
#include "dil/render/dil_font.h"
#include "dil/test/dil_test_screen.h"

#include "swipe_card.dil.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;

namespace {

void write_ppm(const dil::test::Bitmap& b, const std::string& path)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", b.w, b.h);
    for (int i = 0; i < b.w * b.h; ++i)
    {
        // Straight alpha over white, as the page behind it would be.
        const uint8_t* p = &b.rgba[(size_t)i * 4];
        const int      a = p[3];
        uint8_t        rgb[3];
        for (int k = 0; k < 3; ++k)
            rgb[k] = (uint8_t)((p[k] * a + 0xfb * (255 - a)) / 255);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

} // namespace

struct Frames : dil::test::Fixture
{
    static void initSuite()
    {
        if (dil::font::Face* f = dil::font::load_file(FONT_PATH))
            dil::font::set_default(f, 14.0f * 2.625f);
        dil::DrawList none;
        dil::test::grab_draw_list(none, 1, 1);
    }
};

DIL_TEST_F(Frames, swipe_away)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 340;
    Screen<ui::SwipeCard> s(o);
    VERIFY(s.settle());

    auto shot = [&](const char* name)
    {
        dil::test::Bitmap b = s.grab();
        VERIFY(b.ok());
        write_ppm(b, std::string(FRAMES_OUT) + "/" + name + ".ppm");
    };

    shot("0_rest");

    // 200 dp over 90 frames, one move a frame.
    const float x0 = 200, y = 150;
    s.press(1, x0, y);
    for (int i = 1; i <= 90; ++i)
    {
        s.move(1, x0 + 200.0f * i / 90.0f, y);
        if (i == 30)
            shot("1_drag");
        if (i == 75)
            shot("2_drag");
    }
    s.release(1, x0 + 200.0f + 200.0f / 90.0f, y);   // lifted while still moving
    shot("3_letgo");
    s.frames(10);
    shot("4_next");
    VERIFY(s.settle());
    shot("5_settled");
    COMPARE(s->dismissed(), 1);
}
