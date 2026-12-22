"""The variant a Canvas pattern fills with -- a picture repeated
across what is drawn -- in GLSL (shared), HLSL, the built-in list and the fxc
lists, registered by dil::use_pattern() (dil_layer_fx.cpp)."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from patchlib import patch  # noqa: E402

GLSL = r'''
// A Canvas pattern: a picture repeated. uv is pattern space --
// one picture spans 0..1 -- and the picture's texels are straight, as every
// picture's are.
//   uP0.xy = 1 where it repeats across, down; outside a picture that does
//            not, nothing
constexpr const char kPattern[] =
    "void main()\n"
    "{\n"
    "    highp vec2  t  = vUV;\n"
    "    highp float in_x = uP0.x > 0.5 ? 1.0 : step(0.0, t.x) * step(t.x, 1.0);\n"
    "    highp float in_y = uP0.y > 0.5 ? 1.0 : step(0.0, t.y) * step(t.y, 1.0);\n"
    "    highp vec2  f  = t - floor(t);\n"
    "    highp vec4  p  = texture(uTex, f);\n"
    "    fColor = vec4(p.rgb * p.a, p.a) * (vCol.a * in_x * in_y);\n"
    "}\n";
'''

patch('dil/render/dil_variant_glsl.h', [
("""} // namespace variant_glsl""", GLSL.strip('\n') + """

} // namespace variant_glsl"""),
])

HLSL = r'''
// A Canvas pattern; see kPattern in dil_variant_glsl.h.
float4 ps_pattern(VSOut i) : SV_Target
{
    float2 t    = i.uv;
    float  in_x = uP0.x > 0.5 ? 1.0 : step(0.0, t.x) * step(t.x, 1.0);
    float  in_y = uP0.y > 0.5 ? 1.0 : step(0.0, t.y) * step(t.y, 1.0);
    float2 f    = t - floor(t);
    float4 p    = uTex.Sample(uSamp, f);
    return float4(p.rgb * p.a, p.a) * (i.col.a * in_x * in_y);
}
'''

patch('dil/render/dil_d3d11.hlsl', [
("""// A layer drawn back through a rounded-rectangle mask; see kRoundClip there.""",
 HLSL.strip('\n') + """

// A layer drawn back through a rounded-rectangle mask; see kRoundClip there."""),
])

patch('dil/compiler/dil_builtin_shaders.cpp', [
("""        // the graphics work's effects.""",
 """        // A Canvas pattern.
        { "PatternFrag", SpirvStage::Fragment, fi + dil::variant_glsl::kPattern, false },
        // The graphics work's effects."""),
])

for rel in ('dil/CMakeLists.txt', 'dil/preview/CMakeLists.txt'):
    patch(rel, [('''                   "ps_innershadow:ps_4_0:kPsInnerShadow")''',
                 '''                   "ps_innershadow:ps_4_0:kPsInnerShadow" "ps_pattern:ps_4_0:kPsPattern")''')])

patch('dil/render/dil_draw.h', [
("""    InnerShadow, // a blurred layer drawn back as the inner shadow over another (G6)
    Count,""",
 """    InnerShadow, // a blurred layer drawn back as the inner shadow over another (G6)
    Pattern,     // a picture repeated across a shape: uv is pattern space (G7)
    Count,"""),
("""void use_inner_shadow();
""",
 """void use_inner_shadow();

// A Canvas pattern's.
void use_pattern();
"""),
])

patch('dil/render/dil_layer_fx.cpp', [
('#include "kPsInnerShadow.h"\n', '#include "kPsInnerShadow.h"\n#include "kPsPattern.h"\n'),
("""    register_variant_shader(Variant::InnerShadow, &v);
}
""",
 """    register_variant_shader(Variant::InnerShadow, &v);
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
"""),
])
print('ok')
