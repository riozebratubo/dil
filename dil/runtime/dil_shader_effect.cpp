// DIL - what a ShaderEffect hands the draw list as its layer is drawn back:
// its program, its numbers, its textures and its vertex stage.
//
// Reached only through ShaderEffectDef::apply, which dilc sets on the
// ShaderEffects a screen writes: an app with none links none of this -- nor
// the picture loading an Image source would otherwise pull in.
#include "dil/runtime/dil.h"

namespace dil {

void shader_effect_apply(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx)
{
    fx.kind    = EffectKind::Custom;
    fx.program = c.dl->add_shader(sh.fragment.c_str());
    // Its numbers and textures: an Image's picture as it is now, an item's
    // layer by the key it is tagged with.
    CustomEffect ce;
    for (int i = 0; i < 16; ++i)
        ce.u[i] = sh.u[i];
    for (int k = 0; k < 3; ++k)
    {
        if (sh.src[k].image && sh.image_texture)
            ce.tex[k] = sh.image_texture(*sh.src[k].image, c);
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
}

// effect_image_texture() is dil_image.cpp's: it is the picture's texture, and
// only what samples an Image -- and so links the pictures anyway -- names it.

} // namespace dil
