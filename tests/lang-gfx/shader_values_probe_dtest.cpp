// What a ShaderEffect computes on OpenGL and on Direct3D 11
// (shader-values-probe.dil has the cases and why). The program holds both
// backends; shader-values-dtest.ps1 runs it once with each.
//
//   .\tests\lang-gfx\shader-values-dtest.ps1
#include "shader-values-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstdio>

using dil::test::Screen;

namespace {

struct Case
{
    const char* what;
    unsigned    n;   // the number its shader works out
};

const Case kCases[] = {
    { "a break in the first pass of a do-while leaves it", 1u },
    { "...written without braces, with an else", 1u },
    { "a break in the second pass", 2u },
    { "continue goes to the condition", 132u },
    { "a break of a loop inside is that loop's", 33u },
    { "a do-while in a do-while", 66u },
    { "the condition is not asked after a break", 16u },
    { "the condition is asked once per pass", 68u },
    { "a return in the first pass, in a function", 11u },
    { "a return from a loop inside the do-while", 21u },
    { "uint constants wrap below zero", 1524507949u },
    { "...through a const", 1524507949u },
    { "int constants wrap past INT_MAX", 4000000000u },
    { "an int product wraps", 1410065408u },
    { "int constants wrap below INT_MIN", 2147483647u },
    { "a uint product keeps its low bits", 2086012776u },
    { "minus a large uint", 1294967296u },
    { "a shift past the top", 7u },
    { "vectors of constants", 4000000011u },
    { "...in a partly used constructor argument", 1705032704u },
    { "const variables", 1705032704u },
    { "small constants are left as they are", 21u },
    { "roundEven of constants", 1602u },
    { "roundEven of what a uniform gives", 1602u },
    // v: 0.75 * step(1, 0.5) = 0; w: (0.75, 0, 0) -- 0.5 and 0.25 are below the edge 0.6.
    { "a product of step()s made in a loop", 1u + 3u * 16u },
    { "an unsigned remainder past 2^31, known within a range", 8342u },
    { "...and the quotient", 38433u },
    { "%= and /= of unsigneds", 1191u },
    { "a quotient of a choice between numbers past 2^31, and of vectors", 961372u },
};

} // namespace

DIL_TEST(ShaderValues, every_backend_computes_what_glsl_says)
{
    dil::test::ScreenOptions o;
    o.width  = 480.0f;
    o.height = 16.0f;
    o.scale  = 1.0f;
    Screen<ui::ShaderValues> s(o);
    s.settle();
    s.frames(2);
    const dil::test::Bitmap b = s.grab();
    DIL_EXPECT(b.ok());
    if (!b.ok())
        return;
    int k = 0;
    for (const Case& c : kCases)
    {
        const size_t at = ((size_t)8 * (size_t)b.w + (size_t)(k * 16 + 8)) * 4;
        const unsigned got = (unsigned)b.rgba[at] | ((unsigned)b.rgba[at + 1] << 8) | ((unsigned)b.rgba[at + 2] << 16);
        if (got != (c.n & 0xFFFFFFu))
            std::printf("case %d (%s): 0x%06x, expected 0x%06x\n", k, c.what, got, c.n & 0xFFFFFFu);
        DIL_EXPECT(got == (c.n & 0xFFFFFFu));
        ++k;
    }
}
