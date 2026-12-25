// DIL - box shadows worked out per pixel: a rounded rectangle's shadow drawn
// as one quad through the BoxShadow variant, rather than the rectangle drawn
// into a layer, blurred twice and drawn back.
//
// Two shadows, one shader (kBoxShadow in dil_variant_glsl.h), both a Gaussian
// of a rounded rectangle:
//
//   - draw_rect_shadow() is a CSS box-shadow, what RectangularShadow draws: the
//     box grown by the spread, its corners by CSS's rule, blurred with a sigma
//     of half the blur. With `inset` it is the shadow inside the box instead:
//     what the same Gaussian of the box, moved by the offset and shrunk by
//     the spread, leaves uncovered, drawn within the box's own outline.
//   - draw_gaussian_shadow() is what a layer's Shadow effect (EffectKind::
//     Shadow) makes of a rounded rectangle: the same Gaussian kBlur blurs
//     with, so a Canvas's shadowBlur on a rectangle, or Layer.Shadow on a
//     plain Rectangle, can skip the layer and look the same.
//
// The quad's uv is the box's own space, so it is drawn under any transform in
// force and kept by a recording like any other shape (variant_replays()).
// Its own translation unit: a screen that draws no such shadow links none of
// it, nor the shaders.
#pragma once

#include "dil/render/dil_draw.h"

namespace dil {

// Everything in the coordinates being drawn in.
struct RectShadowSpec
{
    Vec2     a, b;              // the box casting it
    Vec2     offset;
    float    blur   = 10.0f;    // CSS's blur radius: sigma is half of it
    float    spread = 0.0f;     // how much bigger than the box, each side
    Corners  radii;             // the box's own; tl, tr, br, bl
    uint32_t color  = 0xFF000000u;
    // CSS's `inset`: the shadow falls inside the box, cast by its edges. The
    // spread then grows the shadow inwards.
    bool     inset  = false;
};

void draw_rect_shadow(DrawList& dl, const RectShadowSpec& s);

// The shadow a layer's Shadow effect of `radius` casts from the rounded
// rectangle `a`..`b` (corners `radii`), `offset` away, in `color` (straight,
// its alpha the shape's times the shadow's): kBlur's Gaussian, sigma
// radius / 2 and cut off at three sigma (kBlurReach radii). A radius of 0 is
// the shape itself, a hard shadow.
//
// `covered`: the shape is drawn over the shadow next, opaque, where it is --
// a Rectangle over its own layer shadow. What of the shadow would lie under
// it is then left out: a frame round a hole, not the whole quad. The shader
// integrates the Gaussian at every pixel it is given (twelve steps, an erf
// pair each), and under a card that was most of them, each one painted over
// (review 2026-11-15c).
void draw_gaussian_shadow(DrawList& dl, Vec2 a, Vec2 b, Corners radii, float radius, Vec2 offset,
                          uint32_t color, bool covered = false);

} // namespace dil
