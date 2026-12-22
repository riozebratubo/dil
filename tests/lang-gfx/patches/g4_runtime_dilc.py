"""clipRadius (+ per corner) and layer.blendMode, in the runtime
(LayerAttached, Item::render) and in dilc."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/runtime/dil.h', [
("""    Size texture_size{};
    bool smooth = true;
    bool mipmap = false;
    Rect source_rect{};
};""", """    Size texture_size{};
    bool smooth = true;
    bool mipmap = false;
    Rect source_rect{};

    // clipRadius (a DIL extension): the item is drawn into a
    // layer and back through a rounded-rectangle mask over its frame -- its
    // children clipped round. Per corner, below zero means `clip_radius`. In
    // pixels, scaled by dilc.
    float clip_radius = 0.0f;
    float clip_tl = -1.0f, clip_tr = -1.0f, clip_br = -1.0f, clip_bl = -1.0f;

    // layer.blendMode: how the layer mixes with what is under it.
    BlendMode blend = BlendMode::Normal;

    // Whether any of it asks for a layer of its own, layer.enabled or not.
    bool forces_layer() const
    {
        return clip_radius > 0.0f || clip_tl > 0.0f || clip_tr > 0.0f || clip_br > 0.0f ||
               clip_bl > 0.0f || blend != BlendMode::Normal;
    }
};"""),
])

patch('dil/runtime/dil.cpp', [
("""    const bool layered = c.dl && layer && frame.w > 0.0f && frame.h > 0.0f &&
                         (layer->enabled || layer->shader);""",
 """    const bool layered = c.dl && layer && frame.w > 0.0f && frame.h > 0.0f &&
                         (layer->enabled || layer->shader || layer->forces_layer());"""),
("""        LayerBack back;
        back.sampler = !layer->smooth ? Sampler::Nearest
                     : layer->mipmap  ? Sampler::Mipmap : Sampler::Linear;""",
 """        LayerBack back;
        back.sampler = !layer->smooth ? Sampler::Nearest
                     : layer->mipmap  ? Sampler::Mipmap : Sampler::Linear;
        back.blend   = layer->blend;
        // clipRadius: round corners on the frame, each its own or the one.
        const float r = layer->clip_radius;
        auto corner = [r](float own) { return own >= 0.0f ? own : r; };
        back.radii = Corners(corner(layer->clip_tl), corner(layer->clip_tr), corner(layer->clip_br),
                             corner(layer->clip_bl));
        if (back.radii.any())
        {
            back.round_clip = true;
            back.clip       = ClipRect{ frame.x, frame.y, frame.x + frame.w, frame.y + frame.h };
        }"""),
])

patch('dil/compiler/dil_sema.h', [
("""    SpreadEnum,  // a ShapeGradient's spread: ShapeGradient.ReflectSpread -> dil::GradientSpread
""", """    SpreadEnum,  // a ShapeGradient's spread: ShapeGradient.ReflectSpread -> dil::GradientSpread
    BlendEnum,   // layer.blendMode: Layer.Multiply ... -> dil::BlendMode
"""),
])

patch('dil/compiler/dil_sema.cpp', [
("""    { "layer.samples",          TypeKind::Int,    false, false, Sink::Accepted, "" },""",
 """    // How the layer mixes with what is under it.
    { "layer.blendMode",   TypeKind::String, false, false, Sink::BlendEnum, "layer->blend" },
    { "layer.samples",          TypeKind::Int,    false, false, Sink::Accepted, "" },"""),
("""    // `layer.*`, held in a dil::LayerAttached beside the element.""",
 """    // clipRadius and its corners (a DIL extension): the item and
    // what it holds clipped to a rounded rectangle, through a layer. Lengths.
    { "clipRadius",            TypeKind::Real, true, false, Sink::Field, "layer->clip_radius" },
    { "topLeftClipRadius",     TypeKind::Real, true, false, Sink::Field, "layer->clip_tl"     },
    { "topRightClipRadius",    TypeKind::Real, true, false, Sink::Field, "layer->clip_tr"     },
    { "bottomRightClipRadius", TypeKind::Real, true, false, Sink::Field, "layer->clip_br"     },
    { "bottomLeftClipRadius",  TypeKind::Real, true, false, Sink::Field, "layer->clip_bl"     },

    // `layer.*`, held in a dil::LayerAttached beside the element."""),
