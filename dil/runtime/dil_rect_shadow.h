// DIL - RectangularShadow, and a Rectangle's layer shadow drawn without its
// layer. Included from dil.h, after Item.
//
// RectangularShadow is a CSS box-shadow as an item: a rounded rectangle with a
// blur, drawn per pixel by one shader rather than blurred from a picture --
// what raises a card off the page for the cost of one quad.
//
//     RectangularShadow {
//         anchors.fill: card
//         offset.x: 0; offset.y: 4
//         radius: card.radius
//         blur: 16               // how soft, dp
//         spread: 2              // how much bigger than the box, dp
//         color: "#40000000"
//     }
//
// `blur` is CSS's blur radius (a Gaussian of sigma half of it), `spread` and
// the corners follow CSS's box-shadow rules (dil_box_shadow.h). The edge is
// soft by construction, so `antialiasing` is accepted and changes nothing;
// `cached` likewise. `offset` is written per axis.
//
// layer_box_shadow_ops() is the other half: what a Rectangle that writes
// `layer.effect: Layer.Shadow` (or a MultiEffect that does nothing but cast a
// shadow) draws its shadow with when nothing the layer would change is in the
// way -- the shadow the layer's blur would have made, worked out per pixel,
// and the Rectangle drawn as it is, with no layer at all. dilc points the
// layer at it; anything it cannot be sure of goes through the layer.
//
// Its own translation unit: a screen with neither links none of it.
#pragma once

namespace dil {

class RectangularShadow : public Item
{
public:
    // Lengths, in px once dilc has scaled them. `blur` below 0 is the
    // default, 10 dp; a corner below 0 is `radius`.
    float offset_x = 0.0f, offset_y = 0.0f;
    float blur     = -1.0f;
    float radius   = 0.0f;
    float spread   = 0.0f;
    float radius_tl = -1.0f, radius_tr = -1.0f, radius_br = -1.0f, radius_bl = -1.0f;
    Color color         = Color::rgba(0, 0, 0, 255);
    bool  antialiasing  = true;
    bool  cached        = false;
    // CSS's `inset`: the shadow inside the box, cast by its edges.
    bool  inset         = false;

    void paint(const Ctx& c) override;
    float paint_outset() const override;

protected:
    // Nothing: it is the shadow of a box somebody else sized. Give it a
    // width and a height, or anchors.
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }
};

// What dilc points LayerAttached::box_shadow at (see above).
const LayerShadowOps* layer_box_shadow_ops();

} // namespace dil
