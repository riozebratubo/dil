// DIL - the shader variants a layer is drawn back with: the
// rounded-rectangle mask clipRadius draws through, and (G4b) the blend modes
// that read what is under the layer; and (G6) the effects done as a layer is
// drawn back: the colour matrix, the opacity mask and the inner shadow, the
// last two reading another layer as their second texture (DrawCmd::tex1).
//
// Nothing in the runtime calls these: dilc writes the call into the
// constructor of a component that writes clipRadius or a shader blend mode,
// so an app with neither links neither shader. Each function's shaders are
// its own (with --gc-sections, one does not drag in the other).
#include "dil/render/dil_draw.h"
#include "dil/render/dil_variant_glsl.h"

#if defined(DIL_HAVE_D3D11)
// fxc's headers are `const BYTE k[] = { ... }`; windows.h's typedef.
typedef unsigned char BYTE;
#include "kPsRoundClip.h"
#include "kPsBlendShader.h"
#include "kPsColorMatrix.h"
#include "kPsOpacityMask.h"
#include "kPsInnerShadow.h"
#include "kPsPattern.h"
#endif
#if defined(DIL_HAVE_VULKAN)
#include "dil_spirv_builtins.h"
#endif
#if defined(DIL_HAVE_METAL)
#include "dil_msl_builtins.h"
#endif

namespace dil {

void use_round_clip()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kRoundClip;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsRoundClip;
        s.d3d11_size = sizeof kPsRoundClip;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kRoundClipFrag;
        s.spirv_size = sizeof gpu::spirv::kRoundClipFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslRoundClipFrag;
        s.msl_entry = "dil_RoundClipFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::RoundClip, &v);
}

void use_blend_shader()
{
    // The backdrop is the second texture: unit 1 in GL, t1 in Direct3D 11,
    // binding 3 in Vulkan, [[texture(3)]] in Metal.
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kBlendShader;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsBlendShader;
        s.d3d11_size = sizeof kPsBlendShader;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kBlendShaderFrag;
        s.spirv_size = sizeof gpu::spirv::kBlendShaderFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslBlendShaderFrag;
        s.msl_entry = "dil_BlendShaderFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::BlendShader, &v);
}

void use_color_matrix()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kColorMatrix;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsColorMatrix;
        s.d3d11_size = sizeof kPsColorMatrix;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kColorMatrixFrag;
        s.spirv_size = sizeof gpu::spirv::kColorMatrixFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslColorMatrixFrag;
        s.msl_entry = "dil_ColorMatrixFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::ColorMatrix, &v);
}

void use_opacity_mask()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kOpacityMask;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsOpacityMask;
        s.d3d11_size = sizeof kPsOpacityMask;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kOpacityMaskFrag;
        s.spirv_size = sizeof gpu::spirv::kOpacityMaskFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslOpacityMaskFrag;
        s.msl_entry = "dil_OpacityMaskFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::OpacityMask, &v);
}

void use_inner_shadow()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kInnerShadow;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsInnerShadow;
        s.d3d11_size = sizeof kPsInnerShadow;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kInnerShadowFrag;
        s.spirv_size = sizeof gpu::spirv::kInnerShadowFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslInnerShadowFrag;
        s.msl_entry = "dil_InnerShadowFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::InnerShadow, &v);
}

void use_pattern()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kPattern;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsPattern;
        s.d3d11_size = sizeof kPsPattern;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kPatternFrag;
        s.spirv_size = sizeof gpu::spirv::kPatternFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslPatternFrag;
        s.msl_entry = "dil_PatternFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::Pattern, &v);
}

} // namespace dil