("""        if (a.name.compare(0, 6, "layer.") == 0)
        {
            if (!takes_transform(kind_of(e)))""", """        if (a.name.compare(0, 6, "layer.") == 0 || is_clip_radius(a.name))
        {
            if (!takes_transform(kind_of(e)))"""),
("""        if (sn.compare(0, 6, "layer.") == 0)
            el->has_layer = true;""", """        if (sn.compare(0, 6, "layer.") == 0 || is_clip_radius(sn))
            el->has_layer = true;"""),
("""bool is_transform_step(const std::string& kind)
{""", """// clipRadius and the four corners': stored in the element's
// LayerAttached, as layer.* is.
bool is_clip_radius(const std::string& name)
{
    return name == "clipRadius" || name == "topLeftClipRadius" || name == "topRightClipRadius" ||
           name == "bottomRightClipRadius" || name == "bottomLeftClipRadius";
}

bool is_transform_step(const std::string& kind)
{"""),
("""        if (spec.sink == Sink::SpreadEnum)
        {""", """        if (spec.sink == Sink::BlendEnum)
        {
            static const char* const kModes[] = {
                "Normal", "Add", "Multiply", "Screen", "Darken", "Lighten", "Overlay", "SoftLight",
                "HardLight", "ColorDodge", "ColorBurn", "Difference", "Exclusion", "Hue",
                "Saturation", "Color", "Luminosity",
            };
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "Layer")
                for (const char* m : kModes)
                    if (v.text == m)
                        a.literal = m;
            if (a.literal.empty())
                d_.error(v.loc, "'layer.blendMode' takes Layer.Normal, Layer.Add, Layer.Multiply, "
                                "Layer.Screen, Layer.Darken, Layer.Lighten, Layer.Overlay, Layer.SoftLight, "
                                "Layer.HardLight, Layer.ColorDodge, Layer.ColorBurn, Layer.Difference, "
                                "Layer.Exclusion, Layer.Hue, Layer.Saturation, Layer.Color or "
                                "Layer.Luminosity, written literally");
            return;
        }
        if (spec.sink == Sink::SpreadEnum)
        {"""),
("""            spec->sink == Sink::SpreadEnum ||""", """            spec->sink == Sink::SpreadEnum || spec->sink == Sink::BlendEnum ||"""),
])

patch('dil/compiler/dil_emit.cpp', [
("""        // A ShapeGradient's spread.
        if (a.spec->sink == Sink::SpreadEnum)""", """        // layer.blendMode. A mode that reads the backdrop also
        // links its shader.
        if (a.spec->sink == Sink::BlendEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << ".layer->blend = dil::BlendMode::" << v << ";\\n";
            if (v != "Normal" && v != "Add" && v != "Multiply" && v != "Screen" && v != "Lighten")
                o << "    dil::use_blend_shader();\\n";
            return;
        }
        // A ShapeGradient's spread.
        if (a.spec->sink == Sink::SpreadEnum)"""),
("""        // An Image that writes `mipmap` gets the function that makes them""",
 """        // clipRadius links the rounded-rectangle mask's shader.
        if (!e.instance_of)
            for (const Assignment& a : e.props)
                if (a.name == "clipRadius" || a.name == "topLeftClipRadius" ||
                    a.name == "topRightClipRadius" || a.name == "bottomRightClipRadius" ||
                    a.name == "bottomLeftClipRadius")
                {
                    o << "    dil::use_round_clip();\\n";
                    break;
                }

        // An Image that writes `mipmap` gets the function that makes them"""),
])
print('ok')
