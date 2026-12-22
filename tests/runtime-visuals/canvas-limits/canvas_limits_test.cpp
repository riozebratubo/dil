// Canvas image data sized by a script's numbers (review 2026-11-03e). A size
// past what can be held -- a computed one gone wrong, or NaN -- was made an
// int of (undefined past INT_MAX) and then w * h * 4 ints were asked for: an
// abort, with exceptions off. Context2D throws there; DIL gives empty image
// data. Sizes that fit are made as before.

#include "canvas_limits.dil.h"

#include "dil/runtime/dil_canvas.h"
#include "dil/test/dil_test.h"

#include <math.h>

DIL_TEST(CanvasLimits, image_data_too_large_is_empty)
{
    dil::CanvasContext ctx;

    const dil::CanvasImageData ok = ctx.createImageData(4, 3);
    COMPARE(ok.width, 4);
    COMPARE(ok.height, 3);
    COMPARE(ok.data.size(), (size_t)(4 * 3 * 4));
    const dil::CanvasImageData flipped = ctx.createImageData(-4, 3);   // a negative side is its size
    COMPARE(flipped.width, 4);

    const float huge[][2] = { { 1e10f, 1e10f }, { 100000.0f, 100000.0f }, { 16384.0f, 16384.0f },
                              { NAN, 4.0f }, { 4.0f, INFINITY } };
    for (const auto& s : huge)
    {
        const dil::CanvasImageData d = ctx.createImageData(s[0], s[1]);
        EXPECT2(d.width == 0 && d.height == 0 && d.data.empty(), "a size too large to hold is empty image data");
    }
    // A Context2D with no Canvas reads nothing, whatever it is asked for.
    const dil::CanvasImageData none = ctx.getImageData(0, 0, NAN, 1e12f);
    VERIFY(none.data.empty());
}
