// DIL - distance-field text: what `renderType: Text.DilRendering` links.
//
// The glyphs themselves are dil_font.cpp's (Style::sdf, rasterise_sdf()): one
// picture of each, of how far each texel is from its outline, on the ordinary
// atlas pages. This is the rest: the SdfText variant's shaders, for every
// backend this build has -- the GLSL body from dil_variant_glsl.h, fxc's
// bytecode for Direct3D 11, and dilc's SPIR-V and MSL translations of it --
// and the switch that lets the font module make the glyphs. dilc writes the
// call into the constructor of a component whose Text asks for them, so an
// app with none links neither.
#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_variant_glsl.h"

#if defined(DIL_HAVE_D3D11)
// fxc's headers are `const BYTE k[] = { ... }`; windows.h's typedef.
typedef unsigned char BYTE;
#include "kPsSdfText.h"
#endif
#if defined(DIL_HAVE_VULKAN)
#include "dil_spirv_builtins.h"
#endif
#if defined(DIL_HAVE_METAL)
#include "dil_msl_builtins.h"
#endif

namespace dil {

void use_sdf_text()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kSdfText;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsSdfText;
        s.d3d11_size = sizeof kPsSdfText;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kSdfTextFrag;
        s.spirv_size = sizeof gpu::spirv::kSdfTextFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslSdfTextFrag;
        s.msl_entry = "dil_SdfTextFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::SdfText, &v);
    font::detail::enable_sdf();
}

} // namespace dil
