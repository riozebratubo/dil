"""A ShaderEffect's setup leaves Item::render for
runtime/dil_shader_effect.cpp, reached through ShaderEffectDef::apply, which
dilc sets on each ShaderEffect a screen writes. Item::render naming
Image::ready_texture had linked all of picture loading into every app."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/runtime/dil.h', [
("""    GridMeshDef* mesh = nullptr;
};""",
 """    GridMeshDef* mesh = nullptr;

    // What hands it to the draw list (dil_shader_effect.cpp), set by dilc on
    // each one a screen writes; without it the layer is drawn plain.
    void (*apply)(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx) = nullptr;
};

void shader_effect_apply(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx);"""),
])

patch('dil/runtime/dil.cpp', [
("""        if (layer->shader && !layer->shader->fragment.empty())
        {
            const ShaderEffectDef& sh = *layer->shader;
            fx.kind    = EffectKind::Custom;
            fx.program = c.dl->add_shader(sh.fragment.c_str());
            // Its numbers and textures: an Image's picture as it
            // is now, an item's layer by the key it is tagged with.
            CustomEffect ce;
            for (int i = 0; i < 16; ++i)
                ce.u[i] = sh.u[i];
            for (int k = 0; k < 3; ++k)
            {
                if (sh.src[k].image)
                    ce.tex[k] = sh.src[k].image->ready_texture(c);
                else
                    ce.key[k] = sh.src[k].item;
            }
            // C6: its vertex stage over the mesh.
            ce.dp = c.scale;
            if (!sh.vertex.empty())
            {
                ce.vertex = c.dl->add_shader(sh.vertex.c_str());
                if (sh.mesh)
                {
                    ce.mesh_w = (int)(sh.mesh->resolution.w + 0.5f);
                    ce.mesh_h = (int)(sh.mesh->resolution.h + 0.5f);
                    ce.mesh_w = ce.mesh_w < 1 ? 1 : (ce.mesh_w > 256 ? 256 : ce.mesh_w);
                    ce.mesh_h = ce.mesh_h < 1 ? 1 : (ce.mesh_h > 256 ? 256 : ce.mesh_h);
                }
            }
            fx.custom = (int16_t)c.dl->add_custom(ce);
        }""",
 """        // Its program, numbers and textures: dil_shader_effect.cpp's.
        if (layer->shader && !layer->shader->fragment.empty() && layer->shader->apply)
            layer->shader->apply(*layer->shader, c, fx);"""),
])

patch('dil/compiler/dil_emit.cpp', [
("""            o << "    " << e.parent->var << "layer_.shader = &" << e.var << ";\\n";""",
 """            o << "    " << e.parent->var << "layer_.shader = &" << e.var << ";\\n"
              << "    " << e.var << ".apply = &dil::shader_effect_apply;\\n";"""),
])

for rel, old, new in (
    ('dil/CMakeLists.txt',
     '''              "${DIL_ROOT}/runtime/dil_perspective.cpp"\n''',
     '''              "${DIL_ROOT}/runtime/dil_perspective.cpp"\n              # A ShaderEffect's setup: reached through ShaderEffectDef::apply.\n              "${DIL_ROOT}/runtime/dil_shader_effect.cpp"\n'''),
    ('dil/preview/CMakeLists.txt',
     '''    "${DIL_DIR}/runtime/dil_perspective.cpp" # Rotation.axis, Matrix4x4 (G8)\n''',
     '''    "${DIL_DIR}/runtime/dil_perspective.cpp" # Rotation.axis, Matrix4x4 (G8)\n    "${DIL_DIR}/runtime/dil_shader_effect.cpp" # a ShaderEffect's setup (G5)\n'''),
):
    patch(rel, [(old, new)])
print('ok')
