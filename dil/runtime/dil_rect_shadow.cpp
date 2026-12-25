// DIL - RectangularShadow, and a Rectangle's layer shadow drawn without its
// layer. See dil_rect_shadow.h; the drawing is dil/render/dil_box_shadow.cpp.
#include "dil/render/dil_box_shadow.h"
#include "dil/runtime/dil.h"

#include <algorithm>

namespace dil {

// The Gaussian reaches three sigma -- one and a half blurs, and half a pixel
// of sigma at the least -- past the box, grown by the spread and moved by the
// offset. The default blur is 10 dp, and no scale is known here: 30 px covers
// any screen.
float RectangularShadow::paint_outset() const
{
    if (!visible || !color.opaque())
        return 0.0f;
    // An inset shadow stays inside the box, but for its edge's soft pixel.
    if (inset)
        return 1.0f;
    const float ax = offset_x < 0.0f ? -offset_x : offset_x;
    const float ay = offset_y < 0.0f ? -offset_y : offset_y;
    return 1.5f * (blur < 0.0f ? 30.0f : blur) + (spread > 0.0f ? spread : 0.0f) + (ax > ay ? ax : ay) + 3.0f;
}

void RectangularShadow::paint(const Ctx& c)
{
    if (!visible || !color.opaque() || frame.w < 0.0f || frame.h < 0.0f)
        return;
    RectShadowSpec s;
    s.a      = frame.tl();
    s.b      = frame.br();
    s.offset = Vec2(offset_x, offset_y);
    s.blur   = blur < 0.0f ? 10.0f * c.scale : blur;
    s.spread = spread;
    s.radii  = Corners(radius_tl >= 0.0f ? radius_tl : radius, radius_tr >= 0.0f ? radius_tr : radius,
                       radius_br >= 0.0f ? radius_br : radius, radius_bl >= 0.0f ? radius_bl : radius);
    s.color  = color.u32();
    s.inset  = inset;
    draw_rect_shadow(*c.dl, s);
}

namespace {

// What the layer's one effect is, when it is a shadow and nothing else: its
// blur, offset and colour (straight, the shadow's own alpha).
bool shadow_of(const LayerAttached& l, EffectParams& out)
{
    if (const MultiEffectDef* m = l.multi)
    {
        const bool blurs = m->blur_enabled && m->blur > 0.0f;
        const bool tints = m->brightness != 0.0f || m->contrast != 0.0f || m->saturation != 0.0f ||
                           m->colorization != 0.0f;
        if (!m->shadow_enabled || blurs || tints || m->mask_enabled || !m->auto_padding)
            return false;
        // dil_effects.cpp's build(): the same numbers its Shadow level gets.
        out.kind     = EffectKind::Shadow;
        out.radius   = multi_blur_radius(*m, m->shadow_blur);
        out.offset_x = m->shadow_horizontal_offset;
        out.offset_y = m->shadow_vertical_offset;
        const float    o = m->shadow_opacity < 0.0f ? 0.0f : (m->shadow_opacity > 1.0f ? 1.0f : m->shadow_opacity);
        const uint32_t a = (uint32_t)((float)(m->shadow_color >> 24) * o + 0.5f);
        out.color = (m->shadow_color & 0x00FFFFFFu) | (a << 24);
        return true;
    }
    if (l.effect.kind != EffectKind::Shadow || l.fx_ops)
        return false;
    out = l.effect;
    return true;
}

// Whether `p` is inside the rounded rectangle `box`, corners `r` as
// fit_corners() leaves them, give or take half a pixel.
bool in_rounded(const Rect& box, const Corners& r, Vec2 p)
{
    // `dx`, `dy`: how far past a corner's arc centre, towards the corner.
    auto past = [](float rad, float dx, float dy) {
        return rad > 0.0f && dx > 0.0f && dy > 0.0f && dx * dx + dy * dy > (rad + 0.5f) * (rad + 0.5f);
    };
    const float x0 = box.x, y0 = box.y, x1 = box.x + box.w, y1 = box.y + box.h;
    return !past(r.tl, x0 + r.tl - p.x, y0 + r.tl - p.y) && !past(r.tr, p.x - (x1 - r.tr), y0 + r.tr - p.y) &&
           !past(r.br, p.x - (x1 - r.br), p.y - (y1 - r.br)) && !past(r.bl, x0 + r.bl - p.x, p.y - (y1 - r.bl));
}

// Whether everything `it` holds stays inside the rounded rectangle `box`
// (corners `r`) and draws no further than its own frame -- so the
// Rectangle's outline is the whole picture's -- giving up past a screenful of
// items, where walking them costs more than a layer. `top` is the Rectangle
// itself, whose clip, if it has one, is its square frame: what it holds can
// still fill the corners its radius rounds.
bool inside(const Item& it, const Rect& box, const Corners& r, int& budget, bool top)
{
    const std::vector<Item*>* kids = it.child_list();
    if (!kids || (it.clips() && !top))
        return true;
    for (const Item* k : *kids)
    {
        if (!k || !k->visible || k->opacity <= 0.0f || !it.shows(k))
            continue;
        if (--budget < 0 || k->transformed() || (k->layer && k->layer->spread() > 0.0f))
            return false;
        Rect f = k->frame;
        if (top && it.clips())
        {
            const float x0 = std::max(f.x, box.x), y0 = std::max(f.y, box.y);
            const float x1 = std::min(f.x + f.w, box.x + box.w), y1 = std::min(f.y + f.h, box.y + box.h);
            f = Rect{ x0, y0, x1 - x0, y1 - y0 };
        }
        if (f.w > 0.0f && f.h > 0.0f &&
            (f.x < box.x || f.y < box.y || f.x + f.w > box.x + box.w || f.y + f.h > box.y + box.h ||
             !in_rounded(box, r, Vec2(f.x, f.y)) || !in_rounded(box, r, Vec2(f.x + f.w, f.y)) ||
             !in_rounded(box, r, Vec2(f.x + f.w, f.y + f.h)) || !in_rounded(box, r, Vec2(f.x, f.y + f.h))))
            return false;
        if (!inside(*k, box, r, budget, false))
            return false;
    }
    return true;
}

bool fits(const Item& it, const Ctx& c)
{
    const LayerAttached& l = *it.layer;
    // What else the layer would do: group opacity (a translucent Rectangle
    // over its own shadow), a texture of another size, its filtering, a part
    // of the item, a mask, a shader. Each needs the picture.
    if (it.opacity < 1.0f || c.dl->opacity() < 1.0f || l.shader || l.forces_layer() || l.mipmap ||
        !l.smooth || l.texture_size.w > 0.0f || l.texture_size.h > 0.0f || l.source_rect.w > 0.0f ||
        l.source_rect.h > 0.0f || l.mask_source)
        return false;
    EffectParams fx;
    if (!shadow_of(l, fx))
        return false;

    // dilc points only a Rectangle's layer here, and a Rectangle is a Panel.
    const Panel& p = static_cast<const Panel&>(it);
    const uint32_t fill = p.color.u32() >> 24;
    if (fill == 0 || (p.gradient && !p.gradient->stops.empty()))
        return false;
    const bool bordered = p.border > 0.0f || p.border_l > 0.0f || p.border_t > 0.0f || p.border_r > 0.0f ||
                          p.border_b > 0.0f;
    if (bordered && (p.border_color.u32() >> 24) != fill)
        return false;

    // What it holds can only leave the outline as it is over an opaque fill,
    // and only inside it.
    const std::vector<Item*>* kids = it.child_list();
    if (kids && !kids->empty())
    {
        int budget = 64;
        const Corners r = fit_corners(it.frame.w, it.frame.h, p.corners());
        if (fill != 0xFFu || !inside(it, it.frame, r, budget, true))
            return false;
    }
    return true;
}

void draw(const Item& it, const Ctx& c)
{
    EffectParams fx;
    if (!shadow_of(*it.layer, fx))
        return;
    const Panel&   p     = static_cast<const Panel&>(it);
    // The blurred picture's alpha is the fill's: the shadow is that much of
    // its own colour.
    const uint32_t fill  = p.color.u32() >> 24;
    const uint32_t a     = (uint32_t)((float)(fx.color >> 24) * (float)fill / 255.0f + 0.5f);
    const uint32_t color = (fx.color & 0x00FFFFFFu) | (a << 24);
    // An opaque fill is painted over the shadow next (fits(): no gradient, a
    // border as opaque as the fill, no opacity over it): what it hides is not
    // drawn.
    draw_gaussian_shadow(*c.dl, it.frame.tl(), it.frame.br(), p.corners(), fx.radius,
                         Vec2(fx.offset_x, fx.offset_y), color, fill == 0xFFu);
}

const LayerShadowOps kOps = { &fits, &draw };

} // namespace

const LayerShadowOps* layer_box_shadow_ops() { return &kOps; }

} // namespace dil
