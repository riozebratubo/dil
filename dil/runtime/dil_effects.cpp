// DIL - effects past the backend's one pass. See dil_effects.h.
#include "dil/runtime/dil_effects.h"

#include "dil/render/dil_color_matrix.h"

namespace dil {

namespace {

// One layer of the nest: what the backend does to its texture, then the
// variant it is drawn back through.
struct Level
{
    EffectParams  fx;
    Variant       variant = Variant::None;
    VariantParams vp;
    const void*   tex1      = nullptr;   // the layer the variant reads second
    bool          map_frame = false;     // a mask: stretched over the item's frame
    bool          uv_offset = false;     // an inner shadow: its offset in pixels
    const void*   tag       = nullptr;   // tagged, for a level above to read
};

// At most: a MultiEffect's blur, colour, mask and shadow, and one more for
// what the item's own drawing back needs to itself.
constexpr int kMaxLevels = 6;

struct Chain
{
    Level lv[kMaxLevels];
    int   n = 0;

    Level* fresh()
    {
        if (n == kMaxLevels)
            return nullptr;
        return &lv[n++];
    }

    // A backend effect: on a level of its own unless the last one has none
    // yet and nothing drawn back through it -- it runs before the variant.
    Level* effect(const EffectParams& fx)
    {
        Level* l = n > 0 && !lv[n - 1].fx.any() && lv[n - 1].variant == Variant::None ? &lv[n - 1] : fresh();
        if (l)
            l->fx = fx;
        return l;
    }

