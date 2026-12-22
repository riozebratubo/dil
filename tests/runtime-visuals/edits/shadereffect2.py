import sys
sys.path.insert(0, 'tests/runtime-visuals')
from patch import edit

S = 'dil/compiler/dil_sema.cpp'
E = 'dil/compiler/dil_emit.cpp'
H = 'dil/runtime/dil.h'

# ---- how the runtime gets at it --------------------------------------------
edit(H,
'''    // A ShaderEffect's fragment source, when `effect.kind` is Custom. Held by
    // the item rather than by the params so that the params stay a value.
    std::string shader;''',
'''    // A ShaderEffect written inside the item. It turns the layer on and gives
    // it its own fragment shader; the eight numbers follow it.
    ShaderEffectDef* shader = nullptr;''')

edit('dil/runtime/dil.cpp',
'''        EffectParams fx = layer->effect;
        fx.radius   *= c.scale;
        fx.offset_x *= c.scale;
        fx.offset_y *= c.scale;
        if (fx.kind == EffectKind::Custom)
            fx.program = c.dl->add_shader(layer->shader.c_str());
        c.dl->end_layer(pass, fx, opacity);''',
'''        EffectParams fx = layer->effect;
        fx.radius   *= c.scale;
        fx.offset_x *= c.scale;
        fx.offset_y *= c.scale;

        // A ShaderEffect wins over `layer.effect`: it is the more specific of
        // the two and writing both is already an error in dilc.
        if (layer->shader && !layer->shader->fragment.empty())
        {
            fx.kind    = EffectKind::Custom;
            fx.program = c.dl->add_shader(layer->shader->fragment.c_str());
            fx.uniform_count = layer->shader->count;
            for (int i = 0; i < 8; ++i)
                fx.uniforms[i] = layer->shader->u[i];
        }
        c.dl->end_layer(pass, fx, opacity);''')

# A ShaderEffect turns its item's layer on.
edit('dil/runtime/dil.cpp',
'''    const bool layered = c.dl && layer && layer->enabled && frame.w > 0.0f &&
                         frame.h > 0.0f;''',
'''    const bool layered = c.dl && layer && frame.w > 0.0f && frame.h > 0.0f &&
                         (layer->enabled || layer->shader);''')

# ---- nesting ---------------------------------------------------------------
edit(S,
'''            // `ShapePath { PathLine { } ... }` inside a Shape. Marked rather
            // than laid out: a path is what the Shape paints, not something
            // placed in it.''',
'''            // `ShaderEffect { }` inside whatever it is applied to. Not laid
            // out: it is a property of the item, the way a transform is.
            else if (e->attached_as == "shaderEffect")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a ShaderEffect holds no elements");
            }

            // `ShapePath { PathLine { } ... }` inside a Shape. Marked rather
            // than laid out: a path is what the Shape paints, not something
            // placed in it.''')

edit(S,
'''            // A Shape holds ShapePaths and nothing else. Marked here so that
            // the child walk below does not take them for items -- they have no
            // geometry and nothing lays them out.''',
'''            // A ShaderEffect written inside an item is that item's shader, not
            // a child of it: marked so the walk below does not take it for one.
            if (!e->instance_of && takes_transform(kind_of(*e)))
            {
                int shaders = 0;
                for (const ElementPtr& ch : e->children)
                {
                    if (ch->pseudo || ch->repeat || !ch->attached_as.empty() ||
                        !is_shader_effect(ch->kind))
                        continue;
                    if (++shaders > 1)
                    {
                        d_.error(ch->loc, "an element takes one ShaderEffect");
                        continue;
                    }
                    ch->attached_as = "shaderEffect";
                    e->has_layer    = true;
                    e->has_shader   = true;
                }
            }

            // Written where there is nothing to run it over.
            if (!e->instance_of && is_shader_effect(e->kind) && e->attached_as.empty())
            {
                d_.error(e->loc, "a ShaderEffect runs over the element it is written in, as in "
                                 "Rectangle { ShaderEffect { fragmentShader: \\"...\\" } }");
            }

            // A Shape holds ShapePaths and nothing else. Marked here so that
            // the child walk below does not take them for items -- they have no
            // geometry and nothing lays them out.''')

print('ok')
