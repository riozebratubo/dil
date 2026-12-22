"""rounded clips (a layer drawn back through a rounded-rectangle
mask) and blend modes on a layer drawn back, in the draw list."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/render/dil_draw.h', [
("""// How a layer is drawn back into the pass above it, past its effect, opacity
// and transform: end_layer() takes one.
struct LayerBack
{
    Sampler sampler = Sampler::Linear;   // layer.smooth false: Nearest; layer.mipmap: Mipmap
};""", """// How a layer is mixed with what is under it (`layer.blendMode`).
// The first six are blend states the GPU does on its own; the rest read what
// is under the layer and so are a shader of their own (BlendShader).
enum class BlendMode : uint8_t
{
    Normal,      // premultiplied source-over
    Add,
    Multiply,
    Screen,
    Darken,
    Lighten,
    // From here on: a shader that reads the backdrop.
    Overlay,
    SoftLight,
    HardLight,
    ColorDodge,
    ColorBurn,
    Difference,
    Exclusion,
    Hue,
    Saturation,
    Color,
    Luminosity,
    Count,
};

inline bool blend_needs_shader(BlendMode m) { return m >= BlendMode::Overlay && m < BlendMode::Count; }

// How a layer is drawn back into the pass above it, past its effect, opacity
// and transform: end_layer() takes one.
struct LayerBack
{
    Sampler sampler = Sampler::Linear;   // layer.smooth false: Nearest; layer.mipmap: Mipmap

    // clipRadius: drawn back through a rounded-rectangle mask
    // over `clip`, in the coordinates the layer's box is in, with these
    // corner radii.
    bool     round_clip = false;
    ClipRect clip;
    Corners  radii;

    BlendMode blend = BlendMode::Normal;
};"""),
("""    Sampler sampler = Sampler::Linear;
};""", """    Sampler sampler = Sampler::Linear;

    // How a layer drawn back mixes with what is under it.
    BlendMode blend = BlendMode::Normal;
};"""),
])

patch('dil/render/dil_draw.cpp', [
("""    cmd.variant  = Variant::None;
    cmd.vparams  = -1;
    cmd.sampler  = back ? back->sampler : Sampler::Linear;
""", """    cmd.variant  = Variant::None;
    cmd.vparams  = -1;
    cmd.sampler  = back ? back->sampler : Sampler::Linear;
    cmd.blend    = back ? back->blend : BlendMode::Normal;

    // clipRadius: the rounded-rectangle mask, in the layer's own pixels --
    // the box drawn back spans uv 0..1, so a pixel is uv times its size --
    // with the width of one device pixel there for the edge's fade.
    if (back && back->round_clip && vparams_.size() < 32767)
    {
        VariantParams vp;
        vp.p[0]  = back->clip.x0 - b.x0;
        vp.p[1]  = back->clip.y0 - b.y0;
        vp.p[2]  = back->clip.x1 - b.x0;
        vp.p[3]  = back->clip.y1 - b.y0;
        vp.p[4]  = back->radii.tl;
        vp.p[5]  = back->radii.tr;
        vp.p[6]  = back->radii.br;
        vp.p[7]  = back->radii.bl;
        vp.p[8]  = b.x1 - b.x0;
        vp.p[9]  = b.y1 - b.y0;
        float k  = xf_scale_;
        if (own)
            k *= own->length_scale();
        vp.p[10] = k > 1e-6f ? 1.0f / k : 1.0f;
        vparams_.push_back(vp);
        cmd.variant = Variant::RoundClip;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
    }
"""),
("""        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_)
        return;""", """        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_ && b.blend == BlendMode::Normal)
        return;"""),
])
print('ok')
