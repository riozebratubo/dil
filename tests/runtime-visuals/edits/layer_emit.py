import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

E = 'dil/compiler/dil_emit.cpp'

edit(E,
'''                if (e->has_layout)
                    o << "    dil::LayoutAttached " << e->var << "layout_;\\n";''',
'''                if (e->has_layout)
                    o << "    dil::LayoutAttached " << e->var << "layout_;\\n";
                if (e->has_layer)
                    o << "    dil::LayerAttached " << e->var << "layer_;\\n";''')

edit(E,
'''                    if (e->has_layout)
                        o << "        dil::LayoutAttached " << e->var << "layout_;\\n";''',
'''                    if (e->has_layout)
                        o << "        dil::LayoutAttached " << e->var << "layout_;\\n";
                    if (e->has_layer)
                        o << "        dil::LayerAttached " << e->var << "layer_;\\n";''')

edit(E,
'''        if (e.has_layout)
            o << "    " << element_item(e, "") << ".layout = &" << e.var << "layout_;\\n";''',
'''        if (e.has_layout)
            o << "    " << element_item(e, "") << ".layout = &" << e.var << "layout_;\\n";
        if (e.has_layer)
            o << "    " << element_item(e, "") << ".layer = &" << e.var << "layer_;\\n";''')

# ---- the two sinks ---------------------------------------------------------
edit(E,
'''        // A ShapePath's three: not items, so they are written on the object
        // itself rather than through element_item().''',
'''        if (a.spec->sink == Sink::FxEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field
              << " = dil::EffectKind::" << (a.literal.empty() ? a.value->text : a.literal)
              << ";\\n";
            return;
        }

        // A colour, as the 32 bits an EffectParams holds rather than a
        // dil::Color: the draw list knows nothing about DIL's colour type.
        if (a.spec->sink == Sink::FxColor)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = ("
              << ex(*a.value, Kind{}) << ").u32();\\n";
            return;
        }

        // A ShapePath's three: not items, so they are written on the object
        // itself rather than through element_item().''')

print('ok')
