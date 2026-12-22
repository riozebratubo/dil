// The populate-opacity probe: samples the alpha at the centre of each of six
// rows a few frames into the populate. Every row of PopFade should have the
// same alpha (part way to 1); in PopStagger only row 0 may be visible early on.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "populate.dil.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

int alpha_at(const dil::test::Bitmap& b, int x, int y)
{
    if (x < 0 || y < 0 || x >= b.w || y >= b.h)
        return -1;
    return b.rgba[((size_t)y * b.w + x) * 4 + 3];
}

template <class S>
void rows(S& s, int out[6])
{
    dil::test::Bitmap b = s.grab();
    const float k = (float)b.w / 300.0f;   // px per dp
    for (int i = 0; i < 6; ++i)
        out[i] = alpha_at(b, (int)(150 * k), (int)((i * 74 + 32) * k));
}

} // namespace

DIL_TEST(PopulateProbe, fade_all_rows)
{
    dil::test::ScreenOptions o;
    o.width  = 300;
    o.height = 600;
    Screen<ui::PopFade> s(o);
    s.frames(6);   // ~100 ms of 400
    int a[6];
    rows(s, a);
    printf("fade: %d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    for (int i = 0; i < 6; ++i)
    {
        VERIFY(a[i] > 5);
        VERIFY(a[i] < 250);
    }
}

DIL_TEST(PopulateProbe, move_keeps_fading)
{
    dil::test::ScreenOptions o;
    o.width  = 300;
    o.height = 700;
    Screen<ui::PopMoved> s(o);
    s.frames(3);
    s->set_firstHeight(80);
    s.frames(10);   // the move (100 ms) is over; the fade (400 ms) is not
    dil::test::Bitmap b = s.grab();
    const float k = (float)b.w / 300.0f;
    int a[6];
    for (int i = 0; i < 6; ++i)
        a[i] = alpha_at(b, (int)(150 * k), (int)((i * 74 + 16 + 32) * k));
    printf("moved: %d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    for (int i = 0; i < 6; ++i)
        VERIFY(a[i] < 250);
    VERIFY(s.settle());
}

DIL_TEST(PopulateProbe, fade_indexed_durations)
{
    dil::test::ScreenOptions o;
    o.width  = 300;
    o.height = 600;
    Screen<ui::PopIndexed> s(o);
    s.frames(3);
    int a[6];
    rows(s, a);
    printf("indexed: %d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    for (int i = 0; i < 6; ++i)
        VERIFY(a[i] < 250);
}

DIL_TEST(PopulateProbe, fade_in_flickable)
{
    dil::test::ScreenOptions o;
    o.width  = 300;
    o.height = 600;
    Screen<ui::PopFlick> s(o);
    int a[6];
    for (int f = 0; f < 30; ++f)
    {
        s.frames(1);
        rows(s, a);
        printf("flick f%d: %d %d %d %d %d %d\n", f, a[0], a[1], a[2], a[3], a[4], a[5]);
    }
}

DIL_TEST(PopulateProbe, stagger_waits_invisible)
{
    dil::test::ScreenOptions o;
    o.width  = 300;
    o.height = 600;
    Screen<ui::PopStagger> s(o);
    s.frames(3);   // ~50 ms: row 0 fading, the rest still waiting
    int a[6];
    rows(s, a);
    printf("stagger: %d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    for (int i = 1; i < 6; ++i)
        VERIFY(a[i] < 5);
    VERIFY(s.settle());
    rows(s, a);
    printf("stagger settled: %d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    for (int i = 0; i < 6; ++i)
        VERIFY(a[i] > 250);
}
