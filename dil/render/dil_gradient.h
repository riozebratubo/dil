// DIL - linear, radial and conical gradients through a shader.
//
// What a ShapePath's fillGradient, the ported gradient items and a
// Canvas gradient style draw with. The stops are baked into a 256-texel ramp,
// one row of a small "gradient atlas" texture; whatever is drawn between
// begin_gradient() and end_gradient() is drawn with the gradient shader
// variant, its `uv` rewritten to the gradient's own space, so the colour is
// exact at every pixel however few triangles the shape has.
//
// Its own translation unit, and the only place the gradient shader lives:
// a screen that never draws one links none of it.
#pragma once

#include "dil/render/dil_draw.h"

namespace dil {

enum class GradientKind : uint8_t { Linear, Radial, Conical };

// What happens past the ends: ShapeGradient.PadSpread, ReflectSpread and
// RepeatSpread.
enum class GradientSpread : uint8_t { Pad, Reflect, Repeat };

// Everything in the coordinates being drawn in (the same as the points of
// what is drawn under it).
struct GradientSpec
{
    GradientKind   kind   = GradientKind::Linear;
    GradientSpread spread = GradientSpread::Pad;

    // Linear: from `p0` (0) to `p1` (1).
    Vec2 p0, p1;

    // Radial: the circle at `center` of `radius` is 1; the focal circle at
    // `focal` of `focal_radius` is 0 (RadialGradient). `scale`, when not
    // (1, 1), stretches the circle into an ellipse along axes turned by
    // `angle_deg` -- what the RadialGradient item does.
    Vec2  center;
    float radius       = 1.0f;
    Vec2  focal;
    float focal_radius = 0.0f;
    Vec2  scale{ 1.0f, 1.0f };

    // Conical: about `center`, 0 at `angle_deg` and growing counter-clockwise
    // (ConicalGradient). Radial uses it for the ellipse's turn.
    float angle_deg = 0.0f;
    // Conical, measured clockwise instead: `angle_deg` and the growth both
    // (the ConicalGradient item).
    bool clockwise = false;

    // In the order written; a stop before the one ahead of it is a hard edge.
    const GradientStop* stops = nullptr;
    int                 count = 0;
};

// Starts drawing with `g`: everything drawn up to end_gradient() is coloured by
// it (its own colour is ignored except for its alpha, which carries the
// anti-aliased fringe and the opacity: draw it white). Returns where the
// vertices began, for end_gradient(); false when there is no room for the
// ramp this frame, and then nothing is set and the caller draws plainly.
bool begin_gradient(DrawList& dl, const GradientSpec& g, DrawIdx& mark);
void end_gradient(DrawList& dl, const GradientSpec& g, DrawIdx mark);

} // namespace dil
