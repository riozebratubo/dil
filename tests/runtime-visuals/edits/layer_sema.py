import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

A = 'dil/compiler/dil_ast.h'
S = 'dil/compiler/dil_sema.cpp'
H = 'dil/compiler/dil_sema.h'
E = 'dil/compiler/dil_emit.cpp'

edit(A,
'''    bool       has_layout = false;''',
'''    bool       has_layout = false;
    bool       has_layer  = false;   // the element writes layer.*''')

# ---- the properties --------------------------------------------------------
edit(S,
'''    { "Layout.row",             TypeKind::Int,  false, true, Sink::Field, "layout->row"           },
    { "Layout.column",          TypeKind::Int,  false, true, Sink::Field, "layout->column"        },
};''',
'''    { "Layout.row",             TypeKind::Int,  false, true, Sink::Field, "layout->row"           },
    { "Layout.column",          TypeKind::Int,  false, true, Sink::Field, "layout->column"        },

    // v7 stage 6: `layer.*`, held in a dil::LayerAttached beside the element.
    // None of it is geometry -- a layer changes what comes out of the draw
    // list, never where anything is laid out -- so an effect can animate for
    // nothing, as opacity and rotation can.
    { "layer.enabled",    TypeKind::Bool,   false, false, Sink::Field,   "layer->enabled"          },
    { "layer.effect",     TypeKind::String, false, false, Sink::FxEnum,  "layer->effect.kind"      },
    { "layer.radius",     TypeKind::Real,   true,  false, Sink::Field,   "layer->effect.radius"    },
    { "layer.amount",     TypeKind::Real,   false, false, Sink::Field,   "layer->effect.amount"    },
    { "layer.color",      TypeKind::Color,  false, false, Sink::FxColor, "layer->effect.color"     },
    { "layer.offsetX",    TypeKind::Real,   true,  false, Sink::Field,   "layer->effect.offset_x"  },
    { "layer.offsetY",    TypeKind::Real,   true,  false, Sink::Field,   "layer->effect.offset_y"  },
};''')

edit(H,
'''    RuleEnum,    // a ShapePath's fillRule: ShapePath.WindingFill -> dil::FillRule''',
'''    RuleEnum,    // a ShapePath's fillRule: ShapePath.WindingFill -> dil::FillRule
    FxEnum,      // layer.effect: Layer.Blur ... -> dil::EffectKind
    FxColor,     // layer.color: a colour, written into an EffectParams as a uint32''')

# ---- the enum --------------------------------------------------------------
edit(S,
'''        if (spec.sink == Sink::CapEnum)
        {''',
'''        if (spec.sink == Sink::FxEnum)
        {
            static const char* const kWords[] = {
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
            return;
        }
        if (spec.sink == Sink::CapEnum)
        {''')

edit(S,
'''            spec->sink == Sink::CapEnum || spec->sink == Sink::JoinEnum ||
            spec->sink == Sink::RuleEnum ||''',
'''            spec->sink == Sink::CapEnum || spec->sink == Sink::JoinEnum ||
            spec->sink == Sink::RuleEnum || spec->sink == Sink::FxEnum ||''')

# ---- which elements carry one ----------------------------------------------
edit(S,
'''        if (a.name.compare(0, 7, "Layout.") == 0)
            e.has_layout = true;''',
'''        if (a.name.compare(0, 7, "Layout.") == 0)
            e.has_layout = true;
        if (a.name.compare(0, 6, "layer.") == 0)
        {
            if (!takes_transform(kind_of(e)))
            {
                d_.error(a.loc, "'" + a.name + "' belongs to an element that is drawn; a " +
                                written_kind(e) + " is not");
                return;
            }
            e.has_layer = true;
        }''')

print('ok')
