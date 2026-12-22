"""The graphics work in dilc, part 1: layer.effect's new kinds and layer.maskSource.

A kind the backend does not run itself points the layer's fx_ops at
dil_effects.cpp and registers the variant it draws with; nothing else links
either."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/compiler/dil_sema.cpp', [
("""            static const char* const kWords[] = {
                "None", "Blur", "Shadow", "Colorize", "Brightness", "Contrast",
            };
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "Layer")
                for (const char* w : kWords)
                    if (v.text == w)
                        a.literal = w;
            if (a.literal.empty())
                d_.error(v.loc, "'layer.effect' takes Layer.None, Layer.Blur, Layer.Shadow, "
                                "Layer.Colorize, Layer.Brightness or Layer.Contrast, written "
                                "literally; a shader of your own is a ShaderEffect");
            return;""",
 """            // the graphics work added the six after Contrast.
            static const char* const kWords[] = {
                "None", "Blur", "Shadow", "Colorize", "Brightness", "Contrast",
                "Saturation", "Desaturate", "ColorOverlay", "Gamma", "OpacityMask", "InnerShadow",
            };
            if (v.kind == ExprKind::Member && v.a.size() == 1 &&
                v.a[0]->kind == ExprKind::Ident && v.a[0]->text == "Layer")
                for (const char* w : kWords)
                    if (v.text == w)
                        a.literal = w;
            if (a.literal.empty())
                d_.error(v.loc, "'layer.effect' takes Layer.None, Layer.Blur, Layer.Shadow, "
                                "Layer.Colorize, Layer.Brightness, Layer.Contrast, Layer.Saturation, "
                                "Layer.Desaturate, Layer.ColorOverlay, Layer.Gamma, Layer.OpacityMask or "
                                "Layer.InnerShadow, written literally, or a MultiEffect { } or a "
                                "ShaderEffect { }; a shader of your own is a ShaderEffect");
            return;"""),
# layer.maskSource
("""    { "layer.offsetY",    TypeKind::Real,   true,  false, Sink::Field,   "layer->effect.offset_y"  },
""",
 """    { "layer.offsetY",    TypeKind::Real,   true,  false, Sink::Field,   "layer->effect.offset_y"  },
    // Layer.OpacityMask's mask: an item's id, drawn into a
    // layer of its own for it.
    { "layer.maskSource", TypeKind::Unknown, false, false, Sink::MaskSource, "layer->mask_source"  },
"""),
])

patch('dil/compiler/dil_sema.h', [
("""    FxColor,     // layer.color: a colour, written into an EffectParams as a uint32""",
 """    FxColor,     // layer.color: a colour, written into an EffectParams as a uint32
    MaskSource,  // layer.maskSource, MultiEffect.maskSource and .source: an item's id"""),
])

patch('dil/compiler/dil_emit.cpp', [
("""        if (a.spec->sink == Sink::FxEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field
              << " = dil::EffectKind::" << (a.literal.empty() ? a.value->text : a.literal)
              << ";\\n";
            return;
        }""",
 """        if (a.spec->sink == Sink::FxEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::EffectKind::" << v << ";\\n";
            // A kind the backend does not run: drawn as nested
            // layers by dil_effects.cpp, through the variant it registers.
            if (v != "None" && v != "Blur" && v != "Shadow")
                o << "    " << element_item(e, "") << ".layer->fx_ops = &dil::kLayerFxOps;\\n"
                  << "    dil::use_"
                  << (v == "OpacityMask" ? "opacity_mask" : v == "InnerShadow" ? "inner_shadow" : "color_matrix")
                  << "();\\n";
            return;
        }
        // An item's id for a mask or a MultiEffect's source. A
        // mask is drawn into a layer of its own, which is what is read.
        if (a.spec->sink == Sink::MaskSource)
        {
            if (!a.ref_target)
                return;
            const Element& t = *a.ref_target;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = &" << element_item(t, "") << ";\\n";
            if (std::string(a.spec->field) != "source")
                o << "    " << element_item(t, "") << ".layer->texture_source = true;\\n";
            return;
        }"""),
])
print('ok')
