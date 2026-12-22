// DIL - effects past the backend's one pass: MultiEffect, in
// both of the forms, and layer.effect's kinds that the backend does not run
// itself -- Colorize, Brightness, Contrast, Saturation, Desaturate,
// ColorOverlay, Gamma (one colour matrix), OpacityMask and InnerShadow.
//
// Each is drawn as layers nested inside each other: the item painted into the
// innermost, and each layer drawn back into the next through what it does --
// a blur or a shadow the backend runs on its texture, then a shader variant
// as it is drawn back (a colour matrix, a mask, an inner shadow). A
// MultiEffect's blur, colour, mask and shadow are such steps in a fixed order.
//
// Nothing here is reached unless dilc points LayerAttached::fx_ops at
// layer_fx_ops(), which it writes only where a screen uses one of these.
#pragma once

#include <math.h>

#include "dil/runtime/dil.h"

namespace dil {

// MultiEffect's properties, with their defaults. Lengths (blurMax and the
// shadow's offsets) arrive in pixels, scaled by dilc; colours as the draw
// list's uint32.
struct MultiEffectDef
{
    bool  blur_enabled    = false;
    float blur            = 0.0f;    // 0..1 of blur_max
    float blur_max        = -1.0f;   // below 0: 32, in dp (multi_blur_radius())
    float blur_multiplier = 0.0f;    // the radius times 1 + this

    float    brightness         = 0.0f;   // -1..1
    float    contrast           = 0.0f;   // -1..1
    float    saturation         = 0.0f;   // -1..1
    float    colorization       = 0.0f;   // 0..1
    uint32_t colorization_color = 0xFF0000FFu;   // red

    bool  mask_enabled       = false;
    Item* mask_source        = nullptr;
    float mask_threshold_min = 0.0f, mask_spread_at_min = 0.0f;
    float mask_threshold_max = 1.0f, mask_spread_at_max = 0.0f;
    bool  mask_inverted      = false;

    bool     shadow_enabled           = false;
    float    shadow_blur              = 1.0f;   // 0..1 of blur_max
    uint32_t shadow_color             = 0xFF000000u;
    float    shadow_horizontal_offset = 0.0f;
    float    shadow_vertical_offset   = 0.0f;
    float    shadow_opacity           = 1.0f;
    float    shadow_scale             = 1.0f;   // accepted; the shadow is the item's size

    // How far the layer reaches past the item: as far as the blur and the
    // shadow do, or -- autoPaddingEnabled false -- paddingRect's left, top,
    // right and bottom (x, y, width, height), in pixels.
    bool auto_padding = true;
    Rect padding_rect{};
};

// The radius of the Gaussian (EffectKind::Blur, sigma half of it) that a
// MultiEffect's `amount` -- its blur or its shadowBlur -- comes to, in pixels.
// With x = amount x blurMax in dp: 0.4 x up to 8 dp, so that a small blur grows
// evenly, then steeper and steeper, to about 0.7 x at 64. Fitted to the radii
// DIL has drawn so far (tests/snapshots), and scaled by 1 + blurMultiplier.
inline float multi_blur_radius(const MultiEffectDef& m, float amount)
{
    const float k   = font::frame_scale();
    const float max = m.blur_max < 0.0f ? 32.0f : m.blur_max / k;
    const float x   = amount * max;
    if (!(x > 0.0f))
        return 0.0f;
    const float d      = x - 8.0f;
    const float radius = d <= 0.0f ? 0.4f * x : 3.2f + d * (0.259f + 0.0086f * d);
    return radius * (1.0f + m.blur_multiplier) * k;
}

// The standalone form: `MultiEffect { source: item }`, an item of its own
// that draws `source` stretched over its frame, through the effects. A
// hidden source is drawn all the same -- laid out into this item's frame --
// and a visible one is drawn twice, where it is and here.
class MultiEffect : public Item, public MultiEffectDef
{
public:
    bool shifts_by_frame() const override { return false; }

    Item* source = nullptr;

    void paint(const Ctx& c) override;
    void arrange(const Ctx& c, Rect r) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
};

// ShaderEffectSource as an item of its own: `sourceItem` drawn into
// a layer -- its `sourceRect`, in its own dp, or the whole of it -- and that
// stretched over this item's frame, filtered by `smooth` (and `mipmap`), at
// `textureSize` pixels when one is given. A hidden source is drawn all the
// same,; `hideSource` leaves a shown one out where it is. With no
// size of its own it is 0 x 0 and draws nothing -- what a ShaderEffectSource
// only wired to a ShaderEffect's sampler is. `live`, `recursive`, `format`,
// `wrapMode`, `samples` and `textureMirroring` are taken and mean nothing:
// the source is drawn anew each frame.
class ShaderEffectSource : public Item
{
public:
    ShaderEffectSource()
    {
        w_mode = SizeMode::Content;
        h_mode = SizeMode::Content;
    }
    bool shifts_by_frame() const override { return false; }

    Item* source       = nullptr;
    Rect  source_rect{};          // dp, from the source's top-left; empty: all of it
    bool  hide_source  = false;
    bool  smooth       = true;
    bool  mipmap       = false;
    Size  texture_size{};         // pixels; 0: as large as it is drawn

    void paint(const Ctx& c) override;
    void arrange(const Ctx& c, Rect r) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    // Drawing its source right now: two that show each other (a's source
    // holds b, b's holds a) would otherwise draw each other for ever. The
    // inner one draws nothing, as there is no earlier frame yet.
    bool painting_ = false;
};

// The table LayerAttached::fx_ops points at. A function rather than the
// object, which a preview build's runtime DLL would not export.
const LayerFxOps* layer_fx_ops();

} // namespace dil
