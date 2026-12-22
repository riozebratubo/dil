"""A ShaderEffect reads an Image's texture through
ShaderEffectDef::image_texture, which dilc sets only where a sampler is bound
to an Image -- so a ShaderEffect app with no pictures links no picture
loading."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

patch('dil/runtime/dil.h', [
("""    void (*apply)(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx) = nullptr;
};

void shader_effect_apply(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx);""",
 """    void (*apply)(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx) = nullptr;

    // An Image's texture, for a sampler bound to one: set by dilc only then,
    // so a ShaderEffect without pictures links no picture loading.
    TextureId (*image_texture)(Image& img, const Ctx& c) = nullptr;
};

void      shader_effect_apply(const ShaderEffectDef& sh, const Ctx& c, EffectParams& fx);
TextureId effect_image_texture(Image& img, const Ctx& c);"""),
])

patch('dil/runtime/dil_shader_effect.cpp', [
("""        if (sh.src[k].image)
            ce.tex[k] = sh.src[k].image->ready_texture(c);
        else
            ce.key[k] = sh.src[k].item;""",
 """        if (sh.src[k].image && sh.image_texture)
            ce.tex[k] = sh.image_texture(*sh.src[k].image, c);
        else
            ce.key[k] = sh.src[k].item;"""),
("""} // namespace dil""",
 """TextureId effect_image_texture(Image& img, const Ctx& c)
{
    return img.ready_texture(c);
}

} // namespace dil"""),
])

patch('dil/compiler/dil_emit.cpp', [
("""            if (!t.instance_of && t.kind == "Image")
                o << "    " << e.var << "." << a.spec->field << ".image = &" << element_item(t, "") << ";\\n";""",
 """            if (!t.instance_of && t.kind == "Image")
                o << "    " << e.var << "." << a.spec->field << ".image = &" << element_item(t, "") << ";\\n"
                  << "    " << e.var << ".image_texture = &dil::effect_image_texture;\\n";"""),
])
print('ok')