    // A variant: on the last level unless it has one already.
    Level* variant(Variant v, const VariantParams& vp)
    {
        Level* l = n > 0 && lv[n - 1].variant == Variant::None ? &lv[n - 1] : fresh();
        if (l)
        {
            l->variant = v;
            l->vp      = vp;
        }
        return l;
    }
};

float absf(float v) { return v < 0.0f ? -v : v; }
float maxf(float a, float b) { return a > b ? a : b; }

float multi_blur(const MultiEffectDef& m)
{
    return m.blur_enabled ? multi_blur_radius(m, m.blur) : 0.0f;
}

float multi_shadow_blur(const MultiEffectDef& m)
{
    return multi_blur_radius(m, m.shadow_blur);
}

bool multi_colour(const MultiEffectDef& m)
{
    return m.brightness != 0.0f || m.contrast != 0.0f || m.saturation != 0.0f || m.colorization != 0.0f;
}

// The narrowest a mask's ramp gets: less than any step of an 8-bit alpha.
constexpr float kHair = 0.0001f;

// One threshold of a mask as the two edges of a ramp over its alpha, `spread`
// wide, that starts `spread` under 0 at threshold 0 and at 1 at threshold 1.
// With no spread, threshold 0 so passes whatever the mask touches and nothing
// it does not.
void mask_ramp(float threshold, float spread, float& from, float& to)
{
    const float wide = maxf(spread, 0.0f);
    from = threshold * (1.0f + wide) - wide;
    to   = from + maxf(wide, kHair);
}

// The mask's variant: its alpha, through a ramp for each threshold when a
// MultiEffect gives them, plain otherwise. The upper threshold is the lower
// one's ramp over one less the alpha, a hair lower so that its 1 passes a
// full alpha too.
Level* mask_level(Chain& ch, Item* mask, const MultiEffectDef* m)
{
    VariantParams vp;
    if (m)
    {
        mask_ramp(m->mask_threshold_min, m->mask_spread_at_min, vp.p[0], vp.p[1]);
        mask_ramp(1.0f - m->mask_threshold_max, m->mask_spread_at_max, vp.p[2], vp.p[3]);
        vp.p[2] -= kHair;
        vp.p[3] -= kHair;
        vp.p[4] = m->mask_inverted ? 1.0f : 0.0f;
    }
    else
        vp.p[5] = 1.0f;
    Level* l = ch.variant(Variant::OpacityMask, vp);
    if (l)
    {
        l->tex1      = mask;
        l->map_frame = true;
    }
    return l;
}

void build(const Item& it, Chain& ch)
{
    const LayerAttached& l  = *it.layer;
    const EffectParams&  fx = l.effect;

    if (const MultiEffectDef* m = l.multi)
    {
        // The order: blur, then colour, then the mask, then the shadow under
        // all of it.
        const float br = multi_blur(*m);
        if (br > 0.0f)
        {
            EffectParams b;
            b.kind   = EffectKind::Blur;
            b.radius = br;
            ch.effect(b);
        }
        if (multi_colour(*m))
            ch.variant(Variant::ColorMatrix,
                       color_matrix::multi(m->brightness, m->contrast, m->saturation, m->colorization,
                                           m->colorization_color)
                           .params());
        if (m->mask_enabled && m->mask_source)
            mask_level(ch, m->mask_source, m);
        if (m->shadow_enabled)
        {
            EffectParams s;
            s.kind     = EffectKind::Shadow;
            s.radius   = multi_shadow_blur(*m);
            s.offset_x = m->shadow_horizontal_offset;
            s.offset_y = m->shadow_vertical_offset;
            float o = m->shadow_opacity < 0.0f ? 0.0f : (m->shadow_opacity > 1.0f ? 1.0f : m->shadow_opacity);
            const uint32_t a = (uint32_t)((float)(m->shadow_color >> 24) * o + 0.5f);
            s.color = (m->shadow_color & 0x00FFFFFFu) | (a << 24);
            ch.effect(s);
        }
        return;
    }

    switch (fx.kind)
    {
    case EffectKind::Blur:
    case EffectKind::Shadow:
        ch.effect(fx);
        break;
    case EffectKind::Colorize:
        ch.variant(Variant::ColorMatrix, color_matrix::colorize(fx.color, fx.amount).params());
        break;
    case EffectKind::Brightness:
        ch.variant(Variant::ColorMatrix, color_matrix::brightness(fx.amount).params());
        break;
    case EffectKind::Contrast:
        ch.variant(Variant::ColorMatrix, color_matrix::contrast(fx.amount).params());
        break;
    case EffectKind::Saturation:
        ch.variant(Variant::ColorMatrix, color_matrix::saturation(fx.amount).params());
        break;
    case EffectKind::Desaturate:
        ch.variant(Variant::ColorMatrix, color_matrix::desaturate(fx.amount).params());
        break;
    case EffectKind::ColorOverlay:
        ch.variant(Variant::ColorMatrix, color_matrix::overlay(fx.color).params());
        break;
    case EffectKind::Gamma:
        ch.variant(Variant::ColorMatrix, color_matrix::gamma(fx.amount).params());
        break;
    case EffectKind::OpacityMask:
        if (l.mask_source)
            mask_level(ch, l.mask_source, nullptr);
        break;
    case EffectKind::InnerShadow:
    {
        // The item as it is, tagged; then the same blurred, drawn back as the
        // shadow over the first.
        Level* a = ch.fresh();
        if (!a)
            break;
        a->tag = (const char*)&l + 1;
        EffectParams b;
        b.kind   = EffectKind::Blur;
        b.radius = fx.radius;
        Level* s = ch.fresh();
        if (!s)
            break;
        s->fx = b;
        float c[4];
        color_matrix::unpack(fx.color, c);
        for (int k = 0; k < 4; ++k)
            s->vp.p[k] = c[k];
        s->vp.p[4]  = fx.offset_x;
        s->vp.p[5]  = fx.offset_y;
        s->variant  = Variant::InnerShadow;
        s->tex1     = a->tag;
        s->uv_offset = true;
        break;
    }
    default:
        break;
    }
}

float spread(const LayerAttached& l)
{
    if (const MultiEffectDef* m = l.multi)
    {
        if (!m->auto_padding)
        {
            const Rect& p = m->padding_rect;
            return maxf(maxf(p.x, p.y), maxf(p.w, p.h));
        }
        float s = multi_blur(*m) * kBlurReach;
        if (m->shadow_enabled)
            s = maxf(s, multi_shadow_blur(*m) * kBlurReach +
                            maxf(absf(m->shadow_horizontal_offset), absf(m->shadow_vertical_offset)));
        return s;
    }
    const EffectParams& fx = l.effect;
    switch (fx.kind)
    {
    case EffectKind::Blur:
        return fx.radius * kBlurReach;
    case EffectKind::Shadow:
    case EffectKind::InnerShadow:
        // An inner shadow reaches no further than the item, but its blur has
        // to see the transparent outside to darken the edge.
        return fx.radius * kBlurReach + maxf(absf(fx.offset_x), absf(fx.offset_y));
    default:
        return 0.0f;
    }
}

// An item that is not laid out -- `visible: false`, as a mask or a
// MultiEffect's source usually is -- placed into `r` so it can be drawn.
void lay_out_hidden(Item& it, const Ctx& c, Rect r)
{
    if (it.laid_out() || r.w <= 0.0f || r.h <= 0.0f)
        return;
    Constraints con;
    con.min_w = con.max_w = r.w;
    con.min_h = con.max_h = r.h;
    // Shown while it is laid out and drawn: a container lays out and paints
    // nothing of itself while it is hidden.
    it.visible = true;
    it.measure(c, con);
    it.arrange_to(c, r);
    it.visible = false;
}

// `it` drawn as if it were shown, whether it is or not.
void render_shown(Item& it, const Ctx& c)
{
    const bool shown = it.visible;
    it.visible = true;
    it.render(c);
    it.visible = shown;
}

// A hidden mask, drawn into the detached layer a mask is read from -- tagged
// and not drawn back -- since nothing else will draw it. A visible one draws
// its own where it is.
void draw_hidden_mask(Item* mask, const Ctx& c, const Rect& over)
{
    if (!mask || !mask->layer || mask->laid_out())
        return;
    lay_out_hidden(*mask, c, over);
    LayerAttached& ml   = *mask->layer;
    const bool     hide = ml.hide_source;
    ml.hide_source      = true;
    render_shown(*mask, c);
    ml.hide_source = hide;
}

void render(Item& it, const Ctx& c, ClipRect box, bool flat)
{
    LayerAttached& l = *it.layer;

    Chain ch;
    build(it, ch);

    Item* const mask = l.multi ? (l.multi->mask_enabled ? l.multi->mask_source : nullptr)
                               : (l.effect.kind == EffectKind::OpacityMask ? l.mask_source : nullptr);
    draw_hidden_mask(mask, c, it.frame);

    // The item's own drawing back -- a rounded clip, a blend mode that reads
    // the backdrop -- is a variant or a shader of its own, so it gets a level
    // to itself when the last one already draws back through one.
    LayerBack back = layer_back(it);
    if (ch.n == 0 ||
        (ch.lv[ch.n - 1].variant != Variant::None && (back.round_clip || blend_needs_shader(back.blend))))
        ch.fresh();
    if (ch.n == 0)
        return;

    // A MultiEffect's padding: paddingRect, side by side, when it says so.
    if (l.multi && !l.multi->auto_padding)
    {
        const Rect& p = l.multi->padding_rect;
        const Rect& f = it.frame;
        // Fitted as Item::render() fits the box it is handed: on whole pixels.
        box = fit_layer_box(l, ClipRect{ f.x - p.x, f.y - p.y, f.x + f.w + p.w, f.y + f.h + p.h }, flat,
                            l.source_rect.w > 0.0f && l.source_rect.h > 0.0f);
    }

    // Outermost first. The item's texture size is the innermost's, where it
    // is painted; a layer something samples, and its mipmaps, the
    // outermost's, which is what is read and drawn back.
    int pass[kMaxLevels];
    for (int i = ch.n - 1; i >= 0; --i)
    {
        const bool outer = i == ch.n - 1, inner = i == 0;
        // Each level named by the item and its depth: a byte into the item,
        // which nothing else can start at (kMaxLevels is under the alignment).
        static_assert(kMaxLevels < 8, "a level's name must stay inside the item's alignment");
        pass[i] = c.dl->begin_layer(box, inner ? (int)(l.texture_size.w + 0.5f) : 0,
                                    inner ? (int)(l.texture_size.h + 0.5f) : 0, outer && l.mipmap,
                                    outer && l.texture_source, (const char*)&it + i);
        if (outer && l.texture_source)
            c.dl->tag_pass(&it, pass[i]);
    }

    it.paint(c);

    const ClipRect frame{ it.frame.x, it.frame.y, it.frame.x + it.frame.w, it.frame.y + it.frame.h };
    for (int i = 0; i < ch.n; ++i)
    {
        const Level& lv    = ch.lv[i];
        const bool   outer = i == ch.n - 1;
        if (lv.tag)
            c.dl->tag_pass(lv.tag, pass[i]);
        LayerBack b = outer ? back : LayerBack{};
        if (lv.variant != Variant::None)
        {
            b.variant   = lv.variant;
            b.vp        = lv.vp;
            b.tex1      = lv.tex1;
            b.map_frame = lv.map_frame;
            b.uv_offset = lv.uv_offset;
            if (lv.map_frame)
                b.clip = frame;
        }
        if (!outer)
            c.dl->end_layer(pass[i], lv.fx, 1.0f, nullptr, &b);
        else if (l.multi && !l.multi->auto_padding && !it.transformed() && !it.projective())
        {
            // Without auto padding the effect is paddingRect and no more --
            // the shader item is that size -- so a shadow offset past it is
            // cut at its edge, as the blur already is by the texture's.
            c.dl->push_clip(box);
            c.dl->end_layer(pass[i], lv.fx, it.opacity, nullptr, &b);
            c.dl->pop_clip();
        }
        else if (it.projective())
        {
            // In perspective.
            const Mat3 m = it.local_projective();
            b.proj       = &m;
            b.grid       = perspective_ops()->grid;
            c.dl->end_layer(pass[i], lv.fx, it.opacity, nullptr, &b);
        }
        else if (it.transformed())
        {
            const Mat2D own = it.local_transform();
            c.dl->end_layer(pass[i], lv.fx, it.opacity, &own, &b);
        }
        else
            c.dl->end_layer(pass[i], lv.fx, it.opacity, nullptr, &b);
    }
}

} // namespace

const LayerFxOps* layer_fx_ops()
{
    static const LayerFxOps ops = { &spread, &render };
    return &ops;
}

//-----------------------------------------------------------------------------
// MultiEffect, the item
//-----------------------------------------------------------------------------

void MultiEffect::arrange(const Ctx& c, Rect r)
{
    Item::arrange(c, r);
    // A hidden source has no frame of its own: it gets this one.
    if (source)
        lay_out_hidden(*source, c, r);
}

Size MultiEffect::measure_content(const Ctx& c, Constraints con)
{
    (void)con;
    return source ? source->implicit_size(c) : Size{ 0.0f, 0.0f };
}

void MultiEffect::paint(const Ctx& c)
{
    if (!c.dl || !source)
        return;
    const Rect& s = source->frame;
    if (s.w <= 0.0f || s.h <= 0.0f)
        return;
    // The source stretched from where it is over this item's frame.
    const Mat2D m = Mat2D::translate(frame.x, frame.y) * Mat2D::scaling(frame.w / s.w, frame.h / s.h) *
                    Mat2D::translate(-s.x, -s.y);
    c.dl->push_transform(m);
    render_shown(*source, c);
    c.dl->pop_transform();
}

//-----------------------------------------------------------------------------
// ShaderEffectSource, the item
//-----------------------------------------------------------------------------

extern int g_source_draws;

void ShaderEffectSource::arrange(const Ctx& c, Rect r)
{
    Item::arrange(c, r);
    if (!source)
        return;
    // A hidden source has no frame of its own: it gets this one.
    lay_out_hidden(*source, c, r);
    if (source->layer)
        source->layer->drawn_elsewhere = hide_source;
}

Size ShaderEffectSource::measure_content(const Ctx& c, Constraints con)
{
    (void)c;
    (void)con;
    return Size{ 0.0f, 0.0f };   // no size of its own
}

void ShaderEffectSource::paint(const Ctx& c)
{
    if (!c.dl || !source || !visible || frame.w <= 0.0f || frame.h <= 0.0f || painting_)
        return;
    const Rect& s = source->frame;
    // The part shown, in the coordinates the source is drawn in.
    Rect part = s;
    if (source_rect.w > 0.0f && source_rect.h > 0.0f)
        part = Rect{ s.x + source_rect.x * c.scale, s.y + source_rect.y * c.scale, source_rect.w * c.scale,
                     source_rect.h * c.scale };
    if (part.w <= 0.0f || part.h <= 0.0f)
        return;
    if (source->layer)
        source->layer->drawn_elsewhere = hide_source;

    // That part over this item's frame; the layer is the part, drawn at the
    // size it lands at unless textureSize says otherwise.
    const Mat2D m = Mat2D::translate(frame.x, frame.y) * Mat2D::scaling(frame.w / part.w, frame.h / part.h) *
                    Mat2D::translate(-part.x, -part.y);
    c.dl->push_transform(m);
    int tw = (int)(texture_size.w + 0.5f), th = (int)(texture_size.h + 0.5f);
    if (tw <= 0 || th <= 0)
    {
        const float k = c.dl->transform().length_scale();
        tw = (int)ceilf(part.w * (k > 0.0f ? k : 1.0f));
        th = (int)ceilf(part.h * (k > 0.0f ? k : 1.0f));
        tw = tw < 1 ? 1 : tw;
        th = th < 1 ? 1 : th;
    }
    const ClipRect box{ part.x, part.y, part.x + part.w, part.y + part.h };
    const int pass = c.dl->begin_layer(box, tw, th, smooth && mipmap);
    ++g_source_draws;
    painting_ = true;
    render_shown(*source, c);
    painting_ = false;
    --g_source_draws;
    LayerBack back;
    back.sampler = !smooth ? Sampler::Nearest : mipmap ? Sampler::Mipmap : Sampler::Linear;
    c.dl->end_layer(pass, EffectParams{}, 1.0f, nullptr, &back);
    c.dl->pop_transform();
}

} // namespace dil
