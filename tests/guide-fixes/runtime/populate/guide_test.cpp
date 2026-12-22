// The guide's own screen (samples/animationguide), headless: prints the colour
// at the middle of each of the six rows of step 5 for the first frames, so a
// row drawn opaque from the start (the bug) shows its final colour at frame 1
// while the others are still blending in from the page behind.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "animation_guide.dil.h"
#include "list_motion.dil.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

template <class S>
void print_rows(S& s, const char* tag, int frame, float top_dp)
{
    dil::test::Bitmap b = s.grab();
    const float k = (float)b.w / 400.0f;
    printf("%s f%02d:", tag, frame);
    for (int i = 0; i < 6; ++i)
    {
        const int x = (int)(60 * k), y = (int)((top_dp + i * 74 + 32) * k);
        if (y >= b.h)
        {
            printf("  ------");
            continue;
        }
        const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
        printf("  %02x%02x%02x", p[0], p[1], p[2]);
    }
    printf("\n");
}

} // namespace

namespace {

void write_ppm(const dil::test::Bitmap& b, const char* path)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", b.w, b.h);
    for (int i = 0; i < b.w * b.h; ++i)
    {
        const uint8_t* p = &b.rgba[(size_t)i * 4];
        const int      a = p[3];
        for (int k = 0; k < 3; ++k)
            fputc((p[k] * a + 0xfe * (255 - a)) / 255, f);
    }
    fclose(f);
}

} // namespace

DIL_TEST(GuidePopulate, shell_frame3_picture)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    Screen<ui::AnimationGuide> s(o);
    s->set_step(5);
    s.frames(3);
    write_ppm(s.grab(), SHOT_OUT_SHELL);
}

DIL_TEST(GuidePopulate, frame3_picture)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    Screen<ui::ListMotion> s(o);
    s.frames(3);
    dil::test::Bitmap b = s.grab();
    FILE* f = fopen(SHOT_OUT, "wb");
    VERIFY(f != nullptr);
    fprintf(f, "P6\n%d %d\n255\n", b.w, b.h);
    for (int i = 0; i < b.w * b.h; ++i)
    {
        const uint8_t* p = &b.rgba[(size_t)i * 4];
        const int      a = p[3];
        for (int k = 0; k < 3; ++k)
            fputc((p[k] * a + 0xfe * (255 - a)) / 255, f);
    }
    fclose(f);
}

DIL_TEST(GuidePopulate, list_motion_alone)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    Screen<ui::ListMotion> s(o);
    for (int f = 1; f <= 24; f += 1)
    {
        s.frames(1);
        if (f <= 6 || f % 6 == 0)
            print_rows(s, "alone", f, 76 + 8);
    }
}

DIL_TEST(GuidePopulate, shell_step5_from_start)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    Screen<ui::AnimationGuide> s(o);
    s->set_step(5);
    for (int f = 1; f <= 24; f += 1)
    {
        s.frames(1);
        if (f <= 6 || f % 6 == 0)
            print_rows(s, "shell", f, 56 + 76 + 8);
    }
}

DIL_TEST(GuidePopulate, shell_step5_later)
{
    dil::test::ScreenOptions o;
    o.width  = 400;
    o.height = 800;
    Screen<ui::AnimationGuide> s(o);
    s.frames(10);
    s->set_step(5);
    for (int f = 1; f <= 24; f += 1)
    {
        s.frames(1);
        if (f <= 6 || f % 6 == 0)
            print_rows(s, "later", f, 56 + 76 + 8);
    }
}
