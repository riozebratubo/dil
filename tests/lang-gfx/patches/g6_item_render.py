"""Item::render hands a layer with fx_ops to it (dil_effects.cpp),
and how a layer is drawn back moves into layer_back() so that it can use it
too. A layer something samples keeps its whole box (no clamping to the
display), so its uv spans the item."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/runtime/dil.cpp', [
("""float LayerAttached::spread() const
{
    if (effect.kind == EffectKind::Blur)""",
 """float LayerAttached::spread() const
{
    if (fx_ops)
        return fx_ops->spread(*this);
    if (effect.kind == EffectKind::Blur)"""),
("""        if (c.dl->transform_flat())
        {
            const Rect d = display();""",
 """        if (c.dl->transform_flat() && !layer->texture_source)
        {
            const Rect d = display();"""),
("""        // layer.textureSize, in pixels, and layer.mipmap. A layer a
        // ShaderEffect samples is detached -- drawn ahead of
        // everything -- and tagged with this item, which is how it names it.
        pass = c.dl->begin_layer(""",
 """        // More than the backend's one effect: layers nested
        // inside each other, which dil_effects.cpp opens, paints and closes.
        if (layer->fx_ops)
        {
            layer->fx_ops->render(*this, c, box);
            return;
        }

        // layer.textureSize, in pixels, and layer.mipmap. A layer a
        // ShaderEffect samples is detached -- drawn ahead of
        // everything -- and tagged with this item, which is how it names it.
        pass = c.dl->begin_layer("""),
("""        // How it is drawn back: layer.smooth and layer.mipmap.
        LayerBack back;
        back.sampler = !layer->smooth ? Sampler::Nearest
                     : layer->mipmap  ? Sampler::Mipmap : Sampler::Linear;
        back.blend   = layer->blend;
        back.hide    = layer->texture_source && layer->hide_source;
        // clipRadius: round corners on the frame, each its own or the one.
        const float r = layer->clip_radius;
        auto corner = [r](float own) { return own >= 0.0f ? own : r; };
        back.radii = Corners(corner(layer->clip_tl), corner(layer->clip_tr), corner(layer->clip_br),
                             corner(layer->clip_bl));
        if (back.radii.any())
        {
            back.round_clip = true;
            back.clip       = ClipRect{ frame.x, frame.y, frame.x + frame.w, frame.y + frame.h };
        }
        if (transformed())""",
 """        const LayerBack back = layer_back(*this);
        if (transformed())"""),
("""//-----------------------------------------------------------------------------
// Static subtrees
//-----------------------------------------------------------------------------""",
 """LayerBack layer_back(const Item& it)
{
    const LayerAttached& l = *it.layer;
    // How it is drawn back: layer.smooth and layer.mipmap.
    LayerBack back;
    back.sampler = !l.smooth ? Sampler::Nearest : l.mipmap ? Sampler::Mipmap : Sampler::Linear;
    back.blend   = l.blend;
    back.hide    = l.texture_source && l.hide_source;
    // clipRadius: round corners on the frame, each its own or the one.
    const float r = l.clip_radius;
    auto corner = [r](float own) { return own >= 0.0f ? own : r; };
    back.radii = Corners(corner(l.clip_tl), corner(l.clip_tr), corner(l.clip_br), corner(l.clip_bl));
    if (back.radii.any())
    {
        const Rect& f = it.frame;
        back.round_clip = true;
        back.clip       = ClipRect{ f.x, f.y, f.x + f.w, f.y + f.h };
    }
    return back;
}

//-----------------------------------------------------------------------------
// Static subtrees
//-----------------------------------------------------------------------------"""),
])
print('ok')
